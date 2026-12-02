// (N14, lote 5 fazenda) Steering wheels, pedals, H shifters and their force feedback (input_wheel.h).
#include "input_wheel.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GLFW/glfw3.h>

#include "platform.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <initguid.h> // (the GUIDs below defined here: no dxguid.lib)
#include <dinput.h>
#endif

static struct {
    WheelInput s;
    int jid;                       // its GLFW joystick (-1: none)
    int ax[4];                     // steering, throttle, brake, clutch (-1: none)
    int gears[8];                  // the shifter's buttons: 1..7, then R (-1: none)
    float rest[4];                 // the pedals' rest (read at connect)
    bool have_rest;
    double next_scan;
#ifdef _WIN32
    HMODULE dll;
    IDirectInput8W* di;
    IDirectInputDevice8W* dev;
    IDirectInputEffect *e_spring, *e_damper, *e_const, *e_rumble;
    double next_ff, next_try;
    float last[4];
#endif
} W = { .jid = -1 };

static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static bool has(const char* name, const char* part) {
    for (const char* p = name; *p; p++)
        if (!_strnicmp(p, part, strlen(part))) return true;
    return false;
}
static bool is_wheel(const char* name) {
    static const char* const K[] = { "wheel", "racing", "G29", "G920", "G923", "G27", "G25", "T150", "T300", "TMX", "T248", "TX ", "Fanatec", "CSL", "Moza", "Simucube", "Driving Force" };
    for (size_t i = 0; name && i < sizeof K / sizeof K[0]; i++)
        if (has(name, K[i])) return true;
    return false;
}
// its axes and the shifter's buttons by its name; REALENGINE_WHEEL_AXES="s,t,b,c" / REALENGINE_WHEEL_GEARS="b1,..,b7,bR"
static void map_for(const char* name) {
    int a[4] = { 0, 1, 2, 3 }, g[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    W.s.range_deg = 900.0f;
    if (has(name, "G29") || has(name, "G920") || has(name, "G923") || has(name, "G27") || has(name, "Driving Force")) {
        a[0] = 0, a[1] = 2, a[2] = 3, a[3] = 1;
        for (int k = 0; k < 6; k++) g[k] = 12 + k; // (its shifter on the wheel's base: buttons 13-18, then 19 reverse)
        g[7] = 18;
    } else if (has(name, "T300") || has(name, "T150") || has(name, "TMX") || has(name, "T248")) {
        a[0] = 0, a[1] = 2, a[2] = 1, a[3] = 3, W.s.range_deg = 1080.0f;
    } else if (has(name, "Fanatec") || has(name, "CSL") || has(name, "Moza")) {
        a[0] = 0, a[1] = 1, a[2] = 2, a[3] = 3, W.s.range_deg = 1080.0f;
    }
    const char* ea = getenv("REALENGINE_WHEEL_AXES");
    if (ea) sscanf(ea, "%d,%d,%d,%d", &a[0], &a[1], &a[2], &a[3]);
    const char* eg = getenv("REALENGINE_WHEEL_GEARS");
    if (eg) sscanf(eg, "%d,%d,%d,%d,%d,%d,%d,%d", &g[0], &g[1], &g[2], &g[3], &g[4], &g[5], &g[6], &g[7]);
    memcpy(W.ax, a, sizeof a), memcpy(W.gears, g, sizeof g);
    W.s.shifter = false;
    for (int k = 0; k < 8; k++) W.s.shifter |= g[k] >= 0;
}
// a pedal's travel from its rest: 0 .. 1 whichever way it goes (rest +1 and pressed -1, rest -1, rest 0)
static float pedal(float raw, float rest) { return clamp01(fabsf(raw - rest) / (1.0f + fabsf(rest)) * 1.02f - 0.01f); }

#ifdef _WIN32
// --- force feedback: DirectInput 8, loaded at run time; the first attached game controller that has it ---
typedef HRESULT(WINAPI* PFN_DI8Create)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
static BOOL CALLBACK di_enum(LPCDIDEVICEINSTANCEW d, LPVOID ref) {
    *(GUID*)ref = d->guidInstance;
    return DIENUM_STOP;
}
static BOOL CALLBACK win_enum(HWND h, LPARAM ref) { // (this process's visible top window: the game's)
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) {
        *(HWND*)ref = h;
        return FALSE;
    }
    return TRUE;
}
static void ff_release(void) {
    IDirectInputEffect** es[4] = { &W.e_spring, &W.e_damper, &W.e_const, &W.e_rumble };
    for (int i = 0; i < 4; i++)
        if (*es[i]) IDirectInputEffect_Stop(*es[i]), IDirectInputEffect_Release(*es[i]), *es[i] = NULL;
    if (W.dev) IDirectInputDevice8_Unacquire(W.dev), IDirectInputDevice8_Release(W.dev), W.dev = NULL;
    W.s.ff = false;
}
static IDirectInputEffect* ff_effect(REFGUID kind, void* params, DWORD nparams) {
    DWORD axes[1] = { 0 };
    LONG dir[1] = { 0 };
    DIEFFECT e;
    memset(&e, 0, sizeof e);
    e.dwSize = sizeof e, e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS, e.dwDuration = INFINITE, e.dwGain = DI_FFNOMINALMAX;
    e.dwTriggerButton = DIEB_NOTRIGGER, e.cAxes = 1, e.rgdwAxes = axes, e.rglDirection = dir, e.cbTypeSpecificParams = nparams, e.lpvTypeSpecificParams = params;
    IDirectInputEffect* fx = NULL;
    if (FAILED(IDirectInputDevice8_CreateEffect(W.dev, kind, &e, &fx, NULL))) return NULL;
    IDirectInputEffect_Start(fx, 1, 0);
    return fx;
}
static void ff_open(void) {
    double now = re_time_seconds();
    if (W.dev || now < W.next_try) return;
    W.next_try = now + 3.0; // (none, or it failed: tried again a while later, never every frame)
    if (!W.dll && !(W.dll = LoadLibraryA("dinput8.dll"))) return;
    if (!W.di) {
        PFN_DI8Create create = (PFN_DI8Create)(void*)GetProcAddress(W.dll, "DirectInput8Create");
        if (!create || FAILED(create(GetModuleHandleW(NULL), DIRECTINPUT_VERSION, &IID_IDirectInput8W, (void**)&W.di, NULL))) return;
    }
    GUID g;
    memset(&g, 0, sizeof g);
    if (FAILED(IDirectInput8_EnumDevices(W.di, DI8DEVCLASS_GAMECTRL, di_enum, &g, DIEDFL_ATTACHEDONLY | DIEDFL_FORCEFEEDBACK))) return;
    static const GUID zero;
    if (!memcmp(&g, &zero, sizeof g)) return; // (no wheel with force feedback)
    HWND hw = NULL;
    EnumWindows(win_enum, (LPARAM)&hw);
    if (!hw || FAILED(IDirectInput8_CreateDevice(W.di, &g, &W.dev, NULL))) return;
    // its data: only its X axis (the force needs a format set; GLFW reads the wheel itself)
    static DIOBJECTDATAFORMAT odf[1] = { { &GUID_XAxis, 0, DIDFT_AXIS | DIDFT_ANYINSTANCE, 0 } };
    static DIDATAFORMAT df = { sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_ABSAXIS, 4, 1, odf };
    DIPROPDWORD ac;
    memset(&ac, 0, sizeof ac);
    ac.diph.dwSize = sizeof ac, ac.diph.dwHeaderSize = sizeof ac.diph, ac.diph.dwHow = DIPH_DEVICE, ac.dwData = DIPROPAUTOCENTER_OFF;
    if (FAILED(IDirectInputDevice8_SetDataFormat(W.dev, &df)) || FAILED(IDirectInputDevice8_SetCooperativeLevel(W.dev, hw, DISCL_EXCLUSIVE | DISCL_BACKGROUND))) {
        ff_release();
        return;
    }
    IDirectInputDevice8_SetProperty(W.dev, DIPROP_AUTOCENTER, &ac.diph);
    if (FAILED(IDirectInputDevice8_Acquire(W.dev))) {
        ff_release();
        return;
    }
    DICONDITION c;
    memset(&c, 0, sizeof c);
    W.e_spring = ff_effect(&GUID_Spring, &c, sizeof c), W.e_damper = ff_effect(&GUID_Damper, &c, sizeof c);
    DICONSTANTFORCE cf = { 0 };
    W.e_const = ff_effect(&GUID_ConstantForce, &cf, sizeof cf);
    DIPERIODIC pe;
    memset(&pe, 0, sizeof pe);
    pe.dwPeriod = 35000; // (35 ms: a road's shake)
    W.e_rumble = ff_effect(&GUID_Sine, &pe, sizeof pe);
    W.s.ff = W.e_spring || W.e_const;
    memset(W.last, 0, sizeof W.last);
    printf("[RealEngine] Wheel: force feedback on (spring %d, damper %d, constant %d, rumble %d)\n", !!W.e_spring, !!W.e_damper, !!W.e_const, !!W.e_rumble);
}
static bool ff_set(IDirectInputEffect* fx, void* params, DWORD n) {
    DWORD axes[1] = { 0 };
    LONG dir[1] = { 0 };
    DIEFFECT e;
    memset(&e, 0, sizeof e);
    e.dwSize = sizeof e, e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS, e.cAxes = 1, e.rgdwAxes = axes, e.rglDirection = dir;
    e.cbTypeSpecificParams = n, e.lpvTypeSpecificParams = params;
    HRESULT hr = IDirectInputEffect_SetParameters(fx, &e, DIEP_TYPESPECIFICPARAMS);
    if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) { // (focus taken, or it was unplugged: once again, then let go)
        if (FAILED(IDirectInputDevice8_Acquire(W.dev))) return false;
        hr = IDirectInputEffect_SetParameters(fx, &e, DIEP_TYPESPECIFICPARAMS | DIEP_START);
    }
    return SUCCEEDED(hr);
}
#endif

