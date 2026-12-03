// --- (2026-12-02, LINK Rivora <-> Tlender, stage R3) The link's received items into assets, included by tlend_import.c after
// import_rasset.inc: a PARTIAL .rasset (ra_view's whole check) or an encoded image -> the "<final>.tlink-new" files of
// the item inside its model folder (tlink_core.h tlink_convert). The conversions are the .rasset importer's (the same
// helpers: the bind, the Tlender's axes and meters -> the Engine's). Worker thread; nothing here touches the importer's
// globals (the editor may be importing at the same time). Nothing in the blob is executed ("TLND" is not read). ---

#include "tlink_core.h"

static TlinkErr tl_fail(TlinkStageResult* o, TlinkErr e, const char* fmt, ...) {
    va_list a;
    va_start(a, fmt);
    vsnprintf(o->detail, sizeof o->detail, fmt, a);
    va_end(a);
    o->err = e;
    return e;
}
static void tl_note(TlinkStageResult* o, const char* fmt, ...) {
    size_t n = strlen(o->detail);
    if (n + 4 >= sizeof o->detail) return;
    if (n) o->detail[n++] = ';', o->detail[n++] = ' ';
    va_list a;
    va_start(a, fmt);
    vsnprintf(o->detail + n, sizeof o->detail - n, fmt, a);
    va_end(a);
}

static uint8_t* tl_read(const char* path, size_t* n) {
    uint64_t sz = 0;
    int64_t mt;
    bool dir = false;
    if (!re_file_stat(path, &sz, &mt, &dir) || dir) return NULL;
    FILE* f = re_fopen(path, "rb");
    if (!f) return NULL;
    uint8_t* p = sz > 0 && sz <= TLINK_MAX_BLOB_HARD ? malloc((size_t)sz) : NULL;
    if (p && fread(p, 1, (size_t)sz, f) != (size_t)sz) free(p), p = NULL;
    fclose(f);
    if (p) *n = (size_t)sz;
    return p;
}

static TlinkStaged* tl_stage_bytes(const TlinkConvert* c, TlinkStageResult* o, const char* final_disk, const char* vpath,
                                   const void* data, size_t n) {
    TlinkStaged* f = tlink_stage_add(o, c->content_disk, c->folder_vpath, final_disk, vpath);
    if (!f) return NULL;
    FILE* w = re_fopen(f->temp_disk, "wb");
    bool ok = w && fwrite(data, 1, n, w) == n;
    if (w) ok = fclose(w) == 0 && ok;
    return ok ? f : NULL;
}

// A partial .rasset read and checked whole (the importer's view, then the wire's promises and the link's own limits)
static TlinkErr tl_view(const uint8_t* data, size_t size, RaView* v, TlinkStageResult* o) {
    char err[300];
    if (!tlink_rasset_partial_header_ok(data, size, err, sizeof err)) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "%s", err);
    if (!ra_view(data, size, v, err, sizeof err)) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "%s", err);
    for (uint32_t i = 0; i < v->count[RC_SKEL]; i++) {
        const RaSkeleton* k = RA_REC(v, RC_SKEL, RaSkeleton, i);
        if (anim_bones_check(k->bone_count) != ANIM_BONES_OK)
            return tl_fail(o, TLINK_ERR_INCOMPATIBLE, "%u bones: the limit is %u", k->bone_count, ANIM_BONE_LIMIT);
        const RaBone* b = ra_at(v, k->bones);
        for (uint32_t j = 0; j < k->bone_count; j++) {
            if (!tlink_name_valid(ra_str(v, b[j].name), v->nstr - b[j].name)) return tl_fail(o, TLINK_ERR_BAD_NAME, "a bone's name");
            if (b[j].parent >= (int32_t)j) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "a bone's parent after it");
        }
    }
    return TLINK_OK;
}

// A skeleton of the blob at rest: Blender's armature, its node's world, and the Engine's bone matrices
typedef struct TlSkel {
    TArm arm;
    M4 world;
    M4* eng;   // per bone: the Engine's space
    uint32_t n;
    char (*name)[ANIM_NAME]; // after the dev's rules
} TlSkel;
static void tl_skel_free(TlSkel* s) {
    free(s->arm.bones), free(s->eng), free(s->name);
    memset(s, 0, sizeof *s);
}
static M4 tl_node_world(const RaView* v, int node) {
    M4 w = m4_id();
    for (int i = node, d = 0; i >= 0 && (uint32_t)i < v->count[RC_NODE] && d < 4096; d++) {
        const RaNode* n = RA_REC(v, RC_NODE, RaNode, i);
        M4 l = ra_trs(n->t, n->r, n->s);
        w = m4_mul(&l, &w);
        i = n->parent;
    }
    return w;
}
static int tl_skel_node(const RaView* v, uint32_t si) {
    for (uint32_t i = 0; i < v->count[RC_NODE]; i++) {
        const RaNode* n = RA_REC(v, RC_NODE, RaNode, i);
        if (n->kind == RA_SKELETON && n->ref == (int32_t)si) return (int)i;
    }
    return -1;
}
static bool tl_skel(const RaView* v, uint32_t si, const TlinkSettings* set, TlSkel* s) {
    memset(s, 0, sizeof *s);
    const RaSkeleton* k = RA_REC(v, RC_SKEL, RaSkeleton, si);
    const RaBone* rb = ra_at(v, k->bones);
    if (!k->bone_count || !ra_armature(v, si, &s->arm)) return false;
    s->n = k->bone_count;
    int node = tl_skel_node(v, si);
    s->world = node >= 0 ? tl_node_world(v, node) : m4_id();
    s->eng = malloc(sizeof(M4) * s->n);
    s->name = calloc(s->n, ANIM_NAME);
    if (!s->eng || !s->name) return tl_skel_free(s), false;
    bones_world(&s->arm, &s->world, NULL, s->eng);
    for (uint32_t i = 0; i < s->n; i++) tlink_apply_rules(ra_str(v, rb[i].name), set, s->name[i], ANIM_NAME);
    return true;
}
static void tl_bone_bind(const TlSkel* s, uint32_t b, AnimBone* ab) {
    snprintf(ab->name, sizeof ab->name, "%s", s->name[b]);
    int p = s->arm.bones[b].parent;
    ab->parent = (AnimBoneId)p;
    local_xf(p >= 0 ? &s->eng[p] : NULL, &s->eng[b], &ab->bind);
}

static int tl_bone_named(const SkelMesh* m, const char* name) {
    for (uint32_t i = 0; m && i < m->nbones; i++)
        if (!strcmp(m->bones[i].name, name)) return (int)i;
    return -1;
}

static bool tl_ends(const char* s, const char* tail) {
    size_t n = strlen(s), t = strlen(tail);
    return n >= t && !strcmp(s + n - t, tail);
}

// "<vpath without its extension>.<ext>"
static void tl_with_ext(const char* vpath, const char* ext, char* out, size_t cap) {
    const char* dot = strrchr(vpath, '.');
    snprintf(out, cap, "%.*s.%s", (int)(dot ? dot - vpath : (ptrdiff_t)strlen(vpath)), vpath, ext);
}

// The material asset of a slot by the material's name: the store's, else the one it will get in Materials/
static void tl_material_vpath(const TlinkConvert* c, const char* matname, char* out, size_t cap) {
    int i = tlink_store_find(c->store, TLINK_KIND_MATERIAL, 0, matname);
    if (i >= 0 && *tlink_store_string(c->store, c->store->entries[i].asset)) {
        snprintf(out, cap, "%s", tlink_store_string(c->store, c->store->entries[i].asset));
        return;
    }
    char file[80];
    if (!tlink_item_file_name(matname, TLINK_KIND_MATERIAL, c->settings, file, sizeof file)) snprintf(file, sizeof file, "Material");
    if (!tlink_asset_vpath(c->folder_vpath, TLINK_KIND_MATERIAL, file, false, NULL, out, cap)) out[0] = 0;
}

// Bones gone from a skeleton: said, with the Rig/ assets that name them (never changed by the link)
typedef struct TlRigScan {
    const char* dir;
    char bone[ANIM_NAME + 2];
    char found[128];
} TlRigScan;
static void tl_rig_file(void* user, const char* name) {
    TlRigScan* s = user;
    char p[TLINK_PATH_MAX];
    if (s->found[0] || snprintf(p, sizeof p, "%s/%s", s->dir, name) >= (int)sizeof p) return;
    size_t n = 0;
    uint8_t* d = tl_read(p, &n);
    size_t bl = strlen(s->bone);
    for (size_t i = 0; d && i + bl <= n; i++)
        if (d[i] == '"' && !memcmp(d + i, s->bone, bl)) {
            snprintf(s->found, sizeof s->found, "%s", name);
            break;
        }
    free(d);
}
static void tl_bones_gone(const TlinkConvert* c, TlinkStageResult* o, const SkelMesh* old, const SkelMesh* now) {
    uint32_t gone = 0;
    char folder[TLINK_PATH_MAX], rig[TLINK_PATH_MAX];
    if (!tlink_disk_of(c->content_disk, c->folder_vpath, folder, sizeof folder) || snprintf(rig, sizeof rig, "%s/Rig", folder) >= (int)sizeof rig)
        return;
    TlRigScan s = { rig, "", "" };
    const char* first = NULL;
    for (uint32_t i = 0; old && i < old->nbones; i++) {
        if (tl_bone_named(now, old->bones[i].name) >= 0) continue;
        gone++;
        if (!first) first = old->bones[i].name;
        if (!s.found[0] && gone <= 64) {
            snprintf(s.bone, sizeof s.bone, "%s\"", old->bones[i].name);
            re_list_dir(rig, tl_rig_file, &s);
        }
    }
    if (gone) tl_note(o, "%u bones gone (%s)%s%s", gone, first, s.found[0] ? ", used by Rig/" : "", s.found);
}

