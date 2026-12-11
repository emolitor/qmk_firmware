// Copyright 2026 Eric Molitor (@emolitor)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/* Settings store: two banks of 4kB at the top of the flash (ld/), each of
   16 pages: a header, the 120 bytes of settings and 14 write log entries. A
   bank is four of the controller's 1kB erase sectors. QMK's wear levelling
   needs a backing size of at least twice the settings, which sets the
   ratio: 248 bytes of settings, as on the CH32V205, would need banks of
   8kB. */
#define WEAR_LEVELING_BANKED_SECTOR_PAGES 4
#define BACKING_STORE_WRITE_SIZE 8
#define WEAR_LEVELING_LOGICAL_SIZE 120
#define WEAR_LEVELING_BACKING_SIZE 240
