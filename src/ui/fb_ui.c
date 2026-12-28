/*
 * Native 320x170 Linux framebuffer + evdev keyboard UI for Cardputer Zero.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "fb_ui.h"

#include "bmp/bmp_loader.h"
#include "ir/tagtinker_ir.h"
#include "proto/tagtinker_proto.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define UI_W 320
#define UI_H 170

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8U) << 8) | (((g) & 0xFCU) << 3) | ((b) >> 3)))

#define COL_BG      RGB565(12, 16, 24)
#define COL_PANEL   RGB565(22, 30, 44)
#define COL_HDR     RGB565(18, 86, 62)
#define COL_ACCENT  RGB565(46, 204, 113)
#define COL_TEXT    RGB565(236, 240, 245)
#define COL_MUTED   RGB565(140, 155, 175)
#define COL_WARN    RGB565(241, 196, 15)
#define COL_ERR     RGB565(231, 76, 60)

/* 5x7 font for ASCII 32..126 (5 columns per char, LSB = top row) */
static const uint8_t font5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00},
    {0x14,0x7F,0x14,0x7F,0x14}, {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62},
    {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00}, {0x00,0x1C,0x22,0x41,0x00},
    {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00},
    {0x20,0x10,0x08,0x04,0x02}, {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00},
    {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31}, {0x18,0x14,0x12,0x7F,0x10},
    {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00},
    {0x00,0x56,0x36,0x00,0x00}, {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14},
    {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06}, {0x32,0x49,0x79,0x41,0x3E},
    {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01},
    {0x3E,0x41,0x49,0x49,0x7A}, {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00},
    {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41}, {0x7F,0x40,0x40,0x40,0x40},
    {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46},
    {0x46,0x49,0x49,0x49,0x31}, {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F},
    {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F}, {0x63,0x14,0x08,0x14,0x63},
    {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04},
    {0x40,0x40,0x40,0x40,0x40}, {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78},
    {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20}, {0x38,0x44,0x44,0x48,0x7F},
    {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00},
    {0x7F,0x10,0x28,0x44,0x00}, {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78},
    {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38}, {0x7C,0x14,0x14,0x14,0x08},
    {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C},
    {0x3C,0x40,0x30,0x40,0x3C}, {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C},
    {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00}, {0x00,0x00,0x7F,0x00,0x00},
    {0x00,0x41,0x36,0x08,0x00}, {0x08,0x04,0x08,0x10,0x08},
};

static struct {
    int fb_fd;
    int ev_fd;
    uint8_t* fb_mem;
    size_t fb_size;
    uint32_t fb_w;
    uint32_t fb_h;
    uint32_t fb_bpp;
    uint32_t fb_stride;
    uint16_t buf[UI_W * UI_H];
} g_ui = {
    .fb_fd = -1,
    .ev_fd = -1,
};

static void fill_rect(int x, int y, int w, int h, uint16_t col) {
    if(x < 0) { w += x; x = 0; }
    if(y < 0) { h += y; y = 0; }
    if(x + w > UI_W) w = UI_W - x;
    if(y + h > UI_H) h = UI_H - y;
    for(int yy = y; yy < y + h; yy++) {
        uint16_t* row = &g_ui.buf[yy * UI_W + x];
        for(int xx = 0; xx < w; xx++) row[xx] = col;
    }
}

static void draw_char(int x, int y, char c, uint16_t col, int scale) {
    if(c < 32 || c > 126) c = '?';
    const uint8_t* g = font5x7[(int)c - 32];
    for(int cx = 0; cx < 5; cx++) {
        uint8_t bits = g[cx];
        for(int cy = 0; cy < 7; cy++) {
            if(bits & (1U << cy)) {
                fill_rect(x + cx * scale, y + cy * scale, scale, scale, col);
            }
        }
    }
}

static void draw_str(int x, int y, const char* s, uint16_t col, int scale) {
    while(*s && x < UI_W) {
        draw_char(x, y, *s++, col, scale);
        x += 6 * scale;
    }
}

static void fb_flush(void) {
    if(!g_ui.fb_mem) return;
    uint32_t copy_w = g_ui.fb_w < UI_W ? g_ui.fb_w : UI_W;
    uint32_t copy_h = g_ui.fb_h < UI_H ? g_ui.fb_h : UI_H;
    if(g_ui.fb_bpp == 16) {
        for(uint32_t y = 0; y < copy_h; y++) {
            memcpy(g_ui.fb_mem + y * g_ui.fb_stride, &g_ui.buf[y * UI_W], copy_w * 2U);
        }
    } else if(g_ui.fb_bpp == 32) {
        for(uint32_t y = 0; y < copy_h; y++) {
            uint32_t* dst = (uint32_t*)(g_ui.fb_mem + y * g_ui.fb_stride);
            for(uint32_t x = 0; x < copy_w; x++) {
                uint16_t p = g_ui.buf[y * UI_W + x];
                uint32_t r = ((p >> 11) & 0x1FU) << 3;
                uint32_t g = ((p >> 5) & 0x3FU) << 2;
                uint32_t b = (p & 0x1FU) << 3;
                dst[x] = (r << 16) | (g << 8) | b;
            }
        }
    }
}

