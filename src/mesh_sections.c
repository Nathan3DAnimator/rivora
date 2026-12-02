// (2026-11-26) Material slots: the sections' pieces (mesh_sections.h)
#include "mesh_sections.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "mesh_build.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"

// a mesh's sections (their ids) and its file's materials, by its id, made again when the meshes are read again
#define CACHE 1024
typedef struct SecInfo { uint32_t mesh, n, ids[RMESH_MAX_SECTIONS], mat[RMESH_MAX_SECTIONS]; } SecInfo;
static uint32_t (*g_defaults)(const char* mesh_vpath, uint32_t* out, uint32_t cap); // (the editor's: content_mesh_materials)
void mesh_sections_set_defaults(uint32_t (*fn)(const char*, uint32_t*, uint32_t)) { g_defaults = fn; }

typedef struct Kept { Entity piece, owner; uint32_t node; } Kept;
static struct {
    Kept* kept; // the pieces as of the last update (each frame they follow their owners)
    uint32_t nkept, kcap;
    SecInfo cache[CACHE];
    uint32_t gen;
    bool gen_set;
    uint32_t rev, changes; // (the world as last seen: nothing changed, nothing to do)
    const World* world;
    MeshSectionStats st;
} S;

static const SecInfo* info_of(uint32_t mesh) {
    uint32_t g = render_mesh_generation();
    if (!S.gen_set || g != S.gen) memset(S.cache, 0, sizeof S.cache), S.gen = g, S.gen_set = true;
    uint32_t h = (mesh * 2654435761u) % CACHE;
    for (uint32_t p = 0; p < 16; p++, h = (h + 1) % CACHE) {
        SecInfo* c = &S.cache[h];
        if (c->n && c->mesh == mesh) return c;
        if (!c->n) {
            c->mesh = mesh;
            c->n = render_mesh_sections(mesh, c->ids, RMESH_MAX_SECTIONS);
            if (!c->n) c->n = 1, c->ids[0] = mesh;
            memset(c->mat, 0, sizeof c->mat);
            uint32_t slot = render_mesh_slot(mesh);
            const char* vp = c->n > 1 ? render_mesh_vpath(slot) : "";
            if (vp && vp[0] && g_defaults) g_defaults(vp, c->mat, RMESH_MAX_SECTIONS);
            return c;
        }
    }
    static SecInfo one; // (the table full: one section, as before)
    one.mesh = mesh, one.n = 1, one.ids[0] = mesh;
    return &one;
}

uint32_t mesh_sections_count(uint32_t mesh_id) { return info_of(mesh_id)->n; }

uint32_t mesh_sections_material(const CStaticMesh* sm, uint32_t slot) {
    if (!sm) return 0;
    uint32_t own = slot == 0 ? sm->material : slot <= 7 ? sm->slot_material[slot - 1] : 0;
    if (own) return own;
    const SecInfo* c = info_of(sm->mesh);
    return slot < c->n ? c->mat[slot] : 0;
}

const MeshSectionStats* mesh_sections_stats(void) { return &S.st; }

typedef struct Piece { Entity e, owner; uint32_t node, mesh; } Piece;
static int by_owner(const void* a, const void* b) {
    const Piece *x = a, *y = b;
    return x->owner < y->owner ? -1 : x->owner > y->owner ? 1 : (int)x->node - (int)y->node;
}

// A piece kept as its owner's section (its place, its look, its section's mesh, its slot's material): touched when it
// changed. False: either gone or not a Static Mesh any more
static bool sync_piece(World* w, Entity piece, Entity owner, uint32_t node) {
    const CStaticMesh* om = ecs_get(w, owner, COMP_STATIC_MESH);
    const CTransform* ot = ecs_get(w, owner, COMP_TRANSFORM);
    CStaticMesh* sm = ecs_get(w, piece, COMP_STATIC_MESH);
    CTransform* tr = ecs_get(w, piece, COMP_TRANSFORM);
    if (!om || !ot || !sm || !tr) return false;
    const SecInfo* c = info_of(om->mesh);
    CStaticMesh want = *om;
    want.mesh = node < c->n ? c->ids[node] : om->mesh;
    want.material = mesh_sections_material(om, node);
    memset(want.slot_material, 0, sizeof want.slot_material);
    if (memcmp(&want, sm, sizeof want) || memcmp(ot, tr, sizeof *tr)) {
        *sm = want, *tr = *ot;
        ecs_touch(w, piece);
    }
    return true;
}

