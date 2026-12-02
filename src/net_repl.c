// Replication against what the client confirmed (net_repl.h).
#include "net_repl.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "platform.h" // (re_time_seconds: the delta test)

static bool differs(const float a[3], const float b[3], const float ar[3], const float br[3]) {
    for (int k = 0; k < 3; k++)
        if (fabsf(a[k] - b[k]) > 0.2f || fabsf(ar[k] - br[k]) > 0.1f) return true;
    return false;
}

bool net_repl_due(const NetReplSlot* s, const float pos[3], const float rot[3], double now, double resend_s) {
    if (!(s->flags & 2)) return true;                                   // never sent
    if (differs(s->pend_pos, pos, s->pend_rot, rot)) return true;       // moved since the last send
    bool confirmed = (s->flags & 1) && !differs(s->acked_pos, pos, s->acked_rot, rot);
    if (!confirmed && now - s->pend_t > resend_s) return true;          // the last send likely lost: again
    return now - s->pend_t > 5.0;                                       // (a slow refresh, whatever happened)
}

void net_repl_sent(NetReplSlot* s, const float pos[3], const float rot[3], double now, uint32_t tok) {
    memcpy(s->pend_pos, pos, sizeof s->pend_pos), memcpy(s->pend_rot, rot, sizeof s->pend_rot);
    s->pend_t = now, s->pend_tok = tok, s->flags |= 2;
    int h = s->hist_at++ & 7; // (lote 3) this send's state for the delta's baseline, by its token
    s->hist_tok[h] = tok, s->hist_seq[h] = s->pend_seq, s->hist_q[h] = s->pend_q;
}

void net_repl_reset(NetReplSlot* s) { memset(s, 0, sizeof *s); }

void net_repl_log(NetReplLog* log, uint32_t tok, const uint16_t* idx, int n) {
    if (!tok) return;
    int k = (int)(tok % NET_REPL_LOG);
    if (n > NET_REPL_PER_MSG) n = NET_REPL_PER_MSG;
    log->tok[k] = tok, log->n[k] = (uint16_t)n;
    memcpy(log->idx[k], idx, (size_t)n * sizeof idx[0]);
}

int net_repl_on_ack(NetReplLog* log, NetReplSlot* slots, int nslots, uint32_t tok) {
    int k = (int)(tok % NET_REPL_LOG), done = 0;
    if (log->tok[k] != tok) return 0; // (too old: the ring moved on)
    for (int i = 0; i < log->n[k]; i++) {
        int j = log->idx[k][i];
        if (j >= nslots) continue;
        NetReplSlot* s = &slots[j];
        for (int h = 0; h < 8; h++) // (lote 3) the delta's baseline: the state this token carried, when newer than the one held
            if (s->hist_tok[h] == tok && (!s->dvalid || (uint8_t)(s->hist_seq[h] - s->acked_seq) < 128u))
                s->acked_q = s->hist_q[h], s->acked_seq = s->hist_seq[h], s->dvalid = 1;
        if (s->pend_tok != tok) { // a newer send since: this one's state is still what the client has now, if nothing moved
            continue;
        }
        memcpy(s->acked_pos, s->pend_pos, sizeof s->acked_pos), memcpy(s->acked_rot, s->pend_rot, sizeof s->acked_rot);
        s->flags |= 1;
        done++;
    }
    log->tok[k] = 0;
    return done;
}

// --- the compact state ---

static void w_i16(NetWriter* w, float v) { nw_u16(w, (uint16_t)(int16_t)lrintf(v < -32767.0f ? -32767.0f : v > 32767.0f ? 32767.0f : v)); }

void net_repl_write_state(NetWriter* w, const float pos[3], const float rot[3], const float vel[3]) {
    float pr = fabsf(fmodf(rot[0], 360.0f)) + fabsf(fmodf(rot[2], 360.0f));
    bool tilt = pr > 0.01f;
    bool moving = fabsf(vel[0]) >= 2.0f || fabsf(vel[1]) >= 2.0f || fabsf(vel[2]) >= 2.0f;
    nw_u8(w, (uint8_t)((tilt ? 1 : 0) | (moving ? 2 : 0)));
    nw_pos(w, pos);
    nw_angle(w, rot[1]);
    if (tilt) nw_angle(w, rot[0]), nw_angle(w, rot[2]);
    if (moving)
        for (int k = 0; k < 3; k++) w_i16(w, vel[k] * 0.25f); // (4 cm/s steps)
}

