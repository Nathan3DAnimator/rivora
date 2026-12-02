// Ground Field (N2, notas-dev/landscape.md "Ground Field"): the soil under each Landscape as a grid of 25 cm cells, the
// state the farm tools (the plugins of notas-dev/plugins-genero.md) work on and the wheels read:
//   * per cell (8 bytes): a height offset (0.5 mm steps: a rut, a furrow loosened up), compaction, moisture, the soil's
//     type, its cultivation stage (raw, plowed, harrowed, seeded, sprouted, growing, ripe, harvested), fertility and the
//     furrows' direction;
//   * kept sparse, in tiles of 32 x 32 cells (8 m): a landscape nobody worked costs nothing, a tile appears where a
//     brush first touches it. The CPU's copy is the master; the GPU's (one device buffer: the landscapes' chunk meshes
//     as bits, each field's tile table, the tiles) gets only the tiles that changed, a few per frame;
//   * drawn by mesh.frag on the landscape's chunks in every variant: plowed soil darker and rougher, the furrows' relief
//     (a normal across their direction, faded before it aliases), the ruts' height as a normal, wet soil darker and shinier.
//     The landscape's mesh is never rewritten;
//   * persistent: <name>.rgf beside the landscape's .rland (each tile as an N12 delta from an untouched one), and in the
//     progress saves (a GRND chunk: each tile's delta from the level's own). Play in the editor works on a copy: Stop
//     brings the field back as it was.
// Brushes run on the game thread (ground_field_brush); a worker (a wheel's contact) queues them with ground_field_stamp,
// applied at the next ground_field_update. ground_field_sample is safe from any thread between updates.
//
// A cell's two words (the CPU's pool and the GPU's buffer alike; ground_field.glsl and crop.vert read them as they are):
//   w0 = height (int16, 0.5 mm) | compaction << 16 | moisture << 24
//   w1 = soil type (bits 0-3) | crop kind (4-7) | stage (8-11) | lay (12-15, (N21)) | fertility (16-23) | furrow dir (24-31)
// (N21) The lay nibble (GF_W1_LAY): what lies on the cell, by its stage; 0 everywhere else (and in every file before v2):
//   * standing (SPROUTED, GROWING, RIPE, WEEDY): lodged plants. Bits 0-1 the level (0 standing, 1 leaning ~35 deg,
//     2 bent ~65 deg, 3 flat ~85 deg); bits 2-3 the way they fell, a quarter turn q off the furrows' direction:
//     fall angle = furrow + q * pi/2 (the usual cases, along the rows and across them, exact; each plant +-20 deg its own);
//   * HARVESTED: the straw in a windrow. Bits 0-2 the level 0-7 (the windrow's top level * GF_STRAW_CM_PER_LEVEL over the
//     stubble; its cover min(1, level / 3)); bit 3 the straw lies across the furrows (0: along them).
//   Writers (game thread, through the brushes): GF_OP_RUT (a wheel lays the standing plants it runs over, the vehicle's
//   way), GF_OP_LODGE (an implement, a storm: plugins), GF_OP_WINDROW (the combine's spreader off: the swath behind it;
//   value 1 the baler or the rake taking it). Any op that writes the stage (PLOW, HARROW, SEED, LEVEL at half or more,
//   SET_STAGE, STAGE_IF, RESET, SUBSOIL's raw -> plowed) sets the nibble to 0: harvesting a lodged field leaves no lodging,
//   mulching or plowing a windrow buries it. Not in the height: the wheels, the water and gf_surface ignore it.
//   Readers: crop.vert (and its shadow pass: the same bend), crop_shell.vert (the canopy lowered over lodged cells),
//   ground_field.glsl gf_shade (the straw's colour, its ridge as a normal, the specular closed under it), ground_field_sample.
//   Memory: none more (the stage needed 4 of its 8 bits; GF_STAGE_COUNT <= 16, asserted below).

#pragma once
#include <stdbool.h>
#include <stdint.h>

#define GF_CELL_CM 25.0f
#define GF_TILE 32u   // cells a tile's side
#define GF_FIELDS 4u  // (the landscapes: landscape.c LAND_MAX)

