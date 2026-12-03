// (2026-12-02, LINK Rivora <-> Tlender, stage R3) The project's side of a linked model (tlink.h PART 2, tlink_core.h):
// the folders "<root>/<Model>/" with Mesh/ Materials/ Textures/ Animations/ Rig/ .tlink/, the known models (the stores
// under a root), the manifest's updates (SUPERSEDED, replaced in place), the Rivora's local hashes and the kept backups.
// The link never writes nor deletes in Rig/. Worker thread (or the test); no GPU.
#include "tlink_core.h"

#include "anim.h"
#include "io_json.h"
#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "re_crypto.h"
#include "render.h"
#include "render_gpu.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------------------------------------------------------------
// Paths and folders
// ---------------------------------------------------------------------------------------------------------------------
bool tlink_disk_of(const char* content_disk, const char* vpath, char* out, size_t cap) {
    if (!content_disk || !vpath || strncmp(vpath, "/Content", 8) || (vpath[8] && vpath[8] != '/')) return false;
    int n = snprintf(out, cap, "%s%s", content_disk, vpath + 8);
    return n > 0 && (size_t)n < cap;
}

bool tlink_file_exists(const char* disk) {
    uint64_t size;
    int64_t mt;
    bool dir = false;
    return disk && *disk && re_file_stat(disk, &size, &mt, &dir) && !dir;
}

bool tlink_manifest_disk(const char* content_disk, const char* folder_vpath, char* out, size_t cap) {
    char d[TLINK_PATH_MAX];
    if (!tlink_disk_of(content_disk, folder_vpath, d, sizeof d)) return false;
    int n = snprintf(out, cap, "%s/.tlink/manifest.rtlink", d);
    return n > 0 && (size_t)n < cap;
}

bool tlink_folder_make(const char* content_disk, const char* folder_vpath) {
    static const char* const SUB[] = { "Mesh", "Materials", "Textures", "Animations", "Rig", ".tlink" };
    char d[TLINK_PATH_MAX], p[TLINK_PATH_MAX];
    if (!tlink_disk_of(content_disk, folder_vpath, d, sizeof d)) return false;
    if (!re_make_dirs(d) || !tlink_path_inside(content_disk, d)) return false;
    for (int i = 0; i < 6; i++) {
        if (snprintf(p, sizeof p, "%s/%s", d, SUB[i]) >= (int)sizeof p || !re_make_dirs(p)) return false;
    }
    return true;
}

void tlink_apply_rules(const char* name, const TlinkSettings* s, char* out, size_t cap) {
    char a[1024], b[1024];
    snprintf(a, sizeof a, "%s", name ? name : "");
    for (uint32_t r = 0; s && r < s->rule_count && r < TLINK_MAX_RULES; r++) {
        const char* from = s->rules[r].from;
        size_t fl = strnlen(from, sizeof s->rules[r].from), tl = strnlen(s->rules[r].to, sizeof s->rules[r].to);
        if (!fl || fl >= sizeof s->rules[r].from || tl >= sizeof s->rules[r].to) continue;
        size_t o = 0;
        for (const char* p = a; *p;) {
            if (!strncmp(p, from, fl)) {
                if (o + tl >= sizeof b) break;
                memcpy(b + o, s->rules[r].to, tl), o += tl, p += fl;
            } else {
                if (o + 1 >= sizeof b) break;
                b[o++] = *p++;
            }
        }
        b[o] = 0;
        memcpy(a, b, o + 1);
    }
    snprintf(out, cap, "%s", a);
}

bool tlink_item_file_name(const char* name, uint32_t kind, const TlinkSettings* s, char* out, size_t cap) {
    char n[TLINK_NAME_MAX];
    snprintf(n, sizeof n, "%s", name ? name : "");
    if (kind == TLINK_KIND_TEXTURE) { // "T_Skin.1001.png": the extension off (the file gets the blob's own)
        char* dot = strrchr(n, '.');
        static const char* const EXT[] = { ".png", ".jpg", ".jpeg", ".tga", ".exr", ".hdr", ".dds", ".bmp", ".tif", ".tiff", ".webp" };
        for (int i = 0; dot && i < 11; i++) {
            const char *a = dot, *b = EXT[i];
            while (*a && *b && tolower((unsigned char)*a) == *b) a++, b++;
            if (!*a && !*b) {
                *dot = 0;
                break;
            }
        }
    }
    return tlink_file_name(n, s, out, cap);
}

