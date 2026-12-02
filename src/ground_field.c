// Ground Field (N2): ground_field.h. The cells are two words: w0 = height (int16, 0.5 mm) | compaction << 16 |
// moisture << 24. See ground_field.h for the fields of w1. The tiles live in one
// pool shared by the fields; a field's table holds each tile's pool index + 1 (0: untouched). Play works copy on write:
// a field's base_table is the level's (the editor's, the file's) and a tile changed while playing gets a copy of its own,
// so Stop is the base table back and a progress save is the tiles that differ from their base.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _MSC_VER
#include <intrin.h> // (_BitScanForward64: the edge grids)
#endif

#include "calendar.h"
#include "ecs.h"
#include "ground_field.h"
#include "landscape.h"
#include "net_band_codec.h"
#include "platform.h"
#include "platform_files.h"
#include "render.h"
#include "render_gpu.h"
#include "save_progress.h"
#include "vkctx.h"
#include "water.h"
#include "zip_read.h" // (re_crc32: the co-op's layout hash)

#define TILE_CELLS (GF_TILE * GF_TILE)
#define TILE_WORDS (TILE_CELLS * 2u)
#define TILE_BYTES (TILE_WORDS * 4u)
#define MESH_WORDS 2048u              // 65536 mesh slots (GpuInstance ids[1] >> 16), a bit each
#define RGF_MAGIC 0x44464752u         // "RGFD"
#define RGF_VERSION GF_FILE_VERSION
#define GRND_VERSION GF_SAVE_VERSION
#define STAMP_MAX 4096u
#define STAGE_BYTES (1u << 20)        // a frame slot's staging: 128 tiles
#define MAX_CELLS 16384u              // a side (4 km at 25 cm)
#define H_STEP 0.05f                  // cm per height unit (0.5 mm)

typedef struct Field {
    bool used, file_dirty;
    Entity land;
    uint32_t land_index;              // (landscape_info's i, this frame)
    char name[32];
    float min[2], size, cell;         // world xy of cell (0, 0)'s corner, the side, a cell's side (cm)
    uint32_t cells, tiles;            // a side's
    uint8_t type;                     // the untouched cells' soil
    uint32_t* table;                  // tiles^2: pool index + 1 (0: untouched)
    uint32_t* base_table;             // the level's (Play: copy on write)
    uint32_t table_word;              // its table's first word in the GPU buffer
    double last_edit;
    // (N16) its landscape's fine blocks' weights for the GPU (landscape_deform_table): after its table, dwords words
    // (pw | ph << 16, the block's side, flags, the margin, then the bytes); dver the landscape's version copied
    uint32_t* dmir;
    uint32_t dwords, dver;
    bool ddirty;
} Field;

static struct {
    char root[600];
    Field f[GF_FIELDS];
    uint32_t* pool;                   // tile_cap tiles
    uint32_t tile_cap, ntiles;        // slots made (the high water), the ones in use
    uint32_t hw;                      // slots ever handed out (below: either in use or in the free list)
    uint32_t* free_list;
    uint32_t nfree;
    bool playing;
    // dirty, for the GPU
    uint8_t* tile_dirty;              // tile_cap
    uint32_t* dirty_list;
    uint32_t ndirty;
    bool tables_dirty, meshes_dirty, layout_dirty;
    uint32_t tables_cursor;           // (a big table goes up over several frames)
    uint32_t mesh_bits[MESH_WORDS];
    uint32_t mesh_key, mesh_frames;
    uint32_t pool_word, table_words;
    // the workers' stamps
    GroundBrush stamp[STAMP_MAX];
    volatile int32_t stamp_ready[STAMP_MAX];
    volatile int32_t nstamp;
    volatile int32_t dropped;
    uint32_t frame;
    GroundStats st;
    // (C1 / N11, net_coop.h) the co-op's view: a dirty byte (a bit a band) per pool slot, the slots with one (nd_in: in the
    // list), who owns each slot (field + 1) << 24 | tile index; grown with the pool
    uint8_t* nd;
    uint8_t* nd_in;
    uint32_t* nd_list;
    uint32_t* owner;
    uint32_t nnd;
    bool net_reserved;
} G;
static bool g_net_client;           // (ground_field_net_client; outside G: kept over a field_release)
static volatile int32_t g_net_dropped;
static uint32_t g_net_apply_fail;

static bool g_lodge_draw = true, g_straw_draw = true;
static int g_detail = 3; // ((N17) ground_field_set_quality)
static struct { uint8_t* p; uint32_t n; uint32_t applied; } g_pend; // (ground_field_save_read)
static uint32_t g_def_tile[TILE_WORDS];
static uint8_t g_def_type = 0xFF;

// (2026-11-27, chuva no solo: ground_field.h "Rain on the soil") the rain's layer: a toroidal window of 1 m cells around
// the camera, apart from the tiles. All static: nothing allocated
#define RN_CELLS (GF_RAIN_N * GF_RAIN_N)
#define RN_SLICES (RN_CELLS / GF_RAIN_SLICE)
#define RN_UNDER 0x80u                  // info: under a landscape (bits 0-3: the soil's type)
#define RN_SNAP ((int32_t)((GF_TILE * (uint32_t)GF_CELL_CM) / (uint32_t)GF_RAIN_CELL_CM)) // cells a tile
#define RN_STALE 30u                    // frames: a map older than this no longer says how hard it rains
#define RSOL_TAG 0x4C4F5352u            // "RSOL"
typedef struct RsolHead { uint32_t tag, n; int32_t first[2]; float open; uint32_t cursor; float acc[RN_SLICES]; } RsolHead;
#define RSOL_BYTES ((uint32_t)(sizeof(RsolHead) + RN_CELLS * 2u))
static struct {
    float m[RN_CELLS];
    uint8_t info[RN_CELLS];
    bool on, placed, cam_set, env_off;
    int32_t first[2];                   // the window's first cell (world, in 1 m cells)
    float open, cam[2];                 // the open sky's value; the camera (ground_field_fill_frame)
    float acc[RN_SLICES];               // each slice's game seconds since it was last done
    uint32_t cursor;
    float sum[RN_SLICES], max[RN_SLICES];
    uint32_t count[RN_SLICES];          // its cells under a landscape
    float wet_time, puddle_time, dry_time;
} RN;
static const float k_soil_dry[GF_SOIL_COUNT] = { 1.0f, 0.5f, 2.5f, 0.4f, 3.0f };
static float g_soil_dry[GF_SOIL_COUNT] = { 1.0f, 0.5f, 2.5f, 0.4f, 3.0f };

static void rain_clear(void) {
    const bool env_off = RN.env_off, cam_set = RN.cam_set;
    const float cx = RN.cam[0], cy = RN.cam[1];
    memset(&RN, 0, sizeof RN);
    RN.env_off = env_off, RN.cam_set = cam_set, RN.cam[0] = cx, RN.cam[1] = cy;
    RN.wet_time = 600.0f, RN.puddle_time = 90.0f, RN.dry_time = 2400.0f; // (ecs.c's defaults)
}
// a world cell's value (past the window: the open sky's)
static float rain_cell_value(int32_t cx, int32_t cy) {
    if (!RN.placed || (uint32_t)(cx - RN.first[0]) >= GF_RAIN_N || (uint32_t)(cy - RN.first[1]) >= GF_RAIN_N) return RN.open;
    return RN.m[(uint32_t)(cy & (int32_t)(GF_RAIN_N - 1)) * GF_RAIN_N + (uint32_t)(cx & (int32_t)(GF_RAIN_N - 1))];
}
static float rain_at(float x, float y) { // (bilinear between the cells' centers)
    float u = x / GF_RAIN_CELL_CM - 0.5f, v = y / GF_RAIN_CELL_CM - 0.5f, fu = floorf(u), fv = floorf(v);
    int32_t ix = (int32_t)fu, iy = (int32_t)fv;
    float fx = u - fu, fy = v - fv;
    float a = rain_cell_value(ix, iy), b = rain_cell_value(ix + 1, iy), c = rain_cell_value(ix, iy + 1), d = rain_cell_value(ix + 1, iy + 1);
    float top = a + (b - a) * fx, bottom = c + (d - c) * fx;
    return top + (bottom - top) * fy;
}

static uint32_t def_w0(void) { return (GF_DEF_COMPACT << 16) | (GF_DEF_MOIST << 24); }
static uint32_t def_w1(uint8_t type) { return (uint32_t)type | (GF_DEF_FERT << 16); }
static void def_tile_for(uint8_t type) {
    if (g_def_type == type) return;
    for (uint32_t i = 0; i < TILE_CELLS; i++) g_def_tile[2 * i] = def_w0(), g_def_tile[2 * i + 1] = def_w1(type);
    g_def_type = type;
}
static uint32_t* tile_ptr(uint32_t slot) { return G.pool + (size_t)slot * TILE_WORDS; }

// --- The pool ---

// (N6) each tile slot's crop: 0 not known (changed since), 1 none, 2 something standing (crops.c draws it)
static uint8_t* g_crop;
static uint32_t g_crop_cap;

// (N29) each tile slot's edge grid (ground_field.h GroundCropTile.edge): GF_EDGE_BYTES and a state byte per slot, as g_crop
#define EDGE_BUILT 1u // a grid (or "none near") was made for this slot's content
#define EDGE_STALE 2u // an outside class changed in it or beside it since
#define EDGE_HAS 4u   // the grid has a distance within GF_EDGE_MAX_CM (else the tile gets NULL)
#define EDGE_PAD ((int)(GF_EDGE_MAX_CM / GF_CELL_CM)) // cells searched past the tile: 12
#define EDGE_WIN ((int)GF_TILE + 2 * EDGE_PAD)        // the window's cells a side: 56
_Static_assert((int)GF_TILE + 2 * (int)(GF_EDGE_MAX_CM / GF_CELL_CM) + 1 <= 64, "the edge window's lattice rows fit a word");
static uint8_t* g_edge;
static uint8_t* g_edge_state;
static uint32_t g_edge_cap;
static uint32_t g_edge_outside = GF_EDGE_OUTSIDE_DEFAULT;

// the tile (tx, ty) of f and its 8 neighbours: their grids stale (kept until rebuilt)
static void edge_dirty(const Field* f, int tx, int ty) {
    for (int y = ty - 1; y <= ty + 1; y++)
        for (int x = tx - 1; x <= tx + 1; x++) {
            if (x < 0 || y < 0 || x >= (int)f->tiles || y >= (int)f->tiles) continue;
            uint32_t t = f->table[(uint32_t)y * f->tiles + (uint32_t)x];
            if (t && t - 1 < g_edge_cap) g_edge_state[t - 1] |= EDGE_STALE;
        }
}
static void edge_dirty_all(const Field* f) {
    for (uint32_t i = 0; i < f->tiles * f->tiles; i++)
        if (f->table[i] && f->table[i] - 1 < g_edge_cap) g_edge_state[f->table[i] - 1] |= EDGE_STALE;
}
static bool edge_class(uint32_t stage) { return (g_edge_outside >> stage & 1u) != 0; } // (true: outside)

static uint32_t bit_low(uint64_t v) { // (v != 0)
#ifdef _MSC_VER
    unsigned long n;
    _BitScanForward64(&n, v);
    return (uint32_t)n;
#else
    return (uint32_t)__builtin_ctzll(v);
#endif
}
static uint32_t bit_high(uint64_t v) { // (v != 0)
#ifdef _MSC_VER
    unsigned long n;
    _BitScanReverse64(&n, v);
    return (uint32_t)n;
#else
    return 63u - (uint32_t)__builtin_clzll(v);
#endif
}

// The grid of tile (tx, ty): each 1 m corner's distance to the nearest outside cell's square. A corner is a lattice point
// and so is its nearest point of any cell's square: an exact distance transform over the window's lattice points touched
// by an outside cell, along x (the nearest set bit) then along y
static void edge_build(const Field* f, int tx, int ty, uint32_t slot) {
    uint64_t row[EDGE_WIN]; // the window's outside cells, a bit each
    uint64_t any = 0;
    const int x0 = tx * (int)GF_TILE - EDGE_PAD, y0 = ty * (int)GF_TILE - EDGE_PAD;
    for (int j = 0; j < EDGE_WIN; j++) {
        const int cy = y0 + j;
        uint64_t m = 0;
        for (int i = 0; i < EDGE_WIN;) {
            const int cx = x0 + i;
            const int in = (int)((uint32_t)(cx + (int)GF_TILE) % GF_TILE); // (cx >= -GF_TILE)
            int n = (int)GF_TILE - in;                                     // the cells left in this tile
            if (n > EDGE_WIN - i) n = EDGE_WIN - i;
            uint32_t t = 0;
            if (cx >= 0 && cy >= 0 && cx < (int)f->cells && cy < (int)f->cells)
                t = f->table[(uint32_t)(cy / (int)GF_TILE) * f->tiles + (uint32_t)(cx / (int)GF_TILE)];
            if (!t) m |= ((1ull << n) - 1ull) << i; // (untouched, past the landscape)
            else {
                const uint32_t* c = tile_ptr(t - 1) + ((uint32_t)(cy % (int)GF_TILE) * GF_TILE + (uint32_t)in) * 2u;
                for (int k = 0; k < n; k++) m |= (uint64_t)(g_edge_outside >> GF_W1_STAGE(c[2 * k + 1]) & 1u) << (i + k);
            }
            i += n;
        }
        row[j] = m, any |= m;
    }
    uint8_t* g = g_edge + (size_t)slot * GF_EDGE_BYTES;
    bool has = false;
    memset(g, 0, GF_EDGE_BYTES);
    memset(g, GF_EDGE_FAR, GF_EDGE_N * GF_EDGE_N);
    if (any) {
        uint8_t h[EDGE_WIN + 1][GF_EDGE_N]; // per lattice row and corner column: the nearest marked point's |dx| (255: none)
        for (int ly = 0; ly <= EDGE_WIN; ly++) {
            const uint64_t r = (ly ? row[ly - 1] : 0) | (ly < EDGE_WIN ? row[ly] : 0), pts = r | r << 1;
            for (int i = 0; i < (int)GF_EDGE_N; i++) {
                const int at = EDGE_PAD + 4 * i;
                uint32_t best = 255u;
                const uint64_t up = pts >> at, down = pts & ((1ull << at) - 1ull);
                if (up) best = bit_low(up);
                if (down) {
                    const uint32_t d = (uint32_t)at - bit_high(down);
                    if (d < best) best = d;
                }
                h[ly][i] = (uint8_t)best;
            }
        }
        for (int j = 0; j < (int)GF_EDGE_N; j++)
            for (int i = 0; i < (int)GF_EDGE_N; i++) {
                const int at = EDGE_PAD + 4 * j;
                int best = EDGE_PAD * EDGE_PAD + 1; // (past the window's reach: the same for both tiles of a shared corner)
                for (int dy = -EDGE_PAD; dy <= EDGE_PAD; dy++) {
                    const int dx = h[at + dy][i], d2 = dx * dx + dy * dy;
                    if (d2 < best) best = d2;
                }
                if (best > EDGE_PAD * EDGE_PAD) continue;
                const float cm = sqrtf((float)best) * f->cell;
                if (cm <= GF_EDGE_MAX_CM + 0.01f) g[j * (int)GF_EDGE_N + i] = (uint8_t)(cm / GF_EDGE_UNIT_CM + 0.5f), has = true;
            }
    }
    g_edge_state[slot] = (uint8_t)(EDGE_BUILT | (has ? EDGE_HAS : 0u));
}

