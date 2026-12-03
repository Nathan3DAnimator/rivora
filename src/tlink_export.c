// (2026-12-02, LINK Rivora <-> Tlender, stage R4) Sending (tlink.h PART 2, tlink_export_item): a Rivora asset into the blob
// the Tlender takes - a PARTIAL .rasset v1 (flags bit 0, axes 0, meters 1, source 2; the Tlender's axes and meters) or an
// encoded image. The blob depends only on files (the asset, the model's kept blobs and manifest): never on the editor's
// preview, selection or time, so the same asset gives the same bytes.
//   ANIMATION  NODE + SKEL (the Skeletal Mesh's bind, the Tlender's bone names) + ANIM: bone tracks only, a sample per frame
//              with the bone keys' layer applied. Notifies, morph curves, loop are not sent (said in the note).
//   UV         the kept blob's triangles and `source` map (the Tlender's topology) with the asset's UVs; another topology: refused.
//   MESH       always a NEW object in the Tlender: triangles, 1 UV set, 4 weights, slots by material name, a `source` map
//              (welded positions) so UV updates can follow. Morph targets, rigid parts and sockets are not sent.
//   MATERIAL   the PBR terms of the Principled BSDF and its texture references; more than that: RMAT_APPROXIMATED.
//   TEXTURE    the image file as is (png jpg tga exr hdr), anything else readable encoded as PNG. No UDIM.
//   SKELETON   never.
// The inverse of tlink_rasset.inc / tlend_import.c's conversions (point (x, y, z) m <-> (100x, -100y, 100z) cm; bones by
// the conjugation C M C^-1). Worker thread; standalone readers (never the editor's registries). No GPU.
#include "tlink_core.h"

#include "anim.h"
#include "io_json.h"
#include "material.h"
#include "mesh_build.h"
#include "modeling.h"
#include "platform.h"
#include "platform_files.h"
#include "re_crypto.h"
#include "re_zlib.h"
#include "render.h"
#include "render_gpu.h"
#include "skin_format.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t* mat_load_image_rgba(const char* path, uint32_t* w, uint32_t* h); // (mat_image.c)

// The Tlender's limits (its link_apply.c: a blob past them is refused there; said here first)
#define XT_MAX_VERTS 4000000u
#define XT_MAX_INDICES 24000000u
#define XT_MAX_SLOTS 128u
#define XT_MAX_FRAMES 100000u
#define XT_MAX_CHANNELS (256ull << 20)
#define XT_BONE_NAME 64
#define XT_TEX_SIDE 16384u

// ---- The wire records (io_rasset.h of the Tlender; the importer's Ra* copies) ----------------------------------------
typedef struct XrHeader {
    char magic[8];
    uint32_t version, chunk_count;
    uint64_t file_size;
    uint32_t axes;
    float meters_per_unit;
    uint32_t source, flags;
    uint8_t reserved[24];
} XrHeader;
typedef struct XrChunk { char tag[4]; uint32_t count; uint64_t offset, size; } XrChunk;
enum { XR_EMPTY = 0, XR_MESH_NODE, XR_SKELETON };
typedef struct XrNode {
    uint32_t name;
    int32_t parent;
    uint32_t kind;
    int32_t ref;
    float t[3], r[4], s[3];
    uint32_t flags, reserved;
} XrNode;
typedef struct XrSubmesh { uint32_t first_index, index_count; int32_t material; uint32_t reserved; } XrSubmesh;
enum { XR_NORMALS = 1u << 0, XR_UVS = 1u << 1, XR_SKIN = 1u << 2 };
typedef struct XrMesh {
    uint32_t name, vertex_count, index_count, submesh_count;
    int32_t skeleton;
    uint32_t flags;
    uint64_t positions, normals, uvs, joints, weights, indices, submeshes, source;
    float bind[16];
    float bounds_min[3], bounds_max[3];
} XrMesh;
enum { XR_ALPHA_BLEND = 1u << 0, XR_DOUBLE_SIDED = 1u << 1, XR_APPROXIMATED = 1u << 2 };
typedef struct XrMaterial {
    uint32_t name, flags;
    float base_color[4];
    float metallic, roughness, ior, alpha_cutoff;
    float emission[3], emission_strength;
    float normal_strength, transmission, coat, coat_roughness;
    float specular_ior_level, sheen, sheen_roughness, subsurface;
    int32_t tex[7];
    uint32_t reserved;
} XrMaterial;
enum { XR_TEX_BASE = 0, XR_TEX_METALLIC, XR_TEX_ROUGHNESS, XR_TEX_NORMAL, XR_TEX_EMISSION, XR_TEX_ALPHA, XR_TEX_TRANSMISSION, XR_TEX_COUNT };
enum { XR_TEX_NON_COLOR = 1u << 0, XR_TEX_CLOSEST = 1u << 1 };
typedef struct XrTexture {
    uint32_t name, path, ext;
    int32_t channel;
    uint32_t flags, extension;
    float offset[2], scale[2], rotation;
    uint32_t reserved;
    uint64_t data, size;
} XrTexture;
typedef struct XrBone {
    uint32_t name;
    int32_t parent;
    float t[3], r[4], s[3];
    float inv_bind[16];
    float length;
    uint32_t flags;
} XrBone;
typedef struct XrSkeleton { uint32_t name, bone_count; uint64_t bones; } XrSkeleton;
enum { XR_TRACK_BONE = 1 };
typedef struct XrTrack { uint32_t kind, node, bone, sample_count; uint64_t samples; } XrTrack;
typedef struct XrAnim { uint32_t name; float fps; int32_t frame_start; uint32_t frame_count; int32_t frame_step; uint32_t track_count; uint64_t tracks; } XrAnim;
_Static_assert(sizeof(XrHeader) == 64 && sizeof(XrChunk) == 24 && sizeof(XrNode) == 64 && sizeof(XrMesh) == 176, "rasset");
_Static_assert(sizeof(XrMaterial) == 120 && sizeof(XrTexture) == 64 && sizeof(XrBone) == 120 && sizeof(XrSkeleton) == 16, "rasset");
_Static_assert(sizeof(XrTrack) == 24 && sizeof(XrAnim) == 32 && sizeof(XrSubmesh) == 16, "rasset");

// ---- The export ------------------------------------------------------------------------------------------------------
typedef struct Xp {
    const char* content;
    const char* vpath;
    uint32_t kind;
    const TlinkSettings* set;
    uint64_t max_blob;
    TlinkSendBegin* begin;
    char folder[512]; // the model's folder (vpath)
    TlinkStore st;    // its manifest (empty without one)
    bool have_st;
    char* note;
    size_t note_cap;
    TlinkErr err;
} Xp;

static bool xp_fail(Xp* x, TlinkErr e, const char* fmt, ...) {
    x->err = e;
    if (x->note && x->note_cap) {
        va_list a;
        va_start(a, fmt);
        vsnprintf(x->note, x->note_cap, fmt, a);
        va_end(a);
    }
    return false;
}
static void xp_note(Xp* x, const char* fmt, ...) { // something that did not fit, said to the person
    if (!x->note || !x->note_cap) return;
    size_t n = strlen(x->note);
    if (n + 4 >= x->note_cap) return;
    if (n) x->note[n++] = ';', x->note[n++] = ' ';
    va_list a;
    va_start(a, fmt);
    vsnprintf(x->note + n, x->note_cap - n, fmt, a);
    va_end(a);
}

// ---- The blob's builder ----------------------------------------------------------------------------------------------
#define XW_CHUNKS 8
typedef struct Xw {
    uint8_t* p;
    size_t n, cap;
    char* str;
    size_t sn, scap;
    XrChunk ch[XW_CHUNKS];
    uint32_t used;
    bool fail;
} Xw;
static uint64_t xw_put(Xw* w, const void* d, size_t n) { // aligned to 16; the offset
    size_t at = (w->n + 15) & ~(size_t)15;
    if (w->fail) return 0;
    if (at + n > w->cap) {
        size_t cap = (at + n) * 2 + 4096;
        uint8_t* q = realloc(w->p, cap);
        if (!q) return w->fail = true, 0;
        memset(q + w->cap, 0, cap - w->cap);
        w->p = q, w->cap = cap;
    }
    if (n) memcpy(w->p + at, d, n);
    w->n = at + n;
    return at;
}
static uint32_t xw_str(Xw* w, const char* s) {
    if (!s || !s[0] || w->fail) return 0;
    size_t l = strlen(s) + 1;
    if (w->sn + l > w->scap) {
        size_t cap = (w->sn + l) * 2 + 1024;
        char* q = realloc(w->str, cap);
        if (!q) return w->fail = true, 0;
        w->str = q, w->scap = cap;
    }
    uint32_t at = (uint32_t)w->sn;
    memcpy(w->str + at, s, l);
    w->sn += l;
    return at;
}
static void xw_chunk(Xw* w, const char* tag, uint32_t count, const void* d, size_t size) {
    if (w->used >= XW_CHUNKS) {
        w->fail = true;
        return;
    }
    XrChunk* c = &w->ch[w->used++];
    memcpy(c->tag, tag, 4);
    c->count = count, c->size = size, c->offset = xw_put(w, d, size);
}
static bool xw_init(Xw* w) {
    memset(w, 0, sizeof *w);
    XrHeader h;
    XrChunk ch[XW_CHUNKS];
    memset(&h, 0, sizeof h), memset(ch, 0, sizeof ch);
    xw_put(w, &h, sizeof h);
    xw_put(w, ch, sizeof ch); // (the table right after the header)
    w->scap = 1024, w->str = calloc(1, w->scap), w->sn = 1;
    if (!w->str) w->fail = true;
    return !w->fail;
}
static void xw_free(Xw* w) { free(w->p), free(w->str); }

// The strings and the header written, the limit checked, the file written, its size and hash in begin
static bool xp_finish(Xp* x, Xw* w, const char* out_blob) {
    xw_chunk(w, "STR ", (uint32_t)w->sn, w->str, w->sn); // (STR's count is its byte size)
    if (w->fail) return xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
    XrHeader h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, "RASSET\0\0", 8);
    h.version = 1, h.chunk_count = w->used, h.file_size = w->n, h.meters_per_unit = 1.0f;
    h.source = TLINK_RASSET_SOURCE_RIVORA, h.flags = TLINK_RASSET_PARTIAL;
    memcpy(w->p, &h, sizeof h);
    memcpy(w->p + sizeof h, w->ch, sizeof(XrChunk) * XW_CHUNKS);
    if (x->max_blob && w->n > x->max_blob)
        return xp_fail(x, TLINK_ERR_TOO_BIG, "%llu bytes: the Tlender takes %llu", (unsigned long long)w->n, (unsigned long long)x->max_blob);
    FILE* f = re_fopen(out_blob, "wb");
    bool ok = f && fwrite(w->p, 1, w->n, f) == w->n;
    if (f) ok = fclose(f) == 0 && ok;
    if (!ok || !tlink_hash_bytes(w->p, w->n, x->begin->blob_hash)) {
        re_remove_file(out_blob);
        return xp_fail(x, TLINK_ERR_IO, "the blob could not be written");
    }
    x->begin->total = w->n, x->begin->format = TLINK_FMT_RASSET;
    memset(x->begin->ext, 0, 8);
    memcpy(x->begin->ext, "rasset", 6);
    return true;
}

