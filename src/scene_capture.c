// Scene Capture (N7): scene_capture.h. The CPU side: the cameras, their slots, the budget; render.c renders them
// (render_capture) and reads back which ones the screens showed (render_capture_seen).
#include "scene_capture.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "components.h"
#include "material.h"
#include "platform.h"
#include "render.h"
#include "vkctx.h"

static struct {
    Entity cam[SCAP_MAX];    // the camera in each slot (ENTITY_NONE: free)
    double last[SCAP_MAX];   // its last render (s)
    uint32_t seen_until[SCAP_MAX]; // a screen showed it: wanted until this frame
    bool other[SCAP_MAX];    // (N7) held by a Widget Component (scene_capture_claim), not a camera
    Entity widget[SCAP_MAX]; // ... its widget
    uint32_t frame;
    uint32_t per_frame;
    SceneCaptureStats st;
} C;

static void (*g_ww_render)(struct VkCtx* vk, void* cmd, World* w);
static void (*g_ww_end)(void);
void scene_capture_set_widget_hooks(void (*render)(struct VkCtx* vk, void* cmd, World* w), void (*end_play)(void)) { g_ww_render = render, g_ww_end = end_play; }

static int slot_of(Entity e) {
    for (int i = 0; i < SCAP_MAX; i++)
        if (C.cam[i] == e && e && !C.other[i]) return i;
    return -1;
}
int scene_capture_claim(Entity owner) {
    for (int i = 0; i < SCAP_MAX; i++)
        if (!C.cam[i] && owner) {
            C.cam[i] = owner, C.other[i] = true, C.last[i] = -1e9, C.seen_until[i] = 0, C.st.renders[i] = 0;
            return i;
        }
    return -1;
}
void scene_capture_release(int slot) {
    if (slot >= 0 && slot < SCAP_MAX) C.cam[slot] = ENTITY_NONE, C.other[slot] = false, C.widget[slot] = ENTITY_NONE;
}
void scene_capture_set_widget(int slot, Entity widget) {
    if (slot >= 0 && slot < SCAP_MAX && C.other[slot]) C.widget[slot] = widget;
}
Entity scene_capture_widget(Entity owner) {
    for (int i = 0; i < SCAP_MAX; i++)
        if (C.other[i] && C.cam[i] == owner && owner) return C.widget[i];
    return ENTITY_NONE;
}
bool scene_capture_slot_seen(int slot) { return slot >= 0 && slot < SCAP_MAX && C.seen_until[slot] >= C.frame; }
bool scene_capture_watched(Entity camera) {
    int s = slot_of(camera);
    return s >= 0 && C.seen_until[s] >= C.frame;
}
int scene_capture_slot(World* w, Entity camera) {
    const CCamera* c = camera && ecs_alive(w, camera) ? ecs_get(w, camera, COMP_CAMERA) : NULL;
    if (!c || !c->capture_w) return -1;
    int s = slot_of(camera);
    for (int i = 0; i < SCAP_MAX && s < 0; i++)
        if (!C.cam[i]) C.cam[i] = camera, C.last[i] = -1e9, C.seen_until[i] = 0, C.st.renders[i] = 0, s = i;
    return s;
}
void scene_capture_set_camera(World* w, Entity camera, uint32_t width, float hz) {
    CCamera* c = camera && ecs_alive(w, camera) ? ecs_get(w, camera, COMP_CAMERA) : NULL;
    if (!c) return;
    c->capture_w = width ? (width < 32 ? 32 : width > 1920 ? 1920 : width) : 0;
    c->capture_hz = hz;
    ecs_touch(w, camera);
}
static bool screen_param(World* w, Entity screen, const char* name, float v) {
    CStaticMesh* m = screen && ecs_alive(w, screen) ? ecs_get(w, screen, COMP_STATIC_MESH) : NULL;
    Material* mat = m && m->material ? mat_find_hash(m->material) : NULL;
    if (!mat) return false;
    uint32_t slot = mat_dynamic_for(screen, mat); // (the actor's own instance: each screen its camera)
    float val[4] = { v, v, v, 1.0f };
    return mat_set_param(slot, name, val); // (false: not compiled yet, or no such parameter: the caller tries again)
}
bool scene_capture_show(World* w, Entity screen, Entity camera) {
    int s = -1;
    CCamera* c = camera && ecs_alive(w, camera) ? ecs_get(w, camera, COMP_CAMERA) : NULL;
    if (c && !c->capture_w) c->capture_w = 320, c->capture_hz = c->capture_hz > 0.0f ? c->capture_hz : 15.0f;
    if (c) s = scene_capture_slot(w, camera);
    return screen_param(w, screen, "Capture", s >= 0 ? (float)(s + 1) : 0.0f);
}
bool scene_capture_static(World* w, Entity screen, float amount) { return screen_param(w, screen, "Static", fminf(fmaxf(amount, -1.0f), 1.0f)); } // (-1: off, dark)
void scene_capture_set_budget(uint32_t per_frame) { C.per_frame = per_frame; }
const SceneCaptureStats* scene_capture_stats(void) { return &C.st; }
void scene_capture_end_play(void) {
    memset(C.cam, 0, sizeof C.cam);
    memset(C.other, 0, sizeof C.other);
    memset(C.widget, 0, sizeof C.widget);
    if (g_ww_end) g_ww_end();
    C.st.total = 0;
}