void net_repl_read_state(NetReader* r, float pos[3], float rot[3], float vel[3]) {
    uint8_t f = nr_u8(r);
    nr_pos(r, pos);
    rot[1] = nr_angle(r);
    rot[0] = rot[2] = 0.0f;
    if (f & 1) rot[0] = nr_angle(r), rot[2] = nr_angle(r);
    vel[0] = vel[1] = vel[2] = 0.0f;
    if (f & 2)
        for (int k = 0; k < 3; k++) vel[k] = (float)(int16_t)nr_u16(r) * 4.0f;
}

void net_repl_write_id(NetWriter* w, uint32_t id) {
    if (id < 0x8000u) nw_u16(w, (uint16_t)id);
    else nw_u16(w, (uint16_t)(0x8000u | (id & 0x7FFFu))), nw_u16(w, (uint16_t)(id >> 15));
}
// --- (lote 3) the delta against the confirmed baseline ---
static void w_varint(NetWriter* w, int32_t v) { // zigzag, 7 bits a byte
    uint32_t u = ((uint32_t)v << 1) ^ (uint32_t)(v >> 31);
    while (u >= 0x80u) nw_u8(w, (uint8_t)(u | 0x80u)), u >>= 7;
    nw_u8(w, (uint8_t)u);
}
static int32_t r_varint(NetReader* r) {
    uint32_t u = 0;
    for (int sh = 0; sh < 35; sh += 7) {
        uint8_t b = nr_u8(r);
        u |= (uint32_t)(b & 0x7Fu) << sh;
        if (!(b & 0x80u)) break;
    }
    return (int32_t)(u >> 1) ^ -(int32_t)(u & 1u);
}
static uint16_t q_angle(float deg) {
    float a = fmodf(deg, 360.0f);
    if (a < 0.0f) a += 360.0f;
    return (uint16_t)lrintf(a / 360.0f * 65536.0f);
}
static float dq_angle(uint16_t u) {
    float a = (float)u / 65536.0f * 360.0f;
    return a > 180.0f ? a - 360.0f : a;
}
void net_repl_quantize(const float pos[3], const float rot[3], const float vel[3], NetReplQ* q) {
    memset(q, 0, sizeof *q);
    for (int k = 0; k < 3; k++) {
        float v = pos[k] * 8.0f;
        q->p[k] = (int32_t)lrintf(v < -8388607.0f ? -8388607.0f : v > 8388607.0f ? 8388607.0f : v);
    }
    float pr = fabsf(fmodf(rot[0], 360.0f)) + fabsf(fmodf(rot[2], 360.0f));
    bool tilt = pr > 0.01f, moving = fabsf(vel[0]) >= 2.0f || fabsf(vel[1]) >= 2.0f || fabsf(vel[2]) >= 2.0f;
    q->a[1] = q_angle(rot[1]);
    if (tilt) q->a[0] = q_angle(rot[0]), q->a[2] = q_angle(rot[2]);
    if (moving)
        for (int k = 0; k < 3; k++) {
            float v = vel[k] * 0.25f;
            q->v[k] = (int16_t)lrintf(v < -32767.0f ? -32767.0f : v > 32767.0f ? 32767.0f : v);
        }
    q->f = (uint8_t)((tilt ? 1 : 0) | (moving ? 2 : 0));
}
void net_repl_dequantize(const NetReplQ* q, float pos[3], float rot[3], float vel[3]) {
    for (int k = 0; k < 3; k++) pos[k] = (float)q->p[k] / 8.0f, vel[k] = (q->f & 2) ? (float)q->v[k] * 4.0f : 0.0f;
    rot[1] = dq_angle(q->a[1]);
    rot[0] = (q->f & 1) ? dq_angle(q->a[0]) : 0.0f, rot[2] = (q->f & 1) ? dq_angle(q->a[2]) : 0.0f;
}
// flags: 1 tilt, 2 moving, 4 a delta (then the base's number and the mask: bits 0-2 the position's axes, 3 yaw, 4 pitch,
// 5 roll, 6 the velocity); then the state's number
void net_repl_write_delta(NetWriter* w, NetReplSlot* s, const NetReplQ* q) {
    uint8_t seq = s->seq++;
    bool delta = s->dvalid && (uint8_t)(seq - s->acked_seq) < 16u && (uint8_t)(seq - s->acked_seq) > 0u;
    const NetReplQ* b = &s->acked_q;
    nw_u8(w, (uint8_t)(q->f | (delta ? 4 : 0)));
    nw_u8(w, seq);
    if (!delta) {
        for (int k = 0; k < 3; k++) {
            uint32_t u = (uint32_t)q->p[k] & 0xFFFFFFu;
            uint8_t by[3] = { (uint8_t)u, (uint8_t)(u >> 8), (uint8_t)(u >> 16) };
            nw_bytes(w, by, 3);
        }
        nw_u16(w, q->a[1]);
        if (q->f & 1) nw_u16(w, q->a[0]), nw_u16(w, q->a[2]);
        if (q->f & 2)
            for (int k = 0; k < 3; k++) nw_u16(w, (uint16_t)q->v[k]);
    } else {
        uint8_t mask = 0;
        for (int k = 0; k < 3; k++) mask |= q->p[k] != b->p[k] ? (uint8_t)(1 << k) : 0;
        if (q->a[1] != b->a[1]) mask |= 8;
        if ((q->f & 1) && q->a[0] != b->a[0]) mask |= 16;
        if ((q->f & 1) && q->a[2] != b->a[2]) mask |= 32;
        if ((q->f & 2) && (!(b->f & 2) || q->v[0] != b->v[0] || q->v[1] != b->v[1] || q->v[2] != b->v[2])) mask |= 64;
        nw_u8(w, s->acked_seq);
        nw_u8(w, mask);
        for (int k = 0; k < 3; k++)
            if (mask & (1 << k)) w_varint(w, q->p[k] - b->p[k]);
        if (mask & 8) w_varint(w, (int16_t)(q->a[1] - b->a[1]));
        if (mask & 16) w_varint(w, (int16_t)(q->a[0] - ((b->f & 1) ? b->a[0] : 0)));
        if (mask & 32) w_varint(w, (int16_t)(q->a[2] - ((b->f & 1) ? b->a[2] : 0)));
        if (mask & 64)
            for (int k = 0; k < 3; k++) w_varint(w, q->v[k] - ((b->f & 2) ? b->v[k] : 0));
    }
    s->pend_q = *q, s->pend_seq = seq;
}
bool net_repl_read_delta(NetReader* r, NetReplRing* ring, NetReplQ* q) {
    uint8_t f = nr_u8(r), seq = nr_u8(r);
    memset(q, 0, sizeof *q);
    q->f = f & 3;
    if (!(f & 4)) {
        for (int k = 0; k < 3; k++) {
            uint8_t by[3];
            nr_bytes(r, by, 3);
            int32_t v = (int32_t)((uint32_t)by[0] | (uint32_t)by[1] << 8 | (uint32_t)by[2] << 16);
            if (v & 0x800000) v -= 0x1000000;
            q->p[k] = v;
        }
        q->a[1] = nr_u16(r);
        if (f & 1) q->a[0] = nr_u16(r), q->a[2] = nr_u16(r);
        if (f & 2)
            for (int k = 0; k < 3; k++) q->v[k] = (int16_t)nr_u16(r);
    } else {
        uint8_t bs = nr_u8(r), mask = nr_u8(r);
        int bi = bs & 15;
        bool have = ring && (ring->valid & (1u << bi)) && ring->seq[bi] == bs;
        NetReplQ b;
        if (have) b = ring->q[bi];
        else memset(&b, 0, sizeof b);
        for (int k = 0; k < 3; k++) q->p[k] = b.p[k] + ((mask & (1 << k)) ? r_varint(r) : 0);
        q->a[1] = (uint16_t)(b.a[1] + ((mask & 8) ? r_varint(r) : 0));
        q->a[0] = (uint16_t)(((b.f & 1) ? b.a[0] : 0) + ((mask & 16) ? r_varint(r) : 0));
        q->a[2] = (uint16_t)(((b.f & 1) ? b.a[2] : 0) + ((mask & 32) ? r_varint(r) : 0));
        if (!(q->f & 1)) q->a[0] = q->a[2] = 0;
        if (q->f & 2)
            for (int k = 0; k < 3; k++) q->v[k] = (int16_t)(((b.f & 2) ? b.v[k] : 0) + ((mask & 64) ? r_varint(r) : 0));
        if (!have) return false;
    }
    if (ring) {
        int i = seq & 15;
        ring->q[i] = *q, ring->seq[i] = seq, ring->valid |= (uint16_t)(1u << i);
    }
    return !r->overflow;
}

