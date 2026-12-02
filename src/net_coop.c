// Co-op world state (net_coop.h; C1 / N11). STEPS 1 + 2 of 3: the settings, the providers, the tables and per-peer bit sets
// reserved at net_coop_begin, the change collection (ground bands, devices, vehicles, loose parts, plugin blobs), the dirty
// bits per peer, the in-flight ring with its ack / lost-send handling, the byte budget and the priority / rate selection,
// the late-join marking, the state hashes and the pure-logic selftest.
//   Step 2: the M_COOP / M_COOP_REQ messages: a batch's records built and queued with net_send_tracked (send_batch),
//   net_coop_receive's decode and apply (a client's M_COOP; the server's checked requests), net_coop_request, the join's
//   layout hash, the remote driver (VehObj.rdriver: VehNetState.driver) and the braking of a vehicle whose driver leaves.
//   No dirty bit is cleared without a message that carried it.
//   Thread: the game thread's. Memory: one ReVmBuf reserved at begin; nothing allocated in a frame.
#include "net_coop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "interaction.h"
#include "mem.h"
#include "net_band_codec.h"
#include "online.h"
#include "platform.h"
#include "plugins.h"
#include "vehicle.h"
#include "zip_read.h"

#define NC_NAME 48u
#define NC_HOUSE_S 2.0 // the device / vehicle / plugin tables look for new actors every this many seconds

// --- Settings ---------------------------------------------------------------------------------------------------------
static NetCoopSettings S;
static bool S_set;

void net_coop_settings_default(NetCoopSettings* s) {
    memset(s, 0, sizeof *s);
    static const struct { float hz; uint8_t prio; } d[NCOOP_KIND_COUNT] = { { 10.0f, 1 }, { 15.0f, 4 }, { 30.0f, 3 }, { 15.0f, 3 }, { 10.0f, 2 } };
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) s->kind[k].on = true, s->kind[k].rate_hz = d[k].hz, s->kind[k].priority = d[k].prio;
    s->budget_bytes_s = 32u * 1024u, s->catchup_bytes_s = 128u * 1024u, s->resend_min_s = 0.1f;
    s->max_tiles = 8192u, s->max_devices = 512u, s->max_vehicles = 64u, s->max_loose = 256u, s->max_plugin_objs = 1024u;
}
static void settings_ensure(void) {
    if (!S_set) net_coop_settings_default(&S), S_set = true;
}
static NetCoopSettings S_next; // configured while a session ran: taken at the next net_coop_begin
static bool S_next_set, S_in_session;
void net_coop_configure(const NetCoopSettings* s) {
    if (!s) return;
    NetCoopSettings n = *s;
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) {
        n.kind[k].rate_hz = fminf(fmaxf(n.kind[k].rate_hz, 1.0f), 60.0f);
        if (n.kind[k].priority > 9u) n.kind[k].priority = 9u;
    }
    if (n.budget_bytes_s < 1024u) n.budget_bytes_s = 1024u;
    if (n.catchup_bytes_s < n.budget_bytes_s) n.catchup_bytes_s = n.budget_bytes_s;
    if (n.resend_min_s < 0.02f) n.resend_min_s = 0.02f;
    if (S_in_session) S_next = n, S_next_set = true; // (the tables of the running session are sized by the old ones)
    else S = n, S_set = true;
}
const NetCoopSettings* net_coop_settings(void) {
    settings_ensure();
    return &S;
}

// --- Providers --------------------------------------------------------------------------------------------------------
typedef struct Prov {
    char name[NC_NAME], component[NC_NAME];
    uint32_t bytes_max;
    float rate_hz;
    uint32_t (*write)(uint32_t actor, void* buf, uint32_t cap, void* user);
    void (*read)(uint32_t actor, const void* buf, uint32_t n, void* user);
    void* user;
    int comp; // plugin_comp_find at begin (-1: none)
} Prov;
static Prov g_prov[NCOOP_MAX_PROVIDERS];
static uint32_t g_nprov;

bool net_coop_provider_find(const char* name, NetCoopProvider* out) {
    for (uint32_t i = 0; name && out && i < g_nprov; i++)
        if (!strcmp(g_prov[i].name, name)) {
            const NetCoopProvider p = { g_prov[i].name, g_prov[i].component, g_prov[i].bytes_max, g_prov[i].rate_hz, g_prov[i].write, g_prov[i].read, g_prov[i].user };
            *out = p;
            return true;
        }
    return false;
}

int net_coop_add_provider(const NetCoopProvider* p) {
    if (!p || !p->name || !p->component || !p->write || !p->read || !p->name[0] || p->bytes_max == 0u || p->bytes_max > NCOOP_BLOB_MAX) return -1;
    if (g_nprov >= NCOOP_MAX_PROVIDERS) return -1;
    for (uint32_t i = 0; i < g_nprov; i++)
        if (!strcmp(g_prov[i].name, p->name)) return -1;
    Prov* d = &g_prov[g_nprov];
    memset(d, 0, sizeof *d);
    snprintf(d->name, sizeof d->name, "%s", p->name), snprintf(d->component, sizeof d->component, "%s", p->component);
    d->bytes_max = p->bytes_max, d->rate_hz = p->rate_hz, d->write = p->write, d->read = p->read, d->user = p->user, d->comp = -1;
    return (int)g_nprov++;
}

// --- Pure helpers (the selftest checks them without a world) -----------------------------------------------------------
static inline bool bit_get(const uint32_t* b, uint32_t i) { return (b[i >> 5] >> (i & 31u) & 1u) != 0; }
static inline void bit_set(uint32_t* b, uint32_t i) { b[i >> 5] |= 1u << (i & 31u); }
static inline void bit_clr(uint32_t* b, uint32_t i) { b[i >> 5] &= ~(1u << (i & 31u)); }
// the next set bit at or after `from`, wrapping once; UINT32_MAX: none
static uint32_t bit_scan(const uint32_t* b, uint32_t from, uint32_t end) { // the first set bit in [from, end)
    for (uint32_t i = from; i < end;) {
        const uint32_t w = b[i >> 5] >> (i & 31u);
        if (!w) {
            i = (i | 31u) + 1u;
            continue;
        }
        uint32_t k = 0;
        for (uint32_t t = w; !(t & 1u); t >>= 1) k++;
        i += k;
        return i < end ? i : 0xFFFFFFFFu;
    }
    return 0xFFFFFFFFu;
}
static uint32_t bit_next(const uint32_t* b, uint32_t nbits, uint32_t from) {
    if (!nbits) return 0xFFFFFFFFu;
    if (from >= nbits) from = 0;
    const uint32_t i = bit_scan(b, from, nbits);
    return i != 0xFFFFFFFFu ? i : bit_scan(b, 0, from);
}
static uint32_t bits_count(const uint32_t* b, uint32_t nbits) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < (nbits + 31u) >> 5; i++)
        for (uint32_t w = b[i]; w; w &= w - 1u) n++;
    return n;
}
// a changed object may go again after 1 / rate_hz (ticks of tick_hz; the 16-bit tick counters wrap)
static bool rate_ok(uint16_t now, uint16_t last, float rate_hz, int tick_hz) {
    const float need = (float)tick_hz / fmaxf(rate_hz, 1.0f);
    return (float)(uint16_t)(now - last) >= need - 0.001f;
}
// the byte budget of a client: refilled per tick at the rate, a burst of a quarter second at most
static float budget_refill(float bytes, float rate_bytes_s, int tick_hz) {
    bytes += rate_bytes_s / (float)tick_hz;
    return fminf(bytes, rate_bytes_s * 0.25f + 1.0f);
}
// the kinds by priority, highest first (ties: the kind's number)
static void kinds_by_priority(const NetCoopSettings* s, int out[NCOOP_KIND_COUNT]) {
    int n = 0;
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) {
        int j = n++;
        while (j > 0 && s->kind[out[j - 1]].priority < s->kind[k].priority) out[j] = out[j - 1], j--;
        out[j] = k;
    }
}
// a ref: the kind and the object's index in its table (a ground band: its band id)
#define REF(kind, idx) (((uint32_t)(kind) << 28) | ((idx) & 0x0FFFFFFFu))
#define REF_KIND(r) ((r) >> 28)
#define REF_IDX(r) ((r) & 0x0FFFFFFFu)

// --- The session ---------------------------------------------------------------------------------------------------------
typedef struct DevObj { Entity e; uint32_t key; DeviceNetState last, start; uint8_t skip; } DevObj;
typedef struct VehObj { Entity e; uint32_t key; VehNetState last; uint8_t skip, rdriver, rpeer; } VehObj; // rdriver: the remote driver's player + 1 (0: none), rpeer its peer
typedef struct LooseObj { Entity veh; uint32_t veh_key; int32_t part; Entity loose; uint32_t key; uint8_t live; } LooseObj;
typedef struct PlugObj { Entity actor; uint32_t key; uint16_t prov; uint8_t len, skip; uint8_t blob[NCOOP_BLOB_MAX]; } PlugObj;
typedef struct Inflight { uint32_t token; uint16_t tick; uint8_t n; uint32_t refs[NCOOP_REFS_PER_MSG]; } Inflight;
typedef struct Peer {
    bool used;
    bool ready;                             // its tables are made (NCOOP_REQ_READY): before that an M_COOP would be dropped
    uint32_t* dirty[NCOOP_KIND_COUNT];      // a bit per object
    uint16_t* sent_tick[NCOOP_KIND_COUNT];  // the tick of the last send of each object
    Inflight* ring;                         // [NCOOP_INFLIGHT]
    uint32_t ring_n;                        // entries in use (in order of sending)
    float budget;                           // bytes
    uint32_t backlog;                       // objects marked at join and not yet sent
    uint32_t cursor[NCOOP_KIND_COUNT];      // the scan's start (fair to every object)
} Peer;

