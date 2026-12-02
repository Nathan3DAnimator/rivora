// Conveyors (C4, 2026-12-02): the plugin of conveyors.h (read it first: the contract, the fields, the caps, the chunk and
// the providers). Everything here runs on the game thread, before the frame's physics_update; every table is a static array
// (BSS) zeroed when Play starts and ends; nothing is allocated in a frame.
//   belts       a Conveyor Belt actor's collider gets a surface velocity (physics.h "Moving surfaces"): lin along its
//               Direction (straight and ramp), ang around its turn's center; the items ride by friction alone
//   splines     a Conveyor Spline makes still segments (chords of Segment cm) at Play's start, each a surface along its tangent
//   filters     a box Zone: the items inside are accepted or refused; a refused one is held (a stopper), pushed or let by
//   machines    an Intake takes accepted items (physics off, hidden), puts them out at the Outlet after Process Seconds
// The cost: the riders of each piece are read once a frame (one call per piece), the fields once a frame only for On and
// Speed (the rest every 30 frames); the filters' and the machines' boxes are tested once per tracked item.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "conveyors.h"
#include "plugin_api.h"

static const RePluginApi* g_api;
#define NONE16 0xFFFFu
#define DEG 57.29578f
#define RAD 0.017453293f

// ----------------------------------------------------------------------------------------------------------------------
// Tables (BSS)
typedef struct PieceX {          // beside ConvPiece: what the surface needs, read from the fields every 30 frames
    float dir[3], radius, center[3], width, length, rail_h;
    float r[9], loc[3];          // the actor's rotation (rows) and place
    float sdir[3], ctr[3];       // a spline segment: its unit tangent and its middle
    uint8_t seg, rails_done, has_center, fail;
} PieceX;
typedef struct Spline {
    uint32_t actor, line_hash;
    float speed;
    uint8_t on, built, pad[2];
    uint16_t nseg;
    uint16_t seg[CONV_MAX_SPLINE_SEGS];
} Spline;
typedef struct Filter {
    uint32_t actor, divert;
    float c[3], r[9], half[3], rad2, push_dir[3], push_speed;
    uint8_t on, mode, pad[2];
    char accept[56], reject[56];
} Filter;
typedef struct MachX {
    float c[3], r[9], intake[3], half[3], outlet[3], process, mass, ic[3], rad2; // (ic: the Intake's world center, rad2 its radius squared: the cheap test first)
    uint32_t out_belt;
    int capacity;
    uint8_t on, hide, busy, pad;
    char accept[56], mesh[56];
} MachX;
typedef struct ItemX {
    uint32_t seen, kind;
    uint16_t no_m;               // the machine that just put it out (not taken by it again for no_t s)
    uint8_t pinned, pad;
    float no_t;
} ItemX;

static ConvPiece g_p[CONV_MAX_PIECES];
static PieceX g_px[CONV_MAX_PIECES];
static uint32_t g_np;
static Spline g_spl[CONV_MAX_SPLINES];
static uint32_t g_nspl;
static Filter g_f[CONV_MAX_FILTERS];
static uint32_t g_nf;
static ConvMachine g_m[CONV_MAX_MACHINES];
static MachX g_mx[CONV_MAX_MACHINES];
static uint32_t g_nm;
static ConvItem g_it[CONV_MAX_ITEMS];
static ItemX g_ix[CONV_MAX_ITEMS];
static uint16_t g_hash[CONV_ITEM_HASH];
static uint16_t g_free[CONV_MAX_ITEMS];
static uint32_t g_nfree, g_hi, g_nitems;
static uint32_t g_sp_struct[CONV_MAX_PIECES + CONV_MAX_RAILS]; // spawned segments and rails
static uint32_t g_nsp_struct;
static uint32_t g_sp_out[CONV_MAX_ITEMS];                      // spawned outputs (a ring)
static uint32_t g_nsp_out_total;
static ConvStats g_stats;
static uint32_t g_frame, g_spawn_serial;
static bool g_playing, g_client, g_warned_client, g_logged_tip;

// ----------------------------------------------------------------------------------------------------------------------
// Small helpers
static void logf_(const char* text) { g_api->log(CONV_PLUGIN, text); }
static uint32_t fnv(const char* s, bool lower) {
    uint32_t h = 2166136261u;
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (lower && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        h ^= c, h *= 16777619u;
    }
    return h;
}
static bool ci_eq(const char* a, const char* b) {
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return false;
    }
    return !*a && !*b;
}
static float getf(uint32_t a, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(a, comp, field, &v) ? v.v[0] : fb;
}
static bool getb(uint32_t a, const char* comp, const char* field, bool fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(a, comp, field, &v) ? v.v[0] > 0.5f : fb;
}
static bool getv(uint32_t a, const char* comp, const char* field, float out[3]) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    if (!g_api->component_get(a, comp, field, &v)) return false;
    out[0] = v.v[0], out[1] = v.v[1], out[2] = v.v[2];
    return true;
}
static void gets(uint32_t a, const char* comp, const char* field, char* out, size_t cap) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    out[0] = 0;
    if (g_api->component_get(a, comp, field, &v)) snprintf(out, cap, "%s", re_value_string(&v));
}
static uint32_t getactor(uint32_t a, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(a, comp, field, &v) ? re_value_actor(&v) : 0u;
}
static void setf(uint32_t a, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(a, comp, field, &v);
}
static void sets(uint32_t a, const char* comp, const char* field, const char* text) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    g_api->set_string(&v, text);
    g_api->component_set(a, comp, field, &v);
}
// R = Rz(yaw) Ry(-pitch) Rx(-roll) (the engine's rotator: a positive pitch raises the local X), row major
static void rot_mat(const float rot[3], float m[9]) {
    float cy = cosf(rot[1] * RAD), sy = sinf(rot[1] * RAD), cp = cosf(-rot[0] * RAD), sp = sinf(-rot[0] * RAD);
    float cr = cosf(-rot[2] * RAD), sr = sinf(-rot[2] * RAD);
    float rz[9] = { cy, -sy, 0, sy, cy, 0, 0, 0, 1 }, ry[9] = { cp, 0, sp, 0, 1, 0, -sp, 0, cp }, rx[9] = { 1, 0, 0, 0, cr, -sr, 0, sr, cr }, t[9];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) t[i * 3 + j] = rz[i * 3] * ry[j] + rz[i * 3 + 1] * ry[3 + j] + rz[i * 3 + 2] * ry[6 + j];
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) m[i * 3 + j] = t[i * 3] * rx[j] + t[i * 3 + 1] * rx[3 + j] + t[i * 3 + 2] * rx[6 + j];
}
static void mv(const float m[9], const float v[3], float o[3]) {
    o[0] = m[0] * v[0] + m[1] * v[1] + m[2] * v[2], o[1] = m[3] * v[0] + m[4] * v[1] + m[5] * v[2], o[2] = m[6] * v[0] + m[7] * v[1] + m[8] * v[2];
}
static void mtv(const float m[9], const float v[3], float o[3]) { // the transpose: world to local
    o[0] = m[0] * v[0] + m[3] * v[1] + m[6] * v[2], o[1] = m[1] * v[0] + m[4] * v[1] + m[7] * v[2], o[2] = m[2] * v[0] + m[5] * v[1] + m[8] * v[2];
}
static float len3(const float v[3]) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static void norm3(float v[3], const float fb[3]) {
    float l = len3(v);
    if (l < 1e-5f) memcpy(v, fb, 12);
    else v[0] /= l, v[1] /= l, v[2] /= l;
}
static void fire(const char* ev, uint32_t comp_actor, uint32_t item, const RePluginValue* v, uint32_t n) {
    if (comp_actor) g_api->fire_event(ev, comp_actor, v, n);
    if (item && item != comp_actor) g_api->fire_event(ev, item, v, n);
}
static void put_actor(RePluginValue* v, uint32_t a) { memset(v, 0, sizeof *v), re_value_set_actor(v, a); }

// ----------------------------------------------------------------------------------------------------------------------
// Items (open addressing on the actor id; backward-shift deletion: no tombstones)
static uint32_t ihash(uint32_t actor) { return (actor * 2654435761u) >> 19 & (CONV_ITEM_HASH - 1u); }
static ConvItem* item_find(uint32_t actor) {
    if (!actor) return NULL;
    for (uint32_t i = ihash(actor);; i = (i + 1u) & (CONV_ITEM_HASH - 1u)) {
        if (!g_hash[i]) return NULL;
        if (g_it[g_hash[i] - 1u].actor == actor) return &g_it[g_hash[i] - 1u];
    }
}
static uint32_t item_index(const ConvItem* it) { return (uint32_t)(it - g_it); }
static void item_read_kind(uint32_t idx) {
    char k[56];
    gets(g_it[idx].actor, CONV_ITEM, "Kind", k, sizeof k);
    g_ix[idx].kind = k[0] ? fnv(k, true) : 0u;
}
static ConvItem* item_add(uint32_t actor) {
    ConvItem* f = item_find(actor);
    if (f) return f;
    uint32_t idx;
    if (g_nfree) idx = g_free[--g_nfree];
    else if (g_hi < CONV_MAX_ITEMS) idx = g_hi++;
    else {
        g_stats.dropped++;
        return NULL;
    }
    memset(&g_it[idx], 0, sizeof g_it[idx]), memset(&g_ix[idx], 0, sizeof g_ix[idx]);
    g_it[idx].actor = actor, g_it[idx].state = CONV_ITEM_FELL, g_it[idx].piece = NONE16, g_it[idx].filter = NONE16, g_it[idx].machine = NONE16;
    g_it[idx].in_zone = NONE16, g_ix[idx].no_m = NONE16;
    uint32_t i = ihash(actor);
    while (g_hash[i]) i = (i + 1u) & (CONV_ITEM_HASH - 1u);
    g_hash[i] = (uint16_t)(idx + 1u);
    g_nitems++;
    item_read_kind(idx);
    g_api->actor_tag_set(actor, CONV_ITEM_TAG, true);
    return &g_it[idx];
}
static void item_free(uint32_t idx) {
    const uint32_t mask = CONV_ITEM_HASH - 1u;
    uint32_t i = ihash(g_it[idx].actor);
    while (g_hash[i] && g_hash[i] != idx + 1u) i = (i + 1u) & mask;
    if (g_hash[i] == idx + 1u) {
        for (uint32_t j = i;;) {
            g_hash[i] = 0;
            for (;;) {
                j = (j + 1u) & mask;
                if (!g_hash[j]) goto done;
                uint32_t k = ihash(g_it[g_hash[j] - 1u].actor);
                bool between = i <= j ? (i < k && k <= j) : (i < k || k <= j);
                if (!between) {
                    g_hash[i] = g_hash[j], i = j;
                    break;
                }
            }
        }
    }
done:
    memset(&g_it[idx], 0, sizeof g_it[idx]), memset(&g_ix[idx], 0, sizeof g_ix[idx]);
    g_free[g_nfree++] = (uint16_t)idx;
    if (g_nitems) g_nitems--;
}

