// (2026-11-26, N1) Included at the end of plugins.c: the plugin API version 2 (plugin_api.h), the genre plugins'
// platform. Pins of string, name, actor and object; events the Graphs listen to; components on the actors (a child
// entity each: CAttach ATTACH_PLUGIN_COMP, its name, a CBlueprint marked BP_FLAG_PLUGIN_COMP whose overrides are the
// fields: the level's save, the Play's snapshot, Undo and the copies keep them as any entity's data, with no 65th ECS
// component); its Content seen as /Content/Plugins/<Name> (a directory junction in the project's Content); a chunk of
// its own in the progress saves (save_progress.c reads plugin_chunk_*).
#include "components.h"
#include "gameplay_tags.h"
#include "save_progress.h" // (N12) the deltas
#include "ground_field.h" // (N2) the soil
#include "net_coop.h" // (C1 / N11) the co-op providers
#include "online.h"
#include "crops.h" // (N29: the field's edge)
#include "vehicle.h" // (N4) the hitches
#include "scene_capture.h" // (N7)
#include "calendar.h" // (N13)
#include "weather_field.h" // (S17)
#include "state_tree.h" // (lote 1 terror: the Observed sense)
#include "interaction.h" // (... the devices)
#include "terror.h" // (lote 2 terror: the filters, rigs, dips, tension)
#include "blueprint.h" // (... the player, its view)
#include "inventory.h" // (... the inventory)
#include "audio.h" // (... the sounds)
#include "anim.h" // (... the montages)
#include "physics.h" // (... the pushes)
#include "ai.h" // (... the noises)
#include "ui_widget.h" // (lote 3 fazenda: S18, the widgets' texts and clicks)
#include "input_wheel.h" // ((N14) the wheel for the plugins)
#include "dirt.h" // ((N15) the actors' dirt)
#include "input.h"
uint32_t render_mesh_id_of(const char* vpath); // ((lote 4 fazenda) render.h's: its header pulls Vulkan, re_core has none)
#include "spline.h" // (lote 3 terror: the chase's route)
#include "health.h" // (lote 5-6 terror: weak spots, co-op)
#include "voice.h" // (... the proximity voice)
#include "traffic.h" // (lote 6 fazenda: the roads)
#include "camera_preset.h" // (N27)
#include "particles.h" // (N22: the work's dust)
#include <ctype.h>
#ifdef _WIN32
#include <winioctl.h>
#endif

static struct {
    PluginEvent ev[PLUGIN_EVENT_MAX];
    uint32_t nev;
    PluginComp comp[PLUGIN_COMP_MAX];
    uint32_t ncomp;
    PluginChunk chunk[PLUGIN_CHUNK_MAX];
    uint32_t nchunk;
    void (*event_hook)(const PluginEvent*, uint32_t, const RePluginValue*, uint32_t);
    char content[PLUGINS_MAX][96]; // each plugin's "/Content/Plugins/<Name>" ("": no Content)
    uint32_t orphan_rev, orphan_changes;
    char content_root[900]; // (the editor's Content folder: plugins_set_content_root; else <project>/Content)
} V2;

