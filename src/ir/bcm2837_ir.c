/*
 * Native BCM2837 (Cardputer Zero / Raspberry Pi CM0) PWM0 + DMA IR driver.
 *
 * Drives GPIO12 (ALT0 = PWM0) in 32-bit serializer mode at 2.5 MHz bit clock
 * (PLLD 500 MHz / 200), generating a 1.25 MHz carrier (0b10) and off (0b00)
 * fed via DMA channel DREQ 5 (PWM) with zero CPU timing jitter.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#include "tagtinker_ir.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* BCM2837 peripheral offsets */
#define DEFAULT_PERIPH_BASE 0x3F000000U
#define BUS_PERIPH_BASE     0x7E000000U

#define DMA_OFFSET          0x00007000U
#define CM_OFFSET           0x00101000U
#define GPIO_OFFSET         0x00200000U
#define PWM_OFFSET          0x0020C000U
#define PAGE_SZ             4096U

/* GPIO12 -> GPFSEL1 bits 8:6, ALT0 = 0b100 */
#define GPFSEL1_IDX         1
#define GPIO12_SHIFT        6
#define GPIO_ALT0           4U

/* Clock Manager PWM registers */
#define CM_PWMCTL_IDX       (0xA0 / 4)
#define CM_PWMDIV_IDX       (0xA4 / 4)
#define CM_PASSWD           (0x5AU << 24)
#define CM_CTL_SRC_PLLD     6U
#define CM_CTL_ENAB         (1U << 4)
#define CM_CTL_BUSY         (1U << 7)

/* PWM registers (word offsets) */
#define PWM_CTL_IDX         (0x00 / 4)
#define PWM_STA_IDX         (0x04 / 4)
#define PWM_DMAC_IDX        (0x08 / 4)
#define PWM_RNG1_IDX        (0x10 / 4)
#define PWM_DAT1_IDX        (0x14 / 4)
#define PWM_FIF1_OFFSET     0x18U

#define PWM_CTL_PWEN1       (1U << 0)
#define PWM_CTL_MODE1       (1U << 1) /* 1 = Serializer */
#define PWM_CTL_USEF1       (1U << 5)
#define PWM_CTL_CLRF1       (1U << 6)
#define PWM_DMAC_ENAB       (1U << 31)

/* DMA registers (word offsets per channel, stride 0x100) */
#define DMA_CS_IDX          (0x00 / 4)
#define DMA_CONBLK_AD_IDX   (0x04 / 4)
#define DMA_TI_NO_WIDE_BURSTS (1U << 26)
#define DMA_TI_WAIT_RESP    (1U << 3)
#define DMA_TI_DEST_DREQ    (1U << 6)
#define DMA_TI_SRC_INC      (1U << 8)
#define DMA_TI_PERMAP_PWM   (5U << 16)
#define DMA_CS_ACTIVE       (1U << 0)
#define DMA_CS_END          (1U << 1)
#define DMA_CS_RESET        (1U << 31)

/* VideoCore mailbox ioctl */
#define VCIO_DEVICE         "/dev/vcio"
#define IOCTL_MBOX_PROPERTY _IOWR(100, 0, char*)
#define MBOX_TAG_ALLOC_MEM  0x3000CU
#define MBOX_TAG_LOCK_MEM   0x3000DU
#define MBOX_TAG_UNLOCK_MEM 0x3000EU
#define MBOX_TAG_FREE_MEM   0x3000FU
#define MEM_FLAG_DIRECT     (1U << 2)
#define MEM_FLAG_COHERENT   (1U << 3)

/*
 * PP4 timings at 1.25 MHz carrier (2.5 MHz bit clock, 1 carrier cycle = 2 bits = 0.8 us):
 *   Burst:  40.3 us -> 50 cycles
 *   Sym 0:  60.5 us -> 76 cycles
 *   Sym 1: 181.4 us -> 227 cycles
 *   Sym 2: 121.0 us -> 151 cycles
 *   Sym 3: 241.9 us -> 302 cycles
 */
#define PP4_BURST_CYCLES    50U
static const uint16_t pp4_gap_cycles[4] = {
    76U,  /* symbol 0: ~60.8 us */
    302U, /* symbol 3: ~241.6 us */
    151U, /* symbol 2: ~120.8 us */
    227U, /* symbol 1: ~181.6 us */
};