// ---------------------------------------------------------------------------------------------------------------------
// Known models
// ---------------------------------------------------------------------------------------------------------------------
typedef struct Walk {
    char (*dirs)[256];
    uint32_t n, cap;
} Walk;
static void walk_dirs(void* user, const ReDirEntry* e) {
    Walk* w = user;
    if (!e->is_dir || e->name[0] == '.' || strlen(e->name) >= 256) return;
    if (w->n == w->cap) {
        uint32_t cap = w->cap ? w->cap * 2 : 32;
        char(*d)[256] = realloc(w->dirs, (size_t)cap * 256);
        if (!d) return;
        w->dirs = d, w->cap = cap;
    }
    snprintf(w->dirs[w->n++], 256, "%s", e->name);
}
static int name_cmp(const void* a, const void* b) { return strcmp(a, b); }

typedef struct Scan {
    const char* content;
    TlinkKnownModel* out;
    uint32_t cap, n;
    bool plain;
} Scan;

static bool known_from_folder(const char* content, const char* vpath, TlinkKnownModel* k) {
    char man[TLINK_PATH_MAX], err[128];
    if (!tlink_manifest_disk(content, vpath, man, sizeof man) || !tlink_file_exists(man)) return false;
    TlinkStore st;
    if (!tlink_store_load(man, &st, err, sizeof err)) {
        printf("[RealEngine] Tlender link: %s: %s\n", man, err);
        return false;
    }
    memset(k, 0, sizeof *k);
    memcpy(k->uuid, st.head.uuid, 16), memcpy(k->file_uid, st.head.file_uid, 16);
    snprintf(k->model_name, sizeof k->model_name, "%s", tlink_store_string(&st, st.head.model_name));
    snprintf(k->file_name, sizeof k->file_name, "%s", tlink_store_string(&st, st.head.file_name));
    snprintf(k->folder, sizeof k->folder, "%s", vpath); // (where it IS: a folder moved in the Content Browser stays known)
    tlink_store_free(&st);
    return true;
}

static void scan_folder(Scan* s, const char* vpath, int depth) {
    char disk[TLINK_PATH_MAX];
    if (s->n >= s->cap || !tlink_disk_of(s->content, vpath, disk, sizeof disk)) return;
    bool has = s->n < s->cap && known_from_folder(s->content, vpath, &s->out[s->n]);
    if (has) s->n++;
    if (depth >= 6) return;
    Walk w = { 0 };
    re_dir_walk(disk, walk_dirs, &w);
    qsort(w.dirs, w.n, 256, name_cmp);
    for (uint32_t i = 0; i < w.n && s->n < s->cap; i++) {
        char v[1024];
        if (snprintf(v, sizeof v, "%s/%s", vpath, w.dirs[i]) >= 512) continue;
        uint32_t before = s->n;
        scan_folder(s, v, depth + 1);
        if (s->plain && depth == 0 && s->n == before && s->n < s->cap) { // a plain folder of the root: ADOPT_ASK's candidate
            TlinkKnownModel* k = &s->out[s->n++];
            memset(k, 0, sizeof *k);
            snprintf(k->model_name, sizeof k->model_name, "%s", w.dirs[i]);
            snprintf(k->folder, sizeof k->folder, "%s", v);
        }
    }
    free(w.dirs);
}

uint32_t tlink_scan_models_ex(const char* content_disk, const char* root_vpath, TlinkKnownModel* out, uint32_t cap, bool plain) {
    Scan s = { content_disk, out, cap, 0, plain };
    if (content_disk && root_vpath && out) scan_folder(&s, root_vpath, 0);
    return s.n;
}
uint32_t tlink_scan_models(const char* content_disk, const char* root_vpath, TlinkKnownModel* out, uint32_t cap) {
    return tlink_scan_models_ex(content_disk, root_vpath, out, cap, false);
}

