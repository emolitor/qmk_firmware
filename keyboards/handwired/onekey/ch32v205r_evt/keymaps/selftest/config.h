// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/* Room for the dynamic keymap and its macros in the RAM backed settings. */
#define TRANSIENT_EEPROM_SIZE 1024

/* The USB driver counts the IN packets that were not ready when the host
   asked for them: the storm commands report it. */
#define CH32_USB_USBHS_NAK_STATISTICS TRUE