static uint32_t v2_hash(const char* s) {
    uint32_t h = 2166136261u;
    for (; s && *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    return h ? h : 1u;
}

// --- string pins: an output copied into a ring of the engine's (valid until 32 strings later) ---
static _Thread_local char g_sring[32][256];
static _Thread_local uint32_t g_sring_i;
static void api_set_string(RePluginValue* out, const char* text) {
    if (!out) return;
    char* d = g_sring[g_sring_i++ & 31];
    snprintf(d, 256, "%s", text ? text : "");
    memset(out->v, 0, sizeof out->v);
    memcpy(out->v, &d, sizeof d);
}

bool plugin_fn_call_v(int fi, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout) {
    for (uint32_t k = 0; k < nout; k++) memset(&out[k], 0, sizeof out[k]);
    if (fi < 0 || (uint32_t)fi >= P.nf) return false;
    PluginFn* f = &P.f[fi];
    if (P.p[f->plugin].faulted) return false;
    RePluginValue a[8], r[4];
    memset(a, 0, sizeof a), memset(r, 0, sizeof r);
    for (uint32_t k = 0; k < nin && k < 8; k++) a[k] = in[k];
#ifdef _MSC_VER
    __try {
        f->fn(a, r, f->user);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        fault(f->plugin, f->name);
        return false;
    }
#else
    f->fn(a, r, f->user);
#endif
    for (uint32_t k = 0; k < nout && k < 4; k++) out[k] = r[k];
    return true;
}

// --- events ---
static bool api_add_event(const char* plugin, const char* name, const char* category, const char* tooltip, const char* pins) {
    int pi = plugin_by_name(plugin);
    if (pi < 0 || !name || !name[0] || strlen(name) > 47 || V2.nev >= PLUGIN_EVENT_MAX || plugin_event_find(name) >= 0) return false;
    PluginEvent* e = &V2.ev[V2.nev];
    memset(e, 0, sizeof *e);
    uint8_t nin = 0;
    if (!parse_pins_t(pins, &nin, &e->nout, NULL, e->out_type) || nin) {
        printf("[RealEngine] Plugin %s: the event \"%s\" has a bad pin list \"%s\" (outputs only)\n", P.p[pi].name, name, pins ? pins : "");
        return false;
    }
    snprintf(e->name, sizeof e->name, "%s", name);
    snprintf(e->category, sizeof e->category, "Plugins|%s", category && category[0] ? category : P.p[pi].friendly);
    snprintf(e->tooltip, sizeof e->tooltip, "%s", tooltip ? tooltip : "");
    snprintf(e->pins, sizeof e->pins, "%s", pins ? pins : "");
    e->plugin = (uint8_t)pi;
    V2.nev++;
    return true;
}
static void api_fire_event(const char* name, uint32_t actor, const RePluginValue* values, uint32_t n) {
    int ei = plugin_event_find(name);
    if (ei < 0 || !V2.event_hook) return;
    V2.event_hook(&V2.ev[ei], actor, values, n);
}
uint32_t plugin_event_count(void) { return V2.nev; }
const PluginEvent* plugin_event_at(uint32_t i) { return i < V2.nev ? &V2.ev[i] : NULL; }
int plugin_event_find(const char* name) {
    for (uint32_t i = 0; name && i < V2.nev; i++)
        if (!strcmp(V2.ev[i].name, name)) return (int)i;
    return -1;
}
void plugin_event_spec(int ei, char* out, size_t cap) {
    out[0] = 0;
    if (ei < 0 || (uint32_t)ei >= V2.nev || cap < 8) return;
    snprintf(out, cap, "o:exec:%s%s", V2.ev[ei].pins[0] ? "," : "", V2.ev[ei].pins);
}
void plugins_set_event_hook(void (*fn)(const PluginEvent*, uint32_t, const RePluginValue*, uint32_t)) { V2.event_hook = fn; }

// --- components ---
static bool parse_fields(PluginComp* c, const char* spec) { // "float:Speed=1,bool:On=1,string:Label=Hi,actor:Target"
    char buf[600];
    snprintf(buf, sizeof buf, "%s", spec ? spec : "");
    c->nfields = 0;
    for (char* tok = strtok(buf, ","); tok; tok = strtok(NULL, ",")) {
        while (*tok == ' ') tok++;
        char* colon = strchr(tok, ':');
        if (!colon || c->nfields >= PLUGIN_COMP_FIELDS) return false;
        *colon = 0;
        int type = -1;
        for (size_t k = 0; k < sizeof g_types / sizeof g_types[0]; k++)
            if (!strcmp(tok, g_types[k])) type = (int)k;
        if (type < 0 || type == PLUGIN_PT_OBJECT) return false;
        PluginCompField* f = &c->f[c->nfields++];
        memset(f, 0, sizeof *f);
        char* eq = strchr(colon + 1, '=');
        if (eq) *eq = 0;
        snprintf(f->name, sizeof f->name, "%s", colon + 1);
        if (!f->name[0]) return false;
        f->type = (uint8_t)type, f->hash = v2_hash(f->name);
        if (eq) {
            if (type == PLUGIN_PT_STRING || type == PLUGIN_PT_NAME) snprintf(f->text, sizeof f->text, "%s", eq + 1);
            else if (type == PLUGIN_PT_BOOL) f->def[0] = (!strcmp(eq + 1, "1") || !strcmp(eq + 1, "true")) ? 1.0f : 0.0f;
            else sscanf(eq + 1, "%f %f %f %f", &f->def[0], &f->def[1], &f->def[2], &f->def[3]);
        }
    }
    return true;
}
static bool api_add_component(const char* plugin, const char* name, const char* category, const char* tooltip, const char* fields) {
    int pi = plugin_by_name(plugin);
    if (pi < 0 || !name || !name[0] || strlen(name) > 47 || V2.ncomp >= PLUGIN_COMP_MAX || plugin_comp_find(name) >= 0) return false;
    PluginComp* c = &V2.comp[V2.ncomp];
    memset(c, 0, sizeof *c);
    if (!parse_fields(c, fields)) {
        printf("[RealEngine] Plugin %s: the component \"%s\" has a bad field list \"%s\" (up to %d of float, int, bool, vector, rotator, color, string, name, actor)\n",
               P.p[pi].name, name, fields ? fields : "", PLUGIN_COMP_FIELDS);
        return false;
    }
    snprintf(c->name, sizeof c->name, "%s", name);
    snprintf(c->category, sizeof c->category, "%s", category && category[0] ? category : P.p[pi].friendly);
    snprintf(c->tooltip, sizeof c->tooltip, "%s", tooltip ? tooltip : "");
    c->hash = v2_hash(name), c->plugin = (uint8_t)pi;
    V2.ncomp++;
    return true;
}
// (C1 / N11, net_coop_test.c) a component from inside the engine (a built-in plugin's: plugins_add_builtin first)
bool plugin_comp_register(const char* plugin, const char* name, const char* category, const char* tooltip, const char* fields) {
    return api_add_component(plugin, name, category, tooltip, fields);
}
uint32_t plugin_comp_count(void) { return V2.ncomp; }
const PluginComp* plugin_comp_at(uint32_t i) { return i < V2.ncomp ? &V2.comp[i] : NULL; }
int plugin_comp_find(const char* name) {
    for (uint32_t i = 0; name && i < V2.ncomp; i++)
        if (!strcmp(V2.comp[i].name, name)) return (int)i;
    return -1;
}
int plugin_comp_field(const PluginComp* c, const char* field) {
    for (int i = 0; c && field && i < c->nfields; i++)
        if (!strcmp(c->f[i].name, field)) return i;
    return -1;
}
int plugin_comp_type(World* w, uint32_t e) {
    if (!w || !e || !ecs_alive(w, e)) return -1;
    const CBlueprint* b = ecs_get(w, e, COMP_BLUEPRINT);
    if (!b || !(b->flags & BP_FLAG_PLUGIN_COMP)) return -1;
    for (uint32_t i = 0; i < V2.ncomp; i++)
        if (V2.comp[i].hash == b->ov[0].pad) return (int)i;
    return -1;
}
// (actor, type) -> its component: open addressing, made again when the world changed (a field read per actor per
// frame: no scan of every entity each time)
#define CMAP 8192
typedef struct CMapKey { uint32_t actor, hash, e; } CMapKey;
static CMapKey g_cmap[CMAP];
static uint32_t g_cmap_rev = 0xFFFFFFFFu, g_cmap_chg, g_cmap_ncomp;
static World* g_cmap_w;
static bool g_cmap_ok;
static uint32_t cmap_slot(uint32_t actor, uint32_t hash) { return ((actor * 2654435761u) ^ hash) & (CMAP - 1); }
static void cmap_build(World* w) {
    memset(g_cmap, 0, sizeof g_cmap);
    g_cmap_ok = true;
    uint32_t n = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_ATTACH)) || !(a->mask & COMP_BIT(COMP_BLUEPRINT))) continue;
        const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
        const CBlueprint* b = ecs_arch_column(a, COMP_BLUEPRINT);
        const Entity* es = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            if (at[i].kind != ATTACH_PLUGIN_COMP || !(b[i].flags & BP_FLAG_PLUGIN_COMP)) continue;
            if (++n > CMAP / 2) { // (more than the map holds well: scans instead)
                g_cmap_ok = false;
                return;
            }
            uint32_t s = cmap_slot(at[i].owner, b[i].ov[0].pad);
            while (g_cmap[s].e) s = (s + 1) & (CMAP - 1);
            g_cmap[s] = (CMapKey){ at[i].owner, b[i].ov[0].pad, es[i] };
        }
    }
}
// The actor's component of that type: its child entities with ATTACH_PLUGIN_COMP (archetypes with both components)
uint32_t plugin_comp_of(World* w, uint32_t actor, int ci) {
    if (!w || ci < 0 || (uint32_t)ci >= V2.ncomp) return 0;
    uint32_t h = V2.comp[ci].hash;
    if (w != g_cmap_w || w->revision != g_cmap_rev || w->changes != g_cmap_chg || V2.ncomp != g_cmap_ncomp)
        g_cmap_w = w, g_cmap_rev = w->revision, g_cmap_chg = w->changes, g_cmap_ncomp = V2.ncomp, cmap_build(w);
    if (g_cmap_ok) {
        for (uint32_t s = cmap_slot(actor, h);; s = (s + 1) & (CMAP - 1)) {
            if (!g_cmap[s].e) return 0;
            if (g_cmap[s].actor == actor && g_cmap[s].hash == h) return ecs_alive(w, g_cmap[s].e) ? g_cmap[s].e : 0;
        }
    }
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_ATTACH)) || !(a->mask & COMP_BIT(COMP_BLUEPRINT))) continue;
        const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
        const CBlueprint* b = ecs_arch_column(a, COMP_BLUEPRINT);
        const Entity* es = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++)
            if (at[i].kind == ATTACH_PLUGIN_COMP && at[i].owner == actor && (b[i].flags & BP_FLAG_PLUGIN_COMP) && b[i].ov[0].pad == h) return es[i];
    }
    return 0;
}
uint32_t plugin_comp_add(World* w, uint32_t actor, int ci) {
    if (!w || !actor || !ecs_alive(w, actor) || ci < 0 || (uint32_t)ci >= V2.ncomp) return 0;
    uint32_t have = plugin_comp_of(w, actor, ci);
    if (have) return have;
    const PluginComp* c = &V2.comp[ci];
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_ATTACH) | COMP_BIT(COMP_BLUEPRINT));
    if (!e) return 0;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", c->name);
    CAttach* at = ecs_get(w, e, COMP_ATTACH);
    memset(at, 0, sizeof *at);
    at->owner = at->parent = actor, at->kind = ATTACH_PLUGIN_COMP, at->scale[0] = at->scale[1] = at->scale[2] = 1.0f;
    CBlueprint* b = ecs_get(w, e, COMP_BLUEPRINT);
    memset(b, 0, sizeof *b);
    b->flags = BP_FLAG_PLUGIN_COMP, b->noverrides = c->nfields;
    for (int k = 0; k < c->nfields; k++) {
        b->ov[k].var = c->f[k].hash;
        memcpy(b->ov[k].v, c->f[k].def, sizeof b->ov[k].v);
        snprintf(b->ov[k].text, sizeof b->ov[k].text, "%s", c->f[k].text);
    }
    b->ov[0].pad = c->hash;
    ecs_touch(w, e), ecs_touch(w, actor);
    return e;
}
// (Ctrl+D, a copy) the source actor's plugin components onto the copy, their fields as they are; the count
uint32_t plugin_comps_copy(World* w, uint32_t src, uint32_t dst) {
    uint32_t n = 0;
    for (uint32_t ci = 0; ci < V2.ncomp; ci++) {
        uint32_t from = plugin_comp_of(w, src, (int)ci);
        if (!from) continue;
        uint32_t to = plugin_comp_add(w, dst, (int)ci);
        const CBlueprint* a = ecs_get(w, from, COMP_BLUEPRINT);
        CBlueprint* b = to ? ecs_get(w, to, COMP_BLUEPRINT) : NULL;
        if (a && b) memcpy(b->ov, a->ov, sizeof b->ov), b->noverrides = a->noverrides, n++;
    }
    return n;
}
// (Ctrl+C / Ctrl+V) an actor's plugin components as bytes: a count, then each one's type and fields; out NULL: the size
uint32_t plugin_comps_pack(World* w, uint32_t actor, uint8_t* out, uint32_t cap) {
    uint32_t at = 1, n = 0;
    const uint32_t one = 4 + 4 + (uint32_t)sizeof(((CBlueprint*)0)->ov);
    for (uint32_t ci = 0; ci < V2.ncomp && n < 255; ci++) {
        uint32_t e = plugin_comp_of(w, actor, (int)ci);
        const CBlueprint* b = e ? ecs_get(w, e, COMP_BLUEPRINT) : NULL;
        if (!b) continue;
        if (out) {
            if (at + one > cap) break;
            memcpy(out + at, &V2.comp[ci].hash, 4), memcpy(out + at + 4, &b->noverrides, 4), memcpy(out + at + 8, b->ov, sizeof b->ov);
        }
        at += one, n++;
    }
    if (out && cap) out[0] = (uint8_t)n;
    return at;
}
uint32_t plugin_comps_unpack(World* w, uint32_t actor, const uint8_t* in, uint32_t n) {
    if (!n) return 0;
    uint32_t count = in[0], at = 1;
    const uint32_t one = 4 + 4 + (uint32_t)sizeof(((CBlueprint*)0)->ov);
    for (uint32_t k = 0; k < count && at + one <= n; k++, at += one) {
        uint32_t hash, nov;
        memcpy(&hash, in + at, 4), memcpy(&nov, in + at + 4, 4);
        int ci = -1;
        for (uint32_t i = 0; i < V2.ncomp && ci < 0; i++)
            if (V2.comp[i].hash == hash) ci = (int)i;
        uint32_t e = ci >= 0 && actor ? plugin_comp_add(w, actor, ci) : 0; // (its plugin not loaded now: skipped)
        CBlueprint* b = e ? ecs_get(w, e, COMP_BLUEPRINT) : NULL;
        if (b) b->noverrides = nov, memcpy(b->ov, in + at + 8, sizeof b->ov);
    }
    return at;
}
static CBpOverride* comp_slot(uint32_t actor, const char* component, const char* field, const PluginCompField** fd) {
    World* w = P.world;
    int ci = plugin_comp_find(component);
    uint32_t e = ci >= 0 ? plugin_comp_of(w, actor, ci) : 0;
    int fi = e ? plugin_comp_field(&V2.comp[ci], field) : -1;
    if (fi < 0) return NULL;
    CBlueprint* b = ecs_get(w, e, COMP_BLUEPRINT);
    if (fd) *fd = &V2.comp[ci].f[fi];
    return b ? &b->ov[fi] : NULL;
}
static uint32_t api_component_actors(const char* component, uint32_t* out, uint32_t cap) {
    World* w = P.world;
    int ci = plugin_comp_find(component);
    if (!w || ci < 0) return 0;
    uint32_t h = V2.comp[ci].hash, n = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_ATTACH)) || !(a->mask & COMP_BIT(COMP_BLUEPRINT))) continue;
        const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
        const CBlueprint* b = ecs_arch_column(a, COMP_BLUEPRINT);
        for (uint32_t i = 0; i < a->count; i++)
            if (at[i].kind == ATTACH_PLUGIN_COMP && (b[i].flags & BP_FLAG_PLUGIN_COMP) && b[i].ov[0].pad == h && ecs_alive(w, at[i].owner)) {
                if (out && n < cap) out[n] = at[i].owner;
                n++;
            }
    }
    return n;
}
static bool api_component_get(uint32_t actor, const char* component, const char* field, RePluginValue* out) {
    const PluginCompField* fd = NULL;
    CBpOverride* o = comp_slot(actor, component, field, &fd);
    if (!o || !out) return false;
    if (fd->type == PLUGIN_PT_STRING || fd->type == PLUGIN_PT_NAME) api_set_string(out, o->text);
    else memcpy(out->v, o->v, sizeof out->v);
    return true;
}
static bool api_component_set(uint32_t actor, const char* component, const char* field, const RePluginValue* value) {
    const PluginCompField* fd = NULL;
    CBpOverride* o = comp_slot(actor, component, field, &fd);
    if (!o || !value) return false;
    if (fd->type == PLUGIN_PT_STRING || fd->type == PLUGIN_PT_NAME) snprintf(o->text, sizeof o->text, "%s", re_value_string(value));
    else memcpy(o->v, value->v, sizeof o->v);
    return true;
}

