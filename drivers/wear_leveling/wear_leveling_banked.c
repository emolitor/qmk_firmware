// Copyright 2026 Eric Molitor (@emolitor)
// SPDX-License-Identifier: GPL-2.0-or-later
#include <stdbool.h>
#include <string.h>
#include "fnv.h"
#include "wear_leveling.h"
#include "wear_leveling_internal.h"
#include "wear_leveling_banked.h"

/*
    See wear_leveling_banked.h for the layout of a bank.

    What the wear leveling algorithm does to a backing store, and what happens
    here:

        an append to the write log      backing_store_write(LOGICAL + 8 + 8 * i)
            One page of the committed bank is programmed and read back.

        a consolidation                 backing_store_erase()
                                        backing_store_write[_bulk](0 ...)
                                        backing_store_write(LOGICAL, hash)
            The erase prepares the other bank. The data is collected in RAM.
            The hash completes it: the data page is programmed into the other
            bank, then the header, which commits the new generation, and only
            then is the old bank erased, its header first.

        a format                        backing_store_erase()
                                        backing_store_lock(), or an append
            An empty generation is committed in the same way, without a data
            page. It reads as zeros with the hash of zeros.

    A power cut therefore finds the old generation complete, or the new one.
    Anything that fails or does not read back sets a fault: from then on every
    change is refused and the last committed generation stands.

    At start-up the bank with the valid header of the highest sequence wins.
    If the other bank holds a valid generation too, the winner's header may be
    the page whose program a power cut interrupted: the winner is written
    again in its own bank, with the other one kept as the fall-back until that
    is done. Otherwise the winner is never erased, and the other bank is
    erased if it is not blank. The
    write log is read up to the first page that is blank; a page that is
    programmed but does not check ends it too. The winner is then copied into
    the other bank under the next sequence (see
    WEAR_LEVELING_BANKED_REPACK_EVERY_BOOT). A generation that was not copied
    at start-up is copied before the first append of the session. No page that
    a power cut may have left half programmed is therefore ever programmed
    again.

    A blank page proves nothing about its history: a page whose program was
    cut can read as erased. A bank is therefore erased before it is written
    unless this very session erased it and has not written to it since.
*/

#define PAGE_SIZE (WEAR_LEVELING_BANKED_PAGE_SIZE)
#define SLOTS (WEAR_LEVELING_BANKED_SLOTS)
#define LOG_BASE ((WEAR_LEVELING_LOGICAL_SIZE) + 8)
#define NO_BANK (WEAR_LEVELING_BANKED_NO_BANK)

STATIC_ASSERT(BACKING_STORE_WRITE_SIZE == 8, "The banked backing store needs BACKING_STORE_WRITE_SIZE 8");
STATIC_ASSERT(LOG_BASE <= PAGE_SIZE, "The logical data and its hash must fit in one page");
STATIC_ASSERT((WEAR_LEVELING_BACKING_SIZE) == LOG_BASE + 8 * SLOTS, "The backing size must be the logical size, 8 and a whole number of 8 byte log entries");
STATIC_ASSERT(SLOTS >= 1 && (WEAR_LEVELING_BANKED_PAGES) <= 255, "Between 1 and 253 write log entries");
STATIC_ASSERT((WEAR_LEVELING_BANKED_PAGES) % (WEAR_LEVELING_BANKED_SECTOR_PAGES) == 0, "A bank must be a whole number of sectors");
STATIC_ASSERT(PAGE_SIZE >= 64 && PAGE_SIZE % 32 == 0, "The page size must be a multiple of 32");

// Header page. Everything is little endian, the rest of the page stays erased.
#define HEADER_MAGIC 0x31424C57UL // "WLB1"
#define HEADER_VERSION 1
#define HEADER_OFF_MAGIC 0
#define HEADER_OFF_VERSION 4
#define HEADER_OFF_PAGES 6
#define HEADER_OFF_PAGE_SIZE 8
#define HEADER_OFF_SLOTS 10
#define HEADER_OFF_LOGICAL 12
#define HEADER_OFF_SEQUENCE 16
#define HEADER_OFF_DATA_FNV 20
#define HEADER_OFF_FLAGS 24
#define HEADER_OFF_FNV 28
#define HEADER_LENGTH 32
#define HEADER_FLAG_EMPTY 1UL

// Sequence numbers run from 1 to SEQUENCE_LAST; 0 and 0xFFFFFFFF never
// appear in a header.
#define SEQUENCE_LAST 0xFFFFFFFEUL

