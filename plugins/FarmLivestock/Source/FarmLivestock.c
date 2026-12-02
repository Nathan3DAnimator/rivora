// FarmLivestock (S16, notas-dev/plugins-genero.md; API v2): animals in a pen, their needs and what they give.
//  - a component, Animal Pen, on an actor (the pen's middle: Width x Length cm): its Animals of a Species (0 cows, 1 sheep,
//    2 chickens, 3 pigs) walk about inside it (made in play: a body and a head each, they wander, graze, turn); every
//    day of the calendar each eats its food (kg), drinks its water (L) and soils its straw; fed, watered and bedded they
//    give their product (milk L, wool kg, eggs, a pig's weight kg) by their Productivity; hungry or thirsty their health
//    and productivity fall (On Hungry);
//  - feeding: a hay or silage bale (Farm: Bales) left within its Trough Range is eaten (straw: their bedding); a
//    vehicle's bin of silage or grain stopped there empties into the trough; Add Food / Add Water / Add Straw;
//  - Collect Product sells what they gave into the farm's Money (Farm: Economy), Buy Animals adds some (their price);
//  - a chunk in the progress saves (S16L): each pen's stock, by its actor's name.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define COMP "Animal Pen"
#define MAXP 8
#define MAXAN 40

typedef struct Species { const char* name; float food, water, straw, product, price_product, price_animal, size, speed; float rgb[3]; } Species;
static const Species SP[4] = { // a head a day: food kg, water L, straw kg, product (L, kg, eggs, kg), its price, an animal's, its size (cm), walk (cm/s)
    { "Cow", 25.0f, 60.0f, 3.0f, 25.0f, 0.45f, 1400.0f, 240.0f, 60.0f, { 0.25f, 0.18f, 0.12f } },
    { "Sheep", 3.0f, 6.0f, 0.6f, 0.05f, 2.5f, 180.0f, 120.0f, 50.0f, { 0.82f, 0.80f, 0.74f } },
    { "Chicken", 0.12f, 0.25f, 0.05f, 0.85f, 0.18f, 12.0f, 40.0f, 35.0f, { 0.85f, 0.62f, 0.35f } },
    { "Pig", 3.5f, 9.0f, 1.2f, 0.75f, 2.2f, 250.0f, 150.0f, 45.0f, { 0.88f, 0.62f, 0.58f } },
};
typedef struct Animal { uint32_t body, head; float x, y, yaw, tx, ty, wait; } Animal;
typedef struct Pen { uint32_t id; char name[64]; int species; Animal a[MAXAN]; uint32_t n; float last_day; uint32_t rng; bool hungry_said; } Pen;
static Pen g_p[MAXP];
static uint32_t g_np;

