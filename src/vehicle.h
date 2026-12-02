// Vehicles (notas-dev/veiculos.md): Unreal's Chaos Vehicles, wider: cars, motorcycles, trucks, tanks, boats, trains,
// airplanes and helicopters from one model. A Vehicle asset (.rvehicle) is a chassis (mass, center of mass, box, drag)
// and a list of parts; each part is physics (a wheel with its spring and damper, an engine, a gearbox, a wing...) and
// may move a component of the actor by name (the wheel's mesh spins, steers and rides its suspension; a door swings on
// its hinge; a piston stretches between two parts; a propeller turns).
//   - The simulation is the vehicle's own (SI units inside, fixed substeps): a rigid chassis; raycast suspension with
//     springs, dampers and anti-roll bars; tires by a magic formula with a friction ellipse; engine torque curve, clutch,
//     automatic / manual gearbox, open / locked / limited-slip differentials; skid steering (tanks); lean assist
//     (motorcycles); buoyancy on Water Bodies, propellers and rudders (boats); wings with lift, stall and control
//     surfaces (airplanes); rotors with collective, cyclic and a stability assist (helicopters); rails (trains, their
//     cars coupled). The chassis collides with the level's boxes and landscapes.
//   - Inputs: the player (W/S throttle and brake, A/D steer, Space handbrake, Shift/Ctrl up/down for aircraft, Q/E yaw,
//     F a door) when possessed, or Blueprint nodes (Set Throttle Input...).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

#define VEH_NAME 32
#define VEH_MAX_PARTS 48
#define VEH_MAX_GEARS 8
#define VEH_PARAMS 10

typedef enum VehKind { VK_CAR = 0, VK_MOTORCYCLE, VK_TRUCK, VK_TANK, VK_BOAT, VK_TRAIN, VK_AIRPLANE, VK_HELICOPTER, VK_KIND_COUNT } VehKind;
extern const char* const g_veh_kind_names[VK_KIND_COUNT];

typedef enum VehPartKind {
    VP_WHEEL = 0, VP_ENGINE, VP_GEARBOX, VP_DIFFERENTIAL, VP_HINGE, VP_SLIDER, VP_PISTON, VP_GEAR, VP_PROPELLER, VP_WING,
    VP_ROTOR, VP_FLOAT, VP_BOGIE,
    VP_HITCH, VP_TOOL, // (N4) where it tows / is towed; a tool working the ground (a plow's bottoms, a harrow's tines)
    VP_BIN,            // (N10) a box of bulk cargo (a trailer's, a grain tank): its material's height, its mass on the vehicle
    VP_KIND_COUNT
} VehPartKind;
enum { VH_BALL = 0, VH_FIFTH_WHEEL, VH_THREE_POINT, VH_DRAWBAR }; // (N4) a Hitch's Type (its p[0]): the towed one's decides the joint
enum { VTOOL_MOLDBOARD = 0, VTOOL_CHISEL, VTOOL_DISK_HARROW, VTOOL_SEEDER, VTOOL_SPRAYER, VTOOL_SUBSOILER }; // (N4) a Tool's Kind (its p[0]; (farm) the subsoiler's shanks: 35-60 cm)

// What drives a part (a wing's control surface, a door, a slider, a piston)
typedef enum VehInput {
    VI_NONE = 0, VI_THROTTLE, VI_STEER, VI_BRAKE, VI_HANDBRAKE, VI_PITCH, VI_ROLL, VI_YAW, VI_COLLECTIVE, VI_ACTION1, VI_ACTION2,
    VI_ACTION3, VI_ACTION4, VI_COUNT
} VehInput;
extern const char* const g_veh_input_names[VI_COUNT];

typedef struct VehPartInfo {
    const char* name;
    const char* tip;
    int nparams;
    const char* params[VEH_PARAMS];
    float def[VEH_PARAMS], lo[VEH_PARAMS], hi[VEH_PARAMS];
} VehPartInfo;
const VehPartInfo* veh_part_info(int kind);

typedef struct VehPart {
    uint8_t kind, input, mirror, pad;  // mirror: a control surface on the left (-y) deflects the other way (ailerons)
    char name[VEH_NAME];               // its name (Blueprint: Open Part "Door_L")
    char attach[VEH_NAME];             // the actor's component it moves (by name; empty: none)
    char link[VEH_NAME];               // a piston: the part it reaches; a gear: the part it turns with ("Engine", "Steer")
    float pos[3];                      // in the vehicle (cm, from the actor)
    float axis[3];                     // hinge / slider / gear / propeller / rotor: its axis; wing: its normal (up)
    float p[VEH_PARAMS];               // its numbers (veh_part_info(kind)->params)
    // its own model (2026-11-08, a vehicle from the user's meshes): a Static Mesh (render.h id; 0: the basic shape
    // the kind draws, or none on a body mesh), its material (0: the mesh's own), its turn and scale as imported
    uint32_t mesh, material;
    float mloc[3], mrot[3], mscale[3]; // (mloc: where its model sits, cm from the actor; a wheel's hangs from pos)
} VehPart;