/* Max 255-byte frame: ~1020 symbols * 352 cycles + trailer -> ~90k words (~360 KB) */
#define DMA_BUF_BYTES       (512U * 1024U)
#define DMA_MAX_WORDS       ((DMA_BUF_BYTES - 256U) / sizeof(uint32_t))

typedef struct {
    uint32_t ti;
    uint32_t source_ad;
    uint32_t dest_ad;
    uint32_t txfr_len;
    uint32_t stride;
    uint32_t nextconbk;
    uint32_t res1;
    uint32_t res2;
} DmaControlBlock;

typedef struct {
    DmaControlBlock cb;
    uint32_t pad[56]; /* align samples to 256 bytes */
    uint32_t samples[];
} DmaArena;

static struct {
    bool initialized;
    bool dry_run;
    bool verbose;
    int dma_chan;
    volatile sig_atomic_t stop_requested;

    uint32_t periph_base;
    int mem_fd;
    int mbox_fd;
    uint32_t mbox_handle;
    uint32_t mbox_bus_addr;

    volatile uint32_t* gpio;
    volatile uint32_t* cm;
    volatile uint32_t* pwm;
    volatile uint32_t* dma_all;
    volatile uint32_t* dma;
    DmaArena* arena;
    uint32_t saved_gpfsel1;
} g_ir = {
    .mem_fd = -1,
    .mbox_fd = -1,
    .dma_chan = 5,
};

static void sleep_us(uint64_t us) {
    struct timespec ts = {
        .tv_sec = (time_t)(us / 1000000ULL),
        .tv_nsec = (long)((us % 1000000ULL) * 1000ULL),
    };
    nanosleep(&ts, NULL);
}

static uint32_t detect_periph_base(void) {
    FILE* f = fopen("/proc/device-tree/soc/ranges", "rb");
    if(!f) return DEFAULT_PERIPH_BASE;
    uint8_t buf[12];
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if(n >= 8) {
        uint32_t addr = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) |
                        ((uint32_t)buf[6] << 8) | (uint32_t)buf[7];
        if(addr != 0U) return addr;
        if(n >= 12) {
            addr = ((uint32_t)buf[8] << 24) | ((uint32_t)buf[9] << 16) |
                   ((uint32_t)buf[10] << 8) | (uint32_t)buf[11];
            if(addr != 0U) return addr;
        }
    }
    return DEFAULT_PERIPH_BASE;
}

static int mbox_call(uint32_t* buf) {
    return ioctl(g_ir.mbox_fd, IOCTL_MBOX_PROPERTY, buf);
}

static uint32_t mbox_alloc_mem(uint32_t size, uint32_t align, uint32_t flags) {
    uint32_t p[9] = {sizeof(p), 0, MBOX_TAG_ALLOC_MEM, 12, 12, size, align, flags, 0};
    if(mbox_call(p) < 0 || p[1] != 0x80000000U) return 0;
    return p[5];
}

static uint32_t mbox_lock_mem(uint32_t handle) {
    uint32_t p[7] = {sizeof(p), 0, MBOX_TAG_LOCK_MEM, 4, 4, handle, 0};
    if(mbox_call(p) < 0 || p[1] != 0x80000000U) return 0;
    return p[5];
}

static void mbox_unlock_mem(uint32_t handle) {
    uint32_t p[7] = {sizeof(p), 0, MBOX_TAG_UNLOCK_MEM, 4, 4, handle, 0};
    (void)mbox_call(p);
}

static void mbox_free_mem(uint32_t handle) {
    uint32_t p[7] = {sizeof(p), 0, MBOX_TAG_FREE_MEM, 4, 4, handle, 0};
    (void)mbox_call(p);
}

static volatile uint32_t* map_periph(uint32_t offset) {
    void* ptr = mmap(
        NULL,
        PAGE_SZ,
        PROT_READ | PROT_WRITE,
        MAP_SHARED,
        g_ir.mem_fd,
        (off_t)(g_ir.periph_base + offset));
    if(ptr == MAP_FAILED) return NULL;
    return (volatile uint32_t*)ptr;
}

typedef struct {
    uint32_t* words;
    size_t max_words;
    size_t word_idx;
    uint32_t cur_word;
    int bit_pos; /* 31 down to 0, MSB-first for PWM serializer */
} BitstreamBuilder;

