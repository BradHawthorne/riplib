/*
 * rip_icn.h — BGI putimage (.ICN) format parser for RIPlib
 *
 * RIPscrip's native icon format: 6-byte header + 4 EGA bitplanes
 * interleaved by row.  Converts to 8bpp palette indices (0-15).
 *
 * Copyright (c) 2026 SimVU (Brad Hawthorne)
 * Licensed under the MIT License.  See LICENSE.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Validate the header and all input rows before returning dimensions.
 * Both result pointers are required. */
bool rip_icn_measure(const uint8_t *data, int size,
                     uint16_t *out_w, uint16_t *out_h);

/* Decode to one byte per pixel (EGA indices 0..15). Pass the available
 * output bytes. On failure the destination and dimensions are unchanged.
 * All buffers must be distinct. */
bool rip_icn_parse_sized(const uint8_t *data, int size,
                         uint8_t *out_pixels, size_t capacity,
                         uint16_t *out_w, uint16_t *out_h);

/* Compatibility entry point. The caller must first measure this same
 * input and provide at least (size_t)width * height output bytes. */
bool rip_icn_parse(const uint8_t *data, int size,
                   uint8_t *out_pixels,
                   uint16_t *out_w, uint16_t *out_h);

#ifdef __cplusplus
} /* extern "C" */
#endif
