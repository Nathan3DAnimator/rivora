// Co-op world state (C1 / N11, notas-dev/online.md "Co-op"; teste net_coop). online.c replicates the actors' transforms
// (Characters, Simulate Physics, Set Replicates: M_SNAP); this module replicates the WORLD's state around them, server
// authoritative, each kind a module the developer turns on or off and gives a rate (Project Settings > Online > Co-op):
//   NCOOP_GROUND  the Ground Field's cells (ruts, plowing, seeding, the cells' moisture, lodged plants, straw: the 8-byte
//                 cells as they are, so every field in them comes along; the edge grids are rebuilt locally from them).
//                 Unit: a band of GF_NET_BAND_ROWS rows of a 32 x 32 tile (ground_field.h "net"), XOR against the
//                 level's own cells (the Play's baseline, the same .rgf on both sides) and zero-run coded;
//   NCOOP_DEVICE  Door / Chest / Lever / Button (CDevice): open / on, held ajar amount, unlocked, used;
//   NCOOP_VEHICLE a vehicle's own state (VehNetState, vehicle.h): engine, gear, rpm, controls, every part's value (a
//                 hinge / slider / piston 0..1, a wheel's suspension), health, off / broken, the hitch (towed by, lift,
//                 PTO). Its transform rides M_SNAP (the server sets it replicated); a client's copy is a proxy (no
//                 simulation, no soil stamps: vehicle_set_proxy);
//   NCOOP_LOOSE   a part taken off (vehicle_part_detach): the loose actor the client makes itself and binds to the
//                 server's key (online_net_bind); its transform then rides M_SNAP; put back: retired;
//   NCOOP_PLUGIN  the plugins' own state (an animatronic's room, step, power, eyes...): a blob <= NCOOP_BLOB_MAX per actor
//                 from a provider (net_coop_add_provider; plugin_api.h net_state_add).
// NOT replicated (local on every machine, by design): the rain's soil layer (ground_field.h "Rain on the soil": a window
// around each one's camera; the server's is the one the physics reads), the crops' looks, the edge grids, the bins'
// cargo and the heaps, the inventory (a chest's items: N11's own step), the vehicles' prediction (a client drives with
// its round trip of input lag).
//
// Wire (ONLINE_PROTOCOL 6: online.h bumps it when M_COOP / M_COOP_REQ enter its message enum):
//   M_COOP (server -> client, NET_UNRELIABLE, net_send_tracked): records [kind u8][len u16][payload]; a record is the
//     object's WHOLE current state (no delta chain: a lost one is simply sent again, whatever it is by then);
//   M_COOP_REQ (client -> server, NET_RELIABLE; the controls NET_SEQUENCED): what a client asks (NCOOP_REQ_*), checked by
//     the server (the requester's pawn within reach, the vehicle's driver) and applied there: its effect comes back as
//     state. A client never writes the replicated state itself.
// Per client and object: a dirty bit (set when the server's object changed, when the client joins, when a send it carried
// is not confirmed within the resend time); an in-flight ring of what each tracked message carried (online.c hands every
// acked token of the peer to net_coop_on_acked: one net_take_acked drain for both). Each tick each client gets the dirty
// objects by priority then age, until its byte budget for the tick (budget_bytes_s / tick rate; catchup_bytes_s while its
// join backlog lasts).
//
// Late join and reconnect: the server marks for the new peer every object not at the level's state (bands that differ
// from the baseline, devices not at their start, every vehicle, every loose part, every provider's object); the client,
// before its first M_COOP, puts its field back to the baseline (ground_field_net_reset) so nothing of an old session
// stays. A reconnect is a join (a new peer slot). The level's layout hash (ground_field_net_layout_hash and the
// replicated objects' key table) must match the server's: else the join is refused (NET_REASON_VERSION's message).
//
// Thread: everything here is the game thread's. Server: net_coop_tick in online_post_tick (after the physics, vehicles
// and ground_field_update of the frame). Client: net_coop_receive from online_pre_tick's poll, applied at once (between
// ground_field_update calls, before the frame's ground_field_update: its GPU upload follows the same frame).
// Memory: nothing allocated in the frame. net_coop_begin reserves (mem.h ReVmBuf) the objects' tables and each possible
// peer's bitsets and in-flight ring for the caps in NetCoopSettings; net_coop_end releases them. Past a cap: the object
// is not replicated and NetCoopStats.cap_dropped counts it (the test asserts 0).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"
#include "net.h"
#include "ground_field.h"

