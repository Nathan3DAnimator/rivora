// The co-op world state with two processes (--net-coop-test, the suite's net_coop; net_coop.h, notas-dev/online.md "Co-op"):
// the editor plays a small farm (a Ground Field landscape, a door and two levers, a car, an animatronic's plugin component
// with its state provider) and hosts a LAN session through the network emulation (--net-emu 100,20,5). The host works alone
// first (soil, the door, a part taken off and put back, another taken off, the car driven, the component's state); then it
// starts the client (--net-join-test), which joins late, finds the world as it is, asks for the door and a vehicle part,
// takes the car (the server seats it, the client's input is its controls), gets out, leaves and comes back. The host keeps
// working through all of it. Once the last change is made and 2 s have passed, the client writes net_coop_hash (the five
// kinds), the loose part's place and its counters to a file; the host compares them with its own and with the limits:
//   the five hashes equal (and not zero: something was there to share), the loose part within 10 cm, the most one peer got
//   in a second <= the budget x 1.1, no object past a cap, no record the client could not read, the co-op tick <= 0.1 ms,
//   the requests applied (the door, a part, the seat, the controls: the car moved with the client driving it), the remote
//   driver's pawn hidden on the server while it drove and shown after, the server's rep of a part put back removed.
// REALENGINE_TEST_NO_COOP=1: every kind off on both sides: the test must fail (it proves the comparison sees a difference).
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blueprint.h"
#include "components.h"
#include "content.h"
#include "ecs.h"
#include "editor.h"
#include "ground_field.h"
#include "interaction.h"
#include "landscape.h"
#include "net_coop.h"
#include "online.h"
#include "platform.h"
#include "platform_files.h"
#include "plugins.h"
#include "vehicle.h"
#include "zip_read.h"

#define LAND_NAME "NetCoopTestLand"
#define COMP_NAME_NC "NcAnim"
#define GIVE_UP_S 150.0

#ifdef _WIN32
static struct {
    bool host, fail, done, joined_once;
    char why[200];
    World* w;
    int phase;
    double t0, at, tj, tr, tf;       // the clock's start; the phase's start; the join, the rejoin, the final change
    char addr[64], out_path[1100];
    NetSim emu;
    double bench_s;
    PROCESS_INFORMATION child;
    bool child_started;
    Entity door, lever, flag, car, anim, pawn;
    int hood, door_r;
    Entity piece;
    uint32_t base_rep;
    int rep_ok, hidden_seen, hidden_end;
    float car_rest[3];
    bool have_rest;
    double tick_sum, tick_max;
    uint64_t tick_n;
    int max_players, absent_seen;
    // the client's
    bool late_ok, toggled_ok, seated_ok;
    uint32_t malformed_total, cap_total;
    bool door_before;
    double ts, tl, tflag;
    bool seat_wait, absent_work, drive, started;
    int last_i;
} T;
#else
static struct { bool done, fail; char why[8]; } T;
#endif

static void failc(const char* fmt, ...) {
    if (!T.fail) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(T.why, sizeof T.why, fmt, ap);
        va_end(ap);
        printf("[RealEngine] FAIL: net-coop: %s\n", T.why);
    }
    T.fail = true;
}
#define FAILC failc

#ifdef _WIN32

static Entity actor(World* w, uint64_t extra, const char* name, float x, float y, float z) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | extra);
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z, t->flags = MOBILITY_STATIC;
    t->scale[0] = t->scale[1] = t->scale[2] = 1.0f;
    return e;
}
static Entity device(World* w, int kind, float x, float y, float z, const char* name) {
    Entity e = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM) | COMP_BIT(COMP_STATIC_MESH) | COMP_BIT(COMP_INTERACTABLE) | COMP_BIT(COMP_DEVICE));
    if (!e) return e;
    snprintf(((CName*)ecs_get(w, e, COMP_NAME))->text, RE_NAME_MAX, "%s", name);
    ecs_component_defaults(COMP_INTERACTABLE, ecs_get(w, e, COMP_INTERACTABLE));
    ecs_component_defaults(COMP_DEVICE, ecs_get(w, e, COMP_DEVICE));
    CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    t->location[0] = x, t->location[1] = y, t->location[2] = z;
    interaction_setup_device(w, e, kind);
    return e;
}
static void remove_files(void) {
    const char* ext[] = { ".rland", ".rlw", ".rgf" };
    char p[1200];
    for (int k = 0; k < 3; k++) snprintf(p, sizeof p, "%s/Landscapes/%s%s", content_root(), LAND_NAME, ext[k]), remove(p);
    for (int i = 0; i < 4; i++) snprintf(p, sizeof p, "%s/Landscapes/%s_%d.rmesh", content_root(), LAND_NAME, i), remove(p);
}
static bool pos_of(World* w, Entity e, float p[3]) {
    const CTransform* t = e && ecs_alive(w, e) ? ecs_get(w, e, COMP_TRANSFORM) : NULL;
    if (t) memcpy(p, t->location, 3 * sizeof(float));
    return t != NULL;
}