// the camera's view: its place, its axes (+X forward, +Y left, +Z up: the right is -Y), its field of view
static bool view_of(World* w, Entity e, const CCamera* c, View2* v) {
    const CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    if (!t) return false;
    float r[3][4];
    render_transform_rows(t, r);
    float f[3] = { r[0][0], r[1][0], r[2][0] }, l[3] = { r[0][1], r[1][1], r[2][1] }, u[3] = { r[0][2], r[1][2], r[2][2] };
    float lf = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]), ll = sqrtf(l[0] * l[0] + l[1] * l[1] + l[2] * l[2]), lu = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    if (lf < 1e-6f || ll < 1e-6f || lu < 1e-6f) return false;
    memset(v, 0, sizeof *v);
    for (int k = 0; k < 3; k++) v->pos[k] = r[k][3], v->fwd[k] = f[k] / lf, v->right[k] = -l[k] / ll, v->up[k] = u[k] / lu;
    v->fov_deg = c->fov_deg > 1.0f ? c->fov_deg : 90.0f;
    v->w = c->capture_w, v->h = (c->capture_w * 9u / 16u + 3u) & ~3u;
    v->mode = VIEW2_LIT;
    return true;
}

void scene_capture_render(struct VkCtx* vk, void* cmdp, World* w) {
    double t0 = re_time_seconds();
    C.frame++;
    uint32_t budget = C.per_frame ? C.per_frame : 2u;
    C.st.rendered = C.st.pixels = 0, C.st.per_frame = budget;
    // which captures the screens showed (2 frames ago: the GPU's marks read back)
    uint32_t seen = render_capture_seen();
    C.st.seen = seen;
    for (int i = 0; i < SCAP_MAX; i++)
        if (seen >> i & 1u) C.seen_until[i] = C.frame + 4u;
    // the slots: a camera gone, or not capturing any more, lets its slot go; the capturing cameras take one
    uint32_t ncam = 0;
    for (int i = 0; i < SCAP_MAX; i++) {
        if (C.other[i]) continue; // (a Widget Component's: widget_world.c lets it go)
        const CCamera* c = C.cam[i] && ecs_alive(w, C.cam[i]) ? ecs_get(w, C.cam[i], COMP_CAMERA) : NULL;
        if (!c || !c->capture_w) C.cam[i] = ENTITY_NONE;
    }
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_CAMERA)) || !ar->count) continue;
        const CCamera* cc = ecs_arch_column(ar, COMP_CAMERA);
        const Entity* ents = ecs_arch_entities(ar);
        for (uint32_t r = 0; r < ar->count; r++)
            if (cc[r].capture_w) ncam += scene_capture_slot(w, ents[r]) >= 0;
    }
    C.st.cameras = ncam;
    // the wanted ones due by their rate, the stalest first, within the budget
    double now = re_time_seconds();
    int order[SCAP_MAX], n = 0;
    uint32_t wanted = 0;
    for (int i = 0; i < SCAP_MAX; i++) {
        if (!C.cam[i] || C.other[i]) continue;
        const CCamera* c = ecs_get(w, C.cam[i], COMP_CAMERA);
        bool want = (c->capture_flags & SCAP_ALWAYS) || C.seen_until[i] >= C.frame || C.last[i] < -1e8; // (its first picture: once)
        if (!want) continue;
        wanted++;
        if (c->capture_hz > 0.0f && now - C.last[i] < 1.0 / c->capture_hz) continue;
        order[n++] = i;
    }
    for (int a = 1; a < n; a++) // (the stalest first)
        for (int b = a; b > 0 && C.last[order[b]] < C.last[order[b - 1]]; b--) {
            int tmp = order[b];
            order[b] = order[b - 1], order[b - 1] = tmp;
        }
    C.st.wanted = wanted;
    if (n) gpu_mark_detail((VkCommandBuffer)cmdp, "Scene Capture"); // (its GPU time: the per-pass timing, Debug Viewer)
    for (int k = 0; k < n && C.st.rendered < budget; k++) {
        int i = order[k];
        const CCamera* c = ecs_get(w, C.cam[i], COMP_CAMERA);
        View2 v;
        if (!view_of(w, C.cam[i], c, &v)) continue;
        if (render_capture(vk, (VkCommandBuffer)cmdp, (uint32_t)i, &v)) C.last[i] = now, C.st.rendered++, C.st.total++, C.st.renders[i]++, C.st.pixels += v.w * v.h;
    }
    if (n) gpu_mark_detail((VkCommandBuffer)cmdp, "(depois do Scene Capture)");
    if (g_ww_render) g_ww_render(vk, cmdp, w); // (N7) the Widget Components' pictures (widget_world.c: their own GPU mark)
    render_capture_sample(vk, (VkCommandBuffer)cmdp); // (screen emissive) their mean colors, for the screens' light
    C.st.cpu_ms = (re_time_seconds() - t0) * 1000.0;
}