#define NCOOP_PROTOCOL 0x52450006u // ONLINE_PROTOCOL from which M_COOP exists (older peers: refused, as any mismatch)

typedef enum NetCoopKind { NCOOP_GROUND = 0, NCOOP_DEVICE, NCOOP_VEHICLE, NCOOP_LOOSE, NCOOP_PLUGIN, NCOOP_KIND_COUNT } NetCoopKind;

#define NCOOP_BLOB_MAX 64u        // a provider's state per actor (bytes)
#define NCOOP_MAX_PROVIDERS 16u
#define NCOOP_INFLIGHT 256u       // tracked M_COOP messages a peer may have unconfirmed
#define NCOOP_REFS_PER_MSG 48u    // objects one M_COOP carries at most
#define NCOOP_REC_HEAD 3u         // kind u8 + len u16
#define NCOOP_MSG_HEAD 2u         // the message id + the record count
// A band's record: field u8, tx i16, ty i16, band u8, mode u8 (0 raw, 1 zero-run XOR), then at most the raw cells
#define NCOOP_BAND_HEAD 7u
#define NCOOP_BAND_MAX (NCOOP_BAND_HEAD + GF_NET_BAND_BYTES)
_Static_assert(NCOOP_MSG_HEAD + NCOOP_REC_HEAD + NCOOP_BAND_MAX <= NET_MAX_MESSAGE, "a raw band fits one message");
_Static_assert(NCOOP_MSG_HEAD + NCOOP_REC_HEAD + 4u + 1u + NCOOP_BLOB_MAX <= NET_MAX_MESSAGE, "a provider blob fits one message");

// The developer's choice, per kind (modular: any kind off costs nothing, not even its tables).
//   Owner: the caller's copy; net_coop_configure copies it. Kept until changed (Project Settings > Online > Co-op; old
//   projects read the defaults: net_coop_settings_default)
typedef struct NetCoopKindCfg {
    bool on;
    float rate_hz;      // how often a changed object of the kind may be sent to a client (1..60)
    uint8_t priority;   // higher first within a tick's budget (ties: the oldest dirty first)
} NetCoopKindCfg;
typedef struct NetCoopSettings {
    NetCoopKindCfg kind[NCOOP_KIND_COUNT];
    uint32_t budget_bytes_s;   // per client, the co-op records (the actors' M_SNAP has online's own budget)
    uint32_t catchup_bytes_s;  // per client while its join backlog lasts (>= budget_bytes_s)
    float resend_min_s;        // an unconfirmed send counts as lost after max(this, rtt + 2 x jitter)
    // caps reserved at net_coop_begin (the server's objects; a client's mapping tables the same)
    uint32_t max_tiles;        // ground tiles (x GF_NET_BANDS bands); ground_field_net_reserve gets it too
    uint32_t max_devices, max_vehicles, max_loose, max_plugin_objs;
} NetCoopSettings;
// defaults: ground on 10 Hz prio 1; device on 15 Hz prio 4; vehicle on 30 Hz prio 3; loose on 15 Hz prio 3; plugin on
// 10 Hz prio 2; budget 32 KB/s, catch-up 128 KB/s, resend 0.1 s; tiles 8192, devices 512, vehicles 64, loose 256,
// plugin objects 1024
void net_coop_settings_default(NetCoopSettings* s);
void net_coop_configure(const NetCoopSettings* s); // between sessions (in a session: kept for the next)
const NetCoopSettings* net_coop_settings(void);

