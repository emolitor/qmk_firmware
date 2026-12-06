// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* RCC_RSTSCKR as it was at start-up, before keyboard_pre_init_kb() cleared
 * the reset flags. */
uint32_t ch32v205r_evt_reset_flags(void);

/* The reset marker register as it was at start-up. */
uint16_t ch32v205r_evt_reset_marker(void);

/* This start-up follows QK_BOOT: bootmagic does not run. */
bool ch32v205r_evt_after_bootloader_jump(void);