void mesh_sections_update(World* w) {
    double t0 = re_time_seconds();
    if (S.world == w && w->revision == S.rev && w->changes == S.changes) {
        // (2026-11-26, bug-fixer) nothing added or removed: the pieces still follow their owners. The Details writes an
        // owner's fields (a slot's material, its color, its place) without logging a change (the renderer redraws the
        // selection anyway), so "the world changed" alone left the pieces as they were: Material Slot 1 changed, the mesh
        // didn't. The pieces kept at the last update, compared (a few memcmp each)
        bool gone = false;
        for (uint32_t k = 0; k < S.nkept; k++)
            gone |= !ecs_alive(w, S.kept[k].piece) || !ecs_alive(w, S.kept[k].owner) ||
                    !sync_piece(w, S.kept[k].piece, S.kept[k].owner, S.kept[k].node);
        S.changes = w->changes; // (its own touches)
        if (gone) S.rev = w->revision - 1u; // (one gone without a change logged: the next frame looks at all of them)
        S.st.sync_ms = (re_time_seconds() - t0) * 1000.0;
        return;
    }
    S.world = w;
    // the pieces there are now, by owner
    uint32_t np = 0, cap = 0;
    Piece* pc = NULL;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        const uint64_t need = COMP_BIT(COMP_ATTACH) | COMP_BIT(COMP_STATIC_MESH);
        if ((a->mask & need) != need || !a->count) continue;
        const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
        const CStaticMesh* sm = ecs_arch_column(a, COMP_STATIC_MESH);
        const Entity* ents = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            if (at[i].kind != ATTACH_SECTION) continue;
            if (np == cap) {
                Piece* n = realloc(pc, sizeof(Piece) * (cap = cap ? cap * 2 : 64)); // (an edit's, not every frame: the world changed)
                if (!n) break;
                pc = n;
            }
            pc[np++] = (Piece){ ents[i], (Entity)at[i].owner, at[i].node, sm[i].mesh };
        }
    }
    if (np > 1) qsort(pc, np, sizeof(Piece), by_owner);
    // the owners: each Static Mesh not a piece itself; what its sections want against what it has
    Entity* drop = NULL;
    uint32_t ndrop = 0, dcap = 0;
    typedef struct Make { Entity owner; uint32_t n; } Make;
    Make* make = NULL;
    uint32_t nmake = 0, mcap = 0;
    uint32_t actors = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        const uint64_t need = COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_TRANSFORM);
        if ((a->mask & need) != need || !a->count) continue;
        const CAttach* at = (a->mask & COMP_BIT(COMP_ATTACH)) ? ecs_arch_column(a, COMP_ATTACH) : NULL;
        const CStaticMesh* sm = ecs_arch_column(a, COMP_STATIC_MESH);
        const Entity* ents = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            if (at && at[i].kind == ATTACH_SECTION) continue;
            const SecInfo* c = info_of(sm[i].mesh);
            // its pieces (sorted by owner: a binary search to the first)
            uint32_t lo = 0, hi = np;
            while (lo < hi) {
                uint32_t mid = (lo + hi) / 2;
                if (pc[mid].owner < ents[i]) lo = mid + 1;
                else hi = mid;
            }
            uint32_t have = 0;
            bool right = true;
            for (uint32_t k = lo; k < np && pc[k].owner == ents[i]; k++) {
                have++;
                right &= pc[k].node == have && have < c->n && pc[k].mesh == c->ids[have];
            }
            if (c->n > 1) actors++;
            if (right && have == c->n - 1) continue;
            for (uint32_t k = lo; k < np && pc[k].owner == ents[i]; k++) { // (wrong: all of them made again)
                if (ndrop == dcap) {
                    Entity* n = realloc(drop, sizeof(Entity) * (dcap = dcap ? dcap * 2 : 64));
                    if (!n) break;
                    drop = n;
                }
                drop[ndrop++] = pc[k].e;
                pc[k].owner = ENTITY_NONE;
            }
            if (c->n > 1) {
                if (nmake == mcap) {
                    Make* n = realloc(make, sizeof(Make) * (mcap = mcap ? mcap * 2 : 32));
                    if (!n) continue;
                    make = n;
                }
                make[nmake++] = (Make){ ents[i], c->n };
            }
        }
    }
    // the orphans (an owner gone, or not a Static Mesh any more)
    for (uint32_t k = 0; k < np; k++) {
        if (pc[k].owner == ENTITY_NONE) continue;
        const CStaticMesh* o = ecs_alive(w, pc[k].owner) ? ecs_get(w, pc[k].owner, COMP_STATIC_MESH) : NULL;
        if (o) continue;
        if (ndrop == dcap) {
            Entity* n = realloc(drop, sizeof(Entity) * (dcap = dcap ? dcap * 2 : 64));
            if (!n) break;
            drop = n;
        }
        drop[ndrop++] = pc[k].e;
    }
    for (uint32_t k = 0; k < ndrop; k++) ecs_destroy(w, drop[k]);
    S.st.cleared += ndrop;
    for (uint32_t m = 0; m < nmake; m++) {
        for (uint32_t s = 1; s < make[m].n; s++) {
            Entity p = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_ATTACH));
            if (p == ENTITY_NONE) break;
            CAttach* at = ecs_get(w, p, COMP_ATTACH);
            memset(at, 0, sizeof *at);
            at->owner = make[m].owner, at->parent = make[m].owner, at->kind = ATTACH_SECTION, at->node = s;
            at->scale[0] = at->scale[1] = at->scale[2] = 1.0f;
            const CName* on = ecs_get(w, make[m].owner, COMP_NAME);
            snprintf(((CName*)ecs_get(w, p, COMP_NAME))->text, RE_NAME_MAX, "%s #%u", on ? on->text : "Section", s);
            S.st.made++;
        }
    }
    free(drop), free(make), free(pc);
    // every piece kept on its owner: its place, its look, its section's mesh and its slot's material (and kept in the
    // list the frames without a change walk)
    uint32_t pieces = 0;
    S.nkept = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* a = &w->archetypes[ai];
        const uint64_t need = COMP_BIT(COMP_ATTACH) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_TRANSFORM);
        if ((a->mask & need) != need || !a->count) continue;
        const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
        const Entity* ents = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            if (at[i].kind != ATTACH_SECTION || !ecs_alive(w, (Entity)at[i].owner)) continue;
            if (!sync_piece(w, ents[i], (Entity)at[i].owner, at[i].node)) continue;
            pieces++;
            if (S.nkept == S.kcap) {
                Kept* n = realloc(S.kept, sizeof(Kept) * (S.kcap = S.kcap ? S.kcap * 2 : 64)); // (an edit's, not every frame)
                if (!n) continue;
                S.kept = n;
            }
            S.kept[S.nkept++] = (Kept){ ents[i], (Entity)at[i].owner, at[i].node };
        }
    }
    S.rev = w->revision, S.changes = w->changes; // (after its own edits: they're its)
    S.st.actors = actors, S.st.pieces = pieces;
    S.st.ms = (re_time_seconds() - t0) * 1000.0;
}

