// (2026-11-26, lote 3) Replays (replay.h): recorded into memory while playing, written as a .rreplay at the end; read
// back into each actor's track (its states by time) and played by interpolation.
#include "replay.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "components.h"
#include "net.h"
#include "net_repl.h"
#include "platform.h"
#include "platform_files.h"

#define RP_MAGIC 0x4C505252u // "RRPL"
enum { RP_END = 0, RP_ACTOR = 1, RP_FRAME = 2, RP_GONE = 3 };
#define RP_MAX_ACTORS 4096

typedef struct Track {
    char name[64];
    Entity e;               // (playing: the actor it moves)
    float home_pos[3], home_rot[3]; // (its place before the replay: given back)
    uint32_t n, cap;
    float* t;               // per state: time, pos, rot
    float (*pos)[3], (*rot)[3];
} Track;

static struct {
    // recording
    bool rec;
    char path[1024];
    uint8_t* buf;
    size_t len, cap;
    double next_t, t0, last_key;
    uint32_t nrec;
    struct { Entity e; float pos[3], rot[3]; bool seen; } ra[RP_MAX_ACTORS];
    double rec_ms;
    // playing
    bool play, paused, free_cam;
    float speed;
    double t, length;
    Track* tr;
    uint32_t ntr;
    ReplayInfo info;
} R = { .speed = 1.0f };

static bool grow(size_t more) {
    if (R.len + more <= R.cap) return true;
    size_t c = R.cap ? R.cap * 2 : 1u << 16;
    while (c < R.len + more) c *= 2;
    uint8_t* b = realloc(R.buf, c);
    if (!b) return false;
    R.buf = b, R.cap = c;
    return true;
}
static void put(const void* d, size_t n) {
    if (grow(n)) memcpy(R.buf + R.len, d, n), R.len += n;
}

const ReplayInfo* replay_info(void) { return &R.info; }
bool replay_recording(void) { return R.rec; }
bool replay_playing(void) { return R.play; }
void replay_set_paused(bool p) { R.paused = p; }
bool replay_paused(void) { return R.paused; }
void replay_set_speed(float s) { R.speed = s < 0.1f ? 0.1f : s > 8.0f ? 8.0f : s; }
float replay_speed(void) { return R.speed; }
void replay_seek(double t) { R.t = t < 0.0 ? 0.0 : t > R.length ? R.length : t; }
double replay_time(void) { return R.t; }
double replay_length(void) { return R.length; }
void replay_set_free_camera(bool on) { R.free_cam = on; }
bool replay_free_camera(void) { return R.play && R.free_cam; }
void replay_path_of(const char* name, char* out, size_t cap) { snprintf(out, cap, "Saved/Replays/%s.rreplay", name && name[0] ? name : "Replay"); }

// The actors a replay follows: the movable ones, the Characters, the bodies with physics, with a name
static bool tracked(World* w, Entity e) {
    const CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
    if (!t || !ecs_get(w, e, COMP_NAME) || ecs_get(w, e, COMP_ATTACH)) return false;
    return (t->flags & TRANSFORM_MOBILITY_MASK) == MOBILITY_MOVABLE || ecs_get(w, e, COMP_CHARACTER) || ecs_get(w, e, COMP_RIGID_BODY);
}

// --- recording ---
bool replay_record_start(World* w, const char* path, const char* level_name) {
    (void)w;
    if (R.rec) replay_record_stop();
    snprintf(R.path, sizeof R.path, "%s", path);
    R.len = 0, R.nrec = 0, R.next_t = 0.0, R.t0 = -1.0, R.last_key = -1e9, R.rec_ms = 0.0;
    memset(R.ra, 0, sizeof R.ra);
    uint32_t hdr[2] = { RP_MAGIC, REPLAY_VERSION };
    put(hdr, sizeof hdr);
    char lv[256] = { 0 };
    snprintf(lv, sizeof lv, "%s", level_name ? level_name : "");
    put(lv, sizeof lv);
    float rate = REPLAY_RATE;
    put(&rate, 4);
    R.rec = true;
    return true;
}