// Write log page: the entry, its slot, and a checksum over both and the
// sequence of the generation it belongs to.
#define RECORD_OFF_UNIT 0
#define RECORD_OFF_SLOT 8
#define RECORD_OFF_FNV 12
#define RECORD_LENGTH 16

#define CHUNK 32

enum { STATE_IDLE = 0, STATE_ERASE_PENDING, STATE_CONSOLIDATING };
enum { RECORD_BLANK = 0, RECORD_VALID, RECORD_BAD };

static struct {
    wear_leveling_banked_info_t info;
    uint8_t                     state;
    bool                        spare_erased; // the other bank was erased in this session and not written since
    bool                        fresh;        // the committed bank was erased and written in this session
    uint32_t                    data_fnv;     // checksum of the committed data page, from its header
    uint64_t                    zero_hash;    // what the algorithm expects as the hash of all zero data
    uint64_t                    units[SLOTS]; // the write log of the committed generation
    uint8_t                     buf[PAGE_SIZE];
} banked;

static inline void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static inline void put32(uint8_t *p, uint32_t v) {
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

static inline void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static inline uint16_t get16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t get32(const uint8_t *p) {
    return (uint32_t)get16(p) | ((uint32_t)get16(p + 2) << 16);
}

static inline uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32);
}

static bool all_erased(const uint8_t *p, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (p[i] != 0xFF) {
            return false;
        }
    }
    return true;
}

static bool fail(uint8_t reason) {
    if (banked.info.fault == WEAR_LEVELING_BANKED_OK) {
        banked.info.fault = reason;
    }
    banked.state = STATE_IDLE;
    return false;
}

static inline uint8_t spare_bank(void) {
    return banked.info.active == NO_BANK ? 0 : (uint8_t)(banked.info.active ^ 1);
}

////////////////////////////////////////////////////////////////////////////////
// Pages

static bool page_is_blank(uint8_t bank, uint8_t page) {
    uint8_t chunk[CHUNK];
    for (uint16_t offset = 0; offset < PAGE_SIZE; offset += CHUNK) {
        wear_leveling_banked_flash_read(bank, page, offset, chunk, CHUNK);
        if (!all_erased(chunk, CHUNK)) {
            return false;
        }
    }
    return true;
}

static bool page_equals(uint8_t bank, uint8_t page, const uint8_t *data) {
    uint8_t chunk[CHUNK];
    for (uint16_t offset = 0; offset < PAGE_SIZE; offset += CHUNK) {
        wear_leveling_banked_flash_read(bank, page, offset, chunk, CHUNK);
        if (memcmp(chunk, data + offset, CHUNK) != 0) {
            return false;
        }
    }
    return true;
}

static uint32_t page_fnv(uint8_t bank, uint8_t page) {
    uint8_t  chunk[CHUNK];
    uint32_t hash = FNV1_32A_INIT;
    for (uint16_t offset = 0; offset < PAGE_SIZE; offset += CHUNK) {
        wear_leveling_banked_flash_read(bank, page, offset, chunk, CHUNK);
        hash = fnv_32a_buf(chunk, CHUNK, hash);
    }
    return hash;
}

/**
 * Erases a bank, the sector with its header first, and checks that every page
 * reads blank.
 */
static bool erase_bank(uint8_t bank) {
    if (bank == spare_bank()) {
        banked.spare_erased = false;
    }
    for (uint8_t sector = 0; sector < (WEAR_LEVELING_BANKED_SECTORS); ++sector) {
        banked.info.erases++;
        if (!wear_leveling_banked_flash_erase(bank, sector)) {
            return false;
        }
        for (uint8_t i = 0; i < (WEAR_LEVELING_BANKED_SECTOR_PAGES); ++i) {
            if (!page_is_blank(bank, (uint8_t)(sector * (WEAR_LEVELING_BANKED_SECTOR_PAGES) + i))) {
                return false;
            }
        }
    }
    if (bank == spare_bank()) {
        banked.spare_erased = true;
    }
    return true;
}

/**
 * Programs a page and reads it back.
 */
static bool program_page(uint8_t bank, uint8_t page, const uint8_t *data) {
    if (bank == spare_bank()) {
        banked.spare_erased = false;
    }
    banked.info.programs++;
    return wear_leveling_banked_flash_program(bank, page, data) && page_equals(bank, page, data);
}

