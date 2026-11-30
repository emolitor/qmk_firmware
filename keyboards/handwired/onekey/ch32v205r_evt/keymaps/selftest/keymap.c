// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Exercises the USB interfaces without a key press: a console line every
 * 100 ms with the lock LEDs state received from the host, one every second
 * with the bus resets, configurations and suspends counted since start-up,
 * VIA answering on the raw HID interface, every optional interface of the
 * default configuration enabled.
 *
 * Raw HID commands, first byte:
 * 0xF0 n   taps F24 n times, one tap every 20 ms: the keyboard interface is
 *          tested from the host without anybody at the key.
 * 0xF1     does what QK_REBOOT does.
 * 0xF2     stops and starts the USB driver without a reset of the MCU.
 * 0xF3 s   for s seconds sends one keyboard report in every pass of the main
 *          loop, through the function the keyboard uses. The reports only
 *          differ in their reserved byte: the host receives them all and
 *          sees no key.
 * 0xF4 s   the same on the raw HID endpoint, which the host can read: the
 *          reports carry a sequence number and the time they were queued.
 * 0xF5     answers with the counters of the last 0xF3 or 0xF4, see
 *          storm_stats_t.
 * 0xF6     answers with the duration of the main loop passes and with what
 *          the host needs to read the counters, see info_t.
 * 0xF7 t o answers with a piece of the descriptor of type t that the device
 *          gives at the speed of the link, from offset o (two bytes): total
 *          size (two bytes), number of bytes that follow, bytes.
 */
#include QMK_KEYBOARD_H
#include "print.h"
#include "raw_hid.h"
#include "usb_main.h"
#include "usb_device_state.h"
#include "usb_endpoints.h"
#include "usb_high_speed.h"
#include "usb_descriptor.h"

#define SELFTEST_CMD_TAP 0xF0
#define SELFTEST_CMD_REBOOT 0xF1
#define SELFTEST_CMD_RESTART_USB 0xF2
#define SELFTEST_CMD_STORM_KEYBOARD 0xF3
#define SELFTEST_CMD_STORM_RAW 0xF4
#define SELFTEST_CMD_STORM_STATS 0xF5
#define SELFTEST_CMD_INFO 0xF6
#define SELFTEST_CMD_DESCRIPTOR 0xF7

#define SELFTEST_STORM_MARK 0xA5

/* Polling interval of the keyboard endpoint at full speed: the default of
   usb_descriptor.c on ChibiOS, which keeps it to itself. */
#if !defined(USB_POLLING_INTERVAL_MS)
#    define USB_POLLING_INTERVAL_MS 1
#endif

const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    LAYOUT_ortho_1x1(KC_A)
};

/*
 * The answers to 0xF5 and 0xF6 after the command byte, little endian. Times
 * are in periods of the realtime counter.
 *
 * What the storm measures. The queue of the endpoint holds four reports. Once
 * it is full a report is accepted when the host has taken one, so the number
 * of reports accepted in a time is the number the host has taken, which is
 * what the rate is computed from. The time of each acceptance is taken in the
 * main loop, after the completion interrupt: it follows the host's poll by a
 * variable delay, and two completions can be noticed together. "late" and
 * "missed" are therefore estimates of the intervals the host got nothing in,
 * good on average and not interval by interval.
 */
typedef struct {
    uint32_t sent;       /* Reports accepted by the endpoint queue. */
    uint32_t duration;   /* From report number STORM_SKIP to the last one. */
    uint32_t late;       /* Reports accepted 1.5 polling intervals or more after the previous one. */
    uint32_t missed;     /* Polling intervals that went by without a report, estimated. */
    uint32_t longest;    /* Longest time between two reports. */
    uint16_t naks;       /* Times the driver found that the host had asked for a packet that was
                            not ready, after report number STORM_SKIP. */
    uint16_t naks_start; /* The same before that: the endpoint was idle, there is at least one. */
    uint16_t failed;     /* Reports refused: the device was not active. */
    uint16_t timeouts;   /* Times the queue was seen to have given up on the host and been emptied.
                            The flag is sampled around each report: not every time is seen. */
} storm_stats_t;

/* The queue of the endpoint takes its first reports at once: the host has
   nothing to do with those, the measurement starts when the queue is full. */
#define STORM_SKIP 8