void ground_field_set_edge_outside(uint32_t stage_mask) {
    const uint32_t standing = (1u << GF_STAGE_SEEDED) | (1u << GF_STAGE_SPROUTED) | (1u << GF_STAGE_GROWING) | (1u << GF_STAGE_RIPE) | (1u << GF_STAGE_WEEDY);
    const uint32_t m = stage_mask & ((1u << GF_STAGE_COUNT) - 1u) & ~standing;
    if (m == g_edge_outside) return;
    g_edge_outside = m;
    for (uint32_t i = 0; i < g_edge_cap; i++) g_edge_state[i] |= EDGE_STALE;
}
uint32_t ground_field_edge_outside(void) { return g_edge_outside; }

static void mark_tile(uint32_t slot) {
    if (slot < g_crop_cap) g_crop[slot] = 0;
    if (slot < G.tile_cap && !G.tile_dirty[slot]) G.tile_dirty[slot] = 1, G.dirty_list[G.ndirty++] = slot;
}
static bool pool_grow(void) {
    uint32_t cap = G.tile_cap ? G.tile_cap * 2u : 64u;
    uint32_t* p = realloc(G.pool, (size_t)cap * TILE_BYTES);
    if (!p) return false;
    G.pool = p;
    uint8_t* d = realloc(G.tile_dirty, cap);
    uint32_t* l = realloc(G.dirty_list, (size_t)cap * 4u);
    uint32_t* fl = realloc(G.free_list, (size_t)cap * 4u);
    if (d) G.tile_dirty = d;
    if (l) G.dirty_list = l;
    if (fl) G.free_list = fl;
    if (!d || !l || !fl) return false;
    memset(G.tile_dirty + G.tile_cap, 0, cap - G.tile_cap);
    uint8_t* cr = realloc(g_crop, cap);
    if (!cr) return false;
    memset(cr + g_crop_cap, 0, cap - g_crop_cap);
    g_crop = cr, g_crop_cap = cap;
    uint8_t* eg = realloc(g_edge, (size_t)cap * GF_EDGE_BYTES);
    if (eg) g_edge = eg;
    uint8_t* es = realloc(g_edge_state, cap);
    if (es) g_edge_state = es;
    if (!eg || !es) return false;
    memset(g_edge_state + g_edge_cap, 0, cap - g_edge_cap);
    g_edge_cap = cap;
    { // (C1 / N11) the co-op's dirty bytes, list and owners
        uint8_t* nd = realloc(G.nd, cap);
        if (nd) G.nd = nd;
        uint8_t* ni = realloc(G.nd_in, cap);
        if (ni) G.nd_in = ni;
        uint32_t* nl = realloc(G.nd_list, (size_t)cap * 4u);
        if (nl) G.nd_list = nl;
        uint32_t* ow = realloc(G.owner, (size_t)cap * 4u);
        if (ow) G.owner = ow;
        if (!nd || !ni || !nl || !ow) return false;
        memset(G.nd + G.tile_cap, 0, cap - G.tile_cap), memset(G.nd_in + G.tile_cap, 0, cap - G.tile_cap);
        memset(G.owner + G.tile_cap, 0, (size_t)(cap - G.tile_cap) * 4u);
    }
    G.tile_cap = cap; // (the device buffer grows at the next upload: its contents copied on the GPU)
    return true;
}
// a tile: a copy of src (NULL: untouched cells of type); its slot + 1 (0: no memory)
static uint32_t tile_new(const uint32_t* src, uint8_t type) {
    uint32_t s;
    if (G.nfree) s = G.free_list[--G.nfree];
    else {
        if (G.hw >= G.tile_cap && !pool_grow()) return 0;
        s = G.hw++;
    }
    if (s < g_edge_cap) g_edge_state[s] = 0; // (a copy of a level's tile takes its grid: edge_copy)
    if (src) memcpy(tile_ptr(s), src, TILE_BYTES);
    else def_tile_for(type), memcpy(tile_ptr(s), g_def_tile, TILE_BYTES);
    G.ntiles++, G.st.tiles = G.ntiles;
    mark_tile(s);
    return s + 1;
}
// (N29) a tile copied from another (the same cells: the same classes): its grid with it
static void edge_copy(uint32_t from, uint32_t to) {
    if (from >= g_edge_cap || to >= g_edge_cap) return;
    memcpy(g_edge + (size_t)to * GF_EDGE_BYTES, g_edge + (size_t)from * GF_EDGE_BYTES, GF_EDGE_BYTES);
    g_edge_state[to] = g_edge_state[from];
}
// (C1 / N11) bands (a bit each) of a pool slot changed: its dirty byte, the slot into the list once
static void nd_mark(uint32_t slot, uint32_t bands) {
    if (slot >= G.tile_cap || !G.nd) return;
    G.nd[slot] |= (uint8_t)bands;
    if (G.nd[slot] && !G.nd_in[slot]) G.nd_in[slot] = 1, G.nd_list[G.nnd++] = slot;
}
static void tile_free(uint32_t t) {
    if (!t) return;
    if (G.nd && t - 1 < G.tile_cap) G.nd[t - 1] = 0; // (a freed tile has nothing to send; its list entry is dropped when taken)
    if (t - 1 < g_edge_cap) g_edge_state[t - 1] = 0;
    G.free_list[G.nfree++] = t - 1;
    G.ntiles--, G.st.tiles = G.ntiles;
}

// --- Fields ---

static void field_drop(Field* f) {
    for (uint32_t i = 0; f->table && i < f->tiles * f->tiles; i++) {
        if (f->table[i] && f->table[i] != f->base_table[i]) tile_free(f->table[i]);
        tile_free(f->base_table[i]);
    }
    free(f->table), free(f->base_table), free(f->dmir);
    memset(f, 0, sizeof *f);
    G.layout_dirty = true;
}
static uint32_t deform_words(const Field* f) { return f->dwords ? f->dwords : 4u; } // ((N16) a header at least)
// Play's changes dropped: the base tables again
static void field_restore(Field* f) {
    for (uint32_t i = 0; i < f->tiles * f->tiles; i++)
        if (f->table[i] != f->base_table[i]) {
            if (f->table[i]) tile_free(f->table[i]);
            f->table[i] = f->base_table[i];
            if (f->table[i]) nd_mark(f->table[i] - 1, 0xFFu); // (C1 / N11: back to the baseline: a client holding the changed one hears it)
            G.tables_dirty = true;
            edge_dirty(f, (int)(i % f->tiles), (int)(i / f->tiles)); // (N29)
        }
}

static void rgf_path(const Field* f, char* out, size_t n) {
    snprintf(out, n, "%s/Landscapes/%s.rgf", G.root[0] ? G.root : landscape_content_root(), f->name);
}

static bool field_write(Field* f) {
    double t0 = re_time_seconds();
    char p[800];
    rgf_path(f, p, sizeof p);
    uint32_t nt = 0;
    for (uint32_t i = 0; i < f->tiles * f->tiles; i++) nt += f->table[i] != 0;
    f->file_dirty = false;
    if (!nt) { // (nothing worked: no file)
        remove(p);
        return true;
    }
    char dir[700];
    snprintf(dir, sizeof dir, "%s/Landscapes", G.root[0] ? G.root : landscape_content_root());
    re_make_dirs(dir);
    FILE* fp = re_fopen(p, "wb");
    if (!fp) return false;
    uint32_t hd[7] = { RGF_MAGIC, RGF_VERSION, f->cells, f->tiles, 0, f->type, nt };
    memcpy(&hd[4], &f->cell, 4);
    fwrite(hd, 4, 7, fp);
    static uint8_t delta[TILE_BYTES * 2 + 64];
    def_tile_for(f->type);
    for (uint32_t i = 0; i < f->tiles * f->tiles; i++) {
        if (!f->table[i]) continue;
        uint32_t dn = progress_delta_write(g_def_tile, tile_ptr(f->table[i] - 1), TILE_BYTES, delta, sizeof delta);
        uint32_t rec[2] = { i, dn };
        fwrite(rec, 4, 2, fp), fwrite(delta, 1, dn, fp);
    }
    bool ok = !ferror(fp);
    fclose(fp);
    G.st.file_ms = (re_time_seconds() - t0) * 1000.0;
    return ok;
}

static void tile_clear_lay(uint32_t* tile) {
    for (uint32_t i = 0; i < TILE_CELLS; i++) tile[2 * i + 1] &= ~0xF000u;
}

static void field_read(Field* f) {
    double t0 = re_time_seconds();
    char p[800];
    rgf_path(f, p, sizeof p);
    FILE* fp = re_fopen(p, "rb");
    if (!fp) return;
    uint32_t hd[7];
    float cell;
    if (fread(hd, 4, 7, fp) != 7 || hd[0] != RGF_MAGIC || hd[1] > RGF_VERSION || hd[2] != f->cells || hd[3] != f->tiles) {
        printf("[RealEngine] Ground Field: %s.rgf is from another size of the landscape (or not one): left alone\n", f->name);
        fclose(fp);
        return;
    }
    memcpy(&cell, &hd[4], 4);
    f->type = (uint8_t)(hd[5] < GF_SOIL_COUNT ? hd[5] : 0);
    static uint8_t delta[TILE_BYTES * 2 + 64];
    for (uint32_t k = 0; k < hd[6]; k++) {
        uint32_t rec[2];
        if (fread(rec, 4, 2, fp) != 2 || rec[0] >= f->tiles * f->tiles || rec[1] > sizeof delta || fread(delta, 1, rec[1], fp) != rec[1]) break;
        uint32_t t = f->table[rec[0]] ? f->table[rec[0]] : tile_new(NULL, f->type);
        if (!t) break;
        progress_delta_apply(tile_ptr(t - 1), TILE_BYTES, delta, rec[1]);
        if (hd[1] < 2u) tile_clear_lay(tile_ptr(t - 1));
        f->table[rec[0]] = f->base_table[rec[0]] = t;
        if (G.owner && t - 1 < G.tile_cap) G.owner[t - 1] = ((uint32_t)(f - G.f) + 1u) << 24 | rec[0]; // (C1 / N11)
    }
    fclose(fp);
    G.tables_dirty = true;
    G.st.file_ms = (re_time_seconds() - t0) * 1000.0;
}

static void apply_pending(Field* only);
static Field* field_make(const LandscapeInfo* li, uint32_t index) {
    Field* f = NULL;
    for (uint32_t i = 0; i < GF_FIELDS && !f; i++)
        if (!G.f[i].used) f = &G.f[i];
    if (!f) return NULL;
    uint32_t cells = (uint32_t)ceilf(li->size / GF_CELL_CM);
    cells = cells < GF_TILE ? GF_TILE : cells > MAX_CELLS ? MAX_CELLS : cells;
    cells = (cells + GF_TILE - 1) / GF_TILE * GF_TILE;
    uint32_t tiles = cells / GF_TILE;
    f->table = calloc((size_t)tiles * tiles, 4), f->base_table = calloc((size_t)tiles * tiles, 4);
    if (!f->table || !f->base_table) {
        free(f->table), free(f->base_table);
        memset(f, 0, sizeof *f);
        return NULL;
    }
    f->used = true, f->land = li->e, f->land_index = index;
    snprintf(f->name, sizeof f->name, "%s", li->name);
    f->size = li->size, f->cells = cells, f->tiles = tiles, f->cell = li->size / (float)cells;
    f->min[0] = li->origin[0] - li->size * 0.5f, f->min[1] = li->origin[1] - li->size * 0.5f;
    f->type = GF_SOIL_LOAM;
    field_read(f);
    apply_pending(f); // (a loaded save's changes to it)
    edge_dirty_all(f); // (N29)
    G.layout_dirty = true;
    return f;
}

static Field* field_at(float x, float y, int* cx, int* cy) {
    for (uint32_t i = 0; i < GF_FIELDS; i++) {
        Field* f = &G.f[i];
        if (!f->used) continue;
        float gx = (x - f->min[0]) / f->cell, gy = (y - f->min[1]) / f->cell;
        if (gx < 0.0f || gy < 0.0f || gx >= (float)f->cells || gy >= (float)f->cells) continue;
        if (cx) *cx = (int)gx, *cy = (int)gy;
        return f;
    }
    return NULL;
}