// The animatronic's state: the room, the step, the power (what a plugin shares with net_state_add)
static uint32_t prov_write(uint32_t actor_id, void* buf, uint32_t cap, void* user) {
    (void)user;
    RePluginValue a, b, c;
    if (cap < 6u || !plugin_comp_get(T.w, actor_id, COMP_NAME_NC, "Room", &a) || !plugin_comp_get(T.w, actor_id, COMP_NAME_NC, "Step", &b) ||
        !plugin_comp_get(T.w, actor_id, COMP_NAME_NC, "Power", &c))
        return 0u;
    uint8_t* p = buf;
    p[0] = (uint8_t)a.v[0], p[1] = (uint8_t)b.v[0];
    memcpy(p + 2, &c.v[0], 4);
    return 6u;
}
static void prov_read(uint32_t actor_id, const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 6u) return;
    const uint8_t* p = buf;
    RePluginValue a = { { (float)p[0], 0, 0, 0 } }, b = { { (float)p[1], 0, 0, 0 } }, c = { { 0, 0, 0, 0 } };
    memcpy(&c.v[0], p + 2, 4);
    plugin_comp_set(T.w, actor_id, COMP_NAME_NC, "Room", &a), plugin_comp_set(T.w, actor_id, COMP_NAME_NC, "Step", &b);
    plugin_comp_set(T.w, actor_id, COMP_NAME_NC, "Power", &c);
}
static void anim_set(int room, int step, float power) {
    RePluginValue a = { { (float)room, 0, 0, 0 } }, b = { { (float)step, 0, 0, 0 } }, c = { { power, 0, 0, 0 } };
    plugin_comp_set(T.w, T.anim, COMP_NAME_NC, "Room", &a), plugin_comp_set(T.w, T.anim, COMP_NAME_NC, "Step", &b);
    plugin_comp_set(T.w, T.anim, COMP_NAME_NC, "Power", &c);
}

// The client's key presses in the test: the editor's pawn input (no keys held) ran just before this step each frame
static void coop_step(Editor* ed, double dt) {
    (void)dt;
    if (T.drive && !T.host && bp_player(&ed->world) == T.car) bp_set_input((float[2]){ 0.7f, 0.0f }, (float[2]){ 0.0f, 0.0f });
}

bool net_coop_test_setup(Editor* ed, bool joining) {
    memset(&T, 0, sizeof T);
    NetCoopSettings cfg; // (the defaults; REALENGINE_TEST_NO_COOP: every kind off, on both sides)
    net_coop_settings_default(&cfg);
    if (getenv("REALENGINE_TEST_NO_COOP"))
        for (int k = 0; k < NCOOP_KIND_COUNT; k++) cfg.kind[k].on = false;
    net_coop_configure(&cfg);
    if (!joining) remove_files();
    World* w = &ed->world;
    T.w = w;
    ecs_shutdown(w);
    ecs_init(w);
    ed->selected = ENTITY_NONE;
    Entity land = actor(w, COMP_BIT(COMP_LANDSCAPE), "Landscape", 0, 0, 0);
    CLandscape* lc = ecs_get(w, land, COMP_LANDSCAPE);
    snprintf(lc->name, sizeof lc->name, LAND_NAME);
    lc->size = 12000.0f, lc->res = 128, lc->chunks = 2, lc->height = 0.0f, lc->roughness = 0.0f, lc->seed = 5;
    lc->color[0] = 0.16f, lc->color[1] = 0.20f, lc->color[2] = 0.09f;
    Entity s = actor(w, COMP_BIT(COMP_LIGHT), "Sun", 0, 0, 5000);
    CLight* sl = ecs_get(w, s, COMP_LIGHT);
    sl->type = LIGHT_DIRECTIONAL, sl->intensity = 120000.0f, sl->cast_shadows = 1, sl->color[0] = sl->color[1] = sl->color[2] = 1.0f;
    CTransform* st = ecs_get(w, s, COMP_TRANSFORM);
    st->rotation[0] = -40.0f, st->rotation[1] = 20.0f;
    Entity k = actor(w, COMP_BIT(COMP_LIGHT), "Sky", 0, 0, 4800);
    CLight* kl = ecs_get(w, k, COMP_LIGHT);
    kl->type = LIGHT_SKY, kl->intensity = 1.0f, kl->color[0] = kl->color[1] = kl->color[2] = 1.0f;
    landscape_update(w, ed->vk);
    ground_field_update(w);
    if (ground_field_stats()->fields != 1) return FAILC("the landscape's Ground Field"), false;
    // the player's class (the server makes a pawn of it for each client) and the host's own pawn, a level actor
    BpAsset* ch;
    if (!joining) { // (the host makes the asset in Content/NetCoop and saves it; the client it starts loads that one)
        char dir[1100];
        snprintf(dir, sizeof dir, "%s/NetCoop", content_root());
        re_remove_tree(dir), re_make_dirs(dir);
        ch = bp_create(BPA_CLASS, "/Content/NetCoop", "BP_NetCoopChar", "Character");
        if (ch && !(bp_save(ch) && bp_compile(ch))) ch = NULL;
    } else {
        ch = bp_load("/Content/NetCoop/BP_NetCoopChar.rbp");
        if (ch && !bp_compile(ch)) ch = NULL;
    }
    if (!ch) return FAILC("the Character class"), false;
    T.pawn = bp_spawn(w, ch, (float[3]){ 300.0f, -300.0f, 120.0f }, (float[3]){ 0, 0, 0 });
    T.door = device(w, DEV_DOOR, 600.0f, 0.0f, 100.0f, "NcDoor");
    T.lever = device(w, DEV_LEVER, 600.0f, 300.0f, 0.0f, "NcLever");
    T.flag = device(w, DEV_LEVER, 600.0f, 600.0f, 0.0f, "NcFlag");
    VehicleAsset* a = veh_temp("VH_NetCoopCar", VT_CAR);
    if (!a) return FAILC("the Car template"), false;
    T.car = vehicle_spawn(w, a->hash, (float[3]){ -400.0f, -700.0f, veh_rest_height(a) + 20.0f }, 0.0f, "NcCar");
    // the plugin component and its provider (the same order on both machines)
    plugins_add_builtin("NetCoopTest", "Net Coop Test", "Test", "", "Rivora", "The co-op test's component.", true);
    if (!plugin_comp_register("NetCoopTest", COMP_NAME_NC, "Test", "The co-op test's animatronic.", "int:Room=0,int:Step=0,float:Power=100"))
        return FAILC("the plugin component"), false;
    T.anim = actor(w, 0, "Animatronic1", 900.0f, 600.0f, 50.0f);
    if (!T.anim || !plugin_comp_add(w, T.anim, plugin_comp_find(COMP_NAME_NC))) return FAILC("the animatronic"), false;
    const NetCoopProvider pv = { "NetCoopTest.Anim", COMP_NAME_NC, 6u, 0.0f, prov_write, prov_read, NULL };
    if (net_coop_add_provider(&pv) < 0) return FAILC("the provider"), false;
    if (!T.door || !T.lever || !T.flag || !T.car || !T.pawn) return FAILC("the actors"), false;
    ed->cam.pos[0] = -1200.0f, ed->cam.pos[1] = -1800.0f, ed->cam.pos[2] = 700.0f;
    ed->cam.yaw = 40.0f, ed->cam.pitch = -20.0f;
    ed->test_step = coop_step;
    editor_play(ed, 0.0);
    T.hood = vehicle_part_index(w, T.car, "Hood"), T.door_r = vehicle_part_index(w, T.car, "Door_R");
    if (T.hood < 0 || T.door_r < 0) return FAILC("the car's parts"), false;
    return !T.fail;
}

