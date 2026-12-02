// HorrorSurvivalInventory (T18, notas-dev/plugins-genero.md; API v2): the survival horror bag on top of the Inventory.
//  - components Item Size (an item's Width x Height in the grid; the rest 1x1) and Item Recipe (A + B = Result), one an
//    actor (a rules actor holds as many as it needs), and Survival Rules (one in the level: the Ammo Item);
//  - a component, Survival Bag (on the player): a grid Columns x Rows the carried items must fit in, by their sizes
//    (a greedy packing, the biggest first); Can Carry / Pick Up Item refuse what doesn't fit;
//  - a component, Item Box (any number: they all share one store, as the genre's boxes): Store In Box / Take From Box; the
//    store is saved with the progress (its own chunk, SBOX);
//  - nodes: Can Carry, Pick Up Item, Combine Items, Use Ammo, Store In Box, Take From Box, Get Bag State; events
//    On Combined, On Out Of Ammo, On Bag Full.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plugin_api.h"

static const RePluginApi* g_api;
#define SR "Survival Rules"
#define SB "Survival Bag"
#define IB "Item Box"
#define IS "Item Size"
#define IR "Item Recipe"
#define MAXI 64

static float get_f(uint32_t id, const char* comp, const char* field, float fallback) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? v.v[0] : fallback;
}
static const char* get_s(uint32_t id, const char* comp, const char* field) {
    RePluginValue v;
    memset(&v, 0, sizeof v);
    return g_api->component_get(id, comp, field, &v) ? re_value_string(&v) : "";
}
static uint32_t rules(void) {
    uint32_t ids[1];
    return g_api->component_actors(SR, ids, 1) ? ids[0] : 0;
}
static uint32_t bag_owner(void) {
    uint32_t p = g_api->player_pawn();
    RePluginValue v;
    return p && g_api->component_get(p, SB, "Columns", &v) ? p : 0;
}
static void ev(const char* name, uint32_t a, const char* item, float n) {
    RePluginValue v[3];
    memset(v, 0, sizeof v);
    re_value_set_actor(&v[0], a), g_api->set_string(&v[1], item ? item : ""), v[2].v[0] = n;
    g_api->fire_event(name, a, v, 3);
}

// an item's size: its Item Size (the rest 1x1)
static void size_of(const char* item, int* w, int* h) {
    *w = *h = 1;
    uint32_t ids[MAXI], n = g_api->component_actors(IS, ids, MAXI);
    for (uint32_t i = 0; i < n && i < MAXI; i++)
        if (!strcmp(get_s(ids[i], IS, "Item"), item)) {
            int a = (int)get_f(ids[i], IS, "Width", 1.0f), b = (int)get_f(ids[i], IS, "Height", 1.0f);
            if (a > 0 && b > 0) *w = a, *h = b;
            return;
        }
}
// the carried items (their stacks: one cell set each) plus extra, packed into the grid: the cells used, or -1: no fit
typedef struct Piece { int w, h; } Piece;
static int cmp_piece(const void* a, const void* b) { return ((const Piece*)b)->w * ((const Piece*)b)->h - ((const Piece*)a)->w * ((const Piece*)a)->h; }
static int pack(uint32_t p, const char* extra) {
    int cols = (int)get_f(p, SB, "Columns", 6.0f), rows = (int)get_f(p, SB, "Rows", 4.0f);
    if (cols < 1 || rows < 1 || cols * rows > 256) return -1;
    Piece pc[MAXI + 1];
    int n = 0;
    char name[64];
    for (int s = 0; n < MAXI; s++) {
        int c = g_api->inventory_slot(p, s, name, sizeof name);
        if (c < 0) break;
        if (c > 0) size_of(name, &pc[n].w, &pc[n].h), n++;
    }
    if (extra && extra[0]) size_of(extra, &pc[n].w, &pc[n].h), n++;
    qsort(pc, (size_t)n, sizeof pc[0], cmp_piece);
    uint8_t grid[256];
    memset(grid, 0, sizeof grid);
    int used = 0;
    for (int i = 0; i < n; i++) { // the first place it fits, upright or turned
        bool placed = false;
        for (int turn = 0; turn < 2 && !placed; turn++) {
            int w = turn ? pc[i].h : pc[i].w, h = turn ? pc[i].w : pc[i].h;
            for (int y = 0; y + h <= rows && !placed; y++)
                for (int x = 0; x + w <= cols && !placed; x++) {
                    bool free_ = true;
                    for (int yy = 0; yy < h && free_; yy++)
                        for (int xx = 0; xx < w && free_; xx++) free_ = !grid[(y + yy) * cols + x + xx];
                    if (!free_) continue;
                    for (int yy = 0; yy < h; yy++)
                        for (int xx = 0; xx < w; xx++) grid[(y + yy) * cols + x + xx] = 1;
                    used += w * h, placed = true;
                }
        }
        if (!placed) return -1;
    }
    return used;
}

