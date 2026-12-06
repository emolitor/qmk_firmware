// Copyright 2026 Eric Molitor (@emolitor)
// SPDX-License-Identifier: GPL-2.0-or-later
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>
#include "gtest/gtest.h"

extern "C" {
#include "fnv.h"
#include "wear_leveling.h"
#include "wear_leveling_internal.h"
#include "wear_leveling_banked.h"
void wear_leveling_test_forget(void);
}

/*
    Tests of the two-bank backing store (drivers/wear_leveling/wear_leveling_banked.c)
    under the real wear leveling algorithm, on a flash model that behaves as
    page flash does:

        - a program only clears bits, and programming a page twice between
          two erases is counted as a violation;
        - power can be cut before, after or in the middle of any erase or
          program, leaving the page or sector torn in several ways;
        - an operation can fail (driver error) or silently go wrong (the
          content does not read back).

    After a cut nothing more reaches the flash: the code runs on to the end of
    the call it was in, as dead code would, and the test then starts from
    reset with RAM forgotten.

    The rule checked after every cut: a write of at most five bytes that was
    acknowledged is there, the one in flight is there whole or not at all,
    later start-ups agree with the first, and the store still takes writes.

    Built a second time with WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER (the old
    bank retired before the new one is committed) the same tests must find the
    loss: that is the test of the tests.
*/