static inline bool bs_push_pair(BitstreamBuilder* bs, uint8_t pair2) {
    /* Shift 2 bits MSB-first into cur_word */
    bs->cur_word |= ((uint32_t)(pair2 & 3U)) << (bs->bit_pos - 1);
    bs->bit_pos -= 2;
    if(bs->bit_pos < 0) {
        if(bs->word_idx >= bs->max_words) return false;
        bs->words[bs->word_idx++] = bs->cur_word;
        bs->cur_word = 0;
        bs->bit_pos = 31;
    }
    return true;
}

static bool bs_push_cycles(BitstreamBuilder* bs, uint32_t cycles, bool carrier_on) {
    uint8_t pair = carrier_on ? 0x02U : 0x00U; /* 0b10 = 1.25 MHz, 0b00 = off */
    for(uint32_t i = 0; i < cycles; i++) {
        if(!bs_push_pair(bs, pair)) return false;
    }
    return true;
}

static size_t encode_pp4_bitstream(
    const uint8_t* data,
    size_t len,
    uint32_t* out_words,
    size_t max_words) {
    BitstreamBuilder bs = {
        .words = out_words,
        .max_words = max_words,
        .word_idx = 0,
        .cur_word = 0,
        .bit_pos = 31,
    };

    for(size_t i = 0; i < len; i++) {
        uint8_t b = data[i];
        for(int sym = 0; sym < 4; sym++) {
            uint8_t symbol = b & 0x03U;
            b >>= 2;
            if(!bs_push_cycles(&bs, PP4_BURST_CYCLES, true)) return 0;
            if(!bs_push_cycles(&bs, pp4_gap_cycles[symbol], false)) return 0;
        }
    }
    /* Closing burst + trailing idle zero word so GPIO12 ends low */
    if(!bs_push_cycles(&bs, PP4_BURST_CYCLES, true)) return 0;
    if(bs.bit_pos != 31) {
        if(bs.word_idx >= bs.max_words) return 0;
        bs.words[bs.word_idx++] = bs.cur_word;
    }
    if(bs.word_idx >= bs.max_words) return 0;
    bs.words[bs.word_idx++] = 0U;
    return bs.word_idx;
}

static void setup_pwm_clock_2_5mhz(void) {
    /* Stop PWM and clock before changing divider */
    g_ir.pwm[PWM_CTL_IDX] = 0;
    sleep_us(10);
    g_ir.cm[CM_PWMCTL_IDX] = CM_PASSWD | CM_CTL_SRC_PLLD;
    while(g_ir.cm[CM_PWMCTL_IDX] & CM_CTL_BUSY) {
        sleep_us(10);
    }
    /* 500 MHz / 200 = 2.500 MHz */
    g_ir.cm[CM_PWMDIV_IDX] = CM_PASSWD | (200U << 12);
    g_ir.cm[CM_PWMCTL_IDX] = CM_PASSWD | CM_CTL_SRC_PLLD | CM_CTL_ENAB;
    while(!(g_ir.cm[CM_PWMCTL_IDX] & CM_CTL_BUSY)) {
        sleep_us(10);
    }
}

