// (C4, 2026-12-02) --conveyor-test <mode> (conveyor_test.c; REALENGINE_PLUGINS_ENABLE=Conveyors): the Conveyors plugin
// (plugins/Conveyors/Source/conveyors.h) and the moving surfaces (physics.h). Boxes of 30 cm, 5 kg, Simulate Physics;
// the pieces are still cubes scaled (no assets). Every mode also asserts: 0 VUID, ConvStats.dropped == 0,
// PhysicsStats.riders_dropped == 0, and "no teleport": an item's move between two frames while not INSIDE a machine
// <= |its velocity| x dt + 1 cm. The numbers measured go to notas-dev/plugins-genero.md.
//   carry   a line: straight 400 cm, a 90 degree turn (Turn Radius 150), a ramp 15 degrees up, straight 200 cm, at 100
//           cm/s: the box reaches the end within length / speed x [1.0, 1.35]; it keeps its side (|lateral| < Width/2);
//           belt Off: it moves < 1 cm in 2 s; Speed -100: it comes back; a 40 degree ramp steeper than its friction:
//           it slides back down (carried only by friction)
//   fall    the line's end with nothing after it: On Conveyor Item Fell fires once, z ends 30+ cm under the belt's top;
//           a side push (physics_impulse 300 cm/s): falls off the edge (no rails) / stays with Rail Height 10
//   filter  Accept "Crate": a crate by its Kind, by a tag, by its class, by "Crate*" (name) passes; a barrel: Stop holds
//           it in the Zone 3 s with 3 crates queued behind (none past it), Release Filtered Item lets it go; Divert puts
//           it on Divert Onto (rides it within 2 s); Pass: the event only, it goes on. On Conveyor Filter once per entry
//   machine Capacity 1, Process Seconds 1: 3 items in, 3 out in order on Output Belt, never two within
//           CONV_OUTLET_CLEAR_CM; Output Mesh "cube": the taken destroyed, a new one out; "-": a sink; Capacity 0: a
//           spawner, 5 items in 5 s (+-1); Process Seconds -1: held until Conveyor Machine Release
//   spline  a Conveyor Spline S-curve with a rise of 50 cm: the box goes start to end, segments == ceil(length/Segment)
//   save    a belt Off, a filter changed, a machine holding 1 at progress 0.5: Save Progress, change all, Load Progress:
//           back as saved (progress +-0.05); a CONV chunk of version 2 (made up) is ignored, not misread
//   cost    400 boxes on 40 pieces (turns, ramps), 4 filters, 4 machines, 10 s: ConvStats.tick_ms mean <=
//           CONV_BUDGET_TICK_MS, PhysicsStats.surface_ms mean <= 0.05 ms, the physics' ms and the fps in 1440p printed
//           (>= 200 fps on the development GPU; the first measure sets the physics' ceiling in the note)
//   net     (in process, no socket) the providers' write -> read round trip: a client's belt On / Speed and machine
//           state equal the server's; net_role 2: Set Conveyor does nothing, no event fires
#pragma once
#include <stdbool.h>

struct Editor;
bool conveyor_test_setup(struct Editor* ed, const char* mode);
bool conveyor_test_check(struct Editor* ed); // at the run's end (main.c, as farm5_test_check): false: failed (exit 1)