static struct {
    bool active, server;
    World* w;
    int max_peers;
    ReVmBuf mem;
    uint32_t cap[NCOOP_KIND_COUNT];         // objects (ground: band ids) the kind's tables hold
    DevObj* dev;
    VehObj* veh;
    LooseObj* loose;
    PlugObj* plug;
    uint32_t ndev, nveh, nloose, nplug;
    Peer peer[NET_MAX_PEERS];
    uint32_t tick;                          // the network ticks (the 16-bit counters' source)
    int tick_hz;
    double last_house, win_start;
    uint32_t win_bytes_kind[NCOOP_KIND_COUNT], win_records[NCOOP_KIND_COUNT];
    uint32_t win_peer_bytes[NET_MAX_PEERS];
    Entity pending_skip[64];
    uint32_t npending;
    bool keys_built;
    uint32_t key_dups;
    double ctl_at;                          // a client: when its controls last went
    uint8_t ctl_last[12];
} C;
static NetCoopStats ST;
const NetCoopStats* net_coop_stats(void) { return &ST; }

static void* carve(uint8_t** at, size_t bytes) {
    *at = (uint8_t*)(((uintptr_t)*at + 15u) & ~(uintptr_t)15u);
    void* p = *at;
    *at += bytes;
    return p;
}
static size_t carve_size(size_t bytes) { return ((bytes + 15u) & ~(size_t)15u) + 16u; }

static bool kind_on(int k) { return S.kind[k].on; }

static void reserve_sizes(size_t* total, uint32_t cap[NCOOP_KIND_COUNT], int max_peers) {
    cap[NCOOP_GROUND] = kind_on(NCOOP_GROUND) ? S.max_tiles * GF_NET_BANDS : 0u;
    cap[NCOOP_DEVICE] = kind_on(NCOOP_DEVICE) ? S.max_devices : 0u;
    cap[NCOOP_VEHICLE] = kind_on(NCOOP_VEHICLE) ? S.max_vehicles : 0u;
    cap[NCOOP_LOOSE] = kind_on(NCOOP_LOOSE) ? S.max_loose : 0u;
    cap[NCOOP_PLUGIN] = kind_on(NCOOP_PLUGIN) ? S.max_plugin_objs : 0u;
    size_t t = 0;
    t += carve_size(sizeof(DevObj) * cap[NCOOP_DEVICE]) + carve_size(sizeof(VehObj) * cap[NCOOP_VEHICLE]);
    t += carve_size(sizeof(LooseObj) * cap[NCOOP_LOOSE]) + carve_size(sizeof(PlugObj) * cap[NCOOP_PLUGIN]);
    for (int p = 0; p < max_peers; p++) {
        for (int k = 0; k < NCOOP_KIND_COUNT; k++) t += carve_size(((cap[k] + 31u) >> 5) * 4u) + carve_size(sizeof(uint16_t) * cap[k]);
        t += carve_size(sizeof(Inflight) * NCOOP_INFLIGHT);
    }
    *total = t + 4096u;
}

// the entities with a component, in the world's order (up to cap)
static uint32_t scan_comp(World* w, int comp, Entity* out, uint32_t cap) {
    uint32_t n = 0;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!(a->mask & COMP_BIT(comp)) || !a->count) continue;
        const Entity* ents = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            if (n < cap) out[n] = ents[i];
            n++;
        }
    }
    return n;
}

static bool skipped(Entity e) {
    for (uint32_t i = 0; i < C.npending; i++)
        if (C.pending_skip[i] == e) return true;
    return false;
}

// A table made or refreshed from the world: the actors not there yet are added (never past the cap: counted)
static void refresh_devices(World* w) {
    if (!C.cap[NCOOP_DEVICE]) return;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!(a->mask & COMP_BIT(COMP_DEVICE)) || !a->count) continue;
        const Entity* ents = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            bool have = false;
            for (uint32_t k = 0; k < C.ndev && !have; k++) have = C.dev[k].e == ents[i];
            if (have) continue;
            if (C.ndev >= C.cap[NCOOP_DEVICE]) {
                ST.cap_dropped++;
                continue;
            }
            DevObj* d = &C.dev[C.ndev];
            memset(d, 0, sizeof *d);
            d->e = ents[i], d->key = online_net_key(w, ents[i]), d->skip = skipped(ents[i]);
            interaction_device_net_write(w, ents[i], &d->start);
            d->last = d->start;
            if (d->key) C.ndev++;
        }
    }
}
static void refresh_vehicles(World* w) {
    if (!C.cap[NCOOP_VEHICLE]) return;
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        if (!(a->mask & COMP_BIT(COMP_VEHICLE)) || !a->count) continue;
        const Entity* ents = ecs_arch_entities(a);
        for (uint32_t i = 0; i < a->count; i++) {
            bool have = false;
            for (uint32_t k = 0; k < C.nveh && !have; k++) have = C.veh[k].e == ents[i];
            if (have) continue;
            if (C.nveh >= C.cap[NCOOP_VEHICLE]) {
                ST.cap_dropped++;
                continue;
            }
            VehObj* v = &C.veh[C.nveh];
            memset(v, 0, sizeof *v);
            v->e = ents[i], v->key = online_net_key(w, ents[i]), v->skip = skipped(ents[i]);
            if (v->key) {
                C.nveh++;
                if (C.server && !v->skip) online_set_replicates(w, v->e, true); // (its transform rides M_SNAP: the clients map it by name)
            }
        }
    }
}
static void refresh_plugins(World* w) {
    if (!C.cap[NCOOP_PLUGIN]) return;
    for (uint32_t pi = 0; pi < g_nprov; pi++) {
        if (g_prov[pi].comp < 0) g_prov[pi].comp = plugin_comp_find(g_prov[pi].component);
        if (g_prov[pi].comp < 0) continue;
        for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
            const EcsArchetype* a = &w->archetypes[ai];
            if (!a->count || !(a->mask & COMP_BIT(COMP_ATTACH))) continue;
            const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
            const Entity* ents = ecs_arch_entities(a);
            for (uint32_t i = 0; i < a->count; i++) {
                if (at[i].kind != ATTACH_PLUGIN_COMP || !ecs_alive(w, at[i].owner) || plugin_comp_type(w, ents[i]) != g_prov[pi].comp) continue;
                bool have = false;
                for (uint32_t k = 0; k < C.nplug && !have; k++) have = C.plug[k].actor == at[i].owner && C.plug[k].prov == pi;
                if (have) continue;
                if (C.nplug >= C.cap[NCOOP_PLUGIN]) {
                    ST.cap_dropped++;
                    continue;
                }
                PlugObj* o = &C.plug[C.nplug];
                memset(o, 0, sizeof *o);
                o->actor = at[i].owner, o->prov = (uint16_t)pi, o->key = online_net_key(w, at[i].owner), o->skip = skipped(at[i].owner);
                if (o->key) C.nplug++;
            }
        }
    }
}

// --- Marking ------------------------------------------------------------------------------------------------------------
static void mark_all(int kind, uint32_t idx) { // an object changed: every client needs it
    if (idx >= C.cap[kind]) {
        ST.cap_dropped++;
        return;
    }
    for (int p = 0; p < C.max_peers; p++)
        if (C.peer[p].used) bit_set(C.peer[p].dirty[kind], idx);
}
static void mark_peer(Peer* p, int kind, uint32_t idx) {
    if (idx < C.cap[kind] && !bit_get(p->dirty[kind], idx)) bit_set(p->dirty[kind], idx), p->backlog++;
}

// --- Begin / end ----------------------------------------------------------------------------------------------------------
static bool remote_interact(World* w, Entity interactor, Entity target) {
    (void)interactor;
    const uint32_t key = online_net_key(w, target);
    return key && net_coop_request(w, NCOOP_REQ_INTERACT, &key, (int)sizeof key);
}
static bool remote_vehicle(World* w, int what, const void* args, int len) { return net_coop_request(w, (NetCoopReq)what, args, len); }