// (2026-11-26, bug-fixer) the material_slots test: the first piece's slot set on its owner as the Details sets it (the
// field written, no change logged), one update: the piece must wear it (then the slot as it was)
bool mesh_sections_slot_check(World* w, uint32_t material) {
    mesh_sections_update(w);
    if (!S.nkept) return printf("[RealEngine] FAIL: material slot change: no piece to change\n"), false;
    const Kept k = S.kept[0];
    CStaticMesh* om = ecs_get(w, k.owner, COMP_STATIC_MESH);
    const CStaticMesh* pm = ecs_get(w, k.piece, COMP_STATIC_MESH);
    if (!om || !pm || k.node < 1 || k.node > 7) return printf("[RealEngine] FAIL: material slot change: the piece has no owner\n"), false;
    uint32_t was = om->slot_material[k.node - 1], before = pm->material, changes = w->changes;
    om->slot_material[k.node - 1] = material; // (the Details: no ecs_touch)
    mesh_sections_update(w);
    pm = ecs_get(w, k.piece, COMP_STATIC_MESH);
    bool worn = pm && pm->material == material, logged = w->changes != changes; // (logged: the renderer sends it again)
    om->slot_material[k.node - 1] = was;
    mesh_sections_update(w);
    pm = ecs_get(w, k.piece, COMP_STATIC_MESH);
    bool back = pm && pm->material == before;
    printf("[RealEngine] Material slot change: slot %u %08x -> %08x on its owner; the piece %s it%s; set back %s\n", k.node, before, material,
           worn ? "wears" : "does NOT wear", logged ? " (sent to the renderer)" : " (NOT sent to the renderer)", back ? "yes" : "NO");
    bool ok = material != before && worn && logged && back;
    if (!ok) printf("[RealEngine] FAIL: material slot change: the section's piece didn't take the slot's new material\n");
    return ok;
}