bool tagtinker_ir_init(const TagTinkerIrConfig* cfg) {
    if(g_ir.initialized) return true;

    g_ir.dry_run = cfg ? cfg->dry_run : false;
    g_ir.verbose = cfg ? cfg->verbose : false;
    g_ir.dma_chan = (cfg && cfg->dma_channel >= 0 && cfg->dma_channel <= 14) ? cfg->dma_channel : 5;
    g_ir.stop_requested = 0;

    if(g_ir.dry_run) {
        g_ir.arena = calloc(1, DMA_BUF_BYTES);
        if(!g_ir.arena) return false;
        g_ir.initialized = true;
        return true;
    }

    g_ir.periph_base = detect_periph_base();

    g_ir.mem_fd = open("/dev/mem", O_RDWR | O_SYNC);
    if(g_ir.mem_fd < 0) {
        fprintf(stderr, "ir: failed to open /dev/mem (%s). Run with sudo or CAP_SYS_RAWIO.\n", strerror(errno));
        return false;
    }

    g_ir.mbox_fd = open(VCIO_DEVICE, 0);
    if(g_ir.mbox_fd < 0) {
        fprintf(stderr, "ir: failed to open %s (%s). Are you on a Raspberry Pi / CM0?\n", VCIO_DEVICE, strerror(errno));
        tagtinker_ir_deinit();
        return false;
    }

    g_ir.gpio = map_periph(GPIO_OFFSET);
    g_ir.cm = map_periph(CM_OFFSET);
    g_ir.pwm = map_periph(PWM_OFFSET);
    g_ir.dma_all = map_periph(DMA_OFFSET);
    if(!g_ir.gpio || !g_ir.cm || !g_ir.pwm || !g_ir.dma_all) {
        fprintf(stderr, "ir: mmap peripheral registers failed\n");
        tagtinker_ir_deinit();
        return false;
    }
    g_ir.dma = g_ir.dma_all + (g_ir.dma_chan * (0x100 / 4));

    g_ir.mbox_handle = mbox_alloc_mem(DMA_BUF_BYTES, PAGE_SZ, MEM_FLAG_DIRECT | MEM_FLAG_COHERENT);
    if(!g_ir.mbox_handle) {
        fprintf(stderr, "ir: mailbox alloc failed\n");
        tagtinker_ir_deinit();
        return false;
    }
    g_ir.mbox_bus_addr = mbox_lock_mem(g_ir.mbox_handle);
    if(!g_ir.mbox_bus_addr) {
        fprintf(stderr, "ir: mailbox lock failed\n");
        tagtinker_ir_deinit();
        return false;
    }

    uint32_t phys = g_ir.mbox_bus_addr & 0x3FFFFFFFU;
    void* arena_ptr = mmap(NULL, DMA_BUF_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, g_ir.mem_fd, (off_t)phys);
    if(arena_ptr == MAP_FAILED) {
        fprintf(stderr, "ir: mmap DMA buffer failed (%s)\n", strerror(errno));
        tagtinker_ir_deinit();
        return false;
    }
    g_ir.arena = (DmaArena*)arena_ptr;
    memset(g_ir.arena, 0, sizeof(DmaControlBlock));

    /* Configure GPIO12 -> ALT0 (PWM0) */
    g_ir.saved_gpfsel1 = g_ir.gpio[GPFSEL1_IDX];
    uint32_t sel = g_ir.saved_gpfsel1;
    sel &= ~(7U << GPIO12_SHIFT);
    sel |= (GPIO_ALT0 << GPIO12_SHIFT);
    g_ir.gpio[GPFSEL1_IDX] = sel;

    setup_pwm_clock_2_5mhz();

    /* Configure PWM0: 32-bit serializer using FIFO + DMA */
    g_ir.pwm[PWM_CTL_IDX] = 0;
    g_ir.pwm[PWM_RNG1_IDX] = 32U;
    g_ir.pwm[PWM_DAT1_IDX] = 0U;
    g_ir.pwm[PWM_DMAC_IDX] = PWM_DMAC_ENAB | (7U << 8) | 7U;
    g_ir.pwm[PWM_CTL_IDX] = PWM_CTL_CLRF1 | PWM_CTL_USEF1 | PWM_CTL_MODE1 | PWM_CTL_PWEN1;

    g_ir.initialized = true;
    return true;
}

void tagtinker_ir_deinit(void) {
    if(g_ir.dry_run) {
        free(g_ir.arena);
        g_ir.arena = NULL;
        g_ir.initialized = false;
        return;
    }

    if(g_ir.dma) {
        g_ir.dma[DMA_CS_IDX] = DMA_CS_RESET;
    }
    if(g_ir.pwm) {
        g_ir.pwm[PWM_CTL_IDX] = 0;
        g_ir.pwm[PWM_DMAC_IDX] = 0;
    }
    if(g_ir.gpio && g_ir.initialized) {
        g_ir.gpio[GPFSEL1_IDX] = g_ir.saved_gpfsel1;
    }

    if(g_ir.arena) {
        munmap(g_ir.arena, DMA_BUF_BYTES);
        g_ir.arena = NULL;
    }
    if(g_ir.mbox_bus_addr && g_ir.mbox_fd >= 0) {
        mbox_unlock_mem(g_ir.mbox_handle);
        g_ir.mbox_bus_addr = 0;
    }
    if(g_ir.mbox_handle && g_ir.mbox_fd >= 0) {
        mbox_free_mem(g_ir.mbox_handle);
        g_ir.mbox_handle = 0;
    }

    if(g_ir.gpio) { munmap((void*)g_ir.gpio, PAGE_SZ); g_ir.gpio = NULL; }
    if(g_ir.cm) { munmap((void*)g_ir.cm, PAGE_SZ); g_ir.cm = NULL; }
    if(g_ir.pwm) { munmap((void*)g_ir.pwm, PAGE_SZ); g_ir.pwm = NULL; }
    if(g_ir.dma_all) { munmap((void*)g_ir.dma_all, PAGE_SZ); g_ir.dma_all = NULL; g_ir.dma = NULL; }

    if(g_ir.mbox_fd >= 0) { close(g_ir.mbox_fd); g_ir.mbox_fd = -1; }
    if(g_ir.mem_fd >= 0) { close(g_ir.mem_fd); g_ir.mem_fd = -1; }

    g_ir.initialized = false;
}