bool net_coop_begin(World* w, bool server, int max_peers) {
    settings_ensure();
    if (C.active) net_coop_end(w);
    if (S_next_set) S = S_next, S_next_set = false;
    S_in_session = true;
    memset(&C, 0, sizeof C);
    memset(&ST, 0, sizeof ST);
    if (max_peers < 1) max_peers = 1;
    if (max_peers > NET_MAX_PEERS) max_peers = NET_MAX_PEERS;
    C.w = w, C.server = server, C.max_peers = server ? max_peers : 1;
    C.tick_hz = online_settings()->tick_rate > 0 ? online_settings()->tick_rate : 30;
    size_t total;
    reserve_sizes(&total, C.cap, server ? C.max_peers : 0);
    if (!re_vm_reserve(&C.mem, total) || !re_vm_ensure(&C.mem, total)) {
        re_vm_release(&C.mem);
        memset(&C, 0, sizeof C);
        return false;
    }
    uint8_t* at = C.mem.base;
    C.dev = carve(&at, sizeof(DevObj) * C.cap[NCOOP_DEVICE]), C.veh = carve(&at, sizeof(VehObj) * C.cap[NCOOP_VEHICLE]);
    C.loose = carve(&at, sizeof(LooseObj) * C.cap[NCOOP_LOOSE]), C.plug = carve(&at, sizeof(PlugObj) * C.cap[NCOOP_PLUGIN]);
    if (server)
        for (int p = 0; p < C.max_peers; p++) {
            for (int k = 0; k < NCOOP_KIND_COUNT; k++)
                C.peer[p].dirty[k] = carve(&at, ((C.cap[k] + 31u) >> 5) * 4u), C.peer[p].sent_tick[k] = carve(&at, sizeof(uint16_t) * C.cap[k]);
            C.peer[p].ring = carve(&at, sizeof(Inflight) * NCOOP_INFLIGHT);
        }
    if (kind_on(NCOOP_GROUND) && !ground_field_net_reserve(S.max_tiles)) ST.cap_dropped++;
    C.keys_built = online_net_keys_build(w, &C.key_dups);
    C.active = true;
    ST.active = true, ST.server = server;
    for (uint32_t i = 0; i < g_nprov; i++) g_prov[i].comp = plugin_comp_find(g_prov[i].component);
    if (server) {
        refresh_devices(w), refresh_vehicles(w), refresh_plugins(w);
        C.last_house = re_time_seconds();
    } else {
        // a client: its field back to the baseline before the server's bands, its own writes refused, its actions asked of
        // the server, its vehicles proxies (no simulation)
        if (kind_on(NCOOP_GROUND)) ground_field_net_reset(), ground_field_net_client(true);
        if (kind_on(NCOOP_DEVICE)) interaction_set_remote(remote_interact);
        if (kind_on(NCOOP_VEHICLE)) {
            vehicle_set_remote(remote_vehicle);
            for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
                const EcsArchetype* a = &w->archetypes[ai];
                if (!(a->mask & COMP_BIT(COMP_VEHICLE)) || !a->count) continue;
                for (uint32_t i = 0; i < a->count; i++) vehicle_set_proxy(w, ecs_arch_entities(a)[i], true);
            }
        }
        { // the server may send now (before this, an M_COOP that passed the welcome would have been dropped and never sent again)
            uint8_t b[2] = { ONLINE_MSG_COOP_REQ, (uint8_t)NCOOP_REQ_READY };
            online_net_send_server(NET_RELIABLE, b, 2);
        }
    }
    return true;
}

void net_coop_end(World* w) {
    S_in_session = false;
    if (S_next_set) S = S_next, S_next_set = false; // (what was set during the session: from the next one on)
    if (!C.active && !C.mem.base) return;
    if (C.active && !C.server) {
        if (kind_on(NCOOP_GROUND)) ground_field_net_client(false);
        interaction_set_remote(NULL);
        vehicle_set_remote(NULL);
        if (w)
            for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
                const EcsArchetype* a = &w->archetypes[ai];
                if (!(a->mask & COMP_BIT(COMP_VEHICLE)) || !a->count) continue;
                for (uint32_t i = 0; i < a->count; i++) vehicle_set_proxy(w, ecs_arch_entities(a)[i], false);
            }
    }
    online_net_keys_free();
    re_vm_release(&C.mem);
    memset(&C, 0, sizeof C);
    memset(&ST, 0, sizeof ST);
}
void net_coop_shutdown(void) {
    net_coop_end(NULL);
    memset(g_prov, 0, sizeof g_prov);
    g_nprov = 0;
}

void net_coop_set_actor(World* w, Entity e, bool replicate) {
    (void)w;
    if (!e) return;
    bool found = false;
    for (uint32_t i = 0; i < C.ndev; i++)
        if (C.dev[i].e == e) C.dev[i].skip = !replicate, found = true;
    for (uint32_t i = 0; i < C.nveh; i++)
        if (C.veh[i].e == e) C.veh[i].skip = !replicate, found = true;
    for (uint32_t i = 0; i < C.nplug; i++)
        if (C.plug[i].actor == e) C.plug[i].skip = !replicate, found = true;
    // kept for the actors the tables pick up later (until net_coop_end): the excluded ones
    for (uint32_t i = 0; i < C.npending; i++)
        if (C.pending_skip[i] == e) {
            if (replicate) C.pending_skip[i] = C.pending_skip[--C.npending];
            return;
        }
    if (!replicate && C.npending < 64u) C.pending_skip[C.npending++] = e;
    (void)found;
}

// --- The remote driver (the server) ---
static int veh_index(Entity e) {
    for (uint32_t i = 0; i < C.nveh; i++)
        if (C.veh[i].e == e) return (int)i;
    return -1;
}
// The remote driver's pawn on the server: hidden while it drives (as a local driver's is: vehicle_play.inc), shown again after
static void set_pawn_hidden(World* w, int player, bool hide) {
    const Entity pawn = player >= 0 ? online_player_pawn(w, player) : ENTITY_NONE;
    CTransform* pt = pawn && ecs_alive(w, pawn) ? ecs_get(w, pawn, COMP_TRANSFORM) : NULL;
    if (!pt) return;
    if (hide) pt->flags |= TRANSFORM_HIDDEN_GAME;
    else pt->flags &= ~TRANSFORM_HIDDEN_GAME;
    ecs_touch(w, pawn);
}
// The driver left (or let go, or the connection dropped): the vehicle is left with the brake and handbrake on
static void veh_release(World* w, uint32_t i) {
    VehObj* v = &C.veh[i];
    VehControls c;
    memset(&c, 0, sizeof c);
    c.brake = 1.0f, c.handbrake = 1.0f;
    if (w && ecs_alive(w, v->e)) vehicle_set_controls(w, v->e, &c);
    if (w && v->rdriver) set_pawn_hidden(w, (int)v->rdriver - 1, false); // (its pawn is seen again)
    v->rdriver = 0, v->rpeer = 0;
    mark_all(NCOOP_VEHICLE, i);
}
static void release_peer_vehicles(World* w, int peer, uint32_t except) {
    for (uint32_t i = 0; i < C.nveh; i++)
        if (C.veh[i].rdriver && C.veh[i].rpeer == (uint8_t)peer && i != except) veh_release(w, i);
}

// --- The server: peers, changes, resends, the selection -----------------------------------------------------------------------
// The peer's tables clean, then everything not at the level's state marked for it. ready false: the join (nothing is sent until
// the client says its tables are made); true: that message (the marks again, as many times as it comes: a repeated welcome)
static void join_marks(World* w, int peer, bool ready) {
    if (!C.active || !C.server || peer < 0 || peer >= C.max_peers) return;
    Peer* p = &C.peer[peer];
    if (!ready) release_peer_vehicles(w, peer, 0xFFFFFFFFu); // (a slot used before: no vehicle is still driven from it)
    // (a slot used before: its tables clean)
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) {
        memset(p->dirty[k], 0, ((C.cap[k] + 31u) >> 5) * 4u);
        for (uint32_t i = 0; i < C.cap[k]; i++) p->sent_tick[k][i] = (uint16_t)(C.tick - 0x8000u); // (the first send is never held by the rate)
    }
    p->ring_n = 0, p->backlog = 0, p->budget = 0.0f, p->used = true, p->ready = ready;
    memset(p->cursor, 0, sizeof p->cursor);
    // everything not at the level's state
    if (kind_on(NCOOP_GROUND)) {
        uint32_t cursor = 0, ids[256], n;
        while ((n = ground_field_net_list_changed(&cursor, ids, 256u)) > 0)
            for (uint32_t i = 0; i < n; i++) mark_peer(p, NCOOP_GROUND, ids[i]);
    }
    for (uint32_t i = 0; i < C.ndev; i++) {
        DeviceNetState now;
        if (!C.dev[i].skip && interaction_device_net_write(w, C.dev[i].e, &now) && memcmp(&now, &C.dev[i].start, sizeof now) != 0) mark_peer(p, NCOOP_DEVICE, i);
    }
    for (uint32_t i = 0; i < C.nveh; i++)
        if (!C.veh[i].skip) mark_peer(p, NCOOP_VEHICLE, i);
    for (uint32_t i = 0; i < C.nloose; i++)
        if (C.loose[i].live) mark_peer(p, NCOOP_LOOSE, i);
    for (uint32_t i = 0; i < C.nplug; i++)
        if (!C.plug[i].skip) mark_peer(p, NCOOP_PLUGIN, i);
}
void net_coop_peer_join(World* w, int peer) { join_marks(w, peer, false); }

void net_coop_peer_leave(World* w, int peer) {
    if (!C.active || !C.server || peer < 0 || peer >= C.max_peers) return;
    Peer* p = &C.peer[peer];
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) memset(p->dirty[k], 0, ((C.cap[k] + 31u) >> 5) * 4u);
    p->used = false, p->ready = false, p->ring_n = 0, p->backlog = 0, p->budget = 0.0f;
    release_peer_vehicles(w, peer, 0xFFFFFFFFu); // (a vehicle it drove is left with no driver, braking)
}