static float get_f(uint32_t id, const char* field, float fb) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, COMP, field, &v) ? v.v[0] : fb;
}
static void set_f(uint32_t id, const char* field, float x) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    v.v[0] = x;
    g_api->component_set(id, COMP, field, &v);
}
static float rnd(Pen* p) { // (its own little generator: the same walk each run)
    p->rng = p->rng * 1664525u + 1013904223u;
    return (float)(p->rng >> 8) / 16777216.0f;
}
static float money_add(float x) {
    uint32_t e[1];
    if (!g_api->component_actors("Farm Economy", e, 1)) return x;
    RePluginValue v;
    memset(&v, 0, sizeof v);
    g_api->component_get(e[0], "Farm Economy", "Money", &v);
    if (x < 0.0f && v.v[0] < -x) return 0.0f;
    v.v[0] += x;
    g_api->component_set(e[0], "Farm Economy", "Money", &v);
    return x;
}
static void animal_pick(Pen* p, Animal* a, float c[3], float hw, float hl) {
    a->tx = c[0] + (rnd(p) * 2.0f - 1.0f) * hw * 0.85f, a->ty = c[1] + (rnd(p) * 2.0f - 1.0f) * hl * 0.85f;
    a->wait = rnd(p) * 4.0f; // (grazing a while first)
}
static void animal_make(Pen* p, float c[3], float hw, float hl) {
    if (p->n >= MAXAN) return;
    const Species* s = &SP[p->species];
    Animal* a = &p->a[p->n];
    memset(a, 0, sizeof *a);
    a->x = c[0] + (rnd(p) * 2.0f - 1.0f) * hw * 0.8f, a->y = c[1] + (rnd(p) * 2.0f - 1.0f) * hl * 0.8f, a->yaw = rnd(p) * 360.0f;
    float sz = s->size * (0.85f + 0.3f * rnd(p));
    float body[3] = { a->x, a->y, c[2] + sz * 0.42f }, bs[3] = { sz / 100.0f, sz * 0.42f / 100.0f, sz * 0.45f / 100.0f }, rot[3] = { 0.0f, a->yaw, 0.0f };
    char name[48];
    snprintf(name, sizeof name, "%s_%s_%u", p->name, s->name, p->n + 1);
    a->body = g_api->actor_spawn(NULL, RE_SHAPE_CUBE, body, rot, bs, s->rgb, -1.0f, name); // (movable: they walk every frame)
    float hs = sz * 0.32f / 100.0f, head[3] = { a->x + cosf(a->yaw * 0.0174533f) * sz * 0.55f, a->y + sinf(a->yaw * 0.0174533f) * sz * 0.55f, c[2] + sz * 0.62f };
    float hsc[3] = { hs, hs, hs }, dark[3] = { s->rgb[0] * 0.7f, s->rgb[1] * 0.7f, s->rgb[2] * 0.7f };
    snprintf(name, sizeof name, "%s_%s_%u_Head", p->name, s->name, p->n + 1);
    a->head = g_api->actor_spawn(NULL, RE_SHAPE_SPHERE, head, NULL, hsc, dark, -1.0f, name);
    animal_pick(p, a, c, hw, hl);
    p->n++;
}
static Pen* pen(uint32_t id) {
    for (uint32_t i = 0; i < g_np; i++)
        if (g_p[i].id == id) return &g_p[i];
    if (g_np >= MAXP || !id) return NULL;
    Pen* p = &g_p[g_np++];
    memset(p, 0, sizeof *p);
    p->id = id, p->rng = id * 2654435761u + 1u, p->last_day = -1.0f;
    snprintf(p->name, sizeof p->name, "%s", g_api->actor_name(id));
    return p;
}
static float pen_c(uint32_t id, float c[3], float* hw, float* hl) {
    if (!g_api->actor_location(id, c)) return 0.0f;
    *hw = get_f(id, "Width", 2000.0f) * 0.5f, *hl = get_f(id, "Length", 1500.0f) * 0.5f;
    return 1.0f;
}