bool plugin_comp_set(World* w, uint32_t actor, const char* component, const char* field, const RePluginValue* value) {
    (void)w; // (the plugins' world: the editor's or the game's)
    return api_component_set(actor, component, field, value);
}
bool plugin_comp_get(World* w, uint32_t actor, const char* component, const char* field, RePluginValue* out) { // (lote 2 terror: the tests)
    (void)w;
    return api_component_get(actor, component, field, out);
}
void plugin_value_string(RePluginValue* out, const char* text) { api_set_string(out, text); }

// The components whose actor is gone go too (when the world changed)
static void v2_orphans(World* w) {
    if (!w || !V2.ncomp || (w->revision == V2.orphan_rev && w->changes == V2.orphan_changes)) return;
    V2.orphan_rev = w->revision, V2.orphan_changes = w->changes;
    Entity gone[64];
    uint32_t n = 0;
    for (uint32_t ai = 0; ai < w->archetype_count && n < 64; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_ATTACH)) || !(a->mask & COMP_BIT(COMP_BLUEPRINT))) continue;
        const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
        const Entity* es = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count && n < 64; i++)
            if (at[i].kind == ATTACH_PLUGIN_COMP && !ecs_alive(w, at[i].owner)) gone[n++] = es[i];
    }
    for (uint32_t i = 0; i < n; i++) ecs_destroy(w, gone[i]);
}

// --- the actors ---
static bool api_actor_valid(uint32_t a) { return P.world && a && ecs_alive(P.world, a); }
static const char* api_actor_name(uint32_t a) {
    const CName* n = api_actor_valid(a) ? ecs_get(P.world, a, COMP_NAME) : NULL;
    return n ? n->text : "";
}
static bool api_actor_location(uint32_t a, float out[3]) {
    const CTransform* t = api_actor_valid(a) ? ecs_get(P.world, a, COMP_TRANSFORM) : NULL;
    if (!t || !out) return false;
    memcpy(out, t->location, 12);
    return true;
}
static bool api_actor_set_location(uint32_t a, const float at[3]) {
    CTransform* t = api_actor_valid(a) ? ecs_get(P.world, a, COMP_TRANSFORM) : NULL;
    if (!t || !at) return false;
    memcpy(t->location, at, 12);
    ecs_touch(P.world, a);
    return true;
}
static bool api_actor_has_tag(uint32_t a, const char* tag) { return api_actor_valid(a) && tag && gt_has(P.world, a, tag, false); }