// A brush's operation (the Blueprint's EGroundOp, plugin_api.h RE_GROUND_*: the same numbers)
enum {
    GF_OP_PLOW = 0,   // cultivation Plowed, loose (compaction low), raised by value * 0.15 (value: the depth, cm), furrows along dir
    GF_OP_HARROW,     // a plowed cell Harrowed: finer, flatter
    GF_OP_SEED,       // a plowed or harrowed cell Seeded: rows along dir, fertility used a little
    GF_OP_COMPACT,    // compaction up by strength
    GF_OP_RUT,        // a wheel's track: down to value (cm) at least, packed to strength (0-1) at least
    GF_OP_WET,        // moisture up by strength
    GF_OP_DRY,        // moisture down by strength
    GF_OP_FERTILIZE,  // fertility up by strength
    GF_OP_LEVEL,      // the height toward 0 and the cultivation back to Raw by strength (a roller, a blade)
    GF_OP_SET_STAGE,  // the cultivation stage = value (0-7: a crop growing)
    GF_OP_SET_TYPE,   // the soil's type = value (GF_SOIL_)
    GF_OP_RESET,      // the cells as untouched
    GF_OP_DIG,        // (N3) soil taken out: down by value (cm) more, churned (a spinning wheel, a shovel); not in EGroundOp's list
    GF_OP_STAGE_IF,   // (S1) the cells at stage (value % 16) become stage (value / 16): a crop grows a step, is harvested, mulched
    GF_OP_SET_KIND,   // (S2) the crop's kind = value (0-15: the soil byte's high nibble; crop.glsl's looks, Crop Types)
    GF_OP_SUBSOIL,    // (farm: the subsoiler) loosened deep (value: the depth, cm): compaction down to loose, the surface lifted in a
                      // ridge (value * 0.15 cm at the shank's line), clods (a raw cell Plowed)
    GF_OP_LODGE,      // (N21) the standing plants laid along dir (signed: the way they fall) to level ceil(3 * strength * min(1, 2k))
                      // (k the cell's cover by the brush), never raised back; other stages untouched. value unused (0)
    GF_OP_WINDROW,    // (N21) value 0: straw laid on HARVESTED cells, a ridge across the brush: level round(7 * strength * (1 - u^2)),
                      // u = the cell center's distance off the brush's long axis / (width / 2), the higher of it and the old;
                      // the across bit from dir against the furrows (|cos| < 0.7071). value 1: taken, level - round(7 * strength
                      // * min(1, 2k)) (the baler's pickup: the cells changed are what it took)
    GF_OP_COUNT
};
// (plugin_api.h RE_GROUND_LODGE / RE_GROUND_WINDROW: the same numbers)
_Static_assert(GF_OP_SUBSOIL == 15 && GF_OP_LODGE == 16 && GF_OP_WINDROW == 17, "ground ops: plugin_api.h RE_GROUND_ numbers");
enum { GF_SOIL_LOAM = 0, GF_SOIL_CLAY, GF_SOIL_SAND, GF_SOIL_PEAT, GF_SOIL_GRAVEL, GF_SOIL_COUNT };
enum { GF_STAGE_RAW = 0, GF_STAGE_PLOWED, GF_STAGE_HARROWED, GF_STAGE_SEEDED, GF_STAGE_SPROUTED, GF_STAGE_GROWING, GF_STAGE_RIPE, GF_STAGE_HARVESTED,
       GF_STAGE_MULCHED, GF_STAGE_WEEDY, GF_STAGE_COUNT }; // ((S1) mulched: the stubble cut down; weedy: left, weeds came)