namespace {

constexpr int      PAGE         = WEAR_LEVELING_BANKED_PAGE_SIZE;
constexpr int      PAGES        = WEAR_LEVELING_BANKED_PAGES;
constexpr int      SECTOR_PAGES = WEAR_LEVELING_BANKED_SECTOR_PAGES;
constexpr int      SLOTS        = WEAR_LEVELING_BANKED_SLOTS;
constexpr uint32_t LOGICAL      = WEAR_LEVELING_LOGICAL_SIZE;
constexpr uint32_t LOG_BASE     = LOGICAL + 8;
constexpr int      TORN_KINDS   = 7;

enum class Cut { None, Before, Torn, After };
enum class Fail { None, Error, Corrupt };

uint32_t xorshift(uint32_t &s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

struct Flash {
    uint8_t mem[2][PAGES][PAGE];
    bool    used[2][PAGES]; // programmed since its last erase
    long    ops;            // erases and programs since the last arm()
    long    cut_at;
    Cut     cut_mode;
    int     cut_kind;
    bool    dead;
    long    fail_at;
    Fail    fail_mode;
    long    violations; // pages programmed twice between erases
    bool    erase_broken[2]; // every erase of the bank reports an error
    bool    failed_an_erase; // the operation of arm_fail() was an erase
    long    erases, programs;

    void reset() {
        memset(mem, 0xFF, sizeof(mem));
        memset(used, 0, sizeof(used));
        violations = erases = programs = 0;
        erase_broken[0] = erase_broken[1] = false;
        arm(-1, Cut::None, 0);
    }
    void arm(long at, Cut mode, int kind) {
        ops      = 0;
        cut_at   = at;
        cut_mode = mode;
        cut_kind = kind;
        dead     = false;
        fail_at  = -1;
        fail_mode = Fail::None;
        failed_an_erase = false;
    }
    void arm_fail(long at, Fail mode) {
        arm(-1, Cut::None, 0);
        fail_at   = at;
        fail_mode = mode;
    }
};

Flash flash;

} // namespace

extern "C" bool wear_leveling_banked_flash_erase(uint8_t bank, uint8_t sector) {
    if (flash.dead) return false;
    const long   op   = flash.ops++;
    uint8_t     *base = flash.mem[bank][sector * SECTOR_PAGES];
    const size_t size = SECTOR_PAGES * PAGE;
    uint32_t     seed = 0x9E3779B9u ^ (uint32_t)(op * 2654435761u) ^ (uint32_t)flash.cut_kind;
    flash.erases++;

    if (flash.erase_broken[bank]) return false;
    if (op == flash.fail_at) {
        flash.failed_an_erase = true;
        if (flash.fail_mode == Fail::Error) return false;
        memset(base, 0xFF, size);
        base[xorshift(seed) % size] = 0x7F; // one cell did not erase
        return true;
    }
    if (op == flash.cut_at) {
        flash.dead = true;
        if (flash.cut_mode == Cut::Before) return false;
        if (flash.cut_mode == Cut::Torn) {
            // The chip's erase programs every cell to 0 first, then erases.
            switch (flash.cut_kind) {
                case 0: memset(base, 0x00, size / 4); break;
                case 1: memset(base, 0x00, size); break;
                case 2: memset(base, 0x00, size); memset(base, 0xFF, size / 2); break;
                case 3: for (size_t i = 0; i < size; ++i) base[i] = (uint8_t)xorshift(seed); break;
                case 4: memset(base, 0xFF, size); base[size - 1] = 0x00; break;
                default: for (size_t i = 0; i < size; ++i) base[i] &= (uint8_t)xorshift(seed); break;
            }
            return false;
        }
    }
    memset(base, 0xFF, size);
    for (int i = 0; i < SECTOR_PAGES; ++i) flash.used[bank][sector * SECTOR_PAGES + i] = false;
    return true;
}

extern "C" bool wear_leveling_banked_flash_program(uint8_t bank, uint8_t page, const uint8_t *data) {
    if (flash.dead) return false;
    const long op   = flash.ops++;
    uint8_t   *mem  = flash.mem[bank][page];
    uint32_t   seed = 0x85EBCA6Bu ^ (uint32_t)(op * 2246822519u) ^ (uint32_t)flash.cut_kind;
    flash.programs++;
    if (op == flash.cut_at && flash.cut_mode == Cut::Before) {
        flash.dead = true;
        return false;
    }
    if (flash.used[bank][page]) flash.violations++;
    flash.used[bank][page] = true;

    if (op == flash.fail_at) {
        if (flash.fail_mode == Fail::Error) return false;
        for (int i = 0; i < PAGE; ++i) mem[i] &= data[i];
        for (int i = 0; i < PAGE; ++i) {
            int k = (int)((xorshift(seed) + (uint32_t)i) % PAGE);
            if (mem[k] != 0) {
                mem[k] &= (uint8_t)(mem[k] - 1); // one more bit cleared than asked for
                break;
            }
        }
        return true;
    }
    if (op == flash.cut_at) {
        flash.dead = true;
        if (flash.cut_mode == Cut::Torn) {
            static const int prefix[] = {1, 16, 31, 128, PAGE - 1};
            if (flash.cut_kind < 5) {
                for (int i = 0; i < prefix[flash.cut_kind]; ++i) mem[i] &= data[i];
            } else if (flash.cut_kind == 6) {
                // Cut so early that the page still reads as it did. It has
                // been programmed all the same.
            } else {
                for (int i = 0; i < PAGE; ++i) mem[i] &= (uint8_t)(data[i] | xorshift(seed)); // some bits of every byte
            }
            return false;
        }
    }
    for (int i = 0; i < PAGE; ++i) mem[i] &= data[i];
    return true;
}

extern "C" void wear_leveling_banked_flash_read(uint8_t bank, uint8_t page, uint16_t offset, uint8_t *data, uint16_t length) {
    memcpy(data, &flash.mem[bank][page][offset], length);
}

namespace {

using Image = std::array<uint8_t, LOGICAL>;

struct Op {
    enum Kind { Write, Erase, Reboot } kind;
    uint32_t                           address;
    std::vector<uint8_t>               bytes;
};

Op write_op(int i) {
    Op op{Op::Write, (uint32_t)((i * 37) % (LOGICAL - 5)), {}};
    for (int k = 0; k < 1 + i % 5; ++k) op.bytes.push_back((uint8_t)(((i * 13 + k * 7) % 255) + 1));
    return op;
}

std::vector<Op> writes(int first, int count) {
    std::vector<Op> ops;
    for (int i = first; i < first + count; ++i) ops.push_back(write_op(i));
    return ops;
}

std::vector<Op> operator+(std::vector<Op> a, const std::vector<Op> &b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

const std::vector<Op> REBOOT = {Op{Op::Reboot, 0, {}}};
const std::vector<Op> ERASE  = {Op{Op::Erase, 0, {}}};

wear_leveling_status_t power_on() {
    wear_leveling_test_forget();
    return wear_leveling_init();
}

Image read_all() {
    Image image;
    wear_leveling_read(0, image.data(), LOGICAL);
    return image;
}

// Every virtual byte the algorithm can read from the backing store.
std::vector<uint64_t> read_virtual() {
    std::vector<uint64_t> v;
    for (uint32_t a = 0; a < (WEAR_LEVELING_BACKING_SIZE); a += 8) {
        backing_store_int_t value = 0;
        EXPECT_TRUE(backing_store_read(a, &value));
        v.push_back(value);
    }
    return v;
}

struct Outcome {
    Image       ack; // everything acknowledged
    Image       alt; // the same with the operation in flight applied
    bool        cut    = false;
    bool        failed = false; // an operation reported a failure
    std::string error;
};

// Runs the operations on the store as it is, until the flash dies or, when
// failures are expected, until the first operation that reports one.
Outcome run(const std::vector<Op> &ops, bool failures_expected = false) {
    Outcome o;
    o.ack = read_all();
    for (size_t i = 0; i < ops.size(); ++i) {
        const Op              &op = ops[i];
        wear_leveling_status_t status;
        o.alt = o.ack;
        switch (op.kind) {
            case Op::Write:
                memcpy(&o.alt[op.address], op.bytes.data(), op.bytes.size());
                status = wear_leveling_write(op.address, op.bytes.data(), op.bytes.size());
                break;
            case Op::Erase:
                o.alt.fill(0);
                status = wear_leveling_erase();
                break;
            default:
                status = power_on();
                break;
        }
        if (flash.dead) {
            o.cut = true;
            return o;
        }
        if (status == WEAR_LEVELING_FAILED) {
            o.failed = true;
            if (!failures_expected) o.error = "operation " + std::to_string(i) + " failed";
            return o;
        }
        o.ack = o.alt;
    }
    o.alt = o.ack;
    return o;
}

// Start-up after a cut or a failure, and the rule: acknowledged data is
// there, the operation in flight is there whole or not at all, a second
// start-up agrees, the store is healthy and takes a write.
std::string settle(const Outcome &o) {
    flash.arm(-1, Cut::None, 0);
    if (power_on() == WEAR_LEVELING_FAILED) return "start-up failed";
    Image got = read_all();
    if (got != o.ack && got != o.alt) {
        std::ostringstream s;
        s << "neither the acknowledged data nor the data in flight:";
        for (uint32_t a = 0; a < LOGICAL; ++a) {
            if (got[a] != o.ack[a]) s << " [" << a << "] " << (int)got[a] << " ack " << (int)o.ack[a] << " alt " << (int)o.alt[a];
        }
        return s.str();
    }
    const wear_leveling_banked_info_t *info = wear_leveling_banked_info();
    if (info->fault != WEAR_LEVELING_BANKED_OK) return "fault " + std::to_string(info->fault) + " after a clean start-up";
    if (wear_leveling_banked_scan() != 0) return "the committed generation does not scan clean";

    if (power_on() == WEAR_LEVELING_FAILED) return "second start-up failed";
    if (read_all() != got) return "the second start-up reads something else";

    const uint8_t probe[3] = {0xA5, 0x5A, (uint8_t)(got[LOGICAL - 1] + 1)};
    if (wear_leveling_write(LOGICAL - 3, probe, sizeof(probe)) == WEAR_LEVELING_FAILED) return "the store does not take a write";
    memcpy(&got[LOGICAL - 3], probe, sizeof(probe));
    if (power_on() == WEAR_LEVELING_FAILED) return "third start-up failed";
    if (read_all() != got) return "the write after recovery is not there";
    if (wear_leveling_banked_info()->fault != WEAR_LEVELING_BANKED_OK) return "fault after the write";
    if (flash.violations != 0) return "a page was programmed twice between erases";
    return "";
}

void fresh() {
    flash.reset();
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
}

struct SweepResult {
    long        runs       = 0;
    long        lost       = 0; // runs that broke the rule
    std::string first;
};

void note(SweepResult &r, const std::string &why, const std::string &where) {
    r.runs++;
    if (!why.empty()) {
        if (r.lost++ == 0) r.first = where + ": " + why;
    }
}

struct CutPoint {
    Cut mode;
    int kind;
};

std::vector<CutPoint> cut_points(bool all) {
    std::vector<CutPoint> v = {{Cut::Before, 0}, {Cut::After, 0}};
    for (int k = 0; k < TORN_KINDS; ++k) {
        if (all || k == 2 || k == 5 || k == 6) v.push_back({Cut::Torn, k});
    }
    return v;
}

// Cuts the power at every flash operation of the scenario, in every way.
// With "twice", cuts it again at every flash operation of the start-up that
// follows.
SweepResult sweep(const std::vector<Op> &ops, bool twice) {
    SweepResult result;
    fresh();
    flash.arm(-1, Cut::None, 0);
    Outcome dry = run(ops);
    EXPECT_EQ(dry.error, "");
    const long total = flash.ops;
    EXPECT_GT(total, 0);

    for (long at = 0; at < total; ++at) {
        for (const CutPoint &c : cut_points(!twice)) {
            fresh();
            flash.arm(at, c.mode, c.kind);
            Outcome o = run(ops);
            EXPECT_TRUE(o.cut) << "operation " << at << " was not reached";
            const std::string where = "cut at operation " + std::to_string(at) + " mode " + std::to_string((int)c.mode) + "/" + std::to_string(c.kind);
            if (!twice) {
                note(result, settle(o), where);
                continue;
            }
            const Flash after_cut = flash;
            flash.arm(-1, Cut::None, 0);
            power_on();
            const long recovery = flash.ops;
            if (recovery == 0) {
                flash = after_cut;
                note(result, settle(o), where + ", start-up without flash operations");
            }
            for (long again = 0; again < recovery; ++again) {
                for (const CutPoint &c2 : cut_points(false)) {
                    flash = after_cut;
                    flash.arm(again, c2.mode, c2.kind);
                    power_on();
                    note(result, settle(o), where + ", then at start-up operation " + std::to_string(again) + " mode " + std::to_string((int)c2.mode) + "/" + std::to_string(c2.kind));
                }
            }
        }
    }
    printf("             %ld flash operations, %ld power cuts, %ld broke the rule\n", total, result.runs, result.lost);
    return result;
}

#ifdef WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
#    define EXPECT_SAFE(result) EXPECT_GT((result).lost, 0) << "the unsafe order went unnoticed in " << (result).runs << " runs"
#else
#    define EXPECT_SAFE(result) EXPECT_EQ((result).lost, 0) << (result).first << " (" << (result).runs << " runs)"
#endif

// Scenarios. A generation takes SLOTS appends; the last one consolidates.
std::vector<Op> scenario_appends() {
    return writes(0, 5) + REBOOT + writes(5, 3) + REBOOT + writes(8, 2);
}
std::vector<Op> scenario_rollover() {
    return writes(0, SLOTS + 3) + REBOOT + writes(SLOTS + 3, 2);
}
std::vector<Op> scenario_two_rollovers() {
    return writes(0, 2 * SLOTS + 5) + REBOOT;
}
std::vector<Op> scenario_format() {
    return writes(0, 4) + ERASE + writes(4, 3) + REBOOT + ERASE + REBOOT + writes(7, 1);
}
std::vector<Op> scenario_full_log_reboots() {
    return writes(0, SLOTS - 1) + REBOOT + writes(SLOTS - 1, 2) + REBOOT + writes(SLOTS + 1, SLOTS) + REBOOT;
}

////////////////////////////////////////////////////////////////////////////////
// Bank images built here, independently of the code under test

void put32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
}
void put64(uint8_t *p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)(v >> (8 * i));
}

uint32_t seed_data(int bank, const Image &logical) {
    uint8_t *page = flash.mem[bank][1];
    memset(page, 0xFF, PAGE);
    memcpy(page, logical.data(), LOGICAL);
    Image copy = logical;
    put64(page + LOGICAL, fnv_64a_buf(copy.data(), LOGICAL, FNV1A_64_INIT));
    return fnv_32a_buf(page, PAGE, FNV1_32A_INIT);
}

void seed_header(int bank, uint32_t sequence, bool empty, uint32_t data_fnv) {
    uint8_t *page = flash.mem[bank][0];
    memset(page, 0xFF, PAGE);
    put32(page + 0, 0x31424C57u);
    page[4] = 1;
    page[5] = 0;
    page[6] = (uint8_t)PAGES;
    page[7] = (uint8_t)(PAGES >> 8);
    page[8] = (uint8_t)PAGE;
    page[9] = (uint8_t)(PAGE >> 8);
    page[10] = (uint8_t)SLOTS;
    page[11] = 0;
    put32(page + 12, LOGICAL);
    put32(page + 16, sequence);
    put32(page + 20, data_fnv);
    put32(page + 24, empty ? 1 : 0);
    put32(page + 28, fnv_32a_buf(page, 28, FNV1_32A_INIT));
}

uint32_t blank_fnv() {
    uint8_t blank[PAGE];
    memset(blank, 0xFF, PAGE);
    return fnv_32a_buf(blank, PAGE, FNV1_32A_INIT);
}

// A multi-byte write log entry as the algorithm encodes it.
uint64_t log_entry(uint32_t address, const std::vector<uint8_t> &bytes) {
    uint8_t raw[8] = {0};
    raw[0]         = (uint8_t)(((bytes.size() & 7) << 3) | ((address >> 16) & 7));
    raw[1]         = (uint8_t)(address >> 8);
    raw[2]         = (uint8_t)address;
    for (size_t i = 0; i < bytes.size(); ++i) raw[3 + i] = bytes[i];
    uint64_t v = 0;
    for (int i = 7; i >= 0; --i) v = (v << 8) | raw[i];
    return v;
}

void seed_record(int bank, int slot, uint32_t sequence, uint64_t unit) {
    uint8_t *page = flash.mem[bank][2 + slot];
    uint8_t  hashed[16];
    memset(page, 0xFF, PAGE);
    put64(page, unit);
    put32(page + 8, (uint32_t)slot);
    memcpy(hashed, page, 12);
    put32(hashed + 12, sequence);
    put32(page + 12, fnv_32a_buf(hashed, 16, FNV1_32A_INIT));
}

Image pattern(uint8_t salt) {
    Image image;
    for (uint32_t i = 0; i < LOGICAL; ++i) image[i] = (uint8_t)(i * 3 + salt);
    return image;
}

} // namespace