// ---- Files -----------------------------------------------------------------------------------------------------------
static uint8_t* xp_read(const char* path, size_t* n) {
    uint64_t sz = 0;
    int64_t mt;
    bool dir = false;
    if (!re_file_stat(path, &sz, &mt, &dir) || dir || !sz || sz > TLINK_MAX_BLOB_HARD) return NULL;
    FILE* f = re_fopen(path, "rb");
    if (!f) return NULL;
    uint8_t* p = malloc((size_t)sz + 1);
    if (p && fread(p, 1, (size_t)sz, f) != (size_t)sz) free(p), p = NULL;
    fclose(f);
    if (p) p[sz] = 0, *n = (size_t)sz;
    return p;
}
static bool xp_json(const char* path, JsonDoc* doc, uint8_t** text) {
    size_t n = 0;
    char err[160];
    *text = xp_read(path, &n);
    if (!*text) return false;
    if (!json_parse((const char*)*text, n, doc, err, sizeof err)) return free(*text), *text = NULL, false;
    return true;
}
static bool xp_ends(const char* s, const char* tail) {
    size_t n = strlen(s), t = strlen(tail);
    if (n < t) return false;
    for (size_t i = 0; i < t; i++)
        if (tolower((unsigned char)s[n - t + i]) != tolower((unsigned char)tail[i])) return false;
    return true;
}
// "<vpath's file without its extension>"
static void xp_stem(const char* vpath, char* out, size_t cap) {
    const char* b = strrchr(vpath, '/');
    snprintf(out, cap, "%s", b ? b + 1 : vpath);
    char* dot = strrchr(out, '.');
    if (dot) *dot = 0;
}
// The model's folder: the first folder above the asset with a manifest (else two levels up: "<folder>/<Sub>/<file>")
static void xp_model(Xp* x) {
    char v[512], fallback[512] = "";
    snprintf(v, sizeof v, "%s", x->vpath);
    for (int up = 0; up < 8; up++) {
        char* sl = strrchr(v, '/');
        if (!sl || sl == v) break;
        *sl = 0;
        if (up == 1) snprintf(fallback, sizeof fallback, "%s", v);
        char man[TLINK_PATH_MAX], err[128];
        if (tlink_manifest_disk(x->content, v, man, sizeof man) && tlink_file_exists(man)) {
            snprintf(x->folder, sizeof x->folder, "%s", v);
            x->have_st = tlink_store_load(man, &x->st, err, sizeof err);
            return;
        }
    }
    snprintf(x->folder, sizeof x->folder, "%s", fallback[0] ? fallback : "/Content");
}