////////////////////////////////////////////////////////////////////////////////
// Header

static void header_build(uint8_t *page, uint32_t sequence, bool empty, uint32_t data_fnv) {
    memset(page, 0xFF, PAGE_SIZE);
    put32(page + HEADER_OFF_MAGIC, HEADER_MAGIC);
    put16(page + HEADER_OFF_VERSION, HEADER_VERSION);
    put16(page + HEADER_OFF_PAGES, (WEAR_LEVELING_BANKED_PAGES));
    put16(page + HEADER_OFF_PAGE_SIZE, PAGE_SIZE);
    put16(page + HEADER_OFF_SLOTS, SLOTS);
    put32(page + HEADER_OFF_LOGICAL, (WEAR_LEVELING_LOGICAL_SIZE));
    put32(page + HEADER_OFF_SEQUENCE, sequence);
    put32(page + HEADER_OFF_DATA_FNV, data_fnv);
    put32(page + HEADER_OFF_FLAGS, empty ? HEADER_FLAG_EMPTY : 0);
    put32(page + HEADER_OFF_FNV, fnv_32a_buf(page, HEADER_OFF_FNV, FNV1_32A_INIT));
}

static bool header_parse(uint8_t *page, uint32_t *sequence, bool *empty, uint32_t *data_fnv) {
    uint32_t flags = get32(page + HEADER_OFF_FLAGS);
    *sequence      = get32(page + HEADER_OFF_SEQUENCE);
    *empty         = (flags & HEADER_FLAG_EMPTY) != 0;
    *data_fnv      = get32(page + HEADER_OFF_DATA_FNV);
    // clang-format off
    return get32(page + HEADER_OFF_FNV) == fnv_32a_buf(page, HEADER_OFF_FNV, FNV1_32A_INIT)
        && get32(page + HEADER_OFF_MAGIC) == HEADER_MAGIC
        && get16(page + HEADER_OFF_VERSION) == HEADER_VERSION
        && get16(page + HEADER_OFF_PAGES) == (WEAR_LEVELING_BANKED_PAGES)
        && get16(page + HEADER_OFF_PAGE_SIZE) == PAGE_SIZE
        && get16(page + HEADER_OFF_SLOTS) == SLOTS
        && get32(page + HEADER_OFF_LOGICAL) == (WEAR_LEVELING_LOGICAL_SIZE)
        && *sequence >= 1 && *sequence <= SEQUENCE_LAST
        && (flags & ~HEADER_FLAG_EMPTY) == 0
        && all_erased(page + HEADER_LENGTH, PAGE_SIZE - HEADER_LENGTH);
    // clang-format on
}

/**
 * What a bank holds: a committed generation (header and data page check),
 * nothing, or anything else. Uses the page buffer.
 */
static uint8_t classify(uint8_t bank, uint32_t *sequence, bool *empty, uint32_t *data_fnv) {
    wear_leveling_banked_flash_read(bank, 0, 0, banked.buf, PAGE_SIZE);
    if (header_parse(banked.buf, sequence, empty, data_fnv)) {
        if (*empty ? page_is_blank(bank, 1) : page_fnv(bank, 1) == *data_fnv) {
            return WEAR_LEVELING_BANKED_BANK_VALID;
        }
        return WEAR_LEVELING_BANKED_BANK_DIRTY;
    }
    for (uint8_t page = 0; page < (WEAR_LEVELING_BANKED_PAGES); ++page) {
        if (!page_is_blank(bank, page)) {
            return WEAR_LEVELING_BANKED_BANK_DIRTY;
        }
    }
    return WEAR_LEVELING_BANKED_BANK_BLANK;
}

////////////////////////////////////////////////////////////////////////////////
// Write log pages

static uint32_t record_fnv(const uint8_t *record, uint32_t sequence) {
    uint8_t hashed[RECORD_OFF_FNV + 4];
    memcpy(hashed, record, RECORD_OFF_FNV);
    put32(hashed + RECORD_OFF_FNV, sequence);
    return fnv_32a_buf(hashed, sizeof(hashed), FNV1_32A_INIT);
}

static void record_build(uint8_t *page, uint64_t unit, uint8_t slot, uint32_t sequence) {
    memset(page, 0xFF, PAGE_SIZE);
    put64(page + RECORD_OFF_UNIT, unit);
    put32(page + RECORD_OFF_SLOT, slot);
    put32(page + RECORD_OFF_FNV, record_fnv(page, sequence));
}