static void n_can(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t p = bag_owner();
    char have[64];
    bool stack = false; // (more of an item already carried goes on its stack: no new cell)
    for (int s = 0; p; s++) {
        int c = g_api->inventory_slot(p, s, have, sizeof have);
        if (c < 0) break;
        if (c > 0 && !strcmp(have, re_value_string(&in[0]))) stack = true;
    }
    out[0].v[0] = p && (stack || pack(p, re_value_string(&in[0])) >= 0) ? 1.0f : 0.0f;
}
static void n_pick(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    RePluginValue can;
    memset(&can, 0, sizeof can);
    n_can(in, &can, NULL);
    uint32_t p = bag_owner();
    if (!p) return;
    if (can.v[0] == 0.0f) {
        ev("On Bag Full", p, re_value_string(&in[0]), 0.0f);
        return;
    }
    int n = (int)in[1].v[0];
    out[0].v[0] = (float)g_api->inventory_add(p, re_value_string(&in[0]), n > 0 ? n : 1);
}
static void n_combine(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t p = bag_owner();
    const char *a = re_value_string(&in[0]), *b = re_value_string(&in[1]);
    if (!p || g_api->inventory_count(p, a) < 1 || g_api->inventory_count(p, b) < 1 || (!strcmp(a, b) && g_api->inventory_count(p, a) < 2)) return;
    uint32_t ids[MAXI], nr = g_api->component_actors(IR, ids, MAXI);
    for (uint32_t k = 0; k < nr && k < MAXI; k++) {
        const char *x = get_s(ids[k], IR, "A"), *y = get_s(ids[k], IR, "B");
        if ((!strcmp(x, a) && !strcmp(y, b)) || (!strcmp(x, b) && !strcmp(y, a))) {
            char z[64];
            snprintf(z, sizeof z, "%s", get_s(ids[k], IR, "Result"));
            g_api->inventory_remove(p, a, 1), g_api->inventory_remove(p, b, 1);
            int got = g_api->inventory_add(p, z, 1);
            g_api->set_string(&out[1], z);
            out[0].v[0] = got > 0 ? 1.0f : 0.0f;
            ev("On Combined", p, z, 1.0f);
            return;
        }
    }
}
static void n_ammo(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t p = bag_owner(), r = rules();
    const char* ammo = r ? get_s(r, SR, "Ammo Item") : "";
    int want = (int)in[0].v[0] > 0 ? (int)in[0].v[0] : 1;
    if (!p || !ammo[0]) return;
    int have = g_api->inventory_count(p, ammo);
    if (have < want) {
        ev("On Out Of Ammo", p, ammo, (float)have);
        out[1].v[0] = (float)have;
        return;
    }
    g_api->inventory_remove(p, ammo, want);
    out[0].v[0] = 1.0f, out[1].v[0] = (float)(have - want);
}
// the boxes' store (one for all of them), saved in the progress (SBOX: count, then name[48] + int each)
static struct { char name[48]; int count; } g_box[MAXI];
static uint32_t g_nbox;
static int box_count(const char* item) {
    for (uint32_t i = 0; i < g_nbox; i++)
        if (!strcmp(g_box[i].name, item)) return g_box[i].count;
    return 0;
}
static void box_set(const char* item, int count) {
    for (uint32_t i = 0; i < g_nbox; i++)
        if (!strcmp(g_box[i].name, item)) {
            if (count > 0) g_box[i].count = count;
            else g_box[i] = g_box[--g_nbox];
            return;
        }
    if (count > 0 && g_nbox < MAXI) snprintf(g_box[g_nbox].name, sizeof g_box[0].name, "%s", item), g_box[g_nbox++].count = count;
}
static uint32_t box_write(void* buf, uint32_t cap, void* user) {
    (void)user;
    uint32_t need = 4 + g_nbox * (48 + 4);
    if (!g_nbox || need > cap) return 0;
    uint8_t* b = buf;
    memcpy(b, &g_nbox, 4);
    for (uint32_t i = 0; i < g_nbox; i++) memcpy(b + 4 + i * 52, g_box[i].name, 48), memcpy(b + 4 + i * 52 + 48, &g_box[i].count, 4);
    return need;
}
static void box_read(const void* buf, uint32_t n, void* user) {
    (void)user;
    const uint8_t* b = buf;
    uint32_t k = 0;
    if (n >= 4) memcpy(&k, b, 4);
    g_nbox = 0;
    for (uint32_t i = 0; i < k && i < MAXI && 4 + (i + 1) * 52 <= n; i++) {
        memcpy(g_box[i].name, b + 4 + i * 52, 48), g_box[i].name[47] = 0;
        memcpy(&g_box[i].count, b + 4 + i * 52 + 48, 4);
        g_nbox++;
    }
}
static void n_store(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t p = bag_owner();
    const char* item = re_value_string(&in[0]);
    int n = (int)in[1].v[0] > 0 ? (int)in[1].v[0] : 1;
    if (!p || !item[0]) return;
    int took = g_api->inventory_remove(p, item, n);
    if (took > 0) box_set(item, box_count(item) + took);
    out[0].v[0] = (float)took;
}
static void n_take(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user;
    uint32_t p = bag_owner();
    const char* item = re_value_string(&in[0]);
    int n = (int)in[1].v[0] > 0 ? (int)in[1].v[0] : 1;
    if (!p || !item[0]) return;
    int have = box_count(item);
    if (have < n) n = have;
    RePluginValue a[2], c;
    memset(a, 0, sizeof a), memset(&c, 0, sizeof c);
    g_api->set_string(&a[0], item);
    n_can(a, &c, NULL);
    if (n <= 0 || c.v[0] == 0.0f) return; // (none there, or no room in the bag)
    int got = g_api->inventory_add(p, item, n);
    box_set(item, have - got);
    out[0].v[0] = (float)got;
}
static void n_state(const RePluginValue* in, RePluginValue* out, void* user) {
    (void)user, (void)in;
    uint32_t p = bag_owner(), r = rules();
    if (!p) return;
    int cells = (int)get_f(p, SB, "Columns", 6.0f) * (int)get_f(p, SB, "Rows", 4.0f), used = pack(p, NULL);
    out[0].v[0] = (float)(used < 0 ? cells : used), out[1].v[0] = (float)(used < 0 ? 0 : cells - used);
    const char* ammo = r ? get_s(r, SR, "Ammo Item") : "";
    out[2].v[0] = ammo[0] ? (float)g_api->inventory_count(p, ammo) : 0.0f;
}

