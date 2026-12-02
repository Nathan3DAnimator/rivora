// Plugins (B14c, notas-dev/editor.md "Plugins"), as Unreal's: native DLLs that add Blueprint nodes, a tick and menu
// items through plugin_api.h. Found in <project>/Plugins/<Name>/plugin.json and <engine>/Plugins/<Name>/plugin.json;
// enabled per project (Edit > Plugins; <project>/Config/Plugins.ini; a change counts at the next start, as Unreal's).
// A plugin's crash in one of its functions (an access violation) disables it instead of taking the editor down.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "plugin_api.h"

struct World;

#define PLUGINS_MAX 160 // (was 96: the registry filled up and Net Stats, the last built-in, was left out; the v2 tables are sized by it)
#define PLUGIN_FN_MAX 256

typedef struct PluginInfo {
    char name[48], friendly[64], version[24], author[64], category[48];
    char icon[48];          // (2026-11-25) plugin.json's Icon: one of the engine's icons by name ("brush", "camera"...); "": its category's
    char description[512];  // ((lote 3 fazenda) 300 cut the long ones: their translation not found)
    char dir[700];          // its folder
    char module[64];        // the DLL's name (no extension)
    bool project;           // the project's (else the engine's)
    bool enabled;           // to load (Config/Plugins.ini, else its EnabledByDefault)
    bool enabled_at_start;  // as it was when loaded (a change waits for a restart)
    bool loaded;            // its DLL loaded and its init returned 0
    bool faulted;           // one of its functions crashed: its nodes return zeros from then on
    bool unloaded;          // (2026-11-25) a project's plugin whose project was closed: nothing of it registered, its slot
                            // free for the next (its index kept: the built-ins keep theirs). Its DLL stays mapped
    bool builtin;           // part of the engine (no DLL): on and off at once, no restart (the Gameplay Framework, the editor's kit)
    bool builtin_default;   // a built-in's state when Plugins.ini doesn't say
    char error[200];        // why it isn't loaded
    uint32_t nfuncs, nticks, nmenus;
    double load_ms;
    void* dll;
    RePluginShutdownFn shutdown;
} PluginInfo;

typedef struct PluginFn {
    char name[48];          // the node's title (and, without spaces, the scripts' function)
    char category[80];      // "Plugins|<its category>"
    char tooltip[240];
    char pins[300];         // its pins (plugin_api.h's spec)
    bool pure;
    uint8_t nin, nout;
    uint8_t plugin;         // PluginInfo index
    RePluginFn fn;
    void* user;
    uint8_t in_type[8], out_type[4]; // (N1) PLUGIN_PT_ of each input and output
} PluginFn;

// (N1) A pin's type in a plugin's spec
enum { PLUGIN_PT_FLOAT = 0, PLUGIN_PT_INT, PLUGIN_PT_BOOL, PLUGIN_PT_VECTOR, PLUGIN_PT_ROTATOR, PLUGIN_PT_COLOR, PLUGIN_PT_STRING,
       PLUGIN_PT_NAME, PLUGIN_PT_ACTOR, PLUGIN_PT_OBJECT, PLUGIN_PT_COUNT };
#define PLUGIN_EVENT_MAX 128
#define PLUGIN_COMP_MAX 128
#define PLUGIN_COMP_FIELDS 11 // (a CBlueprint's 12 overrides, the first's pad holding the component's type)
#define PLUGIN_CHUNK_MAX 64
typedef struct PluginEvent {
    char name[48], category[80], tooltip[240], pins[300];
    uint8_t nout, out_type[8], plugin;
} PluginEvent;
typedef struct PluginCompField {
    char name[32];
    uint8_t type;           // PLUGIN_PT_ (float, int, bool, vector, string, actor)
    float def[4];
    char text[56];          // a string's default
    uint32_t hash;
    char tip[160];          // (C4) its tooltip in English (plugin_api.h component_tip; the Details show TR(tip); "": the
                            // component's). Owner: this registry's static array (V2.comp), set at the plugin's init, kept
                            // until plugins_shutdown or the project's plugin unloaded
} PluginCompField;
typedef struct PluginComp {
    char name[48], category[80], tooltip[240];
    uint32_t hash;          // (its name's: the instances' CBlueprint ov[0].pad)
    PluginCompField f[PLUGIN_COMP_FIELDS];
    uint8_t nfields, plugin;
} PluginComp;
typedef struct PluginChunk {
    char tag[5];
    uint8_t plugin;
    uint32_t (*write)(void* buf, uint32_t cap, void* user);
    void (*read)(const void* buf, uint32_t n, void* user);
    void* user;
} PluginChunk;