static void collect_changes(World* w, double now) {
    // ground: the bands the cells' writes dirtied since the last tick (all of them: the budget is the sending's)
    if (C.cap[NCOOP_GROUND]) {
        uint32_t ids[256], n;
        while ((n = ground_field_net_take_dirty(ids, 256u)) > 0)
            for (uint32_t i = 0; i < n; i++) mark_all(NCOOP_GROUND, ids[i]);
    }
    if (now - C.last_house >= NC_HOUSE_S) { // (actors made since: tables extended)
        C.last_house = now;
        refresh_devices(w), refresh_vehicles(w), refresh_plugins(w);
    }
    for (uint32_t i = 0; i < C.ndev; i++) {
        DevObj* d = &C.dev[i];
        DeviceNetState s;
        if (d->skip || !interaction_device_net_write(w, d->e, &s)) continue;
        if (memcmp(&s, &d->last, sizeof s) != 0) d->last = s, mark_all(NCOOP_DEVICE, i);
    }
    for (uint32_t i = 0; i < C.nveh; i++) {
        VehObj* v = &C.veh[i];
        VehNetState s;
        if (v->skip || !vehicle_net_write(w, v->e, &s)) continue;
        if (v->rdriver) s.driver = v->rdriver; // (a client drives it: the player index + 1, as the host's own would be)
        if (memcmp(&s, &v->last, sizeof s) != 0) v->last = s, mark_all(NCOOP_VEHICLE, i);
    }
    if (C.cap[NCOOP_LOOSE]) { // the parts taken off: a record each while it lies there; put back: a retiring one
        for (uint32_t i = 0; i < C.nloose; i++) C.loose[i].live = C.loose[i].live ? 2u : 0u; // (2: not seen yet this tick)
        for (uint32_t vi = 0; vi < C.nveh; vi++) {
            if (C.veh[vi].skip) continue;
            const uint32_t np = C.veh[vi].last.nparts;
            for (uint32_t pi = 0; pi < np; pi++) {
                VehPartState ps;
                if (!(C.veh[vi].last.part_flags[pi] & VEH_NET_OFF) || !vehicle_part_state(w, C.veh[vi].e, (int)pi, &ps) || !ps.off || !ps.loose) continue;
                uint32_t li = 0;
                while (li < C.nloose && !(C.loose[li].veh == C.veh[vi].e && C.loose[li].part == (int32_t)pi)) li++;
                const bool fresh = li == C.nloose;
                if (fresh) {
                    if (C.nloose >= C.cap[NCOOP_LOOSE]) {
                        ST.cap_dropped++;
                        continue;
                    }
                    C.nloose++;
                    memset(&C.loose[li], 0, sizeof C.loose[li]);
                    C.loose[li].veh = C.veh[vi].e, C.loose[li].veh_key = C.veh[vi].key, C.loose[li].part = (int32_t)pi;
                }
                const bool changed = fresh || C.loose[li].live == 0u || C.loose[li].loose != ps.loose;
                C.loose[li].loose = ps.loose, C.loose[li].key = online_net_replicate(w, ps.loose), C.loose[li].live = 1u; // (its transform rides M_SNAP under that key)
                if (changed) mark_all(NCOOP_LOOSE, li);
            }
        }
        for (uint32_t i = 0; i < C.nloose; i++)
            if (C.loose[i].live == 2u) {
                C.loose[i].live = 0u, mark_all(NCOOP_LOOSE, i); // (put back: the retirement is sent)
                online_net_unreplicate(w, C.loose[i].loose);    // (and its M_SNAP rep goes: the table's slot back)
            }
    }
    uint8_t blob[NCOOP_BLOB_MAX];
    for (uint32_t i = 0; i < C.nplug; i++) {
        PlugObj* o = &C.plug[i];
        const Prov* pv = &g_prov[o->prov];
        if (o->skip) continue;
        const uint32_t n = pv->write(o->actor, blob, pv->bytes_max < NCOOP_BLOB_MAX ? pv->bytes_max : NCOOP_BLOB_MAX, pv->user);
        if (n > NCOOP_BLOB_MAX) continue;
        if (n != o->len || memcmp(blob, o->blob, n) != 0) memcpy(o->blob, blob, n), o->len = (uint8_t)n, mark_all(NCOOP_PLUGIN, i);
    }
}

// the lost ones: a send not confirmed within max(resend_min, rtt + 2 x jitter) is marked dirty again (its object's state
// by then is what goes, not the old one), unless a later send of it exists
static void resend_timeouts(NetHost* h, double now_s) {
    (void)now_s;
    for (int pi = 0; pi < C.max_peers; pi++) {
        Peer* p = &C.peer[pi];
        if (!p->used) continue;
        const NetStats ns = h ? net_stats(h, pi) : (NetStats){ 0 };
        const float limit_s = fmaxf(S.resend_min_s, (ns.rtt_ms + 2.0f * ns.jitter_ms) * 0.001f);
        const uint16_t limit_ticks = (uint16_t)ceilf(limit_s * (float)C.tick_hz);
        uint32_t keep = 0;
        for (uint32_t e = 0; e < p->ring_n; e++) {
            Inflight* f = &p->ring[e];
            if ((uint16_t)((uint16_t)C.tick - f->tick) < limit_ticks) {
                if (keep != e) p->ring[keep] = *f;
                keep++;
                continue;
            }
            ST.lost_tokens++;
            for (uint32_t r = 0; r < f->n; r++) {
                const int k = (int)REF_KIND(f->refs[r]);
                const uint32_t idx = REF_IDX(f->refs[r]);
                if (k < NCOOP_KIND_COUNT && idx < C.cap[k] && p->sent_tick[k][idx] == f->tick) mark_peer(p, k, idx), ST.resent++;
            }
        }
        p->ring_n = keep;
    }
}

void net_coop_on_acked(int peer, const uint32_t* tok, int n) {
    if (!C.active || !C.server || peer < 0 || peer >= C.max_peers || !tok) return;
    Peer* p = &C.peer[peer];
    for (int i = 0; i < n; i++)
        for (uint32_t e = 0; e < p->ring_n; e++)
            if (p->ring[e].token == tok[i]) {
                p->ring[e] = p->ring[--p->ring_n]; // (order is only the oldest-first of the timeouts: the ring is small)
                break;
            }
}

// A rough size of an object's record on the wire (its header included): what the budget counts before it is built.
// Ground: the actual band's, measured (the writer is cheap: one XOR pass)
static uint32_t est_size(int kind, uint32_t idx) {
    switch (kind) {
    case NCOOP_GROUND: {
        uint8_t tmp[NCOOP_BAND_MAX];
        const uint32_t n = ground_field_net_write(idx, tmp, sizeof tmp);
        return n ? NCOOP_REC_HEAD + n : 0u;
    }
    case NCOOP_DEVICE: return NCOOP_REC_HEAD + 4u + 1u + (uint32_t)sizeof(DeviceNetState);
    case NCOOP_VEHICLE: return NCOOP_REC_HEAD + 4u + 8u + (uint32_t)sizeof(VehNetState);
    case NCOOP_LOOSE: return NCOOP_REC_HEAD + 4u + 4u + 4u + 1u;
    default: return NCOOP_REC_HEAD + 4u + 1u + NCOOP_BLOB_MAX;
    }
}
static float kind_rate(int kind, uint32_t idx) {
    if (kind == NCOOP_PLUGIN && idx < C.nplug && g_prov[C.plug[idx].prov].rate_hz > 0.0f) return g_prov[C.plug[idx].prov].rate_hz;
    return S.kind[kind].rate_hz;
}

