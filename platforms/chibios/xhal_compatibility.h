// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/*
 * QMK is written against the classic ChibiOS HAL. This header is included,
 * through chibios_config.h, when the MCU is supported by XHAL only
 * (USE_XHAL = yes in mcu_selection.mk). It maps the names that changed in
 * XHAL while keeping their meaning, and declares the classic-looking USB
 * entry points implemented by xhal/usb_xhal.c for the parts whose model
 * changed: the driver callbacks and the control requests.
 */

#include <ch.h>
#include <hal.h>

/* XHAL has no OSAL and no buffers queues: both are taken from the classic
   HAL sources, which only depend on the kernel. */
#include "osal.h"
#include "hal_buffers.h"

/*===========================================================================*/
/* Embedded flash.                                                           */
/*===========================================================================*/

#define eflStart(eflp, config) drvStart(eflp, config)
#define eflStop(eflp) drvStop(eflp)

/*===========================================================================*/
/* USB, names.                                                               */
/*===========================================================================*/

typedef hal_usb_driver_c     USBDriver;
typedef usb_descriptor_t     USBDescriptor;
typedef usb_cdc_linecoding_t cdc_linecoding_t;

#define USB_STOP HAL_DRV_STATE_STOP
#define USB_READY HAL_DRV_STATE_READY

#define usbGetDriverStateI(usbp) usbGetDriverStateX(usbp)
#define usbGetTransmitStatusI(usbp, ep) (((usbp)->transmitting & (uint16_t)(1U << (ep))) != 0U)
#define usbGetReceiveStatusI(usbp, ep) (((usbp)->receiving & (uint16_t)(1U << (ep))) != 0U)

/* The endpoint configuration ends the same way on every XHAL port: a
   reserved field, to be set to one, and the SETUP buffer. */
#define usb_lld_endpoint_fields 1, NULL,

/*===========================================================================*/
/* USB, driver callbacks and control requests.                               */
/*===========================================================================*/

/*
 * In the classic HAL the application gives the driver three callbacks, all
 * called from the USB interrupt: bus events, descriptors and a hook for the
 * control requests, which answers with usbSetupTransfer(). In XHAL the bus
 * events are methods of a binder object and the control requests are served
 * by a thread. usb_xhal.c owns the binder and the thread and calls the same
 * three callbacks:
 * - the events callback with the system lock held, from the interrupt or
 *   from the thread, see usb_event_lock() in usb_main.c;
 * - the descriptors callback and the requests hook from the thread, without
 *   the lock. They must read the request with usb_setup_packet(): the copy
 *   in the driver is overwritten by the next SETUP packet at any time;
 * - the callback passed to usbSetupTransfer() from the thread, after the
 *   status stage, and only if the request has not been superseded.
 */
typedef enum { USB_EVENT_RESET = 0, USB_EVENT_ADDRESS = 1, USB_EVENT_CONFIGURED = 2, USB_EVENT_UNCONFIGURED = 3, USB_EVENT_SUSPEND = 4, USB_EVENT_WAKEUP = 5, USB_EVENT_STALLED = 6 } usbevent_t;

typedef void (*usbeventcb_t)(USBDriver *usbp, usbevent_t event);
typedef const USBDescriptor *(*usbgetdescriptor_t)(USBDriver *usbp, uint8_t dtype, uint8_t dindex, uint16_t lang);
typedef bool (*usbreqhandler_t)(USBDriver *usbp);

typedef struct {
    usbeventcb_t       event_cb;
    usbgetdescriptor_t get_descriptor_cb;
    usbreqhandler_t    requests_hook_cb;
} USBConfig;

msg_t usb_xhal_start(USBDriver *usbp, const USBConfig *config);
const USBConfig *usb_xhal_get_config(void);
void  usb_xhal_stop(USBDriver *usbp);
void  usb_xhal_setup_transfer(USBDriver *usbp, uint8_t *buf, size_t n, usbcallback_t endcb);

void  usb_xhal_connect_bus(USBDriver *usbp);

#define usbStart(usbp, config) usb_xhal_start(usbp, config)
#define usb_classic_config(usbp) usb_xhal_get_config()
#define usbStop(usbp) usb_xhal_stop(usbp)

/* QMK connects to the bus after a start whose result it does not look at:
   a driver that could not be started is left alone. */
#define usbConnectBus(usbp) usb_xhal_connect_bus(usbp)
#define usbSetupTransfer(usbp, buf, n, endcb) usb_xhal_setup_transfer(usbp, (uint8_t *)(buf), n, endcb)

/* The request being served, a copy that later SETUP packets do not change. */
#define usb_setup_packet(usbp) usbEp0GetRequestX(usbp)

/* The events callback is entered with the system lock held. */
#define usb_event_lock()
#define usb_event_unlock()
