// Conveyors (C4, 2026-12-02; notas-dev/plugins-genero.md "C4 Conveyors"): a genre plugin on the API v2 (plugin_api.h,
// version 2 with the C4 entries: surface_motion, surface_riders, surface_hold, actor_velocity, actor_simulate,
// actor_class, component_tip; NULL on an older engine: the plugin logs it and registers nothing).
// The contract of Conveyors.c (one DLL, re_v2_plugin in the CMake, off by default, category Gameplay, its own icon).
//
// Modular: four components the developer puts on HIS actors (his meshes, his Physical Materials for the belt's grip) and
// combines as he likes; nothing ready-made but the examples in Content/ (Notes.txt, a sample level's pieces):
//   Conveyor Belt     on a still Static Mesh actor (not Simulate Physics): a piece. Straight (Direction along it), ramp
//                     (the actor pitched, or a Direction with z for a ramp mesh), turn (Turn Radius != 0: it spins around
//                     its center). Pieces put end to end make a line: what is carried crosses from one to the next through
//                     the physics alone (no links between pieces); two pieces ending on a third: a junction.
//   Conveyor Spline   on a Spline actor: a belt along the curve, as chords of Segment cm (spawned still at Play's start:
//                     Mesh or a box, rails if Rail Height > 0), each a surface along its tangent (curves and slopes).
//   Conveyor Filter   on any actor (a gate, a scanner, an empty): a box Zone around it; an item in it on any belt is
//                     accepted or refused (Accept / Reject tokens); a refused one stops (a stopper: the belt slides under
//                     it, the next ones queue behind), is pushed aside (Divert: onto Divert Onto) or goes on (Pass: only the
//                     event; with Accept "*" a filter is a sensor).
//   Conveyor Machine  on the developer's machine actor: an Intake box takes accepted items (from a belt or falling in a
//                     hopper; held inside, physics off), after Process Seconds puts them out at Outlet onto Output Belt
//                     at its speed (the same item, a new one of Output Mesh, or none with "-": a sink). Capacity 0 and an
//                     Output Mesh: a spawner every Process Seconds. Process Seconds < 0: the Blueprint decides (Release).
//   Conveyor Item     (optional) on an item: its Kind for the filters (else its tags, its class, its name).
// How things are carried: physics.h "Moving surfaces". Every piece's collider gets a surface velocity (lin along it, or
// ang around a turn's center); the items (Simulate Physics) ride by friction: never set, never teleported (only inside a
// machine, physics off). They fall off the end and the edges (no rails), are pushed off by players and other bodies,
// slide back down a ramp steeper than their friction, topple.
//
// Thread: everything in the plugin runs on the game thread (its tick, its nodes, its save callbacks, its co-op
// callbacks), before the frame's physics_update: the riders it reads are the last step's (one frame late, by design).
// No job system: the tick is O(pieces + riders + filters x riders in their zone) over fixed arrays (budget below).
// Memory: every table is a static array of Conveyors.c (BSS, sized by the CONV_*_MAX below), zeroed when Play starts
// (the tick's playing edge false -> true) and when it ends; nothing allocated in a frame, nothing to free at
// re_plugin_shutdown. Actors the plugin spawns (spline segments, rails, machine outputs) are destroyed by it with
// actor_destroy when Play ends (actor_valid checked first: the editor's snapshot may have removed them already).
// Past a cap: that piece / item / machine is ignored and ConvStats.dropped counts it (the tests assert 0).
//
// Co-op (net_coop.h, plugin_api.h net_role / net_state_add): the server simulates everything (surfaces, filters, holds,
// pushes, machines, events). The items are Simulate Physics actors: online.c replicates their transforms (M_SNAP) and a
// client draws them interpolated; it does not simulate them. A client: no filter, no machine, no fall, no event of its
// own; it applies the belts' On / Speed it receives (providers below) to its own surfaces (its spline segments are its own,
// made the same at its Play's start) and shows the machines' state (Get Conveyor Machine). Limits of v1 (documented in the
// article): an item held inside a machine is where the server put it (physics off, at the Intake: the machine's mesh
// hides it; Hide Inside is local to the server); a machine's Output Mesh spawn and a spawner are not replicated (spawned
// actors are the server's only): in co-op the developer uses machines that pass the same item.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define CONV_PLUGIN "Conveyors"
#define CONV_CATEGORY "Conveyors"   // nodes and events: "Plugins|Conveyors"; components: Details > Add > Conveyors

