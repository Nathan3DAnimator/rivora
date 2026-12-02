// (2026-11-23, the user: "a texture opened: RGB / non-color / linear, its quality; imported, set by itself from its name")
// A texture's own settings (Unreal's Texture asset, simpler), in a hidden file beside it (".<file>.rtex", as the
// meshes' ".<mesh>.mat"): its color space, the largest size the materials read it at, its compression, its filter and
// its wrap. With no file they come from its name (Roughness, Metallic, AO, Height, Opacity: Linear; Normal: Normal Map;
// the rest sRGB). The Image Texture nodes made with it take them; the material bakes read it at its size and compression.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { TEXC_SRGB = 0, TEXC_LINEAR, TEXC_NORMAL, TEXC_COUNT };       // color space: color, data (Non-Color), a normal map
// compression: BC7 (color, a quarter of the memory), none, BC5 (two channels: a normal map, its B rebuilt; a quarter),
// BC4 (one channel: roughness, AO, height, a mask; an eighth). The values are the file's order (BC5/BC4: version 2)
enum { TEXZ_BC7 = 0, TEXZ_NONE, TEXZ_BC5, TEXZ_BC4, TEXZ_COUNT };
// (2026-11-26, Q23-6) Unreal's Texture Group: what it is for. UI: no mips (read at its size), never compressed by default
enum { TEXG_WORLD = 0, TEXG_WORLD_NORMAL, TEXG_CHARACTER, TEXG_WEAPON, TEXG_VEHICLE, TEXG_EFFECTS, TEXG_UI, TEXG_SKYBOX, TEXG_COUNT };
extern const char* const g_tex_group_names[TEXG_COUNT];
extern const char* const g_tex_compression_names[TEXZ_COUNT];
typedef struct TexSettings {
    uint8_t color;        // TEXC_*
    uint8_t compression;  // TEXZ_*
    uint8_t filter;       // the Image Texture node's interpolation (0 Linear, 1 Closest)
    uint8_t wrap;         // its extension (0 Repeat, 1 Extend, 2 Clip, 3 Mirror)
    uint16_t max_size;    // the largest side the materials read it at (0: as it is)
    bool saved;           // from its file (false: from its name)
    uint8_t no_mips;      // (version 2) 1: its top level only (Unreal's "NoMipmaps": a UI picture read 1:1)
    uint8_t group;        // (version 2) TEXG_*
} TexSettings;

// path: a disk path or a "/Content/..." one (under mat_root). Always fills out (its file's, else by its name)
void tex_settings_get(const char* path, TexSettings* out);
bool tex_settings_save(const char* path, const TexSettings* s);
void tex_settings_by_name(const char* path, TexSettings* out); // (what its name says)
struct MatNode;
void tex_settings_to_node(const char* path, struct MatNode* n); // an Image Texture node's color space, filter, wrap from them
// the GPU memory the materials read it with, in bytes (its size after Max Size, the format, the mips a third more)
double tex_settings_bytes(const TexSettings* s, uint32_t w, uint32_t h);
// (Q23-6) the file's text and back (the test checks a version 1 file opens as before)
int tex_settings_format(const TexSettings* s, char* out, int cap);
bool tex_settings_parse(const char* text, size_t n, TexSettings* out);
