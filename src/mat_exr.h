// (2026-11-26, Q23-6) OpenEXR read and written here (mat_exr.c): scanline files, HALF / FLOAT / UINT channels, the NONE,
// RLE, ZIPS and ZIP codecs. notas-dev/materiais.md "Asset de textura"
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// linear floats, `channels` (3: RGB, 4: RGBA, alpha 1 without an A) per pixel, top line first; malloc'd. NULL when it
// can't, *why then says why in English (a TR key: "OpenEXR compressed with PIZ isn't read...")
float* mat_exr_decode(const uint8_t* d, size_t n, uint32_t* w, uint32_t* h, int channels, const char** why);
const char* mat_exr_last_codec(void); // the codec a "%s" in *why names
// an RGBA float picture as an OpenEXR file in memory (malloc'd): half or float channels, compression 0 NONE, 1 RLE,
// 2 ZIPS, 3 ZIP
uint8_t* mat_exr_encode(const float* rgba, uint32_t w, uint32_t h, bool half, int compression, size_t* out_len);