// One message's worth for a peer: its dirty objects by priority (kind), then fairly around (a cursor: the one not sent
// the longest comes first), each past its rate's wait, within the budget left and the message's size. The refs into out
// (up to NCOOP_REFS_PER_MSG), their bytes in *bytes; the count. Nothing is changed here: commit_batch does it
static uint32_t select_batch(Peer* p, uint32_t* out, uint32_t* bytes, float budget_left) {
    int order[NCOOP_KIND_COUNT];
    kinds_by_priority(&S, order);
    uint32_t n = 0, used = NCOOP_MSG_HEAD;
    const uint16_t now = (uint16_t)C.tick;
    bool stop = false;
    for (int oi = 0; oi < NCOOP_KIND_COUNT && !stop && n < NCOOP_REFS_PER_MSG; oi++) {
        const int k = order[oi];
        if (!C.cap[k]) continue;
        uint32_t i = bit_next(p->dirty[k], C.cap[k], p->cursor[k]), first = i;
        for (uint32_t steps = 0; i != 0xFFFFFFFFu && n < NCOOP_REFS_PER_MSG && steps < C.cap[k]; steps++) {
            bool cleared = false;
            if (rate_ok(now, p->sent_tick[k][i], kind_rate(k, i), C.tick_hz)) {
                const uint32_t sz = est_size(k, i);
                if (sz == 0u) bit_clr(p->dirty[k], i), p->backlog = p->backlog ? p->backlog - 1u : 0u, cleared = true; // (a band gone: nothing to send)
                else if (used + sz <= NET_MAX_MESSAGE && (float)(used + sz - NCOOP_MSG_HEAD) <= budget_left) out[n++] = REF(k, i), used += sz;
                else {
                    stop = true; // (the message is full, or the budget is: the lower kinds wait)
                    break;
                }
            }
            const uint32_t nxt = bit_next(p->dirty[k], C.cap[k], i + 1u);
            if (nxt == 0xFFFFFFFFu) break;
            if (cleared && i == first) first = nxt;
            else if (nxt == first) break; // (once around)
            i = nxt;
        }
    }
    *bytes = used;
    return n;
}
// The batch went out as message token `tok` (0: it could not be queued: nothing changes): the refs' dirty bits cleared, their
// send tick kept (the timeouts' key), the entry in flight, the budget paid
static void commit_batch(Peer* p, const uint32_t* refs, uint32_t n, uint32_t tok, uint32_t bytes) {
    if (!tok || !n) return;
    if (p->ring_n >= NCOOP_INFLIGHT) { // (the oldest given up: its objects go again when they change or its timeout would have)
        memmove(&p->ring[0], &p->ring[1], sizeof p->ring[0] * (NCOOP_INFLIGHT - 1u));
        p->ring_n = NCOOP_INFLIGHT - 1u;
        ST.lost_tokens++;
    }
    Inflight* f = &p->ring[p->ring_n++];
    f->token = tok, f->tick = (uint16_t)C.tick, f->n = (uint8_t)n;
    for (uint32_t i = 0; i < n; i++) {
        const int k = (int)REF_KIND(refs[i]);
        const uint32_t idx = REF_IDX(refs[i]);
        f->refs[i] = refs[i];
        if (bit_get(p->dirty[k], idx)) bit_clr(p->dirty[k], idx), p->backlog = p->backlog ? p->backlog - 1u : 0u;
        p->sent_tick[k][idx] = (uint16_t)C.tick, p->cursor[k] = idx + 1u;
        C.win_records[k]++;
    }
    p->budget -= (float)bytes;
}

// One object's record into the message: [kind u8][len u16][payload]; false: nothing to send for it now (the object is gone,
// or excluded): the caller clears its dirty bit
static bool write_record(World* w, NetWriter* m, uint32_t ref) {
    const int k = (int)REF_KIND(ref);
    const uint32_t idx = REF_IDX(ref);
    uint8_t pay[NET_MAX_MESSAGE];
    NetWriter pw = { pay, 0, (int)sizeof pay, false };
    switch (k) {
    case NCOOP_GROUND: {
        const uint32_t n = ground_field_net_write(idx, pay, sizeof pay);
        if (!n) return false;
        pw.len = (int)n;
        break;
    }
    case NCOOP_DEVICE: {
        DeviceNetState s;
        if (idx >= C.ndev || C.dev[idx].skip || !ecs_alive(w, C.dev[idx].e) || !interaction_device_net_write(w, C.dev[idx].e, &s)) return false;
        nw_u32(&pw, C.dev[idx].key), nw_bytes(&pw, &s, (int)sizeof s);
        break;
    }
    case NCOOP_VEHICLE: {
        VehNetState s;
        if (idx >= C.nveh || C.veh[idx].skip || !ecs_alive(w, C.veh[idx].e) || !vehicle_net_write(w, C.veh[idx].e, &s)) return false;
        if (C.veh[idx].rdriver) s.driver = C.veh[idx].rdriver;
        nw_u32(&pw, C.veh[idx].key), nw_bytes(&pw, &s, (int)sizeof s);
        break;
    }
    case NCOOP_LOOSE: {
        if (idx >= C.nloose || !C.loose[idx].key) return false;
        const LooseObj* o = &C.loose[idx];
        nw_u32(&pw, o->key), nw_u32(&pw, o->veh_key), nw_u32(&pw, (uint32_t)o->part), nw_u8(&pw, o->live == 1u ? 1u : 0u);
        break;
    }
    default: {
        if (idx >= C.nplug || C.plug[idx].skip) return false;
        const PlugObj* o = &C.plug[idx];
        nw_u32(&pw, o->key), nw_u8(&pw, (uint8_t)o->prov), nw_bytes(&pw, o->blob, o->len);
        break;
    }
    }
    if (pw.overflow || m->len + (int)NCOOP_REC_HEAD + pw.len > m->cap) return false;
    nw_u8(m, (uint8_t)k), nw_u16(m, (uint16_t)pw.len), nw_bytes(m, pay, pw.len);
    return !m->overflow;
}

// The batch's records (each object's whole current state) in one M_COOP message queued with net_send_tracked; its token
// (0: nothing sent). An object with nothing to send is cleared from the peer's dirty bits here (nothing carried it);
// the objects that did go are the caller's commit_batch. refs is compacted to the ones sent (*n_out)
static uint32_t send_batch(World* w, NetHost* h, int peer, uint32_t* refs, uint32_t n, uint32_t* n_out) {
    uint8_t buf[NET_MAX_MESSAGE];
    NetWriter m = { buf, 0, (int)sizeof buf, false };
    Peer* p = &C.peer[peer];
    nw_u8(&m, ONLINE_MSG_COOP), nw_u8(&m, 0);
    uint32_t sent = 0;
    uint32_t kind_bytes[NCOOP_KIND_COUNT] = { 0 };
    for (uint32_t i = 0; i < n; i++) {
        const int at = m.len;
        if (write_record(w, &m, refs[i])) {
            kind_bytes[REF_KIND(refs[i])] += (uint32_t)(m.len - at);
            refs[sent++] = refs[i];
        } else {
            m.len = at, m.overflow = false;
            const int k = (int)REF_KIND(refs[i]);
            const uint32_t idx = REF_IDX(refs[i]);
            if (bit_get(p->dirty[k], idx)) bit_clr(p->dirty[k], idx), p->backlog = p->backlog ? p->backlog - 1u : 0u;
        }
    }
    *n_out = sent;
    if (!sent) return 0u;
    buf[1] = (uint8_t)sent;
    const uint32_t tok = net_send_tracked(h, peer, NET_UNRELIABLE, buf, m.len);
    if (tok) {
        for (int k = 0; k < NCOOP_KIND_COUNT; k++) C.win_bytes_kind[k] += kind_bytes[k];
        C.win_peer_bytes[peer] += (uint32_t)m.len;
    }
    return tok;
}

// The last second's numbers (both sides)
static void roll_window(double now) {
    if (now - C.win_start < 1.0) return;
    C.win_start = now;
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) {
        ST.sent_records[k] = C.win_records[k], ST.bytes_s[k] = C.win_bytes_kind[k];
        C.win_records[k] = C.win_bytes_kind[k] = 0;
        ST.dirty[k] = 0;
        if (C.server)
            for (int pi = 0; pi < C.max_peers; pi++)
                if (C.peer[pi].used) ST.dirty[k] += bits_count(C.peer[pi].dirty[k], C.cap[k]);
    }
    for (int pi = 0; pi < C.max_peers && C.server; pi++) { // (the steady state: a peer in its join backlog has the catch-up rate)
        if (C.peer[pi].used && !C.peer[pi].backlog && C.win_peer_bytes[pi] > ST.peak_peer_bytes_s) ST.peak_peer_bytes_s = C.win_peer_bytes[pi];
        C.win_peer_bytes[pi] = 0;
    }
    if (C.server) ST.objects[NCOOP_DEVICE] = C.ndev, ST.objects[NCOOP_VEHICLE] = C.nveh, ST.objects[NCOOP_LOOSE] = C.nloose, ST.objects[NCOOP_PLUGIN] = C.nplug;
}

void net_coop_tick(World* w, NetHost* h, double now) {
    if (!C.active || !C.server) return;
    const double t0 = re_time_seconds();
    C.tick++;
    collect_changes(w, now);
    resend_timeouts(h, now);
    ST.backlog_peers = 0;
    for (int pi = 0; pi < C.max_peers; pi++) {
        Peer* p = &C.peer[pi];
        if (!p->used || !p->ready) continue; // (a client whose tables are not made yet would drop what it got)
        const float rate = (float)(p->backlog ? S.catchup_bytes_s : S.budget_bytes_s);
        p->budget = budget_refill(p->budget, rate, C.tick_hz);
        ST.backlog_peers += p->backlog != 0;
        uint32_t refs[NCOOP_REFS_PER_MSG], bytes;
        for (int guard = 0; guard < 16; guard++) { // (a catch-up tick may carry several messages)
            uint32_t n = select_batch(p, refs, &bytes, p->budget);
            if (!n) break;
            const uint32_t tok = send_batch(w, h, pi, refs, n, &n);
            if (!tok) break;
            commit_batch(p, refs, n, tok, bytes);
        }
    }
    roll_window(now);
    ST.tick_ms = (re_time_seconds() - t0) * 1000.0;
}

