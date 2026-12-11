// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/* Four bytes of the settings for the counter that the storage commands write
   (0xD5 in keymap.c). */
#define EECONFIG_USER_DATA_SIZE 4

/* The USB driver counts the IN packets that were not ready when the host
   asked for them: the storm commands report it. */
/* No NAK statistics in the USBFS driver. */