class WearLevelingBanked : public ::testing::Test {
   protected:
    void SetUp() override {
        fresh();
    }
    void TearDown() override {
        EXPECT_EQ(flash.violations, 0) << "a page was programmed twice between erases";
    }
};

static const wear_leveling_banked_info_t *info() {
    return wear_leveling_banked_info();
}

TEST_F(WearLevelingBanked, FirstUse_ReadsZerosAndTouchesNothing) {
    Image zeros;
    zeros.fill(0);
    EXPECT_EQ(read_all(), zeros);
    EXPECT_EQ(info()->active, WEAR_LEVELING_BANKED_NO_BANK);
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_OK);
    EXPECT_EQ(flash.erases + flash.programs, 0);
}

TEST_F(WearLevelingBanked, Geometry) {
    // What the CH32V205 keyboard uses; the test definitions must not drift.
    EXPECT_EQ(LOGICAL, 248u);
    EXPECT_EQ(SLOTS, 30);
    EXPECT_EQ(PAGES, 32);
    EXPECT_EQ(WEAR_LEVELING_BANKED_SECTORS, 4);
    EXPECT_EQ(WEAR_LEVELING_BANKED_BANK_SIZE, 8192);
}

TEST_F(WearLevelingBanked, FirstAppend_CommitsAnEmptyGenerationFirst) {
    const uint8_t v = 0x42;
    EXPECT_EQ(wear_leveling_write(10, &v, 1), WEAR_LEVELING_SUCCESS);
    EXPECT_EQ(info()->active, 0);
    EXPECT_EQ(info()->sequence, 1u);
    EXPECT_EQ(info()->empty, 1);
    EXPECT_EQ(info()->slots, 1);
    // The bank is erased even though it read blank: blank proves nothing.
    EXPECT_EQ(flash.erases, WEAR_LEVELING_BANKED_SECTORS);
    EXPECT_EQ(flash.programs, 2); // header, entry
}