void wheel_force(float spring, float damper, float force, float rumble) {
#ifdef _WIN32
    if (!W.s.present) return;
    ff_open();
    if (!W.dev) return;
    double now = re_time_seconds();
    float v[4] = { clamp01(spring), clamp01(damper), force < -1.0f ? -1.0f : force > 1.0f ? 1.0f : force, clamp01(rumble) };
    bool changed = false;
    for (int k = 0; k < 4; k++) changed |= fabsf(v[k] - W.last[k]) > 0.01f;
    if (!changed || now < W.next_ff) return; // (at most 60 a second, and only when it changed: the USB isn't flooded)
    W.next_ff = now + 1.0 / 60.0;
    memcpy(W.last, v, sizeof v);
    bool ok = true;
    if (W.e_spring) {
        DICONDITION c = { 0, (LONG)(v[0] * DI_FFNOMINALMAX), (LONG)(v[0] * DI_FFNOMINALMAX), DI_FFNOMINALMAX, DI_FFNOMINALMAX, 0 };
        ok &= ff_set(W.e_spring, &c, sizeof c);
    }
    if (W.e_damper) {
        DICONDITION c = { 0, (LONG)(v[1] * DI_FFNOMINALMAX), (LONG)(v[1] * DI_FFNOMINALMAX), DI_FFNOMINALMAX, DI_FFNOMINALMAX, 0 };
        ok &= ff_set(W.e_damper, &c, sizeof c);
    }
    if (W.e_const) {
        DICONSTANTFORCE cf = { (LONG)(v[2] * DI_FFNOMINALMAX) };
        ok &= ff_set(W.e_const, &cf, sizeof cf);
    }
    if (W.e_rumble) {
        DIPERIODIC pe = { (DWORD)(v[3] * DI_FFNOMINALMAX * 0.5f), 0, 0, 35000 };
        ok &= ff_set(W.e_rumble, &pe, sizeof pe);
    }
    if (!ok) ff_release(), W.next_try = now + 3.0; // (gone: the effects let go; looked for again later)
#else
    (void)spring, (void)damper, (void)force, (void)rumble; // ((lote 3) Linux: the force feedback later: the wheel's axes read)
#endif
}