// ----------------------------------------------------------------------------------------------------------------------
// Matching (Accept / Reject tokens)
static bool token_hit(const char* tok, uint32_t item, uint32_t kind) {
    size_t n = strlen(tok);
    if (!n) return false;
    if (n == 1 && tok[0] == '*') return true;
    if (tok[n - 1] == '*') { // the start of its name
        const char* nm = g_api->actor_name(item);
        for (size_t i = 0; i + 1 < n; i++) {
            char a = nm[i], b = tok[i];
            if (!a) return false;
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) return false;
        }
        return true;
    }
    if (kind && fnv(tok, true) == kind) return true;
    if (g_api->actor_has_tag(item, tok)) return true;
    if (g_api->actor_class) {
        const char* c = g_api->actor_class(item);
        if (c && c[0] && ci_eq(c, tok)) return true;
    }
    return false;
}
static bool list_hit(const char* list, uint32_t item, uint32_t kind) {
    char tok[56];
    for (const char* p = list; p && *p;) {
        size_t n = 0;
        while (p[n] && p[n] != ';') n++;
        size_t a = 0, b = n;
        while (a < b && p[a] == ' ') a++;
        while (b > a && p[b - 1] == ' ') b--;
        if (b > a && b - a < sizeof tok) {
            memcpy(tok, p + a, b - a), tok[b - a] = 0;
            if (token_hit(tok, item, kind)) return true;
        }
        p += n;
        if (*p == ';') p++;
    }
    return false;
}
static bool accepts(const char* accept, const char* reject, uint32_t item, uint32_t kind) {
    bool acc = !accept[0] || list_hit(accept, item, kind);
    return acc && !(reject && reject[0] && list_hit(reject, item, kind));
}
static uint32_t kind_of(uint32_t item) {
    ConvItem* it = item_find(item);
    if (it) return g_ix[item_index(it)].kind;
    char k[56];
    gets(item, CONV_ITEM, "Kind", k, sizeof k);
    return k[0] ? fnv(k, true) : 0u;
}