// ---- Math: column-major 4x4 (the importer's layout) ------------------------------------------------------------------
typedef struct Xm { float m[16]; } Xm;
static Xm xm_id(void) {
    Xm r = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
    return r;
}
static Xm xm_mul(const Xm* a, const Xm* b) {
    Xm r;
    for (int c = 0; c < 4; c++)
        for (int k = 0; k < 4; k++) {
            float s = 0.0f;
            for (int j = 0; j < 4; j++) s += a->m[j * 4 + k] * b->m[c * 4 + j];
            r.m[c * 4 + k] = s;
        }
    return r;
}
static void xm_point(const Xm* a, const float p[3], float o[3]) {
    for (int k = 0; k < 3; k++) o[k] = a->m[k] * p[0] + a->m[4 + k] * p[1] + a->m[8 + k] * p[2] + a->m[12 + k];
}
static Xm xm_inv(const Xm* a) { // affine
    const float* m = a->m;
    float c00 = m[5] * m[10] - m[6] * m[9], c01 = m[6] * m[8] - m[4] * m[10], c02 = m[4] * m[9] - m[5] * m[8];
    float det = m[0] * c00 + m[1] * c01 + m[2] * c02;
    float id = fabsf(det) > 1e-20f ? 1.0f / det : 0.0f;
    Xm r = xm_id();
    r.m[0] = c00 * id, r.m[4] = c01 * id, r.m[8] = c02 * id;
    r.m[1] = (m[2] * m[9] - m[1] * m[10]) * id, r.m[5] = (m[0] * m[10] - m[2] * m[8]) * id, r.m[9] = (m[1] * m[8] - m[0] * m[9]) * id;
    r.m[2] = (m[1] * m[6] - m[2] * m[5]) * id, r.m[6] = (m[2] * m[4] - m[0] * m[6]) * id, r.m[10] = (m[0] * m[5] - m[1] * m[4]) * id;
    for (int k = 0; k < 3; k++) r.m[12 + k] = -(r.m[k] * m[12] + r.m[4 + k] * m[13] + r.m[8 + k] * m[14]);
    return r;
}
// t[3], q (x y z w), s[3] -> T * R * S
static Xm xm_trs(const float t[3], const float q[4], const float s[3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3], l = sqrtf(x * x + y * y + z * z + w * w);
    if (l < 1e-12f) x = y = z = 0.0f, w = 1.0f;
    else x /= l, y /= l, z /= l, w /= l;
    Xm r = xm_id();
    r.m[0] = (1 - 2 * (y * y + z * z)) * s[0], r.m[1] = 2 * (x * y + z * w) * s[0], r.m[2] = 2 * (x * z - y * w) * s[0];
    r.m[4] = 2 * (x * y - z * w) * s[1], r.m[5] = (1 - 2 * (x * x + z * z)) * s[1], r.m[6] = 2 * (y * z + x * w) * s[1];
    r.m[8] = 2 * (x * z + y * w) * s[2], r.m[9] = 2 * (y * z - x * w) * s[2], r.m[10] = (1 - 2 * (x * x + y * y)) * s[2];
    r.m[12] = t[0], r.m[13] = t[1], r.m[14] = t[2];
    return r;
}
// out: t[3], r[4] (x y z w), s[3] (the wire's sample order)
static void xm_split(const Xm* a, float out[10]) {
    float c[3][3], s[3];
    for (int i = 0; i < 3; i++) {
        s[i] = sqrtf(a->m[i * 4] * a->m[i * 4] + a->m[i * 4 + 1] * a->m[i * 4 + 1] + a->m[i * 4 + 2] * a->m[i * 4 + 2]);
        for (int k = 0; k < 3; k++) c[i][k] = s[i] > 1e-12f ? a->m[i * 4 + k] / s[i] : (i == k ? 1.0f : 0.0f);
    }
    float det = c[0][0] * (c[1][1] * c[2][2] - c[1][2] * c[2][1]) - c[1][0] * (c[0][1] * c[2][2] - c[0][2] * c[2][1]) +
                c[2][0] * (c[0][1] * c[1][2] - c[0][2] * c[1][1]);
    if (det < 0.0f) {
        s[0] = -s[0];
        for (int k = 0; k < 3; k++) c[0][k] = -c[0][k];
    }
    float m00 = c[0][0], m11 = c[1][1], m22 = c[2][2], q[4];
    float tr = m00 + m11 + m22;
    if (tr > 0.0f) {
        float k = sqrtf(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * k, q[0] = (c[1][2] - c[2][1]) / k, q[1] = (c[2][0] - c[0][2]) / k, q[2] = (c[0][1] - c[1][0]) / k;
    } else if (m00 > m11 && m00 > m22) {
        float k = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q[3] = (c[1][2] - c[2][1]) / k, q[0] = 0.25f * k, q[1] = (c[1][0] + c[0][1]) / k, q[2] = (c[2][0] + c[0][2]) / k;
    } else if (m11 > m22) {
        float k = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q[3] = (c[2][0] - c[0][2]) / k, q[0] = (c[1][0] + c[0][1]) / k, q[1] = 0.25f * k, q[2] = (c[2][1] + c[1][2]) / k;
    } else {
        float k = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q[3] = (c[0][1] - c[1][0]) / k, q[0] = (c[2][0] + c[0][2]) / k, q[1] = (c[2][1] + c[1][2]) / k, q[2] = 0.25f * k;
    }
    out[0] = a->m[12], out[1] = a->m[13], out[2] = a->m[14];
    memcpy(out + 3, q, 16);
    memcpy(out + 7, s, 12);
}
static void point_to_tl(const float p[3], float o[3]) { o[0] = p[0] * 0.01f, o[1] = -p[1] * 0.01f, o[2] = p[2] * 0.01f; }
// An Engine local transform in the Tlender's space (C^-1 M C: the translation in meters, the turn mirrored in Y)
static void xf_to_tl(const float t[3], const float q[4], const float s[3], float out[10]) {
    point_to_tl(t, out);
    out[3] = -q[0], out[4] = q[1], out[5] = -q[2], out[6] = q[3];
    memcpy(out + 7, s, 12);
}
// ... a root's: relative to the skeleton node (inv_world)
static void xf_root_to_tl(const Xm* inv_world, const float t[3], const float q[4], const float s[3], float out[10]) {
    float v[10];
    xf_to_tl(t, q, s, v);
    Xm l = xm_trs(v, v + 3, v + 7), r = xm_mul(inv_world, &l);
    xm_split(&r, out);
}

// ---- The kept blobs ("<folder>/.tlink/source/<id>.rasset": what the Tlender's mesh was) ------------------------------
typedef struct Kept {
    uint8_t* d;
    size_t n;
    const char* str;
    size_t nstr;
    const uint8_t *node, *mesh, *skel, *matl;
    size_t node_sz, mesh_sz, skel_sz, matl_sz;
    uint32_t node_n, mesh_n, skel_n, matl_n;
} Kept;
static const void* kept_at(const Kept* k, uint64_t off, uint64_t len) { return off && off <= k->n && len <= k->n - off ? k->d + off : NULL; }
static const char* kept_str(const Kept* k, uint32_t off) { return off < k->nstr && memchr(k->str + off, 0, k->nstr - off) ? k->str + off : ""; }
static void kept_free(Kept* k) {
    free(k->d);
    memset(k, 0, sizeof *k);
}
static bool kept_load(const char* path, Kept* k) {
    memset(k, 0, sizeof *k);
    k->d = xp_read(path, &k->n);
    char err[160];
    if (!k->d || !tlink_rasset_partial_header_ok(k->d, k->n, err, sizeof err)) return kept_free(k), false;
    XrHeader h;
    memcpy(&h, k->d, sizeof h);
    if (h.chunk_count > 64 || sizeof h + (size_t)h.chunk_count * sizeof(XrChunk) > k->n) return kept_free(k), false;
    for (uint32_t i = 0; i < h.chunk_count; i++) {
        XrChunk c;
        memcpy(&c, k->d + sizeof h + sizeof c * i, sizeof c);
        if (c.offset > k->n || c.size > k->n - c.offset) return kept_free(k), false;
        const uint8_t* p = k->d + c.offset;
        if (!memcmp(c.tag, "STR ", 4)) k->str = (const char*)p, k->nstr = (size_t)c.size;
        size_t sz = c.count ? (size_t)(c.size / c.count) : 0;
        if (!memcmp(c.tag, "NODE", 4) && sz >= sizeof(XrNode)) k->node = p, k->node_sz = sz, k->node_n = c.count;
        if (!memcmp(c.tag, "MESH", 4) && sz >= sizeof(XrMesh)) k->mesh = p, k->mesh_sz = sz, k->mesh_n = c.count;
        if (!memcmp(c.tag, "SKEL", 4) && sz >= sizeof(XrSkeleton)) k->skel = p, k->skel_sz = sz, k->skel_n = c.count;
        if (!memcmp(c.tag, "MATL", 4) && sz >= sizeof(XrMaterial)) k->matl = p, k->matl_sz = sz, k->matl_n = c.count;
    }
    return true;
}
// The skeleton node's world (its chain) and name
static Xm kept_world(const Kept* k, uint32_t skel, const char** name) {
    Xm w = xm_id();
    int at = -1;
    for (uint32_t i = 0; i < k->node_n && at < 0; i++) {
        XrNode n;
        memcpy(&n, k->node + k->node_sz * i, sizeof n);
        if (n.kind == XR_SKELETON && n.ref == (int32_t)skel) at = (int)i;
    }
    for (int i = at, d = 0; i >= 0 && (uint32_t)i < k->node_n && d < 4096; d++) {
        XrNode n;
        memcpy(&n, k->node + k->node_sz * (size_t)i, sizeof n);
        if (i == at && name) *name = kept_str(k, n.name);
        Xm l = xm_trs(n.t, n.r, n.s);
        w = xm_mul(&l, &w);
        i = n.parent;
    }
    return w;
}

// ---- Bone names: the Skeletal Mesh's (after the dev's rules) <-> the Tlender's (the kept skeleton) -------------------
typedef struct NameMap {
    uint32_t* h; // open addressing over mesh bone names: index + 1
    uint32_t cap;
    const SkelMesh* m;
} NameMap;
static uint32_t str_hash(const char* s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h;
}
static bool names_init(NameMap* n, const SkelMesh* m) {
    n->m = m, n->cap = 64;
    while (n->cap < m->nbones * 2u + 8u) n->cap <<= 1;
    n->h = calloc(n->cap, sizeof(uint32_t));
    if (!n->h) return false;
    for (uint32_t b = 0; b < m->nbones; b++) {
        uint32_t i = str_hash(m->bones[b].name) & (n->cap - 1);
        while (n->h[i]) i = (i + 1) & (n->cap - 1);
        n->h[i] = b + 1;
    }
    return true;
}
static int names_find(const NameMap* n, const char* name) {
    uint32_t i = str_hash(name) & (n->cap - 1);
    while (n->h[i]) {
        if (!strcmp(n->m->bones[n->h[i] - 1].name, name)) return (int)n->h[i] - 1;
        i = (i + 1) & (n->cap - 1);
    }
    return -1;
}

typedef struct Skel {
    SkelMesh* m;
    char (*tl_name)[XT_BONE_NAME]; // per bone: the Tlender's name
    float* length;                 // m, per bone (0: unknown)
    uint8_t* known;                // the kept armature has it
    Xm world;                      // the skeleton node's (Tlender space)
    char node[256];                // its name
    bool kept;
    NameMap map;
} Skel;
static void skel_free(Skel* s) {
    tlink_rskm_free(s->m);
    free(s->tl_name), free(s->length), free(s->known), free(s->map.h);
    memset(s, 0, sizeof *s);
}
// How many of the mesh's bones a kept blob's skeleton names (after the rules)
static uint32_t kept_score(const Xp* x, const Kept* k, const NameMap* map) {
    if (!k->skel_n) return 0;
    XrSkeleton sk;
    memcpy(&sk, k->skel, sizeof sk);
    const XrBone* b = kept_at(k, sk.bones, (uint64_t)sk.bone_count * sizeof(XrBone));
    uint32_t score = 0;
    for (uint32_t i = 0; b && i < sk.bone_count; i++) {
        char ruled[ANIM_NAME];
        tlink_apply_rules(kept_str(k, b[i].name), x->set, ruled, sizeof ruled);
        score += names_find(map, ruled) >= 0;
    }
    return score;
}
// The Skeletal Mesh `s->m` seen as the Tlender's armature. prefer: the mesh asset whose kept blob comes first
static bool skel_tl(Xp* x, Skel* s, const char* prefer) {
    uint32_t nb = s->m->nbones;
    s->world = xm_id();
    s->tl_name = calloc(nb ? nb : 1, XT_BONE_NAME);
    s->length = calloc(nb ? nb : 1, sizeof(float));
    s->known = calloc(nb ? nb : 1, 1);
    if (!s->tl_name || !s->length || !s->known || !names_init(&s->map, s->m)) return xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
    snprintf(s->node, sizeof s->node, "Armature");
    Kept best = { 0 };
    uint32_t best_score = 0;
    for (int pass = 0; pass < 2; pass++)
        for (uint32_t i = 0; x->have_st && i < x->st.head.entry_count && !(best.d && best_score == nb); i++) {
            const TlinkStoreEntry* e = &x->st.entries[i];
            if (e->kind != TLINK_KIND_MESH) continue;
            bool mine = prefer && !strcmp(tlink_store_string(&x->st, e->asset), prefer);
            if (mine != (pass == 0)) continue;
            char path[TLINK_PATH_MAX];
            Kept k;
            if (!tlink_kept_blob_path(x->content, x->folder, e->item_id, tlink_store_string(&x->st, e->tl_name), path, sizeof path) || !kept_load(path, &k))
                continue;
            uint32_t sc = kept_score(x, &k, &s->map);
            if (sc > best_score) kept_free(&best), best = k, best_score = sc;
            else kept_free(&k);
        }
    for (uint32_t b = 0; b < nb; b++) snprintf(s->tl_name[b], XT_BONE_NAME, "%s", s->m->bones[b].name);
    if (best.d && best_score) {
        s->kept = true;
        const char* node = "";
        s->world = kept_world(&best, 0, &node);
        XrSkeleton sk;
        memcpy(&sk, best.skel, sizeof sk);
        if (!node[0]) node = kept_str(&best, sk.name);
        if (node[0]) snprintf(s->node, sizeof s->node, "%s", node);
        const XrBone* kb = kept_at(&best, sk.bones, (uint64_t)sk.bone_count * sizeof(XrBone));
        for (uint32_t i = 0; kb && i < sk.bone_count; i++) {
            const char* orig = kept_str(&best, kb[i].name);
            char ruled[ANIM_NAME];
            tlink_apply_rules(orig, x->set, ruled, sizeof ruled);
            int b = names_find(&s->map, ruled);
            if (b < 0 || s->known[b] || !tlink_name_valid(orig, XT_BONE_NAME)) continue;
            snprintf(s->tl_name[b], XT_BONE_NAME, "%s", orig);
            s->length[b] = kb[i].length;
            s->known[b] = 1;
        }
    }
    kept_free(&best);
    return true;
}
// NODE (the skeleton node) + SKEL of s into w; the node is node index `node_at` of `nodes`
static bool skel_write(Xp* x, Xw* w, const Skel* s, XrNode* node) {
    uint32_t nb = s->m->nbones;
    XrBone* b = calloc(nb ? nb : 1, sizeof *b);
    Xm* rest = malloc(sizeof(Xm) * (nb ? nb : 1));
    if (!b || !rest) {
        free(b), free(rest);
        return xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
    }
    Xm iw = xm_inv(&s->world);
    for (uint32_t i = 0; i < nb; i++) {
        const AnimBone* a = &s->m->bones[i];
        int p = a->parent;
        float v[10];
        if (p < 0) xf_root_to_tl(&iw, a->bind.t, a->bind.q, a->bind.s, v);
        else xf_to_tl(a->bind.t, a->bind.q, a->bind.s, v);
        Xm l = xm_trs(v, v + 3, v + 7);
        rest[i] = p >= 0 && p < (int)i ? xm_mul(&rest[p], &l) : l;
        Xm inv = xm_inv(&rest[i]);
        if (!tlink_name_valid(s->tl_name[i], XT_BONE_NAME)) {
            free(b), free(rest);
            return xp_fail(x, TLINK_ERR_BAD_NAME, "bone %u has a name the Tlender cannot take", i);
        }
        b[i].name = xw_str(w, s->tl_name[i]), b[i].parent = p;
        memcpy(b[i].t, v, 12), memcpy(b[i].r, v + 3, 16), memcpy(b[i].s, v + 7, 12);
        memcpy(b[i].inv_bind, inv.m, sizeof b[i].inv_bind);
        b[i].length = s->length[i];
        b[i].flags = 1u; // (deform)
    }
    for (uint32_t i = 0; i < nb; i++) { // a bone the Tlender never had: its first child's distance
        int p = s->m->bones[i].parent;
        if (p >= 0 && !(b[p].length > 0.0f)) b[p].length = sqrtf(b[i].t[0] * b[i].t[0] + b[i].t[1] * b[i].t[1] + b[i].t[2] * b[i].t[2]);
    }
    for (uint32_t i = 0; i < nb; i++)
        if (!(b[i].length > 1e-5f)) b[i].length = 0.1f;
    XrSkeleton sk = { xw_str(w, s->node), nb, 0 };
    sk.bones = xw_put(w, b, sizeof *b * nb);
    xw_chunk(w, "SKEL", 1, &sk, sizeof sk);
    float v[10];
    xm_split(&s->world, v);
    memset(node, 0, sizeof *node);
    node->name = sk.name, node->parent = -1, node->kind = XR_SKELETON, node->ref = 0;
    memcpy(node->t, v, 12), memcpy(node->r, v + 3, 16), memcpy(node->s, v + 7, 12);
    free(b), free(rest);
    return true;
}

// ---- The asset's geometry (LOD 0 of every slot) ----------------------------------------------------------------------
typedef struct Corner {
    float pos[3]; // cm, the Engine's
    float nrm[3];
    float uv[2];  // V up
    uint16_t joint[4];
    float weight[4];
} Corner;
typedef struct Geo {
    Corner* c;
    uint32_t n, cap;       // corners (3 per triangle, the Engine's winding)
    uint32_t nslot;
    uint32_t first[ANIM_MAX_SKINS], count[ANIM_MAX_SKINS], material[ANIM_MAX_SKINS];
    SkelMesh* sk; // a Skeletal Mesh's (NULL: static)
} Geo;
static void geo_free(Geo* g) {
    free(g->c);
    tlink_rskm_free(g->sk);
    memset(g, 0, sizeof *g);
}
static bool geo_section(Geo* g, const MeshBuilt* m, uint32_t material) {
    if (g->nslot >= ANIM_MAX_SKINS) return false;
    uint32_t ni = m->lods.count ? m->lods.index_count[0] : m->ni, first = m->lods.count ? m->lods.first_index[0] : 0;
    if ((uint64_t)first + ni > m->ni) return false;
    ni -= ni % 3;
    if ((uint64_t)g->n + ni > XT_MAX_INDICES + 3ull) return g->n = XT_MAX_INDICES + 3u, false;
    if (g->n + ni > g->cap) {
        uint32_t cap = (g->n + ni) * 2 + 64;
        Corner* c = realloc(g->c, sizeof *c * cap);
        if (!c) return false;
        g->c = c, g->cap = cap;
    }
    uint32_t k = g->nslot++;
    g->first[k] = g->n, g->material[k] = material;
    for (uint32_t t = 0; t + 2 < ni; t += 3) {
        uint32_t i0 = m->idx[first + t], i1 = m->idx[first + t + 1], i2 = m->idx[first + t + 2];
        if (i0 >= m->nv || i1 >= m->nv || i2 >= m->nv) continue;
        uint32_t id[3] = { i0, i1, i2 };
        for (int q = 0; q < 3; q++) {
            const GpuVertex* v = &m->v[id[q]];
            Corner* c = &g->c[g->n++];
            memset(c, 0, sizeof *c);
            memcpy(c->pos, v->pos, 12);
            model_oct_decode(v->normal_oct, c->nrm);
            c->uv[0] = v->uv[0], c->uv[1] = 1.0f - v->uv[1];
            if ((m->flags & RMESH_SKINNED) && m->skinw) {
                SkinInfl s;
                skin_unpack16(v->uv2, m->skinw[id[q]], &s);
                for (int j = 0; j < 4; j++)
                    if (s.w[j] && s.bone[j] != SKIN_BONE_NONE) c->joint[j] = s.bone[j], c->weight[j] = (float)s.w[j] / 255.0f;
            }
        }
    }
    g->count[k] = g->n - g->first[k];
    if (!g->count[k]) g->nslot--;
    return true;
}
static bool geo_load(Xp* x, Geo* g) {
    memset(g, 0, sizeof *g);
    char disk[TLINK_PATH_MAX];
    if (!tlink_disk_of(x->content, x->vpath, disk, sizeof disk) || !tlink_file_exists(disk)) return xp_fail(x, TLINK_ERR_NOT_FOUND, "the mesh asset is missing");
    MeshBuilt secs[RMESH_MAX_SECTIONS];
    bool ok = true;
    if (xp_ends(disk, ".rskm")) {
        g->sk = tlink_rskm_read(disk);
        if (!g->sk || !g->sk->nbones || !g->sk->nskins) return xp_fail(x, TLINK_ERR_BAD_FORMAT, "the Skeletal Mesh has no skins");
        char(*files)[TLINK_PATH_MAX] = calloc(ANIM_MAX_SKINS, TLINK_PATH_MAX);
        if (!files || tlink_rskm_skin_files(x->content, x->vpath, g->sk, files, ANIM_MAX_SKINS) != g->sk->nskins) {
            free(files);
            return xp_fail(x, TLINK_ERR_NOT_FOUND, "a skin of the Skeletal Mesh is missing");
        }
        for (uint32_t i = 0; ok && i < g->sk->nskins; i++) {
            memset(secs, 0, sizeof secs);
            uint32_t n = rmesh_read_all(files[i], secs, RMESH_MAX_SECTIONS, 1u << 25, XT_MAX_INDICES * 2);
            ok = n > 0 && geo_section(g, &secs[0], g->sk->skins[i].material);
            for (uint32_t k = 0; k < n; k++) mesh_built_free(&secs[k]);
        }
        free(files);
        if (g->sk->nparts) xp_note(x, "%u rigid parts are not sent", g->sk->nparts);
        if (g->sk->nmorphs) xp_note(x, "%u morph targets are not sent", g->sk->nmorphs);
        if (g->sk->nsockets) xp_note(x, "sockets are not sent");
    } else {
        memset(secs, 0, sizeof secs);
        uint32_t n = rmesh_read_all(disk, secs, RMESH_MAX_SECTIONS, 1u << 25, XT_MAX_INDICES * 2);
        uint32_t mats[RMESH_MAX_SECTIONS] = { 0 }, nm = 0;
        char side[TLINK_PATH_MAX + 16];
        const char* sl = strrchr(disk, '/');
        if (sl) {
            snprintf(side, sizeof side, "%.*s/.%s.mat", (int)(sl - disk), disk, sl + 1);
            FILE* f = re_fopen(side, "rb");
            unsigned h;
            while (f && nm < RMESH_MAX_SECTIONS && fscanf(f, "%x", &h) == 1) mats[nm++] = h;
            if (f) fclose(f);
        }
        ok = n > 0;
        for (uint32_t k = 0; ok && k < n; k++) ok = geo_section(g, &secs[k], mats[k]);
        for (uint32_t k = 0; k < n; k++) mesh_built_free(&secs[k]);
    }
    if (g->n > XT_MAX_INDICES) return xp_fail(x, TLINK_ERR_TOO_BIG, "more than %u indices: the Tlender's limit", XT_MAX_INDICES);
    if (!ok || !g->n) return xp_fail(x, TLINK_ERR_BAD_FORMAT, "the mesh could not be read");
    return true;
}

// ---- Welding ---------------------------------------------------------------------------------------------------------
// Distinct records of `size` bytes: out id by first appearance
typedef struct Weld {
    uint32_t* h;
    uint8_t* data;
    uint32_t cap, n, max;
    size_t size;
} Weld;
static bool weld_init(Weld* w, uint32_t max, size_t size) {
    memset(w, 0, sizeof *w);
    w->size = size, w->max = max, w->cap = 64;
    while (w->cap < max * 2u + 8u) w->cap <<= 1;
    w->h = calloc(w->cap, sizeof(uint32_t));
    w->data = malloc(size * (max ? max : 1));
    return w->h && w->data;
}
static void weld_free(Weld* w) { free(w->h), free(w->data); }
static uint32_t weld_add(Weld* w, const void* rec) {
    const uint8_t* p = rec;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < w->size; i++) h = (h ^ p[i]) * 16777619u;
    uint32_t i = h & (w->cap - 1);
    while (w->h[i]) {
        if (!memcmp(w->data + (size_t)(w->h[i] - 1) * w->size, rec, w->size)) return w->h[i] - 1;
        i = (i + 1) & (w->cap - 1);
    }
    if (w->n >= w->max) return 0;
    memcpy(w->data + (size_t)w->n * w->size, rec, w->size);
    w->h[i] = ++w->n;
    return w->n - 1;
}