// a cell's words to read (an untouched one: the defaults)
static bool cell_get(const Field* f, int cx, int cy, uint32_t* w0, uint32_t* w1) { // (true: in a tile: worked)
    cx = cx < 0 ? 0 : cx >= (int)f->cells ? (int)f->cells - 1 : cx, cy = cy < 0 ? 0 : cy >= (int)f->cells ? (int)f->cells - 1 : cy;
    uint32_t t = f->table[(uint32_t)(cy / (int)GF_TILE) * f->tiles + (uint32_t)(cx / (int)GF_TILE)];
    if (!t) {
        *w0 = def_w0(), *w1 = def_w1(f->type);
        return false;
    }
    const uint32_t* c = tile_ptr(t - 1) + ((uint32_t)(cy % (int)GF_TILE) * GF_TILE + (uint32_t)(cx % (int)GF_TILE)) * 2u;
    *w0 = c[0], *w1 = c[1];
    return true;
}
// ... to write: its tile made (untouched) or copied (Play's first change to a level's tile); 0: no memory. The slot + 1
static uint32_t tile_rw(Field* f, uint32_t ti) {
    uint32_t t = f->table[ti];
    if (!t || (G.playing && t == f->base_table[ti])) {
        uint32_t n = tile_new(t ? tile_ptr(t - 1) : NULL, f->type);
        if (!n) return 0;
        if (t) edge_copy(t - 1, n - 1);
        f->table[ti] = n;
        if (!G.playing) f->base_table[ti] = n;
        G.tables_dirty = true;
        if (G.owner && n - 1 < G.tile_cap) G.owner[n - 1] = ((uint32_t)(f - G.f) + 1u) << 24 | ti; // (C1 / N11)
        if (!t) edge_dirty(f, (int)(ti % f->tiles), (int)(ti / f->tiles)); // (N29: a tile made)
        t = n;
    }
    return t;
}
static uint32_t* cell_rw(Field* f, uint32_t cx, uint32_t cy) {
    uint32_t t = tile_rw(f, (cy / GF_TILE) * f->tiles + cx / GF_TILE);
    if (!t) return NULL;
    mark_tile(t - 1);
    nd_mark(t - 1, 1u << ((cy % GF_TILE) / GF_NET_BAND_ROWS)); // (C1 / N11)
    return tile_ptr(t - 1) + ((cy % GF_TILE) * GF_TILE + cx % GF_TILE) * 2u;
}

// --- Brushes ---

static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
// a byte moved by d (0-255 units), the fraction kept by a per-cell dither (a slow brush still moves it over the frames)
static int nudge(int v, float d, uint32_t cx, uint32_t cy) {
    uint32_t h = (cx * 73856093u) ^ (cy * 19349663u) ^ (G.frame * 83492791u);
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
    float r = (float)(h & 0xFFFFu) / 65536.0f;
    return clampi(v + (int)floorf(d + r), 0, 255);
}

static bool standing_stage(uint32_t stage) {
    return (stage >= GF_STAGE_SPROUTED && stage <= GF_STAGE_RIPE) || stage == GF_STAGE_WEEDY;
}

static uint32_t lodge_at_level(uint32_t lay, uint32_t level, float angle, int dir) {
    if (level <= (lay & GF_LAY_LODGE_MASK)) return lay;
    float turns = angle * (2.0f / 3.14159265f) - (float)dir * (2.0f / 255.0f);
    uint32_t quarter = (uint32_t)(int)floorf(turns + 0.5f) & 3u;
    return level | (quarter << GF_LAY_LODGE_QSHIFT);
}

static uint32_t apply_cell(Field* f, uint32_t cx, uint32_t cy, const GroundBrush* b, float k, uint8_t dirb, float angle, float u) {
    uint32_t w0, w1;
    cell_get(f, (int)cx, (int)cy, &w0, &w1);
    int h = (int16_t)(w0 & 0xFFFFu), comp = (int)(w0 >> 16 & 255u), moist = (int)(w0 >> 24);
    int type = (int)(w1 & 15u), kind = (int)(w1 >> 4 & 15u), stage = (int)GF_W1_STAGE(w1), fert = (int)(w1 >> 16 & 255u), dir = (int)(w1 >> 24); // ((N6) kind: the crop's)
    uint32_t lay = GF_W1_LAY(w1);
    const bool core = k >= 0.5f; // (the stage-like ops: the cells the brush covers more than half)
    switch (b->op) {
    case GF_OP_PLOW:
        if (core) stage = GF_STAGE_PLOWED, lay = 0, comp = 25, dir = dirb, h = (int)lroundf(clampf(b->value, 0.0f, 60.0f) * 0.15f / H_STEP);
        break;
    case GF_OP_HARROW:
        if (core && (stage == GF_STAGE_PLOWED || stage == GF_STAGE_HARROWED)) stage = GF_STAGE_HARROWED, lay = 0, comp = comp < 15 ? comp : 15, dir = dirb, h = h * 6 / 10;
        break;
    case GF_OP_SEED:
        if (core && (stage == GF_STAGE_PLOWED || stage == GF_STAGE_HARROWED)) stage = GF_STAGE_SEEDED, lay = 0, dir = dirb, fert = fert > 4 ? fert - 4 : 0;
        break;
    case GF_OP_COMPACT: comp = nudge(comp, b->strength * k * 255.0f, cx, cy); break;
    case GF_OP_RUT: { // (a wheel's track: no shallower than Value, packed to Strength at least: passing again keeps it)
        float kd = clampf(k * 2.0f, 0.0f, 1.0f); // (a cell half under the tire: all of the depth; a stamp smaller than a cell still digs)
        int target = -(int)lroundf(clampf(b->value, 0.0f, 100.0f) * kd / H_STEP);
        if (h > target) h = target;
        int pack = (int)lroundf(clampf(b->strength, 0.0f, 1.0f) * kd * 255.0f);
        if (comp < pack) comp = pack;
        if (k >= 0.15f && standing_stage((uint32_t)stage))
            lay = lodge_at_level(lay, core ? 3u : 2u, angle, dir);
        break;
    }
    case GF_OP_DIG: { // (N3) taken out (from where it is now), the soil churned loose
        float kd = clampf(k * 2.0f, 0.0f, 1.0f);
        h -= (int)lroundf(clampf(b->value, 0.0f, 100.0f) * kd / H_STEP);
        h = h < -2000 ? -2000 : h; // (a meter at most)
        comp = comp > 40 ? comp - (int)lroundf(20.0f * kd) : comp;
        break;
    }
    case GF_OP_WET: moist = nudge(moist, b->strength * k * 255.0f, cx, cy); break;
    case GF_OP_DRY: moist = nudge(moist, -b->strength * k * 255.0f, cx, cy); break;
    case GF_OP_FERTILIZE: fert = nudge(fert, b->strength * k * 255.0f, cx, cy); break;
    case GF_OP_LEVEL: {
        float s = clampf(b->strength * k, 0.0f, 1.0f);
        h = (int)lroundf((float)h * (1.0f - s));
        comp = (int)lroundf((float)comp + ((float)GF_DEF_COMPACT - (float)comp) * s);
        if (s >= 0.5f) stage = GF_STAGE_RAW, lay = 0;
        break;
    }
    case GF_OP_SET_STAGE:
        if (core) stage = clampi((int)lroundf(b->value), 0, GF_STAGE_COUNT - 1), lay = 0;
        break;
    case GF_OP_STAGE_IF: { // (S1) from -> to
        int code = clampi((int)lroundf(b->value), 0, 255), from = code % 16, to = code / 16;
        if (core && stage == from) stage = clampi(to, 0, GF_STAGE_COUNT - 1), lay = 0;
        break;
    }
    case GF_OP_SET_TYPE:
        if (core) type = clampi((int)lroundf(b->value), 0, GF_SOIL_COUNT - 1);
        break;
    case GF_OP_RESET:
        if (core) h = 0, comp = GF_DEF_COMPACT, moist = GF_DEF_MOIST, fert = GF_DEF_FERT, stage = 0, lay = 0, dir = 0, type = f->type, kind = 0;
        break;
    case GF_OP_SET_KIND: // (S2) the crop sown there (its look in crop.vert, Crop Types' growth)
        if (core) kind = clampi((int)lroundf(b->value), 0, 15);
        break;
    case GF_OP_SUBSOIL: { // (farm) the shank's slot: loosened to its depth, the surface heaved up along it, clods
        float kd = clampf(k * 2.0f, 0.0f, 1.0f);
        comp = comp > 22 ? 22 : comp;
        int lift = (int)lroundf(clampf(b->value, 0.0f, 70.0f) * 0.15f * kd / H_STEP);
        h = h > lift ? h : lift;
        if (stage == GF_STAGE_RAW) stage = GF_STAGE_PLOWED, lay = 0, dir = dirb;
        break;
    }
    case GF_OP_LODGE:
        if (standing_stage((uint32_t)stage)) {
            float strength = clampf(b->strength, 0.0f, 1.0f);
            uint32_t level = (uint32_t)ceilf(3.0f * strength * fminf(1.0f, 2.0f * k));
            lay = lodge_at_level(lay, level, angle, dir);
        }
        break;
    case GF_OP_WINDROW:
        if (stage == GF_STAGE_HARVESTED) {
            float strength = clampf(b->strength, 0.0f, 1.0f);
            int old = (int)(lay & GF_LAY_STRAW_MASK);
            if (b->value == 0.0f) {
                int level = (int)lroundf(7.0f * strength * fmaxf(0.0f, 1.0f - u * u));
                if (level > old) {
                    float furrow = (float)dir * (3.14159265f / 255.0f);
                    lay = (uint32_t)level | (fabsf(cosf(angle - furrow)) < 0.7071f ? GF_LAY_STRAW_ACROSS : 0u);
                }
            } else if (b->value == 1.0f) {
                int level = old - (int)lroundf(7.0f * strength * fminf(1.0f, 2.0f * k));
                lay = level > 0 ? (lay & GF_LAY_STRAW_ACROSS) | (uint32_t)level : 0u;
            }
        }
        break;
    default: return 0;
    }
    h = clampi(h, -32768, 32767);
    uint32_t n0 = ((uint32_t)h & 0xFFFFu) | (uint32_t)comp << 16 | (uint32_t)moist << 24;
    uint32_t n1 = (uint32_t)type | (uint32_t)kind << 4 | (uint32_t)stage << 8 | lay << 12 | (uint32_t)fert << 16 | (uint32_t)dir << 24;
    if (n0 == w0 && n1 == w1) return 0; // (nothing to change: no tile made for it)
    uint32_t* c = cell_rw(f, cx, cy);
    if (!c) return 0;
    c[0] = n0, c[1] = n1;
    // (N29) its outside class changed (or the cells reset): the grids around stale; a harvest changes none by default
    if (edge_class(GF_W1_STAGE(w1)) != edge_class((uint32_t)stage) || b->op == GF_OP_RESET)
        edge_dirty(f, (int)(cx / GF_TILE), (int)(cy / GF_TILE));
    return 1;
}

static uint32_t brush_now(const GroundBrush* b) {
    float dx = b->dir[0], dy = b->dir[1], dl = sqrtf(dx * dx + dy * dy);
    if (dl < 1e-6f) dx = 1.0f, dy = 0.0f;
    else dx /= dl, dy /= dl;
    float hw = fmaxf(b->width, 1.0f) * 0.5f, hl = fmaxf(b->length, 1.0f) * 0.5f;
    float angle = atan2f(dy, dx), ang = angle;
    float inv_hw = b->op == GF_OP_WINDROW && b->value == 0.0f ? 1.0f / hw : 0.0f;
    if (ang < 0.0f) ang += 3.14159265f; // (a furrow's direction: 0 to pi)
    if (ang >= 3.14159265f) ang -= 3.14159265f;
    uint8_t dirb = (uint8_t)clampi((int)lroundf(ang / 3.14159265f * 255.0f), 0, 255);
    float ex = fabsf(dx) * hl + fabsf(dy) * hw, ey = fabsf(dy) * hl + fabsf(dx) * hw; // (the rectangle's bounds)
    uint32_t changed = 0;
    for (uint32_t i = 0; i < GF_FIELDS; i++) {
        Field* f = &G.f[i];
        if (!f->used) continue;
        int x0 = (int)floorf((b->at[0] - ex - f->min[0]) / f->cell), x1 = (int)floorf((b->at[0] + ex - f->min[0]) / f->cell);
        int y0 = (int)floorf((b->at[1] - ey - f->min[1]) / f->cell), y1 = (int)floorf((b->at[1] + ey - f->min[1]) / f->cell);
        x0 = clampi(x0, 0, (int)f->cells - 1), x1 = clampi(x1, 0, (int)f->cells - 1);
        y0 = clampi(y0, 0, (int)f->cells - 1), y1 = clampi(y1, 0, (int)f->cells - 1);
        if (b->at[0] + ex < f->min[0] || b->at[1] + ey < f->min[1] || b->at[0] - ex > f->min[0] + f->size || b->at[1] - ey > f->min[1] + f->size) continue;
        bool any = false;
        for (int cy = y0; cy <= y1; cy++)
            for (int cx = x0; cx <= x1; cx++) {
                float px = f->min[0] + ((float)cx + 0.5f) * f->cell - b->at[0], py = f->min[1] + ((float)cy + 0.5f) * f->cell - b->at[1];
                float al = fabsf(px * dx + py * dy), ac = fabsf(-px * dy + py * dx);
                // (the edge: a cell half in counts half; a brush thinner than a cell still covers the one it is in)
                float ka = clampf((hl - al) / f->cell + 0.5f, 0.0f, 1.0f), kc = clampf((hw - ac) / f->cell + 0.5f, 0.0f, 1.0f);
                if (hl * 2.0f < f->cell && al < f->cell * 0.5f) ka = 1.0f;
                if (hw * 2.0f < f->cell && ac < f->cell * 0.5f) kc = 1.0f;
                float k = ka * kc;
                if (k <= 0.0f) continue;
                uint32_t c = apply_cell(f, (uint32_t)cx, (uint32_t)cy, b, k, dirb, angle, ac * inv_hw);
                changed += c, any |= c != 0;
            }
        if (any) f->file_dirty = !G.playing, f->last_edit = re_time_seconds();
    }
    return changed;
}