// --- the nodes ---
static void n_get(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    out[0].v[0] = get_f(id, "Animals", 0.0f), out[1].v[0] = get_f(id, "Food", 0.0f), out[2].v[0] = get_f(id, "Water", 0.0f), out[3].v[0] = get_f(id, "Product", 0.0f);
}
static void n_add(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)out;
    uint32_t id = re_value_actor(&in[0]);
    const char* field = (const char*)user;
    set_f(id, field, get_f(id, field, 0.0f) + fmaxf(in[1].v[0], 0.0f));
}
static void n_collect(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    int sp = (int)lroundf(get_f(id, "Species", 0.0f)) & 3;
    float amount = get_f(id, "Product", 0.0f);
    set_f(id, "Product", 0.0f);
    out[0].v[0] = amount, out[1].v[0] = money_add(amount * SP[sp].price_product);
}
static void n_buy(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t id = re_value_actor(&in[0]);
    int sp = (int)lroundf(get_f(id, "Species", 0.0f)) & 3, k = (int)lroundf(in[1].v[0]);
    float cost = (float)k * SP[sp].price_animal;
    bool ok = k > 0 && money_add(-cost) != 0.0f;
    if (ok) set_f(id, "Animals", get_f(id, "Animals", 0.0f) + (float)k);
    out[0].v[0] = ok ? 1.0f : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)user;
    if (!playing) {
        g_np = 0;
        return;
    }
    float cal[8] = { 0 };
    g_api->calendar_get(cal);
    uint32_t ids[MAXP], n = g_api->component_actors(COMP, ids, MAXP);
    for (uint32_t i = 0; i < n && i < MAXP; i++) {
        Pen* p = pen(ids[i]);
        float c[3], hw, hl;
        if (!p || !pen_c(p->id, c, &hw, &hl)) continue;
        p->species = (int)lroundf(get_f(p->id, "Species", 0.0f)) & 3;
        const Species* s = &SP[p->species];
        uint32_t want = (uint32_t)fminf(fmaxf(get_f(p->id, "Animals", 0.0f), 0.0f), (float)MAXAN);
        while (p->n < want) animal_make(p, c, hw, hl);
        while (p->n > want) p->n--, g_api->actor_destroy(p->a[p->n].body), g_api->actor_destroy(p->a[p->n].head);
        // feeding: hay and silage bales near the trough eaten into the food; straw ones into the bedding; a bin emptied in
        float trough = get_f(p->id, "Trough Range", 600.0f);
        static const char* const BT[3] = { "Bale.Hay", "Bale.Silage", "Bale.Straw" };
        for (int b = 0; b < 3; b++) {
            uint32_t bales[32], nb = g_api->actors_with_tag(BT[b], bales, 32);
            for (uint32_t k = 0; k < nb && k < 32; k++) {
                float bp[3];
                if (!g_api->actor_location(bales[k], bp) || hypotf(bp[0] - c[0], bp[1] - c[1]) > trough) continue;
                if (!g_api->actor_destroy(bales[k])) continue;
                if (b < 2) set_f(p->id, "Food", get_f(p->id, "Food", 0.0f) + 250.0f);
                else set_f(p->id, "Straw", get_f(p->id, "Straw", 0.0f) + 250.0f);
            }
        }
        uint32_t vs[16], nv = g_api->vehicles_list(vs, 16);
        for (uint32_t k = 0; k < nv && k < 16; k++) {
            float vp[3], st[8] = { 0 }, bin[8] = { 0 };
            if (!g_api->actor_location(vs[k], vp) || hypotf(vp[0] - c[0], vp[1] - c[1]) > trough + 300.0f || !g_api->vehicle_state(vs[k], st) || fabsf(st[0]) > 1.0f) continue;
            if (g_api->bin_info(vs[k], bin) && bin[0] > 1.0f && (bin[3] == RE_CARGO_SILAGE || bin[3] == RE_CARGO_GRAIN))
                set_f(p->id, "Food", get_f(p->id, "Food", 0.0f) + g_api->bin_take(vs[k], fminf(bin[0], 2000.0f * dt)));
        }
        // the days: they eat, drink, soil their straw and give their product
        if (p->last_day >= 0.0f && cal[7] > p->last_day) {
            float days = fminf(cal[7] - p->last_day, 400.0f), heads = (float)p->n;
            float need_f = s->food * heads * days, need_w = s->water * heads * days, need_s = s->straw * heads * days;
            float food = get_f(p->id, "Food", 0.0f), water = get_f(p->id, "Water", 0.0f), straw = get_f(p->id, "Straw", 0.0f);
            float rf = need_f > 0.0f ? fminf(food / need_f, 1.0f) : 1.0f, rw = need_w > 0.0f ? fminf(water / need_w, 1.0f) : 1.0f, rs = need_s > 0.0f ? fminf(straw / need_s, 1.0f) : 1.0f;
            set_f(p->id, "Food", fmaxf(food - need_f, 0.0f)), set_f(p->id, "Water", fmaxf(water - need_w, 0.0f)), set_f(p->id, "Straw", fmaxf(straw - need_s, 0.0f));
            float prod = fminf(rf, rw) * (0.75f + 0.25f * rs);
            float health = get_f(p->id, "Health", 1.0f);
            health = fminf(fmaxf(health + (prod > 0.8f ? 0.05f : -0.15f * (1.0f - prod)) * days, 0.0f), 1.0f);
            prod *= 0.4f + 0.6f * health;
            set_f(p->id, "Health", health), set_f(p->id, "Productivity", prod);
            set_f(p->id, "Product", get_f(p->id, "Product", 0.0f) + s->product * heads * days * prod);
            if (prod < 0.5f && !p->hungry_said) {
                p->hungry_said = true;
                RePluginValue v;
                memset(&v, 0, sizeof v);
                re_value_set_actor(&v, p->id);
                g_api->fire_event("On Hungry", p->id, &v, 1);
            } else if (prod >= 0.5f) p->hungry_said = false;
        }
        p->last_day = cal[7];
        // their walk: to a place in the pen, a while grazing there, then another
        for (uint32_t k = 0; k < p->n; k++) {
            Animal* a = &p->a[k];
            if (a->wait > 0.0f) {
                a->wait -= dt;
                continue;
            }
            float dx = a->tx - a->x, dy = a->ty - a->y, d = sqrtf(dx * dx + dy * dy);
            if (d < 20.0f) {
                animal_pick(p, a, c, hw, hl);
                continue;
            }
            float want_yaw = atan2f(dy, dx) * 57.29578f, dyaw = want_yaw - a->yaw;
            while (dyaw > 180.0f) dyaw -= 360.0f;
            while (dyaw < -180.0f) dyaw += 360.0f;
            a->yaw += fmaxf(fminf(dyaw, 90.0f * dt), -90.0f * dt);
            float step = fabsf(dyaw) < 45.0f ? fminf(s->speed * dt, d) : 0.0f;
            a->x += cosf(a->yaw * 0.0174533f) * step, a->y += sinf(a->yaw * 0.0174533f) * step;
            float sz = s->size;
            float bp[3] = { a->x, a->y, c[2] + sz * 0.42f }, hp[3] = { a->x + cosf(a->yaw * 0.0174533f) * sz * 0.55f, a->y + sinf(a->yaw * 0.0174533f) * sz * 0.55f, c[2] + sz * 0.62f };
            g_api->actor_set_location(a->body, bp), g_api->actor_set_yaw(a->body, a->yaw), g_api->actor_set_location(a->head, hp);
        }
    }
}

