// FarmWorkers (S27, notas-dev/plugins-genero.md; API v2: N14's autopilot over the controls): hired hands that work a field.
//  - a component, Farm Worker, on a tractor with its implement: hired (Working) on a Field (an actor with a Contract
//    Field's, a Land Plot's or a Crop Plot's Width x Length), it drives the field in lanes Lane Width cm apart along its
//    length, out and back (its implement lowered on a lane, raised on the turn at the headland), at Speed km/h, slower
//    into the turns; done, it stops, raises the implement and lets go (On Work Done); paid Wage an hour of the game's
//    clock from the farm's Money (Farm: Economy), stopping when there is none (On Worker Unpaid);
//  - nodes: Hire Worker, Dismiss Worker, Get Worker (Lane, Lanes, Progress, Paid).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Farm Worker"
#define MAXW 8

typedef struct Wk {
    uint32_t id, field;
    bool on, done;
    int lane, lanes, leg;    // leg 0: down the lane, 1: the turn to the next
    float ox, oy, ux, uy, vx, vy, len, wid; // the field's corner, its length's and width's axes (unit), sizes (cm)
    float last_hour, paid, speed_i;
} Wk;
static Wk g_w[MAXW];
static uint32_t g_nw;

static float get_f(uint32_t id, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fb;
}
static void set_f(uint32_t id, const char* comp, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, comp, field, &v);
}
static Wk* wk(uint32_t id) {
    for (uint32_t i = 0; i < g_nw; i++)
        if (g_w[i].id == id) return &g_w[i];
    if (g_nw >= MAXW || !id) return NULL;
    memset(&g_w[g_nw], 0, sizeof g_w[0]);
    g_w[g_nw].id = id, g_w[g_nw].last_hour = -1.0f;
    return &g_w[g_nw++];
}
static void fire(const char* ev, uint32_t id) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    re_value_set_actor(&v, id);
    g_api->fire_event(ev, id, &v, 1);
}
// the field's rectangle: whichever of the farm plugins' components it has (its yaw: the lanes along its length)
static bool field_rect(Wk* w) {
    static const char* const C[3] = { "Contract Field", "Land Plot", "Crop Plot" };
    float c[3], yaw = 0.0f, W = 0.0f, L = 0.0f;
    if (!g_api->actor_location(w->field, c)) return false;
    for (int k = 0; k < 3 && W <= 0.0f; k++) W = get_f(w->field, C[k], "Width", 0.0f), L = get_f(w->field, C[k], "Length", 0.0f);
    if (W <= 0.0f || L <= 0.0f) return false;
    g_api->actor_yaw(w->field, &yaw);
    // its length along x by its yaw (the longer side driven: fewer turns)
    float cy = cosf(yaw * 0.0174533f), sy = sinf(yaw * 0.0174533f);
    if (W >= L) w->ux = cy, w->uy = sy, w->vx = -sy, w->vy = cy, w->len = W, w->wid = L;
    else w->ux = -sy, w->uy = cy, w->vx = cy, w->vy = sy, w->len = L, w->wid = W;
    w->ox = c[0] - w->ux * w->len * 0.5f - w->vx * w->wid * 0.5f, w->oy = c[1] - w->uy * w->len * 0.5f - w->vy * w->wid * 0.5f;
    float lw = fmaxf(get_f(w->id, COMP, "Lane Width", 300.0f), 50.0f);
    w->lanes = (int)ceilf(w->wid / lw);
    return true;
}
// the lane's end the tractor drives to now (world cm): along the lane its length, then across to the next one
static void target(const Wk* w, float lw, float head, float out[2]) {
    float across = (w->lane + 0.5f) * lw;
    bool back = w->lane & 1;
    float along = w->leg == 0 ? (back ? -head : w->len + head) : (back ? -head : w->len + head);
    if (w->leg == 1) across = (w->lane + 1.5f) * lw; // (the turn: to the next lane's start, out at the headland)
    out[0] = w->ox + w->ux * along + w->vx * across, out[1] = w->oy + w->uy * along + w->vy * across;
}
static void stop(Wk* w) {
    w->on = false;
    g_api->vehicle_steer(w->id, 0.0f, -1.0f, false);
    g_api->vehicle_set_hitch_lift(w->id, 1.0f);
    set_f(w->id, COMP, "Working", 0.0f);
}