uint32_t net_repl_read_id(NetReader* r) {
    uint32_t lo = nr_u16(r);
    if (!(lo & 0x8000u)) return lo;
    return (lo & 0x7FFFu) | (uint32_t)nr_u16(r) << 15;
}

// --- lag compensation's history ---

void net_repl_hist_push(NetReplHist* h, double t, const float pos[3]) {
    h->t[h->head] = t;
    memcpy(h->pos[h->head], pos, sizeof h->pos[0]);
    h->head = (h->head + 1) % NET_REPL_HIST;
    if (h->n < NET_REPL_HIST) h->n++;
}

bool net_repl_hist_at(const NetReplHist* h, double t, float pos[3]) {
    if (!h->n) return false;
    int newest = (h->head + NET_REPL_HIST - 1) % NET_REPL_HIST;
    if (t >= h->t[newest]) { memcpy(pos, h->pos[newest], sizeof h->pos[0]); return true; }
    for (int k = 1; k < h->n; k++) {
        int b = (h->head + NET_REPL_HIST - k) % NET_REPL_HIST, a = (b + NET_REPL_HIST - 1) % NET_REPL_HIST;
        if (h->t[a] <= t) {
            double span = h->t[b] - h->t[a];
            float u = span > 1e-6 ? (float)((t - h->t[a]) / span) : 0.0f;
            for (int c = 0; c < 3; c++) pos[c] = h->pos[a][c] + (h->pos[b][c] - h->pos[a][c]) * u;
            return true;
        }
    }
    int oldest = (h->head + NET_REPL_HIST - h->n) % NET_REPL_HIST; // (older than the history: its oldest)
    memcpy(pos, h->pos[oldest], sizeof h->pos[0]);
    return true;
}

