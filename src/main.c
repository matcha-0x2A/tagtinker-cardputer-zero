/*
 * TagTinker for M5Stack Cardputer Zero (100% native Linux BCM2837 PWM0+DMA).
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "bmp/bmp_loader.h"
#include "ir/tagtinker_ir.h"
#include "proto/tagtinker_proto.h"
#include "ui/fb_ui.h"

#include <ctype.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void handle_sigint(int sig) {
    (void)sig;
    tagtinker_ir_stop();
}

static void print_usage(const char* prog) {
    printf(
        "Usage: %s [global options] <command> [args]\n\n"
        "Global options:\n"
        "  --dry-run           Simulate IR TX without touching /dev/mem or /dev/vcio\n"
        "  --dma-chan <0..14>  BCM2837 DMA channel (default: 5)\n"
        "  -v, --verbose       Verbose output\n\n"
        "Commands:\n"
        "  ui                                          Launch 320x170 LCD + keyboard UI\n"
        "  info <barcode>                              Decode 17-char ESL barcode (e.g. N...1317H)\n"
        "  ping <barcode>                              Wake/ping a target tag\n"
        "  wakeup <barcode> [repeats]                  Enhanced wakeup burst (default: 400)\n"
        "  debug                                       Broadcast debug screen\n"
        "  led <barcode|broadcast> [color] [sec] [--forever]\n"
        "      colors: red, green, blue, yellow, cyan, magenta, white\n"
        "  page <barcode|broadcast> <0..7> [sec] [--forever]\n"
        "  image <barcode[,barcode2,...]> <file.bmp> [--page N] [--x X] [--y Y] [--fast] [--raw|--rle]\n",
        prog);
}

static int parse_color(const char* s) {
    if(!s) return 1; /* green */
    const char* names[TAGTINKER_LED_COLOR_COUNT] = {
        "red", "green", "blue", "yellow", "cyan", "magenta", "white",
    };
    for(int i = 0; i < (int)TAGTINKER_LED_COLOR_COUNT; i++) {
        size_t len = strlen(names[i]);
        if(strlen(s) == len) {
            bool match = true;
            for(size_t j = 0; j < len; j++) {
                if(tolower((unsigned char)s[j]) != names[i][j]) {
                    match = false;
                    break;
                }
            }
            if(match) return i;
        }
    }
    return -1;
}

static int cmd_info(const char* barcode) {
    uint8_t plid[4];
    TagTinkerTagProfile prof;
    if(!tagtinker_barcode_to_plid(barcode, plid)) {
        fprintf(stderr, "Invalid barcode (expected 17 digits): %s\n", barcode);
        return 1;
    }
    bool known = tagtinker_barcode_to_profile(barcode, &prof);
    printf("Barcode : %s\n", barcode);
    printf("PLID    : %02X %02X %02X %02X\n", plid[0], plid[1], plid[2], plid[3]);
    printf("Type    : %u\n", prof.type_code);
    if(known) {
        const char* color = prof.color == TagTinkerTagColorRed ? "Red"
                            : prof.color == TagTinkerTagColorYellow ? "Yellow"
                            : "Mono";
        printf("Model   : %s (%ux%u, %s)\n", prof.model_name, prof.width, prof.height, color);
    } else {
        printf("Model   : Unknown type\n");
    }
    return 0;
}

static int cmd_ping(const char* barcode) {
    uint8_t plid[4];
    if(!tagtinker_barcode_to_plid(barcode, plid)) {
        fprintf(stderr, "Invalid barcode: %s\n", barcode);
        return 1;
    }
    uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
    size_t len = tagtinker_make_ping_frame(frame, plid);
    return tagtinker_ir_transmit(frame, len, 120, 1) ? 0 : 1;
}

static int cmd_wakeup(int argc, char** argv) {
    if(argc < 2) {
        fprintf(stderr, "Usage: wakeup <barcode> [repeats]\n");
        return 1;
    }
    uint8_t plid[4];
    if(!tagtinker_barcode_to_plid(argv[1], plid)) {
        fprintf(stderr, "Invalid barcode: %s\n", argv[1]);
        return 1;
    }
    uint16_t repeats = 400U;
    if(argc >= 3 && isdigit((unsigned char)argv[2][0])) {
        int r = atoi(argv[2]);
        if(r > 0 && r <= 32767) repeats = (uint16_t)r;
    }
    uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
    size_t len = tagtinker_make_ping_frame(frame, plid);
    return tagtinker_ir_transmit(frame, len, repeats, 1) ? 0 : 1;
}