static bool tl_save_skel(const TlinkConvert* c, TlinkStageResult* o, SkelMesh* sk, const char* vpath) {
    char disk[TLINK_PATH_MAX];
    if (!tlink_disk_of(c->content_disk, vpath, disk, sizeof disk)) return false;
    TlinkStaged* f = tlink_stage_add(o, c->content_disk, c->folder_vpath, disk, vpath);
    if (!f || strlen(f->temp_disk) + 6 >= sizeof sk->path) return false;
    snprintf(sk->path, sizeof sk->path, "%s", f->temp_disk);
    return anim_mesh_save(sk);
}

// The old .rskm's sockets kept, by their bone's name
static void tl_keep_sockets(TlinkStageResult* o, SkelMesh* sk, const SkelMesh* old) {
    sk->nsockets = 0;
    for (uint32_t i = 0; old && i < old->nsockets; i++) {
        int b = old->sockets[i].bone >= 0 && old->sockets[i].bone < (int)old->nbones ? tl_bone_named(sk, old->bones[old->sockets[i].bone].name) : -1;
        if (b < 0) {
            tl_note(o, "socket %s: its bone is gone", old->sockets[i].name);
            continue;
        }
        sk->sockets[sk->nsockets] = old->sockets[i];
        sk->sockets[sk->nsockets++].bone = (AnimBoneId)b;
    }
}

// ---- Mesh (and UV: the same layout's UVs onto the geometry last received) -------------------------------------------
typedef struct TlCorner {
    uint32_t v;     // the blob's vertex
    uint32_t uv_v;  // the vertex of uv_view the UV comes from
} TlCorner;

static const float* tl_uvs(const RaView* v) {
    return v->count[RC_MESH] ? (const float*)ra_at(v, RA_REC(v, RC_MESH, RaMesh, 0)->uvs) : NULL;
}

// The same topology: the same triangles on the same Tlender vertices (the file's split corners may differ)
static bool tl_same_topology(const RaView* a, const RaView* b) {
    if (!a->count[RC_MESH] || !b->count[RC_MESH]) return false;
    const RaMesh *x = RA_REC(a, RC_MESH, RaMesh, 0), *y = RA_REC(b, RC_MESH, RaMesh, 0);
    if (x->index_count != y->index_count || x->submesh_count != y->submesh_count || !x->source != !y->source) return false;
    const uint32_t *ix = ra_at(a, x->indices), *iy = ra_at(b, y->indices);
    const uint32_t *sx = ra_at(a, x->source), *sy = ra_at(b, y->source);
    if (!sx && x->vertex_count != y->vertex_count) return false;
    for (uint32_t i = 0; i < x->index_count; i++)
        if (sx ? sx[ix[i]] != sy[iy[i]] : ix[i] != iy[i]) return false;
    return true;
}

// The morph targets of mesh 0: deltas by file vertex, the normals' change from the smooth normals over the Tlender's
// vertices
static void tl_morphs(const RaView* v, const M4* bind, MorphBuild* mb) {
    const RaMesh* m = RA_REC(v, RC_MESH, RaMesh, 0);
    uint32_t nv = m->vertex_count, nt = m->index_count / 3, ns = 0;
    const float* pos = ra_at(v, m->positions);
    const uint32_t* idx = ra_at(v, m->indices);
    const uint32_t* src = ra_at(v, m->source);
    for (uint32_t i = 0; i < nv; i++) {
        uint32_t s = src ? src[i] : i;
        if (s > nv * 4u + 1024u) src = NULL, s = i; // (an absurd map: by file vertex)
        if (s + 1 > ns) ns = s + 1;
        if (!src && ns < nv) ns = nv;
    }
    float* n0 = calloc((size_t)ns * 3 + 3, sizeof(float));
    float* n1 = malloc(sizeof(float) * ((size_t)ns * 3 + 3));
    mb->nsrc = nv;
    for (uint32_t k = 0, pass = 0; n0 && n1 && k < v->count[RC_MRPH]; k++) {
        const RaMorph* mo = RA_REC(v, RC_MRPH, RaMorph, k);
        if (mo->mesh != 0) continue;
        const float* d = ra_at(v, mo->deltas);
        if (!d) continue;
        int t = morph_target(mb, ra_str(v, mo->name), mo->weight);
        if (t < 0) continue;
        for (; pass < 2; pass++) { // pass 0: the base normals (once); pass 1: this target's
            float* out = pass ? n1 : n0;
            memset(out, 0, sizeof(float) * ((size_t)ns * 3 + 3));
            for (uint32_t tr = 0; tr < nt; tr++) {
                float p[3][3], e1[3], e2[3], cr[3];
                for (int q = 0; q < 3; q++) {
                    uint32_t fv = idx[tr * 3 + q];
                    for (int a = 0; a < 3; a++) p[q][a] = pos[fv * 3 + a] + (pass ? d[fv * 3 + a] : 0.0f);
                }
                for (int a = 0; a < 3; a++) e1[a] = p[1][a] - p[0][a], e2[a] = p[2][a] - p[0][a];
                v3cross(e1, e2, cr);
                for (int q = 0; q < 3; q++) {
                    uint32_t s = src ? src[idx[tr * 3 + q]] : idx[tr * 3 + q];
                    for (int a = 0; a < 3; a++) out[s * 3 + a] += cr[a];
                }
            }
        }
        pass = 1;
        for (uint32_t i = 0; i < nv; i++) {
            uint32_t s = src ? src[i] : i;
            float dw[3], dp[3], a[3], b[3], dn[3];
            m4_dir(bind, &d[i * 3], dw);
            point_to_engine(dw, dp);
            m4_dir(bind, &n0[s * 3], a), m4_dir(bind, &n1[s * 3], b);
            a[1] = -a[1], b[1] = -b[1];
            float la = v3len(a), lb = v3len(b);
            for (int q = 0; q < 3; q++) dn[q] = la > 1e-12f && lb > 1e-12f ? b[q] / lb - a[q] / la : 0.0f;
            morph_add(mb, i, t, dp, dn);
        }
    }
    free(n0), free(n1);
}

#define TL_MAX_SKINS (TLINK_STAGE_MAX_FILES - 3) // the .rskm and the kept blob take the rest