// --- its Content: <plugin>/Content as <project>/Content/Plugins/<Name> (a directory junction: every system reads it
// as /Content/...; the packaged game copies it as a folder). Only a junction is ever removed, never a real folder ---
#ifdef _WIN32
static bool to_wide(const char* s, wchar_t* out, int cap) { return MultiByteToWideChar(CP_UTF8, 0, s, -1, out, cap) > 0; }
static bool is_junction(const wchar_t* path) {
    DWORD a = GetFileAttributesW(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) && (a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool make_junction(const char* link, const char* target) {
    wchar_t wl[1024], wt[1024], full[1024];
    if (!to_wide(link, wl, 1024) || !to_wide(target, wt, 1024) || !GetFullPathNameW(wt, 1024, full, NULL)) return false;
    for (wchar_t* c = wl; *c; c++)
        if (*c == L'/') *c = L'\\';
    if (is_junction(wl)) return true; // (made before)
    if (GetFileAttributesW(wl) != INVALID_FILE_ATTRIBUTES) return false; // (a real folder of that name: left alone)
    if (!CreateDirectoryW(wl, NULL)) return false;
    HANDLE h = CreateFileW(wl, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return RemoveDirectoryW(wl), false;
    // a mount point's reparse data: \??\<full> as the substitute name, <full> as the print name
    static uint8_t buf[8 + 8 + 2 * 2 * 1100];
    memset(buf, 0, sizeof buf);
    size_t nfull = wcslen(full), sub = (nfull + 4) * 2, prn = nfull * 2;
    *(DWORD*)buf = 0xA0000003u; // IO_REPARSE_TAG_MOUNT_POINT
    WORD* hd = (WORD*)(buf + 8);
    hd[0] = 0, hd[1] = (WORD)sub, hd[2] = (WORD)(sub + 2), hd[3] = (WORD)prn;
    wchar_t* path = (wchar_t*)(buf + 16);
    memcpy(path, L"\\??\\", 8), memcpy(path + 4, full, prn);
    memcpy((uint8_t*)path + sub + 2, full, prn);
    WORD dlen = (WORD)(8 + sub + 2 + prn + 2);
    *(WORD*)(buf + 4) = dlen;
    DWORD ret = 0;
    BOOL ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, buf, 8u + dlen, NULL, 0, &ret, NULL);
    CloseHandle(h);
    if (!ok) RemoveDirectoryW(wl);
    return ok != 0;
}
static void drop_junction(const char* link) {
    wchar_t wl[1024];
    if (to_wide(link, wl, 1024) && is_junction(wl)) RemoveDirectoryW(wl); // (the link only: the plugin's files stay)
}
#else
static bool make_junction(const char* link, const char* target) {
    struct stat st;
    if (lstat(link, &st) == 0 && S_ISLNK(st.st_mode)) unlink(link); // ((lote 3) linked before: to where it is now)
    return symlink(target, link) == 0;
}
static void drop_junction(const char* link) {
    struct stat st;
    if (lstat(link, &st) == 0 && S_ISLNK(st.st_mode)) unlink(link); // (the link only: the plugin's files stay)
}
#endif
void plugins_set_content_root(const char* content_dir) {
    snprintf(V2.content_root, sizeof V2.content_root, "%s", content_dir ? content_dir : "");
    v2_mount_content();
}
static void v2_mount_content(void) {
    char base[900];
    if (V2.content_root[0]) snprintf(base, sizeof base, "%s/Plugins", V2.content_root);
    else if (P.project[0]) snprintf(base, sizeof base, "%s/Content/Plugins", P.project);
    else return;
    for (uint32_t i = 0; i < P.n && i < PLUGINS_MAX; i++) {
        const PluginInfo* p = &P.p[i];
        V2.content[i][0] = 0;
        if (p->builtin || !p->dir[0]) continue;
        char src[900], link[900];
        snprintf(src, sizeof src, "%s/Content", p->dir);
        snprintf(link, sizeof link, "%s/%s", base, p->name);
        bool is_dir = false;
        if (!p->loaded || !re_file_stat(src, NULL, NULL, &is_dir) || !is_dir) { // (off: its link goes)
            drop_junction(link);
            continue;
        }
        re_make_dirs(base);
        if (make_junction(link, src)) snprintf(V2.content[i], sizeof V2.content[i], "/Content/Plugins/%s", p->name);
        else printf("[RealEngine] Plugin %s: its Content could not be linked as /Content/Plugins/%s\n", p->name, p->name);
    }
}
const char* plugin_content_vpath(const char* plugin) {
    int pi = plugin_by_name(plugin);
    return pi >= 0 && pi < PLUGINS_MAX ? V2.content[pi] : "";
}
static const char* api_content_path(const char* plugin) { return plugin_content_vpath(plugin); }
static const char* api_content_dir(const char* plugin) { // (S2)
    static char out[PLUGINS_MAX][920];
    int pi = plugin_by_name(plugin);
    if (pi < 0 || pi >= (int)PLUGINS_MAX || pi >= (int)P.n || !P.p[pi].dir[0]) return "";
    snprintf(out[pi], sizeof out[pi], "%s/Content", P.p[pi].dir);
    return out[pi];
}

// --- save chunks ---
static bool api_add_save_chunk(const char* plugin, const char* tag, uint32_t (*wr)(void*, uint32_t, void*), void (*rd)(const void*, uint32_t, void*), void* user) {
    int pi = plugin_by_name(plugin);
    if (pi < 0 || !tag || strlen(tag) != 4 || !wr || !rd || V2.nchunk >= PLUGIN_CHUNK_MAX) return false;
    for (uint32_t i = 0; i < V2.nchunk; i++)
        if (!memcmp(V2.chunk[i].tag, tag, 4)) return false;
    PluginChunk* c = &V2.chunk[V2.nchunk++];
    memcpy(c->tag, tag, 4), c->tag[4] = 0;
    c->plugin = (uint8_t)pi, c->write = wr, c->read = rd, c->user = user;
    return true;
}
uint32_t plugin_chunk_count(void) { return V2.nchunk; }
const PluginChunk* plugin_chunk_at(uint32_t i) { return i < V2.nchunk ? &V2.chunk[i] : NULL; }

// --- (N2) the Ground Field ---
static bool api_ground_sample(float x, float y, float out[8]) {
    GroundSample s;
    bool ok = ground_field_sample(x, y, &s);
    if (out) {
        out[0] = s.height_cm, out[1] = s.compaction, out[2] = s.moisture, out[3] = s.fertility;
        out[4] = (float)s.type, out[5] = (float)s.stage, out[6] = s.furrow_dir, out[7] = (float)s.kind; // ((S2) [7]: the crop's kind)
    }
    return ok;
}
static bool api_ground_soil_dry(int soil, float factor) { return soil >= 0 && ground_field_set_soil_dry((uint32_t)soil, factor); }
// (C1 / N11 co-op) where this machine stands: 0 alone, 1 the server, 2 a client; a component's state for the clients (net_coop.h)
static int g_net_role_test = -1;
void plugin_test_net_role(int role) { g_net_role_test = role; }
static int api_net_role(void) {
    if (g_net_role_test >= 0) return g_net_role_test;
    const OnlineRole r = online_role();
    return r == ONLINE_CLIENT ? 2 : r == ONLINE_STANDALONE ? 0 : 1;
}
static bool api_net_state_add(const char* plugin, const char* component, uint32_t bytes_max, float rate_hz,
                              uint32_t (*write)(uint32_t actor, void* buf, uint32_t cap, void* user),
                              void (*read)(uint32_t actor, const void* buf, uint32_t n, void* user), void* user) {
    if (!plugin || !component || !write || !read) return false;
    char name[96];
    snprintf(name, sizeof name, "%s.%s", plugin, component);
    const NetCoopProvider p = { name, component, bytes_max, rate_hz, write, read, user };
    return net_coop_add_provider(&p) >= 0;
}
static bool api_crop_edge_set(int kind, const float in[6], int outside_mask) { // (N29)
    if (kind < 0 || kind >= (int)CROP_EDGE_KINDS) return false;
    if (in) {
        CropEdge e = { in[0], in[1], in[2], in[3], in[4], in[5] };
        crops_set_edge((uint32_t)kind, &e);
    }
    if (outside_mask >= 0) ground_field_set_edge_outside((uint32_t)outside_mask);
    return true;
}
static bool api_crop_edge_get(int kind, float out[6]) {
    CropEdge e;
    if (kind < 0 || !crops_get_edge((uint32_t)kind, &e)) return false;
    if (out) out[0] = e.width_cm, out[1] = e.sparse, out[2] = e.height, out[3] = e.weeds, out[4] = e.jag_cm, out[5] = e.jag_scale_cm;
    return true;
}
static uint32_t api_ground_brush(int op, const float at[2], const float dir[2], float width, float length, float strength, float value) {
    if (!at) return 0;
    GroundBrush b = { op, { at[0], at[1] }, { dir ? dir[0] : 1.0f, dir ? dir[1] : 0.0f }, width, length, strength, value };
    return ground_field_brush(&b);
}

// --- (N4) the hitches ---
static bool api_vehicle_couple(uint32_t towed, uint32_t tower, bool snap) { return P.world && vehicle_couple(P.world, towed, tower, snap); }
static void api_vehicle_uncouple(uint32_t towed) { if (P.world) vehicle_uncouple(P.world, towed); }
static void api_vehicle_set_hitch_lift(uint32_t tower, float lift) { if (P.world) vehicle_set_hitch_lift(P.world, tower, lift); }
static void api_vehicle_set_pto(uint32_t tower, bool on) { if (P.world) vehicle_set_pto(P.world, tower, on); }
static bool api_vehicle_hitch_state(uint32_t v, float out[8]) {
    VehInfo vi;
    if (!P.world || !vehicle_info(P.world, v, &vi)) return false;
    if (out) {
        memcpy(&out[0], &vi.towed_by, 4);
        out[1] = vi.hitch_lift, out[2] = vi.hitch_force_n, out[3] = vi.draft_n, out[4] = vi.tool_depth_cm;
        out[5] = vi.pto_on ? 1.0f : 0.0f, out[6] = vi.pto_kw, out[7] = vi.hitch_gap_cm;
    }
    return true;
}

// --- (S1-S6) the farm plugins' ---
static bool api_vehicle_state(uint32_t v, float out[8]) {
    VehInfo vi;
    if (!P.world || !vehicle_info(P.world, v, &vi)) return false;
    if (out) {
        out[0] = vi.speed_kmh, out[1] = vi.rpm, out[2] = (float)vi.gear, out[3] = vi.throttle, out[4] = vi.yaw_deg;
        out[5] = (float)vi.wheels_on_soil, out[6] = vi.sink_cm, out[7] = vi.drive_slip;
    }
    return true;
}
static uint32_t api_vehicles_list(uint32_t* out, uint32_t cap) {
    Entity tmp[256];
    uint32_t n = vehicle_list(tmp, 256);
    for (uint32_t i = 0; out && i < n && i < cap && i < 256; i++) out[i] = tmp[i];
    return n;
}
static bool api_vehicle_hitch_point(uint32_t v, float out[3]) { return P.world && out && vehicle_hitch_point(P.world, v, out); }
static void api_vehicle_set_tool_op(uint32_t v, int op) { if (P.world) vehicle_set_tool_op(P.world, v, op); }
static uint32_t api_ground_count_stages(const float mn[2], const float mx[2], uint32_t lo, uint32_t hi, uint32_t* total) {
    return mn && mx ? ground_field_count_stages(mn, mx, lo, hi, total) : 0u;
}

// --- (N7) Scene Capture ---
static bool api_capture_show(uint32_t screen, uint32_t camera) { return P.world && scene_capture_show(P.world, screen, camera); }
static void api_capture_static(uint32_t screen, float amount) { if (P.world) scene_capture_static(P.world, screen, amount); }
static void api_capture_camera(uint32_t camera, uint32_t width, float rate) { if (P.world) scene_capture_set_camera(P.world, camera, width, rate); }
static void api_capture_stats(float out[4]) {
    const SceneCaptureStats* s = scene_capture_stats();
    if (out) out[0] = (float)s->cameras, out[1] = (float)s->wanted, out[2] = (float)s->rendered, out[3] = (float)s->pixels;
}

// --- (lote 1 terror) seen, devices, lights, tags, yaw ---
static bool api_actor_observed(uint32_t a, float d) { return api_actor_valid(a) && state_tree_observed(P.world, a, d); }
static bool api_device_set(uint32_t a, bool on) { return api_actor_valid(a) && interaction_device_set(P.world, a, on, ENTITY_NONE); }
static bool api_device_active(uint32_t a) { return api_actor_valid(a) && interaction_device_active(P.world, a); }
static bool api_light_get(uint32_t a, float* v) {
    const CLight* l = api_actor_valid(a) ? ecs_get(P.world, a, COMP_LIGHT) : NULL;
    if (!l || !v) return false;
    *v = l->intensity;
    return true;
}
static bool api_light_set(uint32_t a, float v) {
    CLight* l = api_actor_valid(a) ? ecs_get(P.world, a, COMP_LIGHT) : NULL;
    if (!l) return false;
    l->intensity = v > 0.0f ? v : 0.0f;
    ecs_touch(P.world, a);
    return true;
}
static uint32_t api_actors_with_tag(const char* tag, uint32_t* out, uint32_t cap) {
    if (!P.world || !tag || !tag[0]) return 0;
    uint32_t n = 0;
    World* w = P.world;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* ar = &w->archetypes[ai];
        if (!ar->count || !(ar->mask & COMP_BIT(COMP_TRANSFORM))) continue;
        const Entity* es = ecs_arch_entities(ar);
        for (uint32_t r = 0; r < ar->count; r++)
            if (gt_has(w, es[r], tag, false)) {
                if (out && n < cap) out[n] = es[r];
                n++;
            }
    }
    return n;
}
static bool api_actor_yaw(uint32_t a, float* yaw) {
    const CTransform* t = api_actor_valid(a) ? ecs_get(P.world, a, COMP_TRANSFORM) : NULL;
    if (!t || !yaw) return false;
    *yaw = t->rotation[1];
    return true;
}
static bool api_actor_set_yaw(uint32_t a, float yaw) {
    CTransform* t = api_actor_valid(a) ? ecs_get(P.world, a, COMP_TRANSFORM) : NULL;
    if (!t) return false;
    t->rotation[1] = yaw;
    ecs_touch(P.world, a);
    return true;
}

// --- (lote 2 terror) the player, its view, sounds, noises, the horror kit, the inventory, physics, tags, montages ---
static uint32_t api_player_pawn(void) { return P.world ? bp_player(P.world) : 0u; }
static bool api_player_view(float pos[3], float fwd[3]) {
    float p[3], yaw = 0, pitch = 0;
    if (!P.world || !bp_player_camera_ex(P.world, p, &yaw, &pitch, NULL, NULL)) return false;
    if (pos) memcpy(pos, p, 12);
    if (fwd) {
        float cp = cosf(pitch * 0.01745329f);
        fwd[0] = cp * cosf(yaw * 0.01745329f), fwd[1] = cp * sinf(yaw * 0.01745329f), fwd[2] = sinf(pitch * 0.01745329f);
    }
    return true;
}
static void api_view_lock(uint32_t target, float distance, float height, float seconds) { bp_view_lock(target, distance, height, seconds); }
static uint32_t api_sound_play(const char* sound, const float at[3], float volume, float pitch, uint32_t follow) {
    uint32_t h = sound && sound[0] ? audio_sound_by_name(sound) : 0u;
    if (!h) return 0;
    AudioPlay p;
    memset(&p, 0, sizeof p);
    p.sound = h, p.volume = volume > 0.0f ? volume : 1.0f, p.pitch = pitch > 0.0f ? pitch : 1.0f, p.bone = -1;
    p.spatial = at != NULL || follow != 0, p.follow = follow;
    if (at) memcpy(p.pos, at, 12);
    return audio_play(&p);
}
static void api_sound_stop(uint32_t h, float fade) { audio_stop(h, fade); }
static void api_sound_volume(uint32_t h, float v) { audio_set_volume(h, v); }
static void api_ai_noise(const float at[3], float loudness, uint32_t inst) { if (P.world && at) ai_report_noise(P.world, at, loudness, inst); }
static void api_horror_filter(const char* f, float in, float fi, float hold, float fo) {
    int k = f ? terror_filter_by_name(f) : -1;
    if (k >= 0) terror_filter_trigger(k, in, fi, hold, fo);
}
static void api_horror_rig(const char* r, float in, float dur) {
    int k = r ? terror_rig_by_name(r) : -1;
    if (k >= 0) terror_scare_rig(k, in, dur);
}
static void api_horror_dip(float r, float g, float b, float fi, float hold, float fo) {
    const float c[3] = { r, g, b };
    terror_dip(c, fi, hold, fo);
}
static void api_horror_tension(float target, float blend) { if (target >= 0.0f) terror_set_tension(target, blend); }
static float api_horror_tension_get(void) { return terror_tension(); }
static int api_inventory_count(uint32_t a, const char* item) {
    const ItemDef* d = item ? inv_item_by_name(item) : NULL;
    return d && api_actor_valid(a) ? inv_count(P.world, a, d->hash) : 0;
}
static int api_inventory_remove(uint32_t a, const char* item, int n) {
    const ItemDef* d = item ? inv_item_by_name(item) : NULL;
    return d && api_actor_valid(a) ? inv_remove(P.world, a, d->hash, n) : 0;
}
static bool api_physics_impulse(uint32_t a, const float imp[3]) {
    if (!api_actor_valid(a) || !imp) return false;
    physics_set_simulate(P.world, a, true);
    physics_add_impulse(P.world, a, imp, true);
    return true;
}
static bool api_actor_tag_set(uint32_t a, const char* tag, bool on) {
    if (!api_actor_valid(a) || !tag || !tag[0]) return false;
    return on ? gt_add(P.world, a, tag) : gt_remove(P.world, a, tag);
}
static bool api_actor_set_hidden(uint32_t a, bool hidden) {
    CTransform* t = api_actor_valid(a) ? ecs_get(P.world, a, COMP_TRANSFORM) : NULL;
    if (!t) return false;
    t->flags = hidden ? t->flags | TRANSFORM_HIDDEN_GAME : t->flags & ~TRANSFORM_HIDDEN_GAME;
    ecs_touch(P.world, a);
    return true;
}
static bool api_anim_montage(uint32_t a, const char* m, float rate) { return api_actor_valid(a) && m && anim_play_montage(P.world, a, m, rate > 0.0f ? rate : 1.0f); }

// --- (N13) the calendar ---
static void api_calendar_get(float out[8]) {
    const CalendarState* c = calendar_state();
    if (!out) return;
    out[0] = (float)c->day, out[1] = (float)c->season, out[2] = (float)c->year, out[3] = c->hour;
    out[4] = (float)c->day_of_year, out[5] = (float)c->days_per_season, out[6] = c->temperature, out[7] = (float)c->days;
}
static void api_calendar_set(float day, float dps, float hour) { calendar_set(day > 0.0f ? (uint32_t)day : 0u, dps > 0.0f ? (uint32_t)dps : 0u, hour); }
static void api_calendar_skip(float hours) { calendar_skip(hours), ground_field_rain_skip(hours * 3600.0f); } // (the soil dries while asleep)
static bool api_weather_at(float x, float y, float out[4]) {
    if (!out || !wfield_on()) return false;
    WeatherSample s;
    wfield_sample(x, y, &s);
    out[0] = s.rain, out[1] = s.clouds, out[2] = sqrtf(s.wind[0] * s.wind[0] + s.wind[1] * s.wind[1]), out[3] = 0.0f;
    return true;
}

// --- (N10) bulk cargo ---
static float api_bin_add(uint32_t v, int mat, float kg, const float at[3]) { return P.world && api_actor_valid(v) ? vehicle_bin_add(P.world, v, mat, kg, at) : 0.0f; }
static bool api_bin_info(uint32_t v, float out[8]) {
    VehBinInfo b;
    if (!P.world || !out || !api_actor_valid(v) || !vehicle_bin_info(P.world, v, &b)) return false;
    out[0] = b.kg, out[1] = b.capacity_kg, out[2] = b.fill, out[3] = (float)b.type, out[4] = b.level_cm, out[5] = b.peak_cm;
    out[6] = b.unloading ? 1.0f : 0.0f, out[7] = b.flow_kgs;
    return true;
}
static bool api_bin_unload(uint32_t v, bool open, float rate) { return P.world && api_actor_valid(v) && vehicle_bin_unload(P.world, v, open, rate); }
static float api_heap_mass(float x, float y, float r, int mat) {
    VehHeap hp[64];
    uint32_t n = vehicle_heaps(hp, 64);
    float kg = 0.0f;
    for (uint32_t i = 0; i < n; i++)
        if ((mat < 0 || hp[i].type == mat) && hypotf(hp[i].pos[0] - x, hp[i].pos[1] - y) <= r + hp[i].radius_cm) kg += hp[i].kg;
    return kg;
}

// --- (N5, lote 3 fazenda) the vehicles' parts; (S10) the power; (S11) the lift; (S18) the cab and its widget ---
static uint32_t api_part_count(uint32_t v) { return P.world && api_actor_valid(v) ? vehicle_part_count(P.world, v) : 0u; }
static bool api_part_state(uint32_t v, int part, float out[8]) {
    VehPartState ps;
    if (!P.world || !out || !api_actor_valid(v) || !vehicle_part_state(P.world, v, part, &ps)) return false;
    out[0] = (float)ps.kind, out[1] = ps.health, out[2] = ps.off ? 1.0f : 0.0f, out[3] = ps.broken ? 1.0f : 0.0f;
    out[4] = ps.use_m, out[5] = ps.use_kj, out[6] = ps.use_h, out[7] = ps.load;
    return true;
}
static const char* api_part_name(uint32_t v, int part) {
    VehPartState ps;
    return P.world && api_actor_valid(v) && vehicle_part_state(P.world, v, part, &ps) ? ps.name : "";
}
static int api_part_index(uint32_t v, const char* name) { return P.world && api_actor_valid(v) ? vehicle_part_index(P.world, v, name) : -1; }
static void api_part_set_health(uint32_t v, int part, float hp) { if (P.world && api_actor_valid(v)) vehicle_part_set_health(P.world, v, part, hp); }
static void api_part_reset_use(uint32_t v, int part) { if (P.world && api_actor_valid(v)) vehicle_part_reset_use(P.world, v, part); }
static uint32_t api_part_detach(uint32_t v, int part) { return P.world && api_actor_valid(v) ? vehicle_part_detach(P.world, v, part) : 0u; }
static uint32_t api_part_spare(uint32_t v, int part, const float at[3]) { return P.world && api_actor_valid(v) ? vehicle_part_spare(P.world, v, part, at) : 0u; }
static bool api_part_attach(uint32_t v, int part, uint32_t piece, float hp) {
    return P.world && api_actor_valid(v) && vehicle_part_attach(P.world, v, part, piece && api_actor_valid(piece) ? piece : ENTITY_NONE, hp);
}
static bool api_part_pos(uint32_t v, int part, float out[3]) {
    VehPartState ps;
    if (!P.world || !out || !api_actor_valid(v) || !vehicle_part_state(P.world, v, part, &ps)) return false;
    memcpy(out, ps.pos, 12);
    return true;
}
static float api_part_mass(uint32_t v, int part) {
    VehPartState ps;
    return P.world && api_actor_valid(v) && vehicle_part_state(P.world, v, part, &ps) ? ps.mass : 0.0f;
}
static void api_vehicle_power_scale(uint32_t v, float sc) { if (P.world && api_actor_valid(v)) vehicle_set_power_scale(P.world, v, sc); }
static float api_vehicle_engine_kw(uint32_t v) {
    VehInfo vi;
    return P.world && api_actor_valid(v) && vehicle_info(P.world, v, &vi) ? vi.engine_kw : 0.0f;
}
static void api_vehicle_engine(uint32_t v, bool on) { if (P.world && api_actor_valid(v)) vehicle_set_engine(P.world, v, on); }
static void api_vehicle_hold(uint32_t v, bool on, float rise) { if (P.world && api_actor_valid(v)) vehicle_hold(P.world, v, on, rise); }
static bool api_vehicle_held(uint32_t v, float* rise) { return P.world && api_actor_valid(v) && vehicle_held(P.world, v, rise); }
static void api_vehicle_cab_view(uint32_t v, bool on, const float seat[3]) { if (P.world && api_actor_valid(v)) vehicle_set_cab_view(P.world, v, on, seat); }
static uint32_t api_vehicle_driven(void) {
    if (!P.world) return 0u;
    Entity p = bp_player(P.world);
    return p && ecs_alive(P.world, p) && ecs_get(P.world, p, COMP_VEHICLE) ? p : 0u;
}
// (the actor's widget instance: widget_world.c is the executables', so it hands its lookup here each frame)
static uint32_t (*g_widget_of)(struct World* w, uint32_t actor);
void plugins_widget_hook(uint32_t (*fn)(struct World* w, uint32_t actor)) { g_widget_of = fn; }
static Entity widget_world_widget(World* w, Entity a) { return g_widget_of ? g_widget_of(w, a) : ENTITY_NONE; }
static bool api_widget_text(uint32_t a, const char* el, const char* text) {
    Entity wi = P.world && api_actor_valid(a) ? widget_world_widget(P.world, a) : ENTITY_NONE;
    if (!wi || !el) return false;
    ui_set_text(wi, el, text ? text : "");
    return true;
}
static bool api_widget_percent(uint32_t a, const char* el, float pc) {
    Entity wi = P.world && api_actor_valid(a) ? widget_world_widget(P.world, a) : ENTITY_NONE;
    if (!wi || !el) return false;
    ui_set_percent(wi, el, pc);
    return true;
}
static bool api_widget_clicked(uint32_t a, const char* el) {
    Entity wi = P.world && api_actor_valid(a) ? widget_world_widget(P.world, a) : ENTITY_NONE;
    return wi && el && ui_take_click(wi, el);
}

// --- (lote 3 terror: N9, T7, T14, T11, T13) shapeshifting, voices, the AI's moves, splines, servo steps, emission ---
static bool api_shapeshift(uint32_t a, const char* mesh, const char* mat, float blend, bool morph) {
    return P.world && api_actor_valid(a) && anim_shapeshift_named(P.world, a, mesh, mat, blend, morph);
}
static bool api_shapeshift_copy(uint32_t a, uint32_t from, float blend) {
    return P.world && api_actor_valid(a) && api_actor_valid(from) && anim_shapeshift_copy(P.world, a, from, blend);
}
static float api_shapeshift_state(uint32_t a) { return P.world && api_actor_valid(a) ? anim_shapeshift_state(P.world, a) : -1.0f; }
static void api_voice_set(uint32_t a, const char* sound, float pitch) { if (api_actor_valid(a)) anim_voice_set(a, sound, pitch); }
static uint32_t api_voice_play(uint32_t a, float volume) { return P.world && api_actor_valid(a) ? anim_voice_play(P.world, a, volume) : 0u; }
static void api_voice_copy(uint32_t d, uint32_t s) { if (api_actor_valid(d) && api_actor_valid(s)) anim_voice_copy(d, s); }
static bool api_ai_move_to(uint32_t a, const float at[3], float speed) {
    if (!P.world || !api_actor_valid(a) || !at || !ecs_get(P.world, a, COMP_AI_AGENT)) return false;
    CCharacter* c = ecs_get(P.world, a, COMP_CHARACTER);
    if (c && speed > 0.0f) c->max_walk_speed = speed;
    return ai_move_to(P.world, a, at, 50.0f);
}
static void api_ai_stop(uint32_t a) { if (P.world && api_actor_valid(a)) ai_stop_movement(P.world, a); }
static bool api_spline_sample(uint32_t a, float d, float pos[3], float* len) {
    SplineCurve c;
    if (!P.world || !api_actor_valid(a) || !spline_world_curve(P.world, a, &c)) return false;
    float L = spline_distance_at_key(&c, spline_key_max(&c));
    if (len) *len = L;
    if (pos) spline_location_at_distance(&c, fminf(fmaxf(d, 0.0f), L), pos);
    return true;
}
static float api_spline_closest(uint32_t a, const float p[3]) {
    SplineCurve c;
    if (!P.world || !p || !api_actor_valid(a) || !spline_world_curve(P.world, a, &c)) return 0.0f;
    return spline_distance_at_key(&c, spline_closest_key(&c, p));
}
static uint32_t api_anim_step(uint32_t a, float sps, float stall) { return api_actor_valid(a) ? anim_servo(a, sps, stall) : 0u; }
static bool name_has(const char* s, const char* sub) { // (case ignored)
    for (; *s; s++) {
        size_t k = 0;
        while (sub[k] && s[k] && tolower((unsigned char)s[k]) == tolower((unsigned char)sub[k])) k++;
        if (!sub[k]) return true;
    }
    return false;
}
static bool api_actor_emissive(uint32_t a, const char* part, const float rgb[3]) {
    if (!P.world || !api_actor_valid(a) || !rgb) return false;
    Entity ps[ANIM_MAX_PARTS + ANIM_MAX_SKINS + 1];
    uint32_t n = anim_mesh_parts(P.world, a, ps, ANIM_MAX_PARTS + ANIM_MAX_SKINS);
    if (!n) ps[0] = a, n = 1; // (no Skeletal Mesh playing: the actor's own mesh)
    bool any = false;
    for (uint32_t i = 0; i < n; i++) {
        CStaticMesh* sm = ecs_get(P.world, ps[i], COMP_STATIC_MESH);
        const CName* nm = ecs_get(P.world, ps[i], COMP_NAME);
        if (!sm || (part && part[0] && ps[i] != a && (!nm || !name_has(nm->text, part)))) continue;
        memcpy(sm->emissive, rgb, 12);
        ecs_touch(P.world, ps[i]);
        any = true;
    }
    return any;
}

// --- (lote 4 fazenda) actors made in play, vehicles, cargo taken, a machine's options ---
static uint32_t api_actor_spawn(const char* mesh, int shape, const float at[3], const float rot[3], const float scale[3], const float rgb[3], float mass, const char* name) {
    if (!P.world || !at) return 0u;
    uint32_t mid = mesh && mesh[0] ? render_mesh_id_of(mesh) : (uint32_t)(shape >= 0 && shape < SHAPE_COUNT ? shape : SHAPE_CUBE);
    if (mesh && mesh[0] && !mid) return 0u;
    uint64_t mask = COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | (mass > 0.0f ? COMP_BIT(COMP_RIGID_BODY) : 0u);
    Entity e = ecs_create(P.world, mask);
    if (!e) return 0u;
    snprintf(((CName*)ecs_get(P.world, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name && name[0] ? name : "Spawned");
    CTransform* t = ecs_get(P.world, e, COMP_TRANSFORM);
    memcpy(t->location, at, 12);
    if (rot) memcpy(t->rotation, rot, 12);
    t->scale[0] = scale ? scale[0] : 1.0f, t->scale[1] = scale ? scale[1] : 1.0f, t->scale[2] = scale ? scale[2] : 1.0f;
    t->flags = mass > 0.0f ? MOBILITY_MOVABLE : mass < 0.0f ? MOBILITY_MOVABLE | TRANSFORM_NO_COLLISION : MOBILITY_STATIC; // (mass < 0: seen only, a border's line)
    CStaticMesh* m = ecs_get(P.world, e, COMP_STATIC_MESH);
    m->mesh = mid, m->roughness = 0.7f, m->cast_shadow = 1, m->uv_scale = 1.0f;
    m->base_color[0] = rgb ? rgb[0] : 0.5f, m->base_color[1] = rgb ? rgb[1] : 0.5f, m->base_color[2] = rgb ? rgb[2] : 0.5f;
    if (mass > 0.0f) {
        CRigidBody* rb = ecs_get(P.world, e, COMP_RIGID_BODY);
        memset(rb, 0, sizeof *rb);
        rb->simulate = 1, rb->enable_gravity = 1, rb->mass = mass, rb->friction = 0.8f, rb->restitution = 0.05f, rb->linear_damping = 0.05f, rb->angular_damping = 0.3f;
    }
    return e;
}
static bool api_actor_destroy(uint32_t a) {
    if (!api_actor_valid(a)) return false;
    ecs_destroy(P.world, a);
    return true;
}
static bool api_actor_rotation(uint32_t a, float rot[3]) {
    const CTransform* t = api_actor_valid(a) && rot ? ecs_get(P.world, a, COMP_TRANSFORM) : NULL;
    if (t) memcpy(rot, t->rotation, 12);
    return t != NULL;
}
static bool api_actor_set_rotation(uint32_t a, const float rot[3]) {
    CTransform* t = api_actor_valid(a) && rot ? ecs_get(P.world, a, COMP_TRANSFORM) : NULL;
    if (!t) return false;
    memcpy(t->rotation, rot, 12);
    ecs_touch(P.world, a);
    return true;
}
static bool api_actor_set_color(uint32_t a, const float rgb[3]) {
    if (!api_actor_valid(a) || !rgb) return false;
    if (ecs_get(P.world, a, COMP_VEHICLE)) return vehicle_paint(P.world, a, rgb);
    CStaticMesh* m = ecs_get(P.world, a, COMP_STATIC_MESH);
    if (!m) return false;
    memcpy(m->base_color, rgb, 12), m->material = 0;
    ecs_touch(P.world, a);
    return true;
}
static uint32_t api_vehicle_spawn(const char* vpath, const float at[3], float yaw, const char* name) {
    VehicleAsset* va = P.world && vpath && at ? veh_load(vpath) : NULL;
    if (!va) return 0u;
    float loc[3] = { at[0], at[1], at[2] + veh_rest_height(va) };
    return vehicle_spawn(P.world, va->hash, loc, yaw, name && name[0] ? name : va->name);
}
static float api_bin_take(uint32_t v, float kg) { return P.world && api_actor_valid(v) ? vehicle_bin_take(P.world, v, kg) : 0.0f; }
static float api_heap_take(float x, float y, float r, int mat, float kg) { return P.world ? vehicle_heap_take(P.world, x, y, r, mat, kg) : 0.0f; }
static void api_vehicle_tires(uint32_t v, float grip, float width) { if (P.world && api_actor_valid(v)) vehicle_tires(P.world, v, grip, width); }
static void api_vehicle_ballast(uint32_t v, float kg) { if (P.world && api_actor_valid(v)) vehicle_ballast(P.world, v, kg); }

// --- (lote 4 terror) lights, sight rules, launches, leaning, doors ajar ---
static float api_light_level(const float at[3]) {
    if (!P.world || !at) return 0.0f;
    float lux = 0.0f;
    for (uint32_t ai = 0; ai < P.world->archetype_count; ai++) {
        const EcsArchetype* ar = &P.world->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_LIGHT)) || !(ar->mask & COMP_BIT(COMP_TRANSFORM)) || !ar->count) continue;
        const CLight* l = ecs_arch_column(ar, COMP_LIGHT);
        const CTransform* t = ecs_arch_column(ar, COMP_TRANSFORM);
        for (uint32_t i = 0; i < ar->count; i++) {
            if (l[i].type != LIGHT_POINT && l[i].type != LIGHT_SPOT && l[i].type != LIGHT_RECT) continue;
            float d[3] = { at[0] - t[i].location[0], at[1] - t[i].location[1], at[2] - t[i].location[2] };
            float d2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2], r = l[i].attenuation_radius > 0.0f ? l[i].attenuation_radius : 1000.0f;
            if (d2 > r * r || l[i].intensity <= 0.0f) continue;
            float win = 1.0f - d2 / (r * r), k = win * win; // (the smooth cut at the radius)
            if (l[i].type == LIGHT_SPOT && d2 > 1.0f) { // the cone: the light's forward (pitch, yaw)
                float pt = t[i].rotation[0] * 0.01745329f, yw = t[i].rotation[1] * 0.01745329f, dl = sqrtf(d2);
                float f[3] = { cosf(pt) * cosf(yw), cosf(pt) * sinf(yw), sinf(pt) };
                float c = (d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) / dl, co = cosf(l[i].outer_cone * 0.01745329f), ci = cosf(fminf(l[i].inner_cone, l[i].outer_cone) * 0.01745329f);
                k *= c <= co ? 0.0f : c >= ci || ci <= co ? 1.0f : (c - co) / (ci - co);
            }
            lux += l[i].intensity * k / fmaxf(d2 * 1e-4f, 0.01f); // (candela over the square of the meters)
        }
    }
    return lux;
}
static uint32_t api_lights_in(const float at[3], float radius, uint32_t* out, uint32_t cap) {
    uint32_t n = 0;
    if (!P.world || !at) return 0;
    for (uint32_t ai = 0; ai < P.world->archetype_count; ai++) {
        const EcsArchetype* ar = &P.world->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_LIGHT)) || !(ar->mask & COMP_BIT(COMP_TRANSFORM)) || !ar->count) continue;
        const CLight* l = ecs_arch_column(ar, COMP_LIGHT);
        const CTransform* t = ecs_arch_column(ar, COMP_TRANSFORM);
        const Entity* es = ecs_arch_entities(ar);
        for (uint32_t i = 0; i < ar->count; i++) {
            if (l[i].type == LIGHT_DIRECTIONAL || l[i].type == LIGHT_SKY) continue;
            float d[3] = { at[0] - t[i].location[0], at[1] - t[i].location[1], at[2] - t[i].location[2] };
            if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > radius * radius) continue;
            if (out && n < cap) out[n] = es[i];
            n++;
        }
    }
    return n;
}
static bool api_light_color(uint32_t a, const float rgb[3]) {
    CLight* l = api_actor_valid(a) && rgb ? ecs_get(P.world, a, COMP_LIGHT) : NULL;
    if (!l) return false;
    memcpy(l->color, rgb, 12);
    ecs_touch(P.world, a);
    return true;
}
static bool api_ai_sight_rule(const char* tag, float scale) { return ai_set_sight_rule(tag, scale); }
static bool api_character_launch(uint32_t a, const float v[3]) {
    CCharacter* c = api_actor_valid(a) && v ? ecs_get(P.world, a, COMP_CHARACTER) : NULL;
    if (!c) return false;
    memcpy(c->velocity, v, 12);
    if (v[2] > 0.0f) c->on_ground = 0;
    return true;
}
static void api_view_lean(float right, float up, float roll) { bp_view_lean(right, up, roll); }
static bool api_device_peek(uint32_t a, float amount) { return P.world && api_actor_valid(a) && interaction_device_peek(P.world, a, amount); }
static float api_device_amount(uint32_t a) { return P.world && api_actor_valid(a) ? interaction_device_amount(P.world, a) : 0.0f; }