uint32_t ground_field_brush(const GroundBrush* b) {
    if (!b || b->op < 0 || b->op >= GF_OP_COUNT) return 0;
    if (g_net_client) return re_atomic_add(&g_net_dropped, 1), 0u; // (C1 / N11: a client's own writes: the server's cells only)
    double t0 = re_time_seconds();
    uint32_t n = brush_now(b);
    G.st.brushes++, G.st.cells_changed += n, G.st.brush_ms += (re_time_seconds() - t0) * 1000.0;
    return n;
}

bool ground_field_stamp(const GroundBrush* b) {
    if (!b) return false;
    if (g_net_client) return re_atomic_add(&g_net_dropped, 1), false; // (C1 / N11)
    int32_t i = re_atomic_add(&G.nstamp, 1) - 1;
    if (i < 0 || i >= (int32_t)STAMP_MAX) {
        re_atomic_add(&G.dropped, 1);
        return false;
    }
    G.stamp[i] = *b;
    re_atomic_store(&G.stamp_ready[i], 1);
    return true;
}

// --- Reading ---

bool ground_field_sample(float x, float y, GroundSample* o) {
    GroundSample s = { 0 };
    s.compaction = GF_DEF_COMPACT / 255.0f, s.moisture = GF_DEF_MOIST / 255.0f, s.fertility = GF_DEF_FERT / 255.0f;
    Field* f = field_at(x, y, NULL, NULL);
    if (!f) {
        if (o) *o = s;
        return false;
    }
    float gx = (x - f->min[0]) / f->cell - 0.5f, gy = (y - f->min[1]) / f->cell - 0.5f;
    int ix = (int)floorf(gx), iy = (int)floorf(gy);
    float fx = gx - (float)ix, fy = gy - (float)iy;
    float hh[4], cc[4], mm[4], ff[4];
    uint32_t w1n = 0;
    for (int k = 0; k < 4; k++) {
        uint32_t w0, w1;
        bool in = cell_get(f, ix + (k & 1), iy + (k >> 1), &w0, &w1);
        hh[k] = (float)(int16_t)(w0 & 0xFFFFu) * H_STEP, cc[k] = (float)(w0 >> 16 & 255u), mm[k] = (float)(w0 >> 24), ff[k] = (float)(w1 >> 16 & 255u);
        if (k == (fx >= 0.5f ? 1 : 0) + (fy >= 0.5f ? 2 : 0)) w1n = w1, s.touched = in;
    }
#define BIL(a) (((a)[0] * (1.0f - fx) + (a)[1] * fx) * (1.0f - fy) + ((a)[2] * (1.0f - fx) + (a)[3] * fx) * fy)
    s.height_cm = BIL(hh), s.compaction = BIL(cc) / 255.0f, s.moisture = BIL(mm) / 255.0f, s.fertility = BIL(ff) / 255.0f;
#undef BIL
    s.type = w1n & 15u, s.kind = w1n >> 4 & 15u, s.stage = GF_W1_STAGE(w1n), s.furrow_dir = (float)(w1n >> 24) / 255.0f * 3.14159265f;
    uint32_t lay = GF_W1_LAY(w1n);
    if ((lay & GF_LAY_LODGE_MASK) && standing_stage(s.stage)) {
        s.lodge = (float)(lay & GF_LAY_LODGE_MASK) / 3.0f;
        s.lodge_dir = s.furrow_dir + (float)(lay >> GF_LAY_LODGE_QSHIFT) * (3.14159265f * 0.5f);
        if (s.lodge_dir >= 6.28318530f) s.lodge_dir -= 6.28318530f;
    } else if (lay && s.stage == GF_STAGE_HARVESTED) {
        uint32_t level = lay & GF_LAY_STRAW_MASK;
        s.straw = (float)level / 7.0f;
        s.straw_cm = (float)level * GF_STRAW_CM_PER_LEVEL;
        s.straw_across = (lay & GF_LAY_STRAW_ACROSS) != 0;
    }
    s.landscape = f->land;
    if (RN.on) { // (off: moisture is the cells', no arithmetic on it)
        float r = rain_at(x, y);
        s.rain_moisture = r;
        if (r > 0.0f) s.moisture = 1.0f - (1.0f - s.moisture) * (1.0f - r);
    }
    if (o) *o = s;
    return true;
}
float ground_field_rain_moisture(float x, float y) { return RN.on && field_at(x, y, NULL, NULL) ? rain_at(x, y) : 0.0f; }
bool ground_field_set_soil_dry(uint32_t soil, float factor) {
    if (soil >= GF_SOIL_COUNT || factor != factor) return false;
    g_soil_dry[soil] = clampf(factor, 0.05f, 10.0f);
    return true;
}

uint32_t ground_field_count_stage(const float mn[2], const float mx[2], uint32_t stage, uint32_t* total) {
    return ground_field_count_stages(mn, mx, stage, GF_STAGE_HARVESTED, total); // ((S1) past it: the crop's own stages)
}
static uint32_t count_cells(const float mn[2], const float mx[2], uint32_t lo, uint32_t hi,
                            bool count_lay, uint32_t* straw, uint32_t* total) {
    uint32_t n = 0, all = 0, rows = 0;
    for (uint32_t i = 0; i < GF_FIELDS; i++) {
        Field* f = &G.f[i];
        if (!f->used) continue;
        int x0 = clampi((int)floorf((mn[0] - f->min[0]) / f->cell), 0, (int)f->cells - 1), x1 = clampi((int)floorf((mx[0] - f->min[0]) / f->cell), 0, (int)f->cells - 1);
        int y0 = clampi((int)floorf((mn[1] - f->min[1]) / f->cell), 0, (int)f->cells - 1), y1 = clampi((int)floorf((mx[1] - f->min[1]) / f->cell), 0, (int)f->cells - 1);
        if (mx[0] < f->min[0] || mx[1] < f->min[1] || mn[0] > f->min[0] + f->size || mn[1] > f->min[1] + f->size) continue;
        for (int cy = y0; cy <= y1; cy++)
            for (int cx = x0; cx <= x1; cx++) {
                uint32_t w0, w1;
                cell_get(f, cx, cy, &w0, &w1);
                uint32_t st = GF_W1_STAGE(w1);
                if (count_lay) {
                    uint32_t lay = GF_W1_LAY(w1);
                    n += (lay & GF_LAY_LODGE_MASK) != 0 && standing_stage(st);
                    rows += (lay & GF_LAY_STRAW_MASK) != 0 && st == GF_STAGE_HARVESTED;
                } else {
                    n += st >= lo && st <= hi;
                }
                all++;
            }
    }
    if (total) *total = all;
    if (straw) *straw = rows;
    return n;
}

uint32_t ground_field_count_stages(const float mn[2], const float mx[2], uint32_t lo, uint32_t hi, uint32_t* total) {
    return count_cells(mn, mx, lo, hi, false, NULL, total);
}

uint32_t ground_field_count_lay(const float mn[2], const float mx[2], uint32_t* straw, uint32_t* total) {
    return count_cells(mn, mx, 0, 0, true, straw, total);
}

// --- (2026-11-27, chuva no solo) The rain's layer: its update ---

typedef struct RainEnv {
    WaterGroundMap map;
    bool has_map, water, slanted;
    float inv_cell;                    // 1 / the map's cell
    float rise, puddle;                // 1/s: the open sky's wetting by the rain (0 without a Rain), a puddle's
    float dry[GF_SOIL_COUNT];          // 1/s: each soil's drying at sun 1
    float sun0, sun1;                  // sun = sun0 + sun1 x open
} RainEnv;

// (rain NULL: no Rain actor, or asleep: nothing wets)
static void rain_env(RainEnv* e, const CRain* rain) {
    memset(e, 0, sizeof *e);
    e->has_map = water_ground_map(&e->map);
    const bool stale = !e->has_map || e->map.age > RN_STALE;
    if (e->has_map) {
        e->inv_cell = 1.0f / fmaxf(e->map.cell_cm, 1.0f);
        e->slanted = e->map.slant[0] != 0.0f || e->map.slant[1] != 0.0f;
    }
    if (rain && !rain->snow) {
        const float i = stale ? water_rain_intensity() : e->map.intensity;
        if (i >= 0.05f) e->rise = clampf(i / 20.0f, 0.0f, 5.0f) / RN.wet_time;
    }
    // (the standing water: only while the Rain is there; a map no longer made, with no rain simulated, says nothing)
    e->water = rain && e->has_map && !(stale && water_rain_intensity() <= 0.0f);
    e->puddle = rain ? 1.0f / RN.puddle_time : 0.0f;
    for (int t = 0; t < GF_SOIL_COUNT; t++) e->dry[t] = g_soil_dry[t] / RN.dry_time;
    const CalendarState* c = calendar_state();
    e->sun0 = 1.0f, e->sun1 = 0.0f;
    if (c && c->daylight_hours > 0.0f) { // (derived at least once: calendar_update or calendar_skip ran)
        const float temp = clampf(1.0f + (c->temperature - 15.0f) / 25.0f, 0.3f, 2.0f);
        e->sun0 = 0.4f * temp, e->sun1 = 0.6f * fmaxf(0.0f, sinf(c->sun_elevation * (3.14159265f / 180.0f))) * temp;
    }
}

// The exact solution with the inputs held over dt. 1 - exp(-kt): its series up to kt^4 for the short steps (off by less
// than a float's last bit relative to kt up to 0.05), expm1f past that
static float rain_solve(float m, float a, float b, float dt) {
    const float k = a + b;
    if (!(k > 0.0f) || !(dt > 0.0f)) return m;
    const float kt = k * dt;
    const float f = kt < 0.05f ? kt * (1.0f - kt * (0.5f - kt * (1.0f / 6.0f - kt * (1.0f / 24.0f)))) : -expm1f(-kt);
    float r = m + (a / k - m) * f;
    if (a == 0.0f && r < 1e-5f) r = 0.0f; // (dry: the layer can go off)
    return r < 0.0f ? 0.0f : r > 1.0f ? 1.0f : r;
}

// A slice's cells (8 rows of the storage) over dt, and its stats. The soil's height under a slanted map: one per 4 x 4
// cells (the map's cell is 1.5 m: a slope changes the place in it by far less)
#define RN_ROWS (GF_RAIN_SLICE / GF_RAIN_N)
#define RN_ZB 4u
_Static_assert(GF_RAIN_SLICE % GF_RAIN_N == 0 && RN_ROWS % RN_ZB == 0 && GF_RAIN_N % RN_ZB == 0, "the rain's height blocks");
static void rain_slice_run(const RainEnv* e, uint32_t slice, float dt) {
    float zs[RN_ROWS / RN_ZB][GF_RAIN_N / RN_ZB];
    bool zk[RN_ROWS / RN_ZB][GF_RAIN_N / RN_ZB];
    memset(zk, 0, sizeof zk);
    float sum = 0.0f, mx = 0.0f;
    uint32_t n = 0;
    const int32_t mask = (int32_t)(GF_RAIN_N - 1);
    const Field* f = NULL;
    float inv = 0.0f; // (1 / its cell)
    for (uint32_t row = 0; row < RN_ROWS; row++) {
        const uint32_t sy = slice * RN_ROWS + row;
        const int32_t cy = RN.first[1] + (((int32_t)sy - RN.first[1]) & mask);
        const float y = ((float)cy + 0.5f) * GF_RAIN_CELL_CM;
        for (uint32_t sx = 0; sx < GF_RAIN_N; sx++) {
            const uint32_t s = sy * GF_RAIN_N + sx;
            const int32_t cx = RN.first[0] + (((int32_t)sx - RN.first[0]) & mask);
            const float x = ((float)cx + 0.5f) * GF_RAIN_CELL_CM;
            float gx = f ? (x - f->min[0]) * inv : -1.0f, gy = f ? (y - f->min[1]) * inv : -1.0f;
            if (!f || gx < 0.0f || gy < 0.0f || gx >= (float)f->cells || gy >= (float)f->cells) { // (another field, or none)
                f = field_at(x, y, NULL, NULL);
                if (f) inv = 1.0f / f->cell, gx = (x - f->min[0]) * inv, gy = (y - f->min[1]) * inv;
            }
            float open = 1.0f, water = 0.0f;
            uint32_t type = GF_SOIL_LOAM;
            uint8_t info = 0;
            if (f) {
                uint32_t w0, w1;
                cell_get(f, (int)gx, (int)gy, &w0, &w1);
                type = w1 & 15u;
                if (type >= GF_SOIL_COUNT) type = GF_SOIL_LOAM;
                info = (uint8_t)(type | RN_UNDER);
                if (e->has_map) {
                    float u = x, v = y;
                    if (e->slanted) { // (the map lies along the rain: the soil's height)
                        const uint32_t bx = sx / RN_ZB, by = row / RN_ZB;
                        if (!zk[by][bx]) {
                            float z = 0.0f;
                            const float half = (float)RN_ZB * 0.5f - (float)(sx % RN_ZB), halfy = (float)RN_ZB * 0.5f - (float)(row % RN_ZB);
                            if (!landscape_height(x + (half - 0.5f) * GF_RAIN_CELL_CM, y + (halfy - 0.5f) * GF_RAIN_CELL_CM, &z)) z = 0.0f;
                            zs[by][bx] = z, zk[by][bx] = true;
                        }
                        const float z = zs[by][bx] + (float)(int16_t)(w0 & 0xFFFFu) * H_STEP;
                        u += e->map.slant[0] * z, v += e->map.slant[1] * z;
                    }
                    const float mu = (u - e->map.u0[0]) * e->inv_cell, mv = (v - e->map.u0[1]) * e->inv_cell;
                    if (mu >= 0.0f && mv >= 0.0f && mu < (float)WATER_GW_N && mv < (float)WATER_GW_N) {
                        const WaterGroundCell* g = &e->map.cells[(uint32_t)mv * WATER_GW_N + (uint32_t)mu];
                        open = g->open < 0.0f ? 0.0f : g->open > 1.0f ? 1.0f : g->open;
                        if (e->water && g->water_cm > 0.0f) water = g->water_cm;
                    }
                }
            }
            RN.info[s] = info;
            float m = RN.m[s];
            if (dt > 0.0f) {
                const float a = open * e->rise + (water < 0.5f ? water * 2.0f : 1.0f) * e->puddle;
                if (a > 0.0f || m > 0.0f) m = rain_solve(m, a, e->dry[type] * (e->sun0 + e->sun1 * open), dt), RN.m[s] = m;
            }
            if (info) sum += m, n++;
            if (m > mx) mx = m;
        }
    }
    RN.sum[slice] = sum, RN.max[slice] = mx, RN.count[slice] = n;
}