bool net_coop_test_begin(World* w, const char* join_addr, double bench_s, const NetSim* emu) {
    T.w = w, T.host = join_addr == NULL, T.bench_s = bench_s;
    if (emu) T.emu = *emu, online_set_sim(emu);
    snprintf(T.out_path, sizeof T.out_path, "%s/net_coop_child.txt", content_root());
    if (join_addr) {
        snprintf(T.addr, sizeof T.addr, "%s", join_addr);
        const char* env = getenv("REALENGINE_NETCOOP_OUT");
        if (env && env[0]) snprintf(T.out_path, sizeof T.out_path, "%s", env);
        T.t0 = re_time_seconds();
        return online_join_address(w, join_addr) ? true : (FAILC("the join did not start"), false);
    }
    remove(T.out_path);
    _putenv_s("REALENGINE_NETCOOP_OUT", T.out_path);
    T.t0 = re_time_seconds();
    return online_host(w, "CoopTest", 4, true) ? true : (FAILC("could not host"), false);
}

static void start_child(void) {
    char exe[MAX_PATH], cmd[MAX_PATH + 300];
    GetModuleFileNameA(NULL, exe, sizeof exe);
    snprintf(cmd, sizeof cmd, "\"%s\" --net-coop-test --net-join-test localhost:%u --net-emu %.0f,%.0f,%.0f --bench %.0f", exe,
             online_settings()->port, T.emu.latency_ms, T.emu.jitter_ms, T.emu.loss * 100.0f, T.bench_s);
    STARTUPINFOA si = { sizeof si };
    si.dwFlags = STARTF_USESTDHANDLES; // (the client's lines in this one's output: a FAIL there fails the test too)
    si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE), si.hStdError = GetStdHandle(STD_ERROR_HANDLE), si.hStdInput = NULL;
    T.child_started = CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &T.child) != 0;
    if (!T.child_started) FAILC("could not start the client");
}

static void brush(int op, float x, float y, float len, float width, float strength, float value) {
    GroundBrush b = { op, { x, y }, { 1.0f, 0.0f }, width, len, strength, value };
    ground_field_brush(&b);
}
static void work_soil(float x, float y) { // a strip plowed, seeded and wetted
    brush(GF_OP_PLOW, x, y, 900.0f, 260.0f, 1.0f, 20.0f);
    brush(GF_OP_SEED, x, y, 900.0f, 260.0f, 1.0f, 0.0f);
    brush(GF_OP_WET, x, y, 900.0f, 260.0f, 0.6f, 0.0f);
}