TEST_F(WearLevelingBanked, Append_SurvivesStartUpAndIsRepacked) {
    Outcome o = run(writes(0, 7));
    ASSERT_EQ(o.error, "");
    const std::vector<uint64_t> before = read_virtual();
    const uint32_t              seq    = info()->sequence;
    const uint8_t               bank   = info()->active;

    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), o.ack);
    EXPECT_EQ(info()->repacks, 1);
    EXPECT_EQ(info()->sequence, seq + 1);
    EXPECT_EQ(info()->active, bank ^ 1);
    EXPECT_EQ(info()->slots, 7);
    EXPECT_EQ(read_virtual(), before) << "the copy changed what the algorithm reads";
    EXPECT_EQ(wear_leveling_banked_scan(), 0);
}

TEST_F(WearLevelingBanked, Consolidation_OnTheLastSlot) {
    for (int i = 0; i < SLOTS; ++i) {
        Op op = write_op(i);
        EXPECT_EQ(wear_leveling_write(op.address, op.bytes.data(), op.bytes.size()), i == SLOTS - 1 ? WEAR_LEVELING_CONSOLIDATED : WEAR_LEVELING_SUCCESS) << i;
    }
    EXPECT_EQ(info()->sequence, 2u);
    EXPECT_EQ(info()->active, 1);
    EXPECT_EQ(info()->empty, 0);
    EXPECT_EQ(info()->slots, 0);
    const Image           image  = read_all();
    const std::vector<uint64_t> before = read_virtual();
    for (int s = 0; s < SLOTS; ++s) EXPECT_EQ(before[(LOG_BASE / 8) + s], 0u);

    const long erases = flash.erases;
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), image);
    EXPECT_EQ(info()->repacks, 0) << "a generation without entries needs no copy";
    EXPECT_EQ(flash.erases, erases) << "a clean start-up erased something";
    EXPECT_EQ(read_virtual(), before);
}

TEST_F(WearLevelingBanked, Wear_OneBankEraseForEachGeneration) {
    Outcome o = run(writes(0, 10 * SLOTS));
    ASSERT_EQ(o.error, "");
    EXPECT_EQ(info()->commits, 11); // the empty one and ten consolidations
#ifndef WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
    // Each bank once before its first use, then the retired bank each time.
    EXPECT_EQ(flash.erases, 12 * WEAR_LEVELING_BANKED_SECTORS);
#endif
}