// The window follows the camera a tile at a time: the cells that come in take the open sky's value
static void rain_scroll(void) {
    const float tile = (float)RN_SNAP * GF_RAIN_CELL_CM;
    int32_t first[2];
    for (int i = 0; i < 2; i++) first[i] = (int32_t)floorf(clampf(RN.cam[i], -1e8f, 1e8f) / tile) * RN_SNAP - (int32_t)(GF_RAIN_N / 2);
    if (RN.placed && first[0] == RN.first[0] && first[1] == RN.first[1]) return;
    const int32_t mask = (int32_t)(GF_RAIN_N - 1);
    for (uint32_t s = 0; s < RN_CELLS; s++) {
        const int32_t sx = (int32_t)(s % GF_RAIN_N), sy = (int32_t)(s / GF_RAIN_N);
        if (RN.placed && RN.first[0] + ((sx - RN.first[0]) & mask) == first[0] + ((sx - first[0]) & mask) &&
            RN.first[1] + ((sy - RN.first[1]) & mask) == first[1] + ((sy - first[1]) & mask))
            continue;
        RN.m[s] = RN.open, RN.info[s] = 0;
    }
    RN.first[0] = first[0], RN.first[1] = first[1], RN.placed = true;
}

static void rain_stats(void) {
    float sum = 0.0f, mx = 0.0f;
    uint32_t n = 0;
    for (uint32_t k = 0; k < RN_SLICES; k++) sum += RN.sum[k], mx = fmaxf(mx, RN.max[k]), n += RN.count[k];
    G.st.rain_on = RN.on, G.st.rain_cells = n, G.st.rain_open = RN.open;
    G.st.rain_mean = n ? sum / (float)n : 0.0f, G.st.rain_max = mx;
}

// The first Rain actor that wets the soil
static const CRain* rain_actor(World* w) {
    for (uint32_t ai = 0; w && ai < w->archetype_count; ai++) {
        EcsArchetype* a = &w->archetypes[ai];
        if (!a->count || !(a->mask & COMP_BIT(COMP_RAIN))) continue;
        const CRain* r = ecs_arch_column(a, COMP_RAIN);
        for (uint32_t i = 0; i < a->count; i++)
            if (r[i].soil_wetting) return &r[i];
    }
    return NULL;
}

static void rain_run(World* w, float dt) {
    if (RN.env_off || !G.playing) {
        if (RN.on) rain_clear();
        return;
    }
    const CRain* rain = rain_actor(w);
    if (rain) {
        RN.wet_time = fmaxf(rain->soil_wet_time, 0.1f), RN.puddle_time = fmaxf(rain->soil_puddle_time, 0.1f);
        RN.dry_time = fmaxf(rain->soil_dry_time, 0.1f);
        RN.on = true;
    }
    if (!RN.on || !(dt > 0.0f)) return; // (a pause: no bit changes)
    rain_scroll();
    RainEnv e;
    rain_env(&e, rain);
    G.st.rain_map_age = e.has_map ? e.map.age : 0u;
    for (uint32_t k = 0; k < RN_SLICES; k++) RN.acc[k] += dt;
    // past the window: the open sky, no standing water, loam
    if (e.rise > 0.0f || RN.open > 0.0f) RN.open = rain_solve(RN.open, e.rise, e.dry[GF_SOIL_LOAM] * (e.sun0 + e.sun1), dt);
    const uint32_t k = RN.cursor % RN_SLICES;
    rain_slice_run(&e, k, RN.acc[k]);
    RN.acc[k] = 0.0f, RN.cursor = (k + 1u) % RN_SLICES;
    G.st.rain_slice = GF_RAIN_SLICE;
    if (!rain && RN.open == 0.0f) { // (the Rain gone and all dry: off)
        bool wet = false;
        for (uint32_t q = 0; q < RN_SLICES && !wet; q++) wet = RN.max[q] > 0.0f;
        if (!wet) rain_clear();
    }
}

void ground_field_rain_update(World* w, float dt) {
    const double t0 = re_time_seconds();
    G.st.rain_slice = 0, G.st.rain_map_age = 0;
    rain_run(w, dt);
    RN.cam_set = false; // (the next frame's first view gives it again)
    rain_stats();
    G.st.rain_ms = (re_time_seconds() - t0) * 1000.0;
}

void ground_field_rain_skip(float seconds) {
    if (!RN.on || !(seconds > 0.0f)) return;
    RainEnv e;
    rain_env(&e, NULL); // (asleep: no rain)
    if (RN.open > 0.0f) RN.open = rain_solve(RN.open, 0.0f, e.dry[GF_SOIL_LOAM] * (e.sun0 + e.sun1), seconds);
    if (RN.placed)
        for (uint32_t k = 0; k < RN_SLICES; k++) rain_slice_run(&e, k, seconds);
    rain_stats();
}

// GRND v3's RSOL block: the window's corner, the open value, the moisture, the slices' dt (not written with the layer dry)
static bool rain_has_water(void) {
    if (!RN.on) return false;
    if (RN.open > 0.0f) return true;
    for (uint32_t i = 0; RN.placed && i < RN_CELLS; i++)
        if (RN.m[i] > 0.0f) return true;
    return false;
}
static void rain_save(uint8_t* out) {
    RsolHead h = { RSOL_TAG, GF_RAIN_N, { RN.first[0], RN.first[1] }, RN.open, RN.cursor, { 0 } };
    memcpy(h.acc, RN.acc, sizeof h.acc);
    memcpy(out, &h, sizeof h);
    out += sizeof h;
    for (uint32_t i = 0; i < RN_CELLS; i++) {
        uint16_t q = (uint16_t)(clampf(RN.placed ? RN.m[i] : RN.open, 0.0f, 1.0f) * 65535.0f + 0.5f);
        memcpy(out + i * 2u, &q, 2);
    }
}
static void rain_load(const uint8_t* in, uint32_t n) {
    RsolHead h;
    if (n < RSOL_BYTES || !G.playing || RN.env_off) return;
    memcpy(&h, in, sizeof h);
    if (h.tag != RSOL_TAG || h.n != GF_RAIN_N) return;
    in += sizeof h;
    RN.on = true, RN.placed = true;
    RN.first[0] = h.first[0], RN.first[1] = h.first[1];
    RN.open = h.open >= 0.0f && h.open <= 1.0f ? h.open : 0.0f;
    RN.cursor = h.cursor % RN_SLICES;
    for (uint32_t k = 0; k < RN_SLICES; k++) RN.acc[k] = h.acc[k] >= 0.0f && h.acc[k] < 1e6f ? h.acc[k] : 0.0f;
    for (uint32_t i = 0; i < RN_CELLS; i++) {
        uint16_t q;
        memcpy(&q, in + i * 2u, 2);
        RN.m[i] = (float)q / 65535.0f;
        RN.max[i / GF_RAIN_SLICE] = fmaxf(RN.max[i / GF_RAIN_SLICE], RN.m[i]);
    }
}

// --- Every frame ---

static void meshes_update(void) {
    uint32_t key = landscape_generation() * 31u ^ render_mesh_generation();
    for (uint32_t i = 0; i < GF_FIELDS; i++) key = key * 16777619u ^ (G.f[i].used ? G.f[i].land_index + 1u : 0u);
    if (key == G.mesh_key && ++G.mesh_frames < 120u) return;
    G.mesh_frames = 0;
    uint32_t bits[MESH_WORDS];
    memset(bits, 0, sizeof bits);
    for (uint32_t i = 0; i < GF_FIELDS; i++) {
        const Field* f = &G.f[i];
        LandscapeInfo li;
        if (!f->used || !landscape_info(f->land_index, &li)) continue;
        for (uint32_t c = 0; c < li.chunks * li.chunks + 64u; c++) { // ((N16) and the fine blocks' pool)
            uint32_t id = c < li.chunks * li.chunks ? landscape_chunk_mesh(f->land_index, c) : landscape_fine_mesh(c - li.chunks * li.chunks);
            if (!id) continue;
            uint32_t ids[16], n = render_mesh_sections(id, ids, 16);
            for (uint32_t k = 0; k < n && k < 16; k++) {
                uint32_t s = render_mesh_slot(ids[k]);
                if (s == SHAPE_CUBE || s >= MESH_WORDS * 32u) continue; // (not read yet)
                bits[s >> 5] |= 1u << (s & 31u);
            }
        }
    }
    if (key != G.mesh_key || memcmp(bits, G.mesh_bits, sizeof bits)) memcpy(G.mesh_bits, bits, sizeof bits), G.meshes_dirty = true;
    G.mesh_key = key;
}

static void layout_update(void) {
    uint32_t w = MESH_WORDS;
    for (uint32_t i = 0; i < GF_FIELDS; i++)
        if (G.f[i].used) G.f[i].table_word = w, w += G.f[i].tiles * G.f[i].tiles + deform_words(&G.f[i]); // ((N16) its deform table after it)
    G.table_words = w - MESH_WORDS;
    G.pool_word = (w + 63u) & ~63u;
}

void ground_field_update(World* w) {
    (void)w;
    double t0 = re_time_seconds();
    G.frame++;
    G.st.brushes = G.st.cells_changed = 0, G.st.brush_ms = 0.0;
    G.st.edge_tiles = G.st.edge_stale = 0; // (N29: the grids counted; the builds from here to the next update)
    for (uint32_t i = 0; i < G.hw && i < g_edge_cap; i++)
        G.st.edge_tiles += (g_edge_state[i] & EDGE_HAS) != 0, G.st.edge_stale += (g_edge_state[i] & EDGE_STALE) != 0;
    G.st.edge_builds = 0, G.st.edge_ms = 0.0;
    // the fields follow the landscapes
    bool seen[GF_FIELDS] = { false };
    uint32_t nl = landscape_count();
    for (uint32_t i = 0; i < nl; i++) {
        LandscapeInfo li;
        if (!landscape_info(i, &li)) continue;
        Field* f = NULL;
        for (uint32_t k = 0; k < GF_FIELDS && !f; k++)
            if (G.f[k].used && !seen[k] && !strcmp(G.f[k].name, li.name)) f = &G.f[k];
        if (f && fabsf(f->size - li.size) > 0.5f) { // (another size: its cells no longer fit)
            if (f->file_dirty && !G.playing) field_write(f);
            field_drop(f), f = NULL;
        }
        if (!f) f = field_make(&li, i);
        if (!f) continue;
        seen[f - G.f] = true;
        f->land = li.e, f->land_index = i;
        float mx = li.origin[0] - li.size * 0.5f, my = li.origin[1] - li.size * 0.5f;
        if (mx != f->min[0] || my != f->min[1]) f->min[0] = mx, f->min[1] = my; // (the landscape moved: its soil with it)
    }
    for (uint32_t k = 0; k < GF_FIELDS; k++)
        if (G.f[k].used && !seen[k]) {
            if (G.f[k].file_dirty && !G.playing) field_write(&G.f[k]);
            field_drop(&G.f[k]);
        }
    // the workers' stamps
    int32_t ns = re_atomic_load(&G.nstamp);
    ns = ns > (int32_t)STAMP_MAX ? (int32_t)STAMP_MAX : ns;
    G.st.stamps = 0;
    for (int32_t i = 0; i < ns; i++)
        if (re_atomic_load(&G.stamp_ready[i])) ground_field_brush(&G.stamp[i]), re_atomic_store(&G.stamp_ready[i], 0), G.st.stamps++, G.st.stamps_total++;
    re_atomic_store(&G.nstamp, 0);
    // the editor's changes into the files, a moment after the last
    if (!G.playing) {
        double now = re_time_seconds();
        for (uint32_t k = 0; k < GF_FIELDS; k++)
            if (G.f[k].used && G.f[k].file_dirty && now - G.f[k].last_edit > 0.5) field_write(&G.f[k]);
    }
    meshes_update(); // (the layout itself: at the upload, ground_field_gpu_upload)
    for (uint32_t k = 0; k < GF_FIELDS; k++) { // ((N16) the fine blocks' weights: copied when they change)
        Field* f = &G.f[k];
        if (!f->used) continue;
        LandDeformTable t;
        if (!landscape_deform_table(f->land_index, &t)) memset(&t, 0, sizeof t);
        uint32_t dw = 4u + (t.pw * t.ph + 3u) / 4u;
        if (dw != f->dwords) {
            free(f->dmir);
            f->dmir = calloc(dw, 4); // (a landscape's grid made: not a frame's)
            f->dwords = f->dmir ? dw : 0u, f->dver = ~t.version, G.layout_dirty = true;
        }
        if (!f->dmir || t.version == f->dver) continue;
        memset(f->dmir, 0, (size_t)f->dwords * 4u);
        f->dmir[0] = t.pw | t.ph << 16, f->dmir[2] = t.flags;
        memcpy(&f->dmir[1], &t.patch_cm, 4), memcpy(&f->dmir[3], &t.margin, 4);
        if (t.w && t.pw * t.ph) memcpy(&f->dmir[4], t.w, (size_t)t.pw * t.ph);
        f->dver = t.version, f->ddirty = true;
    }
    uint32_t nf = 0;
    for (uint32_t k = 0; k < GF_FIELDS; k++) nf += G.f[k].used;
    G.st.fields = nf, G.st.tiles = G.ntiles, G.st.tile_cap = G.tile_cap, G.st.stamps_dropped = (uint32_t)re_atomic_load(&G.dropped);
    G.st.pending_tiles = G.ndirty;
    G.st.update_ms = (re_time_seconds() - t0) * 1000.0;
}