static void on_tick(float dt, bool playing, void* user) {
    (void)dt, (void)user;
    static bool was;
    if (!playing && was) g_nbox = 0; // (the play over: the boxes empty for the next one, unless a progress load fills them)
    was = playing;
}

RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api) {
    g_api = api;
    if (api->version < 2 || api->size < sizeof(RePluginApi)) return 1;
    const char* me = api->plugin;
    bool ok = api->add_function(me, "Can Carry", "Horror|Survival Inventory", "Whether Item fits in the player's bag now (its size in the grid; more of a carried item stacks).", "i:string:Item,o:bool:Fits", true, n_can, NULL);
    ok &= api->add_function(me, "Pick Up Item", "Horror|Survival Inventory", "Count of Item into the bag if it fits (else On Bag Full). Added: how many went in.", "i:string:Item,i:int:Count,o:int:Added", false, n_pick, NULL);
    ok &= api->add_function(me, "Combine Items", "Horror|Survival Inventory", "A and B combined by an Item Recipe into its Result (both used up). Combined: false when no recipe makes them.",
                            "i:string:A,i:string:B,o:bool:Combined,o:string:Result", false, n_combine, NULL);
    ok &= api->add_function(me, "Use Ammo", "Horror|Survival Inventory", "Count of the rules' Ammo Item spent (a shot, a reload). Used: false when there's not enough (On Out Of Ammo); Left: what remains.",
                            "i:int:Count,o:bool:Used,o:int:Left", false, n_ammo, NULL);
    ok &= api->add_function(me, "Store In Box", "Horror|Survival Inventory", "Count of Item from the bag into the item boxes (one store for all of them). Stored: how many.", "i:string:Item,i:int:Count,o:int:Stored", false, n_store, NULL);
    ok &= api->add_function(me, "Take From Box", "Horror|Survival Inventory", "Count of Item out of the item boxes into the bag (if it fits). Taken: how many.", "i:string:Item,i:int:Count,o:int:Taken", false, n_take, NULL);
    ok &= api->add_function(me, "Get Bag State", "Horror|Survival Inventory", "The bag's cells used and free, and the ammo carried.", "o:int:Used,o:int:Free,o:int:Ammo", true, n_state, NULL);
    ok &= api->add_event(me, "On Combined", "Horror|Survival Inventory", "Two items were combined (the result).", "o:actor:Player,o:string:Item,o:int:Count");
    ok &= api->add_event(me, "On Out Of Ammo", "Horror|Survival Inventory", "Not enough ammo for the shot (what's left).", "o:actor:Player,o:string:Item,o:int:Count");
    ok &= api->add_event(me, "On Bag Full", "Horror|Survival Inventory", "An item didn't fit in the bag.", "o:actor:Player,o:string:Item,o:int:Count");
    ok &= api->add_component(me, SR, "Horror|Survival Inventory", "The level's survival rules: the Ammo Item (Use Ammo spends it).", "string:Ammo Item=DA_Ammo");
    ok &= api->add_component(me, IS, "Horror|Survival Inventory", "An item's size in the bag's grid (cells: Width x Height; an item without one is 1x1).", "string:Item,int:Width=1,int:Height=1");
    ok &= api->add_component(me, IR, "Horror|Survival Inventory", "A recipe: A and B combined make Result (Combine Items).", "string:A,string:B,string:Result");
    ok &= api->add_save_chunk(me, "SBOX", box_write, box_read, NULL);
    ok &= api->add_tick(me, on_tick, NULL);
    ok &= api->add_component(me, SB, "Horror|Survival Inventory", "The player's bag: a grid Columns x Rows the items must fit in by their sizes.", "int:Columns=6,int:Rows=4");
    ok &= api->add_component(me, IB, "Horror|Survival Inventory", "An item box: every box opens the same store (Store In Box, Take From Box).", "int:Index=0");
    return ok ? 0 : 2;
}
RE_PLUGIN_EXPORT void re_plugin_shutdown(void) {}