void replay_record_frame(World* w, double t) {
    if (!R.rec) return;
    if (R.t0 < 0.0) R.t0 = t;
    double rt = t - R.t0;
    if (rt < R.next_t) return;
    R.next_t = rt + 1.0 / REPLAY_RATE - 1e-4; // (a frame landing on the next one exactly: recorded, not a frame late)
    double c0 = re_time_seconds();
    bool key = rt - R.last_key >= 1.0; // (everyone each second: a seek finds them all)
    if (key) R.last_key = rt;
    for (uint32_t k = 0; k < R.nrec; k++) R.ra[k].seen = false;
    // the actors: a new one named (ACTOR), then the frame's states of the ones that moved
    uint8_t fb[16384];
    NetWriter fw = { fb, 0, sizeof fb, false };
    uint16_t count = 0;
    for (uint32_t s = 1; s < w->slot_count; s++) {
        Entity e = ecs_entity_at(w, s);
        if (!e || !tracked(w, e)) continue;
        uint32_t k = 0;
        while (k < R.nrec && R.ra[k].e != e) k++;
        if (k == R.nrec) {
            if (R.nrec >= RP_MAX_ACTORS) continue;
            R.ra[k].e = e, R.nrec++;
            memset(R.ra[k].pos, 0x7F, sizeof R.ra[k].pos); // (never equal: its first state written)
            uint8_t ty = RP_ACTOR;
            uint16_t idx = (uint16_t)k;
            const CName* nm = ecs_get(w, e, COMP_NAME);
            uint8_t ln = (uint8_t)strnlen(nm->text, 63);
            put(&ty, 1), put(&idx, 2), put(&ln, 1), put(nm->text, ln);
        }
        R.ra[k].seen = true;
        const CTransform* tr = ecs_get(w, e, COMP_TRANSFORM);
        bool moved = memcmp(R.ra[k].pos, tr->location, 12) || memcmp(R.ra[k].rot, tr->rotation, 12);
        if (!moved && !key) continue;
        if (fw.len + 40 > (int)sizeof fb) break;
        float vel[3] = { 0, 0, 0 };
        const CCharacter* ch = ecs_get(w, e, COMP_CHARACTER);
        if (ch) memcpy(vel, ch->velocity, 12);
        nw_u16(&fw, (uint16_t)k);
        net_repl_write_state(&fw, tr->location, tr->rotation, vel);
        memcpy(R.ra[k].pos, tr->location, 12), memcpy(R.ra[k].rot, tr->rotation, 12);
        count++;
    }
    for (uint32_t k = 0; k < R.nrec; k++) // (gone since the last frame)
        if (R.ra[k].e && !R.ra[k].seen) {
            uint8_t ty = RP_GONE;
            uint16_t idx = (uint16_t)k;
            put(&ty, 1), put(&idx, 2);
            R.ra[k].e = ENTITY_NONE;
        }
    uint8_t ty = RP_FRAME;
    float ft = (float)rt;
    put(&ty, 1), put(&ft, 4), put(&count, 2), put(fb, (size_t)fw.len);
    R.rec_ms += (re_time_seconds() - c0) * 1000.0;
}

bool replay_record_stop(void) {
    if (!R.rec) return false;
    R.rec = false;
    uint8_t end = RP_END;
    put(&end, 1);
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", R.path);
    char* s = strrchr(dir, '/'), *b = strrchr(dir, '\\');
    if (b > s) s = b;
    if (s) *s = 0, re_make_dirs(dir);
    FILE* f = re_fopen(R.path, "wb");
    bool ok = f && fwrite(R.buf, 1, R.len, f) == R.len;
    if (f) ok = fclose(f) == 0 && ok;
    R.info.bytes = (uint32_t)R.len, R.info.record_ms = R.rec_ms;
    return ok && R.nrec > 0;
}

// --- playing ---
static void tracks_free(void) {
    for (uint32_t i = 0; i < R.ntr; i++) free(R.tr[i].t), free(R.tr[i].pos), free(R.tr[i].rot);
    free(R.tr), R.tr = NULL, R.ntr = 0;
}
static void track_push(Track* k, float t, const float pos[3], const float rot[3]) {
    if (k->n == k->cap) {
        uint32_t c = k->cap ? k->cap * 2u : 64u;
        float* nt = realloc(k->t, 4u * c);
        if (nt) k->t = nt;
        void* np = realloc(k->pos, 12u * c);
        if (np) k->pos = np;
        void* nr = realloc(k->rot, 12u * c);
        if (nr) k->rot = nr;
        if (!nt || !np || !nr) return;
        k->cap = c;
    }
    k->t[k->n] = t, memcpy(k->pos[k->n], pos, 12), memcpy(k->rot[k->n], rot, 12), k->n++;
}