void ground_field_save_files(void) {
    for (uint32_t k = 0; k < GF_FIELDS; k++)
        if (G.f[k].used && G.f[k].file_dirty) field_write(&G.f[k]);
}

void ground_field_begin_play(void) {
    ground_field_save_files(); // (the editor's last changes kept first)
    for (uint32_t k = 0; k < GF_FIELDS; k++)
        if (G.f[k].used) memcpy(G.f[k].base_table, G.f[k].table, (size_t)G.f[k].tiles * G.f[k].tiles * 4u);
    G.playing = true;
    rain_clear(); // (the rain's layer: dry and off until a Rain wets it)
}
void ground_field_end_play(void) {
    for (uint32_t k = 0; k < GF_FIELDS; k++)
        if (G.f[k].used) field_restore(&G.f[k]);
    G.playing = false;
    rain_clear();
}

// --- (C1 / N11) the co-op's view of the cells (ground_field.h "net", net_coop.h) ---

bool ground_field_net_reserve(uint32_t tiles) {
    while (G.nfree + (G.tile_cap - G.hw) < tiles)
        if (!pool_grow()) return false;
    if (!G.nd && !pool_grow()) return false; // (no pool yet: the dirty arrays made with it)
    G.net_reserved = true;
    return true;
}

uint32_t ground_field_net_take_dirty(uint32_t* out, uint32_t cap) {
    uint32_t n = 0, keep = 0;
    for (uint32_t i = 0; i < G.nnd; i++) {
        uint32_t s = G.nd_list[i];
        uint32_t m = s < G.tile_cap ? G.nd[s] : 0u;
        while (m && n < cap) {
            uint32_t b = bit_low(m);
            out[n++] = s * GF_NET_BANDS + b;
            m &= m - 1u;
        }
        if (s < G.tile_cap) G.nd[s] = (uint8_t)m; // (what did not fit stays dirty)
        if (m) G.nd_list[keep++] = s;
        else if (s < G.tile_cap) G.nd_in[s] = 0;
    }
    G.nnd = keep;
    return n;
}

static const uint32_t* net_base_tile(const Field* f, uint32_t ti) {
    if (f->base_table[ti]) return tile_ptr(f->base_table[ti] - 1);
    def_tile_for(f->type);
    return g_def_tile;
}

uint32_t ground_field_net_list_changed(uint32_t* cursor, uint32_t* out, uint32_t cap) {
    uint32_t n = 0, base = 0;
    for (uint32_t k = 0; k < GF_FIELDS; k++) {
        const Field* f = &G.f[k];
        if (!f->used) continue;
        const uint32_t size = f->tiles * f->tiles * GF_NET_BANDS;
        if (*cursor >= base + size) {
            base += size;
            continue;
        }
        uint32_t p = *cursor > base ? *cursor : base;
        while (p < base + size) {
            uint32_t ti = (p - base) / GF_NET_BANDS, b = (p - base) % GF_NET_BANDS, t = f->table[ti];
            if (!t || t == f->base_table[ti]) { // (untouched, or the level's own: nothing differs)
                p = base + (ti + 1u) * GF_NET_BANDS;
                continue;
            }
            const uint8_t* cur = (const uint8_t*)tile_ptr(t - 1) + b * GF_NET_BAND_BYTES;
            const uint8_t* bas = (const uint8_t*)net_base_tile(f, ti) + b * GF_NET_BAND_BYTES;
            if (memcmp(cur, bas, GF_NET_BAND_BYTES) != 0) {
                if (n >= cap) {
                    *cursor = p;
                    return n;
                }
                out[n++] = (t - 1u) * GF_NET_BANDS + b;
            }
            p++;
        }
        base += size;
    }
    *cursor = 0xFFFFFFFFu;
    return n;
}

uint32_t ground_field_net_write(uint32_t band_id, uint8_t* out, uint32_t cap) {
    const uint32_t slot = band_id / GF_NET_BANDS, band = band_id % GF_NET_BANDS;
    if (!G.owner || slot >= G.tile_cap || cap < BC_HEAD + BC_BYTES) return 0;
    const uint32_t ow = G.owner[slot], fi = (ow >> 24) - 1u, ti = ow & 0xFFFFFFu;
    if (!(ow >> 24) || fi >= GF_FIELDS || !G.f[fi].used || ti >= G.f[fi].tiles * G.f[fi].tiles || G.f[fi].table[ti] != slot + 1u) return 0;
    const Field* f = &G.f[fi];
    const uint16_t tx = (uint16_t)(ti % f->tiles), ty = (uint16_t)(ti / f->tiles);
    const uint8_t* cur = (const uint8_t*)tile_ptr(slot) + band * GF_NET_BAND_BYTES;
    const uint8_t* bas = (const uint8_t*)net_base_tile(f, ti) + band * GF_NET_BAND_BYTES;
    out[0] = (uint8_t)fi, out[1] = (uint8_t)tx, out[2] = (uint8_t)(tx >> 8), out[3] = (uint8_t)ty, out[4] = (uint8_t)(ty >> 8), out[5] = (uint8_t)band;
    uint32_t n = bc_encode_xor(cur, bas, out + BC_HEAD, cap - BC_HEAD);
    if (n) return out[6] = 1, BC_HEAD + n;
    out[6] = 0, memcpy(out + BC_HEAD, cur, BC_BYTES);
    return BC_HEAD + BC_BYTES;
}

bool ground_field_net_apply(const uint8_t* in, uint32_t n) {
    if (!in || n < BC_HEAD) return false;
    const uint32_t fi = in[0], band = in[5], mode = in[6];
    const int tx = (int16_t)(uint16_t)(in[1] | in[2] << 8), ty = (int16_t)(uint16_t)(in[3] | in[4] << 8);
    if (fi >= GF_FIELDS || !G.f[fi].used || band >= GF_NET_BANDS || mode > 1u) return false;
    Field* f = &G.f[fi];
    if (tx < 0 || ty < 0 || tx >= (int)f->tiles || ty >= (int)f->tiles) return false;
    const uint32_t ti = (uint32_t)ty * f->tiles + (uint32_t)tx;
    uint8_t cells[BC_BYTES];
    if (mode == 0u) {
        if (n != BC_HEAD + BC_BYTES) return false;
        memcpy(cells, in + BC_HEAD, BC_BYTES);
    } else {
        memcpy(cells, (const uint8_t*)net_base_tile(f, ti) + band * GF_NET_BAND_BYTES, BC_BYTES);
        if (!bc_apply_xor(in + BC_HEAD, n - BC_HEAD, cells)) return false;
    }
    const uint32_t t0 = f->table[ti];
    const bool makes = !t0 || (G.playing && t0 == f->base_table[ti]);
    if (makes && G.net_reserved && !G.nfree && G.hw >= G.tile_cap) return g_net_apply_fail++, false; // (past the reserve: not in the frame)
    const uint32_t t = tile_rw(f, ti);
    if (!t) return g_net_apply_fail++, false;
    memcpy((uint8_t*)tile_ptr(t - 1) + band * GF_NET_BAND_BYTES, cells, BC_BYTES);
    mark_tile(t - 1); // (the GPU's copy; no net dirty bit: it came from the server)
    edge_dirty(f, tx, ty);
    return true;
}

void ground_field_net_client(bool on) { g_net_client = on; }
uint32_t ground_field_net_dropped(void) { return (uint32_t)re_atomic_load(&g_net_dropped); }

void ground_field_net_reset(void) {
    for (uint32_t k = 0; k < GF_FIELDS; k++)
        if (G.f[k].used) field_restore(&G.f[k]);
    if (G.nd) {
        memset(G.nd, 0, G.tile_cap), memset(G.nd_in, 0, G.tile_cap);
        G.nnd = 0;
    }
    re_atomic_store(&g_net_dropped, 0);
    g_net_apply_fail = 0;
}

uint32_t ground_field_net_layout_hash(void) {
    uint32_t h = 0, nf = 0;
    for (uint32_t k = 0; k < GF_FIELDS; k++) {
        const Field* f = &G.f[k];
        if (!f->used) continue;
        nf++;
        uint32_t head[4] = { f->cells, f->tiles, f->type, 0 };
        memcpy(&head[3], &f->cell, 4);
        h = re_crc32(h, f->name, strlen(f->name)), h = re_crc32(h, head, sizeof head);
        for (uint32_t i = 0; i < f->tiles * f->tiles; i++) // (the baseline's tiles: the Play's copy of the level's own)
            if (f->base_table[i]) h = re_crc32(h, &i, 4), h = re_crc32(h, tile_ptr(f->base_table[i] - 1), TILE_BYTES);
    }
    return re_crc32(h, &nf, 4);
}

static void field_release(void);
void ground_field_init(const char* content_root) {
    field_release(); // (the soils' drying factors stay: set until shutdown)
    const char* no_rain = getenv("REALENGINE_NO_RAIN_SOIL");
    RN.env_off = no_rain && strcmp(no_rain, "1") == 0;
    const char* no_lay = getenv("REALENGINE_TEST_NO_LAY");
    bool lay = !no_lay || strcmp(no_lay, "1") != 0;
    ground_field_set_lay_draw(lay, lay);
    snprintf(G.root, sizeof G.root, "%s", content_root ? content_root : "");
}
void ground_field_shutdown(void) {
    field_release();
    memcpy(g_soil_dry, k_soil_dry, sizeof g_soil_dry);
    g_edge_outside = GF_EDGE_OUTSIDE_DEFAULT; // (N29)
}
static void field_release(void) {
    rain_clear();
    RN.cam_set = false;
    for (uint32_t k = 0; k < GF_FIELDS; k++)
        if (G.f[k].used) {
            if (G.f[k].file_dirty && !G.playing) field_write(&G.f[k]);
            free(G.f[k].table), free(G.f[k].base_table);
        }
    free(G.pool), free(G.tile_dirty), free(G.dirty_list), free(G.free_list);
    free(G.nd), free(G.nd_in), free(G.nd_list), free(G.owner); // (C1 / N11)
    free(g_crop), g_crop = NULL, g_crop_cap = 0; // (N6)
    free(g_edge), free(g_edge_state), g_edge = NULL, g_edge_state = NULL, g_edge_cap = 0; // (N29)
    free(g_pend.p);
    memset(&g_pend, 0, sizeof g_pend);
    memset(&G, 0, sizeof G);
    G.layout_dirty = true;
}
const GroundStats* ground_field_stats(void) { return &G.st; }

// (N6) the tiles with something standing (a stage seeded to ripe, the stubble, the weeds) within r of (x, y): each one's
// corner, its cell's side; nearest first is the caller's; up to cap (the count found)
static bool crop_stage(uint32_t w1) {
    uint32_t st = GF_W1_STAGE(w1);
    return (st >= GF_STAGE_SEEDED && st <= GF_STAGE_HARVESTED) || st == GF_STAGE_WEEDY;
}
uint32_t ground_field_crop_tiles(float x, float y, float r, GroundCropTile* out, uint32_t cap) {
    uint32_t n = 0, built = 0;
    double edge_t = 0.0;
    for (uint32_t k = 0; k < GF_FIELDS; k++) {
        const Field* fd = &G.f[k];
        if (!fd->used || !fd->table) continue;
        float ts = fd->cell * (float)GF_TILE;
        int t0x = (int)floorf((x - r - fd->min[0]) / ts), t1x = (int)floorf((x + r - fd->min[0]) / ts);
        int t0y = (int)floorf((y - r - fd->min[1]) / ts), t1y = (int)floorf((y + r - fd->min[1]) / ts);
        if (t0x < 0) t0x = 0;
        if (t0y < 0) t0y = 0;
        if (t1x >= (int)fd->tiles) t1x = (int)fd->tiles - 1;
        if (t1y >= (int)fd->tiles) t1y = (int)fd->tiles - 1;
        for (int ty = t0y; ty <= t1y; ty++)
            for (int tx = t0x; tx <= t1x; tx++) {
                uint32_t t = fd->table[(uint32_t)ty * fd->tiles + (uint32_t)tx];
                if (!t) continue;
                uint32_t s = t - 1;
                if (s < g_crop_cap && !g_crop[s]) { // (looked at once since it changed)
                    const uint32_t* c = tile_ptr(s);
                    bool any = false;
                    for (uint32_t i = 0; i < TILE_CELLS && !any; i++) any = crop_stage(c[2 * i + 1]);
                    g_crop[s] = any ? 2 : 1;
                }
                if (s >= g_crop_cap || g_crop[s] != 2) continue;
                float cx = fd->min[0] + ((float)tx + 0.5f) * ts, cy = fd->min[1] + ((float)ty + 0.5f) * ts;
                float dx = fmaxf(fabsf(x - cx) - ts * 0.5f, 0.0f), dy = fmaxf(fabsf(y - cy) - ts * 0.5f, 0.0f);
                float d = sqrtf(dx * dx + dy * dy);
                if (d > r) continue;
                if (n < cap) {
                    out[n].min[0] = cx - ts * 0.5f, out[n].min[1] = cy - ts * 0.5f, out[n].cell = fd->cell, out[n].dist = d;
                    out[n].edge = NULL;
                    if (s < g_edge_cap) { // (N29) its edge grid, built here when stale (a few a call)
                        if ((!(g_edge_state[s] & EDGE_BUILT) || (g_edge_state[s] & EDGE_STALE)) && built < GF_EDGE_BUILDS_PER_CALL) {
                            if (!built) edge_t = re_time_seconds();
                            edge_build(fd, tx, ty, s), built++;
                        }
                        if (g_edge_state[s] & EDGE_HAS) out[n].edge = g_edge + (size_t)s * GF_EDGE_BYTES;
                    }
                }
                n++;
            }
    }
    if (built) G.st.edge_builds += built, G.st.edge_ms += (re_time_seconds() - edge_t) * 1000.0;
    return n < cap ? n : cap;
}
static bool g_no_draw;
void ground_field_set_draw(bool on) { g_no_draw = !on; }