void tlink_prune_backups(const char* content_disk, const char* folder_vpath, uint32_t keep) {
    char d[TLINK_PATH_MAX], b[TLINK_PATH_MAX];
    if (!tlink_disk_of(content_disk, folder_vpath, d, sizeof d) || snprintf(b, sizeof b, "%s/.tlink/backup", d) >= (int)sizeof b) return;
    Walk w = { 0 };
    re_dir_walk(b, walk_dirs, &w);
    qsort(w.dirs, w.n, 256, name_cmp); // (the names are time stamps: oldest first)
    for (uint32_t i = 0; keep && i + keep < w.n; i++) { // keep 0: backups off, what exists stays
        char p[TLINK_PATH_MAX];
        if (snprintf(p, sizeof p, "%s/%s", b, w.dirs[i]) < (int)sizeof p && tlink_path_inside(b, p)) re_remove_tree(p);
    }
    free(w.dirs);
}

// ---------------------------------------------------------------------------------------------------------------------
// The manifest
// ---------------------------------------------------------------------------------------------------------------------
int tlink_store_put(TlinkStore* st, uint64_t item_id, uint32_t kind, const char* tl_name, const char* asset, uint32_t flags,
                    const uint8_t base_src[32], const uint8_t base_local[32]) {
    int i = tlink_store_find(st, kind, item_id, tl_name);
    if (flags & TLINK_ENTRY_BESIDE) { // a copy beside: its own entry per asset
        i = -1;
        for (uint32_t k = 0; k < st->head.entry_count; k++)
            if (st->entries[k].kind == kind && !strcmp(tlink_store_string(st, st->entries[k].asset), asset)) i = (int)k;
    } else if (i >= 0 && (st->entries[i].flags & (TLINK_ENTRY_SUPERSEDED | TLINK_ENTRY_BESIDE))) i = -1;
    uint64_t now = (uint64_t)re_unix_time();
    if (i < 0) return tlink_store_add(st, item_id, kind, tl_name, asset, flags, base_src, base_local, now);
    char a[512], n[TLINK_NAME_MAX]; // (the strings may point into the store: copied before it grows)
    snprintf(a, sizeof a, "%s", asset ? asset : ""), snprintf(n, sizeof n, "%s", tl_name ? tl_name : "");
    bool ok = true;
    if (strcmp(tlink_store_string(st, st->entries[i].tl_name), n)) {
        uint32_t o = tlink_store_str(st, n, &ok);
        if (!ok) return -1;
        st->entries[i].tl_name = o;
    }
    if (strcmp(tlink_store_string(st, st->entries[i].asset), a)) {
        uint32_t o = tlink_store_str(st, a, &ok);
        if (!ok) return -1;
        st->entries[i].asset = o;
    }
    TlinkStoreEntry* e = &st->entries[i];
    if (item_id) e->item_id = item_id;
    e->flags = flags, e->synced_unix = now;
    if (base_src) memcpy(e->base_src, base_src, 32);
    if (base_local) memcpy(e->base_local, base_local, 32);
    return i;
}

bool tlink_store_follow(TlinkStore* st, int old_index, uint64_t new_item_id, const char* new_name,
                        const uint8_t base_src[32], const uint8_t base_local[32]) {
    if (old_index < 0 || (uint32_t)old_index >= st->head.entry_count || !new_item_id) return false;
    char asset[512], name[TLINK_NAME_MAX];
    uint32_t kind = st->entries[old_index].kind;
    snprintf(asset, sizeof asset, "%s", tlink_store_string(st, st->entries[old_index].asset));
    snprintf(name, sizeof name, "%s", new_name && *new_name ? new_name : tlink_store_string(st, st->entries[old_index].tl_name));
    st->entries[old_index].flags = (st->entries[old_index].flags & ~(uint32_t)TLINK_ENTRY_LOCKED) | TLINK_ENTRY_SUPERSEDED;
    st->entries[old_index].asset = 0;
    return tlink_store_add(st, new_item_id, kind, name, asset, 0, base_src, base_local, (uint64_t)re_unix_time()) >= 0;
}