// --- The host ---------------------------------------------------------------------------------------------------------------
static bool remote_hidden(World* w) {
    for (int p = 0; p < ONLINE_MAX_PLAYERS; p++) {
        if (p == online_local_player()) continue;
        const Entity pawn = online_player_pawn(w, p);
        const CTransform* t = pawn && ecs_alive(w, pawn) ? ecs_get(w, pawn, COMP_TRANSFORM) : NULL;
        if (t && (t->flags & TRANSFORM_HIDDEN_GAME)) return true;
    }
    return false;
}

// What the hashes are made of, one line each (the client writes them to its file, the host lists the differences when a hash is
// off): "g field tx ty band crc" a band that differs from the baseline, "d name active amount flags" a device
#define SNAP_LINE 64
#define SNAP_MAX 4096
static int snapshot(World* w, char (*lines)[SNAP_LINE], int cap) {
    int n = 0;
    uint8_t rec[NCOOP_BAND_MAX];
    uint32_t cursor = 0, ids[256], k;
    while ((k = ground_field_net_list_changed(&cursor, ids, 256u)) > 0)
        for (uint32_t i = 0; i < k && n < cap; i++) {
            const uint32_t len = ground_field_net_write(ids[i], rec, sizeof rec);
            if (len < 7u) continue;
            int16_t tx, ty;
            memcpy(&tx, rec + 1, 2), memcpy(&ty, rec + 3, 2);
            snprintf(lines[n++], SNAP_LINE, "g %u %d %d %u %08x", (unsigned)rec[0], (int)tx, (int)ty, (unsigned)rec[5], re_crc32(0, rec, len));
        }
    const Entity devs[3] = { T.door, T.lever, T.flag };
    for (int i = 0; i < 3 && n < cap; i++) {
        DeviceNetState s;
        const CName* nm = ecs_get(w, devs[i], COMP_NAME);
        if (nm && interaction_device_net_write(w, devs[i], &s))
            snprintf(lines[n++], SNAP_LINE, "d %s %u %u %u", nm->text, (unsigned)s.active, (unsigned)s.amount, (unsigned)s.flags);
    }
    return n;
}
static char g_snap_a[SNAP_MAX][SNAP_LINE], g_snap_b[SNAP_MAX][SNAP_LINE];
static void list_differences(World* w, const char* path) {
    const int na = snapshot(w, g_snap_a, SNAP_MAX);
    int nb = 0;
    FILE* f = fopen(path, "rb");
    if (!f) return;
    char line[SNAP_LINE + 8];
    while (nb < SNAP_MAX && fgets(line, sizeof line, f))
        if ((line[0] == 'g' || line[0] == 'd') && line[1] == ' ') {
            line[strcspn(line, "\r\n")] = 0;
            snprintf(g_snap_b[nb++], SNAP_LINE, "%s", line);
        }
    fclose(f);
    int shown = 0;
    printf("[RealEngine] Net coop: %d lines on the host, %d on the client\n", na, nb);
    for (int i = 0; i < na && shown < 12; i++) {
        bool found = false;
        for (int j = 0; j < nb && !found; j++) found = !strcmp(g_snap_a[i], g_snap_b[j]);
        if (!found) printf("[RealEngine] Net coop:   host only: %s\n", g_snap_a[i]), shown++;
    }
    for (int j = 0; j < nb && shown < 24; j++) {
        bool found = false;
        for (int i = 0; i < na && !found; i++) found = !strcmp(g_snap_a[i], g_snap_b[j]);
        if (!found) printf("[RealEngine] Net coop:   client only: %s\n", g_snap_b[j]), shown++;
    }
}

static bool read_child(uint32_t h[NCOOP_KIND_COUNT], float loose[3], bool* has_loose, float car[3], uint32_t* mal, uint32_t* cap,
                       bool* late, bool* toggled, bool* seated, uint32_t obj[NCOOP_KIND_COUNT]) {
    FILE* f = fopen(T.out_path, "rb");
    if (!f) return false;
    char line[256];
    bool end = false;
    *has_loose = false;
    while (fgets(line, sizeof line, f)) {
        unsigned a[5], l, t, s, m, c;
        float x, y, z;
        if (sscanf(line, "hash %x %x %x %x %x", &a[0], &a[1], &a[2], &a[3], &a[4]) == 5)
            for (int k = 0; k < 5; k++) h[k] = a[k];
        else if (sscanf(line, "loose %f %f %f", &x, &y, &z) == 3) loose[0] = x, loose[1] = y, loose[2] = z, *has_loose = true;
        else if (sscanf(line, "car %f %f %f", &x, &y, &z) == 3) car[0] = x, car[1] = y, car[2] = z;
        else if (sscanf(line, "stats %u %u", &m, &c) == 2) *mal = m, *cap = c;
        else if (sscanf(line, "flags %u %u %u", &l, &t, &s) == 3) *late = l != 0, *toggled = t != 0, *seated = s != 0;
        else if (sscanf(line, "objects %u %u %u %u %u", &a[0], &a[1], &a[2], &a[3], &a[4]) == 5)
            for (int k = 0; k < 5; k++) obj[k] = a[k];
        else if (!strncmp(line, "END", 3)) end = true;
    }
    fclose(f);
    return end;
}

