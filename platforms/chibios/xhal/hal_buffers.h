// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/*
 * XHAL has no buffers queues, which QMK's USB endpoints are built on. The
 * classic implementation only depends on the kernel and on the OSAL, it is
 * used as it is: this header stands for the one that the classic hal.h
 * includes, hal_buffers_xhal.c compiles the implementation. Both files are
 * named by platform.mk, from the ChibiOS root of the build.
 */
#include "osal.h"
#include XHAL_CLASSIC_HAL_BUFFERS_H