bool replay_open(World* w, const char* path) {
    replay_close(w);
    double t0 = re_time_seconds();
    FILE* f = re_fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* d = n > 0 ? malloc((size_t)n) : NULL;
    bool ok = d && fread(d, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    NetReader r = { d, ok ? (int)n : 0, 0, false };
    uint32_t magic = nr_u32(&r), ver = nr_u32(&r);
    ok = ok && magic == RP_MAGIC && ver >= 1u && ver <= REPLAY_VERSION;
    char lv[256];
    nr_bytes(&r, lv, sizeof lv);
    (void)nr_f32(&r);
    R.tr = ok ? calloc(RP_MAX_ACTORS, sizeof *R.tr) : NULL;
    ok = ok && R.tr;
    uint32_t frames = 0;
    double length = 0.0;
    while (ok && r.at < r.len && !r.overflow) {
        uint8_t ty = nr_u8(&r);
        if (ty == RP_END) break;
        if (ty == RP_ACTOR) {
            uint16_t idx = nr_u16(&r);
            uint8_t ln = nr_u8(&r);
            char nm[64] = { 0 };
            nr_bytes(&r, nm, ln < 63 ? ln : 63);
            if (ln > 63) r.at += ln - 63;
            if (idx < RP_MAX_ACTORS) {
                snprintf(R.tr[idx].name, sizeof R.tr[idx].name, "%s", nm);
                if (idx + 1u > R.ntr) R.ntr = idx + 1u;
            }
        } else if (ty == RP_FRAME) {
            float ft = nr_f32(&r);
            uint16_t cnt = nr_u16(&r);
            for (uint16_t i = 0; i < cnt && !r.overflow; i++) {
                uint16_t idx = nr_u16(&r);
                float pos[3], rot[3], vel[3];
                net_repl_read_state(&r, pos, rot, vel);
                if (idx < RP_MAX_ACTORS) track_push(&R.tr[idx], ft, pos, rot);
            }
            frames++, length = ft;
        } else if (ty == RP_GONE) {
            (void)nr_u16(&r);
        } else
            ok = false;
    }
    free(d);
    if (!ok) {
        tracks_free();
        return false;
    }
    // the actors by name in this world; their places kept
    uint32_t matched = 0;
    for (uint32_t i = 0; i < R.ntr; i++) {
        Track* k = &R.tr[i];
        k->e = ENTITY_NONE;
        if (!k->name[0] || !k->n) continue;
        for (uint32_t s = 1; s < w->slot_count && !k->e; s++) {
            Entity e = ecs_entity_at(w, s);
            const CName* nm = e ? ecs_get(w, e, COMP_NAME) : NULL;
            if (!nm || strcmp(nm->text, k->name)) continue;
            bool taken = false;
            for (uint32_t j = 0; j < i && !taken; j++) taken = R.tr[j].e == e;
            if (taken) continue;
            const CTransform* t = ecs_get(w, e, COMP_TRANSFORM);
            if (!t) continue;
            k->e = e, memcpy(k->home_pos, t->location, 12), memcpy(k->home_rot, t->rotation, 12), matched++;
        }
    }
    R.play = true, R.paused = false, R.t = 0.0, R.length = length;
    R.info.actors = R.ntr, R.info.matched = matched, R.info.frames = frames, R.info.length = length, R.info.bytes = (uint32_t)n;
    R.info.load_ms = (re_time_seconds() - t0) * 1000.0;
    return true;
}

void replay_close(World* w) {
    if (R.play && w)
        for (uint32_t i = 0; i < R.ntr; i++) {
            CTransform* t = R.tr[i].e ? ecs_get(w, R.tr[i].e, COMP_TRANSFORM) : NULL;
            if (t) memcpy(t->location, R.tr[i].home_pos, 12), memcpy(t->rotation, R.tr[i].home_rot, 12), ecs_touch(w, R.tr[i].e);
        }
    tracks_free();
    R.play = false, R.free_cam = false;
}

static float lerp_angle(float a, float b, float f) {
    float d = fmodf(b - a + 540.0f, 360.0f) - 180.0f;
    return a + d * f;
}
static bool sample(const Track* k, double t, float pos[3], float rot[3]) {
    if (!k->n) return false;
    if (t <= k->t[0]) return memcpy(pos, k->pos[0], 12), memcpy(rot, k->rot[0], 12), true;
    if (t >= k->t[k->n - 1]) return memcpy(pos, k->pos[k->n - 1], 12), memcpy(rot, k->rot[k->n - 1], 12), true;
    uint32_t lo = 0, hi = k->n - 1;
    while (hi - lo > 1) {
        uint32_t mid = (lo + hi) / 2;
        if (k->t[mid] <= t) lo = mid;
        else hi = mid;
    }
    float span = k->t[hi] - k->t[lo], f = span > 1e-6f ? (float)((t - k->t[lo]) / span) : 0.0f;
    // (a gap longer than a frame and a half: the actor stood still there, its state the one before)
    if (span > 1.5f / REPLAY_RATE) f = 0.0f;
    for (int q = 0; q < 3; q++) pos[q] = k->pos[lo][q] + (k->pos[hi][q] - k->pos[lo][q]) * f, rot[q] = lerp_angle(k->rot[lo][q], k->rot[hi][q], f);
    return true;
}
bool replay_state_at(uint32_t actor, double t, float pos[3], float rot[3]) { return actor < R.ntr && sample(&R.tr[actor], t, pos, rot); }

void replay_update(World* w, float dt) {
    if (!R.play) return;
    if (!R.paused) R.t += dt * R.speed;
    if (R.t > R.length) R.t = R.length, R.paused = true; // (the end: held there)
    for (uint32_t i = 0; i < R.ntr; i++) {
        Track* k = &R.tr[i];
        CTransform* t = k->e ? ecs_get(w, k->e, COMP_TRANSFORM) : NULL;
        float pos[3], rot[3];
        if (t && sample(k, R.t, pos, rot)) memcpy(t->location, pos, 12), memcpy(t->rotation, rot, 12), ecs_touch(w, k->e);
    }
}

// --- the test: 20 actors moved along known paths for 3 s, recorded at 30 Hz, written, read back and played: their
// places match the paths (within the wire's 1/8 cm) at the recorded times and between them; pause, speed, seek ---
static int g_rf;
static void rchk(bool ok, const char* what, double got, double want) {
    printf("[RealEngine] net_replay: %-48s %10.3f (expected %.3f) %s\n", what, got, want, ok ? "ok" : "FAIL");
    if (!ok) g_rf++;
}
static void path_at(int i, double t, float pos[3], float* yaw) {
    pos[0] = 300.0f * (float)i + 200.0f * (float)cos(t * (0.5 + 0.1 * i)), pos[1] = 150.0f * (float)sin(t * 1.3 + i), pos[2] = 50.0f + 10.0f * (float)t;
    *yaw = (float)fmod(40.0 * t + 15.0 * i, 360.0) - 180.0f;
}
bool replay_selftest(World* w) {
    g_rf = 0;
    Entity e[20];
    for (int i = 0; i < 20; i++) {
        e[i] = ecs_create(w, COMP_BIT(COMP_NAME) | COMP_BIT(COMP_TRANSFORM));
        snprintf(((CName*)ecs_get(w, e[i], COMP_NAME))->text, RE_NAME_MAX, "ReplayTestActor%d", i);
        CTransform* t = ecs_get(w, e[i], COMP_TRANSFORM);
        t->scale[0] = t->scale[1] = t->scale[2] = 1.0f, t->flags = MOBILITY_MOVABLE;
    }
    char path[256];
    replay_path_of("ReplaySelfTest", path, sizeof path);
    replay_record_start(w, path, "Test");
    for (int f = 0; f <= 180; f++) { // 3 s at 60 frames a second (recorded at 30)
        double t = f / 60.0;
        for (int i = 0; i < 20; i++) {
            CTransform* tr = ecs_get(w, e[i], COMP_TRANSFORM);
            path_at(i, t, tr->location, &tr->rotation[1]);
        }
        replay_record_frame(w, t);
    }
    bool wrote = replay_record_stop();
    rchk(wrote, "recorded and written", wrote, 1);
    printf("[RealEngine] net_replay: measure: %u bytes for 20 actors x 3 s (%.1f kB/s), recording %.3f ms in all\n", R.info.bytes, R.info.bytes / 3.0 / 1000.0,
           R.info.record_ms);
    for (int i = 0; i < 20; i++) { // (the actors elsewhere: the replay must put them back on their paths)
        CTransform* tr = ecs_get(w, e[i], COMP_TRANSFORM);
        tr->location[0] = tr->location[1] = tr->location[2] = -9999.0f;
    }
    bool opened = replay_open(w, path);
    rchk(opened && R.info.matched >= 20, "opened, actors matched by name", R.info.matched, 20);
    if (!opened) return false;
    printf("[RealEngine] net_replay: %u frames, %.2f s, read in %.3f ms\n", R.info.frames, R.info.length, R.info.load_ms);
    // the places: at each recorded time exactly (the wire's 1/8 cm), between them within a frame's movement
    double worst = 0.0, worst_mid = 0.0;
    for (int f = 0; f < 180; f += 2) { // (the midpoints inside the recording)
        double t = f / 60.0;
        replay_seek(t);
        replay_update(w, 0.0f);
        for (int i = 0; i < 20; i++) {
            float want[3], yaw;
            path_at(i, t, want, &yaw);
            const CTransform* tr = ecs_get(w, e[i], COMP_TRANSFORM);
            double d = 0.0;
            for (int q = 0; q < 3; q++) d += (tr->location[q] - want[q]) * (tr->location[q] - want[q]);
            worst = fmax(worst, sqrt(d));
        }
        double tm = t + 1.0 / 60.0; // (between two recorded frames)
        replay_seek(tm);
        replay_update(w, 0.0f);
        for (int i = 0; i < 20; i++) {
            float want[3], yaw;
            path_at(i, tm, want, &yaw);
            const CTransform* tr = ecs_get(w, e[i], COMP_TRANSFORM);
            double d = 0.0;
            for (int q = 0; q < 3; q++) d += (tr->location[q] - want[q]) * (tr->location[q] - want[q]);
            worst_mid = fmax(worst_mid, sqrt(d));
        }
    }
    rchk(worst < 0.1, "at the recorded times: the largest error (cm)", worst, 0.0625);
    rchk(worst_mid < 1.0, "between frames (interpolated): the largest (cm)", worst_mid, 0.5);
    // pause, speed, the end
    replay_seek(0.0), replay_set_speed(2.0f), replay_set_paused(false);
    replay_update(w, 0.5f);
    rchk(fabs(replay_time() - 1.0) < 1e-6, "speed 2: half a second plays one", replay_time(), 1.0);
    replay_set_paused(true);
    replay_update(w, 0.5f);
    rchk(fabs(replay_time() - 1.0) < 1e-6, "paused: the time holds", replay_time(), 1.0);
    replay_set_paused(false), replay_update(w, 10.0f);
    rchk(replay_paused() && fabs(replay_time() - replay_length()) < 1e-6, "past the end: held at the end", replay_time(), replay_length());
    replay_set_speed(1.0f);
    // closed: the places given back (where the test had put them)
    replay_close(w);
    const CTransform* t0 = ecs_get(w, e[3], COMP_TRANSFORM);
    rchk(t0 && t0->location[0] == -9999.0f, "closed: the actors back where they were", t0 ? t0->location[0] : 0, -9999);
    // a file of another version is refused
    FILE* f = re_fopen(path, "r+b");
    if (f) {
        uint32_t bad[2] = { RP_MAGIC, 99u };
        fwrite(bad, sizeof bad, 1, f), fclose(f);
    }
    rchk(!replay_open(w, path), "a newer version is refused", 0, 0);
    for (int i = 0; i < 20; i++) ecs_destroy(w, e[i]);
    remove(path);
    printf("[RealEngine] net_replay: %s (%d failures)\n", g_rf ? "FAILED" : "PASSED", g_rf);
    return g_rf == 0;
}