// --- the client's clock and delay ---

double net_repl_clock(double* play_t, double target, double dt) {
    double err = target - *play_t;
    if (*play_t <= 0.0 || fabs(err) > 0.25) *play_t = target; // (far off: jump)
    else {
        double rate = 1.0 + err * 2.0; // (50 ms behind: 10% faster)
        rate = rate < 0.9 ? 0.9 : rate > 1.1 ? 1.1 : rate;
        *play_t += dt * rate;
    }
    return *play_t;
}

double net_repl_delay(double tick_s, float jitter_ms, float loss, double project_s) {
    double ticks = 2.0 + (loss > 0.02f ? 1.0 : 0.0) + (loss > 0.10f ? 1.0 : 0.0);
    double d = ticks * tick_s + 2.0 * jitter_ms * 0.001;
    return d > project_s ? d : project_s;
}

// --- the test: an actor walks then stops under 20% loss; the client must end where the server is ---

int net_repl_selftest(void) {
    int fails = 0;
#define RCHECK(c, ...) do { if (!(c)) { printf("[RealEngine] FAIL: net-repl: " __VA_ARGS__); printf("\n"); fails++; } } while (0)
    // the compact state round trip
    uint8_t buf[64];
    NetWriter w = { buf, 0, sizeof buf, false };
    float p[3] = { 1234.5f, -77.25f, 90.0f }, r[3] = { 0, 135.0f, 0 }, v[3] = { 600.0f, -4.0f, 0 };
    net_repl_write_state(&w, p, r, v);
    int walking = w.len;
    float p2[3], r2[3], v2[3];
    NetReader rd = { buf, w.len, 0, false };
    net_repl_read_state(&rd, p2, r2, v2);
    RCHECK(fabsf(p2[0] - p[0]) < 0.07f && fabsf(p2[1] - p[1]) < 0.07f && fabsf(r2[1] - 135.0f) < 0.01f && fabsf(v2[0] - 600.0f) < 2.1f,
           "the state came back changed");
    w.len = 0;
    float still[3] = { 0, 0, 0 };
    net_repl_write_state(&w, p, r, still);
    RCHECK(walking == 18 && w.len == 12, "sizes %d / %d (want 18 walking, 12 still)", walking, w.len);
    w.len = 0;
    net_repl_write_id(&w, 70000u);
    rd = (NetReader){ buf, w.len, 0, false };
    RCHECK(net_repl_read_id(&rd) == 70000u && w.len == 4, "a long id");
    // the convergence: 64 actors walk for 2 s then stop; 30 Hz ticks; each packet lost 20%, acks 20% too, 120 ms RTT.
    // The old rule (sent when changed, everything each second) against the confirmed baseline
    enum { NA = 64 };
    double old_worst = 0.0;
    for (int rule = 0; rule < 2; rule++) {
      double worst = 0.0;
      for (uint32_t seed = 1; seed <= 40; seed++) {
        static NetReplSlot slot[NA];
        static NetReplLog log;
        memset(slot, 0, sizeof slot), memset(&log, 0, sizeof log);
        float client[NA][3], last_sent[NA][3];
        double last_t[NA];
        memset(client, 0, sizeof client), memset(last_sent, 0, sizeof last_sent);
        for (int a = 0; a < NA; a++) last_t[a] = -10.0;
        struct { double at; uint32_t tok; int n; uint16_t idx[NA]; float pos[NA][3]; bool lost, ack_lost; } fl[256];
        int nfl = 0;
        uint32_t rng = 1234u + seed * 7919u, tok = 1;
        double converged = -1.0;
        for (int tick = 0; tick < 30 * 6; tick++) {
            double now = tick / 30.0;
            float pos[NA][3];
            for (int a = 0; a < NA; a++) {
                double tt = now < 2.0 ? now : 2.0; // (walking, then still from 2 s)
                pos[a][0] = (float)(tt * 600.0) + a * 100.0f, pos[a][1] = (float)a, pos[a][2] = 0.0f;
            }
            // arrivals: the client takes what came; the server the acks
            for (int i = 0; i < nfl; i++) {
                if (fl[i].at > now) continue;
                if (!fl[i].lost) {
                    for (int k = 0; k < fl[i].n; k++) memcpy(client[fl[i].idx[k]], fl[i].pos[k], 12);
                    if (!fl[i].ack_lost && rule == 1) net_repl_on_ack(&log, slot, NA, fl[i].tok);
                }
                fl[i--] = fl[--nfl];
            }
            // the snapshot
            uint16_t idx[NA];
            int n = 0;
            float rot0[3] = { 0, 0, 0 };
            for (int a = 0; a < NA; a++) {
                bool due;
                if (rule == 0) {
                    bool moved = fabsf(last_sent[a][0] - pos[a][0]) > 0.2f || fabsf(last_sent[a][1] - pos[a][1]) > 0.2f;
                    due = moved || now - last_t[a] >= 1.0;
                } else due = net_repl_due(&slot[a], pos[a], rot0, now, 0.12 * 1.25 + 0.02 + 1.0 / 30.0);
                if (!due) continue;
                idx[n++] = (uint16_t)a;
                memcpy(last_sent[a], pos[a], 12), last_t[a] = now;
                if (rule == 1) net_repl_sent(&slot[a], pos[a], rot0, now, tok);
            }
            if (n && nfl < 256) {
                rng = rng * 1664525u + 1013904223u;
                bool lost = (rng >> 8) % 100 < 20;
                rng = rng * 1664525u + 1013904223u;
                bool ack_lost = (rng >> 8) % 100 < 20;
                fl[nfl].at = now + 0.06, fl[nfl].tok = tok, fl[nfl].n = n, fl[nfl].lost = lost, fl[nfl].ack_lost = ack_lost;
                memcpy(fl[nfl].idx, idx, (size_t)n * sizeof idx[0]);
                for (int k = 0; k < n; k++) memcpy(fl[nfl].pos[k], pos[idx[k]], 12);
                // (the ack comes back with the client's next packet: half a round trip later)
                if (!lost) fl[nfl].at = now + 0.06;
                nfl++;
                if (rule == 1) net_repl_log(&log, tok, idx, n);
                tok++;
            }
            if (now > 2.0 && converged < 0.0) {
                bool all = true;
                for (int a = 0; a < NA && all; a++) all = fabsf(client[a][0] - pos[a][0]) < 0.5f;
                if (all) converged = now - 2.0;
            }
        }
        if (converged < 0.0) converged = 9.9;
        if (converged > worst) worst = converged;
      }
      printf("[RealEngine] net-repl: %s: every actor where the server is at most %.0f ms after they stopped (40 runs, 20%% loss)\n",
             rule ? "confirmed baseline" : "old rule (changed + 1 s refresh)", worst * 1000.0);
      if (rule == 0) old_worst = worst;
      else RCHECK(worst < 0.8 && worst * 3.0 < old_worst, "converged in %.0f ms at worst (the old rule %.0f)", worst * 1000.0, old_worst * 1000.0);
    }
    // the clock: 40 ms behind its target, caught up within half a second without a jump
    double play = 10.0, target = 10.04, maxstep = 0.0;
    for (int i = 0; i < 60; i++) {
        double before = play;
        target += 1.0 / 120.0;
        net_repl_clock(&play, target, 1.0 / 120.0);
        if (play - before > maxstep) maxstep = play - before;
    }
    RCHECK(fabs(target - play) < 0.01 && maxstep < 1.0 / 120.0 * 1.11, "the clock: %.1f ms off, a step of %.2f ms", (target - play) * 1000.0, maxstep * 1000.0);
    RCHECK(net_repl_delay(1.0 / 30.0, 5.0f, 0.05f, 0.1) > 0.1 - 1e-9 && net_repl_delay(1.0 / 30.0, 20.0f, 0.12f, 0.05) > 4.0 / 30.0,
           "the delay doesn't grow with the loss");
    // the history: a second back, interpolated
    NetReplHist hh;
    memset(&hh, 0, sizeof hh);
    for (int i = 0; i <= 30; i++) {
        float hp[3] = { (float)i * 20.0f, 0, 0 };
        net_repl_hist_push(&hh, i / 30.0, hp);
    }
    float at[3];
    RCHECK(net_repl_hist_at(&hh, 0.5 + 1.0 / 60.0, at) && fabsf(at[0] - 310.0f) < 0.01f, "the history gave %.1f (want 310)", at[0]);
    if (!fails) printf("[RealEngine] net-repl self-test: ok\n");
#undef RCHECK
    return fails;
}

