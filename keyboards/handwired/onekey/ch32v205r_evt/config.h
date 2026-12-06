// Copyright 2026 Eric Molitor (@emolitor)
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/* Settings in the last 16 KB of the flash (ld/CH32V205xC.ld), in two banks of
   32 pages: a header, the 248 bytes of settings and 30 write log entries. */
#define BACKING_STORE_WRITE_SIZE 8
#define WEAR_LEVELING_LOGICAL_SIZE 248
#define WEAR_LEVELING_BACKING_SIZE 496
