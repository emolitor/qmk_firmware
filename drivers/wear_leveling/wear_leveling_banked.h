// Copyright 2026 Eric Molitor (@emolitor)
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

/*
    Two-bank, page-aware backing store for the wear leveling algorithm.

    For flash that programs whole pages and that must not be trusted after a
    power cut: nothing is ever programmed twice between two erases, every page
    carries a checksum, and a new generation of the data is committed in the
    other bank before the old one is retired. At any moment at least one bank
    holds a complete, checked generation.

    Use it with WEAR_LEVELING_DRIVER = custom, BACKING_STORE_WRITE_SIZE 8 and

        WEAR_LEVELING_BACKING_SIZE = WEAR_LEVELING_LOGICAL_SIZE + 8 + 8 * slots

    where slots is the number of write log entries of one generation. One bank
    is 2 + slots pages:

        page 0          header: magic, geometry, sequence, checksums. It is
                        programmed last and is the commit of its generation.
        page 1          the logical data followed by the wear leveling
                        algorithm's 8 byte hash, exactly as it wrote them.
        page 2 + i      write log entry i (virtual address LOGICAL + 8 + 8 * i),
                        with its slot number and a checksum that includes the
                        generation's sequence.

    The platform supplies the three flash functions below.
*/

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef WEAR_LEVELING_BANKED_PAGE_SIZE
#    define WEAR_LEVELING_BANKED_PAGE_SIZE 256
#endif

// Pages of one erase unit ("sector"). A bank is a whole number of them.
#ifndef WEAR_LEVELING_BANKED_SECTOR_PAGES
#    define WEAR_LEVELING_BANKED_SECTOR_PAGES 8
#endif

// A generation with write log entries, or a log page that is not blank, is
// copied into the other bank at every start-up: the page after the last entry
// may hold a program that a power cut interrupted and that reads as blank.
// With 0 only a log page that is not blank is copied at start-up. In both
// cases a generation that an earlier session wrote is copied before the first
// append to it.
#ifndef WEAR_LEVELING_BANKED_REPACK_EVERY_BOOT
#    define WEAR_LEVELING_BANKED_REPACK_EVERY_BOOT 1
#endif

#define WEAR_LEVELING_BANKED_SLOTS (((WEAR_LEVELING_BACKING_SIZE) - (WEAR_LEVELING_LOGICAL_SIZE) - 8) / 8)
#define WEAR_LEVELING_BANKED_PAGES (2 + (WEAR_LEVELING_BANKED_SLOTS))
#define WEAR_LEVELING_BANKED_SECTORS ((WEAR_LEVELING_BANKED_PAGES) / (WEAR_LEVELING_BANKED_SECTOR_PAGES))
#define WEAR_LEVELING_BANKED_BANK_SIZE ((WEAR_LEVELING_BANKED_PAGES) * (WEAR_LEVELING_BANKED_PAGE_SIZE))

#define WEAR_LEVELING_BANKED_NO_BANK 0xFF

/**
 * Erases one sector of a bank (0 or 1). The caller checks that it reads blank.
 *
 * @return false if the flash driver reported an error
 */
bool wear_leveling_banked_flash_erase(uint8_t bank, uint8_t sector);

/**
 * Programs one whole page of a bank. The caller reads it back.
 *
 * @return false if the flash driver reported an error
 */
bool wear_leveling_banked_flash_program(uint8_t bank, uint8_t page, const uint8_t *data);

/**
 * Reads from one page of a bank. Cannot fail.
 */
void wear_leveling_banked_flash_read(uint8_t bank, uint8_t page, uint16_t offset, uint8_t *data, uint16_t length);

/**
 * What a bank held when the backing store was initialised.
 */
enum {
    WEAR_LEVELING_BANKED_BANK_BLANK = 0, // every page reads erased
    WEAR_LEVELING_BANKED_BANK_VALID,     // a committed generation
    WEAR_LEVELING_BANKED_BANK_DIRTY      // anything else
};

/**
 * Why the store refuses changes. The first reason is kept.
 */
enum {
    WEAR_LEVELING_BANKED_OK = 0,
    WEAR_LEVELING_BANKED_FAULT_ERASE,    // a sector did not read blank after its erase
    WEAR_LEVELING_BANKED_FAULT_DATA,     // the data page did not read back
    WEAR_LEVELING_BANKED_FAULT_HEADER,   // the header did not read back: nothing was committed
    WEAR_LEVELING_BANKED_FAULT_RECORD,   // a write log entry did not read back
    WEAR_LEVELING_BANKED_FAULT_ORDER,    // a call the wear leveling algorithm never makes
    WEAR_LEVELING_BANKED_FAULT_LOCK,     // locked in the middle of a consolidation
    WEAR_LEVELING_BANKED_FAULT_SEQUENCE, // the sequence number is used up
    WEAR_LEVELING_BANKED_FAULT_REPACK    // the start-up copy failed, the old generation stands
};

typedef struct wear_leveling_banked_info_t {
    uint32_t sequence;        // of the committed generation, 0 if there is none
    uint8_t  active;          // its bank, WEAR_LEVELING_BANKED_NO_BANK if there is none
    uint8_t  fault;           // WEAR_LEVELING_BANKED_OK or the first fault
    uint8_t  slots;           // write log entries of the committed generation
    uint8_t  empty;           // the committed generation has no data page (all zero)
    uint8_t  boot_state[2];   // what each bank held at initialisation
    uint8_t  boot_torn;       // log pages found programmed but not valid at initialisation
    uint8_t  boot_ties;       // both banks valid with the same sequence (never produced)
    uint16_t commits;         // generations committed since initialisation
    uint16_t repacks;         // of those, start-up copies
    uint16_t retire_failures; // an old bank that did not erase after a commit
    uint32_t erases;          // sector erases since initialisation
    uint32_t programs;        // page programs since initialisation
} wear_leveling_banked_info_t;

const wear_leveling_banked_info_t *wear_leveling_banked_info(void);

/**
 * Checks the committed generation as the initialisation does, without
 * changing anything.
 *
 * @return the number of pages that do not hold what they should
 */
uint16_t wear_leveling_banked_scan(void);