// --- (lote 3) the delta's test: 64 actors (48 walking and turning, 16 standing) over 10 s at 30 Hz, a snapshot a tick,
// 10 % of them lost, the acks a 100 ms round trip later: the same states written whole (the old way) and as deltas
static uint32_t d_rand(uint32_t* s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }
bool net_repl_delta_selftest(void) {
    enum { N = 64, TICKS = 300, RTT_TICKS = 3 };
    static NetReplSlot slots[N];
    static NetReplRing ring[N];
    static NetReplLog log;
    memset(slots, 0, sizeof slots), memset(ring, 0, sizeof ring), memset(&log, 0, sizeof log);
    float pos[N][3], yaw[N], spd[N];
    uint32_t rs = 12345u;
    for (int i = 0; i < N; i++) {
        pos[i][0] = (float)(d_rand(&rs) % 20000) - 10000.0f, pos[i][1] = (float)(d_rand(&rs) % 20000) - 10000.0f, pos[i][2] = 100.0f;
        yaw[i] = (float)(d_rand(&rs) % 360), spd[i] = i < 48 ? 300.0f + (float)(d_rand(&rs) % 300) : 0.0f;
    }
    struct { uint32_t tok; int due; } inflight[TICKS + 8];
    memset(inflight, 0, sizeof inflight);
    uint64_t bytes_full = 0, bytes_delta = 0;
    uint32_t states = 0, deltas = 0, wrong = 0, lost = 0, decoded = 0;
    uint8_t buf[NET_MAX_MESSAGE * 4], buf2[NET_MAX_MESSAGE * 4];
    const double dt = 1.0 / 30.0;
    double t0 = 0.0, enc_ms = 0.0;
    for (int tick = 0; tick < TICKS; tick++) {
        double now = tick * dt;
        // the acks of the packets a round trip ago (the lost ones never come back)
        for (int k = 0; k <= tick; k++)
            if (inflight[k].tok && inflight[k].due == tick) net_repl_on_ack(&log, slots, N, inflight[k].tok), inflight[k].tok = 0;
        // the actors move: the walkers turn now and then
        for (int i = 0; i < N; i++) {
            if (spd[i] <= 0.0f) continue;
            if (d_rand(&rs) % 60 == 0) yaw[i] += (float)(d_rand(&rs) % 120) - 60.0f;
            pos[i][0] += cosf(yaw[i] * 0.0174533f) * spd[i] * (float)dt, pos[i][1] += sinf(yaw[i] * 0.0174533f) * spd[i] * (float)dt;
        }
        NetWriter wf = { buf, 0, sizeof buf, false }, wd = { buf2, 0, sizeof buf2, false };
        uint16_t idx[NET_REPL_PER_MSG];
        float sp[NET_REPL_PER_MSG][3], sr[NET_REPL_PER_MSG][3];
        NetReplQ sent_q[NET_REPL_PER_MSG];
        int n = 0;
        double te = re_time_seconds();
        for (int i = 0; i < N && n < NET_REPL_PER_MSG; i++) {
            float rot[3] = { 0, yaw[i], 0 }, vel[3] = { cosf(yaw[i] * 0.0174533f) * spd[i], sinf(yaw[i] * 0.0174533f) * spd[i], 0 };
            if (!net_repl_due(&slots[i], pos[i], rot, now, 0.15)) continue;
            net_repl_write_id(&wf, (uint32_t)i), net_repl_write_state(&wf, pos[i], rot, vel); // (whole: the old way)
            NetReplQ q;
            net_repl_quantize(pos[i], rot, vel, &q);
            uint8_t before_seq = slots[i].seq, acked_ok = slots[i].dvalid;
            net_repl_write_id(&wd, (uint32_t)i), net_repl_write_delta(&wd, &slots[i], &q);
            deltas += acked_ok && (uint8_t)(before_seq - slots[i].acked_seq) < 16u && before_seq != slots[i].acked_seq;
            memcpy(sp[n], pos[i], 12), memcpy(sr[n], rot, 12), sent_q[n] = q;
            idx[n++] = (uint16_t)i;
        }
        enc_ms += (re_time_seconds() - te) * 1000.0;
        if (!n) continue;
        uint32_t tok = (uint32_t)tick + 1u;
        for (int q = 0; q < n; q++) net_repl_sent(&slots[idx[q]], sp[q], sr[q], now, tok);
        net_repl_log(&log, tok, idx, n);
        bytes_full += (uint64_t)wf.len + 3u, bytes_delta += (uint64_t)wd.len + 3u, states += (uint32_t)n;
        bool lose = d_rand(&rs) % 10 == 0;
        if (lose) { lost++; continue; }
        inflight[tick].tok = tok, inflight[tick].due = tick + RTT_TICKS;
        // the client: each state decoded against its ring, compared with what the server meant
        NetReader rd = { buf2, wd.len, 0, false };
        for (int q = 0; q < n; q++) {
            uint32_t id = net_repl_read_id(&rd);
            NetReplQ got;
            bool ok = id < N && net_repl_read_delta(&rd, &ring[id], &got);
            if (!ok || memcmp(got.p, sent_q[q].p, sizeof got.p) || got.a[1] != sent_q[q].a[1] || got.f != sent_q[q].f ||
                ((got.f & 2) && memcmp(got.v, sent_q[q].v, sizeof got.v)))
                wrong++;
            else
                decoded++;
        }
    }
    (void)t0;
    double secs = TICKS * dt, red = bytes_full ? 100.0 * (1.0 - (double)bytes_delta / (double)bytes_full) : 0.0;
    printf("[RealEngine] net_delta: %u states in %.0f s (%u as deltas), %u packets lost: whole %.2f kB/s, delta %.2f kB/s: %.1f %% less\n", states, secs,
           deltas, lost, bytes_full / secs / 1000.0, bytes_delta / secs / 1000.0, red);
    printf("[RealEngine] net_delta: %u decoded exact on the client, %u wrong; encoding %.3f ms for the 10 s\n", decoded, wrong, enc_ms);
    bool ok = wrong == 0 && decoded > 0 && red > 25.0 && deltas > states / 2;
    printf("[RealEngine] net_delta: %s\n", ok ? "PASSED" : "FAILED");
    return ok;
}