// An actor left out of (or back into) the co-op's kinds (a door only the host sees, a prop vehicle). Server; game thread;
// stored on the actor's net key until net_coop_end (no allocation: a bit in the object's table)
void net_coop_set_actor(World* w, Entity e, bool replicate);

// A provider (a plugin's component state). write: the server's state of the actor into buf (bytes; 0: nothing / not
// this actor's). read: a client's, applied (the plugin drives the actor from it; its own decisions off: plugin_api.h
// net_role). Both on the game thread, inside net_coop_tick / net_coop_receive; no allocation in them.
//   Owner: the provider's struct copied (name and component copied, 47 chars); user is the caller's. Registered before
//   net_coop_begin (a plugin's init), kept until net_coop_shutdown; the same order on every machine (the plugins' load
//   order): the index is its wire id
typedef struct NetCoopProvider {
    const char* name;       // unique ("HorrorAnimatronic.Animatronic")
    const char* component;  // the plugin component whose actors it covers (plugins.h)
    uint32_t bytes_max;     // <= NCOOP_BLOB_MAX
    float rate_hz;          // 0: the NCOOP_PLUGIN kind's
    uint32_t (*write)(uint32_t actor, void* buf, uint32_t cap, void* user);
    void (*read)(uint32_t actor, const void* buf, uint32_t n, void* user);
    void* user;
} NetCoopProvider;
int net_coop_add_provider(const NetCoopProvider* p); // its index; -1: full, bad size, name taken
bool net_coop_provider_find(const char* name, NetCoopProvider* out); // (C4 test) a registered provider by name (copy; name and component point at its own copies); false: none

// What a client asks (M_COOP_REQ). The server checks and applies; NCOOP_REQ_CONTROLS on the sequenced channel at the
// tick rate while driving, the rest reliable
typedef enum NetCoopReq {
    NCOOP_REQ_INTERACT = 1, // target key: interaction_interact with the requester's pawn (within its reach)
    NCOOP_REQ_VEH_ENTER,    // vehicle key: the requester drives it (free seat)
    NCOOP_REQ_VEH_EXIT,
    NCOOP_REQ_CONTROLS,     // the driven vehicle's VehControls (8 x int8 / u8) and gear / engine / clutch
    NCOOP_REQ_VEH_PART,     // vehicle key, part index, target u8 (Open Part, F a door)
    NCOOP_REQ_VEH_HITCH,    // towed key, tower key (0: uncouple), lift u8, PTO u8
    NCOOP_REQ_READY,        // (step 3) the client's tables are made (net_coop_begin): the server marks what the level does not have and
                            // starts sending. An M_COOP before it would be dropped (the unreliable record can pass the welcome)
    NCOOP_REQ_COUNT
} NetCoopReq;
// (added in step 1: the in-process args vehicle.c passes to its VehRemoteFn / net_coop_request, entities not keys; the
// remote function turns them into keys and the wire's bytes)
//   VEH_ENTER: a uint32_t Entity (the vehicle); VEH_EXIT: none
typedef struct NetCoopVehCtl {      // REQ_CONTROLS: VehControls' eight floats in its order (throttle, brake, steer, handbrake,
    float c[8];                     // pitch, roll, yaw, collective), then:
    int8_t gear;                    // the gearbox's gear (-1 reverse, 0 neutral, 1..)
    uint8_t engine_on, manual;
    uint8_t clutch;                 // 0..254: the pedal (x 254), 255: the automatic's
} NetCoopVehCtl;
typedef struct NetCoopVehPart { uint32_t vehicle; int32_t part; float target; } NetCoopVehPart; // REQ_VEH_PART (target 0..1)
typedef struct NetCoopVehHitch {    // REQ_VEH_HITCH: what changes on `entity`
    uint32_t towed;                 // the implement / trailer (to couple or uncouple), or the tower itself for a lift / PTO only
    uint32_t tower;                 // 0: uncouple towed; NCOOP_HITCH_KEEP: the coupling stays (lift / PTO only)
    int32_t lift;                   // 0..255 (the tower's three-point lift), -1: unchanged
    int32_t pto;                    // 0 / 1, -1: unchanged
} NetCoopVehHitch;
#define NCOOP_HITCH_KEEP 0xFFFFFFFFu