// --- The messages ------------------------------------------------------------------------------------------------------------
// A client: one M_COOP's records applied at once (between ground_field_update calls: online_pre_tick's poll). An unknown
// object or a record the codec rejects is counted (malformed), the rest of the message goes on
static void apply_record(World* w, int kind, const uint8_t* pl, uint32_t rl) {
    NetReader r = { pl, (int)rl, 0, false };
    bool ok = true;
    switch (kind) {
    case NCOOP_GROUND:
        ok = ground_field_net_apply(pl, rl);
        break;
    case NCOOP_DEVICE: {
        DeviceNetState s;
        const uint32_t key = nr_u32(&r);
        nr_bytes(&r, &s, (int)sizeof s);
        const Entity e = r.overflow ? ENTITY_NONE : online_net_entity(w, key);
        ok = e && interaction_device_net_apply(w, e, &s);
        break;
    }
    case NCOOP_VEHICLE: {
        VehNetState s;
        const uint32_t key = nr_u32(&r);
        nr_bytes(&r, &s, (int)sizeof s);
        const Entity e = r.overflow || r.at != (int)rl ? ENTITY_NONE : online_net_entity(w, key);
        ok = e != ENTITY_NONE;
        if (ok) vehicle_net_apply(w, e, &s);
        break;
    }
    case NCOOP_LOOSE: {
        const uint32_t key = nr_u32(&r), veh_key = nr_u32(&r);
        const int32_t part = (int32_t)nr_u32(&r);
        const bool live = nr_u8(&r) != 0;
        const Entity ve = r.overflow ? ENTITY_NONE : online_net_entity(w, veh_key);
        VehPartState ps;
        ok = ve && vehicle_part_state(w, ve, part, &ps);
        if (!ok) break;
        if (live) {
            Entity le = ps.off ? ps.loose : vehicle_part_detach(w, ve, part); // (made here: the physics' copy, then the server's states move it)
            if (le) online_net_bind(w, le, key);
        } else if (ps.off) vehicle_part_attach(w, ve, part, ps.loose, ps.health);
        break;
    }
    default: {
        const uint32_t key = nr_u32(&r);
        const uint32_t pi = nr_u8(&r);
        const uint32_t n = r.overflow ? 0u : rl - (uint32_t)r.at;
        const Entity e = online_net_entity(w, key);
        ok = !r.overflow && pi < g_nprov && e && n <= NCOOP_BLOB_MAX;
        if (ok) g_prov[pi].read(e, pl + r.at, n, g_prov[pi].user);
        break;
    }
    }
    if (ok) ST.objects[kind]++;
    else ST.malformed++;
}

static bool client_receive(World* w, const uint8_t* data, int len) {
    NetReader rd = { data, len, 0, false };
    const uint32_t n = nr_u8(&rd);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t kind = nr_u8(&rd), rl = nr_u16(&rd);
        if (rd.overflow || rd.at + (int)rl > len || kind >= NCOOP_KIND_COUNT) {
            ST.malformed++;
            return false;
        }
        if (kind_on((int)kind)) {
            apply_record(w, (int)kind, data + rd.at, rl);
            C.win_records[kind]++;
        }
        C.win_bytes_kind[kind] += NCOOP_REC_HEAD + rl;
        rd.at += (int)rl;
    }
    return true;
}

static bool near_cm(World* w, Entity a, Entity b, float cm) {
    const CTransform *ta = a ? ecs_get(w, a, COMP_TRANSFORM) : NULL, *tb = b ? ecs_get(w, b, COMP_TRANSFORM) : NULL;
    if (!ta || !tb) return false;
    const float dx = ta->location[0] - tb->location[0], dy = ta->location[1] - tb->location[1], dz = ta->location[2] - tb->location[2];
    return dx * dx + dy * dy + dz * dz <= cm * cm;
}
static float unq8(NetReader* r) { return fminf(fmaxf((float)(int8_t)nr_u8(r) / 127.0f, -1.0f), 1.0f); }

// The server: a client's request, checked (its pawn within reach, its seat) and applied; the effect comes back as state
static bool server_request(World* w, int peer, NetReader* rd) {
    const int pl = online_peer_player(peer);
    const Entity pawn = pl >= 0 ? online_player_pawn(w, pl) : ENTITY_NONE;
    const uint32_t req = nr_u8(rd);
    if (rd->overflow || pl < 0) return false;
    switch (req) {
    case NCOOP_REQ_INTERACT: {
        const Entity e = online_net_entity(w, nr_u32(rd));
        if (rd->overflow || !pawn || !e || !near_cm(w, pawn, e, 1500.0f)) return false; // (the requester's pawn within reach)
        return interaction_interact(w, pawn, e);
    }
    case NCOOP_REQ_VEH_ENTER: {
        const Entity e = online_net_entity(w, nr_u32(rd));
        const int vi = e ? veh_index(e) : -1;
        VehNetState now;
        if (rd->overflow || vi < 0 || C.veh[vi].skip || !pawn || !near_cm(w, pawn, e, 1200.0f) || !vehicle_net_write(w, e, &now)) return false;
        if ((C.veh[vi].rdriver && C.veh[vi].rpeer != (uint8_t)peer) || now.driver) return false; // (the seat is taken)
        release_peer_vehicles(w, peer, (uint32_t)vi); // (one at a time)
        C.veh[vi].rdriver = (uint8_t)(pl + 1), C.veh[vi].rpeer = (uint8_t)peer;
        set_pawn_hidden(w, pl, true);
        vehicle_set_engine(w, e, true);
        mark_all(NCOOP_VEHICLE, (uint32_t)vi);
        return true;
    }
    case NCOOP_REQ_READY:
        join_marks(w, peer, true); // (the client's tables are made: the state it lacks goes now, within the catch-up budget)
        return true;
    case NCOOP_REQ_VEH_EXIT: {
        bool any = false;
        for (uint32_t i = 0; i < C.nveh; i++)
            if (C.veh[i].rdriver && C.veh[i].rpeer == (uint8_t)peer) veh_release(w, i), any = true;
        return any;
    }
    case NCOOP_REQ_CONTROLS: {
        int vi = -1;
        for (uint32_t i = 0; i < C.nveh && vi < 0; i++)
            if (C.veh[i].rdriver && C.veh[i].rpeer == (uint8_t)peer) vi = (int)i;
        if (vi < 0) return false; // (not the driver of anything)
        VehControls vc;
        float* f = &vc.throttle;
        for (int i = 0; i < 8; i++) f[i] = unq8(rd);
        vc.throttle = fmaxf(vc.throttle, 0.0f), vc.brake = fmaxf(vc.brake, 0.0f), vc.handbrake = fmaxf(vc.handbrake, 0.0f);
        const int8_t gear = (int8_t)nr_u8(rd);
        const uint8_t eng = nr_u8(rd), manual = nr_u8(rd), clutch = nr_u8(rd);
        if (rd->overflow) return false;
        const Entity e = C.veh[vi].e;
        vehicle_set_controls(w, e, &vc);
        vehicle_set_engine(w, e, eng != 0);
        vehicle_set_manual(w, e, manual != 0);
        if (manual) vehicle_shift(w, e, gear);
        vehicle_set_clutch(w, e, clutch == 255u ? -1.0f : (float)clutch / 254.0f);
        return true;
    }
    case NCOOP_REQ_VEH_PART: {
        const Entity e = online_net_entity(w, nr_u32(rd));
        const int part = nr_u8(rd);
        const float target = (float)nr_u8(rd) / 255.0f;
        VehPartState ps;
        if (rd->overflow || !e || veh_index(e) < 0 || !pawn || !near_cm(w, pawn, e, 1500.0f) || !vehicle_part_state(w, e, part, &ps) || !ps.name) return false;
        vehicle_part_target(w, e, ps.name, target);
        return true;
    }
    case NCOOP_REQ_VEH_HITCH: {
        const Entity towed = online_net_entity(w, nr_u32(rd));
        const uint32_t tower_key = nr_u32(rd);
        const int lift = (int16_t)nr_u16(rd), pto = (int8_t)nr_u8(rd);
        if (rd->overflow || !towed || veh_index(towed) < 0 || !pawn || !near_cm(w, pawn, towed, 2000.0f)) return false;
        if (tower_key == NCOOP_HITCH_KEEP) {
            if (lift >= 0) vehicle_set_hitch_lift(w, towed, (float)lift / 255.0f);
            if (pto >= 0) vehicle_set_pto(w, towed, pto != 0);
            return true;
        }
        if (!tower_key) return vehicle_uncouple(w, towed), true;
        const Entity tower = online_net_entity(w, tower_key);
        return tower && veh_index(tower) >= 0 && vehicle_couple(w, towed, tower, false);
    }
    default: return false;
    }
}

bool net_coop_receive(World* w, int peer, const uint8_t* data, int len, bool request) {
    if (!C.active || !data || len < 1) return false;
    const double t0 = re_time_seconds();
    bool ok;
    if (request) {
        if (!C.server) return false;
        NetReader rd = { data, len, 0, false };
        ST.requests++;
        ok = server_request(w, peer, &rd);
        if (!ok) ST.requests_refused++;
    } else {
        if (C.server) return false;
        ok = client_receive(w, data, len);
    }
    roll_window(t0);
    ST.receive_ms = (re_time_seconds() - t0) * 1000.0;
    return ok;
}