static bool compare(World* w) {
    uint32_t hh[NCOOP_KIND_COUNT], hc[NCOOP_KIND_COUNT] = { 0 }, objc[NCOOP_KIND_COUNT] = { 0 };
    float lc[3] = { 0 }, cc[3] = { 0 }, lh[3] = { 0 }, ch[3];
    bool has_loose = false, late = false, toggled = false, seated = false;
    uint32_t mal = 0, cap = 0;
    read_child(hc, lc, &has_loose, cc, &mal, &cap, &late, &toggled, &seated, objc);
    net_coop_hash(w, hh);
    static const char* const nm[NCOOP_KIND_COUNT] = { "ground", "device", "vehicle", "loose", "plugin" };
    bool ok = true;
    for (int k = 0; k < NCOOP_KIND_COUNT; k++) {
        const bool same = hh[k] == hc[k] && hh[k] != 0u;
        printf("[RealEngine] Net coop: %-7s host %08x client %08x (%u records received) %s\n", nm[k], hh[k], hc[k], objc[k], same ? "equal" : "DIFFERENT");
        if (!same) ok = false, FAILC("the %s hash differs or is empty", nm[k]);
    }
    if (!ok) list_differences(w, T.out_path);
    VehPartState ps;
    float dl = 1e9f;
    if (vehicle_part_state(w, T.car, T.hood, &ps) && ps.off && pos_of(w, ps.loose, lh) && has_loose)
        dl = sqrtf((lh[0] - lc[0]) * (lh[0] - lc[0]) + (lh[1] - lc[1]) * (lh[1] - lc[1]) + (lh[2] - lc[2]) * (lh[2] - lc[2]));
    printf("[RealEngine] Net coop: the loose part %.1f cm apart (limit 10)\n", dl);
    if (!(dl <= 10.0f)) ok = false, FAILC("the loose part is %.1f cm from the server's", dl);
    pos_of(w, T.car, ch);
    printf("[RealEngine] Net coop: the car host (%.0f %.0f) client (%.0f %.0f)\n", ch[0], ch[1], cc[0], cc[1]);
    const NetCoopStats* cs = net_coop_stats();
    const float budget = (float)net_coop_settings()->budget_bytes_s;
    const double tick_avg = T.tick_n ? T.tick_sum / (double)T.tick_n : 0.0;
    printf("[RealEngine] Net coop: still dirty at the end %u ground %u device %u vehicle %u loose %u plugin; resent %u, lost %u, backlog peers %u\n",
           cs->dirty[0], cs->dirty[1], cs->dirty[2], cs->dirty[3], cs->dirty[4], cs->resent, cs->lost_tokens, cs->backlog_peers);
    printf("[RealEngine] Net coop: peak %u B/s for one peer (budget %.0f x 1.1), requests %u (%u refused), host cap_dropped %u malformed %u, "
           "client cap_dropped %u malformed %u, co-op tick %.4f ms mean %.3f ms worst\n",
           cs->peak_peer_bytes_s, budget, cs->requests, cs->requests_refused, cs->cap_dropped, cs->malformed, cap, mal, tick_avg, T.tick_max);
    if (!(cs->peak_peer_bytes_s <= budget * 1.1f)) ok = false, FAILC("a peer got %u B/s (budget %.0f)", cs->peak_peer_bytes_s, budget);
    if (cs->cap_dropped || cap) ok = false, FAILC("objects past a cap (%u host, %u client)", cs->cap_dropped, cap);
    if (cs->malformed || mal) ok = false, FAILC("records not read (%u host, %u client)", cs->malformed, mal);
    if (!(tick_avg <= 0.1)) ok = false, FAILC("the co-op tick takes %.4f ms", tick_avg);
    if (cs->requests < 5u) ok = false, FAILC("only %u requests reached the server", cs->requests);
    const float moved = sqrtf((ch[0] - T.car_rest[0]) * (ch[0] - T.car_rest[0]) + (ch[1] - T.car_rest[1]) * (ch[1] - T.car_rest[1]));
    printf("[RealEngine] Net coop: the car moved %.0f cm with the client driving; the client: late join %d, door toggled %d, seated %d; "
           "remote pawn hidden while driving %d, shown at the end %d; the part put back left %s rep\n",
           moved, (int)late, (int)toggled, (int)seated, T.hidden_seen, T.hidden_end == 0, T.rep_ok ? "no" : "a stale");
    if (moved < 150.0f) ok = false, FAILC("the car moved %.0f cm: the remote driver's controls did not reach it", moved);
    if (!late || !toggled || !seated) ok = false, FAILC("the client's own steps (late %d, toggled %d, seated %d)", (int)late, (int)toggled, (int)seated);
    if (!T.hidden_seen || T.hidden_end) ok = false, FAILC("the remote driver's pawn: hidden %d, still hidden at the end %d", T.hidden_seen, T.hidden_end);
    if (!T.rep_ok) ok = false, FAILC("the part put back left its rep on the server");
    if (T.absent_seen < 1) ok = false, FAILC("the client's leave and return were not seen");
    return ok;
}