typedef struct VehicleAsset {
    char name[VEH_NAME], path[512];
    uint32_t hash, version;
    uint8_t kind;
    float mass;                        // kg
    float com[3];                      // the center of mass (cm, from the actor)
    float extent[3];                   // the chassis' half size (cm): its collision box
    float drag;                        // Cd x A (m2)
    float downforce;                   // N per (m/s)^2
    float gears[VEH_MAX_GEARS];        // forward ratios (1st ...)
    uint32_t ngears;
    float reverse;                     // the reverse ratio
    float cam_distance, cam_height;    // the chase camera (cm)
    float max_speed;                   // km/h (the limiter; 0: none)
    VehPart parts[VEH_MAX_PARTS];
    uint32_t nparts;
    // the body's model (0: the boxes of the kind): a Static Mesh at body_loc (cm from the actor), turned and scaled
    uint32_t body_mesh, body_material;
    float body_loc[3], body_rot[3], body_scale[3];
    bool dirty;
} VehicleAsset;

typedef enum VehTemplate {
    VT_CAR = 0, VT_SPORTS, VT_TRUCK, VT_MOTORCYCLE, VT_TANK, VT_BOAT, VT_LOCOMOTIVE, VT_WAGON, VT_AIRPLANE, VT_HELICOPTER, VT_COUNT
} VehTemplate;
extern const char* const g_veh_template_names[VT_COUNT];

void vehicle_set_root(const char* content_root);
VehicleAsset* veh_load(const char* vpath);
VehicleAsset* veh_find(uint32_t hash);
bool veh_save(VehicleAsset* a);
uint32_t veh_count(void);
VehicleAsset* veh_at(uint32_t i);
void veh_template(VehicleAsset* a, int tmpl);                       // a template's chassis and parts
uint32_t veh_create(const char* folder_vpath, const char* name, int tmpl); // a new asset from a template (its hash, 0: failed)
VehicleAsset* veh_temp(const char* name, int tmpl);                 // in memory only (the tests' scenes)
// (N4) a part added with its kind's defaults (attach: the component it moves / shows, NULL none; the plugins' and tests' rigs)
VehPart* veh_add_part(VehicleAsset* a, int kind, const char* name, const char* attach, float x, float y, float z);

// The actor of a vehicle: CVehicle and its components made from the asset's parts (basic shapes: a body box, wheels,
// doors, wings, rotors...) at a place. Its entity
Entity vehicle_spawn(World* w, uint32_t asset, const float loc[3], float yaw, const char* name);
// A vehicle from the user's own meshes (Actor > Make Vehicle from Selected): the selected Static Mesh actors become one
// vehicle of a kind (VehTemplate). The biggest is the body; the wheels are found by their names (wheel, tire, roda,
// pneu, rueda...) or, failing that, by their shape (round, low, at the corners), measured (radius, width, place) and
// given the template's suspension and tire; doors (door, porta, puerta) swing on their front edge; the rest ride on
// the body. No wheel meshes on a wheeled kind: the wheels are placed under the body's corners (invisible: the body
// carries their look). front: the model's forward axis (0 +X, 1 -X, 2 +Y, 3 -Y; -1: the longest side). The asset is
// saved in folder_vpath; the selected actors are destroyed and the vehicle's actor returned (ENTITY_NONE: failed, err)
Entity vehicle_from_actors(World* w, const Entity* sel, uint32_t n, int tmpl, int front, const char* folder_vpath, char* err, size_t err_cap);
// The asset's wheels refitted to its body mesh's bounds (the editor's Fit to Body Mesh)
void veh_fit_to_body(VehicleAsset* a);
float veh_rest_height(const VehicleAsset* a); // cm above the ground its actor stands at (its wheels down, or its box)
// A Water Body actor (a plane of size x size cm at z) and a Rail actor (a loop through points)
Entity water_spawn(World* w, const float center[3], float size_x, float size_y);
Entity rail_spawn(World* w, const float (*points)[3], uint32_t n, bool closed, const char* name);