bool tlink_store_from_import(const char* content_disk, const char* folder_vpath, const TlinkFileLink* link,
                             const TlinkFileItem* items, uint32_t n) {
    char man[TLINK_PATH_MAX], err[128];
    if (!tlink_manifest_disk(content_disk, folder_vpath, man, sizeof man)) return false;
    TlinkStore st;
    bool had = tlink_file_exists(man) && tlink_store_load(man, &st, err, sizeof err);
    if (had && memcmp(st.head.uuid, link->model_uuid, 16)) { // another model's folder: left as it is
        tlink_store_free(&st);
        return false;
    }
    if (!had && !tlink_store_init(&st, link->model_uuid)) return false;
    memcpy(st.head.file_uid, link->file_uid, 16);
    bool ok = true;
    uint32_t a = tlink_store_str(&st, link->model_name, &ok), b = tlink_store_str(&st, link->file_name, &ok),
             c = tlink_store_str(&st, folder_vpath, &ok);
    st.head.model_name = a, st.head.file_name = b, st.head.folder = c;
    static const uint8_t zero[32] = { 0 };
    for (uint32_t i = 0; i < n && ok; i++) {
        if (!items[i].asset[0]) continue;
        uint8_t local[32] = { 0 };
        tlink_local_hash(content_disk, items[i].asset, TLINK_KIND_MESH, true, local);
        ok = tlink_store_put(&st, items[i].id, TLINK_KIND_MESH, items[i].name, items[i].asset, 0, zero, local) >= 0;
    }
    ok = ok && tlink_store_save(man, &st, err, sizeof err);
    tlink_store_free(&st);
    return ok;
}

// ---------------------------------------------------------------------------------------------------------------------
// A .rskm, standalone (anim.c's format; its loader fills the editor's registry: not for a worker)
// ---------------------------------------------------------------------------------------------------------------------
static char* read_all(const char* path, size_t* len) {
    FILE* f = re_fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* t = n > 0 ? malloc((size_t)n + 1) : NULL;
    if (t && fread(t, 1, (size_t)n, f) != (size_t)n) free(t), t = NULL;
    fclose(f);
    if (t) t[n] = 0, *len = (size_t)n;
    return t;
}
static void read_xf(const JsonValue* o, AnimXf* x) {
    memset(x, 0, sizeof *x);
    x->q[3] = 1.0f, x->s[0] = x->s[1] = x->s[2] = 1.0f;
    if (!o) return;
    json_get_floats(o, "t", x->t, 3), json_get_floats(o, "q", x->q, 4), json_get_floats(o, "s", x->s, 3);
}

void tlink_rskm_free(SkelMesh* m) {
    if (m) free(m->bones), free(m);
}