TEST_F(WearLevelingBanked, Format_ReadsZerosAndStaysSo) {
    Image zeros;
    zeros.fill(0);
    ASSERT_EQ(run(writes(0, 6)).error, "");
    EXPECT_EQ(wear_leveling_erase(), WEAR_LEVELING_SUCCESS);
    EXPECT_EQ(read_all(), zeros);
    EXPECT_EQ(info()->empty, 1);
    EXPECT_EQ(info()->slots, 0);
    const std::vector<uint64_t> v = read_virtual();
    Image                       z = zeros;
    EXPECT_EQ(v[LOGICAL / 8], fnv_64a_buf(z.data(), LOGICAL, FNV1A_64_INIT)) << "an empty generation reads with the hash of zeros";
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), zeros);
    EXPECT_EQ(read_virtual(), v);
}

TEST_F(WearLevelingBanked, PowerCut_Appends) {
    EXPECT_SAFE(sweep(scenario_appends(), false));
}

TEST_F(WearLevelingBanked, PowerCut_Rollover) {
    EXPECT_SAFE(sweep(scenario_rollover(), false));
}

TEST_F(WearLevelingBanked, PowerCut_TwoRollovers) {
    EXPECT_SAFE(sweep(scenario_two_rollovers(), false));
}

TEST_F(WearLevelingBanked, PowerCut_Format) {
    SweepResult r = sweep(scenario_format(), false);
#ifdef WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
    EXPECT_GT(r.runs, 0);
#else
    EXPECT_SAFE(r);
#endif
}

TEST_F(WearLevelingBanked, PowerCut_FullLogAcrossStartUps) {
    EXPECT_SAFE(sweep(scenario_full_log_reboots(), false));
}

TEST_F(WearLevelingBanked, PowerCut_AgainDuringRecovery_Appends) {
    EXPECT_SAFE(sweep(scenario_appends(), true));
}

TEST_F(WearLevelingBanked, PowerCut_AgainDuringRecovery_Rollover) {
    EXPECT_SAFE(sweep(scenario_rollover(), true));
}

TEST_F(WearLevelingBanked, PowerCut_AgainDuringRecovery_Format) {
    SweepResult r = sweep(scenario_format(), true);
#ifdef WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
    EXPECT_GT(r.runs, 0);
#else
    EXPECT_SAFE(r);
#endif
}

// The witness: one acknowledged byte, then a consolidation that is cut just
// before the header of the new generation is programmed. With the right
// order the old bank still stands; with the wrong one both are gone.
TEST_F(WearLevelingBanked, PowerCut_Witness) {
    const uint8_t         witness = 0x77;
    const std::vector<Op> ops     = std::vector<Op>{Op{Op::Write, 200, {witness}}} + writes(0, SLOTS - 1);

    flash.arm(-1, Cut::None, 0);
    ASSERT_EQ(run(ops).error, "");
    ASSERT_EQ(info()->sequence, 2u) << "the scenario must end with the consolidation";
    // The last operations of a commit: header, then the old bank's sectors.
    const long header = flash.ops - 1 - WEAR_LEVELING_BANKED_SECTORS;

    fresh();
    flash.arm(header, Cut::Before, 0);
    Outcome o = run(ops);
    ASSERT_TRUE(o.cut);
    flash.arm(-1, Cut::None, 0);
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    uint8_t got = 0;
    wear_leveling_read(200, &got, 1);
#ifdef WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
    EXPECT_NE(got, witness) << "the unsafe order kept the witness: the test cannot see a loss";
    EXPECT_EQ(info()->active, WEAR_LEVELING_BANKED_NO_BANK);
#else
    EXPECT_EQ(got, witness);
    // The last write was in the log before the consolidation began.
    EXPECT_EQ(read_all(), o.alt);
#endif
}

#ifndef WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER

// An operation that fails or does not read back: the store reports the
// failure, refuses everything after it, and the next start-up has the
// acknowledged data.
TEST_F(WearLevelingBanked, FlashFailure_AtEveryOperation) {
    const std::vector<Op> ops = scenario_rollover() + ERASE + writes(100, 3);
    flash.arm(-1, Cut::None, 0);
    ASSERT_EQ(run(ops).error, "");
    const long total = flash.ops;
    long       failed = 0, tolerated = 0;

    for (long at = 0; at < total; ++at) {
        for (Fail mode : {Fail::Error, Fail::Corrupt}) {
            fresh();
            flash.arm_fail(at, mode);
            Outcome o = run(ops, true);
            ASSERT_FALSE(o.cut);
            const std::string where = "failure at operation " + std::to_string(at) + " mode " + std::to_string((int)mode);
            if (o.failed) {
                failed++;
                // Latched: nothing is accepted until the next start-up.
                const uint8_t a = 0x11, b = 0x22;
                EXPECT_EQ(wear_leveling_write(3, &a, 1), WEAR_LEVELING_FAILED) << where;
                EXPECT_EQ(wear_leveling_write(90, &b, 1), WEAR_LEVELING_FAILED) << where;
                EXPECT_EQ(wear_leveling_erase(), WEAR_LEVELING_FAILED) << where;
                EXPECT_NE(info()->fault, WEAR_LEVELING_BANKED_OK) << where;
            } else {
                // Only an old bank that did not erase is tolerated: the
                // generation was committed before it.
                tolerated++;
                EXPECT_TRUE(flash.failed_an_erase) << where << ": a program that failed went unreported";
                EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_OK) << where;
            }
            EXPECT_EQ(settle(o), "") << where;
        }
    }
    printf("             %ld flash operations, %ld failures reported, %ld tolerated\n", total, failed, tolerated);
    EXPECT_GT(failed, 0);
    EXPECT_GT(tolerated, 0);
}