// ----------------------------------------------------------------------------------------------------------------------
// Pieces: a belt's surface
static void piece_apply(uint32_t i) {
    ConvPiece* p = &g_p[i];
    PieceX* x = &g_px[i];
    float s = p->on ? p->speed : 0.0f, lin[3] = { 0, 0, 0 }, ang[3] = { 0, 0, 0 }, pivot[3] = { 0, 0, 0 };
    if (x->seg) {
        lin[0] = x->sdir[0] * s, lin[1] = x->sdir[1] * s, lin[2] = x->sdir[2] * s;
    } else if (x->radius != 0.0f) {
        const float up[3] = { 0, 0, 1 };
        float w = s / x->radius * DEG, au[3], cl[3] = { 0, x->radius, 0 }, cw[3];
        if (x->has_center) memcpy(cl, x->center, 12);
        mv(x->r, up, au), mv(x->r, cl, cw);
        ang[0] = au[0] * w, ang[1] = au[1] * w, ang[2] = au[2] * w;
        pivot[0] = x->loc[0] + cw[0], pivot[1] = x->loc[1] + cw[1], pivot[2] = x->loc[2] + cw[2];
    } else {
        float d[3];
        mv(x->r, x->dir, d);
        lin[0] = d[0] * s, lin[1] = d[1] * s, lin[2] = d[2] * s;
    }
    if (p->set && !memcmp(p->lin, lin, 12) && !memcmp(p->ang, ang, 12) && !memcmp(p->pivot, pivot, 12)) return;
    if (x->fail) return;
    bool ok = g_api->surface_motion(p->actor, lin, ang, pivot);
    if (!ok) {
        char t[160];
        snprintf(t, sizeof t, "%s: the surface of actor %u was not accepted (a still Static Mesh with a collider is needed); ignored", CONV_PLUGIN, p->actor);
        logf_(t);
        x->fail = 1, p->set = 0;
        return;
    }
    p->set = 1;
    memcpy(p->lin, lin, 12), memcpy(p->ang, ang, 12), memcpy(p->pivot, pivot, 12);
}
static uint32_t spawn_still(const char* mesh, const float at[3], const float rot[3], const float scale[3], const float rgb[3], const char* name) {
    if (g_nsp_struct >= sizeof g_sp_struct / sizeof g_sp_struct[0]) return 0u;
    uint32_t id = g_api->actor_spawn(mesh && mesh[0] ? mesh : NULL, RE_SHAPE_CUBE, at, rot, scale, rgb, 0.0f, name);
    if (id) g_sp_struct[g_nsp_struct++] = id;
    return id;
}
static void spawn_rails(const float loc[3], const float rot[3], const float r[9], float length, float width, float height, uint32_t* count) {
    static const float grey[3] = { 0.35f, 0.36f, 0.4f };
    for (int side = -1; side <= 1; side += 2) {
        if (g_stats.rails >= CONV_MAX_RAILS) {
            g_stats.dropped++;
            return;
        }
        float l[3] = { 0, (float)side * (width * 0.5f + 2.0f), height * 0.5f }, w[3], at[3], sc[3] = { length / 100.0f, 0.04f, height / 100.0f };
        char nm[48];
        mv(r, l, w);
        at[0] = loc[0] + w[0], at[1] = loc[1] + w[1], at[2] = loc[2] + w[2];
        snprintf(nm, sizeof nm, "CvRail%u", ++g_spawn_serial);
        if (spawn_still(NULL, at, rot, sc, grey, nm)) g_stats.rails++, (*count)++;
    }
}
static void piece_cfg(uint32_t i) {
    ConvPiece* p = &g_p[i];
    PieceX* x = &g_px[i];
    uint32_t a = p->actor;
    p->on = getb(a, CONV_BELT, "On", true), p->speed = getf(a, CONV_BELT, "Speed", 100.0f);
    float d[3] = { 1, 0, 0 };
    getv(a, CONV_BELT, "Direction", d);
    norm3(d, (const float[3]){ 1, 0, 0 });
    memcpy(x->dir, d, 12);
    x->radius = getf(a, CONV_BELT, "Turn Radius", 0.0f);
    float c[3] = { 0, 0, 0 };
    getv(a, CONV_BELT, "Turn Center", c);
    memcpy(x->center, c, 12), x->has_center = c[0] != 0.0f || c[1] != 0.0f || c[2] != 0.0f;
    x->width = getf(a, CONV_BELT, "Width", 60.0f), x->length = getf(a, CONV_BELT, "Length", 200.0f), x->rail_h = getf(a, CONV_BELT, "Rail Height", 0.0f);
    char line[56];
    gets(a, CONV_BELT, "Line", line, sizeof line);
    p->line_hash = line[0] ? fnv(line, true) : 0u;
    float rot[3] = { 0, 0, 0 };
    g_api->actor_rotation(a, rot), g_api->actor_location(a, x->loc);
    rot_mat(rot, x->r);
    piece_apply(i);
    if (x->rail_h > 0.0f && x->radius == 0.0f && !x->rails_done) {
        uint32_t n = 0;
        spawn_rails(x->loc, rot, x->r, x->length, x->width, x->rail_h, &n);
        x->rails_done = 1;
    }
}
static int piece_of_actor(uint32_t a) {
    for (uint32_t i = 0; i < g_np; i++)
        if (g_p[i].actor == a && !g_p[i].spline) return (int)i;
    return -1;
}
static int spline_of(uint32_t a) {
    for (uint32_t i = 0; i < g_nspl; i++)
        if (g_spl[i].actor == a) return (int)i;
    return -1;
}
static void build_spline(uint32_t actor) {
    if (g_nspl >= CONV_MAX_SPLINES) {
        g_stats.dropped++;
        return;
    }
    float p0[3], len = 0.0f;
    if (!g_api->spline_sample || !g_api->spline_sample(actor, 0.0f, p0, &len) || len < 1.0f) return;
    Spline* s = &g_spl[g_nspl++];
    memset(s, 0, sizeof *s);
    s->actor = actor, s->built = 1;
    char line[56], mesh[56];
    gets(actor, CONV_SPLINE, "Line", line, sizeof line), gets(actor, CONV_SPLINE, "Mesh", mesh, sizeof mesh);
    s->line_hash = line[0] ? fnv(line, true) : 0u;
    s->on = getb(actor, CONV_SPLINE, "On", true), s->speed = getf(actor, CONV_SPLINE, "Speed", 100.0f);
    float width = getf(actor, CONV_SPLINE, "Width", 60.0f), thick = getf(actor, CONV_SPLINE, "Thickness", 10.0f);
    float seg = getf(actor, CONV_SPLINE, "Segment", 50.0f), rail_h = getf(actor, CONV_SPLINE, "Rail Height", 0.0f);
    if (seg < 10.0f) seg = 10.0f;
    uint32_t n = (uint32_t)ceilf(len / seg - 1e-4f);
    if (n < 1u) n = 1u;
    if (n > CONV_MAX_SPLINE_SEGS) {
        char t[160];
        n = CONV_MAX_SPLINE_SEGS, seg = len / (float)n;
        snprintf(t, sizeof t, "%s: spline %u is long: its Segment grows to %.1f cm (at most %u segments)", CONV_PLUGIN, actor, seg, CONV_MAX_SPLINE_SEGS);
        logf_(t);
    }
    static const float grey[3] = { 0.16f, 0.17f, 0.19f };
    for (uint32_t k = 0; k < n; k++) {
        float d0 = seg * (float)k, d1 = seg * (float)(k + 1u), a[3], b[3], l;
        if (d1 > len) d1 = len;
        if (!g_api->spline_sample(actor, d0, a, &l) || !g_api->spline_sample(actor, d1, b, &l)) continue;
        float ch[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, cl = len3(ch);
        if (cl < 0.01f || g_np >= CONV_MAX_PIECES) {
            if (g_np >= CONV_MAX_PIECES) g_stats.dropped++;
            continue;
        }
        ch[0] /= cl, ch[1] /= cl, ch[2] /= cl;
        float rot[3] = { atan2f(ch[2], sqrtf(ch[0] * ch[0] + ch[1] * ch[1])) * DEG, atan2f(ch[1], ch[0]) * DEG, 0.0f }, r[9];
        float seg_len = cl + CONV_SEG_OVERLAP_CM, mid[3] = { (a[0] + b[0]) * 0.5f, (a[1] + b[1]) * 0.5f, (a[2] + b[2]) * 0.5f };
        float dn[3] = { 0, 0, -thick * 0.5f }, dw[3], at[3], sc[3] = { seg_len / 100.0f, width / 100.0f, thick / 100.0f };
        rot_mat(rot, r), mv(r, dn, dw);
        at[0] = mid[0] + dw[0], at[1] = mid[1] + dw[1], at[2] = mid[2] + dw[2];
        char nm[48];
        snprintf(nm, sizeof nm, "CvSeg%u", ++g_spawn_serial);
        uint32_t id = spawn_still(mesh, at, rot, sc, grey, nm);
        if (!id) continue;
        uint32_t pi = g_np++;
        memset(&g_p[pi], 0, sizeof g_p[pi]), memset(&g_px[pi], 0, sizeof g_px[pi]);
        g_p[pi].actor = id, g_p[pi].spline = actor, g_p[pi].line_hash = s->line_hash, g_p[pi].on = s->on, g_p[pi].speed = s->speed;
        g_px[pi].seg = 1, memcpy(g_px[pi].sdir, ch, 12), memcpy(g_px[pi].ctr, mid, 12), memcpy(g_px[pi].loc, at, 12), memcpy(g_px[pi].r, r, sizeof r);
        s->seg[s->nseg++] = (uint16_t)pi;
        g_stats.segments++;
        piece_apply(pi);
        if (rail_h > 0.0f) {
            uint32_t cnt = 0;
            float top[3] = { mid[0], mid[1], mid[2] };
            spawn_rails(top, rot, r, seg_len, width, rail_h, &cnt);
        }
    }
    g_stats.splines++;
}
// the belts and the splines in the level now (every 30 frames and at Play's start): new ones made, gone ones dropped
static void reconcile(void) {
    static uint32_t tmp[CONV_MAX_PIECES];
    uint32_t n = g_api->component_actors(CONV_BELT, tmp, CONV_MAX_PIECES), total = n;
    if (n > CONV_MAX_PIECES) n = CONV_MAX_PIECES;
    for (uint32_t k = 0; k < n; k++) {
        if (piece_of_actor(tmp[k]) >= 0) continue;
        if (g_np >= CONV_MAX_PIECES) {
            g_stats.dropped++;
            break;
        }
        uint32_t pi = g_np++;
        memset(&g_p[pi], 0, sizeof g_p[pi]), memset(&g_px[pi], 0, sizeof g_px[pi]);
        g_p[pi].actor = tmp[k];
        piece_cfg(pi);
    }
    (void)total;
    n = g_api->component_actors(CONV_SPLINE, tmp, CONV_MAX_SPLINES);
    if (n > CONV_MAX_SPLINES) n = CONV_MAX_SPLINES;
    for (uint32_t k = 0; k < n; k++)
        if (spline_of(tmp[k]) < 0) build_spline(tmp[k]);
    n = g_api->component_actors(CONV_FILTER, tmp, CONV_MAX_FILTERS);
    if (n > CONV_MAX_FILTERS) n = CONV_MAX_FILTERS;
    for (uint32_t k = 0; k < n; k++) {
        bool have = false;
        for (uint32_t i = 0; i < g_nf && !have; i++) have = g_f[i].actor == tmp[k];
        if (!have && g_nf < CONV_MAX_FILTERS) memset(&g_f[g_nf], 0, sizeof g_f[0]), g_f[g_nf++].actor = tmp[k];
    }
    n = g_api->component_actors(CONV_MACHINE, tmp, CONV_MAX_MACHINES);
    if (n > CONV_MAX_MACHINES) n = CONV_MAX_MACHINES;
    for (uint32_t k = 0; k < n; k++) {
        bool have = false;
        for (uint32_t i = 0; i < g_nm && !have; i++) have = g_m[i].actor == tmp[k];
        if (!have && g_nm < CONV_MAX_MACHINES) {
            memset(&g_m[g_nm], 0, sizeof g_m[0]), memset(&g_mx[g_nm], 0, sizeof g_mx[0]);
            g_m[g_nm++].actor = tmp[k];
        }
    }
    // the items that declare themselves (Conveyor Item): tracked from the start, so a hopper takes what fell in it
    n = g_api->component_actors(CONV_ITEM, tmp, CONV_MAX_PIECES);
    if (n > CONV_MAX_PIECES) n = CONV_MAX_PIECES;
    for (uint32_t k = 0; k < n; k++) {
        ConvItem* it = item_add(tmp[k]);
        if (it) g_ix[item_index(it)].pinned = 1;
    }
}

// ----------------------------------------------------------------------------------------------------------------------
// Filters
static void filter_cfg(uint32_t i) {
    Filter* f = &g_f[i];
    uint32_t a = f->actor;
    f->on = getb(a, CONV_FILTER, "On", true);
    gets(a, CONV_FILTER, "Accept", f->accept, sizeof f->accept), gets(a, CONV_FILTER, "Reject", f->reject, sizeof f->reject);
    f->mode = (uint8_t)getf(a, CONV_FILTER, "Mode", 1.0f);
    float z[3] = { 50, 50, 40 }, pd[3] = { 0, 1, 0 }, rot[3] = { 0, 0, 0 };
    getv(a, CONV_FILTER, "Zone", z), getv(a, CONV_FILTER, "Push Direction", pd);
    memcpy(f->half, z, 12);
    norm3(pd, (const float[3]){ 0, 1, 0 });
    f->push_speed = getf(a, CONV_FILTER, "Push Speed", 150.0f), f->divert = getactor(a, CONV_FILTER, "Divert Onto");
    g_api->actor_rotation(a, rot), g_api->actor_location(a, f->c);
    rot_mat(rot, f->r);
    mv(f->r, pd, f->push_dir);
    f->rad2 = z[0] * z[0] + z[1] * z[1] + z[2] * z[2];
}
static bool in_box(const float p[3], const float c[3], const float r[9], const float half[3]) {
    float d[3] = { p[0] - c[0], p[1] - c[1], p[2] - c[2] }, l[3];
    mtv(r, d, l);
    return fabsf(l[0]) <= half[0] && fabsf(l[1]) <= half[1] && fabsf(l[2]) <= half[2];
}
static void item_release(uint32_t idx) {
    ConvItem* it = &g_it[idx];
    if (it->state == CONV_ITEM_HELD) g_api->surface_hold(it->actor, false);
    it->state = CONV_ITEM_OFF, it->timer = 0.0f, it->filter = NONE16;
}
static void filter_enter(uint32_t fi, uint32_t idx) {
    Filter* f = &g_f[fi];
    ConvItem* it = &g_it[idx];
    bool acc = accepts(f->accept, f->reject, it->actor, g_ix[idx].kind);
    RePluginValue v[3];
    put_actor(&v[0], f->actor), put_actor(&v[1], it->actor), memset(&v[2], 0, sizeof v[2]), v[2].v[0] = acc ? 1.0f : 0.0f;
    fire(CONV_EV_FILTER, f->actor, it->actor, v, 3);
    if (acc || !f->on) return;
    if (f->mode == CONV_MODE_STOP) {
        if (g_api->surface_hold(it->actor, true)) it->state = CONV_ITEM_HELD, it->filter = (uint16_t)fi, it->timer = 0.0f;
    } else if (f->mode == CONV_MODE_DIVERT && f->divert) {
        it->state = CONV_ITEM_DIVERTING, it->filter = (uint16_t)fi, it->timer = 0.0f;
    }
}
static bool piece_belongs(uint32_t pi, uint32_t target) { return pi < g_np && (g_p[pi].actor == target || g_p[pi].spline == target); }

// ----------------------------------------------------------------------------------------------------------------------
// Machines
static void mach_cfg(uint32_t i) {
    ConvMachine* m = &g_m[i];
    MachX* x = &g_mx[i];
    uint32_t a = m->actor;
    float rot[3] = { 0, 0, 0 };
    x->on = getb(a, CONV_MACHINE, "On", true);
    gets(a, CONV_MACHINE, "Accept", x->accept, sizeof x->accept), gets(a, CONV_MACHINE, "Output Mesh", x->mesh, sizeof x->mesh);
    x->capacity = (int)getf(a, CONV_MACHINE, "Capacity", 1.0f);
    if (x->capacity < 0) x->capacity = 0;
    if (x->capacity > (int)CONV_MACHINE_HELD_MAX) x->capacity = (int)CONV_MACHINE_HELD_MAX;
    x->process = getf(a, CONV_MACHINE, "Process Seconds", 2.0f), x->mass = getf(a, CONV_MACHINE, "Output Mass", 10.0f);
    getv(a, CONV_MACHINE, "Intake", x->intake), getv(a, CONV_MACHINE, "Outlet", x->outlet);
    float h[3] = { 40, 40, 40 };
    getv(a, CONV_MACHINE, "Intake Size", h);
    memcpy(x->half, h, 12);
    x->out_belt = getactor(a, CONV_MACHINE, "Output Belt"), x->hide = getb(a, CONV_MACHINE, "Hide Inside", true);
    g_api->actor_rotation(a, rot), g_api->actor_location(a, x->c);
    rot_mat(rot, x->r);
    {
        float w[3];
        mv(x->r, x->intake, w);
        x->ic[0] = x->c[0] + w[0], x->ic[1] = x->c[1] + w[1], x->ic[2] = x->c[2] + w[2];
        x->rad2 = h[0] * h[0] + h[1] * h[1] + h[2] * h[2];
    }
}
static void mach_world(const MachX* x, const float local[3], float out[3]) {
    float w[3];
    mv(x->r, local, w);
    out[0] = x->c[0] + w[0], out[1] = x->c[1] + w[1], out[2] = x->c[2] + w[2];
}
static void belt_velocity(uint32_t belt, const float p[3], float v[3]) {
    v[0] = v[1] = v[2] = 0.0f;
    int pi = -1;
    int si = spline_of(belt);
    if (si >= 0) {
        float best = 1e30f;
        for (uint32_t k = 0; k < g_spl[si].nseg; k++) {
            const float* c = g_px[g_spl[si].seg[k]].ctr;
            float d = (c[0] - p[0]) * (c[0] - p[0]) + (c[1] - p[1]) * (c[1] - p[1]) + (c[2] - p[2]) * (c[2] - p[2]);
            if (d < best) best = d, pi = (int)g_spl[si].seg[k];
        }
    } else pi = piece_of_actor(belt);
    if (pi < 0) return;
    const ConvPiece* q = &g_p[pi];
    float r[3] = { p[0] - q->pivot[0], p[1] - q->pivot[1], p[2] - q->pivot[2] };
    const float w[3] = { q->ang[0] * RAD, q->ang[1] * RAD, q->ang[2] * RAD };
    v[0] = q->lin[0] + w[1] * r[2] - w[2] * r[1], v[1] = q->lin[1] + w[2] * r[0] - w[0] * r[2], v[2] = q->lin[2] + w[0] * r[1] - w[1] * r[0];
}
static bool outlet_clear(uint32_t mi, const float outp[3]) {
    ConvMachine* m = &g_m[mi];
    float p[3];
    if (!m->last_out) return true;
    if (!g_api->actor_valid(m->last_out) || !g_api->actor_location(m->last_out, p)) return m->last_out = 0, true;
    float d2 = (p[0] - outp[0]) * (p[0] - outp[0]) + (p[1] - outp[1]) * (p[1] - outp[1]) + (p[2] - outp[2]) * (p[2] - outp[2]);
    return d2 >= CONV_OUTLET_CLEAR_CM * CONV_OUTLET_CLEAR_CM;
}
static void give_belt_speed(uint32_t item, uint32_t belt, const float at[3]) {
    float v[3];
    if (!belt) return;
    belt_velocity(belt, at, v);
    if (v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f) g_api->physics_impulse(item, v);
}
static uint32_t spawn_item(const char* mesh, const float at[3], float mass) {
    int shape = -1;
    if (ci_eq(mesh, "cube")) shape = RE_SHAPE_CUBE;
    else if (ci_eq(mesh, "sphere")) shape = RE_SHAPE_SPHERE;
    else if (ci_eq(mesh, "cylinder")) shape = RE_SHAPE_CYLINDER;
    char nm[48];
    snprintf(nm, sizeof nm, "CvItem%u", ++g_spawn_serial);
    const float rot[3] = { 0, 0, 0 }, sc_basic[3] = { 0.3f, 0.3f, 0.3f }, sc_mesh[3] = { 1, 1, 1 }, rgb[3] = { 0.8f, 0.55f, 0.2f };
    uint32_t id = g_api->actor_spawn(shape < 0 ? mesh : NULL, shape < 0 ? RE_SHAPE_CUBE : shape, at, rot, shape < 0 ? sc_mesh : sc_basic, rgb, mass > 0.0f ? mass : 1.0f, nm);
    if (!id) return 0u;
    g_sp_out[g_nsp_out_total++ % CONV_MAX_ITEMS] = id;
    ConvItem* it = item_add(id);
    if (it) it->state = CONV_ITEM_OFF;
    return id;
}
// a held item taken (its physics off, hidden, kept at the Intake); no checks: the callers did them
static void machine_take(uint32_t mi, ConvItem* it) {
    ConvMachine* m = &g_m[mi];
    MachX* x = &g_mx[mi];
    float at[3];
    uint32_t idx = item_index(it);
    if (it->state == CONV_ITEM_HELD) g_api->surface_hold(it->actor, false);
    g_api->actor_simulate(it->actor, false);
    if (x->hide) g_api->actor_set_hidden(it->actor, true);
    mach_world(x, x->intake, at);
    g_api->actor_set_location(it->actor, at);
    it->state = CONV_ITEM_INSIDE, it->machine = (uint16_t)mi, it->timer = 0.0f, it->filter = NONE16, it->in_zone = NONE16;
    (void)idx;
    m->held[m->held_n++] = it->actor;
    RePluginValue v[2];
    put_actor(&v[0], m->actor), put_actor(&v[1], it->actor);
    fire(CONV_EV_RECEIVED, m->actor, it->actor, v, 2);
}
static bool machine_room(uint32_t mi) { return g_m[mi].held_n < (uint32_t)g_mx[mi].capacity && g_mx[mi].on; }
static void machine_pop(uint32_t mi) {
    ConvMachine* m = &g_m[mi];
    for (uint32_t k = 1; k < m->held_n; k++) m->held[k - 1] = m->held[k];
    if (m->held_n) m->held[--m->held_n] = 0;
}
static bool machine_output(uint32_t mi) {
    ConvMachine* m = &g_m[mi];
    MachX* x = &g_mx[mi];
    if (!m->held_n) return false;
    float outp[3];
    mach_world(x, x->outlet, outp);
    uint32_t a = m->held[0];
    ConvItem* it = item_find(a);
    machine_pop(mi);
    if (!it || !g_api->actor_valid(a)) {
        if (it) item_free(item_index(it));
        return false;
    }
    if (x->mesh[0] == '-' && !x->mesh[1]) { // a sink
        g_api->actor_destroy(a);
        item_free(item_index(it));
        return true;
    }
    RePluginValue v[2];
    put_actor(&v[0], m->actor);
    if (!x->mesh[0]) { // the same item
        g_api->actor_set_location(a, outp);
        g_api->actor_simulate(a, true);
        g_api->actor_set_hidden(a, false);
        give_belt_speed(a, x->out_belt, outp);
        it->state = CONV_ITEM_OFF, it->timer = 0.0f, it->machine = NONE16, it->in_zone = NONE16;
        g_ix[item_index(it)].no_m = (uint16_t)mi, g_ix[item_index(it)].no_t = 1.0f;
        m->last_out = a;
        put_actor(&v[1], a);
    } else { // a new one of Output Mesh, the taken destroyed
        g_api->actor_destroy(a);
        item_free(item_index(it));
        uint32_t id = spawn_item(x->mesh, outp, x->mass);
        if (!id) return true;
        give_belt_speed(id, x->out_belt, outp);
        m->last_out = id;
        put_actor(&v[1], id);
        ConvItem* ni = item_find(id);
        if (ni) g_ix[item_index(ni)].no_m = (uint16_t)mi, g_ix[item_index(ni)].no_t = 1.0f;
    }
    fire(CONV_EV_OUTPUT, m->actor, re_value_actor(&v[1]), v, 2);
    return true;
}
static void machine_eject_all(uint32_t mi) { // a load: what is inside goes back to the world where it is
    ConvMachine* m = &g_m[mi];
    for (uint32_t k = 0; k < m->held_n; k++) {
        ConvItem* it = item_find(m->held[k]);
        if (!g_api->actor_valid(m->held[k])) continue;
        g_api->actor_simulate(m->held[k], true), g_api->actor_set_hidden(m->held[k], false);
        if (it) it->state = CONV_ITEM_OFF, it->machine = NONE16, it->timer = 0.0f;
    }
    memset(m->held, 0, sizeof m->held), m->held_n = 0, m->progress = 0.0f;
}
static void machines_step(float dt) {
    for (uint32_t i = 0; i < g_nm; i++) {
        ConvMachine* m = &g_m[i];
        MachX* x = &g_mx[i];
        if (!g_api->actor_valid(m->actor)) continue;
        if ((g_frame + i) % 5u == 0u || g_frame < 3u) mach_cfg(i);
        for (uint32_t k = 0; k < m->held_n;) { // a held item destroyed by someone else
            if (!g_api->actor_valid(m->held[k])) {
                ConvItem* it = item_find(m->held[k]);
                if (it) item_free(item_index(it));
                for (uint32_t j = k + 1; j < m->held_n; j++) m->held[j - 1] = m->held[j];
                m->held[--m->held_n] = 0;
            } else k++;
        }
        float outp[3];
        mach_world(x, x->outlet, outp);
        if (!x->on) continue;
        if (x->capacity == 0) { // a spawner
            if (x->mesh[0] && !(x->mesh[0] == '-' && !x->mesh[1]) && x->process > 0.0f) {
                m->spawn_timer += dt;
                if (m->spawn_timer >= x->process && outlet_clear(i, outp)) {
                    m->spawn_timer -= x->process;
                    if (m->spawn_timer > x->process) m->spawn_timer = 0.0f;
                    uint32_t id = spawn_item(x->mesh, outp, x->mass);
                    if (id) {
                        give_belt_speed(id, x->out_belt, outp);
                        m->last_out = id;
                        RePluginValue v[2];
                        put_actor(&v[0], m->actor), put_actor(&v[1], id);
                        fire(CONV_EV_OUTPUT, m->actor, id, v, 2);
                    }
                }
            }
            continue;
        }
        for (uint32_t k = 0; k < m->held_n; k++) {
            ConvItem* it = item_find(m->held[k]);
            if (it) it->timer += dt;
        }
        ConvItem* first = m->held_n ? item_find(m->held[0]) : NULL;
        m->progress = first && x->process > 0.0f ? (first->timer / x->process > 1.0f ? 1.0f : first->timer / x->process) : 0.0f;
        x->busy = m->held_n > 0;
        if (first && x->process >= 0.0f && first->timer >= x->process && outlet_clear(i, outp)) machine_output(i);
    }
}

// ----------------------------------------------------------------------------------------------------------------------
// The items, every frame
static void items_step(float dt) {
    // 1. the riders of every piece (one call each)
    uint32_t buf[CONV_RIDERS_PER_PIECE];
    for (uint32_t pi = 0; pi < g_np; pi++) {
        ConvPiece* p = &g_p[pi];
        if (!p->actor || !p->set) {
            p->riders = 0;
            continue;
        }
        uint32_t n = g_api->surface_riders(p->actor, buf, CONV_RIDERS_PER_PIECE);
        p->riders = n;
        if (n > CONV_RIDERS_PER_PIECE) g_stats.dropped += n - CONV_RIDERS_PER_PIECE, n = CONV_RIDERS_PER_PIECE;
        for (uint32_t k = 0; k < n; k++) {
            ConvItem* it = item_add(buf[k]);
            if (!it) continue;
            g_ix[item_index(it)].seen = g_frame, it->piece = (uint16_t)pi;
        }
    }
    // 2. each tracked item: its state, the filters' zones, the machines' intakes
    for (uint32_t idx = 0; idx < g_hi; idx++) {
        ConvItem* it = &g_it[idx];
        ItemX* ix = &g_ix[idx];
        if (!it->actor) continue;
        // a free-moving item (riding, off, fallen) is looked at every 2nd frame (its timers get 2 dt): the cost
        const bool slow = it->state == CONV_ITEM_RIDING || it->state == CONV_ITEM_OFF || it->state == CONV_ITEM_FELL;
        if (slow && ((idx ^ g_frame) & 1u)) continue;
        const float dti = slow ? dt * 2.0f : dt;
        if (!g_api->actor_valid(it->actor)) {
                if (it->state == CONV_ITEM_INSIDE && it->machine < g_nm) {
                ConvMachine* m = &g_m[it->machine];
                for (uint32_t k = 0; k < m->held_n; k++)
                    if (m->held[k] == it->actor) {
                        for (uint32_t j = k + 1; j < m->held_n; j++) m->held[j - 1] = m->held[j];
                        m->held[--m->held_n] = 0;
                        break;
                    }
            }
            item_free(idx);
            continue;
        }
        if (ix->no_t > 0.0f) ix->no_t -= dti;
        if (it->state == CONV_ITEM_INSIDE) continue;
        bool seen = ix->seen == g_frame;
        if (it->state == CONV_ITEM_HELD) {
            Filter* f = it->filter < g_nf ? &g_f[it->filter] : NULL;
            if (!f || !f->on || f->mode != CONV_MODE_STOP || !g_api->actor_valid(f->actor)) item_release(idx);
            continue;
        }
        float loc[3];
        if (!g_api->actor_location(it->actor, loc)) continue;
        if (it->state == CONV_ITEM_DIVERTING) {
            Filter* f = it->filter < g_nf ? &g_f[it->filter] : NULL;
            it->timer += dti;
            if (!f || (seen && piece_belongs(it->piece, f->divert)) || it->timer > CONV_DIVERT_TIMEOUT_S) {
                it->state = seen ? CONV_ITEM_RIDING : CONV_ITEM_OFF, it->timer = 0.0f, it->filter = NONE16;
                continue;
            }
            float v[3] = { 0, 0, 0 };
            g_api->actor_velocity(it->actor, v);
            float vp = v[0] * f->push_dir[0] + v[1] * f->push_dir[1] + v[2] * f->push_dir[2], need = f->push_speed - vp, imp = CONV_PUSH_ACCEL * dti;
            if (need > 0.0f) {
                if (imp > need) imp = need;
                const float push[3] = { f->push_dir[0] * imp, f->push_dir[1] * imp, f->push_dir[2] * imp };
                g_api->physics_impulse(it->actor, push);
            }
            continue;
        }
        if (seen) {
            if (it->state == CONV_ITEM_FELL) {
                const ConvPiece* p = it->piece < g_np ? &g_p[it->piece] : NULL;
                RePluginValue v[2];
                put_actor(&v[0], it->actor), put_actor(&v[1], p ? (p->spline ? p->spline : p->actor) : 0u);
                fire(CONV_EV_ENTERED, re_value_actor(&v[1]), it->actor, v, 2);
            }
            it->state = CONV_ITEM_RIDING, it->timer = 0.0f;
        } else if (it->state == CONV_ITEM_RIDING) {
            it->state = CONV_ITEM_OFF, it->timer = 0.0f;
        }
        // the machines' intakes (a riding item too: it can be carried into the box; its first contact takes it)
        bool taken = false;
        for (uint32_t mi = 0; mi < g_nm && !taken; mi++) {
            MachX* x = &g_mx[mi];
            if (x->capacity <= 0 || !x->on || !machine_room(mi) || (ix->no_m == mi && ix->no_t > 0.0f)) continue;
            float dx = loc[0] - x->ic[0], dy = loc[1] - x->ic[1], dz = loc[2] - x->ic[2];
            if (dx * dx + dy * dy + dz * dz > x->rad2 || !in_box(loc, x->ic, x->r, x->half) || !accepts(x->accept, "", it->actor, ix->kind)) continue;
            machine_take(mi, it);
            taken = true;
        }
        if (taken) continue;
        if (it->state == CONV_ITEM_OFF) {
            it->timer += dti;
            if (it->timer >= CONV_FALL_GRACE_S) {
                const ConvPiece* p = it->piece < g_np ? &g_p[it->piece] : NULL;
                if (p) {
                    RePluginValue v[3];
                    put_actor(&v[0], it->actor), put_actor(&v[1], p->spline ? p->spline : p->actor), memset(&v[2], 0, sizeof v[2]);
                    memcpy(v[2].v, loc, 12);
                    fire(CONV_EV_FELL, p->spline ? p->spline : p->actor, it->actor, v, 3);
                }
                it->state = CONV_ITEM_FELL, it->timer = 0.0f;
            }
        } else if (it->state == CONV_ITEM_FELL) {
            it->timer += dti;
            if (!ix->pinned && it->timer > 5.0f) {
                item_free(idx);
                continue;
            }
        }
        // the filters' zones (an item on a belt)
        if (it->state == CONV_ITEM_RIDING) {
            uint16_t zone = NONE16;
            for (uint32_t fi = 0; fi < g_nf; fi++) {
                const Filter* f = &g_f[fi];
                float dx = loc[0] - f->c[0], dy = loc[1] - f->c[1], dz = loc[2] - f->c[2];
                if (dx * dx + dy * dy + dz * dz > f->rad2) continue;
                if (in_box(loc, f->c, f->r, f->half)) {
                    zone = (uint16_t)fi;
                    break;
                }
            }
            if (zone == NONE16 && it->in_zone < g_nf) { // leaving takes 10 cm more than entering (an item jittering at the edge fires once)
                const Filter* f = &g_f[it->in_zone];
                const float wide[3] = { f->half[0] + 10.0f, f->half[1] + 10.0f, f->half[2] + 10.0f };
                if (in_box(loc, f->c, f->r, wide)) zone = it->in_zone;
            }
            if (zone != it->in_zone) {
                it->in_zone = zone;
                if (zone != NONE16) filter_enter(zone, idx);
            }
        }
    }
}

// ----------------------------------------------------------------------------------------------------------------------
// Play's start and end
static void play_begin(void) {
    memset(g_p, 0, sizeof g_p), memset(g_px, 0, sizeof g_px), memset(g_spl, 0, sizeof g_spl), memset(g_f, 0, sizeof g_f);
    memset(g_m, 0, sizeof g_m), memset(g_mx, 0, sizeof g_mx), memset(g_it, 0, sizeof g_it), memset(g_ix, 0, sizeof g_ix);
    memset(g_hash, 0, sizeof g_hash), memset(g_free, 0, sizeof g_free), memset(g_sp_struct, 0, sizeof g_sp_struct), memset(g_sp_out, 0, sizeof g_sp_out);
    g_np = g_nspl = g_nf = g_nm = g_nfree = g_hi = g_nitems = g_nsp_struct = g_nsp_out_total = 0;
    memset(&g_stats, 0, sizeof g_stats);
    g_frame = 0, g_warned_client = false;
}
static void play_end(void) {
    for (uint32_t i = 0; i < g_nsp_struct; i++)
        if (g_api->actor_valid(g_sp_struct[i])) g_api->actor_destroy(g_sp_struct[i]);
    uint32_t n = g_nsp_out_total < CONV_MAX_ITEMS ? g_nsp_out_total : CONV_MAX_ITEMS;
    for (uint32_t i = 0; i < n; i++)
        if (g_api->actor_valid(g_sp_out[i])) g_api->actor_destroy(g_sp_out[i]);
    for (uint32_t i = 0; i < g_np; i++)
        if (g_p[i].set) g_api->surface_motion(g_p[i].actor, NULL, NULL, NULL);
    play_begin();
}
static void belts_step(void) {
    for (uint32_t i = 0; i < g_np; i++) {
        ConvPiece* p = &g_p[i];
        if (!p->actor || p->spline) continue;
        if (!g_api->actor_valid(p->actor)) {
            p->actor = 0;
            continue;
        }
        if ((g_frame + i) % 30u == 0u) {
            piece_cfg(i);
            continue;
        }
        if ((g_frame + i) % 3u != 0u) continue; // (On and Speed read every 3rd frame, staggered: the cost per frame)
        bool on = getb(p->actor, CONV_BELT, "On", p->on);
        float s = getf(p->actor, CONV_BELT, "Speed", p->speed);
        if (on != (p->on != 0) || s != p->speed) p->on = on, p->speed = s, piece_apply(i);
    }
    for (uint32_t si = 0; si < g_nspl; si++) {
        Spline* s = &g_spl[si];
        bool on = getb(s->actor, CONV_SPLINE, "On", s->on);
        float sp = getf(s->actor, CONV_SPLINE, "Speed", s->speed);
        if (on == (s->on != 0) && sp == s->speed) continue;
        s->on = on, s->speed = sp;
        for (uint32_t k = 0; k < s->nseg; k++) g_p[s->seg[k]].on = on, g_p[s->seg[k]].speed = sp, piece_apply(s->seg[k]);
    }
    for (uint32_t i = 0; i < g_nf; i++)
        if ((g_frame + i) % 10u == 0u || g_frame < 3u) filter_cfg(i);
}
static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (playing != g_playing) {
        if (playing) play_begin();
        else play_end();
        g_playing = playing;
    }
    if (!playing) return;
    double t0 = g_api->time_seconds();
    g_client = g_api->net_role && g_api->net_role() == 2;
    g_frame++;
    if (g_frame == 1u || g_frame % 30u == 0u) reconcile();
    belts_step();
    if (!g_client) {
        items_step(dt);
        machines_step(dt);
    } else {
        for (uint32_t i = 0; i < g_nm; i++) // only the machines' shown state needs no step
            if (g_frame % 30u == 1u) mach_cfg(i);
    }
    uint32_t live = 0;
    for (uint32_t i = 0; i < g_np; i++) live += g_p[i].actor != 0;
    g_stats.pieces = live, g_stats.items = g_nitems, g_stats.filters = g_nf, g_stats.machines = g_nm;
    g_stats.tick_ms = (g_api->time_seconds() - t0) * 1000.0;
    if (g_stats.tick_ms > g_stats.tick_ms_peak) g_stats.tick_ms_peak = g_stats.tick_ms;
}