static bool dma_send_words(size_t word_count) {
    uint32_t samples_bus = g_ir.mbox_bus_addr + (uint32_t)offsetof(DmaArena, samples);
    uint32_t cb_bus = g_ir.mbox_bus_addr;

    g_ir.arena->cb.ti = DMA_TI_NO_WIDE_BURSTS | DMA_TI_WAIT_RESP |
                        DMA_TI_DEST_DREQ | DMA_TI_SRC_INC | DMA_TI_PERMAP_PWM;
    g_ir.arena->cb.source_ad = samples_bus;
    g_ir.arena->cb.dest_ad = BUS_PERIPH_BASE + PWM_OFFSET + PWM_FIF1_OFFSET;
    g_ir.arena->cb.txfr_len = (uint32_t)(word_count * sizeof(uint32_t));
    g_ir.arena->cb.stride = 0;
    g_ir.arena->cb.nextconbk = 0;

    g_ir.pwm[PWM_CTL_IDX] = PWM_CTL_CLRF1 | PWM_CTL_USEF1 | PWM_CTL_MODE1 | PWM_CTL_PWEN1;
    g_ir.dma[DMA_CS_IDX] = DMA_CS_RESET;
    sleep_us(5);
    g_ir.dma[DMA_CS_IDX] = DMA_CS_END;
    g_ir.dma[DMA_CONBLK_AD_IDX] = cb_bus;
    g_ir.dma[DMA_CS_IDX] = DMA_CS_ACTIVE;

    /* Expected duration: word_count * 32 bits * 0.4 us = word_count * 12.8 us */
    uint64_t expected_us = (uint64_t)word_count * 128ULL / 10ULL;
    if(expected_us > 100U) sleep_us(expected_us - 50U);

    uint32_t timeout = 100000U;
    while((g_ir.dma[DMA_CS_IDX] & DMA_CS_ACTIVE) && timeout-- > 0) {
        if(g_ir.stop_requested) {
            g_ir.dma[DMA_CS_IDX] = DMA_CS_RESET;
            return false;
        }
        sleep_us(10);
    }
    g_ir.dma[DMA_CS_IDX] = DMA_CS_END;
    return timeout > 0;
}

bool tagtinker_ir_transmit(const uint8_t* data, size_t len, uint16_t repeats_raw, uint8_t delay) {
    if(!g_ir.initialized || !data || len == 0 || len > 255) return false;

    g_ir.stop_requested = 0;
    uint32_t repeats = repeats_raw & 0x7FFFU;

    size_t word_count = encode_pp4_bitstream(data, len, g_ir.arena->samples, DMA_MAX_WORDS);
    if(word_count == 0) {
        fprintf(stderr, "ir: frame too large for DMA buffer (%zu bytes)\n", len);
        return false;
    }

    if(g_ir.dry_run) {
        double frame_ms = (double)word_count * 32.0 * 0.0004;
        printf("[DRY-RUN] len=%zuB repeats=%u delay=%u*500us words=%zu (%.2f ms/frame) data=",
               len, repeats + 1U, delay, word_count, frame_ms);
        for(size_t i = 0; i < len && i < 16; i++) printf("%02X", data[i]);
        if(len > 16) printf("...");
        printf("\n");
        return true;
    }

    for(uint32_t rep = 0; rep <= repeats; rep++) {
        if(g_ir.stop_requested) return false;
        if(!dma_send_words(word_count)) return false;
        if(rep < repeats && delay > 0) {
            sleep_us((uint64_t)delay * 500ULL);
        }
    }
    return true;
}

void tagtinker_ir_stop(void) {
    g_ir.stop_requested = 1;
}