// --- the nodes ---
static void n_hire(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    Wk* w = wk(re_value_actor(&in[0]));
    bool ok = false;
    if (w) {
        w->field = re_value_actor(&in[1]), w->lane = 0, w->leg = 0, w->done = false, w->paid = 0.0f;
        ok = field_rect(w);
        if (ok) set_f(w->id, COMP, "Working", 1.0f), w->on = true;
    }
    out[0].v[0] = ok ? 1.0f : 0.0f;
}
static void n_dismiss(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    Wk* w = wk(re_value_actor(&in[0]));
    if (w && w->on) stop(w);
}
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    Wk* w = wk(re_value_actor(&in[0]));
    out[0].v[0] = w ? (float)w->lane : 0.0f, out[1].v[0] = w ? (float)w->lanes : 0.0f;
    out[2].v[0] = w && w->lanes ? fminf((float)w->lane / (float)w->lanes, 1.0f) : 0.0f, out[3].v[0] = w ? w->paid : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_nw = 0;
        return;
    }
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    for (uint32_t i = 0; i < g_nw; i++) {
        Wk* w = &g_w[i];
        if (!w->on || !g_api->actor_valid(w->id)) continue;
        float p[3], st[8] = { 0 }, yaw = 0.0f;
        if (!g_api->actor_location(w->id, p) || !g_api->vehicle_state(w->id, st)) continue;
        g_api->actor_yaw(w->id, &yaw);
        // the wage by the game's hours
        float hours = cal[7] * 24.0f;
        if (w->last_hour >= 0.0f && hours > w->last_hour) {
            float cost = (hours - w->last_hour) * get_f(w->id, COMP, "Wage", 20.0f);
            uint32_t e[1];
            if (g_api->component_actors("Farm Economy", e, 1)) {
                RePluginValue v;
                memset(&v, 0, sizeof v);
                g_api->component_get(e[0], "Farm Economy", "Money", &v);
                if (v.v[0] < cost) {
                    stop(w), fire("On Worker Unpaid", w->id);
                    continue;
                }
                v.v[0] -= cost;
                g_api->component_set(e[0], "Farm Economy", "Money", &v);
            }
            w->paid += cost;
        }
        w->last_hour = hours;
        float lw = fmaxf(get_f(w->id, COMP, "Lane Width", 300.0f), 50.0f), head = get_f(w->id, COMP, "Headland", 600.0f);
        float t[2];
        target(w, lw, head, t);
        float dx = t[0] - p[0], dy = t[1] - p[1], d = sqrtf(dx * dx + dy * dy);
        // there: the lane done (a turn next), or the turn done (the next lane); the last lane: done
        if (d < (w->leg == 0 ? 250.0f : 300.0f)) {
            if (w->leg == 0) {
                if (w->lane + 1 >= w->lanes) {
                    w->lane = w->lanes, w->done = true;
                    stop(w), fire("On Work Done", w->id);
                    continue;
                }
                w->leg = 1;
            } else w->leg = 0, w->lane++;
            continue;
        }
        if (w->leg == 1) { // (the turn: a tractor turns wider than a lane; the next one taken once it points down it)
            Wk nx = *w;
            nx.leg = 0, nx.lane = w->lane + 1;
            float t2[2];
            target(&nx, lw, head, t2);
            float e2 = atan2f(t2[1] - p[1], t2[0] - p[0]) * 57.29578f - yaw;
            while (e2 > 180.0f) e2 -= 360.0f;
            while (e2 < -180.0f) e2 += 360.0f;
            if (fabsf(e2) < 50.0f && d < lw * 2.0f + 600.0f) {
                w->leg = 0, w->lane++;
                continue;
            }
        }
        // on a lane: toward a point on its line Lookahead cm ahead of where it is along it (it comes back onto the line
        // after a wide turn, the plow on the lane, not across the field to its end); in the turn: toward the next start
        float aim[2] = { t[0], t[1] };
        if (w->leg == 0) {
            float s = (p[0] - w->ox) * w->ux + (p[1] - w->oy) * w->uy, look = get_f(w->id, COMP, "Lookahead", 450.0f);
            float across = (w->lane + 0.5f) * lw, end = (w->lane & 1) ? -head : w->len + head;
            float a = (w->lane & 1) ? fmaxf(s - look, end) : fminf(s + look, end);
            aim[0] = w->ox + w->ux * a + w->vx * across, aim[1] = w->oy + w->uy * a + w->vy * across;
        }
        float want = atan2f(aim[1] - p[1], aim[0] - p[0]) * 57.29578f, err = want - yaw;
        while (err > 180.0f) err -= 360.0f;
        while (err < -180.0f) err += 360.0f;
        float steer = fmaxf(fminf(err / 35.0f, 1.0f), -1.0f);
        float v_want = get_f(w->id, COMP, "Speed", 8.0f) * (w->leg == 1 ? 0.5f : 1.0f) * (fabsf(err) > 40.0f ? 0.5f : 1.0f);
        if (w->leg == 0 && d < 600.0f) v_want *= 0.6f;
        float e = v_want - st[0];
        w->speed_i = fmaxf(fminf(w->speed_i + e * dt * 0.05f, 0.6f), -0.3f);
        float thr = fmaxf(fminf(0.3f + e * 0.08f + w->speed_i, 1.0f), -1.0f);
        g_api->vehicle_steer(w->id, steer, thr, true);
        g_api->vehicle_set_hitch_lift(w->id, w->leg == 0 && fabsf(err) < 30.0f ? 0.0f : 1.0f); // (lowered on the lane, up in the turn)
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the autopilot)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Hire Worker", "Farm|Workers", "Vehicle's worker drives Field in lanes with its implement (Hired false: no field to work).", "i:actor:Vehicle,i:actor:Field,o:bool:Hired", false, n_hire, NULL);
    ok &= api->add_function(me, "Dismiss Worker", "Farm|Workers", "Vehicle's worker stops and lets go of it.", "i:actor:Vehicle", false, n_dismiss, NULL);
    ok &= api->add_function(me, "Get Worker", "Farm|Workers", "Vehicle's worker: the Lane it is on, the field's Lanes, its Progress (0-1) and what it was Paid.",
                            "i:actor:Vehicle,o:int:Lane,o:int:Lanes,o:float:Progress,o:float:Paid", true, n_get, NULL);
    ok &= api->add_event(me, "On Work Done", "Farm|Workers", "Vehicle's worker finished the field.", "o:actor:Vehicle");
    ok &= api->add_event(me, "On Worker Unpaid", "Farm|Workers", "There is no money for Vehicle's worker's wage: it stopped.", "o:actor:Vehicle");
    ok &= api->add_component(me, COMP, "Farm|Workers",
                             "A hired hand on a tractor: Hire Worker on a field and it drives it in lanes Lane Width cm apart (the implement down on each, up at the Headland; it follows the line Lookahead cm ahead) at Speed km/h, paid Wage an hour.",
                             "bool:Working=0,float:Lane Width=300,float:Headland=600,float:Speed=8,float:Wage=20,float:Lookahead=450");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