// ----------------------------------------------------------------------------------------------------------------------
// Nodes. A client's deciding callables do nothing and log once
static bool client_refuses(const char* what) {
    if (!g_api->net_role || g_api->net_role() != 2) return false;
    if (!g_warned_client) {
        char t[160];
        snprintf(t, sizeof t, "%s: %s does nothing on a client: ask the server with a Run on Server event", CONV_PLUGIN, what);
        logf_(t), g_warned_client = true;
    }
    return true;
}
static const char* belt_comp(uint32_t a) {
    RePluginValue v;
    if (g_api->component_get(a, CONV_BELT, "On", &v)) return CONV_BELT;
    if (g_api->component_get(a, CONV_SPLINE, "On", &v)) return CONV_SPLINE;
    return NULL;
}
static void n_set(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)out, (void)u;
    if (client_refuses("Set Conveyor")) return;
    uint32_t a = re_value_actor(&in[0]);
    const char* c = belt_comp(a);
    if (!c) return;
    setf(a, c, "On", in[1].v[0] > 0.5f ? 1.0f : 0.0f), setf(a, c, "Speed", in[2].v[0]);
}
static void n_set_line(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    if (client_refuses("Set Conveyor Line")) return;
    uint32_t h = fnv(re_value_string(&in[0]), true), n = 0;
    if (!g_playing) return;
    for (uint32_t i = 0; i < g_np; i++)
        if (g_p[i].actor && !g_p[i].spline && g_p[i].line_hash == h && h) setf(g_p[i].actor, CONV_BELT, "On", in[1].v[0] > 0.5f ? 1.0f : 0.0f), setf(g_p[i].actor, CONV_BELT, "Speed", in[2].v[0]), n++;
    for (uint32_t i = 0; i < g_nspl; i++)
        if (g_spl[i].line_hash == h && h) setf(g_spl[i].actor, CONV_SPLINE, "On", in[1].v[0] > 0.5f ? 1.0f : 0.0f), setf(g_spl[i].actor, CONV_SPLINE, "Speed", in[2].v[0]), n++;
    out[0].v[0] = (float)n;
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t a = re_value_actor(&in[0]);
    const char* c = belt_comp(a);
    if (!c) return;
    out[0].v[0] = getb(a, c, "On", false) ? 1.0f : 0.0f, out[1].v[0] = getf(a, c, "Speed", 0.0f);
    uint32_t n = 0;
    int si = spline_of(a);
    if (si >= 0)
        for (uint32_t k = 0; k < g_spl[si].nseg; k++) n += g_p[g_spl[si].seg[k]].riders;
    else {
        int pi = piece_of_actor(a);
        if (pi >= 0) n = g_p[pi].riders;
    }
    out[2].v[0] = (float)n;
}
static void n_get_item(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    uint32_t a = re_value_actor(&in[0]), want = in[1].v[0] > 0.0f ? (uint32_t)in[1].v[0] : 0u, seen = 0, buf[CONV_RIDERS_PER_PIECE];
    int si = spline_of(a), pi = si >= 0 ? -1 : piece_of_actor(a);
    uint32_t first = si >= 0 ? 0u : (uint32_t)(pi < 0 ? 0 : pi), count = si >= 0 ? g_spl[si].nseg : (pi >= 0 ? 1u : 0u);
    for (uint32_t k = 0; k < count; k++) {
        uint32_t piece = si >= 0 ? g_spl[si].seg[k] : first;
        uint32_t n = g_api->surface_riders(g_p[piece].actor, buf, CONV_RIDERS_PER_PIECE);
        for (uint32_t j = 0; j < n && j < CONV_RIDERS_PER_PIECE; j++, seen++)
            if (seen == want) re_value_set_actor(&out[0], buf[j]);
        if (n > CONV_RIDERS_PER_PIECE) seen += n - CONV_RIDERS_PER_PIECE;
    }
    out[1].v[0] = (float)seen;
}
static int filter_of(uint32_t a) {
    for (uint32_t i = 0; i < g_nf; i++)
        if (g_f[i].actor == a) return (int)i;
    if (g_nf < CONV_MAX_FILTERS && g_api->component_get(a, CONV_FILTER, "On", &(RePluginValue){ { 0 } })) {
        memset(&g_f[g_nf], 0, sizeof g_f[0]), g_f[g_nf].actor = a;
        filter_cfg(g_nf);
        return (int)g_nf++;
    }
    return -1;
}
static void n_set_filter(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)out, (void)u;
    if (client_refuses("Set Conveyor Filter")) return;
    uint32_t a = re_value_actor(&in[0]);
    g_api->component_set(a, CONV_FILTER, "Accept", &in[1]), g_api->component_set(a, CONV_FILTER, "Reject", &in[2]);
    setf(a, CONV_FILTER, "Mode", in[3].v[0]);
    int fi = filter_of(a);
    if (fi >= 0) filter_cfg((uint32_t)fi);
}
static void n_accepted(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    int fi = filter_of(re_value_actor(&in[0]));
    uint32_t item = re_value_actor(&in[1]);
    if (fi < 0 || !g_api->actor_valid(item)) return;
    out[0].v[0] = accepts(g_f[fi].accept, g_f[fi].reject, item, kind_of(item)) ? 1.0f : 0.0f;
}
static void n_release_filtered(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    if (client_refuses("Release Filtered Item")) return;
    int fi = filter_of(re_value_actor(&in[0]));
    for (uint32_t idx = 0; fi >= 0 && idx < g_hi; idx++)
        if (g_it[idx].actor && g_it[idx].state == CONV_ITEM_HELD && g_it[idx].filter == (uint16_t)fi) {
            re_value_set_actor(&out[0], g_it[idx].actor);
            item_release(idx);
            g_it[idx].in_zone = (uint16_t)fi; // (it does not stop again in this zone)
            return;
        }
}
static int machine_of(uint32_t a) {
    for (uint32_t i = 0; i < g_nm; i++)
        if (g_m[i].actor == a) return (int)i;
    if (g_nm < CONV_MAX_MACHINES && g_api->component_get(a, CONV_MACHINE, "On", &(RePluginValue){ { 0 } })) {
        memset(&g_m[g_nm], 0, sizeof g_m[0]), memset(&g_mx[g_nm], 0, sizeof g_mx[0]);
        g_m[g_nm].actor = a;
        mach_cfg(g_nm);
        return (int)g_nm++;
    }
    return -1;
}
static void n_feed(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    if (client_refuses("Conveyor Machine Feed")) return;
    int mi = machine_of(re_value_actor(&in[0]));
    uint32_t a = re_value_actor(&in[1]);
    if (mi < 0 || !g_playing || !g_api->actor_valid(a)) return;
    mach_cfg((uint32_t)mi);
    ConvItem* it = item_add(a);
    if (!it || it->state == CONV_ITEM_INSIDE || !machine_room((uint32_t)mi) || g_mx[mi].capacity <= 0 || !accepts(g_mx[mi].accept, "", a, g_ix[item_index(it)].kind)) return;
    machine_take((uint32_t)mi, it);
    out[0].v[0] = 1.0f;
}
static void n_release(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    if (client_refuses("Conveyor Machine Release")) return;
    int mi = machine_of(re_value_actor(&in[0]));
    if (mi < 0 || !g_m[mi].held_n) return;
    uint32_t a = g_m[mi].held[0];
    if (machine_output((uint32_t)mi)) re_value_set_actor(&out[0], g_m[mi].last_out ? g_m[mi].last_out : a);
}
static void n_get_machine(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)u;
    int mi = machine_of(re_value_actor(&in[0]));
    if (mi < 0) return;
    out[0].v[0] = (float)g_m[mi].held_n, out[1].v[0] = g_m[mi].progress, out[2].v[0] = g_mx[mi].busy ? 1.0f : 0.0f;
}
static void n_stats(const RePluginValue* in, RePluginValue* out, void* u) {
    (void)in, (void)u;
    out[0].v[0] = (float)g_stats.pieces, out[1].v[0] = (float)g_stats.items, out[2].v[0] = (float)g_stats.tick_ms, out[3].v[0] = (float)g_stats.dropped;
}