static uint8_t record_read(uint8_t bank, uint8_t slot, uint32_t sequence, uint64_t *unit) {
    uint8_t chunk[CHUNK];
    uint8_t record[RECORD_LENGTH];
    bool    blank = true;
    for (uint16_t offset = 0; offset < PAGE_SIZE; offset += CHUNK) {
        wear_leveling_banked_flash_read(bank, (uint8_t)(2 + slot), offset, chunk, CHUNK);
        if (offset == 0) {
            memcpy(record, chunk, RECORD_LENGTH);
            blank = all_erased(chunk, RECORD_LENGTH);
            if (!all_erased(chunk + RECORD_LENGTH, CHUNK - RECORD_LENGTH)) {
                return RECORD_BAD;
            }
        } else if (!all_erased(chunk, CHUNK)) {
            return RECORD_BAD;
        }
    }
    if (blank) {
        return RECORD_BLANK;
    }
    *unit = get64(record + RECORD_OFF_UNIT);
    // The algorithm never writes a zero entry: it reads one as the end of the log.
    if (get32(record + RECORD_OFF_SLOT) != slot || get32(record + RECORD_OFF_FNV) != record_fnv(record, sequence) || *unit == 0) {
        return RECORD_BAD;
    }
    return RECORD_VALID;
}

////////////////////////////////////////////////////////////////////////////////
// Generations

/**
 * Erases the other bank unless this session already did.
 */
static bool prepare_spare(void) {
    return banked.spare_erased || erase_bank(spare_bank());
}

/**
 * Programs the header of the generation that has been written into the other
 * bank, which commits it, and retires the old bank.
 * Uses the page buffer.
 */
static bool commit_header(uint32_t sequence, bool empty, uint32_t data_fnv, uint8_t slots) {
    const uint8_t target = spare_bank();
    const uint8_t old    = banked.info.active;

#ifdef WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
    // For the tests only: the wrong order, which a power cut must expose.
    if (old != NO_BANK) {
        erase_bank(old);
    }
#endif

    header_build(banked.buf, sequence, empty, data_fnv);
    if (!program_page(target, 0, banked.buf)) {
        return false;
    }

    // Committed. Nothing after this point can undo it.
    banked.info.active   = target;
    banked.info.sequence = sequence;
    banked.info.empty    = empty;
    banked.info.slots    = slots;
    banked.info.commits++;
    banked.data_fnv     = data_fnv;
    banked.spare_erased = false;
    banked.fresh        = true;
    banked.state        = STATE_IDLE;

    // The old bank is the other bank from now on. If it does not erase, the
    // next consolidation or the next start-up tries again.
    if (old != NO_BANK && !erase_bank(old)) {
        banked.info.retire_failures++;
    }
    return true;
}

static uint32_t erased_page_fnv(void) {
    memset(banked.buf, 0xFF, PAGE_SIZE);
    return fnv_32a_buf(banked.buf, PAGE_SIZE, FNV1_32A_INIT);
}

/**
 * Commits a new generation without write log entries: the data page from the
 * page buffer, or none.
 */
static bool commit_generation(bool empty) {
    if (banked.info.sequence >= SEQUENCE_LAST) {
        return fail(WEAR_LEVELING_BANKED_FAULT_SEQUENCE);
    }
    if (!prepare_spare()) {
        return fail(WEAR_LEVELING_BANKED_FAULT_ERASE);
    }
    uint32_t data_fnv;
    if (empty) {
        data_fnv = erased_page_fnv();
    } else {
        data_fnv = fnv_32a_buf(banked.buf, PAGE_SIZE, FNV1_32A_INIT);
        if (!program_page(spare_bank(), 1, banked.buf)) {
            return fail(WEAR_LEVELING_BANKED_FAULT_DATA);
        }
    }
    if (!commit_header(banked.info.sequence + 1, empty, data_fnv, 0)) {
        return fail(WEAR_LEVELING_BANKED_FAULT_HEADER);
    }
    return true;
}

/**
 * Copies the committed generation with its write log into the other bank,
 * under the next sequence.
 */
