// Copyright 2026 Eric Molitor (@emolitor)
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdbool.h>
#include <string.h>
#include <hal.h>
#include "wear_leveling.h"
#include "wear_leveling_internal.h"
#include "wear_leveling_banked.h"

/*
    The flash of the two-bank backing store (drivers/wear_leveling/wear_leveling_banked.c)
    on ChibiOS' embedded flash driver.

    The region is given by the linker script, which also keeps the firmware
    out of it:

        __wear_leveling_offset__    offset of bank 0 in the flash
        __wear_leveling_size__      size of both banks

    The flash driver runs only for the duration of an erase or a program: it
    is started before and stopped after each one, so the flash controller is
    locked whenever nothing is being written. Reads go to the memory mapped
    flash.
*/

extern uint8_t __wear_leveling_offset__[];
extern uint8_t __wear_leveling_size__[];

#define REGION_OFFSET ((flash_offset_t)(uintptr_t)__wear_leveling_offset__)
#define REGION_SIZE ((uint32_t)(uintptr_t)__wear_leveling_size__)
#define SECTOR_SIZE ((WEAR_LEVELING_BANKED_SECTOR_PAGES) * (WEAR_LEVELING_BANKED_PAGE_SIZE))

#if defined(USE_XHAL)
// XHAL: the driver is an object, its flash interface a member of it.
#    define efl_start() (drvStart(&EFLD1, NULL) == HAL_RET_SUCCESS)
#    define efl_stop() drvStop(&EFLD1)
#    define efl_descriptor() flsGetDescriptor(&EFLD1.fls)
#    define efl_erase_sector(sector) flsStartEraseSector(&EFLD1.fls, sector)
#    define efl_program(offset, n, data) flsProgram(&EFLD1.fls, offset, n, data)
#    define efl_wait_erase() flashWaitErase(&EFLD1)
#else
#    define efl_start() (eflStart(&EFLD1, NULL) == HAL_RET_SUCCESS)
#    define efl_stop() eflStop(&EFLD1)
#    define efl_descriptor() flashGetDescriptor(&EFLD1)
#    define efl_erase_sector(sector) flashStartEraseSector(&EFLD1, sector)
#    define efl_program(offset, n, data) flashProgram(&EFLD1, offset, n, data)
#    define efl_wait_erase() flashWaitErase((BaseFlash *)&EFLD1)
#endif

/**
 * The region and the flash must be what the banks were laid out for.
 */
static bool region_is_usable(void) {
    const flash_descriptor_t *desc = efl_descriptor();
    // clang-format off
    return (desc->attributes & FLASH_ATTR_ERASED_IS_ONE) != 0
#if defined(FLASH_ATTR_MEMORY_MAPPED)
        && (desc->attributes & FLASH_ATTR_MEMORY_MAPPED) != 0
#endif
        && desc->sectors == NULL
        && desc->sectors_size == SECTOR_SIZE
        && desc->page_size == (WEAR_LEVELING_BANKED_PAGE_SIZE)
        && REGION_SIZE == 2 * (WEAR_LEVELING_BANKED_BANK_SIZE)
        && REGION_OFFSET % SECTOR_SIZE == 0
        && REGION_OFFSET + REGION_SIZE <= desc->size;
    // clang-format on
}

static inline flash_offset_t page_offset(uint8_t bank, uint8_t page) {
    return REGION_OFFSET + (flash_offset_t)bank * (WEAR_LEVELING_BANKED_BANK_SIZE) + (flash_offset_t)page * (WEAR_LEVELING_BANKED_PAGE_SIZE);
}

bool wear_leveling_banked_flash_erase(uint8_t bank, uint8_t sector) {
    if (!region_is_usable() || !efl_start()) {
        return false;
    }
    const flash_sector_t flash_sector = (flash_sector_t)(page_offset(bank, 0) / SECTOR_SIZE) + sector;
    flash_error_t        status       = efl_erase_sector(flash_sector);
    if (status == FLASH_NO_ERROR || status == FLASH_BUSY_ERASING) {
        status = efl_wait_erase();
    }
    efl_stop();
    return status == FLASH_NO_ERROR;
}

bool wear_leveling_banked_flash_program(uint8_t bank, uint8_t page, const uint8_t *data) {
    if (!region_is_usable() || !efl_start()) {
        return false;
    }
    const flash_error_t status = efl_program(page_offset(bank, page), (WEAR_LEVELING_BANKED_PAGE_SIZE), data);
    efl_stop();
    return status == FLASH_NO_ERROR;
}

void wear_leveling_banked_flash_read(uint8_t bank, uint8_t page, uint16_t offset, uint8_t *data, uint16_t length) {
    if (!region_is_usable()) {
        // Reads as erased: there is no generation, and nothing can be written.
        memset(data, 0xFF, length);
        return;
    }
    memcpy(data, efl_descriptor()->address + page_offset(bank, page) + offset, length);
}