// --- Caps (static tables of Conveyors.c) ---
#define CONV_MAX_PIECES 1024u        // Conveyor Belt actors + spline segments
#define CONV_MAX_SPLINES 64u
#define CONV_MAX_SPLINE_SEGS 256u    // per Conveyor Spline (longer: Segment grows to fit, logged)
#define CONV_MAX_RAILS 2048u         // spawned rail boxes (2 per straight piece or segment with Rail Height > 0)
#define CONV_MAX_ITEMS 4096u         // tracked bodies (riding now, recently off, held, diverted, inside a machine)
#define CONV_ITEM_HASH 8192u         // open addressing on the actor id (power of two, >= 2 x CONV_MAX_ITEMS)
#define CONV_MAX_FILTERS 256u
#define CONV_MAX_MACHINES 256u
#define CONV_MACHINE_HELD_MAX 8u     // a machine's Capacity is clamped to it
#define CONV_RIDERS_PER_PIECE 128u   // riders read per piece per frame (more: counted in ConvStats.dropped)
_Static_assert((CONV_ITEM_HASH & (CONV_ITEM_HASH - 1u)) == 0u && CONV_ITEM_HASH >= 2u * CONV_MAX_ITEMS, "item hash: pow2, half full");

// --- Tuning (constants of v1; a field later if a developer asks) ---
#define CONV_FALL_GRACE_S 0.35f      // off every belt and outside every Intake this long: On Conveyor Item Fell
#define CONV_PUSH_ACCEL 2500.0f      // cm/s2: a Divert's push (velocity change per frame capped at this x dt)
#define CONV_DIVERT_TIMEOUT_S 3.0f   // a push that never reached Divert Onto gives up (the item goes on as Pass)
#define CONV_OUTLET_CLEAR_CM 30.0f   // a machine waits to put out while its last output is still this close to Outlet
#define CONV_SEG_OVERLAP_CM 2.0f     // spline segments overlap (no seam to catch on)
#define CONV_BUDGET_TICK_MS 0.05f    // the tick's CPU per frame at 400 items, 40 pieces, 4 filters, 4 machines (test cost)

// --- Components: name and fields (plugin_api.h add_component spec; vectors' defaults with spaces). Each field gets its
// tooltip with component_tip (English; i18n_table.c / i18n_table_es.c have the pt / es) ---
#define CONV_BELT "Conveyor Belt"
#define CONV_BELT_FIELDS "bool:On=1,float:Speed=100,vector:Direction=1 0 0,float:Turn Radius=0,vector:Turn Center," \
                         "float:Width=60,float:Length=200,float:Rail Height=0,string:Line="
//   On: running. Speed: cm/s along Direction (below 0: the other way). Direction: the actor's local axis of travel (its
//   rotation turns it: a pitched piece is a ramp). Turn Radius: 0 straight; else the centerline's radius (cm), + turns
//   left (counterclockwise from above), - right; its center at Turn Center (local cm; 0 0 0: Turn Radius along the local
//   +Y from the pivot): ang = up x Speed / Turn Radius. Width, Length: the rails' (cm; the collider is the mesh's).
//   Rail Height: 0 none; else two still boxes 4 cm thick along a STRAIGHT piece's sides (a turn's rails: in its mesh).
//   Line: a name; Set Conveyor Line drives every piece and spline with it.
#define CONV_SPLINE "Conveyor Spline"
#define CONV_SPLINE_FIELDS "bool:On=1,float:Speed=100,float:Width=60,float:Thickness=10,float:Segment=50,string:Mesh=," \
                           "float:Rail Height=0,string:Line="
//   Mesh: a Static Mesh "/Content/..." scaled to Segment x Width x Thickness from its 100 cm (""): a box. The belt's top
//   is the spline (segments hang Thickness below it). Speed + goes from the spline's start to its end.
#define CONV_FILTER "Conveyor Filter"
#define CONV_FILTER_FIELDS "bool:On=1,string:Accept=*,string:Reject=,int:Mode=1,vector:Zone=50 50 40,actor:Divert Onto," \
                           "float:Push Speed=150,vector:Push Direction=0 1 0"
//   Accept / Reject: tokens separated by ';' (55 characters, the field's limit). A token matches an item when it equals
//   (ASCII, case ignored) its Conveyor Item Kind, one of its Gameplay Tags (actor_has_tag), its Blueprint class
//   (actor_class) or, ending in '*', the start of its name; "*" any. Accepted: (Accept empty or a match) and no Reject
//   match. Mode: CONV_MODE_. Zone: half extents (cm) of a box around the actor, in its rotation. Divert Onto: the piece
//   or spline a pushed item must reach. Push Speed (cm/s) along Push Direction (local).
#define CONV_MACHINE "Conveyor Machine"
#define CONV_MACHINE_FIELDS "bool:On=1,string:Accept=*,int:Capacity=1,float:Process Seconds=2,vector:Intake," \
                            "vector:Intake Size=40 40 40,vector:Outlet=120 0 50,actor:Output Belt,string:Output Mesh=," \
                            "float:Output Mass=10,bool:Hide Inside=1"
