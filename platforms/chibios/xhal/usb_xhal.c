// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The USB driver callbacks and control requests of the classic ChibiOS HAL
 * on top of XHAL, see xhal_compatibility.h.
 */

#include <ch.h>
#include <hal.h>

#include "chibios_config.h"

#if !defined(USB_XHAL_EP0_THREAD_STACK_SIZE)
#    define USB_XHAL_EP0_THREAD_STACK_SIZE 1024
#endif

/* Above the main thread, which never sleeps. */
#if !defined(USB_XHAL_EP0_THREAD_PRIORITY)
#    define USB_XHAL_EP0_THREAD_PRIORITY (NORMALPRIO + 1)
#endif

static hal_usb_binder_c binder;
static const USBConfig *usbcfg;
static bool             initialized;

/* The endpoint zero thread only talks to the driver between a completed
   start and the next stop: it waits here otherwise. */
static bool               gate_open;
static thread_reference_t gate_waiter;

/* The answer chosen by the requests hook for the request being served. */
static struct {
    uint8_t      *buf;
    size_t        n;
    usbcallback_t endcb;
    bool          pending;
} transfer;

void usb_xhal_setup_transfer(USBDriver *usbp, uint8_t *buf, size_t n, usbcallback_t endcb) {
    (void)usbp;

    transfer.buf     = buf;
    transfer.n       = n;
    transfer.endcb   = endcb;
    transfer.pending = true;
}

/* ---------------------------------------------------------
 *                         Binder
 * ---------------------------------------------------------
 * The methods are called with the system lock held: reset, suspend and
 * wakeup from the USB interrupt, configure from the endpoint zero thread,
 * unconfigure from that thread or from whoever stops the driver.
 */

static const usb_descriptor_t *binder_get_descriptor(void *ip, uint8_t dtype, uint8_t dindex, uint16_t lang) {
    hal_usb_binder_c *self = (hal_usb_binder_c *)ip;

    return usbcfg->get_descriptor_cb(self->usbp, dtype, dindex, lang);
}

/* The classic HAL allows a configuration without an event callback. */
static void binder_event(USBDriver *usbp, usbevent_t event) {
    if (usbcfg->event_cb != NULL) {
        usbcfg->event_cb(usbp, event);
    }
}

static void binder_reset(void *ip) {
    hal_usb_binder_c *self = (hal_usb_binder_c *)ip;

    __usbbnd_reset_impl(ip);
    binder_event(self->usbp, USB_EVENT_RESET);
}

static void binder_configure(void *ip) {
    hal_usb_binder_c *self = (hal_usb_binder_c *)ip;

    __usbbnd_configure_impl(ip);
    binder_event(self->usbp, USB_EVENT_CONFIGURED);
}

static void binder_unconfigure(void *ip) {
    hal_usb_binder_c *self = (hal_usb_binder_c *)ip;

    __usbbnd_unconfigure_impl(ip);
    binder_event(self->usbp, USB_EVENT_UNCONFIGURED);
}

static void binder_suspend(void *ip) {
    hal_usb_binder_c *self = (hal_usb_binder_c *)ip;

    __usbbnd_suspend_impl(ip);
    binder_event(self->usbp, USB_EVENT_SUSPEND);
}

static void binder_wakeup(void *ip) {
    hal_usb_binder_c *self = (hal_usb_binder_c *)ip;

    __usbbnd_wakeup_impl(ip);
    binder_event(self->usbp, USB_EVENT_WAKEUP);
}

static const struct hal_usb_binder_vmt binder_vmt = {
    .dispose        = __usbbnd_dispose_impl,
    .bind           = __usbbnd_bind_impl,
    .unbind         = __usbbnd_unbind_impl,
    .get_descriptor = binder_get_descriptor,
    .reset          = binder_reset,
    .configure      = binder_configure,
    .unconfigure    = binder_unconfigure,
    .suspend        = binder_suspend,
    .wakeup         = binder_wakeup,
    .sof            = __usbbnd_sof_impl,
    .in             = __usbbnd_in_impl,
    .out            = __usbbnd_out_impl,
    .setup          = __usbbnd_setup_impl,
};

/* ---------------------------------------------------------
 *                   Endpoint zero thread
 * ---------------------------------------------------------
 */

static bool usb_driver_is_serving(USBDriver *usbp) {
    driver_state_t state = usbGetDriverStateX(usbp);

    return (state != HAL_DRV_STATE_UNINIT) && (state != HAL_DRV_STATE_STOP) && (state != HAL_DRV_STATE_STARTING) && (state != HAL_DRV_STATE_STOPPING) && (state != USB_ERROR);
}

/*
 * The device has one configuration. The standard handler accepts any
 * configuration value, and disables the endpoints before it looks at the
 * value: a request it would end up refusing must not get there. The length
 * of the request is checked by the standard handler, and the direction bit
 * means nothing in a request without data.
 */
static bool usb_is_bad_set_configuration(const uint8_t *req) {
    if (((req[0] & (USB_RTYPE_TYPE_MASK | USB_RTYPE_RECIPIENT_MASK)) != (USB_RTYPE_TYPE_STD | USB_RTYPE_RECIPIENT_DEVICE)) || (req[1] != USB_REQ_SET_CONFIGURATION)) {
        return false;
    }

    /* wValue 0 or 1, wIndex zero. */
    return (req[2] > 1U) || ((req[3] | req[4] | req[5]) != 0U);
}