static int cmd_debug(void) {
    uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
    size_t len = tagtinker_build_broadcast_debug_frame(frame);
    return tagtinker_ir_transmit(frame, len, 100, 1) ? 0 : 1;
}

static int cmd_led(int argc, char** argv) {
    if(argc < 2) {
        fprintf(stderr, "Usage: led <barcode|broadcast> [color] [sec] [--forever]\n");
        return 1;
    }
    const char* target = argv[1];
    bool is_broadcast = (strcmp(target, "broadcast") == 0);
    uint8_t plid[4] = {0};
    TagTinkerTagProfile prof = {0};
    if(!is_broadcast) {
        if(!tagtinker_barcode_to_plid(target, plid)) {
            fprintf(stderr, "Invalid barcode: %s\n", target);
            return 1;
        }
        tagtinker_barcode_to_profile(target, &prof);
    }

    uint8_t color_idx = 1; /* green */
    uint16_t duration = 5;
    bool forever = false;

    for(int i = 2; i < argc; i++) {
        if(strcmp(argv[i], "--forever") == 0) {
            forever = true;
        } else if(isdigit((unsigned char)argv[i][0])) {
            duration = (uint16_t)atoi(argv[i]);
        } else {
            int c = parse_color(argv[i]);
            if(c < 0) {
                fprintf(stderr, "Unknown color: %s\n", argv[i]);
                return 1;
            }
            color_idx = (uint8_t)c;
        }
    }

    uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
    size_t len;
    if(is_broadcast) {
        len = tagtinker_build_broadcast_led_frame(
            frame, duration, forever, color_idx, TagTinkerLedEncSubcmd);
    } else {
        uint8_t payload[6];
        bool classic = tagtinker_led_subcmd_use_classic_map(prof.type_code);
        tagtinker_fill_led_blink_payload(
            payload, duration, forever, color_idx, TagTinkerLedEncSubcmd, classic);
        len = tagtinker_make_addressed_frame(frame, plid, payload, sizeof(payload));
    }

    return tagtinker_ir_transmit(frame, len, is_broadcast ? 100 : 120, 1) ? 0 : 1;
}

static int cmd_page(int argc, char** argv) {
    if(argc < 3) {
        fprintf(stderr, "Usage: page <barcode|broadcast> <0..7> [sec] [--forever]\n");
        return 1;
    }
    const char* target = argv[1];
    bool is_broadcast = (strcmp(target, "broadcast") == 0);
    uint8_t plid[4] = {0};
    if(!is_broadcast && !tagtinker_barcode_to_plid(target, plid)) {
        fprintf(stderr, "Invalid barcode: %s\n", target);
        return 1;
    }
    uint8_t page = (uint8_t)(atoi(argv[2]) & 7);
    uint16_t duration = 10;
    bool forever = false;
    for(int i = 3; i < argc; i++) {
        if(strcmp(argv[i], "--forever") == 0) forever = true;
        else if(isdigit((unsigned char)argv[i][0])) duration = (uint16_t)atoi(argv[i]);
    }

    uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
    size_t len;
    if(is_broadcast) {
        len = tagtinker_build_broadcast_page_frame(frame, page, forever, duration);
    } else {
        uint8_t payload[6];
        tagtinker_fill_page_select_payload(payload, page, forever, duration);
        len = tagtinker_make_addressed_frame(frame, plid, payload, sizeof(payload));
    }
    return tagtinker_ir_transmit(frame, len, 100, 1) ? 0 : 1;
}

static bool is_wide_mono_panel(const TagTinkerTagProfile* p) {
    if(!p || !p->known) return false;
    return (p->width >= 600U) || (p->type_code == TAGTINKER_TYPE_COLOR_73) ||
           (p->type_code == 1319U) || (p->type_code == 1340U) || (p->type_code == 1346U);
}

static bool is_color_m_22(const TagTinkerTagProfile* p) {
    if(!p || !p->known) return false;
    return (p->type_code == 1503U) || (p->type_code == TAGTINKER_TYPE_COLOR_M_22);
}