static TlinkErr tl_mesh(const TlinkConvert* c, const RaView* v, const RaView* uv_view, const RaView* old_kept,
                        const uint8_t* blob, size_t blob_n, TlinkStageResult* o) {
    if (!v->count[RC_MESH]) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "no mesh in the blob");
    const RaMesh* m = RA_REC(v, RC_MESH, RaMesh, 0);
    if (!m->index_count || m->index_count > (1u << 27)) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "the mesh has no triangles (or too many)");
    uint32_t nt = m->index_count / 3, nv = m->vertex_count;
    const float* pos = ra_at(v, m->positions);
    const float* nrm = ra_at(v, m->normals);
    const float* uv = tl_uvs(v);
    const float* uv2 = uv_view ? tl_uvs(uv_view) : NULL;
    const uint32_t* uidx = uv_view ? (const uint32_t*)ra_at(uv_view, RA_REC(uv_view, RC_MESH, RaMesh, 0)->indices) : NULL;
    if (uv_view && !uv2) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "the UV blob has no UVs");
    const uint32_t* idx = ra_at(v, m->indices);
    const RaSubmesh* sm = ra_at(v, m->submeshes);
    bool skin = (m->flags & RA_SKIN) && m->skeleton >= 0;
    bool morphed = false;
    for (uint32_t i = 0; i < v->count[RC_MRPH]; i++) morphed |= RA_REC(v, RC_MRPH, RaMorph, i)->mesh == 0;
    bool rig = skin || morphed; // (morph targets need a Skeletal Mesh: one bone without a skeleton, as the importer)
    if (v->count[RC_MESH] > 1) tl_note(o, "only the first mesh of the blob is used");

    // the slots: a material name each, in the submeshes' order
    uint32_t nsub = m->submesh_count ? m->submesh_count : 1;
    char slot_name[ANIM_MAX_SKINS][64];
    uint32_t nslots = 0, max_slots = rig ? TL_MAX_SKINS : RMESH_MAX_SECTIONS, merged = 0;
    uint8_t* tslot = calloc(nt, 1);
    TriOut* tris = malloc(sizeof(TriOut) * nt);
    SkinCorner* skw = rig ? malloc(sizeof(SkinCorner) * (size_t)nt * 3) : NULL;
    uint32_t* csrc = morphed ? malloc(sizeof(uint32_t) * (size_t)nt * 3) : NULL;
    SkinW* vw = rig ? calloc(nv ? nv : 1, sizeof(SkinW)) : NULL;
    SkelMesh* sk = NULL;
    SkelMesh* old = NULL;
    MorphBuild morph = { 0 };
    TlSkel ts = { 0 };
    TlinkErr res = TLINK_OK;
    if (!tslot || !tris || (rig && (!skw || !vw)) || (morphed && !csrc)) {
        res = tl_fail(o, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    for (uint32_t s = 0; s < nsub; s++) {
        int mat = m->submesh_count ? sm[s].material : -1;
        const char* nm = mat >= 0 && ra_str(v, RA_REC(v, RC_MATL, RaMaterial, mat)->name)[0] ? ra_str(v, RA_REC(v, RC_MATL, RaMaterial, mat)->name) : "Default";
        uint32_t k = 0;
        while (k < nslots && strcmp(slot_name[k], nm)) k++;
        if (k == nslots) {
            if (nslots < max_slots) snprintf(slot_name[nslots++], 64, "%s", nm);
            else k = nslots - 1, merged++;
        }
        uint32_t t0 = m->submesh_count ? sm[s].first_index / 3 : 0, t1 = m->submesh_count ? t0 + sm[s].index_count / 3 : nt;
        for (uint32_t t = t0; t < t1 && t < nt; t++) tslot[t] = (uint8_t)(k + 1);
    }
    if (merged) tl_note(o, "%u material slots over the limit merged into the last", merged);

    M4 bind = m4_id(), pose = m4_id(); // pose: mesh space -> the asset's Blender space
    if (skin) {
        memcpy(bind.m, m->bind, sizeof bind.m);
        if (!tl_skel(v, (uint32_t)m->skeleton, c->settings, &ts)) {
            res = tl_fail(o, TLINK_ERR_BAD_FORMAT, "the skeleton has no bones");
            goto done;
        }
        pose = m4_mul(&ts.world, &bind);
    }
    if (skin) {
        const uint16_t* jn = ra_at(v, m->joints);
        const float* wt = ra_at(v, m->weights);
        for (uint32_t i = 0; i < nv; i++)
            for (int q = 0; q < 4; q++)
                if (jn[i * 4 + q] < ts.n) skin_add(&vw[i], jn[i * 4 + q], wt[i * 4 + q]);
    } else if (rig)
        for (uint32_t i = 0; i < nv; i++) skin_add(&vw[i], 0, 1.0f);
    if (morphed) {
        tl_morphs(v, &pose, &morph);
        if (!morph_finish(&morph)) tl_note(o, "the morph targets move nothing");
    }

    // the old asset (its sockets, parts and slot materials stay)
    char vpath[600], disk[TLINK_PATH_MAX], stem[600], old_disk[TLINK_PATH_MAX] = "";
    tl_with_ext(c->asset_vpath, rig ? "rskm" : "rmesh", vpath, sizeof vpath);
    if (!tlink_disk_of(c->content_disk, vpath, disk, sizeof disk)) {
        res = tl_fail(o, TLINK_ERR_BAD_PATH, "path too long");
        goto done;
    }
    tl_with_ext(c->asset_vpath, "x", stem, sizeof stem);
    stem[strlen(stem) - 2] = 0;
    const char* base = strrchr(stem, '/');
    base = base ? base + 1 : stem;
    if (!c->beside && tlink_disk_of(c->content_disk, c->asset_vpath, old_disk, sizeof old_disk) && tl_ends(old_disk, ".rskm"))
        old = tlink_rskm_read(old_disk);
    if (rig) {
        sk = calloc(1, sizeof *sk);
        uint32_t nb = skin ? ts.n : 1;
        if (sk) sk->bones = calloc(nb, sizeof(AnimBone));
        if (!sk || !sk->bones) {
            res = tl_fail(o, TLINK_ERR_NO_MEMORY, "no memory for %u bones", nb);
            goto done;
        }
        sk->nbones = sk->bone_cap = nb;
        snprintf(sk->name, sizeof sk->name, "%s", base);
        if (skin)
            for (uint32_t b = 0; b < nb; b++) tl_bone_bind(&ts, b, &sk->bones[b]);
        else {
            snprintf(sk->bones[0].name, ANIM_NAME, "Root");
            sk->bones[0].parent = -1;
            sk->bones[0].bind.q[3] = 1.0f, sk->bones[0].bind.s[0] = sk->bones[0].bind.s[1] = sk->bones[0].bind.s[2] = 1.0f;
        }
        if (morph.m.nd) morph_to_skel(&morph, sk);
    }

    // a skin (a rig) or a section (static) per slot
    MeshBuilt secs[RMESH_MAX_SECTIONS];
    uint32_t nsec = 0, sec_slot[RMESH_MAX_SECTIONS];
    char dirv[600];
    snprintf(dirv, sizeof dirv, "%s", vpath);
    *strrchr(dirv, '/') = 0;
    for (uint32_t k = 0; res == TLINK_OK && k < nslots; k++) {
        uint32_t n = 0;
        for (uint32_t t = 0; t < nt; t++) {
            if (tslot[t] != k + 1) continue;
            TriOut* tr = &tris[n];
            static const int ORDER[3] = { 0, 2, 1 }; // (mirrored: the winding reversed)
            for (int q = 0; q < 3; q++) {
                uint32_t corner = t * 3 + ORDER[q], fv = idx[corner];
                float pb[3], nb3[3], nw[3];
                if (skin) m4_point(&pose, &pos[fv * 3], pb);
                else memcpy(pb, &pos[fv * 3], 12);
                point_to_engine(pb, tr->p[q]);
                float fn[3];
                if (nrm) memcpy(fn, &nrm[fv * 3], 12);
                else {
                    float e1[3], e2[3];
                    for (int a = 0; a < 3; a++)
                        e1[a] = pos[idx[t * 3 + 1] * 3 + a] - pos[idx[t * 3] * 3 + a], e2[a] = pos[idx[t * 3 + 2] * 3 + a] - pos[idx[t * 3] * 3 + a];
                    v3cross(e1, e2, fn);
                }
                if (skin) m4_dir(&pose, fn, nb3);
                else memcpy(nb3, fn, 12);
                nw[0] = nb3[0], nw[1] = -nb3[1], nw[2] = nb3[2];
                float l = v3len(nw);
                for (int z = 0; z < 3; z++) tr->n[q][z] = l > 1e-12f ? nw[z] / l : 0.0f;
                const float* u = uv2 ? &uv2[uidx[corner] * 2] : uv ? &uv[fv * 2] : NULL;
                tr->uv[q][0] = u ? u[0] : 0.0f, tr->uv[q][1] = u ? u[1] : 0.0f;
                tr->col[q] = 0xFFFFFFFFu;
                if (rig) skin_pack(&vw[fv], 0, &skw[n * 3 + q]);
                if (csrc) csrc[n * 3 + q] = fv;
            }
            n++;
        }
        if (!n) continue;
        char mat[600];
        tl_material_vpath(c, slot_name[k], mat, sizeof mat);
        uint32_t mhash = mat[0] ? mat_vpath_hash(mat) : 0;
        if (!rig) {
            if (!build_rmesh(base, tris, n, false, &secs[nsec])) res = tl_fail(o, TLINK_ERR_NO_MEMORY, "the mesh could not be built");
            else sec_slot[nsec++] = k;
            continue;
        }
        char file[80], sv[700], sd[TLINK_PATH_MAX];
        if (!tlink_item_file_name(slot_name[k], TLINK_KIND_MATERIAL, c->settings, file, sizeof file)) snprintf(file, sizeof file, "%u", k);
        snprintf(sv, sizeof sv, "%s/%s_%s.rmesh", dirv, base, file);
        for (uint32_t q = 0; q < sk->nskins; q++) // (two slot names cleaned to the same file)
            if (sk->skins[q].mesh == render_mesh_id_of(sv)) snprintf(sv, sizeof sv, "%s/%s_%s_%u.rmesh", dirv, base, file, k);
        TlinkStaged* f = tlink_disk_of(c->content_disk, sv, sd, sizeof sd) ? tlink_stage_add(o, c->content_disk, c->folder_vpath, sd, sv) : NULL;
        if (!f || !write_skin_rmesh(f->temp_disk, tris, skw, n, csrc, csrc && morph.m.nd ? &morph.m : NULL)) {
            res = tl_fail(o, TLINK_ERR_IO, "the skin could not be written");
            break;
        }
        SkSkin* s = &sk->skins[sk->nskins++];
        s->mesh = render_mesh_id_of(sv);
        s->color[0] = s->color[1] = s->color[2] = 0.7f, s->roughness = 0.5f, s->material = mhash;
        if (c->settings->keep_sockets && old) { // the person's material of that slot (by its skin's file, else by place)
            const SkSkin* was = NULL;
            for (uint32_t q = 0; q < old->nskins; q++)
                if (old->skins[q].mesh == s->mesh) was = &old->skins[q];
            if (!was && old->nskins == nslots && k < old->nskins) was = &old->skins[k];
            if (was) {
                s->material = was->material ? was->material : mhash;
                memcpy(s->color, was->color, 12), s->roughness = was->roughness, s->metallic = was->metallic;
            }
        }
    }

    if (res == TLINK_OK && rig) {
        if (old) {
            if (c->settings->keep_sockets) tl_keep_sockets(o, sk, old);
            snprintf(sk->source, sizeof sk->source, "%s", old->source);
            for (uint32_t i = 0; i < old->nparts && sk->nparts < ANIM_MAX_PARTS; i++) { // the person's rigid parts, by bone name
                int b = old->parts[i].bone >= 0 && old->parts[i].bone < (int)old->nbones ? tl_bone_named(sk, old->bones[old->parts[i].bone].name) : -1;
                if (b < 0) continue;
                sk->parts[sk->nparts] = old->parts[i];
                sk->parts[sk->nparts++].bone = (AnimBoneId)b;
            }
            tl_bones_gone(c, o, old, sk);
        }
        if (!sk->nskins || !tl_save_skel(c, o, sk, vpath)) res = tl_fail(o, TLINK_ERR_IO, "the Skeletal Mesh could not be written");
    } else if (res == TLINK_OK) {
        TlinkStaged* f = nsec ? tlink_stage_add(o, c->content_disk, c->folder_vpath, disk, vpath) : NULL;
        bool ok = f && (nsec == 1 ? rmesh_write(f->temp_disk, &secs[0]) : rmesh_write_sections(f->temp_disk, secs, nsec));
        if (!ok) res = tl_fail(o, TLINK_ERR_IO, "the Static Mesh could not be written");
        else {
            // the slots' materials (the mesh's sidecar); the person's, by slot name, when the mesh had them
            uint32_t mats[RMESH_MAX_SECTIONS] = { 0 }, was[RMESH_MAX_SECTIONS] = { 0 }, nwas = 0;
            char side[TLINK_PATH_MAX + 16], made[TLINK_PATH_MAX + 32];
            const char* sl = strrchr(disk, '/');
            snprintf(side, sizeof side, "%.*s/.%s.mat", (int)(sl - disk), disk, sl + 1);
            FILE* sf = re_fopen(side, "rb");
            if (sf) {
                unsigned h;
                while (nwas < RMESH_MAX_SECTIONS && fscanf(sf, "%x", &h) == 1) was[nwas++] = h;
                fclose(sf);
            }
            for (uint32_t k = 0; k < nsec; k++) {
                char mat[600];
                tl_material_vpath(c, slot_name[sec_slot[k]], mat, sizeof mat);
                mats[k] = mat[0] ? mat_vpath_hash(mat) : 0;
                if (!c->settings->keep_sockets || !nwas) continue;
                int at = -1;
                if (old_kept && old_kept->count[RC_MESH]) { // the old slot of that name
                    const RaMesh* om = RA_REC(old_kept, RC_MESH, RaMesh, 0);
                    const RaSubmesh* os = ra_at(old_kept, om->submeshes);
                    char seen[RMESH_MAX_SECTIONS][64];
                    int ns = 0;
                    for (uint32_t q = 0; q < om->submesh_count && ns < RMESH_MAX_SECTIONS; q++) {
                        const char* nm = os[q].material >= 0 ? ra_str(old_kept, RA_REC(old_kept, RC_MATL, RaMaterial, os[q].material)->name) : "Default";
                        int e = 0;
                        while (e < ns && strcmp(seen[e], nm)) e++;
                        if (e == ns) snprintf(seen[ns++], 64, "%s", nm);
                        if (!strcmp(nm, slot_name[sec_slot[k]])) at = e;
                    }
                } else if (nwas == nsec) at = (int)k;
                if (at >= 0 && (uint32_t)at < nwas && was[at]) mats[k] = was[at];
            }
            TlinkStaged* sc = tlink_stage_add(o, c->content_disk, c->folder_vpath, side, "");
            if (sc) {
                content_mesh_materials_set_disk(f->temp_disk, mats, nsec); // (writes ".<temp>.mat": renamed to our temp)
                const char* tl = strrchr(f->temp_disk, '/');
                snprintf(made, sizeof made, "%.*s/.%s.mat", (int)(tl - f->temp_disk), f->temp_disk, tl + 1);
                if (!re_replace_file(made, sc->temp_disk)) o->count--; // (no sidecar written: nothing to commit)
            }
        }
    }
    for (uint32_t k = 0; k < nsec; k++) mesh_built_free(&secs[k]);
    // the blob kept (the UV updates are made on it; the way back, R4)
    if (res == TLINK_OK && blob) {
        char kept[TLINK_PATH_MAX];
        if (!tlink_kept_blob_path(c->content_disk, c->folder_vpath, c->begin->item_id, c->begin->name, kept, sizeof kept) ||
            !tl_stage_bytes(c, o, kept, "", blob, blob_n))
            res = tl_fail(o, TLINK_ERR_IO, "the blob could not be kept");
    }
done:
    free(tslot), free(tris), free(skw), free(csrc), free(vw);
    morph_build_free(&morph);
    tl_skel_free(&ts);
    tlink_rskm_free(sk), tlink_rskm_free(old);
    return res;
}

// ---- Skeleton --------------------------------------------------------------------------------------------------------
static TlinkErr tl_skeleton_one(const TlinkConvert* c, const TlSkel* ts, const char* vpath, TlinkStageResult* o) {
    char disk[TLINK_PATH_MAX];
    SkelMesh* old = tlink_disk_of(c->content_disk, c->beside ? c->asset_vpath : vpath, disk, sizeof disk) ? tlink_rskm_read(disk) : NULL;
    if (!old && c->beside) { // (the new name has no file yet: made from the mesh's)
        char src[600];
        snprintf(src, sizeof src, "%s", vpath);
        char* cut = strstr(src, "_tlender");
        if (cut) snprintf(cut, sizeof src - (size_t)(cut - src), ".rskm");
        old = tlink_disk_of(c->content_disk, src, disk, sizeof disk) ? tlink_rskm_read(disk) : NULL;
    }
    if (!old) return tl_fail(o, TLINK_ERR_NOT_FOUND, "the Skeletal Mesh is missing");
    // the skins keep their weights by bone index: the old bones must stay in their places
    for (uint32_t i = 0; old->nskins && i < old->nbones; i++)
        if (i >= ts->n || strcmp(old->bones[i].name, ts->name[i])) {
            tlink_rskm_free(old);
            return tl_fail(o, TLINK_ERR_INCOMPATIBLE, "the bones changed place: send the Mesh (it carries the skeleton)");
        }
    SkelMesh* sk = calloc(1, sizeof *sk);
    if (sk) *sk = *old, sk->bones = calloc(ts->n, sizeof(AnimBone));
    if (!sk || !sk->bones) {
        free(sk), tlink_rskm_free(old);
        return tl_fail(o, TLINK_ERR_NO_MEMORY, "no memory");
    }
    sk->nbones = sk->bone_cap = ts->n;
    for (uint32_t b = 0; b < ts->n; b++) tl_bone_bind(ts, b, &sk->bones[b]);
    tl_keep_sockets(o, sk, old);
    uint32_t np = 0;
    for (uint32_t i = 0; i < old->nparts; i++) {
        int b = old->parts[i].bone >= 0 && old->parts[i].bone < (int)old->nbones ? tl_bone_named(sk, old->bones[old->parts[i].bone].name) : -1;
        if (b >= 0) sk->parts[np] = old->parts[i], sk->parts[np++].bone = (AnimBoneId)b;
    }
    sk->nparts = np;
    tl_bones_gone(c, o, old, sk);
    TlinkErr res = tl_save_skel(c, o, sk, c->beside ? c->asset_vpath : vpath) ? TLINK_OK : tl_fail(o, TLINK_ERR_IO, "the skeleton could not be written");
    tlink_rskm_free(sk), tlink_rskm_free(old);
    return res;
}

static TlinkErr tl_skeleton(const TlinkConvert* c, const RaView* v, TlinkStageResult* o) {
    TlSkel ts;
    if (!v->count[RC_SKEL] || !tl_skel(v, 0, c->settings, &ts)) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "no skeleton in the blob");
    TlinkErr res = tl_skeleton_one(c, &ts, c->asset_vpath, o);
    // the model's other Skeletal Meshes on the same armature
    for (uint32_t i = 0; res == TLINK_OK && !c->beside && i < c->store->head.entry_count && o->count < TLINK_STAGE_MAX_FILES; i++) {
        const TlinkStoreEntry* e = &c->store->entries[i];
        const char* a = tlink_store_string(c->store, e->asset);
        if (e->kind != TLINK_KIND_MESH || !tl_ends(a, ".rskm") || !strcmp(a, c->asset_vpath) || (e->flags & (TLINK_ENTRY_BESIDE | TLINK_ENTRY_LOCKED))) continue;
        char disk[TLINK_PATH_MAX];
        SkelMesh* m = tlink_disk_of(c->content_disk, a, disk, sizeof disk) ? tlink_rskm_read(disk) : NULL;
        bool same = m && m->nbones && !strcmp(m->bones[0].name, ts.name[0]) && m->nbones <= ts.n && !strcmp(m->bones[m->nbones - 1].name, ts.name[m->nbones - 1]);
        tlink_rskm_free(m);
        if (same) res = tl_skeleton_one(c, &ts, a, o);
    }
    tl_skel_free(&ts);
    return res;
}

