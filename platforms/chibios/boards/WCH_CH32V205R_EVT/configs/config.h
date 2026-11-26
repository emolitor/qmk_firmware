// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/* The IN and OUT directions of an endpoint number are independent. */
#ifndef USB_ENDPOINTS_ARE_REORDERABLE
#    define USB_ENDPOINTS_ARE_REORDERABLE
#endif
