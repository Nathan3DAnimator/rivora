// Real Engine plugin API (B14c, notas-dev/editor.md "Plugins"). The one header a plugin includes: plain C, no other
// engine header. A plugin is a folder with plugin.json and a DLL (Plugins/<Name>/ in the project, or next to the engine);
// the engine loads the enabled ones at startup and calls re_plugin_init with this table. What it can add:
//  - Blueprint nodes (and functions the scripts in Real, C#, Python and C call by name): pure (a value, no exec pins) or
//    callable (exec in and out), with up to 8 inputs and 4 outputs of float, int, bool, vector, rotator or color (v2:
//    string, name, actor, object too);
//  - (v2) events the Graphs listen to, components with Details fields saved with the level, assets in its Content, a
//    chunk in the progress saves, the actors (name, place, tags), the Ground Field (the soil: read, brush);
//  - a per frame tick (the editor and the game), menu items (the editor's Tools > Plugins), log lines and a status text.
// The table only grows: a plugin built against an older version keeps loading (it checks api->version for the newer).
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define RE_PLUGIN_API_VERSION 2

#if defined(_WIN32)
#define RE_PLUGIN_EXPORT __declspec(dllexport)
#else
#define RE_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

// A pin's value: float, int and bool in v[0] (bool: 0 or 1), vector / rotator (pitch, yaw, roll) / color in v[0..3]
typedef struct RePluginValue { float v[4]; } RePluginValue;

// A node's function: in[] the inputs in the order of the pins, out[] the outputs (zeroed before the call). Called on the
// game thread, in the middle of a Blueprint: keep it short (no waits, no allocation per call).
typedef void (*RePluginFn)(const RePluginValue* in, RePluginValue* out, void* user);