// ---- Animation -------------------------------------------------------------------------------------------------------
typedef struct TlFindSkel {
    const TlinkConvert* c;
    const TlSkel* ts;
    const uint8_t* tracked;
    SkelMesh* best;
    uint32_t score;
    char dir[TLINK_PATH_MAX];
} TlFindSkel;
static void tl_try_skel(TlFindSkel* f, const char* disk) {
    SkelMesh* m = tlink_rskm_read(disk);
    if (!m) return;
    uint32_t s = 0;
    for (uint32_t b = 0; b < f->ts->n; b++) s += f->tracked[b] && tl_bone_named(m, f->ts->name[b]) >= 0;
    if (!f->best || s > f->score) tlink_rskm_free(f->best), f->best = m, f->score = s;
    else tlink_rskm_free(m);
}
static void tl_list_skel(void* user, const char* name) {
    TlFindSkel* f = user;
    char p[TLINK_PATH_MAX];
    if (tl_ends(name, ".rskm") && !strstr(name, "_tlender") && snprintf(p, sizeof p, "%s/%s", f->dir, name) < (int)sizeof p) tl_try_skel(f, p);
}

// The Rivora's notifies, curves, bone keys and loop of the sequence being replaced
static void tl_keep_anim(const char* disk, AnimSeq* s, bool keep) {
    size_t n = 0;
    char* t = (char*)tl_read(disk, &n);
    if (!t) return;
    JsonDoc doc;
    char err[160];
    if (json_parse(t, n, &doc, err, sizeof err)) {
        s->loop = json_get_bool(&doc.root, "loop", true);
        const JsonValue* ns = json_get(&doc.root, "notifies");
        for (size_t i = 0; keep && i < json_len(ns) && s->nnotifies < 32; i++) {
            const JsonValue* o = json_at(ns, i);
            AnimNotify* q = &s->notifies[s->nnotifies++];
            snprintf(q->name, sizeof q->name, "%s", json_get_str(o, "name", "Notify"));
            q->time = (float)json_get_num(o, "time", 0.0), q->sound = (uint32_t)json_get_num(o, "sound", 0.0);
            q->volume = (float)json_get_num(o, "volume", 1.0), q->pitch = (float)json_get_num(o, "pitch", 1.0);
            snprintf(q->bone, sizeof q->bone, "%s", json_get_str(o, "bone", ""));
            q->follow = (uint8_t)json_get_bool(o, "follow", false);
        }
        const JsonValue* cv = json_get(&doc.root, "curves");
        for (size_t i = 0; keep && i < json_len(cv); i++) {
            const char* nm = json_get_str(json_at(cv, i), "name", "Curve");
            if (anim_curve_index(s, nm) >= 0) continue; // (the Tlender's morph track of that name wins)
            const JsonValue* keys = json_get(json_at(cv, i), "keys");
            uint32_t nk = (uint32_t)(json_len(keys) / 2);
            float* kt = nk ? malloc(sizeof(float) * 2 * nk) : NULL;
            for (uint32_t k = 0; kt && k < nk; k++) kt[k] = (float)json_num(json_at(keys, k * 2), 0.0), kt[nk + k] = (float)json_num(json_at(keys, k * 2 + 1), 0.0);
            if (kt) anim_curve_set(s, nm, kt, kt + nk, nk);
            free(kt);
        }
        const JsonValue* bk = json_get(&doc.root, "bone_keys");
        for (size_t i = 0; keep && i < json_len(bk); i++) {
            float q[4] = { 0, 0, 0, 1 };
            json_get_floats(json_at(bk, i), "q", q, 4);
            anim_bone_key_set(s, json_get_str(json_at(bk, i), "bone", ""), (float)json_get_num(json_at(bk, i), "time", 0.0), q);
        }
        json_free(&doc);
    }
    free(t);
}

