// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <ch.h>
#include <hal.h>

#include "usb_driver.h"

/*
 * Support for USB controllers that operate at high speed, enabled by
 * USB_HIGH_SPEED_ENABLE = yes in rules.mk. The MCU family tells the speed
 * that was negotiated with the host through usb_is_high_speed(usbp), in
 * chibios_config.h.
 *
 * QMK's descriptors are written for full speed. A device that can operate at
 * high speed also has to describe itself at that speed, where the polling
 * intervals are counted in microframes, and at the speed it is not operating
 * at: the descriptors that differ are made here from the full speed ones.
 */
#if defined(USB_HIGH_SPEED_ENABLE)

/*
 * Polling interval of the input devices at high speed: the endpoints of the
 * keyboard, the mouse, the shared interface, the joystick and the digitizer,
 * which at full speed are polled every USB_POLLING_INTERVAL_MS. A power of
 * two multiple of 125, 125 is 8000 reports per second.
 */
#    if !defined(USB_HIGH_SPEED_POLLING_INTERVAL_US)
#        define USB_HIGH_SPEED_POLLING_INTERVAL_US 125
#    endif

/* A report waits 100 ms at most for the host before the queue of its
   endpoint is emptied: the host must come more often than that. */
#    if USB_HIGH_SPEED_POLLING_INTERVAL_US > 32000
#        error "USB_HIGH_SPEED_POLLING_INTERVAL_US must not be more than 32000"
#    endif

/**
 * @brief   Descriptors that depend on the speed of the link.
 * @details Device qualifier, other speed configuration, and the configuration
 *          when the link is a high speed one.
 * @note    The descriptor is in static storage: the function is for the
 *          context that serves the control endpoint, which reads it until
 *          its next request.
 *
 * @param[in]  usbp         the USB driver
 * @param[in]  dtype        descriptor type of the request
 * @param[in]  dindex       descriptor index of the request
 * @param[out] descriptor   the descriptor, valid until the next call
 * @return                  false if the descriptor does not depend on the
 *                          speed, or does not exist: the caller answers as
 *                          at full speed.
 */
bool usb_high_speed_get_descriptor(USBDriver *usbp, uint8_t dtype, uint8_t dindex, USBDescriptor *descriptor);

/**
 * @brief   Writes the configuration descriptor for one speed.
 *
 * @param[out] buffer       where to write it
 * @param[in]  size         size of the buffer
 * @param[in]  dtype        descriptor type to give it, configuration or
 *                          other speed configuration
 * @param[in]  high_speed   the configuration at high speed, or at full speed
 * @return                  size of the descriptor, zero if it does not fit.
 */
size_t usb_high_speed_make_configuration(uint8_t *buffer, size_t size, uint8_t dtype, bool high_speed);

/**
 * @brief   Polling interval of an interrupt endpoint at high speed.
 * @details Weak, a keyboard can decide differently.
 *
 * @param[in] address               endpoint address, bit 7 set for IN
 * @param[in] full_speed_interval   bInterval of the full speed descriptor,
 *                                  in milliseconds
 * @return                          the interval in microseconds; it is
 *                                  rounded down to 125 times a power of two.
 */
uint32_t usb_high_speed_polling_interval_us(uint8_t address, uint8_t full_speed_interval);

#endif /* USB_HIGH_SPEED_ENABLE */