typedef struct RePluginApi {
    uint32_t version;   // RE_PLUGIN_API_VERSION of the engine
    uint32_t size;      // sizeof(RePluginApi) of the engine
    const char* plugin; // this plugin's name (from its plugin.json)

    // The Output Log (and the console): one line, prefixed by the plugin's name
    void (*log)(const char* plugin, const char* text);
    // A Blueprint node. name: its title and the scripts' function ("Smooth Step" is SmoothStep in a script; up to 47
    // characters, unique among the plugins). category: the palette's ("Math|Interpolation"; under "Plugins|"). pins:
    // the inputs and outputs as the engine writes them, "i:float:A,i:vector:B,o:float:Return Value" (types float, int,
    // bool, vector, rotator, color). pure: no exec pins (a value); else Exec in and out. False: a bad spec or a name taken
    bool (*add_function)(const char* plugin, const char* name, const char* category, const char* tooltip, const char* pins,
                         bool pure, RePluginFn fn, void* user);
    // Called every frame (dt seconds; playing: in Play or the game, false: the editor's level)
    bool (*add_tick)(const char* plugin, void (*fn)(float dt, bool playing, void* user), void* user);
    // An item in the editor's Tools > Plugins menu (nothing in the game)
    bool (*add_menu_item)(const char* plugin, const char* label, void (*fn)(void* user), void* user);
    // The editor's status bar (the game: the log)
    void (*status)(const char* text);
    // The engine's clock (seconds) and the actors in the world now
    double (*time_seconds)(void);
    uint32_t (*actor_count)(void);
    bool (*in_editor)(void); // the editor (true) or a packaged game (false)

    // --- version 2 (N1, 2026-11-26): the genre plugins' platform. Check api->version >= 2 before using these ---
    // Pins also of type string, name, actor and object (an asset: its path "/Content/..."): read them with
    // re_value_string / re_value_actor below; a string output is written with set_string (the engine copies it)
    void (*set_string)(RePluginValue* out, const char* text);
    // An event: an "Event <name>" node in the Graphs' palette with these outputs ("o:float:Amount,o:actor:Who"); the
    // plugin runs it on one actor's Blueprints (actor 0: every Blueprint that has it), values in the outputs' order
    bool (*add_event)(const char* plugin, const char* name, const char* category, const char* tooltip, const char* pins);
    void (*fire_event)(const char* name, uint32_t actor, const RePluginValue* values, uint32_t n);
    // A component the actors can have (Details > Add): its fields "float:Speed=1,bool:On=1,int:Count=3,vector:Offset,
    // string:Label=Hi,actor:Target" (up to 11; a string up to 55 characters), shown and edited in the Details, saved
    // with the level and the Play's snapshot. The actors that have it now (their count; their ids into out up to cap);
    // a field's value on an actor (false: no such component or field on it)
    bool (*add_component)(const char* plugin, const char* name, const char* category, const char* tooltip, const char* fields);
    uint32_t (*component_actors)(const char* component, uint32_t* out, uint32_t cap);
    bool (*component_get)(uint32_t actor, const char* component, const char* field, RePluginValue* out);
    bool (*component_set)(uint32_t actor, const char* component, const char* field, const RePluginValue* value);
    // The actors (an actor's id: a pin of type actor's value)
    bool (*actor_valid)(uint32_t actor);
    const char* (*actor_name)(uint32_t actor);
    bool (*actor_location)(uint32_t actor, float out[3]);
    bool (*actor_set_location)(uint32_t actor, const float at[3]);
    bool (*actor_has_tag)(uint32_t actor, const char* tag); // a Gameplay Tag ("Enemy", "Door.Locked")
    // Its assets: <the plugin's folder>/Content is the Content Browser's /Content/Plugins/<plugin> (this path; "": none)
    const char* (*content_path)(const char* plugin);
    // A chunk of its own in the progress saves (Save Progress, Save Game to Slot): write fills buf (at most cap bytes,
    // returns how many; 0: nothing to save), read gets them back on load (n bytes). tag: 4 characters, unique
    bool (*add_save_chunk)(const char* plugin, const char* tag, uint32_t (*write)(void* buf, uint32_t cap, void* user),
                           void (*read)(const void* buf, uint32_t n, void* user), void* user);
    // A big buffer of its own (a field, a grid) saved as what changed from its base (64-byte blocks, in runs): the bytes
    // written into out (0: out of room); apply writes a delta over a copy of the base (false: another size, damaged)
    uint32_t (*delta_write)(const void* base, const void* cur, uint32_t n, void* out, uint32_t cap);
    bool (*delta_apply)(void* dst, uint32_t n, const void* delta, uint32_t dn);
    // (N2) The Ground Field: the soil under the landscapes in 25 cm cells (the farm tools' work, the wheels' ground).
    // Its state at (x, y) world cm into out: [0] height offset (cm, below 0: sunk), [1] compaction, [2] moisture,
    // [3] fertility (0-1), [4] soil type (RE_SOIL_), [5] stage (RE_STAGE_), [6] furrow direction (radians), [7] the crop's kind (S2);
    // false: no landscape there. A tool's brush: op (RE_GROUND_), an oriented rectangle (center, direction along its
    // length, width across, length along, cm), strength 0-1 and value (a depth in cm, a stage, a type): the cells changed
    bool (*ground_sample)(float x, float y, float out[8]);
    uint32_t (*ground_brush)(int op, const float at[2], const float dir[2], float width, float length, float strength, float value);
    // (N4) Hitches (a vehicle's id: an actor's): towed's Hitch joined to tower's (snap: moved there first; false: either
    // has no Hitch part); freed; a three-point's lift (0 down .. 1 up); the PTO on or off; the state into out: [0] the
    // tower's id (as a float's bits: re_value_actor style; 0 free), [1] lift, [2] hitch force N, [3] draft N, [4] tool
    // depth cm, [5] PTO on, [6] PTO kW, [7] the hitch's gap cm (false: not a vehicle in play)
    bool (*vehicle_couple)(uint32_t towed, uint32_t tower, bool snap);
    void (*vehicle_uncouple)(uint32_t towed);
    void (*vehicle_set_hitch_lift)(uint32_t tower, float lift);
    void (*vehicle_set_pto)(uint32_t tower, bool on);
    bool (*vehicle_hitch_state)(uint32_t vehicle, float out[8]);
    // (S1-S6) more for the farm plugins: a vehicle's state into out: [0] speed km/h (forward +), [1] engine rpm, [2] gear,
    // [3] throttle 0-1, [4] heading (yaw, deg), [5] wheels on soil, [6] sinkage cm, [7] the drive wheels' slip 0-1; the
    // vehicles in play (their ids into out up to cap: their count); a vehicle's Hitch point (world cm; false: none); an
    // implement's tools' ground op overridden (RE_GROUND_; -1 none: they only pull; -2 the asset's); the soil's cells
    // between mn and mx (world cm) at a stage from lo to hi (both in), and all of them
    bool (*vehicle_state)(uint32_t vehicle, float out[8]);
    uint32_t (*vehicles_list)(uint32_t* out, uint32_t cap);
    bool (*vehicle_hitch_point)(uint32_t vehicle, float out[3]);
    void (*vehicle_set_tool_op)(uint32_t vehicle, int op);
    uint32_t (*ground_count_stages)(const float mn[2], const float mx[2], uint32_t lo, uint32_t hi, uint32_t* total);
    // (N7) Scene Capture: a screen (an actor whose material has a Capture parameter) shows a camera (0: no signal; false:
    // not a screen); its snow 0-1; a camera's capture (width px, 0 off; rate a second); the frame's numbers into out: [0]
    // cameras capturing, [1] wanted, [2] rendered this frame, [3] their pixels
    bool (*capture_show)(uint32_t screen, uint32_t camera);
    void (*capture_static)(uint32_t screen, float amount);
    void (*capture_camera)(uint32_t camera, uint32_t width, float rate);
    void (*capture_stats)(float out[4]);
    // (lote 1 terror) the horror plugins: an actor seen (N8's Observed: the player's view, or a camera actor; one that
    // captures only while a screen shows it; max_dist cm, 0: 60 m); a device (Door, Chest, Lever, Button: Interaction)
    // opened / on, and its state (false: no device); a light's intensity (its own units) read and set; the actors with a
    // Gameplay Tag (their count; ids into out up to cap); an actor's yaw (degrees) read and set
    bool (*actor_observed)(uint32_t actor, float max_dist);
    bool (*device_set)(uint32_t actor, bool active);
    bool (*device_active)(uint32_t actor);
    bool (*light_get)(uint32_t actor, float* intensity);
    bool (*light_set)(uint32_t actor, float intensity);
    uint32_t (*actors_with_tag)(const char* tag, uint32_t* out, uint32_t cap);
    bool (*actor_yaw)(uint32_t actor, float* yaw);
    bool (*actor_set_yaw)(uint32_t actor, float yaw);
    // (lote 2 terror, appended: a plugin built before still loads) the player: its pawn and its view (where the eye is and
    // where it looks); view_lock: the player's view held on target (in front of it, distance cm away, height cm up,
    // looking at it) for seconds (0: let go: a jumpscare's camera)
    uint32_t (*player_pawn)(void);
    bool (*player_view)(float pos[3], float fwd[3]);
    void (*view_lock)(uint32_t target, float distance, float height, float seconds);
    // sounds (a Sound Wave's or a Sound Cue's name): 3D at at (or following follow), else flat; their handle (0: none)
    uint32_t (*sound_play)(const char* sound, const float at[3], float volume, float pitch, uint32_t follow);
    void (*sound_stop)(uint32_t handle, float fade_out);
    void (*sound_volume)(uint32_t handle, float volume);
    // a noise the AI hears (Report Noise: loudness 0-1+, instigator the one who made it)
    void (*ai_noise)(const float at[3], float loudness, uint32_t instigator);
    // the horror kit (terror.h): a filter by name (fade in, hold, fade out), a scare rig on the view, a dip to a color, the
    // tension (target 0-1 reached in blend s) and its value now
    void (*horror_filter)(const char* filter, float intensity, float fade_in, float hold, float fade_out);
    void (*horror_rig)(const char* rig, float intensity, float duration);
    void (*horror_dip)(float r, float g, float b, float fade_in, float hold, float fade_out);
    void (*horror_tension)(float target, float blend);
    float (*horror_tension_get)(void);
    // the inventory (an Item Definition by name): how many, and some taken out (how many came out)
    int (*inventory_count)(uint32_t actor, const char* item);
    int (*inventory_remove)(uint32_t actor, const char* item, int count);
    // a push (cm/s of velocity change; its physics turned on), a Gameplay Tag added / removed, hidden in the game, a montage
    bool (*physics_impulse)(uint32_t actor, const float impulse[3]);
    bool (*actor_tag_set)(uint32_t actor, const char* tag, bool on);
    bool (*actor_set_hidden)(uint32_t actor, bool hidden);
    bool (*anim_montage)(uint32_t actor, const char* montage, float rate);
    // (N13, lote 2 fazenda) the calendar: out[0] the day (since the start), [1] the season (0 spring .. 3 winter), [2] the
    // year, [3] the hour, [4] the day of the year, [5] the days a season, [6] the temperature (C), [7] the days as a
    // fraction (day + hour / 24: what grows by the days reads it); set the day, the days a season (0: kept) and the hour;
    // skip hours (sleep: the days jump, the crops grow them at once)
    void (*calendar_get)(float out[8]);
    void (*calendar_set)(float day, float days_per_season, float hour);
    void (*calendar_skip)(float hours);
    // (S17) the regional weather at (x, y) (Q27.6: on when a Rain actor's Regional Weather is): out[0] rain (mm/h), [1]
    // clouds (0-1), [2] wind (m/s); false: no regional weather (the plugin's own then)
    bool (*weather_at)(float x, float y, float out[4]);
    // (N10) bulk cargo in a vehicle's Bin part: pour kg of a material (RE_CARGO_) at a world point over it (not over it: none taken; NULL:
    // its middle; the kg it took: another material in it or full, less); its state into out: [0] kg, [1] capacity (kg), [2]
    // fill (0-1), [3] material (-1 empty), [4] mean level (cm), [5] peak (cm), [6] unloading, [7] flowing out (kg/s);
    // unload through its outlet (open; kg/s, 0: the part's Rate) into a bin under it or onto the ground (a heap); a
    // material's name; the heaps on the ground: the mass (kg) within radius cm of (x, y) of a material (-1: any)
    float (*bin_add)(uint32_t vehicle, int material, float kg, const float at[3]);
    bool (*bin_info)(uint32_t vehicle, float out[8]);
    bool (*bin_unload)(uint32_t vehicle, bool open, float rate);
    const char* (*cargo_name)(int material);
    float (*heap_mass)(float x, float y, float radius, int material);
    // (S2) the plugin's own Content folder on disk (to read its data files with fopen: content_path is the Content
    // Browser's /Content/Plugins/<plugin>); "": none
    const char* (*content_dir)(const char* plugin);
    // (N5, lote 3 fazenda; appended: a plugin built before still loads) a vehicle's parts while playing: how many; one's
    // state into out: [0] kind (RE_VPART_), [1] health 0-1 (0 broken), [2] taken off, [3] broken, [4] meters rolled or
    // dragged, [5] work kJ, [6] hours running, [7] load now (1 nominal); its name; its index by name (-1); its health set;
    // its use from 0; taken off (the loose actor with physics it became; 0 none); a spare of it at a place (a new loose
    // actor); put back (the loose actor or a spare, destroyed; 0 none) at a health; where it sits now (world cm); its
    // mass (kg); the engine's power scale (S10: 1 full, a derate, 0 stalls), its power now (kW) and on / off
    uint32_t (*part_count)(uint32_t vehicle);
    bool (*part_state)(uint32_t vehicle, int part, float out[8]);
    const char* (*part_name)(uint32_t vehicle, int part);
    int (*part_index)(uint32_t vehicle, const char* name);
    void (*part_set_health)(uint32_t vehicle, int part, float health);
    void (*part_reset_use)(uint32_t vehicle, int part);
    uint32_t (*part_detach)(uint32_t vehicle, int part);
    uint32_t (*part_spare)(uint32_t vehicle, int part, const float at[3]);
    bool (*part_attach)(uint32_t vehicle, int part, uint32_t piece, float health);
    bool (*part_pos)(uint32_t vehicle, int part, float out[3]);
    float (*part_mass)(uint32_t vehicle, int part);
    void (*vehicle_power_scale)(uint32_t vehicle, float scale);
    float (*vehicle_engine_kw)(uint32_t vehicle);
    void (*vehicle_engine)(uint32_t vehicle, bool on);
    // (S11) a lift: the vehicle held still, rise cm up (its wheels free), or let go; held and how high now (false: not held)
    void (*vehicle_hold)(uint32_t vehicle, bool on, float rise_cm);
    bool (*vehicle_held)(uint32_t vehicle, float* rise_cm);
    // (S18) the cab view (the driver's eye at seat, cm in the vehicle; free look); the vehicle the player drives (0 none)
    void (*vehicle_cab_view)(uint32_t vehicle, bool on, const float seat[3]);
    uint32_t (*vehicle_driven)(void);
    // (S18) a Widget Component's widget (N7: an actor showing a Widget Blueprint) set from the plugin: a named element's
    // text, a Progress Bar's percent (0-1); a Button named element clicked since the last ask (true once)
    bool (*widget_text)(uint32_t actor, const char* element, const char* text);
    bool (*widget_percent)(uint32_t actor, const char* element, float percent);
    bool (*widget_clicked)(uint32_t actor, const char* element);
    // (lote 3 terror: N9, T7, T14, T11, T13) shapeshifting (N9: the actor's Skeletal Mesh by name or "/Content/..." path, a
    // material over it ("": its own), blended over blend s, its size grown from the old one's; copy: another actor's
    // form and voice; state: -1 none, else the blend's progress 0-1); an actor's voice (a sound by name and its pitch)
    bool (*shapeshift)(uint32_t actor, const char* mesh, const char* material, float blend, bool morph_size);
    bool (*shapeshift_copy)(uint32_t actor, uint32_t from, float blend);
    float (*shapeshift_state)(uint32_t actor);
    void (*voice_set)(uint32_t actor, const char* sound, float pitch);
    uint32_t (*voice_play)(uint32_t actor, float volume);
    void (*voice_copy)(uint32_t dst, uint32_t src);
    // the AI's move to a place (speed cm/s: its Character's walk speed; false: no AI agent), stopped
    bool (*ai_move_to)(uint32_t actor, const float at[3], float speed);
    void (*ai_stop)(uint32_t actor);
    // a Spline actor's curve: the place at distance cm along it and its length; the distance of the point nearest p
    bool (*spline_sample)(uint32_t actor, const float distance, float pos[3], float* length);
    float (*spline_closest)(uint32_t actor, const float p[3]);
    // servo steps: the actor's animation in steps_per_second steps (0: smooth), stall the chance a step hangs; its steps so
    // far. The emission of its parts whose name has part ("": all; a Skeletal Mesh's parts are named by their bones)
    uint32_t (*anim_step)(uint32_t actor, float steps_per_second, float stall);
    bool (*actor_emissive)(uint32_t actor, const char* part, const float rgb[3]);
    // (lote 4 fazenda: S12-S15, S31, S8) actors made and removed while playing: a Static Mesh by its "/Content/..." path
    // ("" or NULL: the basic shape, RE_SHAPE_), at a place, turned (pitch, yaw, roll degrees), scaled, colored (linear
    // RGB; NULL grey), a rigid body of mass kg (0: it stands still and blocks, a wall; below 0: seen only, nothing collides
    // with it: a line on the map), named (its id; 0 failed);
    // destroyed; its rotation read and set; its color set (a vehicle's: all but its wheels)
    uint32_t (*actor_spawn)(const char* mesh, int shape, const float at[3], const float rot[3], const float scale[3], const float rgb[3], float mass, const char* name);
    bool (*actor_destroy)(uint32_t actor);
    bool (*actor_rotation)(uint32_t actor, float rot[3]);
    bool (*actor_set_rotation)(uint32_t actor, const float rot[3]);
    bool (*actor_set_color)(uint32_t actor, const float rgb[3]);
    // a vehicle made from its .rvehicle ("/Content/...") at a place facing yaw (its id; 0 none); a bin's cargo taken out
    // (kg: what it took); a heap's (within radius cm of x, y, a material or -1 any: what it took); a vehicle's tires (grip
    // on the ground, width: wider sinks less) and ballast (kg)
    uint32_t (*vehicle_spawn)(const char* vpath, const float at[3], float yaw, const char* name);
    float (*bin_take)(uint32_t vehicle, float kg);
    float (*heap_take)(float x, float y, float radius, int material, float kg);
    void (*vehicle_tires)(uint32_t vehicle, float grip, float width);
    void (*vehicle_ballast)(uint32_t vehicle, float kg);
    // (lote 4 terror: T10, T12, T16, T20, T22, T25) the local lights' light at a point (lux: point, spot, rect lights by
    // their candela and distance, cones and attenuation radius; not the sun nor the sky, not the shadows); the light
    // actors within radius cm; a light's color (linear rgb)
    float (*light_level)(const float at[3]);
    uint32_t (*lights_in)(const float at[3], float radius, uint32_t* out, uint32_t cap);
    bool (*light_color)(uint32_t actor, const float rgb[3]);
    // the AI's sight: an actor with tag seen only within scale x the agents' sight radius (0: never; Player.Hidden is 0)
    bool (*ai_sight_rule)(const char* tag, float scale);
    // a Character launched (its velocity set, cm/s: a swing, a pull)
    bool (*character_launch)(uint32_t actor, const float velocity[3]);
    // the player's view leaning (right and up cm along its axes, roll degrees; 0 0 0 off); a closed door held ajar (amount
    // 0-1 of its opening; 0 shut) and how open a door is now
    void (*view_lean)(float right, float up, float roll);
    bool (*device_peek)(uint32_t device, float amount);
    float (*device_amount)(uint32_t device);
    // (lote 5-6 terror: T18, T19, T26, T27) an actor's inventory slot: its item's name into name (count; 0 empty, -1 past
    // its slots); items into it (how many went in); the progress saved to a slot (Save Progress, its display name);
    // damage through the Health component (its type, the instigator: the damage taken), its health (and max), a revive;
    // a bone's (or socket's) place, a bone hidden with the ones below it; a Character's walk speed; a voice chat
    // talker's pawn (its voice heard there) and its volume (0-1: the proximity)
    int (*inventory_slot)(uint32_t actor, int slot, char* name, uint32_t cap);
    int (*inventory_add)(uint32_t actor, const char* item, int count);
    bool (*progress_save)(const char* slot, const char* display);
    float (*apply_damage)(uint32_t actor, float amount, const char* type, uint32_t instigator);
    float (*health)(uint32_t actor, float* max_health);
    bool (*revive)(uint32_t actor, float health);
    bool (*bone_location)(uint32_t actor, const char* bone, float out[3]);
    bool (*hide_bone)(uint32_t actor, const char* bone, bool hide);
    bool (*character_speed)(uint32_t actor, float speed);
    void (*voice_talker)(int talker, uint32_t pawn, float volume);
    // (lote 5 fazenda, builder-advanced) a vehicle's steering (-1..1) and throttle (0..1; below 0 the brake) held over
    // its driver's while override (false: its controls back: an autopilot); a force (N, world) at a point (world cm) on its
    // chassis this frame (a winch, a tow; false: not a vehicle in play)
    void (*vehicle_steer)(uint32_t vehicle, float steer, float throttle, bool override);
    bool (*vehicle_force)(uint32_t vehicle, const float force_n[3], const float at[3]);
    // (lote 5 fazenda: N14, S19) the driver's input: a key held ("C", "Left Shift": 1 or 0), an Input Action's value, the
    // wheel's ("Wheel Steer" -1..1, "Wheel Throttle" / "Wheel Brake" / "Wheel Clutch" 0..1, "Wheel Gear" -1..7, "Wheel
    // Present"); a vehicle's manual gearbox on, its clutch (0 engaged .. 1 pressed; below 0: the automatic slip again),
    // its gear (-1 reverse, 0 neutral); its drivetrain into out: [0] manual, [1] clutch, [2] stalled, [3] idle rpm, [4] max
    // rpm, [5] gears, [6] the engine on, [7] speed km/h (false: not a vehicle in play)
    float (*input_value)(const char* name);
    void (*vehicle_manual)(uint32_t vehicle, bool on);
    void (*vehicle_clutch)(uint32_t vehicle, float pedal);
    void (*vehicle_shift)(uint32_t vehicle, int gear);
    bool (*vehicle_drivetrain)(uint32_t vehicle, float out[8]);
    // (N15, S29) an actor's dirt and mud (0 clean .. 1 caked; its parts and components with it: drawn in play), and read
    // back into out ([0] dirt, [1] mud; false: clean)
    bool (*actor_dirt)(uint32_t actor, float dirt, float mud);
    bool (*actor_dirt_get)(uint32_t actor, float out[2]);
    // (lote 6 fazenda, builder-basic: S21, S23) the roads (the traffic's: Spline actors with Road Lanes) while playing: the
    // lane nearest pos going heading's way (deg) into out: [0] its speed limit km/h, [1] cm right of its middle, [2] cm to
    // its stop line (< 0: past it), [3] its signal (1 green, 0 red, -1 none), [4] 1 against its way, [5] its road, [6] cm
    // from it (false: no roads); the shortest way along the lanes from a to b: up to cap points into pts (the lanes' ends,
    // b last; 0: none) and its length (cm)
    bool (*road_info)(const float pos[3], float heading_deg, float out[8]);
    uint32_t (*road_route)(const float a[3], const float b[3], float (*pts)[3], uint32_t cap, float* length);
    // (N27, N28, builder-basic) the actor's Camera to a preset (camera_preset.h: "Game", "Cinematic", "Drone"; focus_cm > 0
    // kept as the focus); a Local Fog Volume on the actor (added when it has none): in[0] density (1/m), [1] height
    // falloff, [2] edge falloff, [3] the drifting noise (0-1), [4] its size (cm), [5..7] albedo (< 0: kept); its values
    // into out the same way (false: no such actor, no fog volume)
    bool (*camera_preset)(uint32_t actor, const char* preset, float focus_cm);
    bool (*fog_volume_set)(uint32_t actor, const float in[8]);
    bool (*fog_volume_get)(uint32_t actor, float out[8]);
    // (N22, builder-basic) the work's dust: a carrier (0: a new one, an actor with no mesh nor collision; its id returned,
    // 0: failed) moved to at, turned to yaw (deg), playing kind RE_DUST_ at rate (0: stopped; particles: a share of the
    // system's spawn; the cloud: its density 1/m), tinted rgb (NULL: kept). The dust's particles are shadowed by the sun's
    // and the clouds' and scatter forward; the cloud is a Local Fog Volume 9 x 6 x 3.5 m in the volumetric fog (only
    // when the level has a volumetric Exponential Height Fog: else its density stays 0)
    uint32_t (*work_dust)(uint32_t carrier, int kind, const float at[3], float yaw, float rate, const float rgb[3]);
    // (2026-11-27, chuva no solo; appended: a plugin built before still loads) how fast a soil (RE_SOIL_) dries after the
    // rain, x its default (loam 1, clay 0.5, sand 2.5, peat 0.4, gravel 3; 0.05..10); false: no such soil. ground_sample's
    // out[2] (moisture) already has the rain in it (ground_field.h "Rain on the soil")
    bool (*ground_soil_dry)(int soil, float factor);
    // (N29, appended: a plugin built before still loads) a crop kind's (0-15) field edge: in/out [0] width (cm, 0 off ..
    // 300), [1] sparse (0-1), [2] height at the outline (0.1-1), [3] weeds (0-1), [4] jag (cm), [5] jag scale (cm) (the
    // engine's crops.h CropEdge, clamped); the stages that bound a field (bit per RE_STAGE_; -1: kept). False: no such kind
    bool (*crop_edge_set)(int kind, const float in[6], int outside_mask);
    bool (*crop_edge_get)(int kind, float out[6]);
    // (C1 / N11 co-op, appended: a plugin built before still loads; NULL on an older engine) where this machine stands:
    // 0 alone, 1 the server (or a listen server's host), 2 a client: on a client a plugin makes no decisions of its own
    // (an animatronic's dice, a timer's end) and drives its actors from the state it gets. A component's state per actor
    // for the clients: write (the server, at rate_hz, 0: the project's) puts at most bytes_max (<= 64) bytes, read (a
    // client) gets them; both on the game thread, no allocation in them. Registered at init (the same order on every
    // machine); false: 16 already, a bad size, the name taken. The engine copies the strings; user stays the plugin's
    int (*net_role)(void);
    bool (*net_state_add)(const char* plugin, const char* component, uint32_t bytes_max, float rate_hz,
                          uint32_t (*write)(uint32_t actor, void* buf, uint32_t cap, void* user),
                          void (*read)(uint32_t actor, const void* buf, uint32_t n, void* user), void* user);
    // (C4 conveyors, appended: a plugin built before still loads; NULL on an older engine: check before calling)
    // Moving surfaces (physics.h physics_set_surface_motion): a still actor's collider (a Static Mesh that does not
    // simulate, or one actor_spawn made with mass 0) drags what rests on it as if its top moved at
    // v(p) = lin + ang x (p - pivot) (world: lin cm/s; ang deg/s around pivot, cm): a belt (lin along it), a turn (ang
    // around its center), a ramp (lin along its slope). The bodies go only through the contacts' friction (their Physical
    // Materials): never moved nor teleported by it, they slip, tip, fall off its edges and its end, are pushed off. Only
    // contacts on its top count (normal within 60 degrees of the actor's own up). lin and ang NULL (or zero): still.
    // Applied from the next physics step; it wakes the bodies over it. False: no actor, it simulates, no collider.
    //   Owner: the engine copies the values (physics.c's fixed table, PHYS_SURFACES_MAX); kept until changed or Play ends.
    bool (*surface_motion)(uint32_t actor, const float lin[3], const float ang_deg_s[3], const float pivot[3]);
    // The bodies (Simulate Physics) touching that surface on its top in the last physics step: their count (all of
    // them, even past cap); their ids into out up to cap (the caller's array; the plugin's own, no allocation)
    uint32_t (*surface_riders)(uint32_t actor, uint32_t* out, uint32_t cap);
    // A body held (a stopper pin: the moving surfaces do not drag it, they slide under it; it still collides, falls, is
    // pushed and queues what comes behind); hold false: dragged again (it wakes). False: not a body in play
    bool (*surface_hold)(uint32_t actor, bool hold);
    // A body's (or a Character's) linear velocity, cm/s, world (false: not moving by physics nor a Character)
    bool (*actor_velocity)(uint32_t actor, float out[3]);
    // Simulate Physics on or off while playing (Set Simulate Physics). Off: out of the physics step, nothing collides
    // with it, kept where it is set (a machine holds it); on: back at its place, at rest, awake (physics_impulse then
    // gives it a velocity). Not a teleport of a body in motion: the caller moves it only while off
    bool (*actor_simulate)(uint32_t actor, bool on);
    // The actor's Blueprint class (its asset's name, "BP_Crate"); "" for a plain actor or none. Valid until the next call
    const char* (*actor_class)(uint32_t actor);
    // A tooltip for one field of a plugin component (the Details show it on the field; TR() translates it as every
    // other text: the English is the key). After add_component. False: no such component or field, too long (> 159)
    bool (*component_tip)(const char* plugin, const char* component, const char* field, const char* tooltip);
} RePluginApi;
enum { RE_SHAPE_CUBE = 0, RE_SHAPE_SPHERE, RE_SHAPE_CYLINDER, RE_SHAPE_CONE, RE_SHAPE_PLANE }; // (lote 4 fazenda: actor_spawn's; components.h BasicShape)
// (N5) part_state's kinds (the engine's VehPartKind: the same numbers)
enum { RE_VPART_WHEEL = 0, RE_VPART_ENGINE, RE_VPART_GEARBOX, RE_VPART_DIFFERENTIAL, RE_VPART_HINGE, RE_VPART_SLIDER, RE_VPART_PISTON,
       RE_VPART_GEAR, RE_VPART_PROPELLER, RE_VPART_WING, RE_VPART_ROTOR, RE_VPART_FLOAT, RE_VPART_BOGIE, RE_VPART_HITCH, RE_VPART_TOOL, RE_VPART_BIN };

