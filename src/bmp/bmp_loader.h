/*
 * Minimal BMP loader for TagTinker ESL images (1/4/8/24/32-bit).
 *
 * Outputs 1-byte-per-pixel planes where 0 = ink (black/accent), 1 = clear/white.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t width;
    uint16_t height;
    uint8_t* mono;   /* width * height, 0 = black, 1 = white */
    uint8_t* accent; /* width * height, 0 = red/yellow, 1 = clear (NULL if none) */
    bool has_accent;
} TagTinkerBmp;

bool tagtinker_bmp_load(const char* path, TagTinkerBmp* out);
void tagtinker_bmp_free(TagTinkerBmp* bmp);
