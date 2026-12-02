// (N14, lote 5 fazenda; notas-dev/veiculos.md "Volante, pedais e câmbio") A steering wheel, its pedals and an H shifter,
// and its force feedback. The wheel is a GLFW joystick that isn't a gamepad (a wheel by its name, or REALENGINE_WHEEL=n:
// that joystick); its axes mapped by the known wheels' table (Logitech G29 / G920 / G923, Thrustmaster T150 / T300 /
// TMX, Fanatec, Moza), else the generic one (0 steering, 1 throttle, 2 brake, 3 clutch). The pedals read 0 released ..
// 1 pressed whatever their direction (calibrated from their rest at connect). The H shifter: its gears' buttons (1-7, R),
// none held: neutral. Force feedback (Windows: DirectInput, loaded at run time): a centering spring, a damper and a
// constant force (the tires' aligning torque, a bump), at most 60 times a second. No wheel, no force feedback, a wheel
// pulled out mid game: nothing breaks (the keyboard and the gamepad as before).
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct WheelInput {
    bool present, ff, shifter;    // a wheel is on; its force feedback works; an H shifter is mapped
    char name[64];
    float steer;                  // -1 left .. 1 right
    float throttle, brake, clutch; // 0 released .. 1 pressed
    int gear;                     // the shifter's: -1 reverse, 0 neutral, 1..7
    float range_deg;              // its steering's lock to lock (the table's; 900 by default)
} WheelInput;

void wheel_update(void);                 // once a frame (input.c's input_update calls it)
const WheelInput* wheel_state(void);     // (present false: none)
// The force feedback now: spring (0-1, the centering's stiffness), damper (0-1), force (-1..1: to the right), rumble
// (0-1: a quick shake, the soil's roughness, a hit). Without a wheel or its force feedback: nothing
void wheel_force(float spring, float damper, float force, float rumble);
void wheel_shutdown(void);
int wheel_selftest(void); // (the mapping and the calibration on made-up axes; 0 = ok)
