// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/*
 * XHAL has no OSAL: its drivers call the kernel. QMK's USB code and the
 * classic buffers queues are written against it, and the classic OSAL for RT
 * only depends on the kernel: it is used as it is. Its directory cannot be
 * searched in an XHAL build (it holds a system timer binding of the same
 * name as XHAL's), so the file is named in full by platform.mk, from the
 * ChibiOS root of the build.
 */
#include XHAL_CLASSIC_OSAL_H
