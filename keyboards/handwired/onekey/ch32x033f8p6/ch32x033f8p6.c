// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#include <ch.h>

#include "quantum.h"
#include "bootloader.h"

/* There is no bootloader that QMK enters yet: QK_BOOT resets the MCU like
   QK_REBOOT. */
void bootloader_jump(void) {
    mcu_reset();
}

/* System reset through the PFIC. */
void mcu_reset(void) {
    chSysDisable();
    *(volatile uint32_t *)(QINGKE_PFIC_BASE + QINGKE_PFIC_SCTLR) = QINGKE_PFIC_SCTLR_SYSRST;
    while (true) {
    }
}