SkelMesh* tlink_rskm_read(const char* disk) {
    size_t len = 0;
    char* t = read_all(disk, &len);
    if (!t) return NULL;
    JsonDoc doc;
    char err[160];
    SkelMesh* m = NULL;
    if (json_parse(t, len, &doc, err, sizeof err)) {
        const JsonValue* bones = json_get(&doc.root, "bones");
        size_t nb = json_len(bones);
        m = nb <= ANIM_BONE_LIMIT ? calloc(1, sizeof *m) : NULL;
        if (m) m->bones = calloc(nb ? nb : 1, sizeof(AnimBone));
        if (m && !m->bones) free(m), m = NULL;
        if (m) {
            snprintf(m->path, sizeof m->path, "%s", disk);
            const char* base = disk + strlen(disk);
            while (base > disk && base[-1] != '/' && base[-1] != '\\') base--;
            snprintf(m->name, sizeof m->name, "%s", base);
            char* dot = strrchr(m->name, '.');
            if (dot) *dot = 0;
            snprintf(m->source, sizeof m->source, "%s", json_get_str(&doc.root, "source", ""));
            m->rigid = json_get_bool(&doc.root, "rigid", false);
            m->bone_cap = (uint32_t)nb;
            for (size_t i = 0; i < nb; i++) {
                const JsonValue* b = json_at(bones, i);
                AnimBone* ab = &m->bones[m->nbones++];
                snprintf(ab->name, sizeof ab->name, "%s", json_get_str(b, "name", "bone"));
                int p = json_get_int(b, "parent", -1);
                ab->parent = p >= 0 && p < (int)i ? p : -1;
                read_xf(json_get(b, "bind"), &ab->bind);
            }
            const JsonValue* parts = json_get(&doc.root, "parts");
            for (size_t i = 0; i < json_len(parts) && m->nparts < ANIM_MAX_PARTS; i++) {
                const JsonValue* o = json_at(parts, i);
                SkPart* p = &m->parts[m->nparts++];
                int b = json_get_int(o, "bone", 0);
                p->bone = b >= 0 && b < (int)m->nbones ? b : 0;
                p->mesh = (uint32_t)json_get_num(o, "shape", 0);
                read_xf(json_get(o, "local"), &p->local);
                p->color[0] = p->color[1] = p->color[2] = 0.6f;
                json_get_floats(o, "color", p->color, 3);
                p->roughness = (float)json_get_num(o, "roughness", 0.5), p->metallic = (float)json_get_num(o, "metallic", 0.0);
                p->material = (uint32_t)json_get_num(o, "material", 0);
            }
            const JsonValue* skins = json_get(&doc.root, "skins");
            for (size_t i = 0; i < json_len(skins) && m->nskins < ANIM_MAX_SKINS; i++) {
                const JsonValue* o = json_at(skins, i);
                SkSkin* k = &m->skins[m->nskins++];
                k->mesh = (uint32_t)json_get_num(o, "mesh", 0);
                k->color[0] = k->color[1] = k->color[2] = 0.6f;
                json_get_floats(o, "color", k->color, 3);
                k->roughness = (float)json_get_num(o, "roughness", 0.5), k->metallic = (float)json_get_num(o, "metallic", 0.0);
                k->material = (uint32_t)json_get_num(o, "material", 0);
            }
            const JsonValue* so = json_get(&doc.root, "sockets");
            for (size_t i = 0; i < json_len(so) && m->nsockets < ANIM_MAX_SOCKETS; i++) {
                const JsonValue* o = json_at(so, i);
                AnimSocket* k = &m->sockets[m->nsockets++];
                snprintf(k->name, sizeof k->name, "%s", json_get_str(o, "name", "Socket"));
                const char* bn = json_get_str(o, "bone", "");
                for (uint32_t b = 0; b < m->nbones; b++)
                    if (!strcmp(m->bones[b].name, bn)) k->bone = (AnimBoneId)b;
                read_xf(json_get(o, "local"), &k->local);
                k->has_preview = json_get(o, "preview_mesh") != NULL;
                k->preview_mesh = (uint32_t)json_get_num(o, "preview_mesh", 0);
            }
            const JsonValue* mo = json_get(&doc.root, "morphs");
            for (size_t i = 0; i < json_len(mo) && m->nmorphs < ANIM_MAX_MORPHS; i++) {
                const JsonValue* o = json_at(mo, i);
                snprintf(m->morph_name[m->nmorphs], ANIM_MORPH_NAME, "%s", json_get_str(o, "name", "Morph"));
                m->morph_default[m->nmorphs++] = (float)json_get_num(o, "weight", 0.0);
            }
        }
        json_free(&doc);
    }
    free(t);
    return m;
}