// ----------------------------------------------------------------------------------------------------------------------
// Save Progress: the chunk "CONV" version 1 (conveyors.h)
static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    if (!g_playing) return 0;
    reconcile();
    uint8_t* b = (uint8_t*)buf;
    ConvSaveHead head;
    memset(&head, 0, sizeof head);
    head.version = CONV_SAVE_VERSION;
    uint32_t at = (uint32_t)sizeof head;
    if (cap < at) return 0;
    for (uint32_t i = 0; i < g_np && at + sizeof(ConvSaveBelt) <= cap; i++) {
        if (!g_p[i].actor || g_p[i].spline) continue;
        ConvSaveBelt s;
        memset(&s, 0, sizeof s);
        s.name_hash = fnv(g_api->actor_name(g_p[i].actor), false), s.speed = g_p[i].speed, s.on = g_p[i].on;
        memcpy(b + at, &s, sizeof s), at += (uint32_t)sizeof s, head.belts++;
    }
    for (uint32_t i = 0; i < g_nspl && at + sizeof(ConvSaveBelt) <= cap; i++) {
        ConvSaveBelt s;
        memset(&s, 0, sizeof s);
        s.name_hash = fnv(g_api->actor_name(g_spl[i].actor), false), s.speed = g_spl[i].speed, s.on = g_spl[i].on;
        memcpy(b + at, &s, sizeof s), at += (uint32_t)sizeof s, head.belts++;
    }
    for (uint32_t i = 0; i < g_nm && at + sizeof(ConvSaveMachine) <= cap; i++) {
        ConvSaveMachine s;
        memset(&s, 0, sizeof s);
        s.name_hash = fnv(g_api->actor_name(g_m[i].actor), false), s.progress = g_m[i].progress, s.on = g_mx[i].on, s.held_n = (uint8_t)g_m[i].held_n;
        for (uint32_t k = 0; k < g_m[i].held_n; k++) s.held_hash[k] = fnv(g_api->actor_name(g_m[i].held[k]), false);
        memcpy(b + at, &s, sizeof s), at += (uint32_t)sizeof s, head.machines++;
    }
    for (uint32_t i = 0; i < g_nf && at + sizeof(ConvSaveFilter) <= cap; i++) {
        ConvSaveFilter s;
        memset(&s, 0, sizeof s);
        s.name_hash = fnv(g_api->actor_name(g_f[i].actor), false), s.on = g_f[i].on, s.mode = g_f[i].mode;
        snprintf(s.accept, sizeof s.accept, "%s", g_f[i].accept), snprintf(s.reject, sizeof s.reject, "%s", g_f[i].reject);
        for (uint32_t idx = 0; idx < g_hi; idx++)
            if (g_it[idx].actor && g_it[idx].state == CONV_ITEM_HELD && g_it[idx].filter == (uint16_t)i) {
                s.held_hash = fnv(g_api->actor_name(g_it[idx].actor), false);
                break;
            }
        memcpy(b + at, &s, sizeof s), at += (uint32_t)sizeof s, head.filters++;
    }
    memcpy(b, &head, sizeof head);
    return at;
}
static uint32_t find_tagged(uint32_t name_hash) {
    static uint32_t ids[CONV_MAX_ITEMS];
    uint32_t n = g_api->actors_with_tag(CONV_ITEM_TAG, ids, CONV_MAX_ITEMS);
    if (n > CONV_MAX_ITEMS) n = CONV_MAX_ITEMS;
    for (uint32_t i = 0; i < n; i++)
        if (fnv(g_api->actor_name(ids[i]), false) == name_hash) return ids[i];
    return 0;
}
static uint32_t find_comp(const char* comp, uint32_t name_hash) { // an actor with the component, by its name's hash
    static uint32_t ids[CONV_MAX_PIECES];
    uint32_t n = g_api->component_actors(comp, ids, CONV_MAX_PIECES);
    if (n > CONV_MAX_PIECES) n = CONV_MAX_PIECES;
    for (uint32_t i = 0; i < n; i++)
        if (fnv(g_api->actor_name(ids[i]), false) == name_hash) return ids[i];
    return 0;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    ConvSaveHead head;
    if (n < sizeof head) return;
    memcpy(&head, buf, sizeof head);
    if (head.version > CONV_SAVE_VERSION || !head.version) {
        char t[120];
        snprintf(t, sizeof t, "%s: a CONV chunk of version %u is newer than this plugin (%u): ignored", CONV_PLUGIN, head.version, CONV_SAVE_VERSION);
        logf_(t);
        return;
    }
    const uint8_t* b = (const uint8_t*)buf;
    uint32_t at = (uint32_t)sizeof head;
    if (g_playing) reconcile();
    for (uint32_t k = 0; k < head.belts && at + sizeof(ConvSaveBelt) <= n; k++, at += (uint32_t)sizeof(ConvSaveBelt)) {
        ConvSaveBelt s;
        memcpy(&s, b + at, sizeof s);
        uint32_t a = find_comp(CONV_BELT, s.name_hash);
        const char* c = CONV_BELT;
        if (!a) a = find_comp(CONV_SPLINE, s.name_hash), c = CONV_SPLINE;
        if (a) setf(a, c, "On", s.on), setf(a, c, "Speed", s.speed);
    }
    for (uint32_t k = 0; k < head.machines && at + sizeof(ConvSaveMachine) <= n; k++, at += (uint32_t)sizeof(ConvSaveMachine)) {
        ConvSaveMachine s;
        memcpy(&s, b + at, sizeof s);
        uint32_t ma = find_comp(CONV_MACHINE, s.name_hash);
        if (ma) setf(ma, CONV_MACHINE, "On", s.on);
        for (uint32_t i = 0; i < g_nm && g_playing; i++) {
            if (g_m[i].actor != ma) continue;
            mach_cfg(i);
            machine_eject_all(i);
            for (uint32_t h = 0; h < s.held_n && h < CONV_MACHINE_HELD_MAX; h++) {
                uint32_t a = find_tagged(s.held_hash[h]);
                ConvItem* it = a ? item_add(a) : NULL;
                if (!it) {
                    logf_("Conveyors: an item inside a machine was not found by its name; skipped");
                    continue;
                }
                machine_take(i, it);
                if (h == 0 && g_mx[i].process > 0.0f) it->timer = s.progress * g_mx[i].process;
            }
            g_m[i].progress = s.progress;
        }
    }
    for (uint32_t k = 0; k < head.filters && at + sizeof(ConvSaveFilter) <= n; k++, at += (uint32_t)sizeof(ConvSaveFilter)) {
        ConvSaveFilter s;
        memcpy(&s, b + at, sizeof s);
        uint32_t fa = find_comp(CONV_FILTER, s.name_hash);
        if (fa) {
            s.accept[sizeof s.accept - 1] = 0, s.reject[sizeof s.reject - 1] = 0;
            setf(fa, CONV_FILTER, "On", s.on), setf(fa, CONV_FILTER, "Mode", s.mode), sets(fa, CONV_FILTER, "Accept", s.accept), sets(fa, CONV_FILTER, "Reject", s.reject);
        }
        for (uint32_t i = 0; i < g_nf && g_playing; i++) {
            if (g_f[i].actor != fa) continue;
            filter_cfg(i);
            for (uint32_t idx = 0; idx < g_hi; idx++)
                if (g_it[idx].actor && g_it[idx].state == CONV_ITEM_HELD && g_it[idx].filter == (uint16_t)i) item_release(idx);
            if (s.held_hash) {
                uint32_t h = find_tagged(s.held_hash);
                ConvItem* it = h ? item_add(h) : NULL;
                if (it && g_api->surface_hold(h, true)) it->state = CONV_ITEM_HELD, it->filter = (uint16_t)i, it->in_zone = (uint16_t)i;
            }
        }
    }
}