//   Intake: the box's center (local cm), Intake Size its half extents; Capacity items inside at most (0: no intake).
//   Process Seconds: each item's time inside (< 0: until Conveyor Machine Release). Outlet: where it comes out (local).
//   Output Belt: the piece or spline it is put on (its surface velocity at Outlet given to the item; none: at rest).
//   Output Mesh: "" the same item; "-" none (destroyed: a sink); else a new item of that mesh ("/Content/..." or a basic
//   shape "cube", "sphere", "cylinder") of Output Mass kg, the item taken destroyed. Hide Inside: hidden while inside.
#define CONV_ITEM "Conveyor Item"
#define CONV_ITEM_FIELDS "string:Kind="

enum { CONV_MODE_PASS = 0, CONV_MODE_STOP = 1, CONV_MODE_DIVERT = 2 };

// The tag the plugin puts on every item it tracks (the save resolves the items inside machines through actors_with_tag).
// Hierarchical tags: a token "Conveyor" matches it; the article says to use Kinds or other tags
#define CONV_ITEM_TAG "Conveyor.Item"

// --- Events (add_event; fired on the component's actor, then on the item: both actors' Blueprints hear it) ---
#define CONV_EV_ENTERED  "On Conveyor Item Entered"     // "o:actor:Item,o:actor:Belt" (from off every belt onto one)
#define CONV_EV_FELL     "On Conveyor Item Fell"        // "o:actor:Item,o:actor:Belt,o:vector:Where" (Belt: the last one)
#define CONV_EV_FILTER   "On Conveyor Filter"           // "o:actor:Filter,o:actor:Item,o:bool:Accepted" (once per entry)
#define CONV_EV_RECEIVED "On Conveyor Machine Received" // "o:actor:Machine,o:actor:Item"
#define CONV_EV_OUTPUT   "On Conveyor Machine Output"   // "o:actor:Machine,o:actor:Item" (the new item if Output Mesh)

// --- Nodes (add_function; also the scripts' functions without spaces). Belt: a Conveyor Belt or a Conveyor Spline ---
//   Set Conveyor                  callable "i:actor:Belt,i:bool:On,i:float:Speed" (writes the fields: saved, replicated)
//   Set Conveyor Line             callable "i:string:Line,i:bool:On,i:float:Speed,o:int:Pieces"
//   Get Conveyor                  pure     "i:actor:Belt,o:bool:On,o:float:Speed,o:int:Items"
//   Get Conveyor Item             pure     "i:actor:Belt,i:int:Index,o:actor:Item,o:int:Count" (its riders now)
//   Set Conveyor Filter           callable "i:actor:Filter,i:string:Accept,i:string:Reject,i:int:Mode"
//   Conveyor Item Accepted        pure     "i:actor:Filter,i:actor:Item,o:bool:Accepted"
//   Release Filtered Item         callable "i:actor:Filter,o:actor:Item" (the stopped one goes on, once)
//   Conveyor Machine Feed         callable "i:actor:Machine,i:actor:Item,o:bool:Taken" (a hand puts it in: room, accepted)
//   Conveyor Machine Release      callable "i:actor:Machine,o:actor:Item" (the oldest inside out now, Outlet clear or not)
//   Get Conveyor Machine          pure     "i:actor:Machine,o:int:Held,o:float:Progress,o:bool:Busy"
//   Get Conveyor Stats            pure     "o:int:Pieces,o:int:Items,o:float:Tick Ms,o:int:Dropped"
// A client (net_role 2): the callables that decide (Set Conveyor*, Release, Feed) do nothing and log once: a Blueprint
// asks the server with a Run on Server event.

// --- The plugin's tables (Conveyors.c's statics; exposed here for the test's reading through Get Conveyor Stats only) ---
// Owner: Conveyors.c (BSS); zeroed at Play's start and end. Game thread.
typedef struct ConvPiece {
    uint32_t actor;        // the Conveyor Belt's actor, or a spawned segment's
    uint32_t spline;       // 0: a Conveyor Belt; else the Conveyor Spline actor it belongs to (its fields drive it)
    uint32_t line_hash;    // FNV-1a of Line (lowercase); 0 none
    float lin[3], ang[3], pivot[3]; // the surface last given to surface_motion (recomputed only on a change)
    float speed;
    uint8_t on, set, pad[2]; // set: surface_motion accepted it (false: logged once, the piece ignored)
    uint32_t riders;       // the last surface_riders count
} ConvPiece;
enum { CONV_ITEM_FREE = 0, CONV_ITEM_RIDING, CONV_ITEM_OFF, CONV_ITEM_HELD, CONV_ITEM_DIVERTING, CONV_ITEM_INSIDE,
       CONV_ITEM_FELL };