static bool fb_open(void) {
    const char* devs[2] = {"/dev/fb_lcd", "/dev/fb0"};
    for(int i = 0; i < 2; i++) {
        g_ui.fb_fd = open(devs[i], O_RDWR);
        if(g_ui.fb_fd >= 0) break;
    }
    if(g_ui.fb_fd < 0) {
        fprintf(stderr, "ui: cannot open /dev/fb_lcd or /dev/fb0 (%s)\n", strerror(errno));
        return false;
    }

    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
    if(ioctl(g_ui.fb_fd, FBIOGET_VSCREENINFO, &vinfo) < 0 ||
       ioctl(g_ui.fb_fd, FBIOGET_FSCREENINFO, &finfo) < 0) {
        close(g_ui.fb_fd);
        g_ui.fb_fd = -1;
        return false;
    }

    g_ui.fb_w = vinfo.xres;
    g_ui.fb_h = vinfo.yres;
    g_ui.fb_bpp = vinfo.bits_per_pixel;
    g_ui.fb_stride = finfo.line_length;
    g_ui.fb_size = finfo.smem_len ? finfo.smem_len : (size_t)finfo.line_length * vinfo.yres_virtual;

    g_ui.fb_mem = mmap(NULL, g_ui.fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, g_ui.fb_fd, 0);
    if(g_ui.fb_mem == MAP_FAILED) {
        g_ui.fb_mem = NULL;
        close(g_ui.fb_fd);
        g_ui.fb_fd = -1;
        return false;
    }
    return true;
}

static int open_keyboard_evdev(void) {
    for(int i = 0; i < 16; i++) {
        char path[64], name[128] = {0};
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY);
        if(fd < 0) continue;
        if(ioctl(fd, EVIOCGNAME(sizeof(name)), name) >= 0) {
            if(strstr(name, "tca8418") || strstr(name, "keyboard") || strstr(name, "Keyboard")) {
                (void)ioctl(fd, EVIOCGRAB, 1);
                return fd;
            }
        }
        close(fd);
    }
    return -1;
}

static bool g_ir_ready = false;
static bool g_ir_via_sudo = false;

