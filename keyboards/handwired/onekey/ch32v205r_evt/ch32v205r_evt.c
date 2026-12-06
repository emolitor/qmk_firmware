// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#include <ch.h>

#include "bootloader.h"

/*
 * The board is flashed through its debug header, there is no bootloader to
 * enter: QK_BOOT and QK_REBOOT are both a system reset requested from the
 * interrupt controller.
 */
void bootloader_jump(void) {
    mcu_reset();
}

void mcu_reset(void) {
    *(volatile uint32_t *)(QINGKE_PFIC_BASE + QINGKE_PFIC_SCTLR) = QINGKE_PFIC_SCTLR_SYSRST;
    while (true) {
    }
}