static uint32_t save_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t at = 4, k = 0;
    static const char* const F[7] = { "Animals", "Food", "Water", "Straw", "Product", "Health", "Productivity" };
    for (uint32_t i = 0; i < g_np && at + 92 <= cap; i++, k++) {
        memcpy((char*)buf + at, g_p[i].name, 64);
        for (int f = 0; f < 7; f++) {
            float v = get_f(g_p[i].id, F[f], 0.0f);
            memcpy((char*)buf + at + 64 + f * 4, &v, 4);
        }
        at += 92;
    }
    if (cap < 4 || !k) return 0;
    memcpy(buf, &k, 4);
    return at;
}
static void save_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    if (n < 4) return;
    uint32_t k, ids[MAXP], na = g_api->component_actors(COMP, ids, MAXP);
    memcpy(&k, buf, 4);
    static const char* const F[7] = { "Animals", "Food", "Water", "Straw", "Product", "Health", "Productivity" };
    for (uint32_t i = 0; i < k && 4 + (i + 1) * 92 <= n; i++) {
        const char* r = (const char*)buf + 4 + i * 92;
        for (uint32_t j = 0; j < na && j < MAXP; j++)
            if (!strncmp(g_api->actor_name(ids[j]), r, 64))
                for (int f = 0; f < 7; f++) {
                    float v;
                    memcpy(&v, r + 64 + f * 4, 4);
                    set_f(ids[j], F[f], v);
                }
    }
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1; // (an engine without the actors made in play)
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Get Pen", "Farm|Livestock", "Pen's Animals, its Food (kg), Water (L) and the Product they gave (milk L, wool kg, eggs, kg).",
                                "i:actor:Pen,o:int:Animals,o:float:Food,o:float:Water,o:float:Product", true, n_get, NULL);
    ok &= api->add_function(me, "Add Food", "Farm|Livestock", "Amount (kg) of feed into Pen's trough.", "i:actor:Pen,i:float:Amount", false, n_add, (void*)"Food");
    ok &= api->add_function(me, "Add Water", "Farm|Livestock", "Amount (L) of water into Pen's trough.", "i:actor:Pen,i:float:Amount", false, n_add, (void*)"Water");
    ok &= api->add_function(me, "Add Straw", "Farm|Livestock", "Amount (kg) of straw into Pen's bedding.", "i:actor:Pen,i:float:Amount", false, n_add, (void*)"Straw");
    ok &= api->add_function(me, "Collect Product", "Farm|Livestock", "What Pen's animals gave, collected and sold into the farm's Money: the Amount and the Money.",
                            "i:actor:Pen,o:float:Amount,o:float:Money", false, n_collect, NULL);
    ok &= api->add_function(me, "Buy Animals", "Farm|Livestock", "Count more animals into Pen, their price from the farm's Money.", "i:actor:Pen,i:int:Count,o:bool:Bought", false, n_buy, NULL);
    ok &= api->add_event(me, "On Hungry", "Farm|Livestock", "Pen's animals lack food or water: they give less, their health falls.", "o:actor:Pen");
    ok &= api->add_component(me, COMP, "Farm|Livestock",
                             "A pen (Width x Length cm): its Animals of a Species (0 cows, 1 sheep, 2 chickens, 3 pigs) walk in it; each day they eat their Food (kg), drink their Water (L), soil their Straw and give their Product by their Productivity and Health; bales and bins within Trough Range feed them.",
                             "int:Species=0,int:Animals=6,float:Width=2000,float:Length=1500,float:Food=0,float:Water=0,float:Straw=0,float:Product=0,float:Health=1,float:Productivity=1,float:Trough Range=600");
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_save_chunk(me, "S16L", save_write, save_read, NULL);
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