void wheel_update(void) {
    double now = re_time_seconds();
    // the wheel: the joystick REALENGINE_WHEEL names, else the first that isn't a gamepad and looks like one (looked for
    // once every 2 s while none: plugged in mid game is found)
    if (W.jid < 0 || !glfwJoystickPresent(W.jid)) {
        if (W.s.present) {
            printf("[RealEngine] Wheel: %s unplugged\n", W.s.name);
#ifdef _WIN32
            ff_release();
#endif
        }
        memset(&W.s, 0, sizeof W.s), W.jid = -1, W.have_rest = false;
        if (now < W.next_scan) return;
        W.next_scan = now + 2.0;
        const char* forced = getenv("REALENGINE_WHEEL");
        for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST && W.jid < 0; j++) {
            if (!glfwJoystickPresent(j)) continue;
            const char* n = glfwGetJoystickName(j);
            if (forced ? atoi(forced) == j : (!glfwJoystickIsGamepad(j) && is_wheel(n))) W.jid = j, snprintf(W.s.name, sizeof W.s.name, "%s", n ? n : "Wheel");
        }
        if (W.jid < 0) return;
        map_for(W.s.name);
        printf("[RealEngine] Wheel: %s (joystick %d; axes %d %d %d %d%s)\n", W.s.name, W.jid, W.ax[0], W.ax[1], W.ax[2], W.ax[3], W.s.shifter ? ", H shifter" : "");
    }
    int na = 0, nb = 0;
    const float* a = glfwGetJoystickAxes(W.jid, &na);
    const unsigned char* b = glfwGetJoystickButtons(W.jid, &nb);
    if (!a || na <= 0) return;
    W.s.present = true;
    if (!W.have_rest) { // (the pedals' rest: their values now, released)
        for (int k = 1; k < 4; k++) W.rest[k] = W.ax[k] >= 0 && W.ax[k] < na ? a[W.ax[k]] : 0.0f;
        W.have_rest = true;
    }
    W.s.steer = W.ax[0] >= 0 && W.ax[0] < na ? a[W.ax[0]] : 0.0f;
    float* pv[3] = { &W.s.throttle, &W.s.brake, &W.s.clutch };
    for (int k = 1; k < 4; k++) *pv[k - 1] = W.ax[k] >= 0 && W.ax[k] < na ? pedal(a[W.ax[k]], W.rest[k]) : 0.0f;
    W.s.gear = 0;
    for (int g = 0; g < 8 && b; g++)
        if (W.gears[g] >= 0 && W.gears[g] < nb && b[W.gears[g]]) W.s.gear = g == 7 ? -1 : g + 1;
}