typedef struct SkinFind {
    const SkelMesh* m;
    const char *dir_disk, *dir_vpath;
    char (*out)[TLINK_PATH_MAX];
    uint32_t cap, found;
} SkinFind;
static void find_skin(void* user, const char* name) {
    SkinFind* f = user;
    size_t n = strlen(name);
    if (n < 7 || strcmp(name + n - 6, ".rmesh")) return;
    char v[1024];
    if (snprintf(v, sizeof v, "%s/%s", f->dir_vpath, name) >= (int)sizeof v) return;
    uint32_t id = render_mesh_id_of(v);
    for (uint32_t i = 0; i < f->m->nskins && i < f->cap; i++)
        if (f->m->skins[i].mesh == id && !f->out[i][0]) {
            snprintf(f->out[i], TLINK_PATH_MAX, "%s/%s", f->dir_disk, name);
            f->found++;
        }
}
uint32_t tlink_rskm_skin_files(const char* content_disk, const char* rskm_vpath, const SkelMesh* m, char (*out_disk)[TLINK_PATH_MAX],
                               uint32_t cap) {
    for (uint32_t i = 0; i < cap; i++) out_disk[i][0] = 0;
    char dv[512], dd[TLINK_PATH_MAX];
    snprintf(dv, sizeof dv, "%s", rskm_vpath);
    char* sl = strrchr(dv, '/');
    if (!sl) return 0;
    *sl = 0;
    SkinFind f = { m, dd, dv, out_disk, cap, 0 };
    if (!tlink_disk_of(content_disk, dv, dd, sizeof dd)) return 0;
    re_list_dir(dd, find_skin, &f);
    if (f.found < m->nskins) { // (the importers' layout: <folder>/Meshes)
        size_t l = strlen(dv);
        snprintf(dv + l, sizeof dv - l, "/Meshes");
        if (tlink_disk_of(content_disk, dv, dd, sizeof dd)) re_list_dir(dd, find_skin, &f);
    }
    return f.found;
}

// ---------------------------------------------------------------------------------------------------------------------
// The local hashes
// ---------------------------------------------------------------------------------------------------------------------
typedef struct Buf {
    uint8_t* p;
    size_t n, cap;
    bool fail;
} Buf;
static void put(Buf* b, const void* p, size_t n) {
    if (b->fail || !n) return;
    if (b->n + n > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->n + n) cap *= 2;
        uint8_t* q = realloc(b->p, cap);
        if (!q) {
            b->fail = true;
            return;
        }
        b->p = q, b->cap = cap;
    }
    memcpy(b->p + b->n, p, n), b->n += n;
}
static void put_str(Buf* b, const char* s) { put(b, s, strlen(s) + 1); }
static bool buf_hash(Buf* b, uint8_t out[32]) {
    bool ok = !b->fail && re_sha256(b->p ? b->p : (const void*)"", b->n, out);
    free(b->p);
    return ok;
}

static bool hash_mesh_file(Buf* b, const char* disk, uint32_t kind) {
    MeshBuilt s[RMESH_MAX_SECTIONS];
    memset(s, 0, sizeof s);
    uint32_t n = rmesh_read_all(disk, s, RMESH_MAX_SECTIONS, 1u << 25, 1u << 27);
    for (uint32_t k = 0; k < n; k++) {
        const MeshBuilt* m = &s[k];
        uint32_t ni = m->lods.count ? m->lods.index_count[0] : m->ni;
        put(b, &ni, 4);
        for (uint32_t i = 0; i < ni && i < m->ni; i++) {
            uint32_t vi = m->idx[i];
            if (vi >= m->nv) continue;
            const GpuVertex* v = &m->v[vi];
            if (kind == TLINK_KIND_UV) put(b, v->uv, 8);
            else {
                put(b, v->pos, 12);
                if (m->flags & RMESH_SKINNED) {
                    put(b, v->uv2, 8);
                    if (m->skinw) put(b, &m->skinw[vi], 4);
                }
            }
        }
        if (kind != TLINK_KIND_UV && m->morph.count && m->morph.nd) {
            put(b, &m->morph.count, 4);
            put(b, m->morph.d, sizeof(RMeshMorphDelta) * m->morph.nd);
        }
    }
    for (uint32_t k = 0; k < n; k++) mesh_built_free(&s[k]);
    return n > 0;
}

bool tlink_hash_meshes(const char (*disks)[TLINK_PATH_MAX], uint32_t n, uint32_t kind, uint8_t out[32]) {
    Buf b = { 0 };
    bool ok = n > 0;
    for (uint32_t i = 0; ok && i < n; i++) ok = hash_mesh_file(&b, disks[i], kind);
    if (!ok) {
        free(b.p);
        return false;
    }
    return buf_hash(&b, out);
}