static THD_WORKING_AREA(usb_ep0_wa, USB_XHAL_EP0_THREAD_STACK_SIZE);
static THD_FUNCTION(usb_ep0_thread, arg) {
    USBDriver *usbp = (USBDriver *)arg;

    chRegSetThreadName("usb_ep0");

    while (true) {
        const uint8_t *req;
        bool           handled;
        msg_t          msg;

        /* The driver must not see this thread while it is stopped or being
           started: the start sequence expects nobody waiting for a request. */
        chSysLock();
        while (!gate_open) {
            chThdSuspendS(&gate_waiter);
        }
        chSysUnlock();

        msg = usbEp0WaitSetup(usbp);
        if (msg != MSG_OK) {
            /* Cancelled by a bus reset or a suspend: wait again. Stopped: the
               gate is closed by now. A driver that has failed refuses at once
               until it is restarted: the thread sleeps, it would starve the
               main one. */
            if (gate_open && !usb_driver_is_serving(usbp)) {
                chThdSleepMilliseconds(10);
            }
            continue;
        }
        req = usbEp0GetRequestX(usbp);

        if (usb_is_bad_set_configuration(req)) {
            usbEp0Stall(usbp);
            continue;
        }

        /* QMK first, as in the classic HAL. */
        transfer.pending = false;
        if ((usbcfg->requests_hook_cb != NULL) && usbcfg->requests_hook_cb(usbp)) {
            if (!transfer.pending) {
                /* Claimed without an answer: nothing in QMK does this. The
                   request is refused, the host would wait for it otherwise. */
                usbEp0Stall(usbp);
                continue;
            }
            if ((req[0] & USB_RTYPE_DIR_MASK) == USB_RTYPE_DIR_DEV2HOST) {
                msg = usbEp0Reply(usbp, transfer.buf, transfer.n);
            } else if ((req[6] | req[7]) != 0U) {
                msg = usbEp0Receive(usbp, transfer.buf, transfer.n);
            } else {
                msg = usbEp0Acknowledge(usbp);
            }
            if ((msg == MSG_OK) && (transfer.endcb != NULL)) {
                transfer.endcb(usbp);
            }
            continue;
        }

        handled = false;
        msg     = usbEp0HandleStandardRequest(usbp, &handled);
        if ((msg == MSG_OK) && !handled) {
            usbEp0Stall(usbp);
        }
    }
}

/* ---------------------------------------------------------
 *                      Driver life cycle
 * ---------------------------------------------------------
 * Start, stop and connect are for one thread, as QMK calls them: they are
 * not protected against each other.
 */

const USBConfig *usb_xhal_get_config(void) {
    return usbcfg;
}

msg_t usb_xhal_start(USBDriver *usbp, const USBConfig *config) {
    driver_state_t state = usbGetDriverStateX(usbp);
    msg_t          msg;

    if (state != HAL_DRV_STATE_STOP) {
        if ((state == HAL_DRV_STATE_UNINIT) || (state == HAL_DRV_STATE_STARTING) || (state == HAL_DRV_STATE_STOPPING)) {
            return HAL_RET_INV_STATE;
        }
        /* A failed driver has to be stopped first. */
        if (state == USB_ERROR) {
            return HAL_RET_HW_FAILURE;
        }
        /* The classic HAL allows the call on a driver that is started and
           not in use by a host, where it replaces the callbacks. */
        if (state != HAL_DRV_STATE_READY) {
            return HAL_RET_INV_STATE;
        }
        usbcfg = config;
        return HAL_RET_SUCCESS;
    }

    usbcfg = config;
    if (!initialized) {
        usbBinderObjectInit(&binder, &binder_vmt);
    }

    /* The driver is started detached from the bus, the binder is attached
       before connecting. Stopping the driver detaches the binder. */
    msg = drvStart(usbp, NULL);
    if (msg != HAL_RET_SUCCESS) {
        return msg;
    }
    msg = usbBind(usbp, &binder);
    if (msg != HAL_RET_SUCCESS) {
        chSysHalt("usb bind");
    }

    if (!initialized) {
        chThdCreateStatic(usb_ep0_wa, sizeof(usb_ep0_wa), USB_XHAL_EP0_THREAD_PRIORITY, usb_ep0_thread, usbp);
        initialized = true;
    }

    chSysLock();
    gate_open = true;
    chThdResumeS(&gate_waiter, MSG_OK);
    chSysUnlock();

    return HAL_RET_SUCCESS;
}

void usb_xhal_connect_bus(USBDriver *usbp) {
    if (usb_driver_is_serving(usbp)) {
        (usbConnectBus)(usbp);
    }
}

void usb_xhal_stop(USBDriver *usbp) {
    /* Closed first: the stop wakes the thread, which then waits at the gate. */
    chSysLock();
    gate_open = false;
    chSysUnlock();

    if (usbGetDriverStateX(usbp) != HAL_DRV_STATE_STOP) {
        drvStop(usbp);
    }
}