// ---- Material names --------------------------------------------------------------------------------------------------
typedef struct MatFind {
    const char* dir_vpath;
    uint32_t hash;
    char name[TLINK_NAME_MAX];
} MatFind;
static void mat_find_file(void* user, const char* name) {
    MatFind* f = user;
    char v[900];
    if (f->name[0] || !xp_ends(name, ".rmat") || snprintf(v, sizeof v, "%s/%s", f->dir_vpath, name) >= (int)sizeof v) return;
    if (mat_vpath_hash(v) == f->hash) snprintf(f->name, sizeof f->name, "%.*s", (int)(strlen(name) - 5), name);
}
// The Tlender's name of a slot's material: the store's, else the asset's in Materials/, else "Slot<k>"
static void material_name(const Xp* x, uint32_t hash, uint32_t slot, char* out, size_t cap) {
    for (uint32_t i = 0; hash && x->have_st && i < x->st.head.entry_count; i++) {
        const TlinkStoreEntry* e = &x->st.entries[i];
        const char* a = tlink_store_string(&x->st, e->asset);
        if (e->kind == TLINK_KIND_MATERIAL && *a && mat_vpath_hash(a) == hash && *tlink_store_string(&x->st, e->tl_name)) {
            snprintf(out, cap, "%s", tlink_store_string(&x->st, e->tl_name));
            return;
        }
    }
    if (hash) {
        char dv[600], d[TLINK_PATH_MAX];
        snprintf(dv, sizeof dv, "%s/Materials", x->folder);
        MatFind f = { dv, hash, "" };
        if (tlink_disk_of(x->content, dv, d, sizeof d)) re_list_dir(d, mat_find_file, &f);
        if (f.name[0]) {
            snprintf(out, cap, "%s", f.name);
            return;
        }
    }
    // a material the Tlender has not sent yet: the slot of a kept mesh whose asset's place gives that hash
    for (uint32_t i = 0; hash && x->have_st && i < x->st.head.entry_count; i++) {
        const TlinkStoreEntry* e = &x->st.entries[i];
        char path[TLINK_PATH_MAX];
        Kept k;
        if (e->kind != TLINK_KIND_MESH ||
            !tlink_kept_blob_path(x->content, x->folder, e->item_id, tlink_store_string(&x->st, e->tl_name), path, sizeof path) || !kept_load(path, &k))
            continue;
        bool found = false;
        for (uint32_t q = 0; q < k.matl_n && !found; q++) {
            XrMaterial m;
            memcpy(&m, k.matl + k.matl_sz * q, sizeof m);
            char file[80], v[600];
            const char* nm = kept_str(&k, m.name);
            if (nm[0] && tlink_item_file_name(nm, TLINK_KIND_MATERIAL, x->set, file, sizeof file) &&
                tlink_asset_vpath(x->folder, TLINK_KIND_MATERIAL, file, false, NULL, v, sizeof v) && mat_vpath_hash(v) == hash)
                snprintf(out, cap, "%s", nm), found = true;
        }
        kept_free(&k);
        if (found) return;
    }
    snprintf(out, cap, "Slot%u", slot);
}

// ---- MESH (a new object) ---------------------------------------------------------------------------------------------
typedef struct VKey {
    uint32_t pos[3], nrm[3], uv[2];
    uint16_t joint[4];
    uint32_t weight[4];
} VKey;
_Static_assert(sizeof(VKey) == 56, "no padding in the welding key");