static TlinkErr tl_animation(const TlinkConvert* c, const RaView* v, TlinkStageResult* o) {
    if (!v->count[RC_ANIM]) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "no animation in the blob");
    const RaAnim* an = RA_REC(v, RC_ANIM, RaAnim, 0);
    const RaTrack* tr = ra_at(v, an->tracks);
    int si = -1;
    for (uint32_t k = 0; k < an->track_count && si < 0; k++)
        if (tr[k].kind == RA_TRACK_BONE) si = RA_REC(v, RC_NODE, RaNode, tr[k].node)->ref;
    if (si < 0) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "the animation moves no bone");
    if (!an->frame_count || an->frame_count > 100000) return tl_fail(o, TLINK_ERR_TOO_BIG, "%u frames", an->frame_count);
    TlSkel ts;
    if (!tl_skel(v, (uint32_t)si, c->settings, &ts)) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "the skeleton has no bones");
    TlinkErr res = TLINK_OK;
    const RaTrack** track = calloc(ts.n, sizeof *track);
    uint8_t* tracked = calloc(ts.n, 1);
    uint32_t* from = malloc(sizeof(uint32_t) * ts.n); // output track -> blob bone
    M4 *rest = malloc(sizeof(M4) * ts.n), *pose = malloc(sizeof(M4) * ts.n), *wb = malloc(sizeof(M4) * ts.n);
    AnimSeq* sq = calloc(1, sizeof *sq);
    TlFindSkel f = { c, &ts, tracked, NULL, 0, "" };
    if (!track || !tracked || !from || !rest || !pose || !wb || !sq) {
        res = tl_fail(o, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    uint32_t ntracked = 0;
    for (uint32_t k = 0; k < an->track_count; k++)
        if (tr[k].kind == RA_TRACK_BONE && RA_REC(v, RC_NODE, RaNode, tr[k].node)->ref == si) {
            ntracked += !tracked[tr[k].bone];
            tracked[tr[k].bone] = 1, track[tr[k].bone] = &tr[k];
        }
    // the model's skeleton: the store's Skeletal Meshes, else the .rskm files of Mesh/
    for (uint32_t i = 0; i < c->store->head.entry_count; i++) {
        const TlinkStoreEntry* e = &c->store->entries[i];
        const char* a = tlink_store_string(c->store, e->asset);
        char d[TLINK_PATH_MAX];
        if (e->kind == TLINK_KIND_MESH && tl_ends(a, ".rskm") && !(e->flags & TLINK_ENTRY_BESIDE) && tlink_disk_of(c->content_disk, a, d, sizeof d)) tl_try_skel(&f, d);
    }
    if (!f.best) {
        char folder[TLINK_PATH_MAX];
        if (tlink_disk_of(c->content_disk, c->folder_vpath, folder, sizeof folder) && snprintf(f.dir, sizeof f.dir, "%s/Mesh", folder) < (int)sizeof f.dir)
            re_list_dir(f.dir, tl_list_skel, &f);
    }
    if (f.best && f.score * 2 < ntracked) {
        res = tl_fail(o, TLINK_ERR_INCOMPATIBLE, "%u of %u bones of the tracks are in %s: fewer than half", f.score, ntracked, f.best->name);
        goto done;
    }
    uint32_t nt = 0;
    for (uint32_t b = 0; b < ts.n; b++) {
        if (f.best && tl_bone_named(f.best, ts.name[b]) < 0) {
            o->dropped += tracked[b];
            continue;
        }
        from[nt++] = b;
    }
    if (o->dropped) tl_note(o, "%u bones not found: tracks left out", o->dropped);
    if (!nt) {
        res = tl_fail(o, TLINK_ERR_INCOMPATIBLE, "no bone of the animation is in the model");
        goto done;
    }
    uint32_t nf = an->frame_count, step = an->frame_step > 0 ? (uint32_t)an->frame_step : 1;
    float fps = (an->fps > 0.0f && an->fps < 1000.0f ? an->fps : 24.0f) / (float)step;
    if ((uint64_t)nf * nt > (1ull << 25)) {
        res = tl_fail(o, TLINK_ERR_TOO_BIG, "%u frames x %u bones", nf, nt);
        goto done;
    }
    sq->fps = fps, sq->nframes = nf, sq->ntracks = nt, sq->loop = true;
    sq->length = (float)(nf > 1 ? nf - 1 : 1) / fps;
    sq->rot = calloc((size_t)nf * nt * 4, sizeof(float)), sq->pos = calloc((size_t)nf * nt * 3, sizeof(float));
    sq->track_bone = calloc(nt, ANIM_NAME);
    if (!sq->rot || !sq->pos || !sq->track_bone) {
        res = tl_fail(o, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    for (uint32_t t = 0; t < nt; t++) snprintf(sq->track_bone[t], ANIM_NAME, "%s", ts.name[from[t]]);
    snprintf(sq->skeleton, sizeof sq->skeleton, "%s", f.best ? f.best->name : "");
    for (uint32_t b = 0; b < ts.n; b++) rest[b] = bone_rest(ts.arm.bones[b].head, ts.arm.bones[b].tail, ts.arm.bones[b].roll);
    for (uint32_t fr = 0; fr < nf; fr++) {
        for (uint32_t b = 0; b < ts.n; b++) {
            int p = ts.arm.bones[b].parent;
            M4 local;
            if (track[b]) {
                const float* sp = (const float*)ra_at(v, track[b]->samples) + (size_t)(track[b]->sample_count == 1 ? 0 : fr) * 10;
                local = ra_trs(sp, sp + 3, sp + 7);
            } else if (p >= 0) {
                M4 pi = m4_inv(&rest[p]);
                local = m4_mul(&pi, &rest[b]);
            } else local = rest[b];
            pose[b] = p >= 0 ? m4_mul(&pose[p], &local) : local;
            M4 w = m4_mul(&ts.world, &pose[b]);
            wb[b] = m4_to_engine(&w);
        }
        for (uint32_t t = 0; t < nt; t++) {
            uint32_t b = from[t];
            int p = ts.arm.bones[b].parent;
            AnimXf x;
            local_xf(p >= 0 ? &wb[p] : NULL, &wb[b], &x);
            memcpy(&sq->rot[((size_t)fr * nt + t) * 4], x.q, 16);
            memcpy(&sq->pos[((size_t)fr * nt + t) * 3], x.t, 12);
        }
    }
    // the morph targets' weights: a curve each
    float* mv = v->count[RC_MWGT] ? malloc(sizeof(float) * (size_t)nf * 2) : NULL;
    for (uint32_t i = 0; mv && i < v->count[RC_MWGT]; i++) {
        const RaMorphTrack* mt = RA_REC(v, RC_MWGT, RaMorphTrack, i);
        if (mt->anim != 0) continue;
        const float* w = ra_at(v, mt->samples);
        for (uint32_t fr = 0; w && fr < nf; fr++) mv[fr] = (float)fr / fps, mv[nf + fr] = w[mt->sample_count == 1 ? 0 : fr];
        if (w) anim_curve_set(sq, ra_str(v, RA_REC(v, RC_MRPH, RaMorph, mt->morph)->name), mv, mv + nf, nf);
    }
    free(mv);
    char disk[TLINK_PATH_MAX];
    if (!tlink_disk_of(c->content_disk, c->asset_vpath, disk, sizeof disk)) {
        res = tl_fail(o, TLINK_ERR_BAD_PATH, "path too long");
        goto done;
    }
    if (!c->beside && tlink_file_exists(disk)) tl_keep_anim(disk, sq, c->settings->keep_notifies);
    TlinkStaged* st = tlink_stage_add(o, c->content_disk, c->folder_vpath, disk, c->asset_vpath);
    if (!st || strlen(st->temp_disk) + 6 >= sizeof sq->path) {
        res = tl_fail(o, TLINK_ERR_BAD_PATH, "path too long");
        goto done;
    }
    snprintf(sq->path, sizeof sq->path, "%s", st->temp_disk);
    const char* base = strrchr(disk, '/');
    snprintf(sq->name, sizeof sq->name, "%s", base ? base + 1 : disk);
    char* dot = strrchr(sq->name, '.');
    if (dot) *dot = 0;
    if (!anim_seq_save(sq)) res = tl_fail(o, TLINK_ERR_IO, "the animation could not be written");
done:
    if (sq) free(sq->rot), free(sq->pos), free(sq->track_bone), free(sq->curve_keys), free(sq->bkeys), free(sq);
    free(track), free(tracked), free(from), free(rest), free(pose), free(wb);
    tlink_rskm_free(f.best);
    tl_skel_free(&ts);
    return res;
}

// ---- Texture ---------------------------------------------------------------------------------------------------------
// The image's size from its header (0: unknown)
static bool tl_image_size(const uint8_t* b, size_t n, const char* ext, uint32_t* w, uint32_t* h) {
    *w = *h = 0;
    if (!_stricmp(ext, "png") && n >= 24)
        *w = (uint32_t)b[16] << 24 | (uint32_t)b[17] << 16 | (uint32_t)b[18] << 8 | b[19], *h = (uint32_t)b[20] << 24 | (uint32_t)b[21] << 16 | (uint32_t)b[22] << 8 | b[23];
    else if (!_stricmp(ext, "jpg") || !_stricmp(ext, "jpeg"))
        for (size_t i = 2; i + 9 < n;) {
            if (b[i] != 0xFF) break;
            uint8_t mk = b[i + 1];
            if (mk == 0xFF) {
                i++;
                continue;
            }
            if (mk >= 0xC0 && mk <= 0xCF && mk != 0xC4 && mk != 0xC8 && mk != 0xCC) {
                *h = (uint32_t)b[i + 5] << 8 | b[i + 6], *w = (uint32_t)b[i + 7] << 8 | b[i + 8];
                break;
            }
            i += 2 + ((size_t)b[i + 2] << 8 | b[i + 3]);
        }
    else if (!_stricmp(ext, "tga") && n >= 18) *w = (uint32_t)b[12] | (uint32_t)b[13] << 8, *h = (uint32_t)b[14] | (uint32_t)b[15] << 8;
    else if (!_stricmp(ext, "exr")) { // the dataWindow attribute
        for (size_t i = 8; i + 40 < n && i < 65536; i++)
            if (!memcmp(b + i, "dataWindow\0box2i\0", 17)) {
                int32_t box[4];
                memcpy(box, b + i + 21, 16);
                if (box[2] >= box[0] && box[3] >= box[1]) *w = (uint32_t)(box[2] - box[0] + 1), *h = (uint32_t)(box[3] - box[1] + 1);
                break;
            }
    } else if (!_stricmp(ext, "hdr")) { // "-Y h +X w"
        for (size_t i = 0; i + 8 < n && i < 65536; i++)
            if (b[i] == '\n' && (b[i + 1] == '-' || b[i + 1] == '+') && b[i + 2] == 'Y') {
                char line[64] = "";
                memcpy(line, b + i + 1, n - i - 1 < 63 ? n - i - 1 : 63);
                char s1[4], s2[4];
                unsigned y, x;
                if (sscanf(line, "%3s %u %3s %u", s1, &y, s2, &x) == 4) *w = x, *h = y;
                break;
            }
    }
    return *w && *h;
}

static TlinkErr tl_image_check(const uint8_t* b, size_t n, const char* ext, TlinkStageResult* o) {
    uint32_t w, h;
    if (!tlink_image_magic_ok(b, n, ext)) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "the bytes are not a %s image", ext);
    if (!tl_image_size(b, n, ext, &w, &h)) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "the image has no size");
    if (w > 16384 || h > 16384) return tl_fail(o, TLINK_ERR_TOO_BIG, "%ux%u: textures up to 16384 a side", w, h);
    return TLINK_OK;
}

static TlinkErr tl_texture(const TlinkConvert* c, const uint8_t* data, size_t n, const char* ext, TlinkStageResult* o) {
    TlinkErr e = tl_image_check(data, n, ext, o);
    if (e != TLINK_OK) return e;
    char vpath[600], disk[TLINK_PATH_MAX];
    snprintf(vpath, sizeof vpath, "%s", c->asset_vpath);
    const char* dot = strrchr(vpath, '.');
    // the same path (what points at it keeps working); a format the old name would lie about too much gets its own file
    bool wic = !_stricmp(ext, "png") || !_stricmp(ext, "jpg") || !_stricmp(ext, "jpeg");
    bool old_wic = dot && (!_stricmp(dot, ".png") || !_stricmp(dot, ".jpg") || !_stricmp(dot, ".jpeg"));
    if (!dot || (_stricmp(dot + 1, ext) && !(wic && old_wic))) {
        tl_with_ext(c->asset_vpath, ext, vpath, sizeof vpath);
        if (c->entry) tl_note(o, "the format changed: written as .%s", ext);
    }
    if (!tlink_disk_of(c->content_disk, vpath, disk, sizeof disk) || !tl_stage_bytes(c, o, disk, vpath, data, n))
        return tl_fail(o, TLINK_ERR_IO, "the texture could not be written");
    return TLINK_OK;
}

// ---- Material --------------------------------------------------------------------------------------------------------
static TlinkErr tl_material(const TlinkConvert* c, const RaView* v, TlinkStageResult* o) {
    if (!v->count[RC_MATL]) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "no material in the blob");
    const RaMaterial* rm = RA_REC(v, RC_MATL, RaMaterial, 0);
    uint32_t ntex = v->count[RC_TEXR];
    if (ntex > 64) return tl_fail(o, TLINK_ERR_BAD_FORMAT, "%u textures", ntex);
    char(*tpath)[512] = calloc(ntex + 1, 512);
    TMat* tm = calloc(1, sizeof *tm);
    Material* m = calloc(1, sizeof *m);
    MatGraph* g = calloc(1, sizeof *g);
    TlinkErr res = TLINK_OK;
    if (!tpath || !tm || !m || !g) {
        res = tl_fail(o, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    for (uint32_t i = 0; i < ntex; i++) { // each texture's asset: the store's by its name, else its place in Textures/
        const RaTexture* t = RA_REC(v, RC_TEXR, RaTexture, i);
        const char* nm = ra_str(v, t->name);
        if (!nm[0]) {
            const char* p = ra_str(v, t->path);
            nm = p + strlen(p);
            while (nm > p && nm[-1] != '/' && nm[-1] != '\\') nm--;
        }
        if (!nm[0]) continue;
        int k = tlink_store_find(c->store, TLINK_KIND_TEXTURE, 0, nm);
        if (k >= 0 && *tlink_store_string(c->store, c->store->entries[k].asset)) {
            snprintf(tpath[i], 512, "%s", tlink_store_string(c->store, c->store->entries[k].asset));
            continue;
        }
        const char* ext = ra_str(v, t->ext);
        const char* dot = strrchr(nm, '.');
        if (!ext[0]) ext = dot ? dot + 1 : "png";
        if (ext[0] == '.') ext++;
        char file[80], vp[600], disk[TLINK_PATH_MAX];
        if (!tlink_item_file_name(nm, TLINK_KIND_TEXTURE, c->settings, file, sizeof file) ||
            !tlink_asset_vpath(c->folder_vpath, TLINK_KIND_TEXTURE, file, false, ext, vp, sizeof vp) || strlen(vp) >= 512)
            continue;
        snprintf(tpath[i], 512, "%s", vp);
        const uint8_t* bytes = ra_at(v, t->data);
        TlinkStageResult tmp = { 0 };
        if (bytes && t->size && tlink_disk_of(c->content_disk, vp, disk, sizeof disk) && !tlink_file_exists(disk) &&
            o->count + 1 < TLINK_STAGE_MAX_FILES && tl_image_check(bytes, (size_t)t->size, ext, &tmp) == TLINK_OK)
            tl_stage_bytes(c, o, disk, vp, bytes, (size_t)t->size);
    }
    ra_material(tm, v, rm, tpath);
    if (!tm->nodes) {
        res = tl_fail(o, TLINK_ERR_NO_MEMORY, "no memory");
        goto done;
    }
    int map[64];
    for (int i = 0; i < tm->nnodes && i < 64; i++) {
        const TNode* s = &tm->nodes[i];
        const MatNodeDef* d = mat_node_def_by_idname(s->idname);
        map[i] = d ? mat_graph_add(g, d->type, s->x, -s->y) : -1;
        if (map[i] < 0) continue;
        MatNode* n = &g->nodes[map[i]];
        for (int q = 0; q < 4; q++)
            if (s->prop[q] >= 0) n->prop[q] = s->prop[q];
        for (int q = 0; q < d->nin && q < MAT_NODE_MAX_IN && q < 32; q++) memcpy(n->in[q], s->in[q], 16);
        if (s->image[0]) snprintf(n->image, sizeof n->image, "%s", s->image);
    }
    m->blend_mode = 0;
    for (int i = 0; i < tm->nlinks; i++) {
        const int* l = tm->links[i];
        if (l[0] >= 0 && l[2] >= 0 && l[0] < 64 && l[2] < 64 && l[0] < tm->nnodes && l[2] < tm->nnodes && map[l[0]] >= 0 && map[l[2]] >= 0)
            mat_graph_link(g, map[l[0]], l[1], map[l[2]], l[3]);
        if (l[3] == 4 && l[2] >= 0 && l[2] < tm->nnodes && !strcmp(tm->nodes[l[2]].idname, "ShaderNodeBsdfPrincipled"))
            m->blend_mode = MAT_BLEND_MASKED;
    }
    if (rm->base_color[3] < 0.999f) m->blend_mode = MAT_BLEND_MASKED;
    if (m->blend_mode == MAT_BLEND_MASKED) m->two_sided = true;
    m->opacity_clip = MAT_OPACITY_CLIP_DEFAULT;
    m->resolution = ntex ? 2048 : 1024, m->anim_frames = 16, m->anim_res = 512, m->colored_shadow = true;
    m->graph = g;
    char disk[TLINK_PATH_MAX];
    TlinkStaged* f = tlink_disk_of(c->content_disk, c->asset_vpath, disk, sizeof disk) ? tlink_stage_add(o, c->content_disk, c->folder_vpath, disk, c->asset_vpath) : NULL;
    if (!f || strlen(f->temp_disk) + 6 >= sizeof m->path) {
        res = tl_fail(o, TLINK_ERR_IO, "the material could not be written");
        goto done;
    }
    snprintf(m->path, sizeof m->path, "%s", f->temp_disk);
    if (!mat_save(m)) res = tl_fail(o, TLINK_ERR_IO, "the material could not be written");
done:
    if (tm) free(tm->nodes);
    free(tpath), free(tm), free(m), free(g);
    return res;
}

// ---- The entry -------------------------------------------------------------------------------------------------------
TlinkErr tlink_convert(const TlinkConvert* c, TlinkStageResult* o) {
    size_t n = 0;
    uint8_t* data = tl_read(c->blob_disk, &n);
    if (!data) return tl_fail(o, TLINK_ERR_IO, "the received blob cannot be read");
    const TlinkSendBegin* b = c->begin;
    TlinkErr res;
    if (b->kind == TLINK_KIND_TEXTURE && b->format == TLINK_FMT_IMAGE) {
        char ext[9] = "";
        memcpy(ext, b->ext, 8);
        res = tl_texture(c, data, n, ext, o);
        free(data);
        return res;
    }
    RaView v;
    res = tl_view(data, n, &v, o);
    if (res != TLINK_OK) {
        free(data);
        return res;
    }
    // the blob kept of the mesh (the topology of a UV update; the old slot names of a Static Mesh)
    uint8_t* kept = NULL;
    size_t kn = 0;
    RaView kv;
    bool have_kept = false;
    if (b->kind == TLINK_KIND_MESH || b->kind == TLINK_KIND_UV) {
        uint64_t mid = b->item_id;
        const char* mname = b->name;
        for (uint32_t i = 0; b->kind == TLINK_KIND_UV && i < c->store->head.entry_count; i++) {
            const TlinkStoreEntry* e = &c->store->entries[i];
            if (e->kind == TLINK_KIND_MESH && !strcmp(tlink_store_string(c->store, e->asset), c->asset_vpath) &&
                !(c->beside && (e->flags & TLINK_ENTRY_BESIDE)))
                mid = e->item_id, mname = tlink_store_string(c->store, e->tl_name);
        }
        if (b->kind == TLINK_KIND_UV && c->beside) { // (asset_vpath is the new copy's: the item the UV belongs to)
            for (uint32_t i = 0; i < c->store->head.entry_count; i++) {
                const TlinkStoreEntry* e = &c->store->entries[i];
                if (e->kind == TLINK_KIND_MESH && (tlink_uv_item_id(e->item_id) == b->item_id || !strcmp(tlink_store_string(c->store, e->tl_name), b->name)))
                    mid = e->item_id, mname = tlink_store_string(c->store, e->tl_name);
            }
        }
        char path[TLINK_PATH_MAX];
        if (tlink_kept_blob_path(c->content_disk, c->folder_vpath, mid, mname, path, sizeof path) && (kept = tl_read(path, &kn)) != NULL) {
            TlinkStageResult tmp = { 0 };
            have_kept = tl_view(kept, kn, &kv, &tmp) == TLINK_OK;
        }
    }
    switch (b->kind) {
    case TLINK_KIND_MESH: res = tl_mesh(c, &v, NULL, have_kept ? &kv : NULL, data, n, o); break;
    case TLINK_KIND_UV:
        if (!have_kept) res = tl_fail(o, TLINK_ERR_INCOMPATIBLE, "no mesh received yet: send the Mesh first");
        else if (!tl_same_topology(&kv, &v)) res = tl_fail(o, TLINK_ERR_INCOMPATIBLE, "the mesh changed: send the Mesh first");
        else res = tl_mesh(c, &kv, &v, &kv, NULL, 0, o);
        break;
    case TLINK_KIND_SKELETON: res = tl_skeleton(c, &v, o); break;
    case TLINK_KIND_ANIMATION: res = tl_animation(c, &v, o); break;
    case TLINK_KIND_MATERIAL: res = tl_material(c, &v, o); break;
    case TLINK_KIND_TEXTURE: {
        const RaTexture* t = v.count[RC_TEXR] ? RA_REC(&v, RC_TEXR, RaTexture, 0) : NULL;
        const uint8_t* bytes = t ? ra_at(&v, t->data) : NULL;
        if (!bytes || !t->size) res = tl_fail(o, TLINK_ERR_BAD_FORMAT, "the texture carries no image");
        else {
            const char* ext = ra_str(&v, t->ext);
            res = tl_texture(c, bytes, (size_t)t->size, ext[0] == '.' ? ext + 1 : ext, o);
        }
        break;
    }
    default: res = tl_fail(o, TLINK_ERR_BAD_FORMAT, "unknown kind"); break;
    }
    free(kept), free(data);
    return res;
}

// ---- The test's blobs (tlink_apply_test.c): a bone chain, a strip of quads, an animation, a material -----------------
typedef struct TlW {
    uint8_t* p;
    size_t n, cap;
} TlW;
static uint64_t tl_put(TlW* w, const void* d, size_t n) { // aligned to 16; the offset
    size_t at = (w->n + 15) & ~(size_t)15;
    if (at + n > w->cap) {
        size_t cap = (at + n) * 2 + 4096;
        uint8_t* q = realloc(w->p, cap);
        if (!q) return 0;
        memset(q + w->cap, 0, cap - w->cap);
        w->p = q, w->cap = cap;
    }
    if (n) memcpy(w->p + at, d, n);
    w->n = at + n;
    return at;
}
static uint32_t tl_str(char* s, size_t* n, const char* v) {
    uint32_t at = (uint32_t)*n;
    strcpy(s + *n, v);
    *n += strlen(v) + 1;
    return at;
}

bool tlink_test_make_blob(const TlinkTestBlob* t, const char* path) {
    bool mesh = t->kind == TLINK_KIND_MESH || t->kind == TLINK_KIND_UV, anim = t->kind == TLINK_KIND_ANIMATION;
    uint32_t nb = t->bones, nx = anim ? t->extra_bones : 0, total = nb + nx, nq = mesh ? t->quads : 0, nf = anim ? t->frames : 0;
    size_t scap = 1024 + (size_t)total * 32;
    char* str = calloc(1, scap);
    size_t sn = 1;
    TlW w = { 0 };
    RaHeader h = { 0 };
    _Static_assert(sizeof(RaHeader) % 16 == 0, "the chunk table follows the header");
    tl_put(&w, &h, sizeof h);
    RaChunk ch[8];
    memset(ch, 0, sizeof ch);
    tl_put(&w, ch, sizeof ch);
    uint32_t used = 0;
#define TL_CHUNK(tag_, count_, off_, size_) (memcpy(ch[used].tag, tag_, 4), ch[used].count = (count_), ch[used].offset = (off_), ch[used].size = (size_), used++)
    RaNode node = { 0 };
    node.name = tl_str(str, &sn, "Armature"), node.parent = -1, node.kind = total ? RA_SKELETON : RA_EMPTY, node.ref = total ? 0 : -1;
    node.r[3] = 1.0f, node.s[0] = node.s[1] = node.s[2] = 1.0f;
    if (t->turn != 0.0f) node.r[2] = sinf(t->turn * 0.5f), node.r[3] = cosf(t->turn * 0.5f), node.t[0] = t->turn, node.t[2] = 0.5f * t->turn;
    RaBone* bones = calloc(total ? total : 1, sizeof(RaBone));
    for (uint32_t i = 0; i < total; i++) {
        char nm[32];
        if (i == 0) snprintf(nm, sizeof nm, "Root");
        else if (i < nb) snprintf(nm, sizeof nm, "B%u", i);
        else snprintf(nm, sizeof nm, "X%u", i - nb);
        bones[i].name = tl_str(str, &sn, nm), bones[i].parent = (int32_t)i - 1;
        bones[i].r[3] = 1.0f, bones[i].s[0] = bones[i].s[1] = bones[i].s[2] = 1.0f, bones[i].t[1] = i ? 0.1f : 0.0f;
        M4 id = m4_id();
        memcpy(bones[i].inv_bind, id.m, sizeof id.m);
        bones[i].inv_bind[13] = -0.1f * (float)i;
        bones[i].length = 0.1f;
    }
    if (total) {
        RaSkeleton sk = { node.name, total, 0 };
        sk.bones = tl_put(&w, bones, sizeof(RaBone) * total);
        uint64_t at = tl_put(&w, &sk, sizeof sk);
        TL_CHUNK("SKEL", 1, at, sizeof sk);
    }
    uint64_t nat = tl_put(&w, &node, sizeof node);
    TL_CHUNK("NODE", 1, nat, sizeof node);
    if (mesh && nq) {
        uint32_t nv = (nq + 1) * 2, ni = nq * 6;
        float *p = calloc(nv, 12), *nr = calloc(nv, 12), *uv = calloc(nv, 8), *wt = calloc(nv, 16);
        uint16_t* jn = calloc(nv, 8);
        uint32_t *ix = calloc(ni, 4), *src = calloc(nv, 4);
        for (uint32_t i = 0; i < nv; i++) {
            p[i * 3] = (i & 1) ? 0.2f + t->move : 0.0f, p[i * 3 + 2] = 0.1f * (float)(i / 2);
            nr[i * 3 + 1] = -1.0f;
            uv[i * 2] = (float)(i & 1) + t->uv_shift, uv[i * 2 + 1] = (float)(i / 2) / (float)nq;
            jn[i * 4] = (uint16_t)(total ? (i / 2) % total : 0), wt[i * 4] = 1.0f, src[i] = i;
        }
        for (uint32_t q = 0; q < nq; q++) {
            uint32_t a = q * 2, k[6] = { a, a + 1, a + 3, a, a + 3, a + 2 };
            memcpy(&ix[q * 6], k, sizeof k);
        }
        RaMesh m = { 0 };
        m.name = tl_str(str, &sn, t->name), m.vertex_count = nv, m.index_count = ni, m.submesh_count = 1;
        m.skeleton = total ? 0 : -1, m.flags = RA_NORMALS | RA_UVS | (total ? RA_SKIN : 0);
        m.positions = tl_put(&w, p, (size_t)nv * 12), m.normals = tl_put(&w, nr, (size_t)nv * 12), m.uvs = tl_put(&w, uv, (size_t)nv * 8);
        if (total) m.joints = tl_put(&w, jn, (size_t)nv * 8), m.weights = tl_put(&w, wt, (size_t)nv * 16);
        m.indices = tl_put(&w, ix, (size_t)ni * 4), m.source = tl_put(&w, src, (size_t)nv * 4);
        RaSubmesh sm = { 0, ni, 0, 0 };
        m.submeshes = tl_put(&w, &sm, sizeof sm);
        M4 id = m4_id();
        memcpy(m.bind, id.m, sizeof id.m);
        uint64_t at = tl_put(&w, &m, sizeof m);
        TL_CHUNK("MESH", 1, at, sizeof m);
        free(p), free(nr), free(uv), free(wt), free(jn), free(ix), free(src);
    }
    if (mesh || t->kind == TLINK_KIND_MATERIAL) {
        RaMaterial mt = { 0 };
        mt.name = tl_str(str, &sn, t->kind == TLINK_KIND_MATERIAL ? t->name : "Skin");
        mt.base_color[0] = 0.5f + t->move, mt.base_color[1] = 0.4f, mt.base_color[2] = 0.3f, mt.base_color[3] = 1.0f;
        mt.roughness = 0.6f, mt.ior = 1.45f;
        for (int k = 0; k < RA_TEX_COUNT; k++) mt.tex[k] = -1;
        if (t->tex_name && t->tex_name[0]) {
            RaTexture tx = { 0 };
            tx.name = tl_str(str, &sn, t->tex_name), tx.path = 0, tx.ext = tl_str(str, &sn, "png"), tx.channel = -1;
            tx.scale[0] = tx.scale[1] = 1.0f;
            mt.tex[RA_TEX_BASE] = 0;
            uint64_t at = tl_put(&w, &tx, sizeof tx);
            TL_CHUNK("TEXR", 1, at, sizeof tx);
        }
        uint64_t at = tl_put(&w, &mt, sizeof mt);
        TL_CHUNK("MATL", 1, at, sizeof mt);
    }
    if (anim && nf && total) {
        RaTrack* tr = calloc(total, sizeof *tr);
        float* s = calloc((size_t)nf * 10, 4);
        for (uint32_t b = 0; b < total; b++) {
            for (uint32_t f = 0; f < nf; f++) {
                float* q = &s[f * 10];
                float ang = (0.5f + t->move) * (float)f / (float)nf;
                q[0] = 0.0f, q[1] = b ? 0.1f : 0.0f, q[2] = 0.0f;
                q[3] = sinf(ang * 0.5f), q[4] = q[5] = 0.0f, q[6] = cosf(ang * 0.5f);
                q[7] = q[8] = q[9] = 1.0f;
            }
            tr[b].kind = RA_TRACK_BONE, tr[b].node = 0, tr[b].bone = b, tr[b].sample_count = nf;
            tr[b].samples = tl_put(&w, s, (size_t)nf * 40);
        }
        RaAnim a = { tl_str(str, &sn, t->name), 24.0f, 1, nf, 1, total, 0 };
        a.tracks = tl_put(&w, tr, sizeof *tr * total);
        uint64_t at = tl_put(&w, &a, sizeof a);
        TL_CHUNK("ANIM", 1, at, sizeof a);
        free(tr), free(s);
    }
    uint64_t sat = tl_put(&w, str, sn);
    TL_CHUNK("STR ", 0, sat, sn);
#undef TL_CHUNK
    memcpy(h.magic, "RASSET\0\0", 8);
    h.version = RA_VERSION, h.chunk_count = used, h.file_size = w.n, h.meters_per_unit = 1.0f, h.source = 1, h.flags = TLINK_RASSET_PARTIAL;
    bool ok = w.p != NULL;
    if (ok) memcpy(w.p, &h, sizeof h), memcpy(w.p + sizeof h, ch, sizeof ch); // (the chunk table right after the header)
    FILE* f = ok ? re_fopen(path, "wb") : NULL;
    ok = f && fwrite(w.p, 1, w.n, f) == w.n;
    if (f) fclose(f);
    free(w.p), free(str), free(bones);
    return ok;
}