// A client: a request to the server (the hooks interaction.c / vehicle_play.inc call). Entities become keys here. True: sent
// (or a controls frame held back for the rate): the local action is skipped; false: it stays local (no key, not a client)
bool net_coop_request(World* w, NetCoopReq req, const void* args, int len) {
    if (!C.active || C.server) return false;
    uint8_t b[64];
    NetWriter m = { b, 0, (int)sizeof b, false };
    NetChannel ch = NET_RELIABLE;
    nw_u8(&m, ONLINE_MSG_COOP_REQ), nw_u8(&m, (uint8_t)req);
    switch (req) {
    case NCOOP_REQ_INTERACT:
        if (!args || len != 4) return false;
        nw_bytes(&m, args, 4);
        break;
    case NCOOP_REQ_VEH_ENTER: {
        uint32_t e;
        if (!args || len != 4) return false;
        memcpy(&e, args, 4);
        const uint32_t key = online_net_key(w, e);
        if (!key) return false;
        nw_u32(&m, key);
        break;
    }
    case NCOOP_REQ_VEH_EXIT: break;
    case NCOOP_REQ_READY: break;
    case NCOOP_REQ_CONTROLS: {
        if (!args || len != (int)sizeof(NetCoopVehCtl)) return false;
        const NetCoopVehCtl* c = args;
        uint8_t q[12];
        for (int i = 0; i < 8; i++) q[i] = (uint8_t)(int8_t)lroundf(fminf(fmaxf(c->c[i], -1.0f), 1.0f) * 127.0f);
        q[8] = (uint8_t)c->gear, q[9] = c->engine_on, q[10] = c->manual, q[11] = c->clutch;
        const double now = re_time_seconds();
        if (now - C.ctl_at < 1.0 / (double)C.tick_hz) return true; // (at the network tick's rate; the last one holds on the server)
        C.ctl_at = now;
        memcpy(C.ctl_last, q, sizeof q);
        nw_bytes(&m, q, (int)sizeof q);
        ch = NET_SEQUENCED;
        break;
    }
    case NCOOP_REQ_VEH_PART: {
        if (!args || len != (int)sizeof(NetCoopVehPart)) return false;
        const NetCoopVehPart* p = args;
        const uint32_t key = online_net_key(w, p->vehicle);
        if (!key || p->part < 0 || p->part > 255) return false;
        nw_u32(&m, key), nw_u8(&m, (uint8_t)p->part), nw_u8(&m, (uint8_t)lroundf(fminf(fmaxf(p->target, 0.0f), 1.0f) * 255.0f));
        break;
    }
    case NCOOP_REQ_VEH_HITCH: {
        if (!args || len != (int)sizeof(NetCoopVehHitch)) return false;
        const NetCoopVehHitch* h = args;
        const uint32_t towed = online_net_key(w, h->towed);
        const uint32_t tower = h->tower == NCOOP_HITCH_KEEP ? NCOOP_HITCH_KEEP : h->tower ? online_net_key(w, h->tower) : 0u;
        if (!towed || (h->tower && h->tower != NCOOP_HITCH_KEEP && !tower)) return false;
        nw_u32(&m, towed), nw_u32(&m, tower), nw_u16(&m, (uint16_t)(int16_t)h->lift), nw_u8(&m, (uint8_t)(int8_t)h->pto);
        break;
    }
    default: return false;
    }
    if (m.overflow) return false;
    return online_net_send_server(ch, m.p, m.len);
}

// The join's layout hash: the Ground Field's (landscapes, sizes, baseline) and the level's devices and vehicles by their
// names (the keys they replicate under). 0: no co-op kind is on (nothing to compare). Order-independent (sums)
uint32_t net_coop_layout_hash(World* w) {
    settings_ensure();
    bool any = false;
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) any |= S.kind[k].on;
    if (!any || !w) return 0u;
    uint32_t v[5] = { kind_on(NCOOP_GROUND) ? ground_field_net_layout_hash() : 0u, 0, 0, 0, 0 };
    for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
        const EcsArchetype* a = &w->archetypes[ai];
        const bool dev = (a->mask & COMP_BIT(COMP_DEVICE)) != 0, veh = (a->mask & COMP_BIT(COMP_VEHICLE)) != 0;
        if (!(dev || veh) || !(a->mask & COMP_BIT(COMP_NAME)) || !a->count) continue;
        const CName* nm = ecs_arch_column(a, COMP_NAME);
        for (uint32_t i = 0; i < a->count; i++) {
            uint32_t h = 2166136261u;
            for (const char* t = nm[i].text; *t; t++) h ^= (uint8_t)*t, h *= 16777619u;
            if (dev) v[1] += h, v[2]++;
            if (veh) v[3] += h, v[4]++;
        }
    }
    return re_crc32(0, v, sizeof v) | 1u;
}

// --- Hashes (the test's: equal on every machine once the traffic stopped) -------------------------------------------------------
// Each kind's objects' CRCs summed (the order of the tables differs from machine to machine; the sum does not)
void net_coop_hash(World* w, uint32_t out[NCOOP_KIND_COUNT]) {
    memset(out, 0, sizeof(uint32_t) * NCOOP_KIND_COUNT);
    uint8_t rec[NCOOP_BAND_MAX];
    uint32_t cursor = 0, ids[256], n;
    while ((n = ground_field_net_list_changed(&cursor, ids, 256u)) > 0)
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t len = ground_field_net_write(ids[i], rec, sizeof rec);
            if (len) out[NCOOP_GROUND] += re_crc32(0, rec, len);
        }
    Entity ents[1024];
    uint32_t ne = scan_comp(w, COMP_DEVICE, ents, 1024u);
    for (uint32_t i = 0; i < ne && i < 1024u; i++) {
        DeviceNetState s;
        const uint32_t key = online_net_key(w, ents[i]);
        if (!key || !interaction_device_net_write(w, ents[i], &s)) continue;
        out[NCOOP_DEVICE] += re_crc32(re_crc32(0, &key, 4), &s, sizeof s);
    }
    ne = scan_comp(w, COMP_VEHICLE, ents, 1024u);
    for (uint32_t i = 0; i < ne && i < 1024u; i++) {
        VehNetState s;
        const uint32_t key = online_net_key(w, ents[i]);
        if (!key || !vehicle_net_write(w, ents[i], &s)) continue;
        s.driver = 0; // (who drives is the session's: the same on both, but not this hash's business)
        out[NCOOP_VEHICLE] += re_crc32(re_crc32(0, &key, 4), &s, sizeof s);
        const uint32_t np = vehicle_part_count(w, ents[i]);
        for (uint32_t pi = 0; pi < np; pi++) {
            VehPartState ps;
            if (!vehicle_part_state(w, ents[i], (int)pi, &ps) || !ps.off || !ps.loose) continue;
            const uint32_t lk[3] = { online_net_key(w, ps.loose), key, pi };
            out[NCOOP_LOOSE] += re_crc32(0, lk, sizeof lk);
        }
    }
    for (uint32_t pi = 0; pi < g_nprov; pi++) {
        int comp = g_prov[pi].comp >= 0 ? g_prov[pi].comp : plugin_comp_find(g_prov[pi].component);
        if (comp < 0) continue;
        for (uint32_t ai = 0; ai < w->archetype_count; ai++) {
            const EcsArchetype* a = &w->archetypes[ai];
            if (!a->count || !(a->mask & COMP_BIT(COMP_ATTACH))) continue;
            const CAttach* at = ecs_arch_column(a, COMP_ATTACH);
            const Entity* es = ecs_arch_entities(a);
            for (uint32_t i = 0; i < a->count; i++) {
                if (at[i].kind != ATTACH_PLUGIN_COMP || !ecs_alive(w, at[i].owner) || plugin_comp_type(w, es[i]) != comp) continue;
                uint8_t blob[NCOOP_BLOB_MAX];
                const uint32_t bl = g_prov[pi].write(at[i].owner, blob, g_prov[pi].bytes_max, g_prov[pi].user);
                const uint32_t key = online_net_key(w, at[i].owner);
                if (key && bl <= NCOOP_BLOB_MAX) out[NCOOP_PLUGIN] += re_crc32(re_crc32(0, &key, 4), blob, bl);
            }
        }
    }
}

// --- The selftest (pure logic: no world, no network) ------------------------------------------------------------------------
#define T_CHECK(cond, ...) \
    do { \
        if (!(cond)) { \
            printf("[net_coop] FAIL: "); \
            printf(__VA_ARGS__); \
            printf("\n"); \
            fails++; \
        } \
    } while (0)

static uint32_t t_rng(uint32_t* s) { return *s = *s * 1664525u + 1013904223u; }