static void host_frame(World* w) {
    const double now = re_time_seconds(), t = now - T.t0;
    if (t > GIVE_UP_S && !T.done) {
        FAILC("gave up at phase %d", T.phase), T.done = true;
        return;
    }
    const NetCoopStats* cs = net_coop_stats();
    if (T.joined_once && cs->active && cs->server) {
        T.tick_sum += cs->tick_ms, T.tick_n++;
        if (cs->tick_ms > T.tick_max) T.tick_max = cs->tick_ms;
    }
    if (online_player_count() > T.max_players) T.max_players = online_player_count();
    if (remote_hidden(w)) T.hidden_seen = 1;
    if (T.child_started && T.phase >= 5 && T.phase <= 8 && WaitForSingleObject(T.child.hProcess, 0) == WAIT_OBJECT_0) { // (it failed or died: no need to wait)
        DWORD code = 1;
        GetExitCodeProcess(T.child.hProcess, &code);
        CloseHandle(T.child.hProcess), CloseHandle(T.child.hThread);
        T.child_started = false;
        FAILC("the client exited with %lu at host phase %d", (unsigned long)code, T.phase), T.done = true;
        return;
    }
    VehControls vc = { 0 };
    switch (T.phase) {
    case 0:
        if (t < 1.0) break;
        T.base_rep = online_stats().replicated;
        work_soil(2200.0f, -400.0f);
        interaction_device_set(w, T.door, true, ENTITY_NONE);
        anim_set(2, 5, 80.0f);
        T.phase = 1;
        break;
    case 1:
        if (t < 1.5) break;
        T.piece = vehicle_part_detach(w, T.car, T.door_r);
        T.phase = T.piece ? 2 : (FAILC("a part would not come off"), 99);
        break;
    case 2:
        if (t < 2.5) break;
        if (!vehicle_part_attach(w, T.car, T.door_r, T.piece, 1.0f)) FAILC("the part would not go back");
        T.phase = 3;
        break;
    case 3: // (the put back part's rep is gone by now)
        if (t < 3.2) break;
        T.rep_ok = online_stats().replicated == T.base_rep;
        if (!T.rep_ok) printf("[RealEngine] Net coop: replicated %u, was %u\n", online_stats().replicated, T.base_rep);
        vehicle_part_detach(w, T.car, T.hood); // (stays off: the client finds it loose)
        vehicle_set_engine(w, T.car, true);
        vc.throttle = 0.5f;
        vehicle_set_controls(w, T.car, &vc);
        T.phase = 4;
        break;
    case 4:
        if (t < 5.0) break;
        vc.brake = 1.0f, vc.handbrake = 1.0f;
        vehicle_set_controls(w, T.car, &vc);
        start_child();
        T.at = now;
        T.phase = T.child_started ? 5 : 99;
        break;
    case 5: // (waits for the client: it joins late, the world already worked on)
        if (!T.have_rest && now - T.at > 1.5) {
            vehicle_set_engine(w, T.car, false);
            T.have_rest = pos_of(w, T.car, T.car_rest);
        }
        if (online_player_count() >= 2 && T.have_rest) {
            T.joined_once = true, T.tj = now, T.phase = 6, T.at = now, T.last_i = -1;
        } else if (now - T.at > 90.0) FAILC("the client did not join"), T.phase = 99;
        break;
    case 6: { // (the client's steps: it asks, drives, leaves; the host keeps changing the world)
        const int i = (int)((now - T.tj) / 1.2);
        if (i != T.last_i && i < 6) {
            T.last_i = i;
            printf("[RealEngine] Net coop (host): +%.1f s: dirty %u ground %u device %u vehicle %u loose %u plugin, backlog peers %u, sent %u B/s, resent %u, lost %u\n",
                   now - T.tj, cs->dirty[0], cs->dirty[1], cs->dirty[2], cs->dirty[3], cs->dirty[4], cs->backlog_peers,
                   cs->bytes_s[0] + cs->bytes_s[1] + cs->bytes_s[2] + cs->bytes_s[3] + cs->bytes_s[4], cs->resent, cs->lost_tokens);
            work_soil(-2200.0f + (float)i * 100.0f, 900.0f + (float)i * 300.0f);
            anim_set(2, 6 + i, 80.0f);
        }
        if (online_player_count() < 2 && now - T.tj > 3.0) T.phase = 7, T.at = now, T.absent_seen++;
        else if (now - T.tj > 80.0) FAILC("the client never left"), T.phase = 99;
        break;
    }
    case 7: // (the client is away: the world goes on)
        if (!T.absent_work) {
            T.absent_work = true;
            work_soil(2200.0f, 1800.0f);
            interaction_device_set(w, T.lever, true, ENTITY_NONE);
            anim_set(3, 40, 55.0f);
        }
        if (online_player_count() >= 2) T.phase = 8, T.tr = now;
        else if (now - T.tj > 120.0) FAILC("the client did not come back"), T.phase = 99;
        break;
    case 8: // (back: a last change, the flag lever last: the client waits for it, then 2 s)
        if (now - T.tr < 3.0) break;
        work_soil(0.0f, -2500.0f);
        interaction_device_set(w, T.door, true, ENTITY_NONE);
        anim_set(4, 99, 42.5f);
        vehicle_set_engine(w, T.car, false);
        vc.brake = 1.0f, vc.handbrake = 1.0f;
        vehicle_set_controls(w, T.car, &vc);
        interaction_device_set(w, T.flag, true, ENTITY_NONE);
        T.tf = now, T.phase = 9;
        break;
    case 9: // (quiet: the traffic dies; the client writes its numbers)
        if (now - T.tf < 5.0) break;
        T.phase = 10, T.at = now;
        break;
    case 10: {
        uint32_t h[5] = { 0 }, o[5] = { 0 }, m, c;
        float l[3], car[3];
        bool hl, a, b, d;
        if (read_child(h, l, &hl, car, &m, &c, &a, &b, &d, o)) {
            T.hidden_end = remote_hidden(w) ? 1 : 0;
            DWORD code = 1;
            WaitForSingleObject(T.child.hProcess, 30000);
            GetExitCodeProcess(T.child.hProcess, &code);
            CloseHandle(T.child.hProcess), CloseHandle(T.child.hThread);
            T.child_started = false;
            if (code != 0) FAILC("the client exited with %lu", (unsigned long)code);
            compare(w);
            T.phase = 11, T.done = true;
        } else if (now - T.at > 45.0) FAILC("the client's numbers never came"), T.phase = 11, T.done = true;
        break;
    }
    default:
        if (T.phase == 99) T.done = true;
        break;
    }
}