// --- Play ---
void vehicle_begin_play(World* w);
void vehicle_end_play(World* w);
// Each frame while playing (after the Blueprints and the physics): the vehicles simulate, their components follow
void vehicle_update(World* w, float dt);
// The editor (not playing): the rails' components rebuilt when their points changed
void vehicle_editor_update(World* w);
void vehicle_rebase(World* w, const float d[3]); // (procgen.c: the origin moved by d cm)

// Inputs (Blueprint nodes, the tests); the player's override them while it drives
typedef struct VehControls { float throttle, brake, steer, handbrake, pitch, roll, yaw, collective; } VehControls;
void vehicle_set_controls(World* w, Entity v, const VehControls* c);
void vehicle_set_control(World* w, Entity v, int input, float value); // one input (VehInput)
void vehicle_shift(World* w, Entity v, int gear);                     // a gear (-1 reverse, 0 neutral, 1..), automatic off
void vehicle_set_engine(World* w, Entity v, bool on);
void vehicle_part_target(World* w, Entity v, const char* part, float t); // a hinge / slider / piston: 0 closed .. 1 open
void vehicle_part_toggle(World* w, Entity v, const char* part);
float vehicle_part_value(World* w, Entity v, const char* part);       // where it is now (0..1)
bool vehicle_enter(World* w, Entity v);                               // the player drives it (its pawn kept to come back)
bool vehicle_exit(World* w);                                          // back to the pawn, next to the vehicle
// Its state: speed (km/h, signed forward), engine rpm, gear, wheels on the ground, in water, altitude above the ground
typedef struct VehInfo {
    float speed_kmh, rpm, altitude_m, submerged;
    int gear;
    uint32_t wheels_down, wheels;
    bool engine_on, upright;
    float pos[3];               // cm
    float rail_s;               // a train: meters along its rail
    float pitch_deg, roll_deg, yaw_deg; // its attitude (nose up, right wing down, heading)
    float throttle;             // 0..1: the throttle now (the player's or the Blueprint's; the engine's load: B8's sound)
    float damage, engine_damage, toe_deg[2]; // (Q27.4) 0..1 the whole; the engine's power lost; the front wheels' toe (deg)
    uint32_t hits;
    // (N3) on a landscape's soil: its wheels there, their mean sinkage (cm below the untouched surface: ruts too), the drive wheels' mean slip (0..1), the
    // soil's rolling resistance on it now (N)
    uint32_t wheels_on_soil;
    float sink_cm, drive_slip, soil_resistance_n;
    // (N4) hitched: the vehicle it is towed by (0: free); its three-point's lift now (0 down .. 1 up, as the tower); the
    // hitch's force (N); its tools' draft (N) and deepest depth (cm); the PTO on (a tower) and the power it takes (kW)
    uint32_t towed_by;
    float hitch_lift, hitch_force_n, draft_n, tool_depth_cm, pto_kw;
    float hitch_gap_cm; // (N4) towed: how far its hitch is from the tower's now (the joint's error)
    bool pto_on;
    float cargo_kg;     // (N10) its bin's cargo (kg)
    float engine_kw, power_scale; // (N5, S10) the engine's power now (kW, the PTO's too); its scale (1 full, a derate, 0 no fuel)
    uint32_t parts_off, parts_broken; // (N5) how many of its parts are taken off, broken
    float accel_z;      // (farm: the rough soil) the chassis' vertical acceleration this frame (m/s2: the cab's shaking)
} VehInfo;
bool vehicle_info(World* w, Entity v, VehInfo* out);

