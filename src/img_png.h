// (lote 3, Linux) A PNG decoder of our own (img_png.c) for the platforms without a system image decoder.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// RGBA8 (straight alpha), w x h; NULL: not a PNG it reads (interlaced, damaged). The caller frees it
uint8_t* img_png_rgba(const void* data, size_t n, uint32_t* w, uint32_t* h);
// A 16-bit gray (a heightmap: the first channel, or RGB's mean); NULL: not one
uint16_t* img_png_gray16(const void* data, size_t n, uint32_t* w, uint32_t* h);