// --- Session (online.c calls these) ---
// begin: host or join (after the level loaded and its Play began; the client's ground_field_net_reset done here).
// Reserves every table for the caps (the only allocations). False: out of address space (the session goes on without
// co-op state; online_last_error says so)
bool net_coop_begin(World* w, bool server, int max_peers);
void net_coop_end(World* w);       // the session closed / Play stopped: everything released, proxies back to simulating
void net_coop_shutdown(void);      // engine exit: the providers dropped
// The server: a peer joined (late or again: every object not at the level's state marked for it) / left (its tables
// zeroed; a vehicle it drove left with no driver, braking)
void net_coop_peer_join(World* w, int peer);
void net_coop_peer_leave(World* w, int peer);
// The server, once per network tick after the frame's simulation: changes collected (ground_field_net_take_dirty, the
// devices', vehicles', loose parts' and providers' states compared to the last captured), the resend timeouts, then each
// peer's M_COOP within its budget
void net_coop_tick(World* w, NetHost* h, double now);
// The server: the tokens net_take_acked gave for peer (online.c's one drain, also given to its replication log)
void net_coop_on_acked(int peer, const uint32_t* tok, int n);
// Either side: an M_COOP / M_COOP_REQ message (online.c's dispatch; data without the message id). False: malformed
// (the client: dropped and counted; the server: the request refused)
bool net_coop_receive(World* w, int peer, const uint8_t* data, int len, bool request);
// A client: a request to the server (the hooks interaction.h / vehicle.h call). False: not a client, queue full
bool net_coop_request(World* w, NetCoopReq req, const void* args, int len);

// (added in step 2) The join's layout hash a client sends in its hello and the server compares (online.c): the Ground Field's
// layout and the level's devices and vehicles by name. 0: no co-op kind on (no check). The mismatch refuses the join
uint32_t net_coop_layout_hash(World* w);

typedef struct NetCoopStats {
    bool active, server;
    uint32_t objects[NCOOP_KIND_COUNT];       // the server's replicated now; a client's received ever
    uint32_t dirty[NCOOP_KIND_COUNT];         // the server: summed over the peers, now
    uint32_t sent_records[NCOOP_KIND_COUNT];  // the last second's
    uint32_t bytes_s[NCOOP_KIND_COUNT];       // the last second's, all peers (the server: out; a client: in)
    uint32_t peak_peer_bytes_s;               // the server: the most one peer got in one second (<= budget x 1.1)
    uint32_t resent, lost_tokens, backlog_peers;
    uint32_t requests, requests_refused;      // the server: received / refused (out of reach, not the driver)
    uint32_t cap_dropped, malformed;          // objects past a cap; records a client could not read
    uint32_t client_writes_dropped;           // a client's own brushes / device sets dropped (ground_field_net_client)
    double tick_ms, receive_ms;               // the last frame's (game thread)
} NetCoopStats;
const NetCoopStats* net_coop_stats(void); // owner: net_coop.c (static); valid until the next tick / receive

// The test (--net-coop-test, net_coop_test.c; the suite's net_coop): the state hash every machine compares. Ground: the
// CRC32 of every live band that differs from the baseline, by (field, tx, ty, band) order; devices: (key, active, amount
// u8, flags); vehicles: (key, VehNetState with part values u8); loose: (key, vehicle key, part); providers: (key, blob).
// One hash per kind; equal on host and clients once the traffic stopped (2 s after the last change at the test's lag)
void net_coop_hash(World* w, uint32_t out[NCOOP_KIND_COUNT]);
int net_coop_selftest(void); // the codecs alone (band XOR / zero-run round trips, malformed records): failures, 0 ok