static bool is_picky_ir_tag(const TagTinkerTagProfile* p) {
    if(!p || !p->known) return false;
    return is_color_m_22(p) || (p->type_code == 1695U) ||
           (p->type_code == TAGTINKER_TYPE_COLOR_73);
}

static int send_image_to_target(
    const char* barcode,
    const TagTinkerBmp* bmp,
    uint8_t page,
    uint16_t pos_x,
    uint16_t pos_y,
    bool fast_req,
    TagTinkerCompressionMode comp_req) {
    uint8_t plid[4];
    TagTinkerTagProfile prof = {0};
    if(!tagtinker_barcode_to_plid(barcode, plid)) {
        fprintf(stderr, "Invalid barcode: %s\n", barcode);
        return 1;
    }
    tagtinker_barcode_to_profile(barcode, &prof);

    bool color_m = is_color_m_22(&prof);
    bool picky = is_picky_ir_tag(&prof);
    bool wide_mono = is_wide_mono_panel(&prof);
    bool fast = fast_req && !picky;

    TagTinkerCompressionMode comp_mode = comp_req;
    if(comp_mode == TagTinkerCompressionAuto && (color_m || prof.type_code == 1695U)) {
        comp_mode = TagTinkerCompressionRaw;
    }

    bool two_plane = false;
    if(!wide_mono) {
        if(color_m || bmp->has_accent || (prof.known && prof.color != TagTinkerTagColorMono)) {
            two_plane = true;
        }
    }

    TagTinkerImagePayload payload;
    bool ok;
    if(two_plane && bmp->has_accent) {
        ok = tagtinker_encode_planes_payload(
            bmp->mono, bmp->accent, (size_t)bmp->width * bmp->height, comp_mode, &payload);
    } else {
        ok = tagtinker_encode_image_payload(
            bmp->mono, bmp->width, bmp->height, two_plane, comp_mode, &payload);
    }
    if(!ok) {
        fprintf(stderr, "Failed to encode image payload for %s\n", barcode);
        return 1;
    }

    size_t num_frames = payload.byte_count / TAGTINKER_IMAGE_DATA_BYTES_PER_FRAME;
    printf("Target %s (%s): %ux%u -> %zu bytes (comp=%u, planes=%d, %zu frames)\n",
           barcode,
           prof.known ? prof.model_name : "unknown",
           bmp->width, bmp->height, payload.byte_count, payload.comp_type,
           two_plane ? 2 : 1, num_frames);

    uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
    uint16_t wake_rep = color_m ? 400U : (fast ? 60U : 250U);
    uint16_t data_rep = fast ? 1U : 3U;
    uint8_t delay = fast ? 1U : 2U;

    size_t len = tagtinker_make_ping_frame(frame, plid);
    ok = tagtinker_ir_transmit(frame, len, wake_rep, delay);

    if(ok) {
        len = tagtinker_make_image_param_frame(
            frame, plid, (uint16_t)payload.byte_count, payload.comp_type,
            page, bmp->width, bmp->height, pos_x, pos_y);
        ok = tagtinker_ir_transmit(frame, len, 10U, delay);
    }

    for(size_t i = 0; ok && i < num_frames; i++) {
        const uint8_t* chunk = payload.data + (i * TAGTINKER_IMAGE_DATA_BYTES_PER_FRAME);
        len = tagtinker_make_image_data_frame(frame, plid, (uint16_t)i, chunk);
        ok = tagtinker_ir_transmit(frame, len, data_rep, delay);
    }

    if(ok) {
        len = tagtinker_make_refresh_frame(frame, plid);
        ok = tagtinker_ir_transmit(frame, len, 10U, delay);
    }

    tagtinker_free_image_payload(&payload);
    return ok ? 0 : 1;
}