// --- Progress saves: GRND (version, fields; each: name, cells, tiles changed; each: index, delta bytes, delta) ---

uint32_t ground_field_save_write(uint8_t* out, uint32_t cap) {
    uint32_t at = 8, nf = 0;
    const bool wet = rain_has_water();
    if (cap < 8) return 0;
    for (uint32_t k = 0; k < GF_FIELDS; k++) {
        Field* f = &G.f[k];
        if (!f->used) continue;
        uint32_t nt = 0;
        for (uint32_t i = 0; i < f->tiles * f->tiles; i++) nt += f->table[i] != f->base_table[i];
        if (!nt) continue;
        if (at + 40 > cap) return 0;
        memcpy(out + at, f->name, 32), memcpy(out + at + 32, &f->cells, 4);
        uint32_t nt_at = at + 36;
        at += 40;
        uint32_t written = 0;
        def_tile_for(f->type);
        for (uint32_t i = 0; i < f->tiles * f->tiles; i++) {
            if (f->table[i] == f->base_table[i]) continue;
            const uint32_t* base = f->base_table[i] ? tile_ptr(f->base_table[i] - 1) : g_def_tile;
            if (at + 8 > cap) return 0;
            uint32_t dn = progress_delta_write(base, tile_ptr(f->table[i] - 1), TILE_BYTES, out + at + 8, cap - at - 8);
            if (!dn) return 0;
            memcpy(out + at, &i, 4), memcpy(out + at + 4, &dn, 4);
            at += 8 + dn, written++;
        }
        memcpy(out + nt_at, &written, 4);
        nf++;
    }
    if (!nf && !wet) return 0;
    if (wet) {
        if (cap - at < RSOL_BYTES) return 0;
        rain_save(out + at);
        at += RSOL_BYTES;
    }
    uint32_t v = GRND_VERSION;
    memcpy(out, &v, 4), memcpy(out + 4, &nf, 4);
    return at;
}

// Where the fields' records end in a GRND chunk (0: cut short)
static uint32_t grnd_fields_end(const uint8_t* in, uint32_t n) {
    uint32_t nf, at = 8;
    memcpy(&nf, in + 4, 4);
    if (nf > 32u) return 0;
    for (uint32_t q = 0; q < nf; q++) {
        if (n - at < 40u) return 0;
        uint32_t nt;
        memcpy(&nt, in + at + 36, 4);
        at += 40u;
        for (uint32_t t = 0; t < nt; t++) {
            uint32_t dn;
            if (n - at < 8u) return 0;
            memcpy(&dn, in + at + 4, 4);
            if (dn > n - at - 8u) return 0;
            at += 8u + dn;
        }
    }
    return at;
}

// A loaded save's GRND is kept until each of its fields exists (Load Progress opens the level first: its landscapes
// come a frame or two later), then applied to it once

static void apply_pending(Field* only) {
    const uint8_t* in = g_pend.p;
    uint32_t n = g_pend.n;
    if (!in || n < 8) return;
    uint32_t v, nf, at = 8;
    memcpy(&v, in, 4), memcpy(&nf, in + 4, 4);
    if (v > GRND_VERSION) return;
    for (uint32_t q = 0; q < nf && q < 32 && at + 40 <= n; q++) {
        char name[33] = { 0 };
        uint32_t cells, nt;
        memcpy(name, in + at, 32), memcpy(&cells, in + at + 32, 4), memcpy(&nt, in + at + 36, 4);
        at += 40;
        Field* f = NULL;
        if (!(g_pend.applied & (1u << q)))
            for (uint32_t k = 0; k < GF_FIELDS && !f; k++)
                if (G.f[k].used && (!only || &G.f[k] == only) && !strcmp(G.f[k].name, name) && G.f[k].cells == cells) f = &G.f[k];
        if (f) g_pend.applied |= 1u << q;
        for (uint32_t t = 0; t < nt && at + 8 <= n; t++) {
            uint32_t i, dn;
            memcpy(&i, in + at, 4), memcpy(&dn, in + at + 4, 4);
            if (dn > n - at - 8) return;
            if (f && i < f->tiles * f->tiles) {
                uint32_t b = f->base_table[i];
                uint32_t nt2 = tile_new(b ? tile_ptr(b - 1) : NULL, f->type);
                if (nt2) {
                    if (f->table[i] && f->table[i] != b) tile_free(f->table[i]);
                    f->table[i] = nt2;
                    if (G.owner && nt2 - 1 < G.tile_cap) G.owner[nt2 - 1] = ((uint32_t)(f - G.f) + 1u) << 24 | i; // (C1 / N11)
                    nd_mark(nt2 - 1, 0xFFu);
                    progress_delta_apply(tile_ptr(nt2 - 1), TILE_BYTES, in + at + 8, dn);
                    if (v < 2u) tile_clear_lay(tile_ptr(nt2 - 1));
                    G.tables_dirty = true;
                    edge_dirty(f, (int)(i % f->tiles), (int)(i / f->tiles)); // (N29)
                }
            }
            at += 8 + dn;
        }
    }
}

bool ground_field_save_read(const uint8_t* in, uint32_t n) {
    for (uint32_t k = 0; k < GF_FIELDS; k++)
        if (G.f[k].used) field_restore(&G.f[k]);
    free(g_pend.p);
    memset(&g_pend, 0, sizeof g_pend);
    rain_clear(); // (v1, v2, no chunk: the rain's layer dry)
    if (!in || n < 8) return n == 0;
    uint32_t v;
    memcpy(&v, in, 4);
    if (v > GRND_VERSION || !(g_pend.p = malloc(n))) return false;
    memcpy(g_pend.p, in, n), g_pend.n = n;
    if (v >= 3u) { // (the RSOL block after the fields' tiles)
        uint32_t end = grnd_fields_end(in, n);
        if (end) rain_load(in + end, n - end);
    }
    apply_pending(NULL);
    return true;
}

// --- The GPU's copy ---
// One device buffer: [mesh bits][the fields' tables][the tiles]. The frame's GpuFrame points at what the GPU has whole
// (GG.snap: taken when the last table word went up); a new layout (a field made or dropped) goes up in a new buffer while
// the frames keep the old one, then switches. A bigger pool copies the old buffer on the GPU (no pop). A buffer let go is
// destroyed a few frames later (the frames in flight may still read it).

typedef struct GfSnap {
    VkDeviceAddress addr;
    uint32_t n;
    float gf[GF_FIELDS][4];
    uint32_t gf_u[GF_FIELDS][4];
} GfSnap;

static struct {
    VkCtx* vk;
    GpuBuf dev, stage[RE_FRAMES_IN_FLIGHT];
    struct { GpuBuf b; uint32_t frame; } retired[8];
    uint32_t nretired, frame;
    uint32_t dev_pool_word, dev_table_words; // (the layout the device buffer holds)
    bool valid;
    GfSnap snap;
} GG;

static void retire(GpuBuf* b) {
    if (!b->buffer) return;
    if (GG.nretired >= 8) vkDeviceWaitIdle(GG.vk->device), gpu_buf_destroy(GG.vk, &GG.retired[0].b), memmove(&GG.retired[0], &GG.retired[1], sizeof GG.retired[0] * 7), GG.nretired--;
    GG.retired[GG.nretired].b = *b, GG.retired[GG.nretired].frame = GG.frame, GG.nretired++;
    memset(b, 0, sizeof *b);
}

bool ground_field_gpu_init(VkCtx* vk) {
    memset(&GG, 0, sizeof GG);
    GG.vk = vk;
    for (int i = 0; i < RE_FRAMES_IN_FLIGHT; i++)
        if (!gpu_buf_create(vk, &GG.stage[i], STAGE_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true)) return false;
    G.layout_dirty = true;
    return true;
}
void ground_field_gpu_shutdown(VkCtx* vk) {
    if (!GG.vk) return;
    gpu_buf_destroy(vk, &GG.dev);
    for (uint32_t i = 0; i < GG.nretired; i++) gpu_buf_destroy(vk, &GG.retired[i].b);
    for (int i = 0; i < RE_FRAMES_IN_FLIGHT; i++) gpu_buf_destroy(vk, &GG.stage[i]);
    memset(&GG, 0, sizeof GG);
}

static void snap_take(VkDeviceAddress addr) {
    GfSnap s = { 0 };
    s.addr = addr;
    for (uint32_t k = 0; k < GF_FIELDS; k++) {
        const Field* f = &G.f[k];
        if (!f->used) continue;
        s.gf[s.n][0] = f->min[0], s.gf[s.n][1] = f->min[1], s.gf[s.n][2] = f->cell, s.gf[s.n][3] = 1.0f / f->cell;
        s.gf_u[s.n][0] = f->cells, s.gf_u[s.n][1] = f->tiles, s.gf_u[s.n][2] = f->table_word, s.gf_u[s.n][3] = G.pool_word;
        s.n++;
    }
    GG.snap = s;
}

const uint32_t* ground_field_mesh_bits(uint32_t* nwords) {
    *nwords = MESH_WORDS;
    return G.mesh_bits;
}