typedef struct ConvItem {
    uint32_t actor;
    uint16_t piece;        // the last piece it rode (index in the pieces' table)
    uint16_t filter;       // HELD / DIVERTING: the filter's index; 0xFFFF none
    uint16_t machine;      // INSIDE: the machine's index; 0xFFFF none
    uint16_t in_zone;      // the filter whose Zone it is in now (0xFFFF none): CONV_EV_FILTER fires when this changes to one
    uint8_t state;         // CONV_ITEM_
    uint8_t pad;
    float timer;           // OFF: seconds off; DIVERTING: seconds pushed; INSIDE: seconds inside
} ConvItem;
typedef struct ConvMachine {
    uint32_t actor;
    uint32_t held[CONV_MACHINE_HELD_MAX]; // FIFO, oldest first
    float progress;                       // the oldest's seconds inside / Process Seconds (0-1)
    uint32_t last_out;                    // the last item put out (Outlet clear test)
    float spawn_timer;                    // Capacity 0: a spawner's clock
    uint8_t held_n, pad[3];
} ConvMachine;
typedef struct ConvStats {
    uint32_t pieces, splines, segments, rails, items, filters, machines;
    uint32_t dropped;      // past a cap (pieces, items, riders per piece, machines): must stay 0
    double tick_ms;        // the last frame's tick (CPU, game thread)
    double tick_ms_peak;   // since Play's start
} ConvStats;

// --- Save Progress chunk "CONV" (add_save_chunk). Little endian, packed as written; the actors by the FNV-1a 32 hash of
// their name (a level's names are unique: the co-op layout check refuses duplicates too). Items inside machines are
// found again by name among actors_with_tag(CONV_ITEM_TAG); a missing one is skipped (logged). Version rule: a newer
// plugin reads every older version; a chunk of a newer version than it knows is ignored (logged), never misread. The
// write fills what fits in cap (head counts are what was written). Owner: the engine's buffer (write / read are given it).
#define CONV_SAVE_TAG "CONV"
#define CONV_SAVE_VERSION 1u
typedef struct ConvSaveHead { uint32_t version; uint16_t belts, machines, filters, pad; } ConvSaveHead;
typedef struct ConvSaveBelt { uint32_t name_hash; float speed; uint8_t on, pad[3]; } ConvSaveBelt; // pieces and splines
typedef struct ConvSaveMachine {
    uint32_t name_hash; float progress; uint8_t on, held_n, pad[2];
    uint32_t held_hash[CONV_MACHINE_HELD_MAX];
} ConvSaveMachine;
typedef struct ConvSaveFilter {
    uint32_t name_hash, held_hash; // held_hash: the stopped item (0 none)
    uint8_t on, mode, pad[2];
    char accept[56], reject[56];   // as Set Conveyor Filter left them
} ConvSaveFilter;
_Static_assert(sizeof(ConvSaveHead) == 12, "CONV v1 head");
_Static_assert(sizeof(ConvSaveBelt) == 12, "CONV v1 belt");
_Static_assert(sizeof(ConvSaveMachine) == 12 + 4 * CONV_MACHINE_HELD_MAX, "CONV v1 machine");
_Static_assert(sizeof(ConvSaveFilter) == 124, "CONV v1 filter");

// --- Co-op providers (net_state_add, at init in this order on every machine: the order is the wire id) ---
// "Conveyors.Belt" (Conveyor Belt) and "Conveyors.Spline" (Conveyor Spline) at 10 Hz: ConvNetBelt; "Conveyors.Machine"
// (Conveyor Machine) at 10 Hz: ConvNetMachine. write (server) always writes the whole state (net_coop compares the blobs
// and sends the changed ones); read (client) applies On / Speed to its own surfaces, or the machine's shown state. Filters are not replicated (their effect is the items' physics, replicated by M_SNAP).
typedef struct ConvNetBelt { float speed; uint8_t on, pad[3]; } ConvNetBelt;
typedef struct ConvNetMachine { float progress; uint8_t on, held_n, busy, pad; } ConvNetMachine;
_Static_assert(sizeof(ConvNetBelt) == 8 && sizeof(ConvNetBelt) <= 64, "a provider blob <= NCOOP_BLOB_MAX");
_Static_assert(sizeof(ConvNetMachine) == 8 && sizeof(ConvNetMachine) <= 64, "a provider blob <= NCOOP_BLOB_MAX");