// A write fails, the same value is written again, then the board restarts.
TEST_F(WearLevelingBanked, FlashFailure_RetryOfTheSameValue) {
    ASSERT_EQ(run(writes(0, 3)).error, "");
    const Image   before = read_all();
    const uint8_t v      = (uint8_t)(before[120] + 1);

    flash.arm_fail(0, Fail::Corrupt); // the entry does not read back
    EXPECT_EQ(wear_leveling_write(120, &v, 1), WEAR_LEVELING_FAILED);
    flash.arm(-1, Cut::None, 0);
    EXPECT_EQ(wear_leveling_write(120, &v, 1), WEAR_LEVELING_FAILED) << "reported as stored from the RAM copy";
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_FAULT_RECORD);

    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), before);
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_OK);
    EXPECT_EQ(wear_leveling_write(120, &v, 1), WEAR_LEVELING_SUCCESS);
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    uint8_t got = 0;
    wear_leveling_read(120, &got, 1);
    EXPECT_EQ(got, v);
}

// A consolidation fails at its erase, at its data page and at its header.
// The algorithm's write position differs between a failed erase and a failed
// write, and writes go on without a restart.
TEST_F(WearLevelingBanked, FlashFailure_InAConsolidationThenMoreWrites) {
    for (int which = 0; which < 3; ++which) {
        fresh();
        ASSERT_EQ(run(writes(0, SLOTS - 1)).error, "");
        // The other bank has not been erased in this session, so the
        // consolidation is: its four sectors, the data page, the header.
        const Image before = read_all();
        Op          last   = write_op(SLOTS - 1);
        Image       after  = before;
        memcpy(&after[last.address], last.bytes.data(), last.bytes.size());
        ASSERT_NE(after, before);

        // Operation 0 is the last log entry.
        static const long    at[]    = {1, 5, 6};
        static const Fail    mode[]  = {Fail::Error, Fail::Corrupt, Fail::Corrupt};
        static const uint8_t fault[] = {WEAR_LEVELING_BANKED_FAULT_ERASE, WEAR_LEVELING_BANKED_FAULT_DATA, WEAR_LEVELING_BANKED_FAULT_HEADER};
        flash.arm_fail(at[which], mode[which]);
        EXPECT_EQ(wear_leveling_write(last.address, last.bytes.data(), last.bytes.size()), WEAR_LEVELING_FAILED) << which;
        EXPECT_EQ(info()->fault, fault[which]) << which;
        flash.arm(-1, Cut::None, 0);

        const long    programs = flash.programs, erases = flash.erases;
        const uint8_t a = 0x31, b = 0x32;
        EXPECT_EQ(wear_leveling_write(last.address, last.bytes.data(), last.bytes.size()), WEAR_LEVELING_FAILED) << which;
        EXPECT_EQ(wear_leveling_write(7, &a, 1), WEAR_LEVELING_FAILED) << which;
        EXPECT_EQ(wear_leveling_write(150, &b, 1), WEAR_LEVELING_FAILED) << which;
        EXPECT_EQ(wear_leveling_erase(), WEAR_LEVELING_FAILED) << which;
        EXPECT_EQ(flash.programs, programs) << which;
        EXPECT_EQ(flash.erases, erases) << which;

        // The last entry was in the log before the consolidation began.
        Outcome o;
        o.ack = o.alt = after;
        EXPECT_EQ(settle(o), "") << which;
    }
}

// The old bank does not erase after a commit, a value changes in the new
// bank, and at the next start-up the new bank cannot be written again: the
// old generation is served. A write of the value it holds must not be
// reported as stored, the next start-up may read the newer one.
TEST_F(WearLevelingBanked, FlashFailure_FallBackToTheOlderGenerationIsReadOnly) {
    // A short log, so that the start-up below has nothing to consolidate.
    ASSERT_EQ(run(writes(0, 3)).error, "");
    const uint8_t old_bank = info()->active;
    uint8_t       old_value = 0;
    wear_leveling_read(60, &old_value, 1);

    // The start-up copy commits in the other bank and cannot retire this one.
    flash.erase_broken[old_bank] = true;
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->retire_failures, 1);
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_OK);
    const uint8_t new_bank = info()->active;
    ASSERT_NE(new_bank, old_bank);
    const uint8_t new_value = (uint8_t)(old_value + 1);
    EXPECT_EQ(wear_leveling_write(60, &new_value, 1), WEAR_LEVELING_SUCCESS);
    const Image newer = read_all();

    flash.erase_broken[old_bank] = false;
    flash.erase_broken[new_bank] = true;
    EXPECT_NE(power_on(), WEAR_LEVELING_FAILED) << "the start-up itself has nothing to report";
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_FAULT_REPACK);
    EXPECT_EQ(info()->active, old_bank);
    uint8_t got = 0;
    wear_leveling_read(60, &got, 1);
    EXPECT_EQ(got, old_value);
    const long programs = flash.programs;
    EXPECT_EQ(wear_leveling_write(60, &old_value, 1), WEAR_LEVELING_FAILED) << "reported as stored, the other bank holds a newer value";
    EXPECT_EQ(wear_leveling_write(60, &new_value, 1), WEAR_LEVELING_FAILED);
    EXPECT_EQ(flash.programs, programs);

    // The flash works again: the newer generation is found.
    flash.erase_broken[new_bank] = false;
    Outcome o;
    o.ack = o.alt = newer;
    EXPECT_EQ(settle(o), "");
}

