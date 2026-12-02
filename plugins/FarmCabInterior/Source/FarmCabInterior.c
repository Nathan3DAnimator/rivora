// FarmCabInterior (S18, notas-dev/plugins-genero.md; API v2, N7's Widget Component): a cab that works.
//  - a component, Cab Interior, on a vehicle: with Cab View on, the player driving it sees from the seat (Seat X/Y/Z cm in
//    the vehicle), the look free around the cab (the mouse); its Dashboard (a Plane with a Widget Component: a Widget
//    Blueprint; one of the vehicle's components, so it rides with the cab) works: its texts
//    "Speed" (km/h), "RPM", "Gear", "Power" (kW), its Progress Bars "Fuel" (Farm: Fuel & Fluids' tank) and "Health" (the
//    engine's: Farm: Wear & Parts), and its Buttons, clicked by the look's ray and the left button (N7's pointer):
//    "Engine" (start / stop), "PTO" (on / off), "Hitch" (the three-point up / down);
//  - nodes: Set Cab View, Press Dashboard Button (a button by its name, as a click: the tests', a key's);
//  - events On Dashboard Button (the button's name).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Cab Interior"
#define MAXV 8

static struct { uint32_t id; bool engine, pto; float lift; } g_v[MAXV]; // (what its buttons toggled)
static uint32_t g_nv;

static float get_f(uint32_t id, const char* comp, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fb;
}
static int slot(uint32_t id) {
    for (uint32_t i = 0; i < g_nv; i++)
        if (g_v[i].id == id) return (int)i;
    if (g_nv >= MAXV) return -1;
    memset(&g_v[g_nv], 0, sizeof g_v[0]);
    g_v[g_nv].id = id, g_v[g_nv].lift = 1.0f;
    return (int)g_nv++;
}
static void press(uint32_t veh, const char* button) {
    int i = slot(veh);
    if (i < 0) return;
    float st[8] = { 0 };
    g_api->vehicle_state(veh, st);
    if (!strcmp(button, "Engine")) g_v[i].engine = !(st[1] > 1.0f), g_api->vehicle_engine(veh, g_v[i].engine);
    else if (!strcmp(button, "PTO")) g_v[i].pto = !g_v[i].pto, g_api->vehicle_set_pto(veh, g_v[i].pto);
    else if (!strcmp(button, "Hitch")) g_v[i].lift = g_v[i].lift > 0.5f ? 0.0f : 1.0f, g_api->vehicle_set_hitch_lift(veh, g_v[i].lift);
    else return;
    RePluginValue v[2];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], veh);
    g_api->set_string(&v[1], button);
    g_api->fire_event("On Dashboard Button", veh, v, 2);
}

// --- the nodes ---
static void n_view(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = in[1].v[0] != 0.0f ? 1.0f : 0.0f;
    g_api->component_set(re_value_actor(&in[0]), COMP, "Cab View", &v);
}
static void n_press(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)out;
    press(re_value_actor(&in[0]), re_value_string(&in[1]));
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user, (void)dt;
    if (!playing) {
        g_nv = 0;
        return;
    }
    uint32_t ids[MAXV], n = g_api->component_actors(COMP, ids, MAXV);
    for (uint32_t i = 0; i < n && i < MAXV; i++) {
        uint32_t v = ids[i];
        float seat[3] = { get_f(v, COMP, "Seat X", 40.0f), get_f(v, COMP, "Seat Y", 0.0f), get_f(v, COMP, "Seat Z", 230.0f) };
        g_api->vehicle_cab_view(v, get_f(v, COMP, "Cab View", 1.0f) != 0.0f, seat);
        // its dashboard: a Plane with a Widget Component on the vehicle (one of its components: it rides with it)
        RePluginValue dv;
        memset(&dv, 0, sizeof dv);
        uint32_t dash = g_api->component_get(v, COMP, "Dashboard", &dv) ? re_value_actor(&dv) : 0u;
        if (!dash || !g_api->actor_valid(dash)) continue;
        // its gauges
        float st[8] = { 0 };
        char t[32];
        g_api->vehicle_state(v, st);
        snprintf(t, sizeof t, "%.0f km/h", fabsf(st[0])), g_api->widget_text(dash, "Speed", t);
        snprintf(t, sizeof t, "%.0f rpm", st[1]), g_api->widget_text(dash, "RPM", t);
        if (st[2] < 0.0f) snprintf(t, sizeof t, "R");
        else if (st[2] == 0.0f) snprintf(t, sizeof t, "N");
        else snprintf(t, sizeof t, "%.0f", st[2]);
        g_api->widget_text(dash, "Gear", t);
        snprintf(t, sizeof t, "%.0f kW", g_api->vehicle_engine_kw(v)), g_api->widget_text(dash, "Power", t);
        float cap = get_f(v, "Fuel & Fluids", "Diesel Capacity", 0.0f);
        if (cap > 0.0f) g_api->widget_percent(dash, "Fuel", get_f(v, "Fuel & Fluids", "Diesel", 0.0f) / cap);
        int ie = g_api->part_index(v, "Engine");
        float es[8];
        if (ie >= 0 && g_api->part_state(v, ie, es)) g_api->widget_percent(dash, "Health", es[1]);
        static const char* const B[3] = { "Engine", "PTO", "Hitch" };
        for (int b = 0; b < 3; b++)
            if (g_api->widget_clicked(dash, B[b])) press(v, B[b]);
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the cab view)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Set Cab View", "Farm|Cab Interior", "Vehicle's driver sees from the seat (On) or the chase camera behind it.", "i:actor:Vehicle,i:bool:On", false, n_view, NULL);
    ok &= api->add_function(me, "Press Dashboard Button", "Farm|Cab Interior", "Vehicle's dashboard Button (Engine, PTO, Hitch) pressed, as a click on it.", "i:actor:Vehicle,i:string:Button", false, n_press, NULL);
    ok &= api->add_event(me, "On Dashboard Button", "Farm|Cab Interior", "A Button of Vehicle's dashboard was pressed (Engine, PTO, Hitch).", "o:actor:Vehicle,o:string:Button");
    ok &= api->add_component(me, COMP, "Farm|Cab Interior",
                             "The cab: the driver's eye at the Seat (X, Y, Z cm in the vehicle) with Cab View, looking around freely; its Dashboard (a Plane with a Widget Component, on the vehicle), its gauges (Speed, RPM, Gear, Power, Fuel, Health) and buttons (Engine, PTO, Hitch) clicked by the look.",
                             "float:Seat X=40,float:Seat Y=0,float:Seat Z=230,bool:Cab View=1,actor:Dashboard");
    ok &= api->add_tick(me, on_tick, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
