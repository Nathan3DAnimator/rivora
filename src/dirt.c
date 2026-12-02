// (N15, lote 5 fazenda) Dirt and mud on actors (dirt.h).
#include "dirt.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "render_gpu.h"
#include "vkctx.h"

#define DIRT_MAX 256
#define DIRT_MESHES 128

static struct {
    struct { Entity e; DirtLevels l; } a[DIRT_MAX];
    uint32_t n;
    GpuBuf tab[RE_FRAMES_IN_FLIGHT];        // (a uint32 an entity: dirt_pack)
    uint32_t* written[RE_FRAMES_IN_FLIGHT]; // what each slot's table holds (cleared before it is filled again)
    uint32_t nwritten[RE_FRAMES_IN_FLIGHT], cap[RE_FRAMES_IN_FLIGHT];
    uint32_t meshes[DIRT_MESHES], nmeshes;
} D;

static float sat(float x) { return !(x > 0.0f) ? 0.0f : x > 1.0f ? 1.0f : x; }
void dirt_set_levels(Entity e, const DirtLevels* in) {
    if (!e || !in) return;
    DirtLevels l = { sat(in->dust), sat(in->splash), sat(in->caked), sat(in->clog), in->splash_height_cm > 0.0f ? in->splash_height_cm : 0.0f };
    bool clean = dirt_pack(&l) == 0u; // (under half a step of every level: forgotten)
    for (uint32_t i = 0; i < D.n; i++)
        if (D.a[i].e == e) {
            if (clean) D.a[i] = D.a[--D.n];
            else D.a[i].l = l;
            return;
        }
    if (!clean && D.n < DIRT_MAX) D.a[D.n].e = e, D.a[D.n].l = l, D.n++;
}
bool dirt_get_levels(Entity e, DirtLevels* l) {
    for (uint32_t i = 0; i < D.n; i++)
        if (D.a[i].e == e) {
            if (l) *l = D.a[i].l;
            return true;
        }
    if (l) memset(l, 0, sizeof *l);
    return false;
}
void dirt_set(Entity e, float dirt, float mud) {
    DirtLevels l;
    dirt_get_levels(e, &l);
    l.dust = dirt, l.splash = mud;
    dirt_set_levels(e, &l);
}
bool dirt_get(Entity e, float* dirt, float* mud) {
    DirtLevels l;
    bool on = dirt_get_levels(e, &l);
    if (dirt) *dirt = l.dust;
    if (mud) *mud = l.splash;
    return on;
}
float dirt_clog_next(float clog, float slip, float soil_wet, float speed_ms, float dt) {
    clog = sat(clog);
    if (!(dt > 0.0f)) return clog;
    // fills with the slip on wet soil (dry soil doesn't stick under 0.25 of wetness): ~4 s of full slip in soaked soil
    float wet = sat((soil_wet - 0.25f) / 0.5f), s = sat(fabsf(slip));
    float fill = wet * s * 0.25f;
    // thrown off by the wheel's speed on firm ground (from 1 m/s; ~10 s at 10 m/s)
    float shed = (1.0f - wet) * fmaxf(fabsf(speed_ms) - 1.0f, 0.0f) * 0.012f;
    return sat(clog + (fill * (1.0f - clog) - shed * clog) * (dt > 1.0f ? 1.0f : dt));
}
void dirt_dry_step(DirtLevels* l, float dt, float dry_s) {
    if (!l || !(dt > 0.0f) || !(dry_s > 0.0f)) return;
    float moved = sat(l->splash) * (1.0f - powf(0.5f, dt / dry_s));
    l->splash = sat(l->splash) - moved;
    l->caked = sat(sat(l->caked) + moved);
}
uint32_t dirt_count(void) { return D.n; }
void dirt_clear(void) { D.n = 0; }
uint32_t dirt_meshes(uint32_t* out, uint32_t cap) {
    uint32_t n = D.nmeshes < cap ? D.nmeshes : cap;
    if (out) memcpy(out, D.meshes, n * sizeof *out);
    return n;
}
static void mesh_add(uint32_t m) {
    for (uint32_t i = 0; i < D.nmeshes; i++)
        if (D.meshes[i] == m) return;
    if (D.nmeshes < DIRT_MESHES) D.meshes[D.nmeshes++] = m;
}
static bool put(uint32_t slot, uint32_t* tab, uint32_t idx, uint32_t v) {
    if (D.nwritten[slot] == D.cap[slot]) {
        uint32_t nc = D.cap[slot] ? D.cap[slot] * 2u : 1024u;
        uint32_t* nw = realloc(D.written[slot], sizeof(uint32_t) * nc); // (grows with the dirty parts: a few times a session)
        if (!nw) return false;
        D.written[slot] = nw, D.cap[slot] = nc;
    }
    D.written[slot][D.nwritten[slot]++] = idx;
    tab[idx] = v;
    return true;
}

void dirt_fill_frame(struct VkCtx* vk, World* w, struct GpuFrame* fr, uint32_t slot) {
    fr->dirt_buf = 0, fr->dirt_count = 0;
    D.nmeshes = 0;
    for (uint32_t i = 0; i < D.n; i++) // (gone: forgotten)
        if (!ecs_alive(w, D.a[i].e)) D.a[i--] = D.a[--D.n];
    GpuBuf* b = &D.tab[slot];
    if (!D.n && !D.nwritten[slot]) return;
    if (!b->buffer && !gpu_buf_create(vk, b, (VkDeviceSize)RE_ECS_MAX_ENTITIES * 4u, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true)) return;
    uint32_t* tab = b->mapped;
    if (!tab) return;
    for (uint32_t i = 0; i < D.nwritten[slot]; i++) tab[D.written[slot][i]] = 0; // (what it held: cleared)
    D.nwritten[slot] = 0;
    if (!D.n) return;
    for (uint32_t i = 0; i < D.n; i++) {
        put(slot, tab, entity_index(D.a[i].e), dirt_pack(&D.a[i].l));
        const CStaticMesh* m = ecs_get(w, D.a[i].e, COMP_STATIC_MESH);
        if (m) mesh_add(m->mesh);
    }
    // what they own (a vehicle's components, a skeletal mesh's parts: up to 3 owners up)
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_ATTACH)) || !(a->mask & COMP_BIT(COMP_STATIC_MESH))) continue;
        const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
        const CStaticMesh* sm = ecs_arch_column(a, COMP_STATIC_MESH);
        const Entity* ents = ecs_arch_entities(a);
        for (uint32_t r = 0; r < a->count; r++) {
            Entity o = at[r].owner;
            uint32_t v = 0;
            for (int up = 0; up < 3 && o && !v; up++) {
                v = tab[entity_index(o)];
                if (!v) {
                    const CAttach* oa = ecs_get(w, o, COMP_ATTACH);
                    o = oa ? oa->owner : 0;
                }
            }
            if (v && !tab[entity_index(ents[r])] && !sm[r].widget) put(slot, tab, entity_index(ents[r]), v), mesh_add(sm[r].mesh);
        }
    }
    fr->dirt_buf = b->addr, fr->dirt_count = D.n;
}

void dirt_shutdown(struct VkCtx* vk) {
    for (int k = 0; k < RE_FRAMES_IN_FLIGHT; k++) {
        gpu_buf_destroy(vk, &D.tab[k]);
        free(D.written[k]), D.written[k] = NULL, D.nwritten[k] = D.cap[k] = 0;
    }
}