// ----------------------------------------------------------------------------------------------------------------------
// Co-op: the server writes the whole state of each component; a client applies On / Speed to its own surfaces
static uint32_t net_belt_write(uint32_t actor, void* buf, uint32_t cap, void* user) {
    const char* c = (const char*)user;
    if (cap < sizeof(ConvNetBelt)) return 0;
    ConvNetBelt b;
    memset(&b, 0, sizeof b);
    b.speed = getf(actor, c, "Speed", 0.0f), b.on = getb(actor, c, "On", false);
    memcpy(buf, &b, sizeof b);
    return (uint32_t)sizeof b;
}
static void net_belt_read(uint32_t actor, const void* buf, uint32_t n, void* user) {
    const char* c = (const char*)user;
    ConvNetBelt b;
    if (n < sizeof b) return;
    memcpy(&b, buf, sizeof b);
    setf(actor, c, "Speed", b.speed), setf(actor, c, "On", b.on ? 1.0f : 0.0f);
}
static uint32_t net_machine_write(uint32_t actor, void* buf, uint32_t cap, void* user) {
    (void)user;
    int mi = machine_of(actor);
    if (cap < sizeof(ConvNetMachine) || mi < 0) return 0;
    ConvNetMachine s;
    memset(&s, 0, sizeof s);
    s.progress = g_m[mi].progress, s.on = getb(actor, CONV_MACHINE, "On", false), s.held_n = (uint8_t)g_m[mi].held_n, s.busy = g_m[mi].held_n > 0;
    memcpy(buf, &s, sizeof s);
    return (uint32_t)sizeof s;
}
static void net_machine_read(uint32_t actor, const void* buf, uint32_t n, void* user) {
    (void)user;
    ConvNetMachine s;
    if (n < sizeof s) return;
    memcpy(&s, buf, sizeof s);
    int mi = machine_of(actor);
    setf(actor, CONV_MACHINE, "On", s.on ? 1.0f : 0.0f);
    if (mi < 0) return;
    g_m[mi].progress = s.progress, g_m[mi].held_n = s.held_n < CONV_MACHINE_HELD_MAX ? s.held_n : CONV_MACHINE_HELD_MAX, g_mx[mi].busy = s.busy != 0;
}