void ground_field_gpu_upload(void* cmdp, uint32_t slot) {
    VkCommandBuffer cmd = (VkCommandBuffer)cmdp;
    G.st.upload_bytes = G.st.upload_tiles = 0;
    GG.frame++;
    while (GG.nretired && GG.frame - GG.retired[0].frame > RE_FRAMES_IN_FLIGHT + 1u) { // (no frame in flight reads it now)
        gpu_buf_destroy(GG.vk, &GG.retired[0].b);
        memmove(&GG.retired[0], &GG.retired[1], sizeof GG.retired[0] * (GG.nretired - 1));
        GG.nretired--;
    }
    uint32_t nf = 0;
    for (uint32_t k = 0; k < GF_FIELDS; k++) nf += G.f[k].used;
    if (!GG.vk || slot >= RE_FRAMES_IN_FLIGHT) return;
    if (!nf) {
        GG.valid = false;
        return;
    }
    const bool relayout = G.layout_dirty; // (a field made or dropped)
    if (relayout) layout_update(), G.layout_dirty = false;
    VkDeviceSize need = ((VkDeviceSize)G.pool_word + (VkDeviceSize)G.tile_cap * TILE_WORDS) * 4u;
    bool same_layout = GG.dev.buffer && !relayout && GG.dev_pool_word == G.pool_word && GG.dev_table_words == G.table_words;
    if (!GG.dev.buffer || GG.dev.size < need || !same_layout) {
        GpuBuf old = GG.dev;
        memset(&GG.dev, 0, sizeof GG.dev);
        VkDeviceSize size = GG.dev.size > need ? GG.dev.size : need + need / 2;
        if (old.buffer && old.size >= need) size = old.size;
        if (!gpu_buf_create(GG.vk, &GG.dev, size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false)) {
            memset(&GG.dev, 0, sizeof GG.dev);
            GG.dev = old; // (no memory: the old one kept, the change waits)
            return;
        }
        if (same_layout) { // (only more tiles: the old contents copied on the GPU, the frames go on)
            VkBufferCopy c = { 0, 0, old.size };
            vkCmdCopyBuffer(cmd, old.buffer, GG.dev.buffer, 1, &c);
            gpu_barrier(cmd, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            if (GG.valid) GG.snap.addr = GG.dev.addr;
        } else { // (another layout: everything again into the new buffer; the frames keep the old one until it is whole)
            for (uint32_t s = 0; s < G.hw; s++) mark_tile(s);
            G.meshes_dirty = G.tables_dirty = true, G.tables_cursor = 0, GG.valid = false;
        }
        retire(&old);
        GG.dev_pool_word = G.pool_word, GG.dev_table_words = G.table_words;
    }
    uint8_t* st = GG.stage[slot].mapped;
    VkBufferCopy rg[200];
    uint32_t nr = 0, at = 0;
    if (G.meshes_dirty) {
        memcpy(st, G.mesh_bits, sizeof G.mesh_bits);
        rg[nr++] = (VkBufferCopy){ 0, 0, sizeof G.mesh_bits };
        at += sizeof G.mesh_bits, G.meshes_dirty = false;
    }
    while (G.ndirty && at + TILE_BYTES <= STAGE_BYTES && nr < 190) {
        uint32_t s = G.dirty_list[--G.ndirty];
        G.tile_dirty[s] = 0;
        memcpy(st + at, tile_ptr(s), TILE_BYTES);
        VkDeviceSize dst = ((VkDeviceSize)G.pool_word + (VkDeviceSize)s * TILE_WORDS) * 4u;
        if (nr && rg[nr - 1].srcOffset + rg[nr - 1].size == at && rg[nr - 1].dstOffset + rg[nr - 1].size == dst) rg[nr - 1].size += TILE_BYTES; // (neighbors: one copy)
        else rg[nr++] = (VkBufferCopy){ at, dst, TILE_BYTES };
        at += TILE_BYTES, G.st.upload_tiles++;
    }
    // the tables once their tiles are all there (a table never points at a tile the GPU has not got)
    bool streamed = false; // ((N16) the tables' words went up this frame: the deform words with them, not again below)
    if (!G.ndirty && (G.tables_dirty || G.tables_cursor) && nr < 198 && G.table_words) {
        streamed = true;
        if (G.tables_dirty) G.tables_cursor = 0, G.tables_dirty = false;
        uint32_t room = (STAGE_BYTES - at) / 4u, left = G.table_words - G.tables_cursor, nw = left < room ? left : room;
        uint32_t* sw = (uint32_t*)(st + at);
        uint32_t wi = 0;
        for (uint32_t k = 0; k < GF_FIELDS && wi < G.tables_cursor + nw; k++) { // (the fields' tables, back to back)
            const Field* f = &G.f[k];
            if (!f->used) continue;
            uint32_t tt = f->tiles * f->tiles, tn = tt + deform_words(f); // ((N16) the table, then its deform words)
            if (wi + tn > G.tables_cursor) {
                uint32_t from = G.tables_cursor > wi ? G.tables_cursor - wi : 0, to = G.tables_cursor + nw - wi < tn ? G.tables_cursor + nw - wi : tn;
                uint32_t a = from, b = to < tt ? to : tt;
                if (a < b) memcpy(sw + (wi + a - G.tables_cursor), f->table + a, (size_t)(b - a) * 4u);
                a = from > tt ? from : tt, b = to;
                if (a < b) {
                    if (f->dmir) memcpy(sw + (wi + a - G.tables_cursor), f->dmir + (a - tt), (size_t)(b - a) * 4u);
                    else memset(sw + (wi + a - G.tables_cursor), 0, (size_t)(b - a) * 4u);
                }
            }
            wi += tn;
        }
        rg[nr++] = (VkBufferCopy){ at, ((VkDeviceSize)MESH_WORDS + G.tables_cursor) * 4u, (VkDeviceSize)nw * 4u };
        at += nw * 4u;
        G.tables_cursor += nw;
        if (G.tables_cursor >= G.table_words) G.tables_cursor = 0, GG.valid = true, snap_take(GG.dev.addr);
    }
    // ((N16) the fine blocks' weights changed: their words alone, once the buffer is whole)
    if (GG.valid && !streamed && !G.tables_dirty && !G.tables_cursor)
        for (uint32_t k = 0; k < GF_FIELDS && nr < 199; k++) {
            Field* f = &G.f[k];
            if (!f->used || !f->ddirty || !f->dmir || at + f->dwords * 4u > STAGE_BYTES) continue;
            memcpy(st + at, f->dmir, (size_t)f->dwords * 4u);
            rg[nr++] = (VkBufferCopy){ at, ((VkDeviceSize)f->table_word + (VkDeviceSize)f->tiles * f->tiles) * 4u, (VkDeviceSize)f->dwords * 4u };
            at += f->dwords * 4u, f->ddirty = false;
        }
    if (nr) vkCmdCopyBuffer(cmd, GG.stage[slot].buffer, GG.dev.buffer, nr, rg);
    G.st.upload_bytes = at;
    G.st.gpu_bytes = GG.dev.size + (uint64_t)STAGE_BYTES * RE_FRAMES_IN_FLIGHT;
}

void ground_field_set_quality(int level) { g_detail = level < 0 ? 0 : level > 4 ? 4 : level; }
void ground_field_set_lay_draw(bool lodge, bool straw) { g_lodge_draw = lodge, g_straw_draw = straw; }
void ground_field_fill_frame(GpuFrame* fr) {
    if (!RN.cam_set) RN.cam[0] = fr->camera_pos[0], RN.cam[1] = fr->camera_pos[1], RN.cam_set = true; // (the rain's window: the frame's first view)
    fr->gf_buf = 0, fr->gf_count = 0, fr->gf_flags = 0;
    memset(fr->gf, 0, sizeof fr->gf), memset(fr->gf_u, 0, sizeof fr->gf_u);
    bool any = false;
    for (uint32_t k = 0; k < GF_FIELDS; k++) any |= G.f[k].used;
    G.st.gpu_fields = GG.valid && GG.snap.addr && any ? GG.snap.n : 0;
    if (!GG.valid || !GG.snap.addr || !any || g_no_draw) return;
    static int no_clods = -1; // (REALENGINE_NO_CLODS=1: the soil's detail as on Low, to compare and measure)
    if (no_clods < 0) no_clods = getenv("REALENGINE_NO_CLODS") != NULL;
    fr->gf_flags = no_clods ? 0u : (uint32_t)g_detail; // ((N17) GF_DETAIL_MASK)
    if (g_lodge_draw) fr->gf_flags |= GF_FLAG_LODGE;
    if (g_straw_draw && g_detail >= 1) fr->gf_flags |= GF_FLAG_STRAW;
    fr->gf_buf = GG.snap.addr, fr->gf_count = GG.snap.n;
    memcpy(fr->gf, GG.snap.gf, sizeof fr->gf), memcpy(fr->gf_u, GG.snap.gf_u, sizeof fr->gf_u);
}

// --- (farm) the micro relief: a 25 cm lattice of hashed heights, smooth between its points ---
static uint32_t rel_hash(int32_t x, int32_t y) {
    uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u;
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
    return h;
}
static float rel_noise(float x, float y) { // (-1..1)
    float fx = floorf(x), fy = floorf(y), u = x - fx, v = y - fy;
    int32_t ix = (int32_t)fx, iy = (int32_t)fy;
    float a = (float)(rel_hash(ix, iy) & 0xFFFFu), b = (float)(rel_hash(ix + 1, iy) & 0xFFFFu);
    float c = (float)(rel_hash(ix, iy + 1) & 0xFFFFu), d = (float)(rel_hash(ix + 1, iy + 1) & 0xFFFFu);
    u = u * u * (3.0f - 2.0f * u), v = v * v * (3.0f - 2.0f * v);
    return ((a + (b - a) * u) * (1.0f - v) + (c + (d - c) * u) * v) / 32767.5f - 1.0f;
}
// a cell's share: its noise's amplitude (cm) and the strength of its turned slices (0-1: plowed, less where packed)
static void cell_relief(const Field* f, uint32_t w0, uint32_t w1, bool in, float* amp, float* slice) {
    *amp = *slice = 0.0f;
    if (!in || (w0 == def_w0() && (w1 & ~15u) == (def_w1(f->type) & ~15u))) return;
    // the amplitude by the cultivation: clods after the plow, crumbs after the harrow, grass on the raw ground
    static const float AMP[GF_STAGE_COUNT] = { 1.2f, 3.6f, 1.1f, 0.9f, 0.9f, 0.9f, 0.9f, 1.0f, 1.0f, 1.3f };
    static const float SOIL[GF_SOIL_COUNT] = { 1.0f, 1.25f, 0.6f, 0.8f, 1.1f }; // (clay holds big clods, sand none)
    uint32_t stage = GF_W1_STAGE(w1), type = w1 & 15u;
    float comp = (float)(w0 >> 16 & 255u) / 255.0f;
    *amp = AMP[stage < GF_STAGE_COUNT ? stage : 0] * SOIL[type < GF_SOIL_COUNT ? type : 0] * (1.2f - 0.9f * comp); // (a packed track is smooth)
    if (stage == GF_STAGE_PLOWED) *slice = clampf(1.25f - 1.2f * comp, 0.0f, 1.0f);
}
// (N17) the plow's turned slices (ground_field.glsl GfLeiva, the same numbers): their period and height (cm), and the
// profile across the furrows of a cell with the word w1, the rows bent by warp
#define LEIVA_P 32.0f
#define LEIVA_CM 1.7f
static float leiva_prof(float x, float y, uint32_t w1, float warp) {
    float dir = (float)(w1 >> 24) / 255.0f * 3.14159265f, ph = (-x * sinf(dir) + y * cosf(dir) + warp) * (6.2831853f / LEIVA_P);
    return sinf(ph) + 0.35f * sinf(2.0f * ph);
}
// (2026-11-26, N16) bilinear between the four cells as the height (the nearest one's alone made a step at a tile's or a
// strip's edge, which the fine blocks drew): ground_field.glsl gf_surface's twin, its noise and its slices apart
static void relief_parts(float x, float y, float* noise, float* slices) {
    *noise = *slices = 0.0f;
    Field* f = field_at(x, y, NULL, NULL);
    if (!f) return;
    float gx = (x - f->min[0]) / f->cell - 0.5f, gy = (y - f->min[1]) / f->cell - 0.5f;
    int ix = (int)floorf(gx), iy = (int)floorf(gy);
    float fx = gx - (float)ix, fy = gy - (float)iy, a[4], s[4];
    uint32_t w1s[4];
    for (int k = 0; k < 4; k++) {
        uint32_t w0;
        bool in = cell_get(f, ix + (k & 1), iy + (k >> 1), &w0, &w1s[k]);
        cell_relief(f, w0, w1s[k], in, &a[k], &s[k]);
    }
    float wb[4] = { (1.0f - fx) * (1.0f - fy), fx * (1.0f - fy), (1.0f - fx) * fy, fx * fy };
    float amp = 0.0f, any = 0.0f;
    for (int k = 0; k < 4; k++) amp += wb[k] * a[k], any += wb[k] * s[k];
    if (amp == 0.0f && any == 0.0f) return; // (the untouched ground: the landscape as it is)
    *noise = (rel_noise(x / 25.0f, y / 25.0f) * 0.7f + rel_noise(x / 11.0f + 17.0f, y / 11.0f + 5.0f) * 0.3f) * amp;
    if (any <= 0.0f) return;
    float warp = 6.0f * rel_noise(x / 70.0f + 5.3f, y / 70.0f + 1.7f) + 2.2f * rel_noise(x / 23.0f + 3.7f, y / 23.0f + 9.1f);
    float h = LEIVA_CM * (0.8f + 0.4f * rel_noise(x / 45.0f + 11.2f, y / 45.0f + 4.4f)), v = 0.0f;
    for (int k = 0; k < 4; k++)
        if (wb[k] * s[k] > 0.0f) v += wb[k] * s[k] * leiva_prof(x, y, w1s[k], warp);
    *slices = v * h;
}
float ground_field_relief_cm(float x, float y, const GroundSample* g) {
    (void)g;
    float n, s;
    relief_parts(x, y, &n, &s);
    return n + s;
}

// (N16) the soil's surface as it is drawn (cm over the landscape: the height and the micro relief): on a Deformable
// landscape the value at its fine grid's vertices, across the triangle the chunk draws there (mesh.vert moves those
// vertices by gf_surface: the same numbers); elsewhere at the point itself
static float surf_at(float x, float y) {
    GroundSample g;
    return ground_field_sample(x, y, &g) ? g.height_cm + ground_field_relief_cm(x, y, &g) : 0.0f;
}
static float surf_drawn(float x, float y) { // (a fine vertex's: mesh.vert's; (N17) the slices only on a near block's grid)
    GroundSample g;
    if (!ground_field_sample(x, y, &g)) return 0.0f;
    float n, s;
    relief_parts(x, y, &n, &s);
    return landscape_deform_weight(x, y) * (g.height_cm + n) + landscape_deform_near(x, y) * s;
}
float ground_field_surface_cm(float x, float y) {
    float x0, y0, st;
    if (!landscape_deform_grid(x, y, &x0, &y0, &st)) return surf_at(x, y);
    float gx = (x - x0) / st, gy = (y - y0) / st, fx0 = floorf(gx), fy0 = floorf(gy), fx = gx - fx0, fy = gy - fy0;
    float ax = x0 + fx0 * st, ay = y0 + fy0 * st;
    float h00 = surf_drawn(ax, ay), h10 = surf_drawn(ax + st, ay), h01 = surf_drawn(ax, ay + st);
    if (fx + fy <= 1.0f) return h00 + (h10 - h00) * fx + (h01 - h00) * fy;
    float h11 = surf_drawn(ax + st, ay + st);
    return h11 + (h01 - h11) * (1.0f - fx) + (h10 - h11) * (1.0f - fy);
}

// (N16) a Ground Field tile was worked (made: its cells changed) in the world rectangle (landscape_fine.inc's blocks)
bool ground_field_area_touched(const float mn[2], const float mx[2]) {
    for (uint32_t k = 0; k < GF_FIELDS; k++) {
        const Field* f = &G.f[k];
        if (!f->used || !f->table) continue;
        float ts = f->cell * (float)GF_TILE;
        int x0 = (int)floorf((mn[0] - f->min[0]) / ts), x1 = (int)floorf((mx[0] - f->min[0]) / ts);
        int y0 = (int)floorf((mn[1] - f->min[1]) / ts), y1 = (int)floorf((mx[1] - f->min[1]) / ts);
        x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
        x1 = x1 >= (int)f->tiles ? (int)f->tiles - 1 : x1, y1 = y1 >= (int)f->tiles ? (int)f->tiles - 1 : y1;
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                if (f->table[(uint32_t)y * f->tiles + (uint32_t)x]) return true;
    }
    return false;
}