// At startup (the editor: before the Blueprints and scripts compile; the game: before its level): every plugin found
// under the folders (project_dir may be NULL), the enabled ones loaded
void plugins_init(const char* project_dir, bool editor);
void plugins_shutdown(void);
void plugins_set_world(struct World* w);              // (the actors' count for the plugins)
void plugins_set_status(void (*fn)(const char* text)); // (the editor's status bar)
void plugins_tick(float dt, bool playing);            // each frame: their ticks
void plugin_test_net_role(int role); // (C4 test) what the plugins' net_role reports (0 alone, 1 server, 2 client); -1: the real one
void plugins_tick_stats(double* ms, uint32_t* frames, bool reset); // (lote 2 terror) the ticks' CPU ms summed over frames

// (2026-11-10) the built-in Gameplay Framework (the game modules: Health, Inventory, Interaction, Pause Menu and
// Options, Save Progress, Dialogue, Quests, Game Rules, Abilities, HUD): Edit > Plugins turns it off and on for the
// project. Off: its nodes, components, actors and assets leave the menus, and Play makes nothing on its own (the
// player's Interactor, the HUD, the pause menu's key)
#define PLUGIN_GAMEPLAY "GameplayFramework"
bool plugins_gameplay_enabled(void);
// (2026-11-25, item 18) Another built-in plugin (the editor's kit, plugin_kit.h): listed with the others, on and off at
// once, its state in Config/Plugins.ini (else on_default). Its index (-1: full); called again with the same name: the same
int plugins_add_builtin(const char* name, const char* friendly, const char* category, const char* icon, const char* author,
                        const char* description, bool on_default);
bool plugins_builtin_on(int index); // a built-in plugin's state now (false: no such index)

uint32_t plugin_count(void);
const PluginInfo* plugin_at(uint32_t i);
void plugin_set_enabled(uint32_t i, bool enabled);    // saved in Config/Plugins.ini (counts at the next start)
uint32_t plugin_fn_count(void);
const PluginFn* plugin_fn_at(uint32_t i);
int plugin_fn_find(const char* name);                 // -1: none (a node's text)
// A node's call: in[nin] -> out[nout] (zeroed first). False: no such function, or its plugin faulted (outputs zero)
bool plugin_fn_call(int fn, const float (*in)[4], uint32_t nin, float (*out)[4], uint32_t nout);
// The editor's Tools > Plugins items (the label, run on a click)
uint32_t plugin_menu_count(void);
const char* plugin_menu_label(uint32_t i);
void plugin_menu_run(uint32_t i);