// --- (lote 5-6 terror) inventory slots, saves, health, bones, speed, the voices' proximity ---
static int api_inventory_slot(uint32_t a, int slot, char* name, uint32_t cap) {
    if (!P.world || !api_actor_valid(a)) return -1;
    if (slot < 0 || slot >= inv_slot_count(P.world, a)) return -1;
    uint32_t item = 0;
    int count = 0;
    if (name && cap) name[0] = 0;
    if (!inv_get_slot(P.world, a, slot, &item, &count) || !item || count <= 0) return 0;
    const ItemDef* d = inv_item_by_hash(item);
    if (name && cap && d) snprintf(name, cap, "%s", d->name);
    return count;
}
static int api_inventory_add(uint32_t a, const char* item, int n) {
    const ItemDef* d = item ? inv_item_by_name(item) : NULL;
    return d && api_actor_valid(a) ? inv_add(P.world, a, d->hash, n) : 0;
}
static bool api_progress_save(const char* slot, const char* display) { return P.world && slot && slot[0] && progress_save(P.world, slot, display ? display : slot, 0); }
static float api_apply_damage(uint32_t a, float amount, const char* type, uint32_t inst) {
    return P.world && api_actor_valid(a) ? health_apply_damage(P.world, a, amount, type ? type : "", inst, inst) : 0.0f;
}
static float api_health(uint32_t a, float* mx) {
    if (!P.world || !api_actor_valid(a)) return 0.0f;
    if (mx) *mx = health_get_max(P.world, a);
    return health_get(P.world, a);
}
static bool api_revive(uint32_t a, float h) { return P.world && api_actor_valid(a) && health_revive(P.world, a, h); }
static bool api_bone_location(uint32_t a, const char* bone, float out[3]) {
    float rows[3][4];
    if (!P.world || !api_actor_valid(a) || !bone || !out || !anim_socket_world(P.world, a, bone, rows)) return false;
    out[0] = rows[0][3], out[1] = rows[1][3], out[2] = rows[2][3];
    return true;
}
static bool api_hide_bone(uint32_t a, const char* bone, bool hide) { return P.world && api_actor_valid(a) && bone && anim_hide_bone(P.world, a, bone, hide); }
static bool api_character_speed(uint32_t a, float speed) {
    CCharacter* c = api_actor_valid(a) ? ecs_get(P.world, a, COMP_CHARACTER) : NULL;
    if (!c || speed < 0.0f) return false;
    c->max_walk_speed = speed;
    return true;
}
static void api_voice_talker(int talker, uint32_t pawn, float volume) {
    voice_set_talker_entity(talker, api_actor_valid(pawn) ? pawn : 0u);
    voice_set_talker_volume(talker, volume);
}