static bool repack(void) {
    const uint8_t  from     = banked.info.active;
    const uint8_t  target   = spare_bank();
    const uint32_t sequence = banked.info.sequence + 1;

    if (banked.info.sequence >= SEQUENCE_LAST) {
        return fail(WEAR_LEVELING_BANKED_FAULT_SEQUENCE);
    }
    if (!prepare_spare()) {
        return fail(WEAR_LEVELING_BANKED_FAULT_REPACK);
    }
    uint32_t data_fnv;
    if (banked.info.empty) {
        data_fnv = erased_page_fnv();
    } else {
        // The copy is of the page that the committed header vouches for.
        wear_leveling_banked_flash_read(from, 1, 0, banked.buf, PAGE_SIZE);
        data_fnv = fnv_32a_buf(banked.buf, PAGE_SIZE, FNV1_32A_INIT);
        if (data_fnv != banked.data_fnv || !program_page(target, 1, banked.buf)) {
            return fail(WEAR_LEVELING_BANKED_FAULT_REPACK);
        }
    }
    for (uint8_t slot = 0; slot < banked.info.slots; ++slot) {
        record_build(banked.buf, banked.units[slot], slot, sequence);
        if (!program_page(target, (uint8_t)(2 + slot), banked.buf)) {
            return fail(WEAR_LEVELING_BANKED_FAULT_REPACK);
        }
    }
    if (!commit_header(sequence, banked.info.empty, data_fnv, banked.info.slots)) {
        return fail(WEAR_LEVELING_BANKED_FAULT_REPACK);
    }
    banked.info.repacks++;
    return true;
}

/**
 * Takes a bank as the committed generation and reads its write log, in slot
 * order, up to the first page that is not a valid entry.
 *
 * @return true if a page at or after that point is not blank
 */
static bool adopt(uint8_t bank, uint32_t sequence, bool empty, uint32_t data_fnv) {
    bool ended = false;
    bool stray = false;

    banked.info.active   = bank;
    banked.info.sequence = sequence;
    banked.info.empty    = empty;
    banked.info.slots    = 0;
    banked.data_fnv      = data_fnv;
    banked.fresh         = false;
    for (uint8_t slot = 0; slot < SLOTS; ++slot) {
        uint64_t unit   = 0;
        uint8_t  result = record_read(bank, slot, sequence, &unit);
        if (!ended && result == RECORD_VALID) {
            banked.units[slot] = unit;
            banked.info.slots++;
            continue;
        }
        if (!ended && result == RECORD_BAD) {
            banked.info.boot_torn++;
        }
        ended = true;
        if (result != RECORD_BLANK) {
            stray = true;
        }
    }
    return stray;
}

/**
 * Writes the committed generation again, into its own bank, under the next
 * sequence. Only while the other bank holds a generation to fall back to.
 *
 * @return false if the bank no longer holds the generation
 */
static bool rewrite_in_place(void) {
    const uint8_t  bank     = banked.info.active;
    const uint32_t sequence = banked.info.sequence + 1;

    if (!banked.info.empty) {
        wear_leveling_banked_flash_read(bank, 1, 0, banked.buf, PAGE_SIZE);
        if (fnv_32a_buf(banked.buf, PAGE_SIZE, FNV1_32A_INIT) != banked.data_fnv) {
            return false;
        }
    }
    if (!erase_bank(bank)) {
        return false;
    }
    if (!banked.info.empty && !program_page(bank, 1, banked.buf)) {
        return false;
    }
    for (uint8_t slot = 0; slot < banked.info.slots; ++slot) {
        record_build(banked.buf, banked.units[slot], slot, sequence);
        if (!program_page(bank, (uint8_t)(2 + slot), banked.buf)) {
            return false;
        }
    }
    header_build(banked.buf, sequence, banked.info.empty, banked.data_fnv);
    if (!program_page(bank, 0, banked.buf)) {
        return false;
    }
    banked.info.sequence = sequence;
    banked.info.commits++;
    banked.info.repacks++;
    banked.fresh = true;
    return true;
}

////////////////////////////////////////////////////////////////////////////////
// Backing store API