const WheelInput* wheel_state(void) { return &W.s; }

void wheel_shutdown(void) {
#ifdef _WIN32
    ff_release();
    if (W.di) IDirectInput8_Release(W.di), W.di = NULL;
#endif
}

int wheel_selftest(void) {
    int fail = 0;
    fail += fabsf(pedal(1.0f, 1.0f)) > 0.02f;   // (rest +1: released)
    fail += fabsf(pedal(-1.0f, 1.0f) - 1.0f) > 0.02f; // (pressed all the way)
    fail += fabsf(pedal(0.0f, 1.0f) - 0.5f) > 0.03f;
    fail += fabsf(pedal(1.0f, 0.0f) - 1.0f) > 0.02f; // (rest 0, pressed to 1)
    fail += fabsf(pedal(-1.0f, -1.0f)) > 0.02f;
    map_for("Logitech G29 Driving Force Racing Wheel");
    fail += W.ax[0] != 0 || W.ax[2] != 3 || !W.s.shifter || W.gears[7] != 18;
    map_for("Generic USB Joystick");
    fail += W.s.shifter || W.ax[1] != 1;
    fail += is_wheel("Xbox Controller") || !is_wheel("Thrustmaster T300RS Racing wheel");
    memset(&W.s, 0, sizeof W.s);
    if (fail) printf("[RealEngine] FAIL: wheel selftest: %d\n", fail);
    return fail;
}