static void api_vehicle_steer(uint32_t v, float steer, float throttle, bool ov) { if (P.world && api_actor_valid(v)) vehicle_override(P.world, v, ov, steer, throttle); } // (lote 5 fazenda)
static bool api_vehicle_force(uint32_t v, const float f[3], const float at[3]) { return P.world && api_actor_valid(v) && vehicle_add_force(P.world, v, f, at); }
static float api_input_value(const char* name) { // ((N14, S19) a key, an action, the wheel's)
    if (!name || !name[0]) return 0.0f;
    const WheelInput* wh = wheel_state();
    if (!_strnicmp(name, "Wheel ", 6)) {
        const char* k = name + 6;
        return !_stricmp(k, "Steer") ? wh->steer : !_stricmp(k, "Throttle") ? wh->throttle : !_stricmp(k, "Brake") ? wh->brake : !_stricmp(k, "Clutch") ? wh->clutch
             : !_stricmp(k, "Gear") ? (float)wh->gear : !_stricmp(k, "Present") ? (wh->present ? 1.0f : 0.0f) : 0.0f;
    }
    float v[3] = { 0, 0, 0 };
    if (input_action_state(name, v, NULL, NULL, NULL)) return v[0];
    return input_key_held(name) ? 1.0f : 0.0f;
}
static void api_vehicle_manual(uint32_t v, bool on) { if (P.world && api_actor_valid(v)) vehicle_set_manual(P.world, v, on); }
static void api_vehicle_clutch(uint32_t v, float c) { if (P.world && api_actor_valid(v)) vehicle_set_clutch(P.world, v, c); }
static void api_vehicle_shift(uint32_t v, int g) { if (P.world && api_actor_valid(v)) vehicle_shift(P.world, v, g); }
static bool api_vehicle_drivetrain(uint32_t v, float out[8]) { return P.world && api_actor_valid(v) && vehicle_drivetrain(P.world, v, out); }
static bool api_actor_dirt(uint32_t a, float d, float m) { // ((N15) dirt.c)
    if (!api_actor_valid(a)) return false;
    dirt_set(a, d, m);
    return true;
}
static bool api_actor_dirt_get(uint32_t a, float out[2]) { return api_actor_valid(a) && out && dirt_get(a, &out[0], &out[1]); }
// --- (lote 6 fazenda, builder-basic) the roads ---
static bool api_road_info(const float pos[3], float heading, float out[8]) {
    TrafficLaneInfo li;
    if (!out || !traffic_lane_info(pos, heading, &li)) return false;
    out[0] = li.speed_limit_kmh, out[1] = li.lateral_cm, out[2] = li.to_stop_line_cm, out[3] = (float)li.signal;
    out[4] = li.wrong_way ? 1.0f : 0.0f, out[5] = (float)li.road, out[6] = li.distance_cm, out[7] = 0.0f;
    return true;
}
static uint32_t api_road_route(const float a[3], const float b[3], float (*pts)[3], uint32_t cap, float* len) { return a && b && pts ? traffic_route(a, b, pts, cap, len) : 0u; }
// --- (N27, N28, builder-basic) the camera's presets, the Local Fog Volumes ---
static bool api_camera_preset(uint32_t a, const char* name, float focus_cm) {
    int p = camera_preset_find(name);
    CCamera* c = P.world && api_actor_valid(a) && p > 0 ? ecs_get(P.world, (Entity)a, COMP_CAMERA) : NULL;
    if (!c) return false;
    camera_apply_preset(c, p, focus_cm);
    return true;
}
static bool api_fog_volume_set(uint32_t a, const float in[8]) {
    if (!P.world || !in || !api_actor_valid(a)) return false;
    CFogVolume* f = ecs_get(P.world, (Entity)a, COMP_FOG_VOLUME);
    if (!f && ecs_add(P.world, (Entity)a, COMP_FOG_VOLUME)) f = ecs_get(P.world, (Entity)a, COMP_FOG_VOLUME);
    if (!f) return false;
    f->density = fmaxf(in[0], 0.0f), f->height_falloff = fmaxf(in[1], 0.0f), f->edge_falloff = fminf(fmaxf(in[2], 0.01f), 1.0f);
    f->noise = fminf(fmaxf(in[3], 0.0f), 1.0f), f->noise_size_cm = fmaxf(in[4], 0.0f);
    for (int k = 0; k < 3; k++)
        if (in[5 + k] >= 0.0f) f->albedo[k] = in[5 + k];
    return true;
}
// (N22) a volumetric height fog in the level: the dust's cloud joins its froxels (alone it would turn them on: ~1 ms)
static bool world_volumetric_fog(World* w) {
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* ar = &w->archetypes[ai];
        if (!ar->count || !(ar->mask & COMP_BIT(COMP_FOG))) continue;
        const CFog* f = ecs_arch_column(ar, COMP_FOG);
        for (uint32_t r = 0; r < ar->count; r++)
            if (f[r].volumetric && f[r].density > 0.0f) return true;
    }
    return false;
}
static uint32_t api_work_dust(uint32_t a, int kind, const float at[3], float yaw, float rate, const float rgb[3]) { // ((N22) particles.c ps_work_asset)
    if (!P.world || !at || kind < RE_DUST_PARTICLES || kind > RE_DUST_CLOUD) return 0u;
    World* w = P.world;
    if (kind == RE_DUST_CLOUD && !world_volumetric_fog(w)) rate = 0.0f; // (no volumetric fog: the particles alone)
    if (!a) {
        Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM));
        if (!e) return 0u;
        static const char* const nm[3] = { "Work Dust", "Work Clods", "Work Dust Cloud" };
        snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", nm[kind]);
        CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
        t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE | TRANSFORM_NO_COLLISION;
        if (kind == RE_DUST_CLOUD) {
            t->scale[0] = 9.0f, t->scale[1] = 6.0f, t->scale[2] = 3.5f;
            if (!ecs_add(w, e, COMP_FOG_VOLUME)) return ecs_destroy(w, e), 0u;
            CFogVolume* f = ecs_get(w, e, COMP_FOG_VOLUME);
            f->shape = 0, f->density = 0.0f, f->edge_falloff = 0.8f, f->height_falloff = 1.2f, f->noise = 0.7f, f->noise_size_cm = 300.0f;
            f->albedo[0] = 0.62f, f->albedo[1] = 0.52f, f->albedo[2] = 0.38f;
        } else {
            uint32_t h = ps_work_asset(kind);
            if (!h || !ecs_add(w, e, COMP_PARTICLE_SYSTEM)) return ecs_destroy(w, e), 0u;
            CParticleSystem* c = ecs_get(w, e, COMP_PARTICLE_SYSTEM);
            particles_system_defaults(c);
            c->asset = h, c->active = 0;
        }
        a = e;
    } else if (!api_actor_valid(a)) return 0u;
    CTransform* t = ecs_get(w, (Entity)a, COMP_TRANSFORM);
    if (t) memcpy(t->location, at, 12), t->rotation[0] = t->rotation[2] = 0.0f, t->rotation[1] = yaw;
    if (kind == RE_DUST_CLOUD) {
        CFogVolume* f = ecs_get(w, (Entity)a, COMP_FOG_VOLUME);
        if (!f) return 0u;
        f->density = fmaxf(rate, 0.0f);
        if (rgb) memcpy(f->albedo, rgb, 12);
        return a;
    }
    CParticleSystem* c = ecs_get(w, (Entity)a, COMP_PARTICLE_SYSTEM);
    if (!c) return 0u;
    c->spawn_scale = fmaxf(rate, 0.0f);
    if (rgb) c->color[0] = rgb[0], c->color[1] = rgb[1], c->color[2] = rgb[2];
    bool on = rate > 0.001f;
    if (on != (c->active != 0)) particles_activate(w, (Entity)a, on, false);
    return a;
}
static bool api_fog_volume_get(uint32_t a, float out[8]) {
    const CFogVolume* f = P.world && out && api_actor_valid(a) ? ecs_get(P.world, (Entity)a, COMP_FOG_VOLUME) : NULL;
    if (!f) return false;
    out[0] = f->density, out[1] = f->height_falloff, out[2] = f->edge_falloff, out[3] = f->noise, out[4] = f->noise_size_cm;
    for (int k = 0; k < 3; k++) out[5 + k] = f->albedo[k];
    return true;
}