bool backing_store_init(void) {
    uint32_t sequence[2] = {0, 0};
    uint32_t data_fnv[2] = {0, 0};
    bool     empty[2]    = {false, false};

    memset(&banked, 0, sizeof(banked));
    banked.info.active = NO_BANK;
    banked.zero_hash   = fnv_64a_buf(banked.buf, (WEAR_LEVELING_LOGICAL_SIZE), FNV1A_64_INIT);

    for (uint8_t bank = 0; bank < 2; ++bank) {
        banked.info.boot_state[bank] = classify(bank, &sequence[bank], &empty[bank], &data_fnv[bank]);
    }

    uint8_t    winner  = NO_BANK;
    const bool valid_0 = banked.info.boot_state[0] == WEAR_LEVELING_BANKED_BANK_VALID;
    const bool valid_1 = banked.info.boot_state[1] == WEAR_LEVELING_BANKED_BANK_VALID;
    if (valid_0 && valid_1) {
        // Equal sequences are never produced: bank 0 is taken and the event counted.
        if (sequence[0] == sequence[1]) {
            banked.info.boot_ties++;
        }
        winner = sequence[1] > sequence[0] ? 1 : 0;
    } else if (valid_0 || valid_1) {
        winner = valid_1 ? 1 : 0;
    }

    if (winner == NO_BANK) {
        // First use, or nothing that can be trusted: both banks start erased.
        for (uint8_t bank = 0; bank < 2; ++bank) {
            if (banked.info.boot_state[bank] != WEAR_LEVELING_BANKED_BANK_BLANK && !erase_bank(bank)) {
                fail(WEAR_LEVELING_BANKED_FAULT_ERASE);
                break;
            }
        }
        return true;
    }

    const uint8_t loser = (uint8_t)(winner ^ 1);
    bool          stray = adopt(winner, sequence[winner], empty[winner], data_fnv[winner]);

    if (valid_0 && valid_1) {
        // Two generations: the newer one was committed and the older one not
        // retired, so the program of the newer header may be the one a power
        // cut interrupted. Such a page can read as intended now and not
        // later. The older generation is the only one known to be stable, and
        // it is kept until the newer one has been written again, whole, in
        // this session.
        if (banked.info.sequence >= SEQUENCE_LAST) {
            fail(WEAR_LEVELING_BANKED_FAULT_SEQUENCE);
            return true;
        }
        if (!rewrite_in_place()) {
            fail(WEAR_LEVELING_BANKED_FAULT_REPACK);
            banked.info.boot_torn = 0;
            adopt(loser, sequence[loser], empty[loser], data_fnv[loser]);
            return true;
        }
        if (!erase_bank(loser)) {
            banked.info.retire_failures++;
        }
        return true;
    }

    // The loser is erased if it holds anything; the winner is never erased.
    if (banked.info.boot_state[loser] != WEAR_LEVELING_BANKED_BANK_BLANK && !erase_bank(loser)) {
        fail(WEAR_LEVELING_BANKED_FAULT_ERASE);
    }

    bool copy = stray;
#if WEAR_LEVELING_BANKED_REPACK_EVERY_BOOT
    copy = copy || banked.info.slots > 0;
#endif
    if (copy && banked.info.fault == WEAR_LEVELING_BANKED_OK) {
        repack();
    }
    return true;
}

bool backing_store_is_writable(void) {
    return banked.info.fault == WEAR_LEVELING_BANKED_OK;
}

bool backing_store_unlock(void) {
    // The flash driver is started and stopped around each operation by the
    // platform; a store with a fault refuses here, before anything is mapped.
    return banked.info.fault == WEAR_LEVELING_BANKED_OK;
}

bool backing_store_lock(void) {
    switch (banked.state) {
        case STATE_ERASE_PENDING:
            // An erase with nothing after it: a format.
            return commit_generation(true);
        case STATE_CONSOLIDATING:
            // Data without its hash is not a generation.
            return fail(WEAR_LEVELING_BANKED_FAULT_LOCK);
        default:
            return true;
    }
}

bool backing_store_erase(void) {
    if (banked.info.fault != WEAR_LEVELING_BANKED_OK) {
        return false;
    }
    banked.state = STATE_ERASE_PENDING;
    if (!prepare_spare()) {
        return fail(WEAR_LEVELING_BANKED_FAULT_ERASE);
    }
    return true;
}

