/*
 * Minimal BMP loader for TagTinker ESL images (1/4/8/24/32-bit).
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "bmp_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t read_le16(const uint8_t* p) {
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t read_le32s(const uint8_t* p) {
    return (int32_t)read_le32(p);
}

bool tagtinker_bmp_load(const char* path, TagTinkerBmp* out) {
    if(!path || !out) return false;
    memset(out, 0, sizeof(*out));

    FILE* f = fopen(path, "rb");
    if(!f) {
        fprintf(stderr, "bmp: cannot open '%s'\n", path);
        return false;
    }

    uint8_t hdr[54];
    if(fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) || hdr[0] != 'B' || hdr[1] != 'M') {
        fprintf(stderr, "bmp: invalid BMP header in '%s'\n", path);
        fclose(f);
        return false;
    }

    uint32_t pixel_offset = read_le32(&hdr[10]);
    uint32_t dib_size = read_le32(&hdr[14]);
    int32_t w = read_le32s(&hdr[18]);
    int32_t h_raw = read_le32s(&hdr[22]);
    uint16_t bpp = read_le16(&hdr[28]);
    uint32_t compression = read_le32(&hdr[30]);

    if(dib_size < 40 || w <= 0 || h_raw == 0 || compression != 0 ||
       (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32)) {
        fprintf(stderr, "bmp: unsupported format (w=%d h=%d bpp=%u comp=%u)\n", w, h_raw, bpp, compression);
        fclose(f);
        return false;
    }

    bool top_down = (h_raw < 0);
    uint32_t width = (uint32_t)w;
    uint32_t height = (uint32_t)(top_down ? -h_raw : h_raw);
    if(width > 2048 || height > 2048) {
        fclose(f);
        return false;
    }

    uint8_t palette[256][4];
    memset(palette, 0, sizeof(palette));
    if(bpp <= 8) {
        uint32_t colors = read_le32(&hdr[46]);
        if(colors == 0 || colors > (1U << bpp)) colors = 1U << bpp;
        if(fseek(f, (long)(14U + dib_size), SEEK_SET) != 0 ||
           fread(palette, 4, colors, f) != colors) {
            fclose(f);
            return false;
        }
    }

    size_t row_stride = ((width * bpp + 31U) / 32U) * 4U;
    uint8_t* row_buf = malloc(row_stride);
    size_t count = (size_t)width * height;
    uint8_t* mono = malloc(count);
    uint8_t* accent = malloc(count);
    if(!row_buf || !mono || !accent) {
        free(row_buf);
        free(mono);
        free(accent);
        fclose(f);
        return false;
    }

    if(fseek(f, (long)pixel_offset, SEEK_SET) != 0) {
        free(row_buf);
        free(mono);
        free(accent);
        fclose(f);
        return false;
    }

    bool has_accent = false;
    for(uint32_t r = 0; r < height; r++) {
        if(fread(row_buf, 1, row_stride, f) != row_stride) {
            free(row_buf);
            free(mono);
            free(accent);
            fclose(f);
            return false;
        }
        uint32_t y = top_down ? r : (height - 1U - r);
        for(uint32_t x = 0; x < width; x++) {
            uint8_t b = 0, g = 0, red = 0;
            if(bpp == 1) {
                uint8_t idx = (row_buf[x / 8U] >> (7U - (x % 8U))) & 1U;
                b = palette[idx][0];
                g = palette[idx][1];
                red = palette[idx][2];
            } else if(bpp == 4) {
                uint8_t byte = row_buf[x / 2U];
                uint8_t idx = (x & 1U) ? (byte & 0x0FU) : (byte >> 4U);
                b = palette[idx][0];
                g = palette[idx][1];
                red = palette[idx][2];
            } else if(bpp == 8) {
                uint8_t idx = row_buf[x];
                b = palette[idx][0];
                g = palette[idx][1];
                red = palette[idx][2];
            } else {
                size_t off = (size_t)x * (bpp / 8U);
                b = row_buf[off];
                g = row_buf[off + 1];
                red = row_buf[off + 2];
            }

            size_t idx_out = (size_t)y * width + x;
            /* Detect strong red/yellow accent pixels */
            bool is_accent = (red > 150 && b < 100 && (red > g + 60 || g > 140));
            if(is_accent) {
                mono[idx_out] = 1U;
                accent[idx_out] = 0U;
                has_accent = true;
            } else {
                uint16_t luma = (uint16_t)((red * 77U + g * 150U + b * 29U) >> 8);
                mono[idx_out] = (luma >= 128U) ? 1U : 0U;
                accent[idx_out] = 1U;
            }
        }
    }

    free(row_buf);
    fclose(f);

    out->width = (uint16_t)width;
    out->height = (uint16_t)height;
    out->mono = mono;
    out->accent = has_accent ? accent : NULL;
    out->has_accent = has_accent;
    if(!has_accent) free(accent);
    return true;
}

void tagtinker_bmp_free(TagTinkerBmp* bmp) {
    if(!bmp) return;
    free(bmp->mono);
    free(bmp->accent);
    memset(bmp, 0, sizeof(*bmp));
}