_Static_assert(GF_STAGE_COUNT <= 16, "the stage is w1's bits 8-11 (the lay nibble above it, N21)");
#define GF_FLAG_DEFORM 0x100u // (N16) GpuFrame.gf_flags: a Deformable landscape's chunks are moved by the soil (mesh.vert)
// (N21) GpuFrame.gf_flags: the lodged plants bent (crop.vert, crop_shell.vert; every preset: a few ALU); the straw drawn as
// lying stalks (crop.vert: the stubble's own plant slots, no vertex more; Medium and up). Without STRAW gf_shade still
// paints the windrow (every preset). ground_field_fill_frame sets them (ground_field_set_quality, ground_field_set_lay_draw)
#define GF_FLAG_LODGE 0x200u
#define GF_FLAG_STRAW 0x400u
// (N17) GpuFrame.gf_flags' low bits: the soil's detail (the clods and stones ground_field.glsl gf_shade draws), the preset
#define GF_DETAIL_MASK 7u
// (N21) w1's fields (C; ground_field.glsl mirrors them as gf_stage / gf_lay: every stage read masks with 15, never 255)
#define GF_W1_STAGE(w1) (((uint32_t)(w1) >> 8) & 15u)
#define GF_W1_LAY(w1) (((uint32_t)(w1) >> 12) & 15u)
#define GF_LAY_LODGE_MASK 3u      // standing: the level
#define GF_LAY_LODGE_QSHIFT 2u    // standing: the quarter turn off the furrows (2 bits)
#define GF_LAY_STRAW_MASK 7u      // HARVESTED: the windrow's level
#define GF_LAY_STRAW_ACROSS 8u    // HARVESTED: across the furrows
#define GF_STRAW_CM_PER_LEVEL 5.0f // (level 7: a 35 cm windrow)
// (N21) the .rgf's and the GRND chunk's versions (ground_field.c RGF_VERSION / GRND_VERSION take these): 2 has the lay
// nibble. 1 still opens: after each tile's delta the nibble of all its cells is set to 0 (the defaults: nothing lodged,
// no straw). An older build leaves a v2 .rgf alone (its message) and a v2 save's GRND unread: no conversion back
// (2026-11-27, chuva no solo) GRND 3: after the tiles the rain's layer (ground_field_rain_*: the block "RSOL" below); 1
// and 2 still open with the layer dry (0 everywhere: as before the rain wet the soil). The .rgf stays 2: the layer is
// play state only (the editor's file never has it)
#define GF_FILE_VERSION 2u
#define GF_SAVE_VERSION 3u
// an untouched cell's values (0-255)
#define GF_DEF_COMPACT 100u
#define GF_DEF_MOIST 60u
#define GF_DEF_FERT 128u

// An oriented rectangle: its center (cm, world xy), its direction (along its length; normalized inside), width across
// and length along (cm), strength 0-1, value (the op's: a depth in cm, a stage, a type)
typedef struct GroundBrush {
    int op;
    float at[2], dir[2];
    float width, length, strength, value;
} GroundBrush;

typedef struct GroundSample {
    float height_cm;          // the offset from the landscape's surface (below 0: sunk)
    float compaction, moisture, fertility; // 0-1
    float furrow_dir;         // radians (0: along +X)
    uint32_t type, stage;     // GF_SOIL_, GF_STAGE_ (the nearest cell's)
    uint32_t kind;            // (S2) the crop's kind (0: wheat; Crop Types' table)
    Entity landscape;
    bool touched;             // (farm: the rough soil) the nearest cell was worked (its tile on the GPU): the micro relief there
    // (N21) the nearest cell's lay nibble, read: lodge 0-1 (level / 3; 0 off a standing stage), its fall angle (radians,
    // world, 0 to 2 pi), straw 0-1 (level / 7; 0 off HARVESTED), straw_cm the windrow's height, straw_across its bit
    float lodge, lodge_dir;
    float straw, straw_cm;
    bool straw_across;
    // (2026-11-27, chuva no solo) the rain's layer at the point (0-1; 0 with it off). moisture above is then the cells'
    // own m combined with it: 1 - (1 - m) (1 - rain_moisture). With the layer off moisture is the cells' own, computed
    // the same way as before (no arithmetic on it: bit for bit)
    float rain_moisture;
} GroundSample;
// (farm: the rough soil) the micro relief at a world point (cm, on top of height_cm): clods after the plow, a harrowed
// field's crumbs, grass bumps, a packed track's smoothness, by the cell's stage, type and compaction; a lattice of 25 cm
// by an integer hash, and ((N17)) the plow's turned slices every 32 cm, bent and uneven (ground_field.glsl gf_surface:
// the same numbers, what is drawn is what the wheels feel). The smaller clods and the stones are the light's alone
float ground_field_relief_cm(float x, float y, const GroundSample* g);
// (N16) the soil's surface as it is drawn (cm over the landscape: height_cm and the micro relief), what the wheels stand on:
// on a Deformable landscape across its fine grid's triangle (as mesh.vert moves it), elsewhere at the point
float ground_field_surface_cm(float x, float y);