// ----------------------------------------------------------------------------------------------------------------------
RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi) || !api->surface_motion || !api->surface_riders || !api->surface_hold || !api->actor_velocity ||
        !api->actor_simulate || !api->actor_class || !api->component_tip) {
        if (api->log) api->log(CONV_PLUGIN, "this engine has no moving surfaces (plugin API v2 with the C4 entries): Conveyors registers nothing");
        return 0;
    }
    const char* me = api->plugin;
    const char* cat = "Plugins|" CONV_CATEGORY;
    bool ok = true;
    // the components (fields as conveyors.h)
    ok &= api->add_component(me, CONV_BELT, CONV_CATEGORY, "A conveyor belt piece on a still Static Mesh actor: its top carries what lies on it (straight, a ramp when pitched, a turn with a Turn Radius). Pieces end to end make a line.", CONV_BELT_FIELDS);
    ok &= api->add_component(me, CONV_SPLINE, CONV_CATEGORY, "A belt along a Spline actor: short still segments follow the curve (Mesh or boxes), each carrying along its tangent.", CONV_SPLINE_FIELDS);
    ok &= api->add_component(me, CONV_FILTER, CONV_CATEGORY, "A box zone that accepts or refuses what rides through it: a refused item stops (Stop), is pushed to another belt (Divert) or goes on (Pass).", CONV_FILTER_FIELDS);
    ok &= api->add_component(me, CONV_MACHINE, CONV_CATEGORY, "A machine: its Intake takes accepted items, holds them Process Seconds, then puts them out at its Outlet onto the Output Belt (or destroys them, or makes new ones).", CONV_MACHINE_FIELDS);
    ok &= api->add_component(me, CONV_ITEM, CONV_CATEGORY, "Optional on an item: its Kind, matched by the filters' Accept and Reject (else they use its tags, class and name).", CONV_ITEM_FIELDS);
    struct Tip { const char* c; const char* f; const char* t; };
    static const struct Tip tips[] = {
        { CONV_BELT, "On", "The belt runs." },
        { CONV_BELT, "Speed", "Speed along Direction, cm/s; negative runs the other way. A turn: along its centerline." },
        { CONV_BELT, "Direction", "The actor's local axis of travel. Pitch the actor, or give it a z, for a ramp." },
        { CONV_BELT, "Turn Radius", "0 straight. Else the centerline's radius, cm: + turns left, - right; the piece spins around its center." },
        { CONV_BELT, "Turn Center", "The turn's center, local cm. 0 0 0: Turn Radius to the local +Y of the pivot." },
        { CONV_BELT, "Width", "The rails' spacing, cm (the collider is the mesh's)." },
        { CONV_BELT, "Length", "The rails' length, cm (the collider is the mesh's)." },
        { CONV_BELT, "Rail Height", "0 none. Else two still rails along a straight piece, this many cm above the actor's pivot." },
        { CONV_BELT, "Line", "A name: Set Conveyor Line drives every belt and spline with it." },
        { CONV_SPLINE, "On", "The belt runs." },
        { CONV_SPLINE, "Speed", "cm/s from the spline's start to its end; negative runs back." },
        { CONV_SPLINE, "Width", "The belt's width, cm." },
        { CONV_SPLINE, "Thickness", "The segments' thickness, cm; they hang below the spline, whose line is the belt's top." },
        { CONV_SPLINE, "Segment", "The length of each straight chord, cm. Shorter follows tight curves better." },
        { CONV_SPLINE, "Mesh", "A Static Mesh /Content/... scaled to each segment from its 100 cm. Empty: a box." },
        { CONV_SPLINE, "Rail Height", "0 none. Else rails along both sides, this many cm above the belt." },
        { CONV_SPLINE, "Line", "A name: Set Conveyor Line drives every belt and spline with it." },
        { CONV_FILTER, "On", "The filter works." },
        { CONV_FILTER, "Accept", "Tokens separated by ; : a Kind, a Gameplay Tag, a Blueprint class, or a Name*. * accepts everything." },
        { CONV_FILTER, "Reject", "Tokens as Accept; a match is refused even if accepted." },
        { CONV_FILTER, "Mode", "What happens to a refused item: 0 Pass (only the event), 1 Stop (held), 2 Divert (pushed to Divert Onto)." },
        { CONV_FILTER, "Zone", "Half sizes of the box around the actor, cm, in its rotation." },
        { CONV_FILTER, "Divert Onto", "Divert: the belt or spline the pushed item must reach." },
        { CONV_FILTER, "Push Speed", "Divert: the push's speed, cm/s." },
        { CONV_FILTER, "Push Direction", "Divert: the push's direction, local to the actor." },
        { CONV_MACHINE, "On", "The machine works." },
        { CONV_MACHINE, "Accept", "Tokens as a filter's Accept: which items the Intake takes." },
        { CONV_MACHINE, "Capacity", "Items inside at most (up to 8). 0: no intake; with an Output Mesh it is a spawner." },
        { CONV_MACHINE, "Process Seconds", "Each item's time inside. Below 0: until Conveyor Machine Release." },
        { CONV_MACHINE, "Intake", "The intake box's center, local cm." },
        { CONV_MACHINE, "Intake Size", "The intake box's half sizes, cm." },
        { CONV_MACHINE, "Outlet", "Where items come out, local cm." },
        { CONV_MACHINE, "Output Belt", "The belt or spline the output is put on, at its speed. None: it comes out at rest." },
        { CONV_MACHINE, "Output Mesh", "Empty: the same item. -: none (a sink). Else a new item of that mesh (/Content/... or cube, sphere, cylinder)." },
        { CONV_MACHINE, "Output Mass", "kg of a new item." },
        { CONV_MACHINE, "Hide Inside", "The item is hidden while inside." },
        { CONV_ITEM, "Kind", "The item's kind for the filters, e.g. Crate." },
    };
    for (size_t i = 0; i < sizeof tips / sizeof tips[0]; i++) ok &= api->component_tip(me, tips[i].c, tips[i].f, tips[i].t);
    // the events
    ok &= api->add_event(me, CONV_EV_ENTERED, cat, "An item came onto a belt from off every belt.", "o:actor:Item,o:actor:Belt");
    ok &= api->add_event(me, CONV_EV_FELL, cat, "An item left every belt and every machine intake (it fell or was pushed off).", "o:actor:Item,o:actor:Belt,o:vector:Where");
    ok &= api->add_event(me, CONV_EV_FILTER, cat, "An item entered a filter's zone (once per entry); Accepted tells what the filter decided.", "o:actor:Filter,o:actor:Item,o:bool:Accepted");
    ok &= api->add_event(me, CONV_EV_RECEIVED, cat, "A machine took an item in.", "o:actor:Machine,o:actor:Item");
    ok &= api->add_event(me, CONV_EV_OUTPUT, cat, "A machine put an item out (the new item, with an Output Mesh).", "o:actor:Machine,o:actor:Item");
    // the nodes
    ok &= api->add_function(me, "Set Conveyor", cat, "A Conveyor Belt or Conveyor Spline's On and Speed (cm/s).", "i:actor:Belt,i:bool:On,i:float:Speed", false, n_set, NULL);
    ok &= api->add_function(me, "Set Conveyor Line", cat, "Every belt and spline with that Line: On and Speed. Pieces is how many.", "i:string:Line,i:bool:On,i:float:Speed,o:int:Pieces", false, n_set_line, NULL);
    ok &= api->add_function(me, "Get Conveyor", cat, "A belt or spline's On, Speed and how many items ride it now.", "i:actor:Belt,o:bool:On,o:float:Speed,o:int:Items", true, n_get, NULL);
    ok &= api->add_function(me, "Get Conveyor Item", cat, "The Index-th item riding a belt or spline, and how many ride it.", "i:actor:Belt,i:int:Index,o:actor:Item,o:int:Count", true, n_get_item, NULL);
    ok &= api->add_function(me, "Set Conveyor Filter", cat, "A filter's Accept, Reject and Mode (0 Pass, 1 Stop, 2 Divert).", "i:actor:Filter,i:string:Accept,i:string:Reject,i:int:Mode", false, n_set_filter, NULL);
    ok &= api->add_function(me, "Conveyor Item Accepted", cat, "Whether a filter accepts an item.", "i:actor:Filter,i:actor:Item,o:bool:Accepted", true, n_accepted, NULL);
    ok &= api->add_function(me, "Release Filtered Item", cat, "The item a filter holds goes on, once.", "i:actor:Filter,o:actor:Item", false, n_release_filtered, NULL);
    ok &= api->add_function(me, "Conveyor Machine Feed", cat, "A hand puts an item into a machine (room and accepted: Taken).", "i:actor:Machine,i:actor:Item,o:bool:Taken", false, n_feed, NULL);
    ok &= api->add_function(me, "Conveyor Machine Release", cat, "The oldest item inside comes out now, the outlet clear or not.", "i:actor:Machine,o:actor:Item", false, n_release, NULL);
    ok &= api->add_function(me, "Get Conveyor Machine", cat, "A machine's items inside, the oldest's progress 0-1 and whether it is busy.", "i:actor:Machine,o:int:Held,o:float:Progress,o:bool:Busy", true, n_get_machine, NULL);
    ok &= api->add_function(me, "Get Conveyor Stats", cat, "The plugin's pieces, tracked items, last tick's CPU ms and what was dropped past a cap.", "o:int:Pieces,o:int:Items,o:float:Tick Ms,o:int:Dropped", true, n_stats, NULL);
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, CONV_SAVE_TAG, save_write, save_read, NULL);
    if (api->net_state_add) { // the same order on every machine: the wire ids
        ok &= api->net_state_add(me, CONV_BELT, sizeof(ConvNetBelt), 10.0f, net_belt_write, net_belt_read, (void*)CONV_BELT);
        ok &= api->net_state_add(me, CONV_SPLINE, sizeof(ConvNetBelt), 10.0f, net_belt_write, net_belt_read, (void*)CONV_SPLINE);
        ok &= api->net_state_add(me, CONV_MACHINE, sizeof(ConvNetMachine), 10.0f, net_machine_write, net_machine_read, NULL);
    }
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