static bool run_sudo_ir(const char* const argv[]) {
    pid_t pid = fork();
    if(pid < 0) return false;
    if(pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if(devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        execvp("sudo", (char* const*)argv);
        _exit(127);
    }
    int st = 0;
    if(waitpid(pid, &st, 0) < 0) return false;
    return WIFEXITED(st) && WEXITSTATUS(st) == 0;
}

static bool probe_sudo_ir(void) {
    const char* const argv[] = {"sudo", "-n", "-l", "/usr/bin/tagtinker", "debug", NULL};
    return run_sudo_ir(argv);
}

static void ui_cleanup(void) {
    if(g_ui.ev_fd >= 0) {
        (void)ioctl(g_ui.ev_fd, EVIOCGRAB, 0);
        close(g_ui.ev_fd);
        g_ui.ev_fd = -1;
    }
    if(g_ui.fb_mem) {
        munmap(g_ui.fb_mem, g_ui.fb_size);
        g_ui.fb_mem = NULL;
    }
    if(g_ui.fb_fd >= 0) {
        close(g_ui.fb_fd);
        g_ui.fb_fd = -1;
    }
}

static char keycode_to_char(uint16_t code, bool shift) {
    static const char num_row[] = "1234567890";
    if(code >= KEY_1 && code <= KEY_0) return num_row[code - KEY_1];
    static const struct { uint16_t code; char ch; } letters[] = {
        {KEY_Q,'Q'},{KEY_W,'W'},{KEY_E,'E'},{KEY_R,'R'},{KEY_T,'T'},{KEY_Y,'Y'},
        {KEY_U,'U'},{KEY_I,'I'},{KEY_O,'O'},{KEY_P,'P'},{KEY_A,'A'},{KEY_S,'S'},
        {KEY_D,'D'},{KEY_F,'F'},{KEY_G,'G'},{KEY_H,'H'},{KEY_J,'J'},{KEY_K,'K'},
        {KEY_L,'L'},{KEY_Z,'Z'},{KEY_X,'X'},{KEY_C,'C'},{KEY_V,'V'},{KEY_B,'B'},
        {KEY_N,'N'},{KEY_M,'M'},
    };
    (void)shift;
    for(size_t i = 0; i < sizeof(letters) / sizeof(letters[0]); i++) {
        if(letters[i].code == code) return letters[i].ch;
    }
    return 0;
}

static uint16_t wait_key(bool* shift_state) {
    struct input_event ev;
    while(read(g_ui.ev_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if(ev.type != EV_KEY) continue;
        if(ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT) {
            if(shift_state) *shift_state = (ev.value != 0);
            continue;
        }
        if(ev.value == 1 || ev.value == 2) {
            return ev.code;
        }
    }
    return 0;
}

#define MAX_BMP_FILES 32
typedef struct {
    char paths[MAX_BMP_FILES][256];
    char names[MAX_BMP_FILES][64];
    dev_t devs[MAX_BMP_FILES];
    ino_t inos[MAX_BMP_FILES];
    int count;
} BmpList;

static void get_config_dir(char* out, size_t sz) {
    const char* home = getenv("HOME");
    if(!home || !home[0]) home = "/tmp";
    char cfg_root[256];
    snprintf(cfg_root, sizeof(cfg_root), "%s/.config", home);
    (void)mkdir(cfg_root, 0755);
    snprintf(out, sz, "%s/.config/tagtinker", home);
    (void)mkdir(out, 0755);
}

#define MAX_BARCODES 16
typedef struct {
    char items[MAX_BARCODES][18];
    int count;
} BarcodeStore;

static void load_barcodes(BarcodeStore* store) {
    store->count = 0;
    char dir[256], path[280];
    get_config_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/barcodes.txt", dir);
    FILE* f = fopen(path, "r");
    if(!f) return;
    char line[64];
    while(fgets(line, sizeof(line), f) && store->count < MAX_BARCODES) {
        size_t n = strlen(line);
        while(n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' ')) {
            line[--n] = '\0';
        }
        if(!tagtinker_is_barcode_valid(line)) continue;
        bool dup = false;
        for(int i = 0; i < store->count; i++) {
            if(strcmp(store->items[i], line) == 0) { dup = true; break; }
        }
        if(!dup) {
            snprintf(store->items[store->count], 18, "%s", line);
            store->count++;
        }
    }
    fclose(f);
}

static void save_barcodes(const BarcodeStore* store) {
    char dir[256], path[280];
    get_config_dir(dir, sizeof(dir));
    snprintf(path, sizeof(path), "%s/barcodes.txt", dir);
    FILE* f = fopen(path, "w");
    if(!f) return;
    for(int i = 0; i < store->count; i++) {
        fprintf(f, "%s\n", store->items[i]);
    }
    fclose(f);
}

static void remember_barcode(BarcodeStore* store, const char* bc) {
    if(!tagtinker_is_barcode_valid(bc)) return;
    int found = -1;
    for(int i = 0; i < store->count; i++) {
        if(strcmp(store->items[i], bc) == 0) { found = i; break; }
    }
    if(found == 0) return;
    if(found > 0) {
        for(int i = found; i > 0; i--) {
            memcpy(store->items[i], store->items[i - 1], 18);
        }
    } else {
        int limit = store->count < MAX_BARCODES ? store->count : MAX_BARCODES - 1;
        for(int i = limit; i > 0; i--) {
            memcpy(store->items[i], store->items[i - 1], 18);
        }
        if(store->count < MAX_BARCODES) store->count++;
    }
    snprintf(store->items[0], 18, "%s", bc);
    save_barcodes(store);
}

static void scan_bmp_dir(BmpList* list, const char* dir_path) {
    DIR* d = opendir(dir_path);
    if(!d) return;
    struct dirent* ent;
    while((ent = readdir(d)) != NULL && list->count < MAX_BMP_FILES) {
        size_t len = strlen(ent->d_name);
        if(len > 4 && strcmp(ent->d_name + len - 4, ".bmp") == 0) {
            char raw_path[256];
            struct stat st;
            snprintf(raw_path, sizeof(raw_path), "%s/%s", dir_path, ent->d_name);
            if(stat(raw_path, &st) != 0) continue;
            bool dup = false;
            for(int i = 0; i < list->count; i++) {
                if(list->devs[i] == st.st_dev && list->inos[i] == st.st_ino) { dup = true; break; }
            }
            if(!dup) {
                snprintf(list->paths[list->count], 256, "%s", raw_path);
                snprintf(list->names[list->count], 64, "%s", ent->d_name);
                list->devs[list->count] = st.st_dev;
                list->inos[list->count] = st.st_ino;
                list->count++;
            }
        }
    }
    closedir(d);
}

static void scan_all_bmps(BmpList* list) {
    list->count = 0;
    scan_bmp_dir(list, ".");
    scan_bmp_dir(list, "../etiquette");
    const char* home = getenv("HOME");
    if(home && home[0]) {
        char dir[256];
        snprintf(dir, sizeof(dir), "%s/tagtinker-cardputer-zero", home);
        scan_bmp_dir(list, dir);
        snprintf(dir, sizeof(dir), "%s/etiquette", home);
        scan_bmp_dir(list, dir);
        snprintf(dir, sizeof(dir), "%s/Pictures", home);
        scan_bmp_dir(list, dir);
        scan_bmp_dir(list, home);
    }
    scan_bmp_dir(list, "/usr/share/tagtinker/bmp");
}

static void draw_header(const char* title, const char* status) {
    fill_rect(0, 0, UI_W, UI_H, COL_BG);
    fill_rect(0, 0, UI_W, 20, COL_HDR);
    draw_str(6, 6, title, COL_TEXT, 1);
    if(status && status[0]) {
        fill_rect(0, UI_H - 16, UI_W, 16, COL_PANEL);
        draw_str(6, UI_H - 12, status, COL_ACCENT, 1);
    }
}

static bool is_key_up(uint16_t k) {
    return k == KEY_UP || k == KEY_F;
}
static bool is_key_down(uint16_t k) {
    return k == KEY_DOWN || k == KEY_X;
}
static bool is_key_left(uint16_t k) {
    return k == KEY_LEFT || k == KEY_Z;
}
static bool is_key_right(uint16_t k) {
    return k == KEY_RIGHT || k == KEY_C;
}
static bool is_key_ok(uint16_t k) {
    return k == KEY_ENTER || k == KEY_KPENTER || k == KEY_SPACE;
}
static bool is_key_back(uint16_t k) {
    return k == KEY_ESC;
}

static void ui_enter_barcode(char barcode[18]) {
    size_t len = strlen(barcode);
    bool shift = false;
    while(1) {
        draw_header("TagTinker - Barcode (17 chars)", "Enter=Save  Bksp=Del  Esc=Back");
        fill_rect(10, 40, 300, 34, COL_PANEL);
        draw_str(18, 48, len ? barcode : "_", COL_TEXT, 2);

        if(tagtinker_is_barcode_valid(barcode)) {
            TagTinkerTagProfile prof;
            if(tagtinker_barcode_to_profile(barcode, &prof)) {
                char info[64];
                snprintf(info, sizeof(info), "%s (%ux%u)", prof.model_name, prof.width, prof.height);
                draw_str(10, 88, info, COL_ACCENT, 1);
            } else {
                draw_str(10, 88, "Valid barcode (unknown type)", COL_WARN, 1);
            }
        } else {
            draw_str(10, 88, "Format: 17 chars (e.g. N401234567891317H)", COL_MUTED, 1);
        }
        fb_flush();

        uint16_t k = wait_key(&shift);
        if(is_key_back(k)) return;
        if((k == KEY_ENTER || k == KEY_KPENTER) && len == 17) return;
        if(k == KEY_BACKSPACE && len > 0) {
            barcode[--len] = '\0';
        } else if(len < 17) {
            char ch = keycode_to_char(k, shift);
            if(ch) {
                barcode[len++] = ch;
                barcode[len] = '\0';
            }
        }
    }
}

static bool ui_scan_camera(BarcodeStore* store, char barcode[18], char status[64]) {
    if(access("/usr/bin/zbarimg", X_OK) != 0 && access("/bin/zbarimg", X_OK) != 0) {
        snprintf(status, 64, "Missing zbarimg (apt install zbar-tools)");
        return false;
    }
    if(access("/usr/bin/rpicam-vid", X_OK) != 0 && access("/bin/rpicam-vid", X_OK) != 0) {
        snprintf(status, 64, "Missing rpicam-vid");
        return false;
    }

    const int cam_w = 1280;
    const int cam_h = 720;
    const size_t y_size = (size_t)cam_w * (size_t)cam_h;
    const size_t yuv_size = y_size + y_size / 2U;
    uint8_t* yuv = malloc(yuv_size);
    if(!yuv) {
        snprintf(status, 64, "Out of memory");
        return false;
    }

    draw_header("TagTinker - Camera Scan", "Aim barcode in box  Enter:Scan  Esc:Back");
    draw_str(6, 23, "Starting camera...", COL_WARN, 1);
    fb_flush();

    int pipefd[2];
    if(pipe(pipefd) != 0) {
        free(yuv);
        snprintf(status, 64, "Pipe error");
        return false;
    }

    pid_t cam_pid = fork();
    if(cam_pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        free(yuv);
        snprintf(status, 64, "Fork error");
        return false;
    }
    if(cam_pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_RDWR);
        if(devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(pipefd[1]);
        execlp("rpicam-vid", "rpicam-vid",
               "-t", "0", "-n", "--codec", "yuv420",
               "--mode", "1920:1080",
               "--roi", "0.15,0.15,0.7,0.7",
               "--width", "1280", "--height", "720",
               "--framerate", "10",
               "--hflip", "--vflip",
               "--exposure", "sport",
               "--sharpness", "2.0",
               "-o", "-", NULL);
        _exit(127);
    }
    close(pipefd[1]);

    size_t got = 0;
    int frame_cnt = 0;
    bool found = false;
    bool force_scan = false;
    char cam_msg[48] = "Scanning...";

    while(1) {
        struct pollfd fds[2];
        fds[0].fd = pipefd[0];
        fds[0].events = POLLIN;
        fds[1].fd = g_ui.ev_fd;
        fds[1].events = POLLIN;

        int pr = poll(fds, 2, 200);
        if(pr < 0) {
            if(errno == EINTR) continue;
            break;
        }

        if(fds[1].revents & POLLIN) {
            struct input_event ev;
            while(read(g_ui.ev_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                if(ev.type == EV_KEY && (ev.value == 1 || ev.value == 2)) {
                    if(is_key_back(ev.code)) goto done;
                    if(is_key_ok(ev.code)) force_scan = true;
                }
                struct pollfd p1 = {g_ui.ev_fd, POLLIN, 0};
                if(poll(&p1, 1, 0) <= 0) break;
            }
        }

        if(fds[0].revents & (POLLIN | POLLHUP)) {
            ssize_t r = read(pipefd[0], yuv + got, yuv_size - got);
            if(r <= 0) break;
            got += (size_t)r;
            if(got < yuv_size) continue;
            got = 0;
            frame_cnt++;

            /* Render 1280x720 Y-plane downsampled 4x (320x180, crop 134 rows) */
            draw_header("TagTinker - Camera Scan", "Aim barcode in box  Enter:Scan  Esc:Back");
            for(int dy = 0; dy < 134; dy++) {
                int sy = (dy + 23) * 4;
                const uint8_t* src_row = yuv + (size_t)sy * (size_t)cam_w;
                uint16_t* dst_row = g_ui.buf + (size_t)(20 + dy) * UI_W;
                for(int dx = 0; dx < UI_W; dx++) {
                    uint8_t yv = src_row[dx * 4];
                    uint16_t c = (uint16_t)(((yv >> 3) << 11) | ((yv >> 2) << 5) | (yv >> 3));
                    dst_row[dx] = c;
                }
            }
            /* Center target reticle */
            fill_rect(40, 55, 240, 1, COL_ACCENT);
            fill_rect(40, 119, 240, 1, COL_ACCENT);
            fill_rect(40, 55, 1, 65, COL_ACCENT);
            fill_rect(280, 55, 1, 65, COL_ACCENT);
            draw_str(6, 23, cam_msg, COL_WARN, 1);
            fb_flush();

            if(force_scan || (frame_cnt % 4) == 0) {
                force_scan = false;
                FILE* pgm = fopen("/tmp/tt_scan.pgm", "wb");
                if(pgm) {
                    fprintf(pgm, "P5\n%d %d\n255\n", cam_w, cam_h);
                    fwrite(yuv, 1, y_size, pgm);
                    fclose(pgm);
                    FILE* p = popen("zbarimg --raw -q /tmp/tt_scan.pgm 2>/dev/null", "r");
                    if(p) {
                        char line[64] = {0};
                        if(fgets(line, sizeof(line), p)) {
                            size_t l = strlen(line);
                            while(l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r' || line[l - 1] == ' ')) {
                                line[--l] = '\0';
                            }
                            if(tagtinker_is_barcode_valid(line)) {
                                snprintf(barcode, 18, "%s", line);
                                remember_barcode(store, barcode);
                                snprintf(status, 64, "Scanned: %s", barcode);
                                found = true;
                                pclose(p);
                                goto done;
                            } else if(line[0]) {
                                snprintf(cam_msg, sizeof(cam_msg), "Read: %.20s (need 17ch)", line);
                            }
                        }
                        pclose(p);
                    }
                }
            }
        }
    }

done:
    close(pipefd[0]);
    kill(cam_pid, SIGTERM);
    waitpid(cam_pid, NULL, 0);
    unlink("/tmp/tt_scan.pgm");
    free(yuv);
    if(!found && strcmp(cam_msg, "Scanning...") == 0) {
        snprintf(status, 64, "Camera scan cancelled");
    }
    return found;
}

static void ui_select_barcode(BarcodeStore* store, char barcode[18], char status[64]) {
    int sel = 0;
    while(1) {
        int total = store->count + 2;
        draw_header("TagTinker - Target Barcode", "F/X:Nav  Enter:Sel  Bksp:Del  Esc:Back");
        int start = sel >= 7 ? sel - 6 : 0;
        for(int row = 0; row < 7 && (start + row) < total; row++) {
            int idx = start + row;
            int y = 26 + row * 16;
            if(idx == sel) fill_rect(6, y - 2, UI_W - 12, 12, COL_PANEL);
            if(idx == 0) {
                draw_str(12, y, "+ Enter new barcode", sel == 0 ? COL_ACCENT : COL_TEXT, 1);
            } else if(idx == 1) {
                draw_str(12, y, "* Scan with Camera", sel == 1 ? COL_ACCENT : COL_TEXT, 1);
            } else {
                const char* bc = store->items[idx - 2];
                TagTinkerTagProfile prof;
                char line[56];
                if(tagtinker_barcode_to_profile(bc, &prof)) {
                    snprintf(line, sizeof(line), "%s (%ux%u)", bc, prof.width, prof.height);
                } else {
                    snprintf(line, sizeof(line), "%s", bc);
                }
                draw_str(12, y, line, idx == sel ? COL_ACCENT : COL_TEXT, 1);
            }
        }
        fb_flush();

        uint16_t k = wait_key(NULL);
        if(is_key_back(k)) return;
        if(is_key_up(k)) sel = (sel + total - 1) % total;
        else if(is_key_down(k)) sel = (sel + 1) % total;
        else if(k == KEY_BACKSPACE && sel >= 2) {
            int del_idx = sel - 2;
            for(int i = del_idx; i < store->count - 1; i++) {
                memcpy(store->items[i], store->items[i + 1], 18);
            }
            store->count--;
            save_barcodes(store);
            if(sel >= store->count + 2) sel = store->count + 1;
        } else if(is_key_ok(k)) {
            if(sel == 0) {
                ui_enter_barcode(barcode);
                remember_barcode(store, barcode);
            } else if(sel == 1) {
                (void)ui_scan_camera(store, barcode, status);
            } else {
                snprintf(barcode, 18, "%s", store->items[sel - 2]);
                remember_barcode(store, barcode);
            }
            return;
        }
    }
}

static void ui_send_bmp(const char* barcode, char status[64]) {
    bool has_bc = tagtinker_is_barcode_valid(barcode);
    BmpList list = {0};
    scan_all_bmps(&list);
    if(list.count == 0) {
        snprintf(status, 64, "No .bmp found (~/tagtinker-cardputer-zero)");
        return;
    }

    int sel = 0;
    uint8_t page = 0;
    while(1) {
        draw_header(has_bc ? "TagTinker - Select BMP" : "TagTinker - BMP Preview (no BC)",
                    "F/X:File  Z/C:Page  Enter:TX  Esc:Back");
        int start = sel >= 7 ? sel - 6 : 0;
        for(int row = 0; row < 7 && (start + row) < list.count; row++) {
            int idx = start + row;
            int y = 26 + row * 16;
            if(idx == sel) fill_rect(4, y - 2, 162, 12, COL_PANEL);
            draw_str(8, y, list.names[idx], idx == sel ? COL_ACCENT : COL_TEXT, 1);
        }

        TagTinkerBmp bmp;
        if(tagtinker_bmp_load(list.paths[sel], &bmp)) {
            int pw = bmp.width < 136 ? bmp.width : 136;
            int ph = bmp.height < 120 ? bmp.height : 120;
            int ox = 176, oy = 24;
            fill_rect(ox - 2, oy - 2, pw + 4, ph + 4, COL_PANEL);
            for(int y = 0; y < ph; y++) {
                uint32_t sy = (uint32_t)y * bmp.height / (uint32_t)ph;
                for(int x = 0; x < pw; x++) {
                    uint32_t sx = (uint32_t)x * bmp.width / (uint32_t)pw;
                    size_t idx = sy * bmp.width + sx;
                    uint16_t col = bmp.mono[idx] ? RGB565(240, 240, 240) : RGB565(10, 10, 10);
                    if(bmp.has_accent && bmp.accent[idx] == 0) col = COL_ERR;
                    g_ui.buf[(oy + y) * UI_W + (ox + x)] = col;
                }
            }
            char pg[24];
            snprintf(pg, sizeof(pg), "Page: %u", page);
            draw_str(176, UI_H - 28, pg, COL_WARN, 1);
            tagtinker_bmp_free(&bmp);
        }
        fb_flush();

        uint16_t k = wait_key(NULL);
        if(is_key_back(k)) return;
        if(is_key_up(k)) sel = (sel + list.count - 1) % list.count;
        else if(is_key_down(k)) sel = (sel + 1) % list.count;
        else if(is_key_left(k)) page = (uint8_t)((page + 7U) & 7U);
        else if(is_key_right(k)) page = (uint8_t)((page + 1U) & 7U);
        else if(is_key_ok(k)) {
            if(!has_bc) {
                snprintf(status, 64, "Set valid barcode first");
                return;
            }
            if(!g_ir_ready && !g_ir_via_sudo) {
                snprintf(status, 64, "No IR root rights (use sudo)");
                return;
            }
            draw_header("TagTinker - Transmitting...", list.names[sel]);
            draw_str(16, 60, "Sending IR frames (PP4 1.25MHz)...", COL_ACCENT, 1);
            fb_flush();

            if(g_ir_via_sudo && !g_ir_ready) {
                char pg_arg[8];
                snprintf(pg_arg, sizeof(pg_arg), "%u", page);
                const char* const argv[] = {
                    "sudo", "-n", "/usr/bin/tagtinker", "image",
                    barcode, list.paths[sel], "--page", pg_arg, NULL
                };
                snprintf(status, 64, run_sudo_ir(argv) ? "Image sent!" : "TX failed");
                return;
            }

            TagTinkerBmp tx_bmp;
            if(tagtinker_bmp_load(list.paths[sel], &tx_bmp)) {
                uint8_t plid[4];
                TagTinkerTagProfile prof = {0};
                tagtinker_barcode_to_plid(barcode, plid);
                tagtinker_barcode_to_profile(barcode, &prof);
                bool color_m = prof.known && (prof.type_code == 1503U || prof.type_code == 1605U);
                TagTinkerImagePayload payload;
                bool ok = tagtinker_encode_image_payload(
                    tx_bmp.mono, tx_bmp.width, tx_bmp.height, color_m,
                    color_m ? TagTinkerCompressionRaw : TagTinkerCompressionAuto, &payload);
                if(ok) {
                    uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
                    size_t len = tagtinker_make_ping_frame(frame, plid);
                    ok = tagtinker_ir_transmit(frame, len, color_m ? 400U : 250U, 2U);
                    if(ok) {
                        len = tagtinker_make_image_param_frame(
                            frame, plid, (uint16_t)payload.byte_count, payload.comp_type,
                            page, tx_bmp.width, tx_bmp.height, 0, 0);
                        ok = tagtinker_ir_transmit(frame, len, 10U, 2U);
                    }
                    size_t nf = payload.byte_count / TAGTINKER_IMAGE_DATA_BYTES_PER_FRAME;
                    for(size_t i = 0; ok && i < nf; i++) {
                        len = tagtinker_make_image_data_frame(
                            frame, plid, (uint16_t)i,
                            payload.data + i * TAGTINKER_IMAGE_DATA_BYTES_PER_FRAME);
                        ok = tagtinker_ir_transmit(frame, len, 3U, 2U);
                    }
                    if(ok) {
                        len = tagtinker_make_refresh_frame(frame, plid);
                        ok = tagtinker_ir_transmit(frame, len, 10U, 2U);
                    }
                    tagtinker_free_image_payload(&payload);
                }
                tagtinker_bmp_free(&tx_bmp);
                snprintf(status, 64, ok ? "Image sent!" : "TX failed");
            }
            return;
        }
    }
}

int tagtinker_ui_run(bool ir_ready) {
    if(!fb_open()) return 1;
    g_ui.ev_fd = open_keyboard_evdev();
    if(g_ui.ev_fd < 0) {
        fprintf(stderr, "ui: no evdev keyboard found (check input group or run with sudo)\n");
        ui_cleanup();
        return 1;
    }

    g_ir_ready = ir_ready;
    g_ir_via_sudo = (!ir_ready) && probe_sudo_ir();

    BarcodeStore bc_store;
    load_barcodes(&bc_store);
    char barcode[18] = {0};
    if(bc_store.count > 0) {
        snprintf(barcode, 18, "%s", bc_store.items[0]);
    }
    char status[64];
    if(g_ir_ready) {
        snprintf(status, 64, "Ready (GPIO12 PWM0+DMA)");
    } else if(g_ir_via_sudo) {
        snprintf(status, 64, "Ready (sudo IR)");
    } else {
        snprintf(status, 64, "No IR root (UI only; use sudo)");
    }
    uint8_t color_idx = 1; /* Green */
    uint8_t page = 0;
    int sel = 0;
    const int item_count = 7;

    while(1) {
        char items[7][48];
        snprintf(items[0], 48, "Broadcast: Debug Screen");
        snprintf(items[1], 48, "Broadcast: LED (%s)", tagtinker_led_color_name(color_idx));
        snprintf(items[2], 48, "Broadcast: Page (%u)", page);
        snprintf(items[3], 48, "Target: %s", barcode[0] ? barcode : "<enter barcode>");
        snprintf(items[4], 48, "Target: Send BMP Image");
        snprintf(items[5], 48, "Target: Ping / Wakeup (400)");
        snprintf(items[6], 48, "Quit");

        draw_header("TagTinker Cardputer Zero", "F/X:Nav  Z/C:Opt  Enter:OK  Esc:Exit");
        draw_str(6, 23, status, COL_WARN, 1);
        for(int i = 0; i < item_count; i++) {
            int y = 37 + i * 16;
            if(i == sel) fill_rect(6, y - 2, UI_W - 12, 12, COL_PANEL);
            draw_str(12, y, items[i], i == sel ? COL_ACCENT : COL_TEXT, 1);
        }
        fb_flush();

        uint16_t k = wait_key(NULL);
        if(is_key_back(k)) break;
        if(is_key_up(k)) sel = (sel + item_count - 1) % item_count;
        else if(is_key_down(k)) sel = (sel + 1) % item_count;
        else if(is_key_left(k)) {
            if(sel == 1) color_idx = (uint8_t)((color_idx + TAGTINKER_LED_COLOR_COUNT - 1U) % TAGTINKER_LED_COLOR_COUNT);
            if(sel == 2) page = (uint8_t)((page + 7U) & 7U);
        } else if(is_key_right(k)) {
            if(sel == 1) color_idx = (uint8_t)((color_idx + 1U) % TAGTINKER_LED_COLOR_COUNT);
            if(sel == 2) page = (uint8_t)((page + 1U) & 7U);
        } else if(is_key_ok(k)) {
            uint8_t frame[TAGTINKER_MAX_FRAME_SIZE];
            if(sel == 0) {
                if(!g_ir_ready && !g_ir_via_sudo) {
                    snprintf(status, 64, "No IR root rights (use sudo)");
                } else if(g_ir_via_sudo && !g_ir_ready) {
                    const char* const argv[] = {"sudo", "-n", "/usr/bin/tagtinker", "debug", NULL};
                    snprintf(status, 64, run_sudo_ir(argv) ? "Debug sent" : "TX err");
                } else {
                    size_t len = tagtinker_build_broadcast_debug_frame(frame);
                    snprintf(status, 64, tagtinker_ir_transmit(frame, len, 100, 1) ? "Debug sent" : "TX err");
                }
            } else if(sel == 1) {
                if(!g_ir_ready && !g_ir_via_sudo) {
                    snprintf(status, 64, "No IR root rights (use sudo)");
                } else if(g_ir_via_sudo && !g_ir_ready) {
                    const char* const argv[] = {
                        "sudo", "-n", "/usr/bin/tagtinker", "led", "broadcast",
                        tagtinker_led_color_name(color_idx), "5", NULL
                    };
                    snprintf(status, 64, run_sudo_ir(argv) ? "LED sent" : "TX err");
                } else {
                    size_t len = tagtinker_build_broadcast_led_frame(frame, 5, false, color_idx, TagTinkerLedEncSubcmd);
                    snprintf(status, 64, tagtinker_ir_transmit(frame, len, 100, 1) ? "LED sent" : "TX err");
                }
            } else if(sel == 2) {
                if(!g_ir_ready && !g_ir_via_sudo) {
                    snprintf(status, 64, "No IR root rights (use sudo)");
                } else if(g_ir_via_sudo && !g_ir_ready) {
                    char pg_arg[8];
                    snprintf(pg_arg, sizeof(pg_arg), "%u", page);
                    const char* const argv[] = {
                        "sudo", "-n", "/usr/bin/tagtinker", "page", "broadcast", pg_arg, NULL
                    };
                    snprintf(status, 64, run_sudo_ir(argv) ? "Page sent" : "TX err");
                } else {
                    size_t len = tagtinker_build_broadcast_page_frame(frame, page, false, 10);
                    snprintf(status, 64, tagtinker_ir_transmit(frame, len, 100, 1) ? "Page sent" : "TX err");
                }
            } else if(sel == 3) {
                ui_select_barcode(&bc_store, barcode, status);
            } else if(sel == 4) {
                ui_send_bmp(barcode, status);
            } else if(sel == 5) {
                uint8_t plid[4];
                if(!tagtinker_barcode_to_plid(barcode, plid)) {
                    snprintf(status, 64, "Set valid barcode first");
                } else if(!g_ir_ready && !g_ir_via_sudo) {
                    snprintf(status, 64, "No IR root rights (use sudo)");
                } else if(g_ir_via_sudo && !g_ir_ready) {
                    const char* const argv[] = {
                        "sudo", "-n", "/usr/bin/tagtinker", "wakeup", barcode, "400", NULL
                    };
                    snprintf(status, 64, run_sudo_ir(argv) ? "Wakeup sent" : "TX err");
                } else {
                    size_t len = tagtinker_make_ping_frame(frame, plid);
                    snprintf(status, 64, tagtinker_ir_transmit(frame, len, 400, 1) ? "Wakeup sent" : "TX err");
                }
            } else if(sel == 6) {
                break;
            }
        }
    }

    ui_cleanup();
    return 0;
}