bool backing_store_write(uint32_t address, backing_store_int_t value) {
    if (banked.info.fault != WEAR_LEVELING_BANKED_OK) {
        return false;
    }
    if (address % 8 != 0 || address >= (WEAR_LEVELING_BACKING_SIZE)) {
        return fail(WEAR_LEVELING_BANKED_FAULT_ORDER);
    }

    if (address < LOG_BASE) {
        // Consolidated data and its hash: only ever written after an erase.
        if (banked.state == STATE_IDLE) {
            return fail(WEAR_LEVELING_BANKED_FAULT_ORDER);
        }
        if (banked.state == STATE_ERASE_PENDING) {
            memset(banked.buf, 0, LOG_BASE);
            memset(banked.buf + LOG_BASE, 0xFF, PAGE_SIZE - LOG_BASE);
            banked.state = STATE_CONSOLIDATING;
        }
        put64(banked.buf + address, value);
        if (address == (WEAR_LEVELING_LOGICAL_SIZE)) {
            return commit_generation(false);
        }
        return true;
    }

    // An append to the write log.
    if (banked.state == STATE_CONSOLIDATING) {
        return fail(WEAR_LEVELING_BANKED_FAULT_ORDER);
    }
    if (banked.state == STATE_ERASE_PENDING || banked.info.active == NO_BANK) {
        // After a format, or on first use: there must be a generation to append to.
        if (!commit_generation(true)) {
            return false;
        }
    }
    const uint32_t slot = (address - LOG_BASE) / 8;
    if (slot != banked.info.slots || value == 0) {
        return fail(WEAR_LEVELING_BANKED_FAULT_ORDER);
    }
    // A bank that an earlier session wrote is never appended to: its next
    // page may read blank after a program that was cut or that failed. The
    // generation moves to the other bank first.
    if (!banked.fresh && !repack()) {
        return false;
    }
    if (!page_is_blank(banked.info.active, (uint8_t)(2 + slot))) {
        return fail(WEAR_LEVELING_BANKED_FAULT_RECORD);
    }
    record_build(banked.buf, value, (uint8_t)slot, banked.info.sequence);
    if (!program_page(banked.info.active, (uint8_t)(2 + slot), banked.buf)) {
        return fail(WEAR_LEVELING_BANKED_FAULT_RECORD);
    }
    banked.units[slot] = value;
    banked.info.slots++;
    return true;
}

bool backing_store_read(uint32_t address, backing_store_int_t *value) {
    *value = 0;
    if (address % 8 != 0 || address >= (WEAR_LEVELING_BACKING_SIZE)) {
        return false;
    }
    if (banked.state != STATE_IDLE) {
        // Between an erase and the commit that follows it the store reads as
        // the algorithm left it: erased, with the data written so far.
        if (banked.state == STATE_CONSOLIDATING && address < LOG_BASE) {
            *value = get64(banked.buf + address);
        }
        return true;
    }
    if (address >= LOG_BASE) {
        const uint32_t slot = (address - LOG_BASE) / 8;
        if (banked.info.active != NO_BANK && slot < banked.info.slots) {
            *value = banked.units[slot];
        }
        return true;
    }
    if (banked.info.active == NO_BANK || banked.info.empty) {
        // Zeros, with the hash that makes the algorithm accept them.
        if (address == (WEAR_LEVELING_LOGICAL_SIZE)) {
            *value = banked.zero_hash;
        }
        return true;
    }
    uint8_t raw[8];
    wear_leveling_banked_flash_read(banked.info.active, 1, (uint16_t)address, raw, sizeof(raw));
    *value = get64(raw);
    return true;
}

////////////////////////////////////////////////////////////////////////////////
// Diagnostics

const wear_leveling_banked_info_t *wear_leveling_banked_info(void) {
    return &banked.info;
}

uint16_t wear_leveling_banked_scan(void) {
    uint16_t      bad  = 0;
    const uint8_t bank = banked.info.active;
    if (bank == NO_BANK || banked.state != STATE_IDLE) {
        return 0;
    }

    // The page buffer is free while nothing is being consolidated.
    uint32_t sequence;
    uint32_t data_fnv = 0;
    bool     empty    = false;
    wear_leveling_banked_flash_read(bank, 0, 0, banked.buf, PAGE_SIZE);
    if (!header_parse(banked.buf, &sequence, &empty, &data_fnv) || sequence != banked.info.sequence || empty != (banked.info.empty != 0)) {
        bad++;
    }
    if (!(banked.info.empty ? page_is_blank(bank, 1) : page_fnv(bank, 1) == data_fnv)) {
        bad++;
    }
    for (uint8_t slot = 0; slot < SLOTS; ++slot) {
        uint64_t unit   = 0;
        uint8_t  result = record_read(bank, slot, banked.info.sequence, &unit);
        if (slot < banked.info.slots ? (result != RECORD_VALID || unit != banked.units[slot]) : result != RECORD_BLANK) {
            bad++;
        }
    }
    return bad;
}
