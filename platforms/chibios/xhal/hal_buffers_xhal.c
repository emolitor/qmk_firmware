// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The buffers queues of the classic ChibiOS HAL, compiled for an XHAL build.
 * The source includes hal.h only and expects it to bring in the OSAL and its
 * own header, which the XHAL one does not.
 */
#include <hal.h>

#include "osal.h"
#include "hal_buffers.h"

#include XHAL_CLASSIC_HAL_BUFFERS_C