static bool export_mesh(Xp* x, const char* out_blob) {
    Geo g;
    Skel s = { 0 };
    Weld wp = { 0 }, wv = { 0 };
    Xw w = { 0 };
    bool ok = false;
    uint32_t *idx = NULL, *src = NULL;
    float *pos = NULL, *nrm = NULL, *uv = NULL, *wt = NULL;
    uint16_t* jn = NULL;
    if (!geo_load(x, &g)) goto done;
    if (g.nslot > XT_MAX_SLOTS) {
        xp_fail(x, TLINK_ERR_TOO_BIG, "%u material slots: the Tlender takes %u", g.nslot, XT_MAX_SLOTS);
        goto done;
    }
    bool skin = g.sk != NULL;
    if (skin) {
        s.m = g.sk, g.sk = NULL;
        if (!skel_tl(x, &s, x->vpath)) goto done;
    }
    if (!weld_init(&wp, g.n, 12) || !weld_init(&wv, g.n, sizeof(VKey))) {
        xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    idx = malloc(sizeof(uint32_t) * g.n), src = malloc(sizeof(uint32_t) * g.n);
    pos = malloc(12u * (size_t)g.n), nrm = malloc(12u * (size_t)g.n), uv = malloc(8u * (size_t)g.n);
    wt = calloc(g.n, 16), jn = calloc(g.n, 8);
    if (!idx || !src || !pos || !nrm || !uv || !wt || !jn || !xw_init(&w)) {
        xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    XrSubmesh sm[ANIM_MAX_SKINS];
    XrMaterial mt[ANIM_MAX_SKINS];
    uint32_t ni = 0, nsm = 0, folded = 0;
    float mn[3] = { 1e30f, 1e30f, 1e30f }, mx[3] = { -1e30f, -1e30f, -1e30f };
    for (uint32_t k = 0; k < g.nslot; k++) {
        uint32_t first = ni;
        for (uint32_t t = g.first[k]; t + 2 < g.first[k] + g.count[k]; t += 3) {
            static const int ORDER[3] = { 0, 2, 1 }; // (mirrored back: the winding reversed)
            float p[3][3];
            uint32_t sid[3];
            for (int q = 0; q < 3; q++) {
                point_to_tl(g.c[t + ORDER[q]].pos, p[q]);
                for (int a = 0; a < 3; a++) p[q][a] += 0.0f; // (-0 and +0: one position)
                sid[q] = weld_add(&wp, p[q]);
            }
            if (sid[0] == sid[1] || sid[1] == sid[2] || sid[0] == sid[2]) {
                folded++; // (the Tlender would skip it: its topology must be the blob's)
                continue;
            }
            for (int q = 0; q < 3; q++) {
                const Corner* c = &g.c[t + ORDER[q]];
                float n3[3] = { c->nrm[0], -c->nrm[1], c->nrm[2] };
                VKey key;
                memset(&key, 0, sizeof key);
                memcpy(key.pos, p[q], 12), memcpy(key.nrm, n3, 12), memcpy(key.uv, c->uv, 8);
                if (skin)
                    for (int j = 0; j < 4; j++)
                        if (c->weight[j] > 0.0f && c->joint[j] < s.m->nbones) key.joint[j] = c->joint[j], memcpy(&key.weight[j], &c->weight[j], 4);
                uint32_t was = wv.n, v = weld_add(&wv, &key);
                if (v == was) {
                    memcpy(&pos[v * 3], p[q], 12), memcpy(&nrm[v * 3], n3, 12), memcpy(&uv[v * 2], c->uv, 8);
                    memcpy(&jn[v * 4], key.joint, 8), memcpy(&wt[v * 4], key.weight, 16);
                    src[v] = sid[q];
                    for (int a = 0; a < 3; a++) mn[a] = fminf(mn[a], p[q][a]), mx[a] = fmaxf(mx[a], p[q][a]);
                }
                idx[ni++] = v;
            }
        }
        if (ni == first) continue;
        char name[TLINK_NAME_MAX];
        material_name(x, g.material[k], k, name, sizeof name);
        sm[nsm].first_index = first, sm[nsm].index_count = ni - first, sm[nsm].material = (int32_t)nsm, sm[nsm].reserved = 0;
        XrMaterial* m = &mt[nsm++];
        memset(m, 0, sizeof *m);
        m->name = xw_str(&w, name);
        m->base_color[0] = m->base_color[1] = m->base_color[2] = 0.8f, m->base_color[3] = 1.0f;
        m->roughness = 0.5f, m->ior = 1.5f;
        for (int q = 0; q < XR_TEX_COUNT; q++) m->tex[q] = -1;
    }
    if (folded) xp_note(x, "%u folded triangles left out", folded);
    uint32_t nv = wv.n;
    if (!ni || nv < 3) {
        xp_fail(x, TLINK_ERR_BAD_FORMAT, "the mesh has no triangle to send");
        goto done;
    }
    if (nv > XT_MAX_VERTS) {
        xp_fail(x, TLINK_ERR_TOO_BIG, "%u vertices: the Tlender takes %u", nv, XT_MAX_VERTS);
        goto done;
    }
    XrNode node[2];
    memset(node, 0, sizeof node);
    uint32_t nnode = 1;
    if (skin) {
        if (!skel_write(x, &w, &s, &node[1])) goto done;
        nnode = 2;
    }
    node[0].name = xw_str(&w, x->begin->name), node[0].parent = -1, node[0].kind = XR_MESH_NODE, node[0].ref = 0;
    node[0].r[3] = 1.0f, node[0].s[0] = node[0].s[1] = node[0].s[2] = 1.0f;
    XrMesh m;
    memset(&m, 0, sizeof m);
    m.name = node[0].name, m.vertex_count = nv, m.index_count = ni, m.submesh_count = nsm;
    m.skeleton = skin ? 0 : -1, m.flags = XR_NORMALS | XR_UVS | (skin ? XR_SKIN : 0);
    m.positions = xw_put(&w, pos, 12u * (size_t)nv), m.normals = xw_put(&w, nrm, 12u * (size_t)nv), m.uvs = xw_put(&w, uv, 8u * (size_t)nv);
    if (skin) m.joints = xw_put(&w, jn, 8u * (size_t)nv), m.weights = xw_put(&w, wt, 16u * (size_t)nv);
    m.indices = xw_put(&w, idx, 4u * (size_t)ni), m.source = xw_put(&w, src, 4u * (size_t)nv);
    m.submeshes = xw_put(&w, sm, sizeof sm[0] * nsm);
    Xm id = xm_id(); // (positions in the Tlender's world: the armature's space is the node's, its world inverted below)
    if (skin) id = xm_inv(&s.world);
    memcpy(m.bind, id.m, sizeof m.bind);
    memcpy(m.bounds_min, mn, 12), memcpy(m.bounds_max, mx, 12);
    xw_chunk(&w, "NODE", nnode, node, sizeof node[0] * nnode);
    xw_chunk(&w, "MESH", 1, &m, sizeof m);
    xw_chunk(&w, "MATL", nsm, mt, sizeof mt[0] * nsm);
    ok = xp_finish(x, &w, out_blob);
    if (ok) x->begin->flags |= TLINK_SEND_AS_NEW;
done:
    free(idx), free(src), free(pos), free(nrm), free(uv), free(wt), free(jn);
    weld_free(&wp), weld_free(&wv);
    xw_free(&w);
    skel_free(&s);
    geo_free(&g);
    return ok;
}

// ---- UV --------------------------------------------------------------------------------------------------------------
#define UV_CELL 0.02f // cm
#define UV_TOL 0.005f
typedef struct PosSet { // positions equal within UV_TOL -> a class id
    uint32_t *head, *next;
    float* p;
    uint32_t cap, n;
} PosSet;
static uint32_t cell_hash(int32_t a, int32_t b, int32_t c) {
    uint32_t h = (uint32_t)a * 73856093u ^ (uint32_t)b * 19349663u ^ (uint32_t)c * 83492791u;
    return h ^ (h >> 16);
}
static int pos_find(const PosSet* s, const float p[3]) {
    int32_t lo[3], hi[3];
    for (int a = 0; a < 3; a++) lo[a] = (int32_t)floorf((p[a] - UV_TOL) / UV_CELL), hi[a] = (int32_t)floorf((p[a] + UV_TOL) / UV_CELL);
    for (int32_t i = lo[0]; i <= hi[0]; i++)
        for (int32_t j = lo[1]; j <= hi[1]; j++)
            for (int32_t k = lo[2]; k <= hi[2]; k++)
                for (uint32_t e = s->head[cell_hash(i, j, k) & (s->cap - 1)]; e; e = s->next[e - 1]) {
                    const float* q = &s->p[(e - 1) * 3];
                    if (fabsf(q[0] - p[0]) <= UV_TOL && fabsf(q[1] - p[1]) <= UV_TOL && fabsf(q[2] - p[2]) <= UV_TOL) return (int)e - 1;
                }
    return -1;
}
static uint32_t pos_add(PosSet* s, const float p[3]) {
    int at = pos_find(s, p);
    if (at >= 0) return (uint32_t)at;
    uint32_t b = cell_hash((int32_t)floorf(p[0] / UV_CELL), (int32_t)floorf(p[1] / UV_CELL), (int32_t)floorf(p[2] / UV_CELL)) & (s->cap - 1);
    memcpy(&s->p[s->n * 3], p, 12);
    s->next[s->n] = s->head[b];
    s->head[b] = ++s->n;
    return s->n - 1;
}
// A triangle's classes turned so the smallest is first (the winding kept); *rot: where it started
static void tri_turn(const uint32_t in[3], uint32_t out[3], int* rot) {
    int r = 0;
    for (int q = 1; q < 3; q++)
        if (in[q] < in[r] || (in[q] == in[r] && in[(q + 1) % 3] < in[(r + 1) % 3])) r = q;
    for (int q = 0; q < 3; q++) out[q] = in[(r + q) % 3];
    *rot = r;
}
typedef struct UvKey { uint32_t v, uv[2]; } UvKey;

static bool export_uv(Xp* x, const char* out_blob) {
    Geo g = { 0 };
    Kept k = { 0 };
    PosSet ps = { 0 };
    Weld wv = { 0 };
    Xw w = { 0 };
    bool ok = false;
    uint32_t *cls = NULL, *head = NULL, *next = NULL, *tri = NULL, *nidx = NULL, *nsrc = NULL;
    uint8_t* used = NULL;
    float *cuv = NULL, *npos = NULL, *nnrm = NULL, *nuv = NULL;
    // the mesh item this UV belongs to: its kept blob is the Tlender's topology
    char path[TLINK_PATH_MAX] = "";
    for (int pass = 0; pass < 2 && !k.d; pass++)
        for (uint32_t i = 0; x->have_st && i < x->st.head.entry_count && !k.d; i++) {
            const TlinkStoreEntry* e = &x->st.entries[i];
            if (e->kind != TLINK_KIND_MESH) continue;
            const char* nm = tlink_store_string(&x->st, e->tl_name);
            bool match = pass == 0 ? x->begin->item_id && tlink_uv_item_id(e->item_id) == x->begin->item_id
                                   : !strcmp(tlink_store_string(&x->st, e->asset), x->vpath);
            if (match && tlink_kept_blob_path(x->content, x->folder, e->item_id, nm, path, sizeof path)) kept_load(path, &k);
        }
    if (!k.d || !k.mesh_n) {
        xp_fail(x, TLINK_ERR_INCOMPATIBLE, "the Tlender's mesh is not known: send the Mesh first");
        goto done;
    }
    XrMesh m;
    memcpy(&m, k.mesh, sizeof m);
    uint32_t nv = m.vertex_count, ni = m.index_count;
    const float* kpos = kept_at(&k, m.positions, 12ull * nv);
    const float* knrm = kept_at(&k, m.normals, 12ull * nv);
    const float* kuv = kept_at(&k, m.uvs, 8ull * nv);
    const uint32_t* kidx = kept_at(&k, m.indices, 4ull * ni);
    const uint32_t* ksrc = kept_at(&k, m.source, 4ull * nv);
    const XrSubmesh* ksm = kept_at(&k, m.submeshes, (uint64_t)m.submesh_count * sizeof(XrSubmesh));
    if (!kpos || !kidx || !ksrc || !ni || ni % 3 || ni > XT_MAX_INDICES) {
        xp_fail(x, TLINK_ERR_INCOMPATIBLE, "the kept mesh has no source map: send the Mesh first");
        goto done;
    }
    for (uint32_t i = 0; i < ni; i++)
        if (kidx[i] >= nv) {
            xp_fail(x, TLINK_ERR_BAD_FORMAT, "the kept mesh is damaged");
            goto done;
        }
    if (!geo_load(x, &g)) goto done;
    // the kept corners in the Engine's space, as the importer placed them
    Xm pose = xm_id();
    bool skin = (m.flags & XR_SKIN) && m.skeleton >= 0;
    if (skin) {
        Xm bind, world = kept_world(&k, (uint32_t)m.skeleton, NULL);
        memcpy(bind.m, m.bind, sizeof bind.m);
        pose = xm_mul(&world, &bind);
    }
    uint32_t nt = ni / 3;
    ps.cap = 64;
    while (ps.cap < nv * 2u) ps.cap <<= 1;
    ps.head = calloc(ps.cap, 4), ps.next = malloc(4u * (size_t)(nv ? nv : 1)), ps.p = malloc(12u * (size_t)(nv ? nv : 1));
    uint32_t tcap = 64;
    while (tcap < nt * 2u) tcap <<= 1;
    cls = malloc(4u * (size_t)(nv ? nv : 1)), head = calloc(tcap, 4), next = malloc(4u * (size_t)nt), tri = malloc(12u * (size_t)nt);
    used = calloc(nt, 1), cuv = malloc(8u * (size_t)ni);
    if (!ps.head || !ps.next || !ps.p || !cls || !head || !next || !tri || !used || !cuv) {
        xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    for (uint32_t i = 0; i < nv; i++) {
        float p[3], e[3];
        if (skin) xm_point(&pose, &kpos[i * 3], p);
        else memcpy(p, &kpos[i * 3], 12);
        e[0] = p[0] * 100.0f, e[1] = -p[1] * 100.0f, e[2] = p[2] * 100.0f;
        cls[i] = pos_add(&ps, e);
    }
    uint32_t need = 0;
    for (uint32_t t = nt; t-- > 0;) { // (backwards: each chain comes out in the triangles' order)
        uint32_t in[3] = { cls[kidx[t * 3]], cls[kidx[t * 3 + 1]], cls[kidx[t * 3 + 2]] };
        int rot;
        tri_turn(in, &tri[t * 3], &rot);
        uint32_t h = cell_hash((int32_t)tri[t * 3], (int32_t)tri[t * 3 + 1], (int32_t)tri[t * 3 + 2]) & (tcap - 1);
        next[t] = head[h], head[h] = t + 1;
        need += in[0] != in[1] && in[1] != in[2] && in[0] != in[2];
    }
    for (uint32_t i = 0; i < ni; i++) {
        if (kuv) memcpy(&cuv[i * 2], &kuv[kidx[i] * 2], 8);
        else cuv[i * 2] = cuv[i * 2 + 1] = 0.0f;
    }
    uint32_t matched = 0;
    for (uint32_t r = 0; r + 2 < g.n; r += 3) {
        // (the importer mirrored the winding: the Engine's corners 0, 2, 1 are the Tlender's 0, 1, 2)
        static const int ORDER[3] = { 0, 2, 1 };
        uint32_t in[3], key[3];
        int rr;
        bool found = true;
        for (int q = 0; q < 3 && found; q++) {
            int c = pos_find(&ps, g.c[r + ORDER[q]].pos);
            if (c < 0) found = false;
            else in[q] = (uint32_t)c;
        }
        uint32_t t = 0;
        if (found) {
            tri_turn(in, key, &rr);
            for (t = head[cell_hash((int32_t)key[0], (int32_t)key[1], (int32_t)key[2]) & (tcap - 1)]; t; t = next[t - 1])
                if (!used[t - 1] && !memcmp(&tri[(t - 1) * 3], key, 12)) break;
        }
        if (!found || !t) {
            if (found && (in[0] == in[1] || in[1] == in[2] || in[0] == in[2])) continue;
            xp_fail(x, TLINK_ERR_INCOMPATIBLE, "the mesh topology differs from the Tlender's: a UV only goes back to the same mesh");
            goto done;
        }
        t--;
        used[t] = 1;
        uint32_t kin[3] = { cls[kidx[t * 3]], cls[kidx[t * 3 + 1]], cls[kidx[t * 3 + 2]] }, kk[3];
        int kr;
        tri_turn(kin, kk, &kr);
        for (int q = 0; q < 3; q++) {
            uint32_t corner = t * 3 + (uint32_t)((kr + q) % 3);
            const float* u = g.c[r + ORDER[(rr + q) % 3]].uv;
            if (fabsf(u[0] - cuv[corner * 2]) > 2e-6f || fabsf(u[1] - cuv[corner * 2 + 1]) > 2e-6f) memcpy(&cuv[corner * 2], u, 8);
        }
        matched += kin[0] != kin[1] && kin[1] != kin[2] && kin[0] != kin[2];
    }
    if (matched != need) {
        xp_fail(x, TLINK_ERR_INCOMPATIBLE, "the mesh topology differs from the Tlender's (%u of %u triangles)", matched, need);
        goto done;
    }
    // the kept triangles in their order, a vertex per (Tlender vertex of the file, UV)
    nidx = malloc(4u * (size_t)ni), nsrc = malloc(4u * (size_t)ni), npos = malloc(12u * (size_t)ni), nnrm = calloc(ni, 12), nuv = malloc(8u * (size_t)ni);
    if (!nidx || !nsrc || !npos || !nnrm || !nuv || !weld_init(&wv, ni, sizeof(UvKey)) || !xw_init(&w)) {
        xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    for (uint32_t i = 0; i < ni; i++) {
        UvKey key = { kidx[i], { 0, 0 } };
        memcpy(key.uv, &cuv[i * 2], 8);
        uint32_t was = wv.n, v = weld_add(&wv, &key);
        if (v == was) {
            memcpy(&npos[v * 3], &kpos[kidx[i] * 3], 12);
            if (knrm) memcpy(&nnrm[v * 3], &knrm[kidx[i] * 3], 12);
            memcpy(&nuv[v * 2], &cuv[i * 2], 8);
            nsrc[v] = ksrc[kidx[i]];
        }
        nidx[i] = v;
    }
    XrNode node;
    memset(&node, 0, sizeof node);
    node.name = xw_str(&w, x->begin->name), node.parent = -1, node.kind = XR_MESH_NODE, node.ref = 0;
    node.r[3] = 1.0f, node.s[0] = node.s[1] = node.s[2] = 1.0f;
    XrMesh o;
    memset(&o, 0, sizeof o);
    o.name = node.name, o.vertex_count = wv.n, o.index_count = ni, o.skeleton = -1, o.flags = XR_UVS | (knrm ? XR_NORMALS : 0);
    o.positions = xw_put(&w, npos, 12u * (size_t)wv.n);
    if (knrm) o.normals = xw_put(&w, nnrm, 12u * (size_t)wv.n);
    o.uvs = xw_put(&w, nuv, 8u * (size_t)wv.n), o.indices = xw_put(&w, nidx, 4u * (size_t)ni), o.source = xw_put(&w, nsrc, 4u * (size_t)wv.n);
    if (ksm && m.submesh_count && m.submesh_count <= XT_MAX_SLOTS) {
        XrSubmesh sm[XT_MAX_SLOTS];
        for (uint32_t i = 0; i < m.submesh_count; i++) sm[i] = ksm[i], sm[i].material = -1;
        o.submesh_count = m.submesh_count, o.submeshes = xw_put(&w, sm, sizeof sm[0] * m.submesh_count);
    }
    memcpy(o.bind, xm_id().m, sizeof o.bind);
    xw_chunk(&w, "NODE", 1, &node, sizeof node);
    xw_chunk(&w, "MESH", 1, &o, sizeof o);
    ok = xp_finish(x, &w, out_blob);
    if (ok) x->begin->flags |= TLINK_SEND_UV_ONLY;
done:
    free(cls), free(head), free(next), free(tri), free(used), free(cuv), free(nidx), free(nsrc), free(npos), free(nnrm), free(nuv);
    free(ps.head), free(ps.next), free(ps.p);
    weld_free(&wv);
    xw_free(&w);
    kept_free(&k);
    geo_free(&g);
    return ok;
}

// ---- ANIMATION -------------------------------------------------------------------------------------------------------
typedef struct SkelPick {
    const Xp* x;
    const char* want;          // the sequence's "skeleton"
    const char (*bone)[ANIM_NAME];
    uint32_t nbone;
    char dir_vpath[600];
    char vpath[600];
    SkelMesh* best;
    uint32_t score;
    bool named;
} SkelPick;
static void pick_try(SkelPick* p, const char* vpath) {
    char d[TLINK_PATH_MAX];
    if (!tlink_disk_of(p->x->content, vpath, d, sizeof d) || !tlink_file_exists(d)) return;
    SkelMesh* m = tlink_rskm_read(d);
    NameMap map = { 0 };
    if (!m || !names_init(&map, m)) {
        tlink_rskm_free(m);
        return;
    }
    uint32_t score = 0;
    for (uint32_t i = 0; i < p->nbone; i++) score += names_find(&map, p->bone[i]) >= 0;
    free(map.h);
    bool named = p->want[0] && !strcmp(m->name, p->want);
    if (score && (!p->best || (named && !p->named) || (named == p->named && score > p->score))) {
        tlink_rskm_free(p->best);
        p->best = m, p->score = score, p->named = named;
        snprintf(p->vpath, sizeof p->vpath, "%s", vpath);
    } else tlink_rskm_free(m);
}
static void pick_file(void* user, const char* name) {
    SkelPick* p = user;
    char v[900];
    if (xp_ends(name, ".rskm") && !strstr(name, "_tlender") && snprintf(v, sizeof v, "%s/%s", p->dir_vpath, name) < 600) pick_try(p, v);
}

static void quat_mul(const float a[4], const float b[4], float o[4]) { // x y z w (anim.c's)
    float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    float y = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    float z = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    o[0] = x, o[1] = y, o[2] = z, o[3] = w;
}
static void quat_norm(float q[4]) {
    float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l < 1e-12f) q[0] = q[1] = q[2] = 0.0f, q[3] = 1.0f;
    else for (int i = 0; i < 4; i++) q[i] /= l;
}
typedef struct BKey { int bone; float time, q[4]; } BKey;
// The bone keys' turn of a bone at t (anim_keys.inc bk_offset: eased between the keys around t, held past them)
static bool bkey_offset(const BKey* k, uint32_t n, int bone, float t, float q[4]) {
    const BKey *a = NULL, *b = NULL;
    for (uint32_t i = 0; i < n; i++) {
        if (k[i].bone != bone) continue;
        if (k[i].time <= t) {
            if (!a || k[i].time >= a->time) a = &k[i];
        } else if (!b || k[i].time < b->time) b = &k[i];
    }
    if (!a && !b) return false;
    if (!a) a = b;
    if (!b) b = a;
    float u = b->time > a->time ? (t - a->time) / (b->time - a->time) : 0.0f;
    u = fminf(fmaxf(u, 0.0f), 1.0f);
    u = u * u * (3.0f - 2.0f * u);
    float dot = a->q[0] * b->q[0] + a->q[1] * b->q[1] + a->q[2] * b->q[2] + a->q[3] * b->q[3];
    for (int i = 0; i < 4; i++) q[i] = a->q[i] + ((dot < 0.0f ? -b->q[i] : b->q[i]) - a->q[i]) * u;
    quat_norm(q);
    return true;
}

static bool export_anim(Xp* x, const char* out_blob) {
    char disk[TLINK_PATH_MAX];
    JsonDoc doc;
    uint8_t* text = NULL;
    if (!tlink_disk_of(x->content, x->vpath, disk, sizeof disk) || !tlink_file_exists(disk)) return xp_fail(x, TLINK_ERR_NOT_FOUND, "the animation is missing");
    if (!xp_json(disk, &doc, &text)) return xp_fail(x, TLINK_ERR_BAD_FORMAT, "the animation cannot be read");
    Skel s = { 0 };
    Xw w = { 0 };
    bool ok = false;
    char(*tname)[ANIM_NAME] = NULL;
    int* track_of = NULL;
    uint8_t* keyed = NULL;
    XrTrack* tr = NULL;
    float* smp = NULL;
    BKey bk[ANIM_MAX_BONE_KEYS];
    uint32_t nbk = 0;
    const JsonValue* tracks = json_get(&doc.root, "tracks");
    const JsonValue* jbk = json_get(&doc.root, "bone_keys");
    uint32_t nt = (uint32_t)json_len(tracks), nf = (uint32_t)json_get_int(&doc.root, "frames", 1);
    float fps = (float)json_get_num(&doc.root, "fps", 30.0);
    if (!(fps > 0.0f)) fps = 30.0f;
    if (nf < 1) nf = 1;
    if (nf > XT_MAX_FRAMES || fps > 1000.0f) {
        xp_fail(x, TLINK_ERR_TOO_BIG, "%u frames at %g fps: the Tlender takes %u frames, 1000 fps", nf, (double)fps, XT_MAX_FRAMES);
        goto done;
    }
    uint32_t nbkj = (uint32_t)json_len(jbk);
    if (nbkj > ANIM_MAX_BONE_KEYS) nbkj = ANIM_MAX_BONE_KEYS;
    if (!nt && !nbkj) {
        xp_fail(x, TLINK_ERR_INCOMPATIBLE, "the animation moves no bone: only bone tracks are sent");
        goto done;
    }
    if (nt > ANIM_BONE_LIMIT) {
        xp_fail(x, TLINK_ERR_TOO_BIG, "%u tracks", nt);
        goto done;
    }
    tname = calloc(nt + nbkj + 1, ANIM_NAME);
    if (!tname) {
        xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    for (uint32_t i = 0; i < nt; i++) snprintf(tname[i], ANIM_NAME, "%s", json_get_str(json_at(tracks, i), "bone", ""));
    for (uint32_t i = 0; i < nbkj; i++) snprintf(tname[nt + i], ANIM_NAME, "%s", json_get_str(json_at(jbk, i), "bone", ""));
    // the model's Skeletal Mesh: the one the sequence names, else the one with most of its bones
    SkelPick pk = { x, json_get_str(&doc.root, "skeleton", ""), (const char(*)[ANIM_NAME])tname, nt + nbkj, "", "", NULL, 0, false };
    for (uint32_t i = 0; x->have_st && i < x->st.head.entry_count; i++) {
        const TlinkStoreEntry* e = &x->st.entries[i];
        const char* a = tlink_store_string(&x->st, e->asset);
        if (e->kind == TLINK_KIND_MESH && xp_ends(a, ".rskm") && !(e->flags & TLINK_ENTRY_BESIDE)) pick_try(&pk, a);
    }
    if (!pk.best || (!pk.named && pk.score < nt)) {
        char dd[TLINK_PATH_MAX];
        snprintf(pk.dir_vpath, sizeof pk.dir_vpath, "%s/Mesh", x->folder);
        if (tlink_disk_of(x->content, pk.dir_vpath, dd, sizeof dd)) re_list_dir(dd, pick_file, &pk);
    }
    if (!pk.best) {
        xp_fail(x, TLINK_ERR_INCOMPATIBLE, "no Skeletal Mesh of the model has the animation's bones");
        goto done;
    }
    s.m = pk.best;
    if (!skel_tl(x, &s, pk.vpath)) goto done;
    uint32_t nb = s.m->nbones;
    track_of = malloc(sizeof(int) * nb), keyed = calloc(nb, 1);
    if (!track_of || !keyed) {
        xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    memset(track_of, 0xFF, sizeof(int) * nb);
    uint32_t missing = 0;
    for (uint32_t i = 0; i < nt; i++) {
        int b = names_find(&s.map, tname[i]);
        if (b < 0) missing++;
        else if (track_of[b] < 0) track_of[b] = (int)i, keyed[b] = 1;
    }
    for (uint32_t i = 0; i < nbkj; i++) {
        const JsonValue* o = json_at(jbk, i);
        int b = names_find(&s.map, json_get_str(o, "bone", ""));
        if (b < 0) continue;
        BKey* k = &bk[nbk++];
        k->bone = b, k->time = (float)json_get_num(o, "time", 0.0);
        k->q[0] = k->q[1] = k->q[2] = 0.0f, k->q[3] = 1.0f;
        json_get_floats(o, "q", k->q, 4);
        quat_norm(k->q);
        keyed[b] = 1;
    }
    uint32_t nk = 0, unknown = 0;
    for (uint32_t b = 0; b < nb; b++) nk += keyed[b], unknown += keyed[b] && s.kept && !s.known[b];
    if (!nk || (s.kept && (nk - unknown) * 2 < nk)) {
        xp_fail(x, TLINK_ERR_INCOMPATIBLE, "%u of %u moved bones are in the Tlender's armature: fewer than half", nk - unknown, nk);
        goto done;
    }
    if ((uint64_t)nk * nf * 40ull > XT_MAX_CHANNELS || (x->max_blob && (uint64_t)nk * nf * 40ull > x->max_blob)) {
        xp_fail(x, TLINK_ERR_TOO_BIG, "%u frames x %u bones: more than the Tlender takes", nf, nk);
        goto done;
    }
    if (missing) xp_note(x, "%u tracks of bones the Skeletal Mesh lacks left out", missing);
    if (unknown) xp_note(x, "%u bones are not in the Tlender's armature", unknown);
    if (json_len(json_get(&doc.root, "curves"))) xp_note(x, "morph curves are not sent");
    if (json_len(json_get(&doc.root, "notifies"))) xp_note(x, "notifies are not sent");
    tr = calloc(nk, sizeof *tr), smp = malloc(40u * (size_t)nf);
    if (!tr || !smp || !xw_init(&w)) {
        xp_fail(x, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    XrNode node;
    if (!skel_write(x, &w, &s, &node)) goto done;
    Xm iw = xm_inv(&s.world);
    uint32_t out = 0;
    for (uint32_t b = 0; b < nb; b++) {
        if (!keyed[b]) continue;
        const AnimBone* a = &s.m->bones[b];
        int ti = track_of[b];
        const JsonValue* rot = ti >= 0 ? json_get(json_at(tracks, (size_t)ti), "rot") : NULL;
        const JsonValue* pos = ti >= 0 ? json_get(json_at(tracks, (size_t)ti), "pos") : NULL;
        for (uint32_t f = 0; f < nf; f++) {
            float q[4], p[3], key[4];
            memcpy(q, a->bind.q, 16), memcpy(p, a->bind.t, 12);
            if (ti >= 0) {
                for (int c = 0; c < 4; c++) q[c] = (float)json_num(json_at(rot, (size_t)f * 4 + (size_t)c), c == 3 ? 1.0 : 0.0);
                for (int c = 0; c < 3; c++) p[c] = (float)json_num(json_at(pos, (size_t)f * 3 + (size_t)c), 0.0);
                quat_norm(q);
            }
            if (nbk && bkey_offset(bk, nbk, (int)b, (float)f / fps, key)) {
                float r[4];
                quat_mul(q, key, r);
                quat_norm(r);
                memcpy(q, r, 16);
            }
            float* v = &smp[(size_t)f * 10];
            if (a->parent < 0) xf_root_to_tl(&iw, p, q, a->bind.s, v);
            else xf_to_tl(p, q, a->bind.s, v);
            if (f && v[3] * v[-7] + v[4] * v[-6] + v[5] * v[-5] + v[6] * v[-4] < 0.0f)
                for (int c = 3; c < 7; c++) v[c] = -v[c];
        }
        uint32_t count = 1;
        for (uint32_t f = 1; f < nf && count == 1; f++)
            if (memcmp(&smp[(size_t)f * 10], smp, 40)) count = nf;
        tr[out].kind = XR_TRACK_BONE, tr[out].node = 0, tr[out].bone = b, tr[out].sample_count = count;
        tr[out].samples = xw_put(&w, smp, 40u * (size_t)count);
        out++;
    }
    XrAnim an = { xw_str(&w, x->begin->name), fps, 1, nf, 1, out, 0 };
    an.tracks = xw_put(&w, tr, sizeof *tr * out);
    xw_chunk(&w, "NODE", 1, &node, sizeof node);
    xw_chunk(&w, "ANIM", 1, &an, sizeof an);
    ok = xp_finish(x, &w, out_blob);
done:
    free(tname), free(track_of), free(keyed), free(tr), free(smp);
    xw_free(&w);
    skel_free(&s);
    json_free(&doc);
    free(text);
    return ok;
}

// ---- Images ----------------------------------------------------------------------------------------------------------
// The vpath of an image a material names (a "/Content/..." path, or a disk path inside Content)
static bool image_vpath(const char* content, const char* image, char* out, size_t cap) {
    char a[1024], c[TLINK_PATH_MAX];
    snprintf(a, sizeof a, "%s", image);
    snprintf(c, sizeof c, "%s", content);
    for (char* p = a; *p; p++)
        if (*p == '\\') *p = '/';
    for (char* p = c; *p; p++)
        if (*p == '\\') *p = '/';
    if (!strncmp(a, "/Content/", 9)) return (size_t)snprintf(out, cap, "%s", a) < cap;
    size_t n = strlen(c);
    if (strlen(a) <= n || a[n] != '/') return false;
    for (size_t i = 0; i < n; i++)
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)c[i])) return false;
    return (size_t)snprintf(out, cap, "/Content%s", a + n) < cap;
}
static bool same_vpath(const char* a, const char* b) {
    while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) a++, b++;
    return !*a && !*b;
}
typedef struct Space {
    const Xp* x;
    char dir[TLINK_PATH_MAX];
    int found; // -1 unknown, 0 sRGB, 1 Non-Color
} Space;
static void space_file(void* user, const char* name) {
    Space* s = user;
    char p[TLINK_PATH_MAX];
    if (s->found >= 0 || !xp_ends(name, ".rmat") || snprintf(p, sizeof p, "%s/%s", s->dir, name) >= (int)sizeof p) return;
    JsonDoc doc;
    uint8_t* t = NULL;
    if (!xp_json(p, &doc, &t)) return;
    const JsonValue* nodes = json_get(&doc.root, "nodes");
    for (size_t i = 0; i < json_len(nodes) && s->found < 0; i++) {
        const JsonValue* n = json_at(nodes, i);
        char v[1024];
        if (!image_vpath(s->x->content, json_get_str(n, "image", ""), v, sizeof v) || !same_vpath(v, s->x->vpath)) continue;
        s->found = (int)json_num(json_at(json_get(n, "props"), 2), 0.0) == IMAGE_COLORSPACE_NONCOLOR;
    }
    json_free(&doc);
    free(t);
}
// 1: Non-Color. As the model's materials read it; unused: by the map the file's name says
static uint32_t image_colorspace(const Xp* x) {
    Space s = { x, "", -1 };
    char dv[600];
    snprintf(dv, sizeof dv, "%s/Materials", x->folder);
    if (tlink_disk_of(x->content, dv, s.dir, sizeof s.dir)) re_list_dir(s.dir, space_file, &s);
    if (s.found >= 0) return (uint32_t)s.found;
    char stem[256], key[128];
    xp_stem(x->vpath, stem, sizeof stem);
    int slot = mat_map_slot(stem, key, sizeof key);
    return slot != MAT_MAP_NONE && slot != MAT_MAP_BASE && slot != MAT_MAP_EMIT;
}
static uint32_t crc32_of(uint32_t c, const uint8_t* p, size_t n) {
    static _Thread_local uint32_t t[256];
    static _Thread_local bool ready;
    if (!ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t v = i;
            for (int k = 0; k < 8; k++) v = v & 1 ? 0xEDB88320u ^ (v >> 1) : v >> 1;
            t[i] = v;
        }
        ready = true;
    }
    c = ~c;
    for (size_t i = 0; i < n; i++) c = t[(c ^ p[i]) & 255] ^ (c >> 8);
    return ~c;
}
static void be32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }
static bool png_chunk(FILE* f, const char* tag, const uint8_t* d, size_t n) {
    uint8_t h[8], c[4];
    be32(h, (uint32_t)n);
    memcpy(h + 4, tag, 4);
    be32(c, crc32_of(crc32_of(0, h + 4, 4), d, n));
    return fwrite(h, 1, 8, f) == 8 && (!n || fwrite(d, 1, n, f) == n) && fwrite(c, 1, 4, f) == 4;
}
static bool png_write_rgba(const char* path, const uint8_t* px, uint32_t w, uint32_t h) {
    size_t row = (size_t)w * 4, raw_n = (row + 1) * h, zn = 0;
    uint8_t* raw = malloc(raw_n);
    if (!raw) return false;
    for (uint32_t y = 0; y < h; y++) {
        raw[y * (row + 1)] = 0;
        memcpy(&raw[y * (row + 1) + 1], px + y * row, row);
    }
    uint8_t* z = re_deflate(raw, raw_n, &zn);
    free(raw);
    FILE* f = z && zn < 0x7FFFFFFFu ? re_fopen(path, "wb") : NULL;
    uint8_t ihdr[13] = { 0 };
    be32(ihdr, w), be32(ihdr + 4, h);
    ihdr[8] = 8, ihdr[9] = 6;
    bool ok = f && fwrite("\x89PNG\r\n\x1a\n", 1, 8, f) == 8 && png_chunk(f, "IHDR", ihdr, 13) && png_chunk(f, "IDAT", z, zn) && png_chunk(f, "IEND", NULL, 0);
    if (f) ok = fclose(f) == 0 && ok;
    free(z);
    return ok;
}

static bool export_texture(Xp* x, const char* out_blob) {
    char disk[TLINK_PATH_MAX];
    if (!tlink_disk_of(x->content, x->vpath, disk, sizeof disk) || !tlink_file_exists(disk)) return xp_fail(x, TLINK_ERR_NOT_FOUND, "the texture is missing");
    if (xp_ends(disk, ".rudim")) return xp_fail(x, TLINK_ERR_INCOMPATIBLE, "UDIM textures are not sent");
    static const char* const EXT[] = { "png", "jpg", "tga", "exr", "hdr" };
    char ext[8] = "";
    for (int i = 0; i < 5; i++) {
        char dot[8];
        snprintf(dot, sizeof dot, ".%s", EXT[i]);
        if (xp_ends(disk, dot)) snprintf(ext, sizeof ext, "%s", EXT[i]);
    }
    if (xp_ends(disk, ".jpeg")) snprintf(ext, sizeof ext, "jpg");
    uint8_t head[512] = { 0 };
    FILE* f = re_fopen(disk, "rb");
    size_t hn = f ? fread(head, 1, sizeof head, f) : 0;
    if (f) fclose(f);
    if (!f) return xp_fail(x, TLINK_ERR_IO, "the texture cannot be read");
    bool as_is = ext[0] && tlink_image_magic_ok(head, hn, ext);
    uint64_t size = 0;
    int64_t mt;
    bool dir;
    re_remove_file(out_blob);
    if (as_is) {
        if (!strcmp(ext, "png") && hn >= 24) {
            uint32_t w = (uint32_t)head[16] << 24 | (uint32_t)head[17] << 16 | (uint32_t)head[18] << 8 | head[19];
            uint32_t h = (uint32_t)head[20] << 24 | (uint32_t)head[21] << 16 | (uint32_t)head[22] << 8 | head[23];
            if (w > XT_TEX_SIDE || h > XT_TEX_SIDE) return xp_fail(x, TLINK_ERR_TOO_BIG, "%ux%u: textures up to %u a side", w, h, XT_TEX_SIDE);
        }
        if (!re_file_stat(disk, &size, &mt, &dir)) return xp_fail(x, TLINK_ERR_IO, "the texture cannot be read");
        if (x->max_blob && size > x->max_blob)
            return xp_fail(x, TLINK_ERR_TOO_BIG, "%llu bytes: the Tlender takes %llu", (unsigned long long)size, (unsigned long long)x->max_blob);
        if (!re_copy_file(disk, out_blob)) return xp_fail(x, TLINK_ERR_IO, "the texture could not be copied");
    } else {
        uint32_t w = 0, h = 0;
        uint8_t* px = mat_load_image_rgba(disk, &w, &h);
        if (!px || !w || !h || w > XT_TEX_SIDE || h > XT_TEX_SIDE) {
            free(px);
            return xp_fail(x, TLINK_ERR_BAD_FORMAT, "this image format cannot be sent");
        }
        bool ok = png_write_rgba(out_blob, px, w, h);
        free(px);
        re_deflate_thread_free();
        if (!ok) return xp_fail(x, TLINK_ERR_IO, "the PNG could not be written");
        snprintf(ext, sizeof ext, "png");
        xp_note(x, "encoded as PNG");
    }
    if (!re_file_stat(out_blob, &size, &mt, &dir) || !re_sha256_file(out_blob, x->begin->blob_hash)) {
        re_remove_file(out_blob);
        return xp_fail(x, TLINK_ERR_IO, "the texture blob cannot be read");
    }
    if (x->max_blob && size > x->max_blob) {
        re_remove_file(out_blob);
        return xp_fail(x, TLINK_ERR_TOO_BIG, "%llu bytes: the Tlender takes %llu", (unsigned long long)size, (unsigned long long)x->max_blob);
    }
    x->begin->total = size, x->begin->format = TLINK_FMT_IMAGE;
    x->begin->colorspace = image_colorspace(x), x->begin->udim = 0;
    memcpy(x->begin->ext, ext, 8);
    return true;
}

// ---- MATERIAL --------------------------------------------------------------------------------------------------------
typedef struct Graph {
    const JsonValue *nodes, *links;
} Graph;
static const char* node_idname(const Graph* g, int n) { return json_get_str(json_at(g->nodes, (size_t)n), "idname", ""); }
// What feeds that input: the node (-1: nothing) and its output socket's name
static int feeds(const Graph* g, int node, const char* socket, const char** from_socket) {
    for (size_t i = 0; node >= 0 && i < json_len(g->links); i++) {
        const JsonValue* l = json_at(g->links, i);
        if (json_get_int(l, "to", -1) != node || strcmp(json_get_str(l, "to_socket", ""), socket)) continue;
        int from = json_get_int(l, "from", -1);
        if (from < 0 || from >= (int)json_len(g->nodes)) return -1;
        if (from_socket) *from_socket = json_get_str(l, "from_socket", "");
        return from;
    }
    return -1;
}
static void node_input(const Graph* g, int node, const char* socket, float v[4], int comps) {
    const JsonValue* in = json_get(json_get(json_at(g->nodes, (size_t)node), "inputs"), socket);
    for (int c = 0; c < comps && c < (int)json_len(in); c++) v[c] = (float)json_num(json_at(in, (size_t)c), v[c]);
}
// A texture reference of the chain that feeds (node, socket): Image Texture, maybe through Separate Color and a Mapping.
// -1: none or not representable (*approx)
static int material_texture(Xp* x, const Graph* g, Xw* w, XrTexture* tex, uint32_t* ntex, int from, const char* from_socket, bool* approx) {
    XrTexture t;
    memset(&t, 0, sizeof t);
    t.channel = -1, t.scale[0] = t.scale[1] = 1.0f;
    if (!strcmp(node_idname(g, from), "ShaderNodeSeparateColor")) {
        int ch = !strcmp(from_socket, "Green") ? 1 : !strcmp(from_socket, "Blue") ? 2 : 0;
        const char* fs = "";
        from = feeds(g, from, "Color", &fs), from_socket = fs;
        t.channel = ch;
    }
    if (from < 0 || strcmp(node_idname(g, from), "ShaderNodeTexImage")) return *approx = true, -1;
    if (!strcmp(from_socket, "Alpha")) t.channel = 3;
    const JsonValue* n = json_at(g->nodes, (size_t)from);
    const char* image = json_get_str(n, "image", "");
    if (!image[0]) return -1;
    if (xp_ends(image, ".rudim")) {
        xp_note(x, "a UDIM texture is left out");
        return *approx = true, -1;
    }
    char v[1024], name[TLINK_NAME_MAX] = "";
    bool in_content = image_vpath(x->content, image, v, sizeof v);
    for (uint32_t i = 0; in_content && x->have_st && i < x->st.head.entry_count; i++) {
        const TlinkStoreEntry* e = &x->st.entries[i];
        if (e->kind == TLINK_KIND_TEXTURE && same_vpath(tlink_store_string(&x->st, e->asset), v))
            snprintf(name, sizeof name, "%s", tlink_store_string(&x->st, e->tl_name));
    }
    const char* base = image + strlen(image);
    while (base > image && base[-1] != '/' && base[-1] != '\\') base--;
    if (!name[0]) snprintf(name, sizeof name, "%s", base);
    if (!tlink_name_valid(name, 112)) {
        xp_note(x, "a texture name too long for the Tlender is left out");
        return *approx = true, -1;
    }
    char ext[8] = "";
    const char* dot = strrchr(base, '.');
    if (dot && strlen(dot + 1) <= 6) snprintf(ext, sizeof ext, "%s", dot + 1);
    for (char* c = ext; *c; c++) *c = (char)tolower((unsigned char)*c);
    const JsonValue* props = json_get(n, "props");
    if ((int)json_num(json_at(props, 0), 0.0) == IMAGE_INTERP_CLOSEST) t.flags |= XR_TEX_CLOSEST;
    int ex = (int)json_num(json_at(props, 1), 0.0);
    t.extension = ex == IMAGE_EXT_EXTEND ? 1u : ex == IMAGE_EXT_CLIP ? 2u : ex == IMAGE_EXT_MIRROR ? 3u : 0u;
    if ((int)json_num(json_at(props, 2), 0.0) == IMAGE_COLORSPACE_NONCOLOR) t.flags |= XR_TEX_NON_COLOR;
    const char* vs = "";
    int vec = feeds(g, from, "Vector", &vs);
    if (vec >= 0 && !strcmp(node_idname(g, vec), "ShaderNodeMapping")) {
        float loc[4] = { 0 }, rot[4] = { 0 }, scl[4] = { 1, 1, 1, 0 };
        node_input(g, vec, "Location", loc, 3), node_input(g, vec, "Rotation", rot, 3), node_input(g, vec, "Scale", scl, 3);
        t.offset[0] = loc[0], t.offset[1] = loc[1], t.rotation = rot[2], t.scale[0] = scl[0], t.scale[1] = scl[1];
    } else if (vec >= 0 && strcmp(node_idname(g, vec), "ShaderNodeTexCoord") && strcmp(node_idname(g, vec), "ShaderNodeUVMap"))
        *approx = true;
    t.name = xw_str(w, name), t.ext = xw_str(w, ext);
    for (uint32_t i = 0; i < *ntex; i++)
        if (!memcmp(&tex[i], &t, sizeof t)) return (int)i;
    tex[*ntex] = t;
    return (int)(*ntex)++;
}

static bool export_material(Xp* x, const char* out_blob) {
    char disk[TLINK_PATH_MAX];
    if (!tlink_disk_of(x->content, x->vpath, disk, sizeof disk) || !tlink_file_exists(disk)) return xp_fail(x, TLINK_ERR_NOT_FOUND, "the material is missing");
    if (!xp_ends(disk, ".rmat")) return xp_fail(x, TLINK_ERR_INCOMPATIBLE, "only a material (.rmat) is sent, not an instance or a function");
    JsonDoc doc;
    uint8_t* text = NULL;
    if (!xp_json(disk, &doc, &text)) return xp_fail(x, TLINK_ERR_BAD_FORMAT, "the material cannot be read");
    Xw w = { 0 };
    bool ok = false, approx = false;
    const MatNodeDef* pd = mat_node_def_by_idname("ShaderNodeBsdfPrincipled");
    if (!pd || pd->nin < 28 || !xw_init(&w)) {
        xp_fail(x, TLINK_ERR_INTERNAL, "no memory or no Principled BSDF");
        goto done;
    }
    Graph g = { json_get(&doc.root, "nodes"), json_get(&doc.root, "links") };
    XrMaterial m;
    memset(&m, 0, sizeof m);
    m.name = xw_str(&w, x->begin->name);
    for (int k = 0; k < XR_TEX_COUNT; k++) m.tex[k] = -1;
    const char* blend = json_get_str(&doc.root, "blend_mode", "Opaque");
    if (!strcmp(blend, "Translucent")) m.flags |= XR_ALPHA_BLEND;
    if (!strcmp(blend, "Masked")) m.alpha_cutoff = (float)json_get_num(&doc.root, "opacity_mask_clip", 0.3333);
    if (json_get_bool(&doc.root, "two_sided", false)) m.flags |= XR_DOUBLE_SIDED;
    int out = -1, p = -1;
    for (size_t i = 0; i < json_len(g.nodes) && out < 0; i++)
        if (!strcmp(node_idname(&g, (int)i), "ShaderNodeOutputMaterial")) out = (int)i;
    p = feeds(&g, out, "Surface", NULL);
    if (p >= 0 && strcmp(node_idname(&g, p), "ShaderNodeBsdfPrincipled")) p = -1;
    // the Principled's inputs (the importer's ra_material, inverted)
    static const int IN[] = { 0, 1, 2, 3, 4, 7, 12, 17, 18, 19, 23, 24, 26, 27 };
    float val[28][4];
    memset(val, 0, sizeof val);
    for (size_t i = 0; i < sizeof IN / sizeof *IN; i++) memcpy(val[IN[i]], pd->in[IN[i]].def, 16);
    if (p >= 0)
        for (size_t i = 0; i < sizeof IN / sizeof *IN; i++) node_input(&g, p, pd->in[IN[i]].name, val[IN[i]], 4);
    else {
        approx = true;
        val[0][0] = val[0][1] = val[0][2] = 0.8f, val[2][0] = 0.5f, val[4][0] = 1.0f;
    }
    memcpy(m.base_color, val[0], 12), m.base_color[3] = val[4][0];
    m.metallic = val[1][0], m.roughness = val[2][0], m.ior = val[3][0], m.subsurface = val[7][0], m.specular_ior_level = val[12][0];
    m.transmission = val[17][0], m.coat = val[18][0], m.coat_roughness = val[19][0], m.sheen = val[23][0], m.sheen_roughness = val[24][0];
    memcpy(m.emission, val[26], 12), m.emission_strength = val[27][0];
    m.normal_strength = 1.0f;
    XrTexture tex[XR_TEX_COUNT + 1];
    uint32_t ntex = 0;
    static const int TO[XR_TEX_COUNT] = { 0, 1, 2, 5, 26, 4, 17 };
    for (int k = 0; p >= 0 && k < XR_TEX_COUNT; k++) {
        const char* fs = "";
        int from = feeds(&g, p, pd->in[TO[k]].name, &fs);
        if (from < 0) continue;
        if (k == XR_TEX_NORMAL) {
            if (strcmp(node_idname(&g, from), "ShaderNodeNormalMap")) {
                approx = true;
                continue;
            }
            float st[4] = { 1, 0, 0, 0 };
            node_input(&g, from, "Strength", st, 1);
            m.normal_strength = st[0];
            from = feeds(&g, from, "Color", &fs);
            if (from < 0) continue;
        }
        m.tex[k] = material_texture(x, &g, &w, tex, &ntex, from, fs, &approx);
    }
    // a link into an input the wire has no texture for
    for (size_t i = 0; p >= 0 && i < json_len(g.links); i++) {
        const JsonValue* l = json_at(g.links, i);
        if (json_get_int(l, "to", -1) != p) continue;
        bool known = false;
        for (int k = 0; k < XR_TEX_COUNT; k++) known |= !strcmp(json_get_str(l, "to_socket", ""), pd->in[TO[k]].name);
        approx |= !known;
    }
    if (approx) m.flags |= XR_APPROXIMATED, xp_note(x, "the material is approximated: only the Principled BSDF's terms and textures go");
    if (ntex) xw_chunk(&w, "TEXR", ntex, tex, sizeof tex[0] * ntex);
    xw_chunk(&w, "MATL", 1, &m, sizeof m);
    ok = xp_finish(x, &w, out_blob);
done:
    xw_free(&w);
    json_free(&doc);
    free(text);
    return ok;
}

// ---- The entry -------------------------------------------------------------------------------------------------------
bool tlink_export_run(const char* content_disk, const char* vpath, uint32_t kind, const char* out_blob, const TlinkSettings* set,
                      uint64_t max_blob, TlinkSendBegin* begin, char* note, size_t note_cap, TlinkErr* err) {
    if (note && note_cap) note[0] = 0;
    Xp x;
    memset(&x, 0, sizeof x);
    x.content = content_disk, x.vpath = vpath, x.kind = kind, x.set = set, x.max_blob = max_blob, x.begin = begin;
    x.note = note, x.note_cap = note_cap, x.err = TLINK_ERR_INTERNAL;
    bool ok = false;
    if (!content_disk || !vpath || strncmp(vpath, "/Content/", 9) || !tlink_rel_path_ok(vpath + 1)) xp_fail(&x, TLINK_ERR_BAD_PATH, "not an asset path");
    else if (kind == TLINK_KIND_SKELETON) xp_fail(&x, TLINK_ERR_KIND_REFUSED, "the Tlender takes no skeleton (send the Mesh as a new object)");
    else {
        if (!begin->name[0]) xp_stem(vpath, begin->name, sizeof begin->name);
        begin->kind = kind;
        xp_model(&x);
        switch (kind) {
        case TLINK_KIND_MESH: ok = export_mesh(&x, out_blob); break;
        case TLINK_KIND_UV: ok = export_uv(&x, out_blob); break;
        case TLINK_KIND_MATERIAL: ok = export_material(&x, out_blob); break;
        case TLINK_KIND_TEXTURE: ok = export_texture(&x, out_blob); break;
        case TLINK_KIND_ANIMATION: ok = export_anim(&x, out_blob); break;
        default: xp_fail(&x, TLINK_ERR_KIND_REFUSED, "unknown kind"); break;
        }
        if (ok && !tlink_local_hash(content_disk, vpath, kind, !set || set->keep_notifies, begin->content_hash)) {
            re_remove_file(out_blob);
            ok = xp_fail(&x, TLINK_ERR_IO, "the asset cannot be hashed");
        }
        if (x.have_st) tlink_store_free(&x.st);
    }
    if (!ok && err) *err = x.err;
    return ok;
}

bool tlink_export_item(const char* content_disk, const char* vpath, uint32_t kind, const char* out_blob_disk, uint8_t blob_hash[32],
                       uint8_t content_hash[32], uint64_t* size, TlinkErr* err) {
    TlinkSendBegin b;
    memset(&b, 0, sizeof b);
    char note[160];
    if (!tlink_export_run(content_disk, vpath, kind, out_blob_disk, NULL, 0, &b, note, sizeof note, err)) return false;
    memcpy(blob_hash, b.blob_hash, 32), memcpy(content_hash, b.content_hash, 32);
    if (size) *size = b.total;
    if (err) *err = TLINK_OK;
    return true;
}