typedef struct {
    uint32_t clock;        /* Periods of the realtime counter in a second. */
    /* Main loop passes outside of a storm, over the last window of about a second. */
    uint32_t loop_count;
    uint32_t loop_shortest;
    uint32_t loop_longest;
    uint32_t loop_window;  /* Duration of that window. */
    uint32_t storm_period; /* Polling interval of the endpoint of the last storm. */
    uint8_t  high_speed;
    uint8_t  nak_statistics;
} info_t;

_Static_assert(sizeof(storm_stats_t) + 1 <= RAW_EPSIZE, "the statistics do not fit a raw HID report");
_Static_assert(sizeof(info_t) + 1 <= RAW_EPSIZE, "the information does not fit a raw HID report");

extern usb_endpoint_in_t usb_endpoints_in[USB_ENDPOINT_IN_COUNT];

static storm_stats_t stats;
static info_t        info;

static uint8_t  taps_pending;
static uint8_t  action_pending;
static uint32_t action_requested;

static uint8_t  storm;
static uint8_t  storm_epnum;
static uint32_t storm_requested;
static uint32_t storm_length;
static uint32_t storm_sequence;
static uint32_t storm_naks;
static rtcnt_t  storm_first;
static rtcnt_t  storm_last;

static uint16_t bus_resets;
static uint16_t configurations;
static uint16_t suspends;

#if defined(USB_HIGH_SPEED_ENABLE)
/* As the default, with the raw HID IN endpoint polled like the keyboard so
   that the storm can be read by the host. */
uint32_t usb_high_speed_polling_interval_us(uint8_t address, uint8_t full_speed_interval) {
    uint8_t epnum = address & 0x0FU;

    if (((address & 0x80U) != 0U) && ((epnum == KEYBOARD_IN_EPNUM) || (epnum == MOUSE_IN_EPNUM) || (epnum == SHARED_IN_EPNUM) || (epnum == RAW_IN_EPNUM))) {
        return USB_HIGH_SPEED_POLLING_INTERVAL_US;
    }
    return (uint32_t)full_speed_interval * 1000U;
}
#endif

static bool link_is_high_speed(void) {
#if defined(USB_HIGH_SPEED_ENABLE)
    return usb_is_high_speed(&USB_DRIVER);
#else
    return false;
#endif
}

/* Late IN packets counted by the USB driver for an endpoint. */
static uint32_t driver_naks(uint8_t epnum) {
#if defined(CH32_USB_USBHS_NAK_STATISTICS) && (CH32_USB_USBHS_NAK_STATISTICS == TRUE)
    return USB_DRIVER.in_naks[epnum];
#else
    (void)epnum;
    return 0;
#endif
}

/* Polling interval of an IN endpoint as the host has been told, in periods
   of the realtime counter. */
static uint32_t polling_period(uint8_t epnum, uint8_t full_speed_interval) {
    uint32_t interval_us = (uint32_t)full_speed_interval * 1000U;

#if defined(USB_HIGH_SPEED_ENABLE)
    if (link_is_high_speed()) {
        uint32_t microframes = usb_high_speed_polling_interval_us(0x80U | epnum, full_speed_interval) / 125U;

        /* Rounded down to a power of two, as the descriptor is. */
        interval_us = 125U;
        while (microframes > 1U) {
            microframes >>= 1;
            interval_us <<= 1;
        }
    }
#endif

    return (uint32_t)(((uint64_t)CPU_CLOCK * interval_us) / 1000000U);
}

void notify_usb_device_state_change_user(struct usb_device_state usb_device_state) {
    static usb_configure_state_t last = USB_DEVICE_STATE_NO_INIT;

    if (usb_device_state.configure_state != last) {
        last = usb_device_state.configure_state;
        switch (last) {
            case USB_DEVICE_STATE_INIT:
                bus_resets++;
                break;
            case USB_DEVICE_STATE_CONFIGURED:
                configurations++;
                break;
            case USB_DEVICE_STATE_SUSPEND:
                suspends++;
                break;
            default:
                break;
        }
    }
}

/* The descriptor of a type as the host gets it at the speed of the link, in
   storage of this file: the control endpoint may be using its own. */