// (N2) ground_brush's operations, the soils and the stages (the engine's ground_field.h: the same numbers)
enum { RE_GROUND_PLOW = 0, RE_GROUND_HARROW, RE_GROUND_SEED, RE_GROUND_COMPACT, RE_GROUND_RUT, RE_GROUND_WET, RE_GROUND_DRY,
       RE_GROUND_FERTILIZE, RE_GROUND_LEVEL, RE_GROUND_SET_STAGE, RE_GROUND_SET_TYPE, RE_GROUND_RESET, RE_GROUND_DIG,
       RE_GROUND_STAGE_IF, RE_GROUND_SET_KIND, RE_GROUND_SUBSOIL, // (STAGE_IF: value = from + to * 16; SET_KIND: the crop's kind 0-15, S2; SUBSOIL: depth cm)
       RE_GROUND_LODGE, RE_GROUND_WINDROW }; // ((N21) LODGE: the standing plants laid along dir by strength; WINDROW: value 0 straw laid
                                             // on harvested cells, a ridge across the brush, value 1 taken: ground_field.h GF_OP_LODGE / GF_OP_WINDROW)
enum { RE_CARGO_GRAIN = 0, RE_CARGO_SILAGE, RE_CARGO_MANURE, RE_CARGO_SOIL, RE_CARGO_GRAVEL, RE_CARGO_COUNT }; // (N10: vehicle.h CARGO_)
enum { RE_DUST_PARTICLES = 0, RE_DUST_CLODS, RE_DUST_CLOUD }; // (N22: work_dust's kinds)
enum { RE_SOIL_LOAM = 0, RE_SOIL_CLAY, RE_SOIL_SAND, RE_SOIL_PEAT, RE_SOIL_GRAVEL };
enum { RE_STAGE_RAW = 0, RE_STAGE_PLOWED, RE_STAGE_HARROWED, RE_STAGE_SEEDED, RE_STAGE_SPROUTED, RE_STAGE_GROWING, RE_STAGE_RIPE, RE_STAGE_HARVESTED,
       RE_STAGE_MULCHED, RE_STAGE_WEEDY };

// (version 2) A pin's value read as a string (string, name, object: valid during the call), an actor's id
static inline const char* re_value_string(const RePluginValue* v) {
    const char* s = 0;
    for (unsigned i = 0; i < sizeof s; i++) ((unsigned char*)&s)[i] = ((const unsigned char*)v->v)[i];
    return s ? s : "";
}
static inline uint32_t re_value_actor(const RePluginValue* v) {
    uint32_t e = 0;
    for (unsigned i = 0; i < 4; i++) ((unsigned char*)&e)[i] = ((const unsigned char*)v->v)[i];
    return e;
}
static inline void re_value_set_actor(RePluginValue* v, uint32_t actor) {
    for (unsigned i = 0; i < 4; i++) ((unsigned char*)v->v)[i] = ((const unsigned char*)&actor)[i];
}

// What the DLL exports:
//   RE_PLUGIN_EXPORT int re_plugin_init(const RePluginApi* api);   // 0: loaded; else the plugin is reported as failed
//   RE_PLUGIN_EXPORT void re_plugin_shutdown(void);                 // (optional) at exit
typedef int (*RePluginInitFn)(const RePluginApi* api);
typedef void (*RePluginShutdownFn)(void);