// --- (C4 conveyors) the moving surfaces, the body's velocity, Simulate Physics, the class, the fields' tooltips ---
static bool api_surface_motion(uint32_t a, const float lin[3], const float ang[3], const float pivot[3]) {
    if (!api_actor_valid(a)) return false;
    PhysSurfaceMotion m;
    memset(&m, 0, sizeof m);
    if (lin) memcpy(m.lin, lin, 12);
    if (ang) memcpy(m.ang, ang, 12);
    if (pivot) memcpy(m.pivot, pivot, 12);
    return physics_set_surface_motion(P.world, a, &m);
}
static uint32_t api_surface_riders(uint32_t a, uint32_t* out, uint32_t cap) {
    return api_actor_valid(a) ? physics_surface_riders(P.world, a, out, cap) : 0u;
}
static bool api_surface_hold(uint32_t a, bool hold) { return api_actor_valid(a) && physics_set_surface_hold(P.world, a, hold); }
static bool api_actor_velocity(uint32_t a, float out[3]) {
    float v[3];
    if (!out || !api_actor_valid(a) || !physics_get_linear_velocity(P.world, a, v)) return false;
    memcpy(out, v, 12);
    return true;
}
static bool api_actor_simulate(uint32_t a, bool on) {
    if (!api_actor_valid(a) || !ecs_get(P.world, a, COMP_STATIC_MESH) || !ecs_get(P.world, a, COMP_TRANSFORM)) return false;
    physics_set_simulate(P.world, a, on);
    CRigidBody* rb = ecs_get(P.world, a, COMP_RIGID_BODY);
    if (rb) memset(rb->velocity, 0, 12), memset(rb->angular_velocity, 0, 12); // (off: kept still where it is; on: at rest, awake)
    ecs_touch(P.world, a);
    return true;
}
static const char* api_actor_class(uint32_t a) {
    const CBlueprint* b = api_actor_valid(a) ? ecs_get(P.world, a, COMP_BLUEPRINT) : NULL;
    BpAsset* asset = b ? bp_find_hash(b->asset_hash) : NULL;
    return asset ? asset->name : "";
}
static bool api_component_tip(const char* plugin, const char* component, const char* field, const char* tooltip) {
    int pi = plugin_by_name(plugin), ci = plugin_comp_find(component);
    if (pi < 0 || ci < 0 || !field || !tooltip || strlen(tooltip) > 159 || V2.comp[ci].plugin != (uint8_t)pi) return false;
    PluginComp* c = &V2.comp[ci];
    for (uint32_t k = 0; k < c->nfields; k++)
        if (!strcmp(c->f[k].name, field)) {
            snprintf(c->f[k].tip, sizeof c->f[k].tip, "%s", tooltip);
            return true;
        }
    return false;
}