// --- The client -------------------------------------------------------------------------------------------------------------
static bool joined(World* w, Entity* mine) {
    const int me = online_local_player();
    *mine = me >= 0 ? online_player_pawn(w, me) : ENTITY_NONE;
    return online_role() == ONLINE_CLIENT && me >= 0 && *mine != ENTITY_NONE && ecs_alive(w, *mine);
}

static void write_result(World* w) {
    uint32_t h[NCOOP_KIND_COUNT];
    net_coop_hash(w, h);
    const NetCoopStats* cs = net_coop_stats();
    FILE* f = fopen(T.out_path, "wb");
    if (!f) {
        FAILC("could not write %s", T.out_path);
        return;
    }
    float p[3];
    VehPartState ps;
    fprintf(f, "hash %x %x %x %x %x\n", h[0], h[1], h[2], h[3], h[4]);
    if (vehicle_part_state(w, T.car, T.hood, &ps) && ps.off && pos_of(w, ps.loose, p)) fprintf(f, "loose %.3f %.3f %.3f\n", p[0], p[1], p[2]);
    if (pos_of(w, T.car, p)) fprintf(f, "car %.3f %.3f %.3f\n", p[0], p[1], p[2]);
    T.malformed_total += cs->malformed, T.cap_total += cs->cap_dropped;
    fprintf(f, "stats %u %u\n", T.malformed_total, T.cap_total);
    fprintf(f, "flags %d %d %d\n", (int)T.late_ok, (int)T.toggled_ok, (int)T.seated_ok);
    fprintf(f, "objects %u %u %u %u %u\n", cs->objects[0], cs->objects[1], cs->objects[2], cs->objects[3], cs->objects[4]);
    static char mine[SNAP_MAX][SNAP_LINE];
    const int nl = snapshot(w, mine, SNAP_MAX);
    for (int i = 0; i < nl; i++) fprintf(f, "%s\n", mine[i]);
    fprintf(f, "END\n");
    fclose(f);
}