typedef struct GroundStats {
    uint32_t fields, tiles, tile_cap;
    uint32_t brushes, cells_changed;     // the last frame's
    uint32_t stamps, stamps_dropped;     // the queued ones applied last frame, the ones the full queue lost (ever)
    uint32_t stamps_total;               // ... applied ever
    uint32_t upload_bytes, upload_tiles, pending_tiles; // the last frame's to the GPU, the tiles still waiting
    uint64_t gpu_bytes;
    uint32_t gpu_fields;                 // the fields the frames draw (whole on the GPU)
    double brush_ms, update_ms;          // the last frame's (game thread)
    double file_ms;                      // the last .rgf read or written
    // (2026-11-27, chuva no solo) the rain's layer: on, the window's cells under a landscape, the ones this frame's slice
    // updated, the open sky's value (past the window), the window's mean and peak, the coarse map's age (frames; 0 none),
    // the slice's cost (game thread)
    bool rain_on;
    uint32_t rain_cells, rain_slice;
    float rain_open, rain_mean, rain_max;
    uint32_t rain_map_age;
    double rain_ms;
    // (N29) the edge grids: the pool tiles with one built, the ones stale now, the builds last frame (all calls), their cost
    uint32_t edge_tiles, edge_stale, edge_builds;
    double edge_ms;
} GroundStats;

void ground_field_init(const char* content_root);
void ground_field_shutdown(void);
// Every frame after landscape_update: the fields follow the landscapes (made, loaded from their .rgf, dropped), the
// queued stamps applied, the editor's changes written to the .rgf (not while playing)
void ground_field_update(World* w);
// Play: begin keeps a copy (the baseline the progress saves are deltas from), end puts it back (the editor's field again)
void ground_field_begin_play(void);
void ground_field_end_play(void);

// The state at (x, y) (world, cm): the height and the 0-1 values bilinear between the cells, the type and stage the
// nearest's. False: no landscape there (out: an untouched cell's)
bool ground_field_sample(float x, float y, GroundSample* out);
// A brush now (the game thread): the cells changed
uint32_t ground_field_brush(const GroundBrush* b);
// A brush from any thread: queued (4096 at most per frame), applied at the next update. False: the queue was full
bool ground_field_stamp(const GroundBrush* b);
// The cells (x, y) to (x + w, y + h) world cm that are at least at stage (the plugins' "how much of the field is
// plowed"): their count and the count of all of them under a landscape
uint32_t ground_field_count_stage(const float mn[2], const float mx[2], uint32_t stage, uint32_t* total);
// (S1) ... the cells at a stage from lo to hi (both in)
uint32_t ground_field_count_stages(const float mn[2], const float mx[2], uint32_t lo, uint32_t hi, uint32_t* total);
// (N16) a tile was worked in the world rectangle (landscape_fine.inc: where the fine blocks go)
bool ground_field_area_touched(const float mn[2], const float mx[2]);

