/*
 * Native BCM2837 (Cardputer Zero / RPi CM0) IR transmitter API.
 *
 * Uses GPIO12 (ALT0 = PWM0) in serializer mode fed by DMA for
 * jitter-free 1.25 MHz carrier PP4 modulation.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    bool dry_run;
    int dma_channel;
    bool verbose;
} TagTinkerIrConfig;

bool tagtinker_ir_init(const TagTinkerIrConfig* cfg);
void tagtinker_ir_deinit(void);

/*
 * Transmit an ESL frame using PP4 modulation at 1.25 MHz carrier.
 * repeats: number of repeats (high bit 0x8000 masked off for legacy compat).
 * delay: inter-repeat gap in units of 500 us.
 */
bool tagtinker_ir_transmit(const uint8_t* data, size_t len, uint16_t repeats, uint8_t delay);

void tagtinker_ir_stop(void);
