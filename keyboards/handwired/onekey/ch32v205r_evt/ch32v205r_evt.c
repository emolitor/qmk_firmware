// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#include <ch.h>

#include "quantum.h"
#include "bootloader.h"
#include "ch32v205r_evt.h"

/*
 * The board is flashed through its debug header, there is no bootloader to
 * enter: QK_BOOT and QK_REBOOT are both a system reset requested from the
 * interrupt controller.
 *
 * Bootmagic clears the settings and calls bootloader_jump(). With the key
 * still held, the start-up after that reset would do it again, and again:
 * QK_BOOT leaves a marker in a backup register, and the start-up that finds
 * it skips bootmagic. The marker is read and cleared at every start-up, and
 * believed only after a software reset with no power-on reset since the
 * flags were last cleared: a marker kept by VBAT across a power cut never
 * stops bootmagic at power on.
 */

/* The power control register and the first backup data register (reference
 * manual, chapters 2 and 4), which the device header does not describe. The
 * backup registers keep their contents across a system reset; writing them
 * needs PWR_CTLR.DBP. BKP_TPCTLR is never written: PC13, the key, is also the
 * tamper pin. */
#define EVT_PWR_CTLR (*(volatile uint32_t *)0x40007000U)
#define EVT_PWR_CTLR_DBP (1U << 8)
#define EVT_BKP_DATAR1 (*(volatile uint32_t *)0x40006C04U)

#define EVT_BOOT_MARKER 0xB007U

static uint32_t reset_flags;
static uint16_t reset_marker;
static bool     after_bootloader_jump;

/* Clocks the power and backup interfaces and unlocks the backup domain. */
static void backup_access(void) {
    RCC->PB1PCENR |= RCC_PB1PCENR_PWREN | RCC_PB1PCENR_BKPEN;
    (void)RCC->PB1PCENR;
    EVT_PWR_CTLR |= EVT_PWR_CTLR_DBP;
}

void keyboard_pre_init_kb(void) {
    chSysLock();
    backup_access();
    reset_flags = RCC->RSTSCKR;
    /* The flags add up from one reset to the next until they are cleared. */
    RCC->RSTSCKR |= RCC_RSTSCKR_RMVF;
    chSysUnlock();

    reset_marker   = (uint16_t)EVT_BKP_DATAR1;
    EVT_BKP_DATAR1 = 0U;
    after_bootloader_jump = (reset_marker == EVT_BOOT_MARKER) && ((reset_flags & RCC_RSTSCKR_SFTRSTF) != 0U) && ((reset_flags & RCC_RSTSCKR_PORRSTF) == 0U);

    keyboard_pre_init_user();
}

uint32_t ch32v205r_evt_reset_flags(void) {
    return reset_flags;
}

uint16_t ch32v205r_evt_reset_marker(void) {
    return reset_marker;
}

bool ch32v205r_evt_after_bootloader_jump(void) {
    return after_bootloader_jump;
}

#ifdef BOOTMAGIC_ENABLE
bool bootmagic_should_reset(void) {
    if (after_bootloader_jump) {
        return false;
    }
    return matrix_get_row(BOOTMAGIC_ROW) & (1 << BOOTMAGIC_COLUMN);
}
#endif

void bootloader_jump(void) {
    chSysLock();
    backup_access();
    EVT_BKP_DATAR1 = EVT_BOOT_MARKER;
    mcu_reset();
}

void mcu_reset(void) {
    *(volatile uint32_t *)(QINGKE_PFIC_BASE + QINGKE_PFIC_SCTLR) = QINGKE_PFIC_SCTLR_SYSRST;
    while (true) {
    }
}