// Saves: the progress save's GRND chunk (every field's tiles as deltas from the baseline; 0: nothing changed / no room)
// and back (the field as the baseline, then the deltas)
uint32_t ground_field_save_write(uint8_t* out, uint32_t cap);
bool ground_field_save_read(const uint8_t* in, uint32_t n);
// The .rgf of every field written now (the editor's Save; also done by itself a moment after a change)
void ground_field_save_files(void);
const GroundStats* ground_field_stats(void);
// (N6) the 8 m tiles with something standing (seeded to harvested, weedy) within r cm of (x, y): crops.c draws them
// (N29) edge: the tile's edge grid (crops.h "field's edge"), GF_EDGE_BYTES: byte k = j * 9 + i the distance from the tile's
// corner (min + (i, j) * 4 cells) to the nearest OUTSIDE cell's square (an untouched cell, past the landscape, or a stage
// in ground_field_set_edge_outside's mask; one ring of neighbour tiles searched), in GF_EDGE_UNIT_CM, GF_EDGE_FAR past
// GF_EDGE_MAX_CM; bytes 81-83 0. NULL: no outside cell within GF_EDGE_MAX_CM of the tile (the field's inside: most tiles),
// or its grid not built yet (a tile just made or loaded: at most GF_EDGE_BUILDS_PER_CALL a call: crops_fill asks the stalks' reach before the canopy's; a stale
// grid is kept, not NULL, until rebuilt: no frame flashes the straight cut).
//   Owner: ground_field.c, a GF_EDGE_BYTES block and a state byte (none / stale / built) per pool tile, grown and freed with
//   the pool as g_crop is (ground_field_shutdown frees them; never in the frame). Stale: the tile and its 8 neighbours,
//   only when a cell's OUTSIDE class changed (a brush's old and new stage across the mask, RESET, a tile made or freed, a
//   file or save read, end_play) and every tile on a mask change: harvesting (RIPE -> HARVESTED, default mask) builds
//   nothing. Thread: the game thread (render.c's crops_fill), between ground_field_update calls; the pointer valid until
//   the next ground_field_update, brush or crop_tiles call (crops.c copies it at once)
#define GF_EDGE_N 9u            // corners a side (every 4 cells: 1 m)
#define GF_EDGE_BYTES 84u       // 81 + 3 (a whole number of words)
#define GF_EDGE_UNIT_CM 2.0f
#define GF_EDGE_MAX_CM 300.0f   // (12 cells: within the one ring of neighbour tiles)
#define GF_EDGE_FAR 255u
#define GF_EDGE_BUILDS_PER_CALL 8u
#define GF_EDGE_OUTSIDE_DEFAULT ((1u << GF_STAGE_RAW) | (1u << GF_STAGE_PLOWED) | (1u << GF_STAGE_HARROWED))
_Static_assert((uint32_t)GF_EDGE_MAX_CM / (uint32_t)GF_EDGE_UNIT_CM < GF_EDGE_FAR, "the edge grid's distances fit a byte");
_Static_assert((uint32_t)GF_EDGE_MAX_CM < GF_TILE * (uint32_t)GF_CELL_CM, "the edge search stays within one ring of tiles");
_Static_assert(GF_EDGE_BYTES % 4u == 0 && GF_EDGE_BYTES >= GF_EDGE_N * GF_EDGE_N, "the edge grid in words");
typedef struct GroundCropTile { float min[2], cell, dist; const uint8_t* edge; } GroundCropTile;
uint32_t ground_field_crop_tiles(float x, float y, float r, GroundCropTile* out, uint32_t cap);
// (N29) the stages that are OUTSIDE a field (bit s: GF_STAGE_ s; untouched cells always); the standing ones (SEEDED..RIPE,
// WEEDY) are masked out. Every grid stale. Game thread; kept until shutdown (default GF_EDGE_OUTSIDE_DEFAULT)
void ground_field_set_edge_outside(uint32_t stage_mask);
uint32_t ground_field_edge_outside(void);
// (N29) budget (the RTX 3060 machine's CPU): the builds <= 0.03 ms a frame with nothing changing (0 builds), <= 0.15 ms on
// a frame of GF_EDGE_BUILDS_PER_CALL builds (a load, a reclassifying brush); GroundStats.edge_*
void ground_field_set_draw(bool on); // (the tests' cost measure) false: kept and updated, not drawn
// (N17) The soil's detail by the preset (0 Low .. 4 Cinematic): Low the furrows and the colour's patches alone; Medium
// the big and middle clods; High the stones and the harrow's crumbs; Epic fuller clods, uneven outlines, crumbs on all
void ground_field_set_quality(int level);
// (N21) the cells in the world rectangle lodged (level >= 1) and, into *straw, the ones with straw (level >= 1); *total the
// cells under a landscape (as ground_field_count_stages). Game thread, between updates; nothing allocated (the tests, a
// harvester's yield lost)
uint32_t ground_field_count_lay(const float mn[2], const float mx[2], uint32_t* straw, uint32_t* total);
// (N21, the tests' measure) the lay drawn or not (GF_FLAG_LODGE / GF_FLAG_STRAW off; kept and saved the same): both true by
// default (STRAW still by the preset); REALENGINE_TEST_NO_LAY=1 calls it with false, false at init (the tests must fail)
void ground_field_set_lay_draw(bool lodge, bool straw);
// (N21) budget (RTX 3060, 1440p): CPU, the brushes +0.02 ms at most with 4 wheels in a crop and a combine; GPU, lodging
// +0.03 ms at most in farm_crops (its 1.5 ms kept), the straw's stalks <= 0.10 ms over the stubble alone (High, a harvested
// field filling the view), gf_shade's straw <= 0.03 ms and outside the plowed path (farm_clods' 0.18 kept); no byte more to
// the GPU than the tiles the same brushes already dirty (the existing staging: no malloc in the frame, no new buffer)