TEST_F(WearLevelingBanked, TornDataUnderAValidHeader_IsRejected) {
    const Image old_data = pattern(1), new_data = pattern(2);
    flash.reset();
    seed_header(0, 5, false, seed_data(0, old_data));
    seed_header(1, 6, false, seed_data(1, new_data));
    ASSERT_NE(new_data[17] & 0x01, 0);
    flash.mem[1][1][17] &= 0xFE; // one bit of the newer data page is wrong
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->boot_state[0], WEAR_LEVELING_BANKED_BANK_VALID);
    EXPECT_EQ(info()->boot_state[1], WEAR_LEVELING_BANKED_BANK_DIRTY);
    EXPECT_EQ(info()->active, 0);
    EXPECT_EQ(read_all(), old_data);
    EXPECT_EQ(wear_leveling_banked_scan(), 0);
    for (int p = 0; p < PAGES; ++p) EXPECT_EQ(flash.mem[1][p][0], 0xFF) << "the loser was not erased, page " << p;
}

TEST_F(WearLevelingBanked, HigherSequenceWins_AndTheLoserIsErased) {
    const Image a = pattern(3), b = pattern(4);
    flash.reset();
    seed_header(0, 9, false, seed_data(0, a));
    seed_header(1, 8, false, seed_data(1, b));
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->active, 0);
    EXPECT_EQ(info()->boot_ties, 0);
    EXPECT_EQ(read_all(), a);
    // Written again in its own bank before the other one went.
    EXPECT_EQ(info()->sequence, 10u);
    EXPECT_EQ(flash.erases, 2 * WEAR_LEVELING_BANKED_SECTORS);
    EXPECT_EQ(wear_leveling_banked_scan(), 0);
    for (int p = 0; p < PAGES; ++p) EXPECT_EQ(flash.mem[1][p][0], 0xFF) << "the loser was not erased, page " << p;
}

// The header of the newer of two generations may be a page whose program was
// cut: it reads as intended at one start-up and not at the next. Until it has
// been written again, the older generation must stand. Power is cut at every
// operation of the start-up and the header, if it is still the one that was
// found, then stops checking.
TEST_F(WearLevelingBanked, NewerHeaderThatDecays_TheOlderGenerationStands) {
    const Image data = pattern(12);
    long        runs = 0;
    for (int newer = 0; newer < 2; ++newer) {
        for (int entries = 0; entries < 2; ++entries) {
            auto seed = [&]() {
                flash.reset();
                seed_header(newer ^ 1, 5, false, seed_data(newer ^ 1, data));
                seed_header(newer, 6, false, seed_data(newer, data));
                // The older generation may hold in its log what the newer one has in its data.
                if (entries) seed_record(newer ^ 1, 0, 5, log_entry(9, {data[9]}));
            };
            seed();
            uint8_t header[PAGE];
            memcpy(header, flash.mem[newer][0], PAGE);
            flash.arm(-1, Cut::None, 0);
            ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
            const long total = flash.ops;
            ASSERT_GT(total, 0);
            for (long at = 0; at < total; ++at) {
                for (const CutPoint &c : cut_points(true)) {
                    seed();
                    flash.arm(at, c.mode, c.kind);
                    power_on();
                    ASSERT_TRUE(flash.dead);
                    if (memcmp(header, flash.mem[newer][0], PAGE) == 0) {
                        flash.mem[newer][0][30] &= 0x55; // its checksum no longer matches
                        flash.mem[newer][0][31] &= 0xAA;
                    }
                    Outcome o;
                    o.ack = o.alt = data;
                    EXPECT_EQ(settle(o), "") << "newer bank " << newer << ", cut at start-up operation " << at << " mode " << (int)c.mode << "/" << c.kind;
                    runs++;
                }
            }
        }
    }
    printf("             %ld cuts\n", runs);
    EXPECT_GT(runs, 0);
}

// A full log whose consolidation fails, then a start-up at which the copy
// fails too: the settings stay readable and nothing is reported as written.
TEST_F(WearLevelingBanked, FlashFailure_AtStartUpWithAFullLog) {
    const uint8_t         witness = 0x77;
    const std::vector<Op> ops     = std::vector<Op>{Op{Op::Write, 200, {witness}}} + writes(0, SLOTS - 2);
    ASSERT_EQ(run(ops).error, "");
    Image after = read_all();
    Op    last  = write_op(SLOTS - 2);
    memcpy(&after[last.address], last.bytes.data(), last.bytes.size());

    const uint8_t spare = info()->active ^ 1;
    flash.erase_broken[spare] = true;
    EXPECT_EQ(wear_leveling_write(last.address, last.bytes.data(), last.bytes.size()), WEAR_LEVELING_FAILED);

    // The entry is in the log all the same. The start-up cannot copy.
    EXPECT_EQ(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_FAULT_REPACK);
    EXPECT_EQ(info()->slots, SLOTS);
    EXPECT_EQ(read_all(), after) << "the settings must stay readable";
    const long    programs = flash.programs;
    const uint8_t zero     = 0, other = 0x12;
    EXPECT_EQ(wear_leveling_write(200, &zero, 1), WEAR_LEVELING_FAILED) << "reported as written, the flash holds the witness";
    EXPECT_EQ(wear_leveling_write(200, &witness, 1), WEAR_LEVELING_FAILED);
    EXPECT_EQ(wear_leveling_write(20, &other, 1), WEAR_LEVELING_FAILED);
    EXPECT_EQ(flash.programs, programs);

    // The flash works again.
    flash.erase_broken[spare] = false;
    Outcome o;
    o.ack = o.alt = after;
    EXPECT_EQ(settle(o), "");
}

TEST_F(WearLevelingBanked, EqualSequences_BankZeroAndCounted) {
    const Image a = pattern(5), b = pattern(6);
    flash.reset();
    seed_header(0, 4, false, seed_data(0, a));
    seed_header(1, 4, false, seed_data(1, b));
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->active, 0);
    EXPECT_EQ(info()->boot_ties, 1);
    EXPECT_EQ(read_all(), a);
}