// Edit > Plugins (plugins_ui.c): the list as Unreal's (enable, details, the nodes each adds), New Plugin...
void plugins_window(bool* open);
bool plugins_icons_check(void); // (2026-11-26) the test plugin_icons: each of ours its own icon, never its category's
// (N1) the Details (plugins_ui.c): the actor's plugin components and their fields; the Add menu's entries. before: the
// editor's Undo snapshot, called before a component is added or removed
bool plugin_comps_details(struct World* w, uint32_t actor, void (*before)(void* u), void* u);
// (2026-11-26) find: only the names with it (empty: all); header: a title over them when any shows; *shown: how many
bool plugin_comps_add_menu(struct World* w, uint32_t actor, void (*before)(void* u), void* u, const char* find, const char* header, int* shown);
// (--plugin-test) the example plugin loaded, its nodes in Blueprints and scripts; 0: passed
int plugins_selftest_report(void);
// A new plugin's folder from the template (Source/<Name>.c, plugin.json, build.bat); false with the reason in err
bool plugin_create(const char* project_dir, const char* name, char* err, size_t err_cap);
bool plugin_create_ex(const char* project_dir, const char* name, bool cpp, char* err, size_t err_cap); // (2026-11-25) cpp: in C++ (plugin_api.hpp)
// A node's pins (the engine's spec: exec first when callable, the inputs, Exec out, the outputs); "" when unknown
void plugin_fn_spec(int fn, bool exec, char* out, size_t cap);
// (N1) the plugin API v2's registries (plugins_v2.inc)
bool plugin_fn_call_v(int fn, const RePluginValue* in, uint32_t nin, RePluginValue* out, uint32_t nout); // strings and actors as the API's values
uint32_t plugin_event_count(void);
const PluginEvent* plugin_event_at(uint32_t i);
int plugin_event_find(const char* name);
void plugin_event_spec(int ei, char* out, size_t cap); // its node's pins: o:exec: then its outputs
// the Graphs' side of an event (bp_vm.c): runs the Blueprints' event nodes of that name (actor 0: all)
void plugins_set_event_hook(void (*fn)(const PluginEvent* ev, uint32_t actor, const RePluginValue* values, uint32_t n));
uint32_t plugin_comp_count(void);
bool plugin_comp_register(const char* plugin, const char* name, const char* category, const char* tooltip, const char* fields); // (net_coop_test.c)
const PluginComp* plugin_comp_at(uint32_t i);
int plugin_comp_find(const char* name);
int plugin_comp_type(struct World* w, uint32_t entity);                 // a plugin component's index (-1: not one)
uint32_t plugin_comp_of(struct World* w, uint32_t actor, int comp);     // the actor's (0: none)
uint32_t plugin_comp_add(struct World* w, uint32_t actor, int comp);    // a new one on the actor (its defaults); 0: no room
int plugin_comp_field(const PluginComp* c, const char* field);          // -1: none
// (S1-S6) a field of an actor's plugin component set as the API sets it (the tests); a string into a pin's value
bool plugin_comp_set(struct World* w, uint32_t actor, const char* component, const char* field, const RePluginValue* value);
bool plugin_comp_get(struct World* w, uint32_t actor, const char* component, const char* field, RePluginValue* out); // (lote 2 terror)
void plugin_value_string(RePluginValue* out, const char* text);
uint32_t plugin_comps_copy(struct World* w, uint32_t src, uint32_t dst); // (Ctrl+D) src's plugin components onto dst, fields kept; the count
uint32_t plugin_comps_pack(struct World* w, uint32_t actor, uint8_t* out, uint32_t cap); // (Ctrl+C) its plugin components as bytes (out NULL: the size)
uint32_t plugin_comps_unpack(struct World* w, uint32_t actor, const uint8_t* in, uint32_t n); // (Ctrl+V) onto actor; the bytes read
uint32_t plugin_chunk_count(void);
const PluginChunk* plugin_chunk_at(uint32_t i);
const char* plugin_content_vpath(const char* plugin);                   // "/Content/Plugins/<Name>" ("": none)
int plugins_v2_selftest(struct World* w);                               // --plugins-v2-test: failures
void plugins_set_content_root(const char* content_dir);                // (the editor: its Content folder; the plugins' Content linked in it)
uint32_t plugins_load_folder(const char* root, bool project); // the plugins under root not yet known, loaded (the tests)
// (S18) widget_world.c hands the plugins its lookup of an actor's widget instance (the plugins' widget_text and the rest)
void plugins_widget_hook(uint32_t (*fn)(struct World* w, uint32_t actor)); // (an Entity is a uint32_t)