static int cmd_image(int argc, char** argv) {
    if(argc < 3) {
        fprintf(stderr, "Usage: image <barcode[,barcode2,...]> <file.bmp> [--page N] [--x X] [--y Y] [--fast] [--raw|--rle]\n");
        return 1;
    }
    const char* barcodes_arg = argv[1];
    const char* bmp_path = argv[2];

    uint8_t page = 0;
    uint16_t pos_x = 0, pos_y = 0;
    bool fast = false;
    TagTinkerCompressionMode comp_mode = TagTinkerCompressionAuto;

    for(int i = 3; i < argc; i++) {
        if(strcmp(argv[i], "--page") == 0 && i + 1 < argc) page = (uint8_t)atoi(argv[++i]);
        else if(strcmp(argv[i], "--x") == 0 && i + 1 < argc) pos_x = (uint16_t)atoi(argv[++i]);
        else if(strcmp(argv[i], "--y") == 0 && i + 1 < argc) pos_y = (uint16_t)atoi(argv[++i]);
        else if(strcmp(argv[i], "--fast") == 0) fast = true;
        else if(strcmp(argv[i], "--raw") == 0) comp_mode = TagTinkerCompressionRaw;
        else if(strcmp(argv[i], "--rle") == 0) comp_mode = TagTinkerCompressionRle;
    }

    TagTinkerBmp bmp;
    if(!tagtinker_bmp_load(bmp_path, &bmp)) return 1;

    char buf[1024];
    snprintf(buf, sizeof(buf), "%s", barcodes_arg);
    int rc = 0;
    char* saveptr = NULL;
    for(char* tok = strtok_r(buf, ",", &saveptr); tok != NULL; tok = strtok_r(NULL, ",", &saveptr)) {
        if(send_image_to_target(tok, &bmp, page, pos_x, pos_y, fast, comp_mode) != 0) {
            rc = 1;
            break;
        }
    }

    tagtinker_bmp_free(&bmp);
    return rc;
}

int main(int argc, char** argv) {
    TagTinkerIrConfig ir_cfg = {
        .dry_run = false,
        .dma_channel = 5,
        .verbose = false,
    };

    int arg_idx = 1;
    while(arg_idx < argc && argv[arg_idx][0] == '-') {
        if(strcmp(argv[arg_idx], "--dry-run") == 0) {
            ir_cfg.dry_run = true;
            arg_idx++;
        } else if(strcmp(argv[arg_idx], "-v") == 0 || strcmp(argv[arg_idx], "--verbose") == 0) {
            ir_cfg.verbose = true;
            arg_idx++;
        } else if(strcmp(argv[arg_idx], "--dma-chan") == 0 && arg_idx + 1 < argc) {
            ir_cfg.dma_channel = atoi(argv[++arg_idx]);
            arg_idx++;
        } else if(strcmp(argv[arg_idx], "-h") == 0 || strcmp(argv[arg_idx], "--help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown option: %s\n", argv[arg_idx]);
            return 1;
        }
    }

    if(arg_idx >= argc) {
        print_usage(argv[0]);
        return 1;
    }

    const char* cmd = argv[arg_idx];
    if(strcmp(cmd, "info") == 0) {
        if(arg_idx + 1 >= argc) {
            fprintf(stderr, "Usage: info <barcode>\n");
            return 1;
        }
        return cmd_info(argv[arg_idx + 1]);
    }

    signal(SIGINT, handle_sigint);
    signal(SIGTERM, handle_sigint);

    bool is_ui = (strcmp(cmd, "ui") == 0);
    bool ir_ready = tagtinker_ir_init(&ir_cfg);
    if(!ir_ready && !is_ui) return 1;

    int rc = 1;
    if(is_ui) {
        rc = tagtinker_ui_run(ir_ready);
    } else if(strcmp(cmd, "ping") == 0) {
        if(arg_idx + 1 < argc) rc = cmd_ping(argv[arg_idx + 1]);
    } else if(strcmp(cmd, "wakeup") == 0) {
        rc = cmd_wakeup(argc - arg_idx, argv + arg_idx);
    } else if(strcmp(cmd, "debug") == 0) {
        rc = cmd_debug();
    } else if(strcmp(cmd, "led") == 0) {
        rc = cmd_led(argc - arg_idx, argv + arg_idx);
    } else if(strcmp(cmd, "page") == 0) {
        rc = cmd_page(argc - arg_idx, argv + arg_idx);
    } else if(strcmp(cmd, "image") == 0) {
        rc = cmd_image(argc - arg_idx, argv + arg_idx);
    } else {
        fprintf(stderr, "Unknown command: %s\n", cmd);
    }

    if(ir_ready) tagtinker_ir_deinit();
    return rc;
}