// (2026-11-27, chuva no solo) Rain on the soil: the rain soaks the ground the wheels read (vehicle_sim.inc soil_contact
// reads GroundSample.moisture: wetter, softer, the tyre sinks and slips more), under a roof not, where water stands more,
// and it dries by the soil's type, the sun and the heat. NOT in the cells' moisture byte (a storm over a 4 km landscape
// would make every tile: GB): a layer of its own, beside the tiles, combined in ground_field_sample.
//   * Memory (static in ground_field.c, nothing allocated, never freed): a window of GF_RAIN_N x GF_RAIN_N cells of
//     GF_RAIN_CELL_CM world-aligned around the camera, toroidal (storage index (cx mod N, cy mod N)), float moisture 0-1
//     (64 KB) and a uint8 each (the soil type cached + under-a-landscape bit: 16 KB); its corner snapped to the 8 m tiles
//     (it scrolls a tile at a time: the cells that come in take the open value). Past the window (a vehicle far from the
//     camera): one value per world, the open sky's (open 1, no standing water, loam), GroundStats.rain_open.
//   * Each cell: inputs held over its dt, the exact solution (frame-rate independent):
//       a = open x clamp(I / 20, 0, 5) / soil_wet_time + min(water_cm / 0.5, 1) / soil_puddle_time   (I: mm/h; 0 snowing
//           or below 0.05)
//       b = soil_dry[type] x sun / soil_dry_time, sun = (0.4 + 0.6 x open x max(0, sin(sun_elevation))) x clamp(1 + (T -
//           15) / 25, 0.3, 2) (calendar.h: sun_elevation, temperature; no calendar running: 1)
//       m_eq = a / (a + b); m = m_eq + (m - m_eq) exp(-(a + b) dt); dt == 0: the cell untouched (no arithmetic: a pause
//       changes no bit)
//     open, water_cm from water_ground_map's cell at u = (x + slant[0] z, y + slant[1] z), z = landscape_height + the
//     cells' height; no map / outside it: open 1, water 0. I = the map's intensity (else water_rain_intensity()).
//   * Budget: GF_RAIN_SLICE cells a frame round-robin (a sweep: N^2 / SLICE = 16 frames); each slice keeps the game time
//     since it was last done (its dt). CPU <= 0.05 ms a frame (RTX 3060 machine's CPU, rain_ms); GPU pass 16 <= 0.01 ms;
//     the readback 64 KB a slot, never waited (water.h). No byte more to the GPU: the wet look is water.glsl's own.
//   * Off (the sample bit for bit as before): no Rain actor with soil_wetting 1 in the world AND the layer all 0 (a Rain
//     removed mid play: it dries on with the last rates, then off); in the editor outside Play; REALENGINE_NO_RAIN_SOIL=1
//     (the tests must fail with it).
//   * Rates the developer sets: CRain.soil_wetting / soil_wet_time / soil_puddle_time / soil_dry_time (Details, Blueprint
//     Set Rain Property, scripts); the soils' drying factors: ground_field_set_soil_dry (C, plugin_api.h ground_soil_dry).
//   * Thread: the layer is the game thread's. ground_field_rain_update writes it between frames' physics (never while a
//     job samples); ground_field_sample reads it from any thread between updates (the rule the tiles keep).
//   * Saves: GRND v3 appends RSOL (the window's corner, the open value, the moisture as uint16, the slices' dt); Play
//     begin and end: the layer 0 and off until a Rain wets it.
#define GF_RAIN_N 128u
#define GF_RAIN_CELL_CM 100.0f // (4 cells of 25 cm: what a tyre's contact spans)
#define GF_RAIN_SLICE 1024u
_Static_assert((GF_RAIN_N * GF_RAIN_N) % GF_RAIN_SLICE == 0, "the rain's slices cover the window exactly");
_Static_assert((GF_TILE * (uint32_t)GF_CELL_CM) % (uint32_t)GF_RAIN_CELL_CM == 0, "the rain's window scrolls by whole tiles");
// Every frame after ground_field_update and water_fill_frame (main.c, game_main.c; game thread): dt is the game's seconds
// the vehicles get (0 paused: game_paused, a breakpoint, a paused replay; x the time dilation). Allocates nothing
void ground_field_rain_update(World* w, float dt);
// The calendar's sleep (calendar_skip's caller; the tests' "an hour later"): every cell and the open value dried
// seconds of game time at once with the rates now (a = 0: no rain while asleep)
void ground_field_rain_skip(float seconds);
// A soil's drying factor (GF_SOIL_; x on b): loam 1, clay 0.5, sand 2.5, peat 0.4, gravel 3 by default; 0.05..10. False:
// no such soil. Game thread; kept until shutdown (not in the saves: the plugin sets it again at its start)
bool ground_field_set_soil_dry(uint32_t soil, float factor);
// The layer at (x, y) world cm (0-1; 0 off or no landscape there): the tests' and Get Ground Wetness's
float ground_field_rain_moisture(float x, float y);