// --- The test ---
static bool tri_mesh(float x0, uint32_t ntri, MeshBuilt* out) { // a strip of triangles at x0 (its own corners)
    GpuVertex* v = calloc((size_t)ntri * 3, sizeof(GpuVertex));
    if (!v) return false;
    for (uint32_t t = 0; t < ntri; t++)
        for (int k = 0; k < 3; k++) {
            GpuVertex* g = &v[t * 3 + k];
            g->pos[0] = x0 + (float)t * 10.0f + (k == 1 ? 10.0f : 0.0f), g->pos[1] = k == 2 ? 10.0f : 0.0f, g->pos[2] = 0.0f;
            g->uv2[0] = g->uv2[1] = 0.5f;
        }
    bool ok = mesh_build_corners(v, ntri, true, out);
    free(v);
    return ok;
}

bool mesh_sections_selftest(const char* scratch) {
    bool ok = true;
    re_make_dirs(scratch);
    MeshBuilt secs[3], back[RMESH_MAX_SECTIONS], one;
    memset(secs, 0, sizeof secs);
    bool built = tri_mesh(0.0f, 20, &secs[0]) && tri_mesh(1000.0f, 7, &secs[1]) && tri_mesh(2000.0f, 3, &secs[2]);
    char path[700], old[700];
    snprintf(path, sizeof path, "%s/Sections.rmesh", scratch);
    snprintf(old, sizeof old, "%s/Single.rmesh", scratch);
    bool wrote = built && rmesh_write_sections(path, secs, 3);
    uint32_t n = wrote ? rmesh_read_all(path, back, RMESH_MAX_SECTIONS, 1u << 20, 1u << 22) : 0;
    bool same = n == 3;
    for (uint32_t k = 0; same && k < 3; k++)
        same = back[k].nv == secs[k].nv && back[k].ni == secs[k].ni && !memcmp(back[k].idx, secs[k].idx, 4u * secs[k].ni) &&
               !memcmp(back[k].v, secs[k].v, sizeof(GpuVertex) * secs[k].nv) && !(back[k].flags & RMESH_SECTIONS);
    // the old reader (rmesh_read): the file as its section 0 alone
    bool sec0 = rmesh_read(path, &one, 1u << 20, 1u << 22) && one.nv == secs[0].nv && one.ni == secs[0].ni;
    mesh_built_free(&one);
    // a v4 file (one mesh, its version 4): still read, as one section
    bool v4 = rmesh_write(old, &secs[1]);
    if (v4) {
        FILE* f = re_fopen(old, "r+b");
        uint32_t ver = 4u;
        v4 = f && fseek(f, 4, SEEK_SET) == 0 && fwrite(&ver, 4, 1, f) == 1;
        if (f) fclose(f);
    }
    MeshBuilt o4[2];
    uint32_t n4 = v4 ? rmesh_read_all(old, o4, 2, 1u << 20, 1u << 22) : 0;
    bool v4ok = n4 == 1 && o4[0].ni == secs[1].ni;
    for (uint32_t k = 0; k < n4; k++) mesh_built_free(&o4[k]);
    // (2026-11-26, bug-fixer) v3 and v2 (the same blocks without morphs or colors), v1 (no LODs: processed once), and a
    // v4 file with the sections' flag set (written before v5: one mesh, the flag not read)
    bool vold[4] = { false, false, false, false };
    for (uint32_t ver = 1; ver <= 4; ver++) {
        char vp[700];
        snprintf(vp, sizeof vp, "%s/Old_v%u.rmesh", scratch, ver);
        const MeshBuilt* src = ver == 4 ? &secs[0] : &secs[1];
        FILE* f = re_fopen(vp, "wb");
        RMeshHeader h = { RMESH_MAGIC, ver, src->nv, src->ni, { src->mn[0], src->mn[1], src->mn[2] }, { src->mx[0], src->mx[1], src->mx[2] }, src->area,
                          ver == 4 ? RMESH_SECTIONS : 0u };
        bool w = f && fwrite(&h, sizeof h, 1, f) == 1 && (ver < 2 || fwrite(&src->lods, sizeof src->lods, 1, f) == 1) &&
                 fwrite(src->v, sizeof(GpuVertex), src->nv, f) == src->nv && fwrite(src->idx, 4, src->ni, f) == src->ni;
        if (w && ver == 4) { // (what v5 would read as more sections: a count and section 1's blocks; a v4 reader stops)
            uint32_t extra = 1;
            w = fwrite(&extra, 4, 1, f) == 1;
        }
        if (f) fclose(f);
        MeshBuilt ob[RMESH_MAX_SECTIONS];
        uint32_t no = w ? rmesh_read_all(vp, ob, RMESH_MAX_SECTIONS, 1u << 20, 1u << 22) : 0;
        vold[ver - 1] = no == 1 && ob[0].ni > 0 && ob[0].ni % 3u == 0u && ob[0].lods.count >= 1 &&
                        (ver == 1 || (ob[0].ni == src->ni && ob[0].nv == src->nv)) && !(ob[0].flags & RMESH_SECTIONS);
        for (uint32_t k = 0; k < no; k++) mesh_built_free(&ob[k]);
    }
    printf("[RealEngine] mesh_sections: old files read as one mesh: v1 %d, v2 %d, v3 %d, v4 with the sections' flag %d\n", vold[0], vold[1], vold[2], vold[3]);
    if (!vold[0] || !vold[1] || !vold[2] || !vold[3]) printf("[RealEngine] FAIL: mesh_sections: an old .rmesh (v1-v4) isn't read as one mesh\n"), ok = false;
    // a damaged section: the ones before it
    bool cut = false;
    {
        char tpath[700];
        snprintf(tpath, sizeof tpath, "%s/Cut.rmesh", scratch);
        FILE* in = re_fopen(path, "rb");
        FILE* out = re_fopen(tpath, "wb");
        long sz = 0;
        if (in && out) {
            fseek(in, 0, SEEK_END), sz = ftell(in), fseek(in, 0, SEEK_SET);
            char* buf = malloc((size_t)sz);
            if (buf && fread(buf, 1, (size_t)sz, in) == (size_t)sz) fwrite(buf, 1, (size_t)(sz - 64), out); // (the last section's end cut)
            free(buf);
        }
        if (in) fclose(in);
        if (out) fclose(out);
        MeshBuilt cb[RMESH_MAX_SECTIONS];
        uint32_t nc = rmesh_read_all(tpath, cb, RMESH_MAX_SECTIONS, 1u << 20, 1u << 22);
        cut = nc == 2;
        for (uint32_t k = 0; k < nc; k++) mesh_built_free(&cb[k]);
    }
    printf("[RealEngine] mesh_sections: 3 sections written %d, read back %u the same %d; the old reader sees section 0 %d; a v4 file read %d; a "
           "file cut in its last section keeps the first 2 %d\n",
           wrote, n, same, sec0, v4ok, cut);
    for (uint32_t k = 0; k < n; k++) mesh_built_free(&back[k]);
    for (int k = 0; k < 3; k++) mesh_built_free(&secs[k]);
    if (!wrote || !same) printf("[RealEngine] FAIL: mesh_sections: the sections didn't read back the same\n"), ok = false;
    if (!sec0) printf("[RealEngine] FAIL: mesh_sections: the old reader misread the file\n"), ok = false;
    if (!v4ok) printf("[RealEngine] FAIL: mesh_sections: a v4 file isn't read\n"), ok = false;
    if (!cut) printf("[RealEngine] FAIL: mesh_sections: a damaged section lost the others\n"), ok = false;
    if (ok) printf("[RealEngine] mesh_sections: ok\n");
    return ok;
}