static uint16_t descriptor_for_host(uint8_t dtype, const void **address) {
#if defined(USB_HIGH_SPEED_ENABLE)
    static uint8_t configuration[sizeof(USB_Descriptor_Configuration_t)];
    USBDescriptor  descriptor;

    if ((dtype == DTYPE_Configuration) || (dtype == DTYPE_Other)) {
        /* The other speed configuration is the one of the other speed. */
        *address = configuration;
        return (uint16_t)usb_high_speed_make_configuration(configuration, sizeof(configuration), dtype, link_is_high_speed() == (dtype == DTYPE_Configuration));
    }
    /* The qualifier is always written with the same content. */
    if (usb_high_speed_get_descriptor(&USB_DRIVER, dtype, 0, &descriptor)) {
        *address = descriptor.ud_string;
        return (uint16_t)descriptor.ud_size;
    }
#endif
    return get_usb_descriptor((uint16_t)dtype << 8, 0, 0xFFFF, address);
}

bool via_command_kb(uint8_t *data, uint8_t length) {
    switch (data[0]) {
        case SELFTEST_CMD_TAP:
            taps_pending = data[1];
            break;
        case SELFTEST_CMD_REBOOT:
        case SELFTEST_CMD_RESTART_USB:
            action_pending   = data[0];
            action_requested = timer_read32();
            break;
        case SELFTEST_CMD_STORM_KEYBOARD:
        case SELFTEST_CMD_STORM_RAW:
            /* The duration is counted in clock cycles in 32 bits. */
            if ((data[1] == 0U) || (data[1] > 25U)) {
                data[0] = 0U;
                break;
            }
            action_pending   = data[0];
            action_requested = timer_read32();
            storm_length     = (uint32_t)data[1] * 1000U;
            break;
        case SELFTEST_CMD_STORM_STATS:
            memcpy(&data[1], &stats, sizeof(stats));
            break;
        case SELFTEST_CMD_INFO:
            info.clock      = CPU_CLOCK;
            info.high_speed = link_is_high_speed();
#if defined(CH32_USB_USBHS_NAK_STATISTICS) && (CH32_USB_USBHS_NAK_STATISTICS == TRUE)
            info.nak_statistics = 1;
#endif
            memcpy(&data[1], &info, sizeof(info));
            break;
        case SELFTEST_CMD_DESCRIPTOR: {
            const void *address = NULL;
            uint16_t    offset  = (uint16_t)(data[2] | (data[3] << 8));
            uint16_t    size    = descriptor_for_host(data[1], &address);
            uint8_t     count   = 0;

            if (address == NULL) {
                size = 0;
            } else if (offset < size) {
                count = MIN(size - offset, length - 4);
                memcpy(&data[4], (const uint8_t *)address + offset, count);
            }
            data[1] = (uint8_t)size;
            data[2] = (uint8_t)(size >> 8);
            data[3] = count;
            break;
        }
        default:
            return false;
    }
    raw_hid_send(data, length);
    return true;
}

/* The keyboard storm sends the report as it is on an endpoint of its own. */
#if defined(KEYBOARD_SHARED_EP)
#    error "the self-test keymap needs the keyboard on its own endpoint"
#endif

/* One report of the storm, through the function QMK's own reports go. */
static void storm_send(void) {
    usb_endpoint_in_lut_t endpoint;
    bool                  timed_out;
    bool                  sent;
    rtcnt_t               now;

    if (storm == SELFTEST_CMD_STORM_KEYBOARD) {
        report_keyboard_t report = {.reserved = (uint8_t)storm_sequence};

        endpoint  = USB_ENDPOINT_IN_KEYBOARD;
        timed_out = usb_endpoints_in[endpoint].timed_out;
        sent      = send_report(endpoint, &report.mods, KEYBOARD_REPORT_SIZE);
        now       = chSysGetRealtimeCounterX();
    } else {
        uint8_t  report[RAW_EPSIZE] = {SELFTEST_STORM_MARK};
        uint32_t words[2]           = {storm_sequence, (uint32_t)storm_last};

        /* The report carries the time the previous one was accepted. */
        memcpy(&report[1], words, sizeof(words));
        endpoint  = USB_ENDPOINT_IN_RAW;
        timed_out = usb_endpoints_in[endpoint].timed_out;
        sent      = send_report(endpoint, report, sizeof(report));
        now       = chSysGetRealtimeCounterX();
    }

    if (sent) {
        if (stats.sent == STORM_SKIP) {
            storm_first      = now;
            stats.naks_start = (uint16_t)(driver_naks(storm_epnum) - storm_naks);
            storm_naks       = driver_naks(storm_epnum);
        } else if (stats.sent > STORM_SKIP) {
            uint32_t gap = (uint32_t)(now - storm_last);

            if (gap > stats.longest) {
                stats.longest = gap;
            }
            if (gap >= (info.storm_period + (info.storm_period / 2U))) {
                stats.late++;
                stats.missed += ((gap + (info.storm_period / 2U)) / info.storm_period) - 1U;
            }
        }
        storm_last = now;
        stats.sent++;
        storm_sequence++;
    } else {
        stats.failed++;
    }
    if (!timed_out && usb_endpoints_in[endpoint].timed_out) {
        stats.timeouts++;
    }
}

