// (2026-11-23) A texture's own settings (tex_settings.h)
#include "tex_settings.h"

#include "io_json.h"
#include "material.h"
#include "platform.h"
#include "platform_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IMAGE_COLORSPACE_SRGB 0 // (the Image Texture node's, shaders/tl/kernel_svm_types.h)
#define IMAGE_COLORSPACE_NONCOLOR 1

// the disk path of a "/Content/..." one, else as it is
static void tex_disk(const char* path, char* out, size_t cap) {
    const char* root = mat_root();
    if (!strncmp(path, "/Content", 8) && root && root[0]) snprintf(out, cap, "%s%s", root, path + 8);
    else snprintf(out, cap, "%s", path);
}
// its hidden file: <folder>/.<name>.rtex
static void tex_side(const char* disk, char* out, size_t cap) {
    const char* bn = disk + strlen(disk);
    while (bn > disk && bn[-1] != '/' && bn[-1] != '\\') bn--;
    snprintf(out, cap, "%.*s.%s.rtex", (int)(bn - disk), disk, bn);
}

void tex_settings_by_name(const char* path, TexSettings* out) {
    memset(out, 0, sizeof *out);
    int slot = mat_map_slot(path, NULL, 0);
    if (slot == MAT_MAP_NORMAL || slot == MAT_MAP_NORMAL_DX) out->color = TEXC_NORMAL;
    else if (slot != MAT_MAP_NONE && slot != MAT_MAP_BASE && slot != MAT_MAP_EMIT) out->color = TEXC_LINEAR; // (data: roughness, metallic, ORM, AO, height, opacity, gloss)
    out->group = out->color == TEXC_NORMAL ? TEXG_WORLD_NORMAL : TEXG_WORLD;
}

const char* const g_tex_group_names[TEXG_COUNT] = { "World", "World Normal Map", "Character", "Weapon", "Vehicle", "Effects", "UI", "Skybox" };
const char* const g_tex_compression_names[TEXZ_COUNT] = { "BC7", "Uncompressed", "BC5 (Normal Map, 2 channels)", "BC4 (Grayscale, 1 channel)" };
static const char* const ZK[TEXZ_COUNT] = { "bc7", "none", "bc5", "bc4" };
static const char* const GK[TEXG_COUNT] = { "world", "world_normal", "character", "weapon", "vehicle", "effects", "ui", "skybox" };

// (2026-11-26, Q23-6) version 2: bc5 / bc4, "mips": false, "group". A version 1 file has none of them: as before
bool tex_settings_parse(const char* text, size_t n, TexSettings* out) {
    JsonDoc doc;
    if (!json_parse(text, n, &doc, NULL, 0)) return false;
    const char* c = json_get_str(&doc.root, "color", "");
    out->color = !strcmp(c, "linear") ? TEXC_LINEAR : !strcmp(c, "normal") ? TEXC_NORMAL : !strcmp(c, "srgb") ? TEXC_SRGB : out->color;
    const char* z = json_get_str(&doc.root, "compression", "bc7");
    out->compression = TEXZ_BC7;
    for (int k = 0; k < TEXZ_COUNT; k++)
        if (!strcmp(z, ZK[k])) out->compression = (uint8_t)k;
    out->filter = (uint8_t)json_get_num(&doc.root, "filter", 0) & 1;
    out->wrap = (uint8_t)json_get_num(&doc.root, "wrap", 0) & 3;
    double ms = json_get_num(&doc.root, "max_size", 0);
    out->max_size = (uint16_t)(ms > 0 && ms <= 16384 ? ms : 0);
    out->no_mips = json_get_num(&doc.root, "mips", 1) == 0;
    const char* g = json_get_str(&doc.root, "group", "");
    out->group = out->color == TEXC_NORMAL ? TEXG_WORLD_NORMAL : TEXG_WORLD;
    for (int k = 0; k < TEXG_COUNT; k++)
        if (!strcmp(g, GK[k])) out->group = (uint8_t)k;
    out->saved = true;
    json_free(&doc);
    return true;
}

int tex_settings_format(const TexSettings* s, char* out, int cap) {
    static const char* const C[TEXC_COUNT] = { "srgb", "linear", "normal" };
    return snprintf(out, (size_t)cap,
                    "{ \"version\": 2, \"color\": \"%s\", \"compression\": \"%s\", \"filter\": %d, \"wrap\": %d, \"max_size\": %d, "
                    "\"mips\": %d, \"group\": \"%s\" }\n",
                    C[s->color % TEXC_COUNT], ZK[s->compression % TEXZ_COUNT], s->filter, s->wrap, s->max_size, s->no_mips ? 0 : 1,
                    GK[s->group % TEXG_COUNT]);
}

void tex_settings_get(const char* path, TexSettings* out) {
    tex_settings_by_name(path ? path : "", out);
    if (!path || !path[0]) return;
    char disk[1100], side[1200];
    tex_disk(path, disk, sizeof disk);
    tex_side(disk, side, sizeof side);
    FILE* f = re_fopen(side, "rb");
    if (!f) return;
    char buf[1024];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    tex_settings_parse(buf, n, out);
}

bool tex_settings_save(const char* path, const TexSettings* s) {
    char disk[1100], side[1200], text[512];
    tex_disk(path, disk, sizeof disk);
    tex_side(disk, side, sizeof side);
    int n = tex_settings_format(s, text, sizeof text);
    FILE* f = re_fopen(side, "wb");
    if (!f) return false;
    bool ok = n > 0 && fwrite(text, 1, (size_t)n, f) == (size_t)n;
    return fclose(f) == 0 && ok;
}

double tex_settings_bytes(const TexSettings* s, uint32_t w, uint32_t h) {
    while (s->max_size && (w > s->max_size || h > s->max_size) && w > 1 && h > 1) w /= 2, h /= 2;
    double bpp = s->compression == TEXZ_NONE ? 4.0 : s->compression == TEXZ_BC4 ? 0.5 : 1.0; // (bytes a texel)
    return (double)w * h * bpp * (s->no_mips ? 1.0 : 4.0 / 3.0);
}

void tex_settings_to_node(const char* path, struct MatNode* n) {
    TexSettings s;
    tex_settings_get(path, &s);
    n->prop[0] = s.filter, n->prop[1] = s.wrap;
    n->prop[2] = s.color == TEXC_SRGB ? IMAGE_COLORSPACE_SRGB : IMAGE_COLORSPACE_NONCOLOR;
}