static void client_frame(World* w) {
    const double now = re_time_seconds();
    Entity mine;
    const bool in = joined(w, &mine);
    if (now - T.t0 > GIVE_UP_S && !T.done) {
        FAILC("gave up at phase %d", T.phase), T.done = true;
        return;
    }
    switch (T.phase) {
    case 0:
        if (in) T.tj = now, T.phase = 1;
        break;
    case 1: { // (the world as the host left it, after the catch-up)
        if (now - T.tj < 3.0) break;
        RePluginValue room = { { 0 } }, step = { { 0 } }, pw = { { 0 } };
        plugin_comp_get(w, T.anim, COMP_NAME_NC, "Room", &room), plugin_comp_get(w, T.anim, COMP_NAME_NC, "Step", &step);
        plugin_comp_get(w, T.anim, COMP_NAME_NC, "Power", &pw);
        VehPartState ps;
        GroundSample gs;
        const bool got = ground_field_sample(2200.0f, -400.0f, &gs);
        const bool soil = got && gs.stage >= GF_STAGE_PLOWED;
        const bool part = vehicle_part_state(w, T.car, T.hood, &ps) && ps.off && ps.loose != ENTITY_NONE;
        T.late_ok = soil && part && interaction_device_active(w, T.door) && room.v[0] >= 2.0f && step.v[0] >= 5.0f;
        if (!T.late_ok && now - T.tj < 14.0) break; // (the catch-up may still be running: asked again next frame)
        printf("[RealEngine] Net coop (client): late join: soil %d (stage %u), hood off %d, door open %d, animatronic room %.0f step %.0f power %.0f\n", soil,
               got ? gs.stage : 0u, part, (int)interaction_device_active(w, T.door), room.v[0], step.v[0], pw.v[0]);
        if (!T.late_ok) {
            const NetCoopStats* cs = net_coop_stats();
            printf("[RealEngine] Net coop (client): received so far %u ground, %u device, %u vehicle, %u loose, %u plugin records, %u malformed; active %d\n",
                   cs->objects[0], cs->objects[1], cs->objects[2], cs->objects[3], cs->objects[4], cs->malformed, (int)cs->active);
            FAILC("the client did not find the world as it was");
        }
        T.door_before = interaction_device_active(w, T.door);
        interaction_interact(w, mine, T.door); // (the door: the server decides and sends it back)
        T.at = now, T.phase = 2;
        break;
    }
    case 2:
        if (now - T.at < 2.0) break;
        T.toggled_ok = interaction_device_active(w, T.door) != T.door_before;
        if (!T.toggled_ok) FAILC("the door did not change after the request");
        vehicle_part_target(w, T.car, "Door_L", 1.0f); // (a part of the car)
        T.at = now, T.phase = 3;
        break;
    case 3:
        if (now - T.at < 1.5) break;
        vehicle_enter(w, T.car);
        T.at = now, T.phase = 4;
        break;
    case 4: // (seated by the server: the client's pawn is the car now; its input is the controls)
        if (bp_player(w) == T.car) {
            if (!T.seated_ok) T.seated_ok = true, T.ts = now;
            T.drive = true; // (coop_step sets the axes after the editor's own pawn input: the key polling)
            if (now - T.ts > 3.0) T.drive = false, vehicle_exit(w), T.at = now, T.phase = 5;
        } else if (now - T.at > 10.0) FAILC("the server did not seat the client in the car");
        break;
    case 5:
        if (now - T.at < 2.0) break;
        if (bp_player(w) == T.car) FAILC("still in the car after getting out");
        T.malformed_total += net_coop_stats()->malformed, T.cap_total += net_coop_stats()->cap_dropped;
        online_leave(w);
        T.at = now, T.phase = 6;
        break;
    case 6:
        if (now - T.at < 1.5) break;
        if (!online_join_address(w, T.addr)) FAILC("the second join did not start");
        T.at = now, T.phase = 7;
        break;
    case 7:
        if (in) T.tr = now, T.phase = 8;
        else if (now - T.at > 30.0) FAILC("did not get back in");
        break;
    case 8: // (the host's last change: the flag lever)
        if (interaction_device_active(w, T.flag)) T.tflag = now, T.phase = 9;
        else if (now - T.tr > 40.0) FAILC("the host's last change never came");
        break;
    case 9:
        if (now - T.tflag < 2.5) break;
        write_result(w);
        T.phase = 10, T.done = true;
        break;
    default: break;
    }
    if (T.fail) T.done = true;
}

void net_coop_test_frame(World* w) {
    if (T.done) return;
    if (!T.started) T.started = true, T.t0 = re_time_seconds(); // (the clock starts at the first frame: the start-up's pipelines and meshes are not the test's)
    if (T.host) host_frame(w);
    else client_frame(w);
}
bool net_coop_test_done(void) { return T.done; }

bool net_coop_test_check(World* w) {
    (void)w;
    const bool ok = !T.fail && T.done && (T.host ? T.phase == 11 : T.phase == 10);
    if (T.child_started) TerminateProcess(T.child.hProcess, 1), CloseHandle(T.child.hProcess), CloseHandle(T.child.hThread);
    printf("[RealEngine] Net coop (%s): phase %d%s%s\n", T.host ? "host" : "client", T.phase, T.fail ? ", failed: " : "", T.fail ? T.why : "");
    if (!ok && !T.fail) printf("[RealEngine] FAIL: net-coop: did not finish (phase %d)\n", T.phase);
    printf("[RealEngine] %s\n", ok ? "Net coop: OK" : "FAIL: net-coop");
    return ok;
}

#else // (a Windows test: it starts processes)
bool net_coop_test_setup(Editor* ed, bool joining) { return (void)ed, (void)joining, false; }
bool net_coop_test_begin(World* w, const char* join_addr, double bench_s, const NetSim* emu) { return (void)w, (void)join_addr, (void)bench_s, (void)emu, false; }
void net_coop_test_frame(World* w) { (void)w; }
bool net_coop_test_done(void) { return true; }
bool net_coop_test_check(World* w) { return (void)w, printf("[RealEngine] FAIL: net-coop: a Windows test\n"), false; }
#endif