int net_coop_selftest(void) {
    int fails = 0;
    // 1. the band codec: round trips over random and structured bands, raw fallback, malformed records
    static uint8_t base[BC_BYTES], cur[BC_BYTES], enc[BC_BYTES + 16], back[BC_BYTES];
    uint32_t rs = 12345u;
    for (uint32_t i = 0; i < BC_BYTES; i++) base[i] = (uint8_t)(t_rng(&rs) >> 24);
    for (int round = 0; round < 200; round++) {
        memcpy(cur, base, sizeof cur);
        const uint32_t kind = (uint32_t)round % 5u, edits = kind == 0 ? 0u : kind == 1 ? 1u : kind == 2 ? 8u : kind == 3 ? 100u : 1024u;
        for (uint32_t e = 0; e < edits; e++) cur[t_rng(&rs) % BC_BYTES] ^= (uint8_t)(1u + (t_rng(&rs) >> 24) % 255u);
        const uint32_t n = bc_encode_xor(cur, base, enc, sizeof enc);
        if (n == 0u) { // (not shorter than raw: the writer sends the raw cells)
            T_CHECK(edits >= 100u, "round %d: %u edits did not fit", round, edits);
            continue;
        }
        memcpy(back, base, sizeof back);
        T_CHECK(bc_apply_xor(enc, n, back) && memcmp(back, cur, sizeof back) == 0, "round %d: the XOR band did not come back (%u bytes)", round, n);
        if (edits == 0u) T_CHECK(n == 2u, "an unchanged band is %u bytes, wanted 2", n);
        if (edits == 1u) T_CHECK(n <= 8u, "one changed cell is %u bytes", n);
        // malformed: cut short, a run past the band, trailing bytes
        memcpy(back, base, sizeof back);
        T_CHECK(!bc_apply_xor(enc, n - 1u, back) || n <= 2u, "round %d: a cut record was taken", round);
        uint8_t bad[BC_BYTES + 16];
        memcpy(bad, enc, n), bad[n] = 7u;
        memcpy(back, base, sizeof back);
        T_CHECK(!bc_apply_xor(bad, n + 1u, back), "round %d: trailing bytes were taken", round);
    }
    {
        uint8_t run[4] = { 0xFF, 0x7F, 0, 0 }; // a zero run of 16383: past the band
        memcpy(back, base, sizeof back);
        T_CHECK(!bc_apply_xor(run, 2u, back), "a zero run past the band was taken");
        const uint8_t stuck[2] = { 0, 0 }; // no progress: zero, zero literals
        T_CHECK(!bc_apply_xor(stuck, 2u, back), "a token with no progress was taken");
    }
    // 2. bit sets and the scan around
    uint32_t bits[8] = { 0 };
    bit_set(bits, 3), bit_set(bits, 100), bit_set(bits, 255);
    T_CHECK(bit_next(bits, 256, 0) == 3u && bit_next(bits, 256, 4) == 100u && bit_next(bits, 256, 101) == 255u, "bit_next forward");
    T_CHECK(bit_next(bits, 256, 256) == 3u, "bit_next wraps from past the end");
    bit_clr(bits, 255);
    T_CHECK(bit_next(bits, 256, 101) == 3u, "bit_next wraps to the first");
    bit_clr(bits, 3), bit_clr(bits, 100);
    T_CHECK(bit_next(bits, 256, 0) == 0xFFFFFFFFu && bits_count(bits, 256) == 0u, "an empty set has no next");
    for (uint32_t i = 0; i < 256; i += 3) bit_set(bits, i);
    T_CHECK(bits_count(bits, 256) == 86u, "bits_count %u", bits_count(bits, 256));
    // 3. the rate: 10 Hz at a 30 Hz tick is every third tick; the 16-bit tick wraps
    T_CHECK(!rate_ok(10, 8, 10.0f, 30) && rate_ok(11, 8, 10.0f, 30) && rate_ok(12, 8, 10.0f, 30), "rate_ok 10 Hz / 30 Hz");
    T_CHECK(rate_ok(2, 65534, 10.0f, 30) && !rate_ok(0, 65534, 10.0f, 30), "rate_ok over the 16-bit wrap");
    T_CHECK(rate_ok(5, 4, 60.0f, 30), "a rate above the tick goes every tick");
    // 4. the budget: refilled per tick, a burst of a quarter second, 32 KB/s costs 1092 bytes a tick
    float b = 0.0f;
    for (int t = 0; t < 30; t++) b = budget_refill(b, 32768.0f, 30);
    T_CHECK(b > 8000.0f && b < 8400.0f, "the burst cap is %.0f", b);
    float spent = 0.0f;
    b = 0.0f;
    for (int t = 0; t < 300; t++) { // ten seconds, spending it all each tick
        b = budget_refill(b, 32768.0f, 30);
        spent += b, b = 0.0f;
    }
    T_CHECK(fabsf(spent - 327680.0f) < 400.0f, "ten seconds at 32 KB/s spend %.0f", spent);
    // 5. the priority order
    NetCoopSettings s;
    net_coop_settings_default(&s);
    int order[NCOOP_KIND_COUNT];
    kinds_by_priority(&s, order);
    T_CHECK(order[0] == NCOOP_DEVICE && order[1] == NCOOP_VEHICLE && order[2] == NCOOP_LOOSE && order[3] == NCOOP_PLUGIN && order[4] == NCOOP_GROUND,
            "default order %d %d %d %d %d", order[0], order[1], order[2], order[3], order[4]);
    s.kind[NCOOP_GROUND].priority = 9;
    kinds_by_priority(&s, order);
    T_CHECK(order[0] == NCOOP_GROUND, "a raised priority goes first");
    T_CHECK(s.budget_bytes_s == 32768u && s.catchup_bytes_s >= s.budget_bytes_s && s.kind[NCOOP_VEHICLE].rate_hz == 30.0f, "default settings");
    // 6. the in-flight ring and the selection, on a hand-made session (no world, no network)
    {
        const bool was_active = C.active;
        if (!was_active) {
            memset(&C, 0, sizeof C);
            settings_ensure();
            C.tick_hz = 30, C.max_peers = 1, C.server = true;
            C.cap[NCOOP_DEVICE] = 64u;
            static uint32_t d_bits[2];
            static uint16_t d_tick[64];
            static Inflight ring[NCOOP_INFLIGHT];
            C.peer[0].used = true, C.peer[0].dirty[NCOOP_DEVICE] = d_bits, C.peer[0].sent_tick[NCOOP_DEVICE] = d_tick, C.peer[0].ring = ring;
            memset(d_bits, 0, sizeof d_bits), memset(d_tick, 0, sizeof d_tick), memset(ring, 0, sizeof ring);
            C.tick = 100u;
            Peer* p = &C.peer[0];
            for (uint32_t i = 0; i < 10u; i++) mark_peer(p, NCOOP_DEVICE, i);
            T_CHECK(p->backlog == 10u && bits_count(p->dirty[NCOOP_DEVICE], 64) == 10u, "ten devices marked (%u)", p->backlog);
            uint32_t refs[NCOOP_REFS_PER_MSG], bytes;
            uint32_t n = select_batch(p, refs, &bytes, 1e9f);
            T_CHECK(n == 10u && REF_KIND(refs[0]) == NCOOP_DEVICE && REF_IDX(refs[0]) == 0u, "all ten selected in order (%u)", n);
            T_CHECK(bytes == NCOOP_MSG_HEAD + 10u * est_size(NCOOP_DEVICE, 0), "bytes %u", bytes);
            n = select_batch(p, refs, &bytes, 3.0f * (float)est_size(NCOOP_DEVICE, 0));
            T_CHECK(n == 3u, "the budget limits the batch to %u", n);
            commit_batch(p, refs, n, 77u, bytes);
            T_CHECK(p->ring_n == 1u && bits_count(p->dirty[NCOOP_DEVICE], 64) == 7u && p->backlog == 7u, "after the commit: %u dirty", bits_count(p->dirty[NCOOP_DEVICE], 64));
            n = select_batch(p, refs, &bytes, 1e9f); // (the three just sent wait their rate: 15 Hz at 30 Hz = 2 ticks; the rest go)
            T_CHECK(n == 7u && REF_IDX(refs[0]) == 3u, "the rest selected from the cursor (%u, first %u)", n, REF_IDX(refs[0]));
            uint32_t tok = 77u;
            net_coop_on_acked(0, &tok, 1); // (not active: ignored)
            C.active = true;
            net_coop_on_acked(0, &tok, 1);
            T_CHECK(p->ring_n == 0u, "the ack frees the entry");
            // a lost send comes back dirty once its timeout passes
            commit_batch(p, refs, n, 78u, bytes);
            T_CHECK(bits_count(p->dirty[NCOOP_DEVICE], 64) == 0u, "everything sent: nothing dirty");
            C.tick += 10u; // (a third of a second: past the resend wait)
            resend_timeouts(NULL, 0.0);
            T_CHECK(bits_count(p->dirty[NCOOP_DEVICE], 64) == 7u && p->ring_n == 0u, "the lost send is dirty again (%u)", bits_count(p->dirty[NCOOP_DEVICE], 64));
            // an object that changed and went again after the lost send is not marked by the old timeout
            memset(d_bits, 0, sizeof d_bits);
            commit_batch(p, refs, 2u, 79u, 100u);
            p->sent_tick[NCOOP_DEVICE][REF_IDX(refs[0])] = (uint16_t)(C.tick + 1u);
            C.tick += 10u;
            resend_timeouts(NULL, 0.0);
            T_CHECK(!bit_get(p->dirty[NCOOP_DEVICE], REF_IDX(refs[0])) && bit_get(p->dirty[NCOOP_DEVICE], REF_IDX(refs[1])), "a later send of the object stays");
            memset(&C, 0, sizeof C);
        }
    }
    printf("[net_coop] selftest %s (%d failures)\n", fails ? "FAILED" : "OK", fails);
    return fails;
}