// The renderer's (render.c): the device buffer made / kept, the changed parts copied (before the frame's barrier), the
// frame's fields (GpuFrame.gf_*)
struct VkCtx;
struct GpuFrame;
bool ground_field_gpu_init(struct VkCtx* vk);
void ground_field_gpu_shutdown(struct VkCtx* vk);
void ground_field_gpu_upload(void* cmd, uint32_t slot);
void ground_field_fill_frame(struct GpuFrame* fr);
// (2026-11-26) the mesh slots a field covers (a bit each, *nwords words): the renderer draws them with RE_EXT, where
// mesh.frag's gf_shade is (the plain variants keep their registers)
const uint32_t* ground_field_mesh_bits(uint32_t* nwords);

// (C1 / N11, net_coop.h) The co-op's view of the cells: a tile in GF_NET_BANDS bands of GF_NET_BAND_ROWS rows (a band's
// raw cells fit one network message). A band id is the server's own (pool slot * GF_NET_BANDS + band): stable while the
// tile lives; the wire carries (field, tx, ty, band) instead, the same on every machine with the same level.
//   Owner: ground_field.c. A dirty byte per pool tile (a bit per band) beside the pool, grown and freed with it (never in
//   the frame once ground_field_net_reserve ran). Set by every write of a cell (brush, stamp, RESET, a save read, end_play),
//   never by ground_field_net_apply. Thread: the game thread, between ground_field_update calls (as the brushes)
#define GF_NET_BAND_ROWS 4u
#define GF_NET_BANDS (GF_TILE / GF_NET_BAND_ROWS)               // 8
#define GF_NET_BAND_BYTES (GF_NET_BAND_ROWS * GF_TILE * 8u)     // 1024: a band's cells, raw
_Static_assert(GF_TILE % GF_NET_BAND_ROWS == 0 && GF_NET_BANDS <= 8u, "a tile's bands in one dirty byte");
// Pool room for tiles more (the client's applies and the server's brushes then never grow it in the frame); false: no room
bool ground_field_net_reserve(uint32_t tiles);
// The bands changed since the last call (their ids into out up to cap; the rest stay dirty for the next): cleared as taken
uint32_t ground_field_net_take_dirty(uint32_t* out, uint32_t cap);
// Every band that differs from the baseline now (a late joiner's backlog): *cursor from 0, called until it returns 0
uint32_t ground_field_net_list_changed(uint32_t* cursor, uint32_t* out, uint32_t cap);
// A band's record (net_coop.h NCOOP_BAND_HEAD layout: field, tx, ty, band, mode, cells XOR the baseline's band zero-run
// coded, or raw when that is not shorter): its bytes into out (cap >= NCOOP_BAND_MAX); 0: no such band now
uint32_t ground_field_net_write(uint32_t band_id, uint8_t* out, uint32_t cap);
// A client: a band record applied (its tile made from the baseline's when missing; the GPU's copy and the edge grids marked
// as a brush would; no net dirty bit). False: malformed, no such field, or the pool full past the reserve (counted)
bool ground_field_net_apply(const uint8_t* in, uint32_t n);
// A client: refuse its own writes (brushes and stamps dropped, counted: NetCoopStats.client_writes_dropped) while on;
// net_coop_begin sets it on a client with NCOOP_GROUND on, net_coop_end off. The applies still write
void ground_field_net_client(bool on);
uint32_t ground_field_net_dropped(void);
// A client joining: every field back to the baseline (the Play's copy of the level's own) before the server's bands
void ground_field_net_reset(void);
// The fields' layout (landscapes' order, their sizes and names, the baseline's tiles' CRC): equal on both sides or the
// join is refused
uint32_t ground_field_net_layout_hash(void);