// --- the table and the unloading ---
static void v2_fill_api(RePluginApi* a) {
    a->set_string = api_set_string, a->add_event = api_add_event, a->fire_event = api_fire_event;
    a->add_component = api_add_component, a->component_actors = api_component_actors, a->component_get = api_component_get,
    a->component_set = api_component_set;
    a->actor_valid = api_actor_valid, a->actor_name = api_actor_name, a->actor_location = api_actor_location,
    a->actor_set_location = api_actor_set_location, a->actor_has_tag = api_actor_has_tag;
    a->content_path = api_content_path, a->add_save_chunk = api_add_save_chunk;
    a->delta_write = progress_delta_write, a->delta_apply = progress_delta_apply; // (N12)
    a->ground_sample = api_ground_sample, a->ground_brush = api_ground_brush; // (N2)
    a->ground_soil_dry = api_ground_soil_dry; // (2026-11-27)
    a->net_role = api_net_role, a->net_state_add = api_net_state_add; // (C1 / N11)
    a->crop_edge_set = api_crop_edge_set, a->crop_edge_get = api_crop_edge_get; // (N29)
    a->vehicle_couple = api_vehicle_couple, a->vehicle_uncouple = api_vehicle_uncouple, a->vehicle_set_hitch_lift = api_vehicle_set_hitch_lift; // (N4)
    a->vehicle_set_pto = api_vehicle_set_pto, a->vehicle_hitch_state = api_vehicle_hitch_state;
    a->vehicle_state = api_vehicle_state, a->vehicles_list = api_vehicles_list, a->vehicle_hitch_point = api_vehicle_hitch_point; // (S1-S6)
    a->vehicle_set_tool_op = api_vehicle_set_tool_op, a->ground_count_stages = api_ground_count_stages;
    a->capture_show = api_capture_show, a->capture_static = api_capture_static, a->capture_camera = api_capture_camera, a->capture_stats = api_capture_stats; // (N7)
    a->actor_observed = api_actor_observed, a->device_set = api_device_set, a->device_active = api_device_active, a->light_get = api_light_get;
    a->light_set = api_light_set, a->actors_with_tag = api_actors_with_tag, a->actor_yaw = api_actor_yaw, a->actor_set_yaw = api_actor_set_yaw; // (lote 1 terror)
    a->player_pawn = api_player_pawn, a->player_view = api_player_view, a->view_lock = api_view_lock; // (lote 2 terror)
    a->sound_play = api_sound_play, a->sound_stop = api_sound_stop, a->sound_volume = api_sound_volume, a->ai_noise = api_ai_noise;
    a->horror_filter = api_horror_filter, a->horror_rig = api_horror_rig, a->horror_dip = api_horror_dip, a->horror_tension = api_horror_tension;
    a->horror_tension_get = api_horror_tension_get, a->inventory_count = api_inventory_count, a->inventory_remove = api_inventory_remove;
    a->physics_impulse = api_physics_impulse, a->actor_tag_set = api_actor_tag_set, a->actor_set_hidden = api_actor_set_hidden, a->anim_montage = api_anim_montage;
    a->calendar_get = api_calendar_get, a->calendar_set = api_calendar_set, a->calendar_skip = api_calendar_skip; // (N13)
    a->weather_at = api_weather_at; // (S17)
    a->bin_add = api_bin_add, a->bin_info = api_bin_info, a->bin_unload = api_bin_unload, a->cargo_name = cargo_name, a->heap_mass = api_heap_mass; // (N10)
    a->content_dir = api_content_dir; // (S2)
    a->part_count = api_part_count, a->part_state = api_part_state, a->part_name = api_part_name, a->part_index = api_part_index; // (N5)
    a->part_set_health = api_part_set_health, a->part_reset_use = api_part_reset_use, a->part_detach = api_part_detach, a->part_spare = api_part_spare;
    a->part_attach = api_part_attach, a->part_pos = api_part_pos, a->part_mass = api_part_mass;
    a->vehicle_power_scale = api_vehicle_power_scale, a->vehicle_engine_kw = api_vehicle_engine_kw, a->vehicle_engine = api_vehicle_engine; // (S10)
    a->vehicle_hold = api_vehicle_hold, a->vehicle_held = api_vehicle_held; // (S11)
    a->vehicle_cab_view = api_vehicle_cab_view, a->vehicle_driven = api_vehicle_driven; // (S18)
    a->widget_text = api_widget_text, a->widget_percent = api_widget_percent, a->widget_clicked = api_widget_clicked;
    a->shapeshift = api_shapeshift, a->shapeshift_copy = api_shapeshift_copy, a->shapeshift_state = api_shapeshift_state; // (lote 3 terror)
    a->voice_set = api_voice_set, a->voice_play = api_voice_play, a->voice_copy = api_voice_copy, a->ai_move_to = api_ai_move_to, a->ai_stop = api_ai_stop;
    a->spline_sample = api_spline_sample, a->spline_closest = api_spline_closest, a->anim_step = api_anim_step, a->actor_emissive = api_actor_emissive;
    a->actor_spawn = api_actor_spawn, a->actor_destroy = api_actor_destroy, a->actor_rotation = api_actor_rotation, a->actor_set_rotation = api_actor_set_rotation; // (lote 4 fazenda)
    a->actor_set_color = api_actor_set_color, a->vehicle_spawn = api_vehicle_spawn, a->bin_take = api_bin_take, a->heap_take = api_heap_take;
    a->vehicle_tires = api_vehicle_tires, a->vehicle_ballast = api_vehicle_ballast;
    a->light_level = api_light_level, a->lights_in = api_lights_in, a->light_color = api_light_color, a->ai_sight_rule = api_ai_sight_rule; // (lote 4 terror)
    a->character_launch = api_character_launch, a->view_lean = api_view_lean, a->device_peek = api_device_peek, a->device_amount = api_device_amount;
    a->inventory_slot = api_inventory_slot, a->inventory_add = api_inventory_add, a->progress_save = api_progress_save, a->apply_damage = api_apply_damage; // (lote 5-6 terror)
    a->health = api_health, a->revive = api_revive, a->bone_location = api_bone_location, a->hide_bone = api_hide_bone, a->character_speed = api_character_speed;
    a->voice_talker = api_voice_talker;
    a->vehicle_steer = api_vehicle_steer, a->vehicle_force = api_vehicle_force; // (lote 5 fazenda)
    a->road_info = api_road_info, a->road_route = api_road_route; // (lote 6 fazenda, builder-basic)
    a->camera_preset = api_camera_preset, a->fog_volume_set = api_fog_volume_set, a->fog_volume_get = api_fog_volume_get; // (N27, N28)
    a->work_dust = api_work_dust; // (N22)
    a->input_value = api_input_value, a->vehicle_manual = api_vehicle_manual, a->vehicle_clutch = api_vehicle_clutch, a->vehicle_shift = api_vehicle_shift; // (N14, S19)
    a->vehicle_drivetrain = api_vehicle_drivetrain;
    a->actor_dirt = api_actor_dirt, a->actor_dirt_get = api_actor_dirt_get; // (N15)
    a->surface_motion = api_surface_motion, a->surface_riders = api_surface_riders, a->surface_hold = api_surface_hold; // (C4)
    a->actor_velocity = api_actor_velocity, a->actor_simulate = api_actor_simulate, a->actor_class = api_actor_class, a->component_tip = api_component_tip;
}
static void v2_drop(uint32_t pi) {
    uint32_t k = 0;
    for (uint32_t j = 0; j < V2.nev; j++)
        if (V2.ev[j].plugin != pi) V2.ev[k++] = V2.ev[j];
    V2.nev = k, k = 0;
    for (uint32_t j = 0; j < V2.ncomp; j++)
        if (V2.comp[j].plugin != pi) V2.comp[k++] = V2.comp[j];
    V2.ncomp = k, k = 0;
    for (uint32_t j = 0; j < V2.nchunk; j++)
        if (V2.chunk[j].plugin != pi) V2.chunk[k++] = V2.chunk[j];
    V2.nchunk = k;
}