// (N10) Bulk cargo in a Bin part (vehicle_bin.inc): the materials (their density, angle of repose, color); a bin's
// material over a 12 x 6 grid of its floor. Add pours kg at a world point over it (another material in it, or full:
// less; the kg it took); unload opens its outlet (the bin's Outlet, at Rate kg/s, or rate): into the bin under it
// (another vehicle's) or onto the ground (a heap). The heaps on the ground, the frame's numbers
enum { CARGO_GRAIN = 0, CARGO_SILAGE, CARGO_MANURE, CARGO_SOIL, CARGO_GRAVEL, CARGO_COUNT };
#define BIN_NX 12
#define BIN_NY 6
typedef struct VehBinInfo {
    float kg, capacity_kg, fill;   // its cargo, what it holds, kg / capacity
    int type;                      // CARGO_ (-1: empty)
    float level_cm, peak_cm;       // the mean height over its floor, the highest cell
    bool unloading;
    float flow_kgs, spilled_kg;    // out now; spilled over its walls (ever)
    float com[3];                  // the cargo's center (cm, in the vehicle)
} VehBinInfo;
typedef struct VehHeap { Entity e; int type; float kg, pos[3], radius_cm, height_cm; } VehHeap;
typedef struct VehBinStats { uint32_t bins; float cargo_kg, heap_kg, moved_kg; double ms; } VehBinStats;
const char* cargo_name(int type);
float vehicle_bin_add(World* w, Entity v, int type, float kg, const float at[3]);
bool vehicle_bin_info(World* w, Entity v, VehBinInfo* out);
bool vehicle_bin_unload(World* w, Entity v, bool open, float rate_kgs);
void vehicle_bin_empty(World* w, Entity v);
uint32_t vehicle_heaps(VehHeap* out, uint32_t cap);
const VehBinStats* vehicle_bin_stats(void);
// (N5) The parts' life (vehicle_parts.inc; notas-dev/veiculos.md "Peças com vida"), while playing: each part's health (1
// new .. 0 broken: a wheel flat, an engine stalled, a gearbox no drive, a tool off the ground) and its use (counted by
// the simulation; what wears it is the plugins'). Detach: taken off, it becomes a loose actor with physics (its look,
// its mass) that falls where it was; Spare: a new loose one of that part at a place (a shop's); Attach: piece (the
// loose one, a spare, or ENTITY_NONE) back in its place at health, its use from 0. The part's index by its name (-1)
typedef struct VehPartState {
    int kind;
    const char* name;
    float health;
    bool off, broken;
    float use_m, use_kj, use_h, load; // rolled or dragged (m), work (kJ), hours running; its load now (1: nominal)
    Entity loose;                     // taken off: the actor it became (ENTITY_NONE: on, or that one gone)
    float pos[3];                     // where it sits on the vehicle now (world cm)
    float mass;                       // kg (the loose actor's)
    Entity comp;                      // the actor's component it moves / shows (ENTITY_NONE: none)
} VehPartState;
int vehicle_part_index(World* w, Entity v, const char* part);
uint32_t vehicle_part_count(World* w, Entity v);
bool vehicle_part_state(World* w, Entity v, int part, VehPartState* out);
void vehicle_part_set_health(World* w, Entity v, int part, float health);
void vehicle_part_reset_use(World* w, Entity v, int part);
Entity vehicle_part_detach(World* w, Entity v, int part);
Entity vehicle_part_spare(World* w, Entity v, int part, const float at[3]);
bool vehicle_part_attach(World* w, Entity v, int part, Entity piece, float health);
void vehicle_set_power_scale(World* w, Entity v, float scale); // (S10) the engine's power: 1 full, below a derate, 0 stalls
void vehicle_hold(World* w, Entity v, bool on, float rise_cm);  // (S11) on a lift: still, rise cm up, its wheels free
bool vehicle_held(World* w, Entity v, float* rise_cm);
void vehicle_set_cab_view(World* w, Entity v, bool on, const float seat[3]); // (S18) the driver's eye at seat (cm, in it)
bool vehicle_cab_ray(World* w, float o[3], float d[3], bool* down); // the player in a cab view: its look's ray, the left button
Entity vehicle_add_component(World* w, Entity v, const char* name, int shape, const float loc[3], const float rot[3], const float scale[3]); // (S18) a dashboard's Plane
// (lote 4 fazenda) S31's options: tires (grip, width: wider sinks less), ballast (kg); paint (its components but the
// wheels); S12/S13: a bin's cargo taken out (kg it took), a heap's on the ground (within radius cm; type -1 any)
void vehicle_tires(World* w, Entity v, float grip, float width);
void vehicle_ballast(World* w, Entity v, float kg);
bool vehicle_paint(World* w, Entity v, const float rgb[3]);
float vehicle_bin_take(World* w, Entity v, float kg);
float vehicle_heap_take(World* w, float x, float y, float radius, int type, float kg);
// (lote 5 fazenda) a plugin's controls over the driver's (S26's autopilot); a force from outside this frame (S30's winch)
void vehicle_override(World* w, Entity v, bool on, float steer, float throttle);
bool vehicle_add_force(World* w, Entity v, const float force_n[3], const float at[3]);
// (N14, S19) the clutch (0 engaged .. 1 pressed; below 0: the automatic slip), the manual gearbox, the drivetrain's state
// into out ([0] manual, [1] clutch, [2] stalled, [3] idle rpm, [4] max rpm, [5] gears, [6] engine on, [7] km/h)
void vehicle_set_clutch(World* w, Entity v, float pedal);
void vehicle_set_manual(World* w, Entity v, bool on);
bool vehicle_drivetrain(World* w, Entity v, float out[8]);
// (N4) Hitches (notas-dev/veiculos.md "Engates"): towed's Hitch joined to tower's (the towed one's Type decides: a ball,
// a fifth wheel, a three-point, a drawbar); snap: the towed one moved there first. False: either has no Hitch, or it
// would tow itself. Uncouple frees it. A three-point's lift (0 lowered .. 1 raised, at its Lift Speed); the PTO on or off
bool vehicle_couple(World* w, Entity towed, Entity tower, bool snap);
void vehicle_uncouple(World* w, Entity towed);
void vehicle_set_hitch_lift(World* w, Entity tower, float lift);
void vehicle_set_pto(World* w, Entity tower, bool on);
// (S3, S6) for the farm plugins: an implement's tools' Ground Op overridden (-2: back to the asset's; -1: none: they
// only pull); a vehicle's Hitch point now (world cm; false: none); the vehicles in play (ids into out up to cap: their count)
void vehicle_set_tool_op(World* w, Entity v, int op);
bool vehicle_hitch_point(World* w, Entity v, float out[3]);
uint32_t vehicle_list(Entity* out, uint32_t cap);
// (C1 / N11, net_coop.h NCOOP_VEHICLE) A vehicle's own state for the co-op, quantized as the wire carries it (both sides
// compare these exact bytes). Owner: the caller's (a value; net_coop.c keeps the last captured one per vehicle in the
// tables net_coop_begin reserved). Thread: the game thread, after vehicle_update (write) / before it (apply)
#define VEH_NET_OFF 1u     // VehNetState.part_flags: taken off
#define VEH_NET_BROKEN 2u  //                         broken
typedef struct VehNetState {
    uint8_t engine_on, pto_on, manual, nparts;
    int8_t gear, steer;           // steer -127..127
    uint8_t throttle, brake;      // 0..255
    uint16_t rpm;                 // engine rpm / 4
    uint8_t hitch_lift, driver;   // lift 0..255; driver: the player index + 1 (0: nobody)
    uint32_t towed_by;            // the tower's net key (online_net_key; 0 free)
    uint8_t part_value[VEH_MAX_PARTS];  // hinge / slider / piston 0..1, a wheel's suspension compression 0..1 (x 255)
    uint8_t part_health[VEH_MAX_PARTS]; // x 255
    uint8_t part_flags[VEH_MAX_PARTS];  // VEH_NET_*
} VehNetState;
_Static_assert(sizeof(VehNetState) == 16u + 3u * VEH_MAX_PARTS, "VehNetState: no padding (hashed and compared as bytes)");
// The server: v's state now (false: not a vehicle in play)
bool vehicle_net_write(World* w, Entity v, VehNetState* out);
// A client: v's state set on its proxy (parts moved to their values, wheels spun by the replicated velocity and steered,
// the hitch drawn joined, the engine's sound). Part off / on is NCOOP_LOOSE's (vehicle_part_detach / attach), not this
void vehicle_net_apply(World* w, Entity v, const VehNetState* s);
// A client: v not simulated (no forces, no contacts, no soil stamps, no hitch joint): its transform from the replication.
// net_coop_begin sets every vehicle a proxy on a client with NCOOP_VEHICLE on; net_coop_end back to simulating
void vehicle_set_proxy(World* w, Entity v, bool on);
// A client: what the player does to a vehicle goes to the server instead (enter, exit, the driver's controls each frame,
// Open Part, couple / lift / PTO). fn returns true when it took the call (the local action skipped). NULL: local (default).
// what: NCOOP_REQ_* (net_coop.h); args its bytes. Kept until changed; game thread
typedef bool (*VehRemoteFn)(World* w, int what, const void* args, int len);
void vehicle_set_remote(VehRemoteFn fn);

// The chase camera of a driven vehicle (bp_player_camera)
bool vehicle_camera(World* w, Entity v, float pos[3], float* yaw, float* pitch);
// The water's surface at x, y (cm): its height; false: no Water Body there
bool water_height(World* w, float x, float y, float* z);
// (B12f) The water at a point (cm): its surface, current (cm/s), density, depth; false: none. water_gather once a frame
void water_gather(World* w);
bool water_query(World* w, const float p[3], float* level, float cur[2], float* rho, float* depth);

typedef struct VehStats { uint32_t vehicles, wheels, contacts; double ms; uint32_t crashes; } VehStats; // (crashes: Q27.4, this frame's)
const VehStats* vehicle_stats(void);
int vehicle_mesh_selftest(const char* content_root); // a vehicle made from meshes (the editor: --vehicle-mesh-test), 0 = ok
int vehicle_selftest(void); // the tire, the engine and the gearbox, buoyancy, a wing's lift; 0 = ok