static void put_json(Buf* b, const JsonValue* v) { // a JSON value's content (numbers as floats): independent of the text
    if (!v) return;
    put(b, &v->type, 1);
    if (v->type == JSON_NUMBER) {
        float f = (float)v->num;
        put(b, &f, 4);
    } else if (v->type == JSON_STRING) put_str(b, v->str);
    else if (v->type == JSON_ARRAY)
        for (uint32_t i = 0; i < v->count; i++) put_json(b, &v->items[i]);
    else if (v->type == JSON_OBJECT)
        for (uint32_t i = 0; i < v->count; i++) put_str(b, v->members[i].key), put_json(b, &v->members[i].value);
}

static bool hash_anim(const char* disk, bool keep_notifies, uint8_t out[32]) {
    size_t len = 0;
    char* t = read_all(disk, &len);
    if (!t) return false;
    JsonDoc doc;
    char err[160];
    bool ok = json_parse(t, len, &doc, err, sizeof err);
    if (ok) {
        Buf b = { 0 };
        static const char* const KEYS[] = { "fps", "frames", "tracks", "bone_keys", "notifies", "curves", "loop" };
        for (int i = 0; i < (keep_notifies ? 4 : 7); i++) put_str(&b, KEYS[i]), put_json(&b, json_get(&doc.root, KEYS[i]));
        ok = buf_hash(&b, out);
        json_free(&doc);
    }
    free(t);
    return ok;
}

bool tlink_local_hash(const char* content_disk, const char* vpath, uint32_t kind, bool keep_notifies, uint8_t out[32]) {
    char disk[TLINK_PATH_MAX];
    if (!tlink_disk_of(content_disk, vpath, disk, sizeof disk) || !tlink_file_exists(disk)) return false;
    size_t n = strlen(disk);
    bool rskm = n > 5 && !strcmp(disk + n - 5, ".rskm");
    switch (kind) {
    case TLINK_KIND_ANIMATION: return hash_anim(disk, keep_notifies, out);
    case TLINK_KIND_MATERIAL:
    case TLINK_KIND_TEXTURE: return re_sha256_file(disk, out);
    case TLINK_KIND_SKELETON: {
        SkelMesh* m = rskm ? tlink_rskm_read(disk) : NULL;
        if (!m) return false;
        Buf b = { 0 };
        for (uint32_t i = 0; i < m->nbones; i++)
            put_str(&b, m->bones[i].name), put(&b, &m->bones[i].parent, 4), put(&b, &m->bones[i].bind, sizeof(AnimXf));
        tlink_rskm_free(m);
        return buf_hash(&b, out);
    }
    case TLINK_KIND_MESH:
    case TLINK_KIND_UV: {
        if (!rskm) return tlink_hash_meshes((const char(*)[TLINK_PATH_MAX])&disk, 1, kind, out);
        SkelMesh* m = tlink_rskm_read(disk);
        if (!m) return false;
        static const uint32_t CAP = ANIM_MAX_SKINS;
        char(*sk)[TLINK_PATH_MAX] = calloc(CAP, TLINK_PATH_MAX);
        bool ok = sk && m->nskins && tlink_rskm_skin_files(content_disk, vpath, m, sk, CAP) == m->nskins;
        ok = ok && tlink_hash_meshes((const char(*)[TLINK_PATH_MAX])sk, m->nskins, kind, out);
        free(sk);
        tlink_rskm_free(m);
        return ok;
    }
    default: return false;
    }
}

bool tlink_kept_blob_path(const char* content_disk, const char* folder_vpath, uint64_t mesh_item_id, const char* mesh_name,
                          char* out, size_t cap) {
    char d[TLINK_PATH_MAX], nm[80];
    if (!tlink_disk_of(content_disk, folder_vpath, d, sizeof d)) return false;
    if (mesh_item_id) snprintf(nm, sizeof nm, "%016llx", (unsigned long long)mesh_item_id);
    else if (!tlink_file_name(mesh_name, NULL, nm, sizeof nm)) return false;
    int n = snprintf(out, cap, "%s/.tlink/source/%s.rasset", d, nm);
    return n > 0 && (size_t)n < cap;
}