/* Duration of the main loop passes, a window of about a second at a time. */
static void loop_time(bool measured) {
    static bool     running;
    static rtcnt_t  last;
    static rtcnt_t  window;
    static uint32_t count;
    static uint32_t shortest;
    static uint32_t longest;
    rtcnt_t         now     = chSysGetRealtimeCounterX();
    uint32_t        elapsed = (uint32_t)(now - last);

    last = now;
    if (!measured || !running) {
        /* The first pass, and the passes of a storm, are not representative:
           a new window starts. */
        running  = measured;
        count    = 0;
        shortest = UINT32_MAX;
        longest  = 0;
        window   = now;
        return;
    }

    count++;
    if (elapsed < shortest) {
        shortest = elapsed;
    }
    if (elapsed > longest) {
        longest = elapsed;
    }
    if ((uint32_t)(now - window) >= CPU_CLOCK) {
        info.loop_count    = count;
        info.loop_shortest = shortest;
        info.loop_longest  = longest;
        info.loop_window   = (uint32_t)(now - window);
        count              = 0;
        shortest           = UINT32_MAX;
        longest            = 0;
        window             = now;
    }
}

void housekeeping_task_user(void) {
    static uint32_t last_tick;
    static uint32_t last_tap;
    static uint32_t last_stat;
    static uint32_t count;

    if (storm != 0) {
        loop_time(false);
        if (timer_elapsed32(storm_requested) < storm_length) {
            storm_send();
            return;
        }
        stats.duration = (uint32_t)(storm_last - storm_first);
        stats.naks     = (uint16_t)(driver_naks(storm_epnum) - storm_naks);
        storm          = 0;
    } else {
        loop_time(true);
    }

    if (timer_elapsed32(last_tick) >= 100) {
        last_tick = timer_read32();
        uprintf("tick %lu led %u\n", (unsigned long)count++, (unsigned)host_keyboard_leds());
    }

    if (timer_elapsed32(last_stat) >= 1000) {
        last_stat = timer_read32();
        uprintf("usb rst %u cfg %u sus %u hs %u\n", bus_resets, configurations, suspends, (unsigned)link_is_high_speed());
    }

    /* Later, the answer to the command has to leave first. */
    if ((action_pending != 0) && (timer_elapsed32(action_requested) >= 100)) {
        uint8_t action = action_pending;

        action_pending = 0;
        switch (action) {
            case SELFTEST_CMD_REBOOT:
                soft_reset_keyboard();
                break;
            case SELFTEST_CMD_RESTART_USB:
                restart_usb_driver(&USB_DRIVER);
                break;
            default:
                memset(&stats, 0, sizeof(stats));
                if (action == SELFTEST_CMD_STORM_KEYBOARD) {
                    storm_epnum       = KEYBOARD_IN_EPNUM;
                    info.storm_period = polling_period(storm_epnum, USB_POLLING_INTERVAL_MS);
                } else {
                    storm_epnum       = RAW_IN_EPNUM;
                    info.storm_period = polling_period(storm_epnum, 1);
                }
                storm_naks      = driver_naks(storm_epnum);
                storm_sequence  = 0;
                storm_last      = chSysGetRealtimeCounterX();
                storm_requested = timer_read32();
                storm           = action;
                break;
        }
    }

    if ((taps_pending > 0) && (timer_elapsed32(last_tap) >= 20)) {
        last_tap = timer_read32();
        taps_pending--;
        tap_code(KC_F24);
    }
}