TEST_F(WearLevelingBanked, TornLastSlot_EndsTheLogAndIsRepackedAway) {
    Image data = pattern(7);
    flash.reset();
    seed_header(0, 3, false, seed_data(0, data));
    seed_record(0, 0, 3, log_entry(20, {0xAA, 0xBB}));
    seed_record(0, 1, 3, log_entry(30, {0xCC}));
    seed_record(0, 2, 3, log_entry(40, {0xDD}));
    flash.mem[0][2 + 2][13] ^= 0x10; // the third entry does not check
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    data[20] = 0xAA;
    data[21] = 0xBB;
    data[30] = 0xCC;
    EXPECT_EQ(read_all(), data);
    EXPECT_EQ(info()->boot_torn, 1);
    EXPECT_EQ(info()->repacks, 1);
    EXPECT_EQ(info()->active, 1);
    EXPECT_EQ(info()->slots, 2);
    EXPECT_EQ(wear_leveling_banked_scan(), 0);
}

TEST_F(WearLevelingBanked, EntryOfAnotherGeneration_IsNotReplayed) {
    Image data = pattern(8);
    flash.reset();
    seed_header(0, 3, false, seed_data(0, data));
    seed_record(0, 0, 2, log_entry(20, {0xAA})); // right slot, older sequence
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), data);
    EXPECT_EQ(info()->boot_torn, 1);
    EXPECT_EQ(info()->repacks, 1);
}

TEST_F(WearLevelingBanked, StrayPageAfterTheLog_ForcesTheCopy) {
    Image data = pattern(9);
    flash.reset();
    seed_header(0, 3, false, seed_data(0, data));
    seed_record(0, 5, 3, log_entry(30, {0xBB})); // valid, but after a blank slot
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), data);
    // Without an entry before it nothing else asks for the copy.
    EXPECT_EQ(info()->repacks, 1);
    EXPECT_EQ(info()->active, 1);
    EXPECT_EQ(info()->slots, 0);
    EXPECT_EQ(wear_leveling_banked_scan(), 0);
}

TEST_F(WearLevelingBanked, Garbage_GivesDefaultsAndAWorkingStore) {
    uint32_t seed = 12345;
    flash.reset();
    for (auto &bank : flash.mem)
        for (auto &page : bank)
            for (auto &byte : page) byte = (uint8_t)xorshift(seed);
    const Flash garbage = flash;
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->boot_state[0], WEAR_LEVELING_BANKED_BANK_DIRTY);
    EXPECT_EQ(info()->boot_state[1], WEAR_LEVELING_BANKED_BANK_DIRTY);
    EXPECT_EQ(flash.erases, 2 * WEAR_LEVELING_BANKED_SECTORS);
    flash = garbage;
    Outcome o;
    o.ack.fill(0);
    o.alt = o.ack;
    EXPECT_EQ(settle(o), "");
}

TEST_F(WearLevelingBanked, WrongGeometryInTheHeader_IsNotTrusted) {
    const Image a = pattern(10);
    flash.reset();
    seed_header(0, 5, false, seed_data(0, a));
    flash.mem[0][0][10] = (uint8_t)(SLOTS - 1); // another slot count, checksum made right
    put32(flash.mem[0][0] + 28, fnv_32a_buf(flash.mem[0][0], 28, FNV1_32A_INIT));
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->active, WEAR_LEVELING_BANKED_NO_BANK);
    Image zeros;
    zeros.fill(0);
    EXPECT_EQ(read_all(), zeros);
}

TEST_F(WearLevelingBanked, SequenceUsedUp_RefusesToCommit) {
    Image data = pattern(11);
    flash.reset();
    seed_header(0, 0xFFFFFFFEu, false, seed_data(0, data));
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), data);
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_OK);

    // An append needs a copy into the other bank first, under a sequence
    // that does not exist: it is refused and the generation stands.
    const uint8_t v = (uint8_t)(data[50] + 1);
    EXPECT_EQ(wear_leveling_write(50, &v, 1), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->fault, WEAR_LEVELING_BANKED_FAULT_SEQUENCE);
    EXPECT_EQ(info()->active, 0);
    // (The algorithm's RAM copy keeps the refused byte until the next start-up.)
    const uint8_t w = (uint8_t)(data[60] + 1);
    EXPECT_EQ(wear_leveling_write(60, &w, 1), WEAR_LEVELING_FAILED);
    EXPECT_EQ(wear_leveling_erase(), WEAR_LEVELING_FAILED);
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(read_all(), data);

    // 0 and 0xFFFFFFFF are not sequences at all.
    for (uint32_t bad : {0u, 0xFFFFFFFFu}) {
        flash.reset();
        seed_header(0, bad, false, seed_data(0, data));
        ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
        EXPECT_EQ(info()->active, WEAR_LEVELING_BANKED_NO_BANK) << bad;
    }
}

TEST_F(WearLevelingBanked, Scan_SeesADamagedPage) {
    ASSERT_EQ(run(writes(0, 4)).error, "");
    EXPECT_EQ(wear_leveling_banked_scan(), 0);
    flash.mem[info()->active][2 + 1][0] &= 0x0F;
    EXPECT_EQ(wear_leveling_banked_scan(), 1);
    flash.mem[info()->active][2 + 9][200] = 0x00;
    EXPECT_EQ(wear_leveling_banked_scan(), 2);
}

TEST_F(WearLevelingBanked, EmptyGenerationWithADataPage_IsNotTrusted) {
    flash.reset();
    seed_header(0, 2, true, blank_fnv());
    flash.mem[0][1][0] = 0x00;
    ASSERT_NE(power_on(), WEAR_LEVELING_FAILED);
    EXPECT_EQ(info()->active, WEAR_LEVELING_BANKED_NO_BANK);
    EXPECT_EQ(info()->boot_state[0], WEAR_LEVELING_BANKED_BANK_DIRTY);
}

#endif // WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
