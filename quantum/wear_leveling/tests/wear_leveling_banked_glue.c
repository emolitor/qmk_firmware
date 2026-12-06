// Copyright 2026 Eric Molitor (@emolitor)
// SPDX-License-Identifier: GPL-2.0-or-later

// The wear leveling algorithm keeps its state in a static object that
// wear_leveling_init() does not reset completely (the "unlocked" flag
// survives). A test that cuts the power needs RAM as it is after a reset, so
// the algorithm is compiled into this file and given a way to forget.
#include "wear_leveling.c"

void wear_leveling_test_forget(void) {
    memset(&wear_leveling, 0, sizeof(wear_leveling));
}
