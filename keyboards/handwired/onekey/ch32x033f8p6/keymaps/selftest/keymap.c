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
 *
 * Suspend, resume and reset, see the end of this file:
 * 0xE0     answers with the bus events counted since start-up, see
 *          counters_t.
 * 0xE1 c   the boot record, see boot_record_t. c: 0 answers, 1 clears the
 *          counters kept in the backup registers, 3 v writes v (two bytes)
 *          into the keyboard's reset marker register.
 * 0xE2 s   once the device is suspended, presses the key s seconds later by
 *          pulling PC13 down, which wakes the host if it allows it; 0
 *          disarms.
 * 0xE3 m   F24: m 1 presses it and holds it, 2 presses it and releases it
 *          when the main loop finds the device suspended, 0 releases it;
 *          m 3 sends a consumer report with a reserved usage, then 0;
 *          m 4 releases it as a suspend of the bus loses the release: the
 *          IN endpoints are suspended, the key is released with the driver
 *          in the suspended state, then the wake-up event is given to QMK's
 *          event callback.
 * 0xE4 n   the event log from event number n (two bytes), see log_entry_t.
 * 0xE5 n   presses the key through the next n start-ups (20 at most), by
 *          pulling PC13 down from the matrix initialisation on: a count in
 *          a backup register that does not depend on the main loop.
 * 0xE6     does what QK_BOOT does.
 * 0xE7 c r the idle rate of the raw HID report: c 0 sets it to r, 1 calls
 *          the suspend and then the wake-up callbacks of the IN endpoints,
 *          as a suspend and a resume of the bus do; the answer carries the
 *          rate.
 * 0xE8 m s detaches from the bus and attaches again while the main loop
 *          sleeps: m 0 once the bus has been suspended, waiting s seconds
 *          at most, m 1 after a suspend event given to QMK's event callback.
 * 0xE9     answers with the Microsoft OS descriptor requests counted, see
 *          msos_log_t.
 * 0xEA c   the periodic console lines: c 1 on, 0 off. On by default, off in
 *          the SELFTEST_MSOS build.
 *
 * Settings storage, see the end of this file:
 * 0xD0     answers with the state of the two-bank store, see storage_info_t.
 * 0xD1     checks every page of the committed generation: pages that do not
 *          hold what they should (two bytes), then the store's fault.
 * 0xD2     does what QK_CLEAR_EEPROM does, through the function the key
 *          reaches.
 * 0xD3 s n f  the storm of 0xF4 for s seconds with n saves in it, one every
 *          50 ms; with f 1 the saves go on until one consolidates. Refused
 *          (first byte of the answer 0) if the saves, 31 more with f 1, do
 *          not fit in the storm. The timings are read with 0xD4, which also
 *          says what was left undone, the storm with 0xF5.
 * 0xD4 c n the save timings, see save_stats_t. c: 0 answers, 1 clears them,
 *          2 makes n saves first (64 at most): the answer leaves when they
 *          are done, about 0.2 s later for 64.
 * (0xD2 answers when the request is taken; a storm in progress delays it.)
 * 0xD5 c v a counter of four bytes in the settings, written with a checked
 *          call: c 0 reads it, 1 writes v. The answer: the status of the
 *          write (0 failed, 1 success, 2 consolidated; 0xFF nothing was
 *          written), the counter as the settings hold it now, the duration
 *          of the write. Only 1 and 2 mean that v is stored.
 */
#include QMK_KEYBOARD_H
/* The CH32X033 keyboard does not record the reset cause: no reset flags, no
   marker, never after a bootloader jump. */
static inline uint32_t ch32v205r_evt_reset_flags(void) {
    return 0U;
}
static inline uint16_t ch32v205r_evt_reset_marker(void) {
    return 0U;
}
static inline bool ch32v205r_evt_after_bootloader_jump(void) {
    return false;
}
#include "print.h"
#include "raw_hid.h"
#include "usb_main.h"
#include "usb_device_state.h"
#include "usb_endpoints.h"
#include "usb_high_speed.h"
#include "usb_descriptor.h"
#include "usb_driver.h"
#include "usb_report_handling.h"
#include "eeconfig.h"
#include "gpio.h"
#include "suspend.h"
#include "wait.h"
#include "process_quantum.h"
#include "wear_leveling.h"
#include "wear_leveling_banked.h"
#include "nvm_eeprom_eeconfig_internal.h"

#define SELFTEST_CMD_TAP 0xF0
#define SELFTEST_CMD_REBOOT 0xF1
#define SELFTEST_CMD_RESTART_USB 0xF2
#define SELFTEST_CMD_STORM_KEYBOARD 0xF3
#define SELFTEST_CMD_STORM_RAW 0xF4
#define SELFTEST_CMD_STORM_STATS 0xF5
#define SELFTEST_CMD_INFO 0xF6
#define SELFTEST_CMD_DESCRIPTOR 0xF7

#define SELFTEST_CMD_COUNTERS 0xE0
#define SELFTEST_CMD_BOOT_RECORD 0xE1
#define SELFTEST_CMD_REMOTE_WAKE 0xE2
#define SELFTEST_CMD_F24 0xE3
#define SELFTEST_CMD_LOG 0xE4
#define SELFTEST_CMD_BOOT_PRESS 0xE5
#define SELFTEST_CMD_BOOTLOADER 0xE6
#define SELFTEST_CMD_IDLE 0xE7
#define SELFTEST_CMD_DETACH 0xE8
#define SELFTEST_CMD_MSOS_LOG 0xE9
#define SELFTEST_CMD_CONSOLE 0xEA

#define SELFTEST_CMD_STORAGE_INFO 0xD0
#define SELFTEST_CMD_STORAGE_SCAN 0xD1
#define SELFTEST_CMD_STORAGE_CLEAR 0xD2
#define SELFTEST_CMD_STORAGE_STORM 0xD3
#define SELFTEST_CMD_STORAGE_SAVES 0xD4
#define SELFTEST_CMD_STORAGE_COUNTER 0xD5

#define SELFTEST_STORM_MARK 0xA5

/* The MS OS build leaves the console quiet: a device that keeps sending may
   not be found idle. */
#if defined(SELFTEST_MSOS)
#    define SELFTEST_CONSOLE_DEFAULT false
#else
#    define SELFTEST_CONSOLE_DEFAULT true
#endif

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

/* The commands 0xE0 to 0xEA, at the end of this file. */
static bool stage3_command(uint8_t *data, uint8_t length);
static void stage3_housekeeping(void);
static bool storage_command(uint8_t *data, uint8_t length);
static void storage_storm_task(void);
static void storage_clear_key(void);
static bool console_on = SELFTEST_CONSOLE_DEFAULT;

bool via_command_kb(uint8_t *data, uint8_t length);

#if !defined(VIA_ENABLE)
/* What VIA does with the commands of via_command_kb(): a command it does
   not take is answered as unhandled. */
void raw_hid_receive(uint8_t *data, uint8_t length) {
    if (via_command_kb(data, length)) {
        return;
    }
    data[0] = 0xFFU;
    raw_hid_send(data, length);
}
#endif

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
            if (!stage3_command(data, length)) {
                return false;
            }
            break;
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

    stage3_housekeeping();

    if (storm != 0) {
        loop_time(false);
        if (timer_elapsed32(storm_requested) < storm_length) {
            storage_storm_task();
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
        if (console_on) {
            uprintf("tick %lu led %u\n", (unsigned long)count, (unsigned)host_keyboard_leds());
        }
        count++;
    }

    if (console_on && (timer_elapsed32(last_stat) >= 1000)) {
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
            case SELFTEST_CMD_BOOTLOADER:
                reset_keyboard();
                break;
            case SELFTEST_CMD_RESTART_USB:
                restart_usb_driver(&USB_DRIVER);
                break;
            case SELFTEST_CMD_STORAGE_CLEAR:
                storage_clear_key();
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

/* ---------------------------------------------------------
 *              Suspend, resume and reset
 * ---------------------------------------------------------
 * The bus events are counted where the XHAL binder of usb_xhal.c sees them:
 * its default methods and usbWakeupHost() are wrapped at link time, see
 * rules.mk. The wrappers run with the system lock held, from the USB
 * interrupt or the endpoint zero thread, except the one of usbWakeupHost(),
 * which runs in the main loop.
 */

/* The CH32X033 has no backup registers: eleven words of RAM that start-up
   does not clear stand in for them. They keep their contents across a system
   reset, a power cut loses them, which the signature tells. */
static volatile uint32_t st_bkp_datar[11] __attribute__((section(".noinit")));
#define ST_BKP_DATAR(n) (st_bkp_datar[(n)])

/* The backup registers used here. Register 1 is the reset marker of the
   keyboard. */
enum {
    BKP_MARKER      = 1,
    BKP_BOOTS       = 2,
    BKP_BOOTMAGIC   = 3,
    BKP_FORMATS     = 4,
    BKP_INITS       = 5,
    BKP_ERASES      = 6,
    BKP_PRESS_LEFT  = 7,
    BKP_PRESS_BOOTS = 8,
    BKP_SIGNATURE   = 10,
};

#define BKP_SIGNATURE_VALUE 0x5AA5U
#define BOOT_PRESS_MAX 20U

/* Reserved in the consumer page. */
#define SELFTEST_CONSUMER_USAGE 0x00EEU

/* Answer to 0xE0 after the command byte, little endian. */
typedef struct __attribute__((packed)) {
    uint16_t bus_resets;      /* Binder events: bus resets, */
    uint16_t bus_suspends;    /* suspends, */
    uint16_t bus_wakeups;     /* resumes, */
    uint16_t configurations;  /* configurations */
    uint16_t unconfigurations;/* and unconfigurations. */
    uint16_t wakeup_host;     /* usbWakeupHost() calls. */
    uint16_t app_wakes;       /* suspend_wakeup_init_user() calls. */
    uint16_t suspend_resets;  /* Bus resets of a suspended bus. */
    uint16_t power_downs;     /* Times the main loop entered its suspended loop. */
    uint16_t wake_presses;    /* Presses of 0xE2. */
    uint32_t uptime;          /* Milliseconds. */
    uint8_t  driver_state;    /* State of the USB driver. */
    uint8_t  status;          /* Device status: bit 1, remote wake-up enabled by the host, */
    uint8_t  status_suspend;  /* the same at the last suspend. */
    uint8_t  last_suspend;    /* QMK's last_suspend_state. */
    uint8_t  high_speed;
    uint8_t  flags;           /* See COUNTER_FLAG_*. */
} counters_t;

#define COUNTER_FLAG_CONSOLE 0x01U
#define COUNTER_FLAG_MSOS 0x02U
#define COUNTER_FLAG_F24 0x04U
#define COUNTER_FLAG_PC13 0x08U
#define COUNTER_FLAG_WAKE_ARMED 0x10U
#define COUNTER_FLAG_TRANSIENT 0x20U /* Settings in RAM: initialised at every start-up. */
#define COUNTER_FLAG_UNSAFE_ORDER 0x40U /* The SELFTEST_UNSAFE_ORDER build: a power cut can lose the settings. */

/* Answer to 0xE1 after the command byte. The counts are kept in the backup
   registers: they survive a system reset, and a power cut only if VBAT
   stays. */
typedef struct {
    uint32_t reset_flags;   /* RCC_RSTSCKR at start-up, before the keyboard cleared it. */
    uint16_t marker;        /* The keyboard's reset marker register at start-up. */
    uint16_t boots;         /* Start-ups. */
    uint16_t bootmagic;     /* bootmagic_reset_eeprom() calls. */
    uint16_t formats;       /* eeprom_driver_format() calls. */
    uint16_t inits;         /* eeconfig_init_user() calls: settings initialised. */
    uint16_t erases;        /* Erases of the settings storage, counted by its backend: 0 without one. */
    uint16_t press_left;    /* Start-ups still to be pressed through, see 0xE5. */
    uint16_t press_boots;   /* Start-ups that were pressed through. */
    uint8_t  flags_cleared; /* The keyboard clears the reset flags at start-up: always 1. */
    uint8_t  bkp_kept;      /* The backup registers held what an earlier start-up wrote. */
    uint8_t  bkp_ok;        /* The backup registers keep what is written. */
    uint8_t  marker_honoured; /* The keyboard acted on the reset marker. */
} boot_record_t;

/* One entry of the event log, see LOG_*. */
typedef struct __attribute__((packed)) {
    uint32_t time; /* Milliseconds. */
    uint8_t  type;
    uint8_t  arg;
} log_entry_t;

enum {
    LOG_BUS_RESET = 1,
    LOG_BUS_SUSPEND,   /* arg: device status. */
    LOG_BUS_WAKEUP,
    LOG_CONFIGURE,
    LOG_UNCONFIGURE,
    LOG_WAKEUP_HOST,   /* arg: driver state. */
    LOG_APP_WAKE,
    LOG_POWER_DOWN,
    LOG_PC13_PRESS,
    LOG_PC13_RELEASE,
    LOG_F24_DOWN,
    LOG_F24_UP,
    LOG_MSOS,          /* arg: 0 string, 1 compatible IDs, 2 properties, 3 other. */
    LOG_DETACH,
    LOG_ATTACH,
    LOG_INJECTED,      /* arg: 0 IN endpoint callbacks, 1 suspend event, 2 wake-up event. */
    LOG_BOOTMAGIC,
    LOG_INIT,
};

#define LOG_SIZE 64U
#define LOG_PER_ANSWER 4U

/* Answer to 0xE9 after the command byte. */
typedef struct {
    uint16_t string;          /* GET_DESCRIPTOR string 0xEE. */
    uint16_t compat;          /* Vendor request, device, wIndex 4. */
    uint16_t properties;      /* Vendor request, interface, wIndex 5. */
    uint16_t other;           /* Other requests with the vendor code. */
    uint16_t interfaces;      /* Bit n: the properties of interface n were asked for. */
    uint16_t last_value;      /* wValue of the last properties request. */
    uint16_t last_length;     /* wLength of the last properties request. */
    uint16_t compat_length;   /* wLength of the last compatible IDs request. */
    uint8_t  built;           /* 1 in the SELFTEST_MSOS build. */
} msos_log_t;

_Static_assert(sizeof(counters_t) + 1 <= RAW_EPSIZE, "the counters do not fit a raw HID report");
_Static_assert(sizeof(boot_record_t) + 1 <= RAW_EPSIZE, "the boot record does not fit a raw HID report");
_Static_assert((LOG_PER_ANSWER * sizeof(log_entry_t)) + 4 <= RAW_EPSIZE, "the log entries do not fit a raw HID report");
_Static_assert(sizeof(msos_log_t) + 1 <= RAW_EPSIZE, "the MS OS log does not fit a raw HID report");

extern bool last_suspend_state;

static counters_t    counters;
static boot_record_t boot;
static msos_log_t    msos;
static log_entry_t   log_ring[LOG_SIZE];
static uint16_t      log_count;

static bool     bus_suspended;  /* Since the last binder suspend, until a resume or a reset. */
static bool     in_power_down;  /* The main loop is in its suspended loop. */
static uint32_t power_down_start;
static uint32_t wake_delay;     /* 0xE2, milliseconds; armed while not zero. */
static bool     pc13_pressed;
static uint32_t pc13_press_time;
static bool     boot_pressed;
static uint8_t  f24_mode;       /* 0xE3. */
static bool     f24_down;
static uint8_t  detach_mode;    /* 0xE8, plus one; 0 when none is pending. */
static uint8_t  detach_seconds;

/* Callers hold the system lock. */
static void log_event_s(uint8_t type, uint8_t arg) {
    log_entry_t *entry = &log_ring[log_count % LOG_SIZE];

    entry->time = TIME_I2MS(chVTGetSystemTimeX());
    entry->type = type;
    entry->arg  = arg;
    log_count++;
}

static void log_event(uint8_t type, uint8_t arg) {
    chSysLock();
    log_event_s(type, arg);
    chSysUnlock();
}

/* -------- Binder and wake-up counters, wrapped at link time -------- */

void __real___usbbnd_reset_impl(void *ip);
void __real___usbbnd_suspend_impl(void *ip);
void __real___usbbnd_wakeup_impl(void *ip);
void __real___usbbnd_configure_impl(void *ip);
void __real___usbbnd_unconfigure_impl(void *ip);
void __real_usbWakeupHost(void *ip);
void __wrap___usbbnd_reset_impl(void *ip);
void __wrap___usbbnd_suspend_impl(void *ip);
void __wrap___usbbnd_wakeup_impl(void *ip);
void __wrap___usbbnd_configure_impl(void *ip);
void __wrap___usbbnd_unconfigure_impl(void *ip);
void __wrap_usbWakeupHost(void *ip);

void __wrap___usbbnd_reset_impl(void *ip) {
    counters.bus_resets++;
    if (bus_suspended) {
        counters.suspend_resets++;
        bus_suspended = false;
    }
    log_event_s(LOG_BUS_RESET, 0);
    __real___usbbnd_reset_impl(ip);
}

void __wrap___usbbnd_suspend_impl(void *ip) {
    counters.bus_suspends++;
    counters.status_suspend = (uint8_t)USB_DRIVER.status;
    bus_suspended           = true;
    log_event_s(LOG_BUS_SUSPEND, (uint8_t)USB_DRIVER.status);
    __real___usbbnd_suspend_impl(ip);
}

void __wrap___usbbnd_wakeup_impl(void *ip) {
    counters.bus_wakeups++;
    bus_suspended = false;
    log_event_s(LOG_BUS_WAKEUP, 0);
    __real___usbbnd_wakeup_impl(ip);
}

void __wrap___usbbnd_configure_impl(void *ip) {
    counters.configurations++;
    log_event_s(LOG_CONFIGURE, 0);
    __real___usbbnd_configure_impl(ip);
}

void __wrap___usbbnd_unconfigure_impl(void *ip) {
    counters.unconfigurations++;
    log_event_s(LOG_UNCONFIGURE, 0);
    __real___usbbnd_unconfigure_impl(ip);
}

void __wrap_usbWakeupHost(void *ip) {
    counters.wakeup_host++;
    log_event(LOG_WAKEUP_HOST, (uint8_t)usbGetDriverStateX(&USB_DRIVER));
    __real_usbWakeupHost(ip);
}

/* -------- Backup registers -------- */

static void bkp_access(void) {}

static uint16_t bkp_read(uint8_t n) {
    bkp_access();
    return (uint16_t)ST_BKP_DATAR(n);
}

static void bkp_write(uint8_t n, uint16_t value) {
    bkp_access();
    ST_BKP_DATAR(n) = value;
}

static void bkp_increment(uint8_t n) {
    uint16_t value = bkp_read(n);

    if (value != UINT16_MAX) {
        bkp_write(n, value + 1U);
    }
}

/* -------- The key, pressed electrically -------- */

/* The matrix reads PA4 with its pull-up: switching the pull to down reads
   as the key pressed, without driving the pin. (The names say PC13, the
   key of the CH32V205 board this keymap comes from.) */
static void pc13_press(void) {
    gpio_write_pin_low(A4);
    pc13_pressed    = true;
    pc13_press_time = timer_read32();
    log_event(LOG_PC13_PRESS, 0);
}

static void pc13_release(void) {
    gpio_write_pin_high(A4);
    pc13_pressed = false;
    log_event(LOG_PC13_RELEASE, 0);
}

/* -------- Microsoft OS 1.0 descriptors, SELFTEST_MSOS build -------- */

#if defined(SELFTEST_MSOS)
#    define MSOS_VENDOR_CODE 0x20U
#    define MSOS_PROPERTY_NAME_LENGTH 48U /* "SelectiveSuspendEnabled" and its terminator in UTF-16. */
#    define MSOS_PROPERTY_SIZE (14U + MSOS_PROPERTY_NAME_LENGTH + 1U)
#    define MSOS_PROPERTIES_SIZE (10U + MSOS_PROPERTY_SIZE)
#    define MSOS_COMPAT_SIZE (16U + (24U * TOTAL_INTERFACES))

/* "MSFT100", the vendor code of the requests that follow. */
static const uint8_t msos_string[18] = {18, 0x03, 'M', 0, 'S', 0, 'F', 0, 'T', 0, '1', 0, '0', 0, '0', 0, MSOS_VENDOR_CODE, 0};

static uint8_t msos_compat[MSOS_COMPAT_SIZE];
static uint8_t msos_properties[MSOS_PROPERTIES_SIZE];

static void put16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    put16(p, (uint16_t)v);
    put16(p + 2, (uint16_t)(v >> 16));
}

/* Extended compatible IDs: a function section per interface, every ID zero
   so that Windows keeps its class drivers. Extended properties, the same for
   every interface: SelectiveSuspendEnabled, REG_BINARY, one byte 1, as the
   HID installation of input.inf writes it with 0. */
static void msos_build(void) {
    static const char name[] = "SelectiveSuspendEnabled";
    uint8_t          *p;

    put32(&msos_compat[0], MSOS_COMPAT_SIZE);
    put16(&msos_compat[4], 0x0100U);
    put16(&msos_compat[6], 4U);
    msos_compat[8] = TOTAL_INTERFACES;
    for (uint8_t i = 0; i < TOTAL_INTERFACES; i++) {
        msos_compat[16U + (24U * i)] = i;
        msos_compat[17U + (24U * i)] = 1U;
    }

    put32(&msos_properties[0], MSOS_PROPERTIES_SIZE);
    put16(&msos_properties[4], 0x0100U);
    put16(&msos_properties[6], 5U);
    put16(&msos_properties[8], 1U);
    p = &msos_properties[10];
    put32(&p[0], MSOS_PROPERTY_SIZE);
    put32(&p[4], 3U);
    put16(&p[8], MSOS_PROPERTY_NAME_LENGTH);
    for (uint8_t i = 0; i < sizeof(name); i++) {
        p[10U + (2U * i)] = (uint8_t)name[i];
        p[11U + (2U * i)] = 0U;
    }
    put32(&p[10U + MSOS_PROPERTY_NAME_LENGTH], 1U);
    p[14U + MSOS_PROPERTY_NAME_LENGTH] = 1U;
}

/* Called from the endpoint zero thread, before the standard requests. */
static bool msos_requests_cb(USBDriver *usbp) {
    const uint8_t *setup  = usb_setup_packet(usbp);
    uint16_t       value  = (uint16_t)(setup[2] | (setup[3] << 8));
    uint16_t       index  = (uint16_t)(setup[4] | (setup[5] << 8));
    uint16_t       length = (uint16_t)(setup[6] | (setup[7] << 8));

    if ((setup[0] == 0x80U) && (setup[1] == USB_REQ_GET_DESCRIPTOR) && (value == 0x03EEU)) {
        msos.string++;
        log_event(LOG_MSOS, 0);
        usbSetupTransfer(usbp, msos_string, MIN(sizeof(msos_string), length), NULL);
        return true;
    }
    if (setup[1] != MSOS_VENDOR_CODE) {
        return false;
    }
    if ((setup[0] == 0xC0U) && (index == 4U)) {
        msos.compat++;
        msos.compat_length = length;
        log_event(LOG_MSOS, 1);
        usbSetupTransfer(usbp, msos_compat, MIN(sizeof(msos_compat), length), NULL);
        return true;
    }
    if ((setup[0] == 0xC1U) && (index == 5U) && ((uint8_t)value < TOTAL_INTERFACES)) {
        msos.properties++;
        msos.interfaces |= (uint16_t)(1U << (uint8_t)value);
        msos.last_value  = value;
        msos.last_length = length;
        log_event(LOG_MSOS, 2);
        usbSetupTransfer(usbp, msos_properties, MIN(sizeof(msos_properties), length), NULL);
        return true;
    }
    msos.other++;
    log_event(LOG_MSOS, 3);
    return false;
}
#endif

#if defined(VIRTSER_ENABLE)
#    include "virtser.h"

/* Built with VIRTSER_ENABLE = yes: every byte received on the virtual serial
   port is answered with its two hexadecimal digits, as the virtser keymap
   does, for tests/qmk_virtser_test.ps1. */
void virtser_recv(const uint8_t ch) {
    static const char digits[] = "0123456789ABCDEF";

    virtser_send(digits[ch >> 4]);
    virtser_send(digits[ch & 0x0FU]);
}
#endif

/* -------- Start-up -------- */

/* Runs from keyboard_pre_init_kb(), once the keyboard has taken the reset
   flags and the marker. */
void keyboard_pre_init_user(void) {
    boot.reset_flags     = ch32v205r_evt_reset_flags();
    boot.marker          = ch32v205r_evt_reset_marker();
    boot.marker_honoured = ch32v205r_evt_after_bootloader_jump();
    boot.flags_cleared   = 1;
    boot.bkp_kept        = bkp_read(BKP_SIGNATURE) == BKP_SIGNATURE_VALUE;
    if (!boot.bkp_kept) {
        /* RAM after a power-on holds anything: start from zeros, as backup
           registers do. */
        for (uint8_t n = 0U; n < (uint8_t)(sizeof(st_bkp_datar) / sizeof(st_bkp_datar[0])); n++) {
            st_bkp_datar[n] = 0U;
        }
    }
    bkp_write(BKP_SIGNATURE, BKP_SIGNATURE_VALUE);
    boot.bkp_ok = bkp_read(BKP_SIGNATURE) == BKP_SIGNATURE_VALUE;
    bkp_increment(BKP_BOOTS);

#if defined(SELFTEST_MSOS)
    msos.built = 1;
    msos_build();
    usb_endpoints_in[USB_ENDPOINT_IN_RAW].usb_requests_cb = msos_requests_cb;
#endif
}

/* After the matrix has set its pins up, before bootmagic reads them. */
void matrix_init_user(void) {
    uint16_t left = bkp_read(BKP_PRESS_LEFT);

    if (left != 0U) {
        bkp_write(BKP_PRESS_LEFT, left - 1U);
        bkp_increment(BKP_PRESS_BOOTS);
        boot_pressed = true;
        pc13_press();
    }
}

void keyboard_post_init_user(void) {
    if (boot_pressed) {
        pc13_release();
    }
}

void bootmagic_reset_eeprom(void) {
    bkp_increment(BKP_BOOTMAGIC);
    log_event(LOG_BOOTMAGIC, 0);
    eeconfig_disable();
}

void eeconfig_init_user(void) {
    bkp_increment(BKP_INITS);
    log_event(LOG_INIT, 0);
}

void __real_eeprom_driver_format(bool erase);
void __wrap_eeprom_driver_format(bool erase);

void __wrap_eeprom_driver_format(bool erase) {
    bkp_increment(BKP_FORMATS);
    __real_eeprom_driver_format(erase);
}

/* -------- Suspend and wake-up -------- */

void suspend_power_down_user(void) {
    if (!in_power_down) {
        in_power_down    = true;
        power_down_start = timer_read32();
        counters.power_downs++;
        log_event(LOG_POWER_DOWN, 0);
        if (f24_mode == 2U) {
            /* The release is queued while the device is suspended. */
            f24_mode = 0;
            f24_down = false;
            unregister_code(KC_F24);
            log_event(LOG_F24_UP, 1);
        }
    }
    if ((wake_delay != 0U) && !pc13_pressed && (timer_elapsed32(power_down_start) >= wake_delay)) {
        wake_delay = 0;
        counters.wake_presses++;
        pc13_press();
    }
}

void suspend_wakeup_init_user(void) {
    counters.app_wakes++;
    log_event(LOG_APP_WAKE, 0);
    if (pc13_pressed && !boot_pressed) {
        pc13_release();
    }
}

/* -------- Commands -------- */

/* The IN endpoints as a suspend of the bus leaves them, once their last
   report has gone. The OUT ones are left alone: their transfers cannot be
   cancelled from here. */
static void inject_in_suspend(void) {
    for (int i = 0; i < USB_ENDPOINT_IN_COUNT; i++) {
        for (uint8_t t = 0; (t < 100U) && !usb_endpoint_in_is_inactive(&usb_endpoints_in[i]); t++) {
            wait_ms(1);
        }
    }
    chSysLock();
    for (int i = 0; i < USB_ENDPOINT_IN_COUNT; i++) {
        usb_endpoint_in_suspend_cb(&usb_endpoints_in[i]);
    }
    log_event_s(LOG_INJECTED, 0);
    chSysUnlock();
}

/* And as a resume leaves them. */
static void inject_in_suspend_and_wakeup(void) {
    inject_in_suspend();
    chSysLock();
    for (int i = 0; i < USB_ENDPOINT_IN_COUNT; i++) {
        usb_endpoint_in_wakeup_cb(&usb_endpoints_in[i]);
    }
    chSysUnlock();
}

/* The main loop sleeps from the detach to the next configuration: the bus
   events of the reconnection are queued before it takes the suspend. */
static void detach_and_attach(uint8_t mode, uint8_t seconds) {
    uint16_t configurations = counters.configurations;
    uint32_t start          = timer_read32();

    if (mode == 0U) {
        uint16_t suspends = counters.bus_suspends;

        while ((counters.bus_suspends == suspends) && (timer_elapsed32(start) < ((uint32_t)seconds * 1000U))) {
            chThdSleepMilliseconds(1);
        }
        if (counters.bus_suspends == suspends) {
            return;
        }
    }

    usbDisconnectBus(&USB_DRIVER);
    log_event(LOG_DETACH, mode);
    chThdSleepMilliseconds(50);
    if (mode == 1U) {
        /* What the USB interrupt does on a suspend of the bus; no transfer
           can complete while detached, and the reset that follows the
           attach cancels the ones that are armed. */
        chSysLock();
        usb_xhal_get_config()->event_cb(&USB_DRIVER, USB_EVENT_SUSPEND);
        log_event_s(LOG_INJECTED, 1);
        chSysUnlock();
    }
    chThdSleepMilliseconds(150);
    usbConnectBus(&USB_DRIVER);
    log_event(LOG_ATTACH, mode);

    start = timer_read32();
    while ((counters.configurations == configurations) && (timer_elapsed32(start) < 3000U)) {
        chThdSleepMilliseconds(1);
    }
    /* The configuration is answered by the endpoint zero thread before the
       host has finished with the device. */
    chThdSleepMilliseconds(100);
}

static bool stage3_command(uint8_t *data, uint8_t length) {
    (void)length;

    switch (data[0]) {
        case SELFTEST_CMD_COUNTERS:
            counters.uptime         = timer_read32();
            counters.driver_state   = (uint8_t)usbGetDriverStateX(&USB_DRIVER);
            counters.status         = (uint8_t)USB_DRIVER.status;
            counters.last_suspend   = last_suspend_state;
            counters.high_speed     = link_is_high_speed();
            counters.flags          = (console_on ? COUNTER_FLAG_CONSOLE : 0U) | (pc13_pressed ? COUNTER_FLAG_PC13 : 0U) | (wake_delay != 0U ? COUNTER_FLAG_WAKE_ARMED : 0U);
#if defined(SELFTEST_MSOS)
            counters.flags |= COUNTER_FLAG_MSOS;
#endif
#if defined(EEPROM_TRANSIENT)
            counters.flags |= COUNTER_FLAG_TRANSIENT;
#endif
#if defined(WEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER)
            counters.flags |= COUNTER_FLAG_UNSAFE_ORDER;
#endif
            if (f24_down) {
                counters.flags |= COUNTER_FLAG_F24;
            }
            memcpy(&data[1], &counters, sizeof(counters));
            break;
        case SELFTEST_CMD_BOOT_RECORD:
            if (data[1] == 1U) {
                for (uint8_t n = BKP_BOOTS; n <= BKP_PRESS_BOOTS; n++) {
                    bkp_write(n, 0);
                }
            } else if (data[1] == 3U) {
                bkp_write(BKP_MARKER, (uint16_t)(data[2] | (data[3] << 8)));
            }
            boot.boots       = bkp_read(BKP_BOOTS);
            boot.bootmagic   = bkp_read(BKP_BOOTMAGIC);
            boot.formats     = bkp_read(BKP_FORMATS);
            boot.inits       = bkp_read(BKP_INITS);
            boot.erases      = bkp_read(BKP_ERASES);
            boot.press_left  = bkp_read(BKP_PRESS_LEFT);
            boot.press_boots = bkp_read(BKP_PRESS_BOOTS);
            memcpy(&data[1], &boot, sizeof(boot));
            break;
        case SELFTEST_CMD_REMOTE_WAKE:
            wake_delay = (uint32_t)data[1] * 1000U;
            break;
        case SELFTEST_CMD_F24:
            if (data[1] == 0U) {
                f24_mode = 0;
                f24_down = false;
                unregister_code(KC_F24);
                log_event(LOG_F24_UP, 0);
            } else if (data[1] == 4U) {
                /* While the bus is suspended the driver is in the state
                   USB_SUSPENDED, where QMK's send gives up at once and the
                   report is lost. Windows does not suspend a keyboard that
                   has a key down: the state is set here for the time of the
                   release, with the IN endpoints idle. */
                f24_mode = 0;
                f24_down = false;
                inject_in_suspend();
                chSysLock();
                USB_DRIVER.state = USB_SUSPENDED;
                chSysUnlock();
                unregister_code(KC_F24);
                chSysLock();
                USB_DRIVER.state = USB_ACTIVE;
                chSysUnlock();
                log_event(LOG_F24_UP, 4);
                chSysLock();
                usb_xhal_get_config()->event_cb(&USB_DRIVER, USB_EVENT_WAKEUP);
                log_event_s(LOG_INJECTED, 2);
                chSysUnlock();
            } else if (data[1] == 3U) {
                /* A consumer report on the shared endpoint, with a usage
                   that is reserved: the host reads it, nothing acts on it. */
                host_consumer_send(SELFTEST_CONSUMER_USAGE);
                host_consumer_send(0);
            } else {
                f24_mode = data[1];
                f24_down = true;
                register_code(KC_F24);
                log_event(LOG_F24_DOWN, data[1]);
            }
            break;
        case SELFTEST_CMD_LOG: {
            uint16_t from  = (uint16_t)(data[1] | (data[2] << 8));
            uint16_t count = log_count;
            uint8_t  n     = 0;

            if ((uint16_t)(count - from) > LOG_SIZE) {
                from = count - LOG_SIZE;
            }
            chSysLock();
            for (; (n < LOG_PER_ANSWER) && (from != count); n++, from++) {
                memcpy(&data[4U + (n * sizeof(log_entry_t))], &log_ring[from % LOG_SIZE], sizeof(log_entry_t));
            }
            chSysUnlock();
            data[1] = (uint8_t)count;
            data[2] = (uint8_t)(count >> 8);
            data[3] = n;
            break;
        }
        case SELFTEST_CMD_BOOT_PRESS:
            bkp_write(BKP_PRESS_LEFT, MIN(data[1], BOOT_PRESS_MAX));
            break;
        case SELFTEST_CMD_BOOTLOADER:
            action_pending   = data[0];
            action_requested = timer_read32();
            break;
        case SELFTEST_CMD_IDLE: {
            usb_report_storage_t *storage = usb_endpoints_in[USB_ENDPOINT_IN_RAW].report_storage;

            if (data[1] == 0U) {
                storage->set_idle(storage->reports, 0, data[2]);
            } else if (data[1] == 1U) {
                inject_in_suspend_and_wakeup();
            }
            data[2] = storage->get_idle(storage->reports, 0);
            break;
        }
        case SELFTEST_CMD_DETACH:
            if (data[1] > 1U) {
                data[0] = 0;
                break;
            }
            detach_mode      = data[1] + 1U;
            detach_seconds   = data[2];
            action_requested = timer_read32();
            break;
        case SELFTEST_CMD_MSOS_LOG:
            memcpy(&data[1], &msos, sizeof(msos));
            break;
        case SELFTEST_CMD_CONSOLE:
            console_on = data[1] != 0U;
            break;
        default:
            return storage_command(data, length);
    }
    return true;
}

/* -------- Settings storage -------- */

/* Answer to 0xD0 after the command byte: wear_leveling_banked_info_t with
   the counts cut to 16 bits. */
typedef struct __attribute__((packed)) {
    uint32_t sequence;        /* Of the committed generation, 0 if there is none. */
    uint8_t  active;          /* Its bank, 0xFF if there is none. */
    uint8_t  fault;           /* WEAR_LEVELING_BANKED_OK or the first fault. */
    uint8_t  slots;           /* Write log entries of the committed generation. */
    uint8_t  empty;           /* The committed generation has no data page. */
    uint8_t  boot_state[2];   /* What each bank held at start-up: 0 blank, 1 valid, 2 anything else. */
    uint8_t  boot_torn;       /* Log pages found programmed but not valid at start-up. */
    uint8_t  boot_ties;
    uint16_t commits;         /* Since start-up, like the counts that follow. */
    uint16_t repacks;
    uint16_t retire_failures;
    uint16_t erases;          /* Sector erases. */
    uint16_t programs;        /* Page programs. */
    uint8_t  slots_total;     /* Write log entries of a generation. */
    uint8_t  counter_address; /* Where the counter of 0xD5 is in the settings. */
    uint16_t logical_size;
} storage_info_t;

/* Answer to 0xD4 after the command byte. A save is a write of the counter of
   0xD5, one more than it was. Times are in periods of the realtime counter. */
typedef struct __attribute__((packed)) {
    uint16_t saves;
    uint16_t failed;
    uint16_t consolidated;         /* Saves that ended a generation. */
    uint8_t  last_status;
    uint8_t  storm_left;           /* Saves of 0xD3 still to be made. */
    uint32_t shortest;
    uint32_t longest;              /* Of the saves that did not consolidate. */
    uint32_t total;
    uint32_t longest_consolidated; /* Of those that did. */
    uint8_t  force_pending;        /* 0xD3 with f 1: no save has consolidated yet. */
} save_stats_t;

_Static_assert(sizeof(storage_info_t) + 1 <= RAW_EPSIZE, "the storage information does not fit a raw HID report");
_Static_assert(sizeof(save_stats_t) + 1 <= RAW_EPSIZE, "the save timings do not fit a raw HID report");
_Static_assert((EECONFIG_USER_DATA_SIZE) == 4, "the counter of 0xD5 is the user data block");

#define STORAGE_COUNTER_ADDRESS ((uint32_t)(uintptr_t)EECONFIG_USER_DATABLOCK)
#define STORAGE_SAVES_MAX 64U
#define STORAGE_STORM_INTERVAL 50U

static save_stats_t save_stats;
static uint8_t      storage_storm_left;
static bool         storage_storm_force;
static uint32_t     storage_storm_last;

/* A checked write of the counter. */
static wear_leveling_status_t storage_counter_write(uint32_t value, uint32_t *duration) {
    rtcnt_t                start  = chSysGetRealtimeCounterX();
    wear_leveling_status_t status = wear_leveling_write(STORAGE_COUNTER_ADDRESS, &value, sizeof(value));

    *duration = (uint32_t)(chSysGetRealtimeCounterX() - start);
    return status;
}

static uint32_t storage_counter_read(void) {
    uint32_t value = 0;

    wear_leveling_read(STORAGE_COUNTER_ADDRESS, &value, sizeof(value));
    return value;
}

static wear_leveling_status_t storage_save(void) {
    uint32_t               duration;
    wear_leveling_status_t status = storage_counter_write(storage_counter_read() + 1U, &duration);

    save_stats.saves++;
    save_stats.last_status = (uint8_t)status;
    save_stats.total += duration;
    if ((save_stats.shortest == 0U) || (duration < save_stats.shortest)) {
        save_stats.shortest = duration;
    }
    if (status == WEAR_LEVELING_FAILED) {
        save_stats.failed++;
    } else if (status == WEAR_LEVELING_CONSOLIDATED) {
        save_stats.consolidated++;
        if (duration > save_stats.longest_consolidated) {
            save_stats.longest_consolidated = duration;
        }
    } else if (duration > save_stats.longest) {
        save_stats.longest = duration;
    }
    return status;
}

/* In every pass of the main loop during a storm, before its report. */
static void storage_storm_task(void) {
    if ((storage_storm_left == 0U) || (timer_elapsed32(storage_storm_last) < STORAGE_STORM_INTERVAL)) {
        return;
    }
    storage_storm_last = timer_read32();
    storage_storm_left--;
    switch (storage_save()) {
        case WEAR_LEVELING_FAILED:
            storage_storm_left = 0;
            break;
        case WEAR_LEVELING_CONSOLIDATED:
            storage_storm_force = false;
            break;
        default:
            /* One more until a generation ends, which its last entry does. */
            if (storage_storm_force && (storage_storm_left == 0U) && (save_stats.saves < (STORAGE_SAVES_MAX + (WEAR_LEVELING_BANKED_SLOTS) + 1U))) {
                storage_storm_left = 1;
            }
            break;
    }
}

/* What the key does, with the record of a press. */
static void storage_clear_key(void) {
    keyrecord_t record = {.event = {.pressed = true, .type = KEY_EVENT, .time = timer_read()}};

    process_quantum(QK_CLEAR_EEPROM, &record);
}

static bool storage_command(uint8_t *data, uint8_t length) {
    (void)length;

    switch (data[0]) {
        case SELFTEST_CMD_STORAGE_INFO: {
            const wear_leveling_banked_info_t *banked = wear_leveling_banked_info();
            storage_info_t                     answer = {
                                    .sequence        = banked->sequence,
                                    .active          = banked->active,
                                    .fault           = banked->fault,
                                    .slots           = banked->slots,
                                    .empty           = banked->empty,
                                    .boot_state      = {banked->boot_state[0], banked->boot_state[1]},
                                    .boot_torn       = banked->boot_torn,
                                    .boot_ties       = banked->boot_ties,
                                    .commits         = banked->commits,
                                    .repacks         = banked->repacks,
                                    .retire_failures = banked->retire_failures,
                                    .erases          = (uint16_t)banked->erases,
                                    .programs        = (uint16_t)banked->programs,
                                    .slots_total     = (WEAR_LEVELING_BANKED_SLOTS),
                                    .counter_address = (uint8_t)STORAGE_COUNTER_ADDRESS,
                                    .logical_size    = (WEAR_LEVELING_LOGICAL_SIZE),
            };
            memcpy(&data[1], &answer, sizeof(answer));
            break;
        }
        case SELFTEST_CMD_STORAGE_SCAN: {
            uint16_t bad = wear_leveling_banked_scan();

            data[1] = (uint8_t)bad;
            data[2] = (uint8_t)(bad >> 8);
            data[3] = wear_leveling_banked_info()->fault;
            break;
        }
        case SELFTEST_CMD_STORAGE_CLEAR:
            action_pending   = data[0];
            action_requested = timer_read32();
            break;
        case SELFTEST_CMD_STORAGE_STORM:
            /* The saves must fit in the storm, with those a consolidation may
               still need, and belong to no other storm. */
            if ((storm != 0U) || (action_pending != 0U) || (data[1] == 0U) || (data[1] > 25U) || (data[2] > STORAGE_SAVES_MAX) || ((((uint32_t)data[2] + ((data[3] != 0U) ? (WEAR_LEVELING_BANKED_SLOTS) + 1U : 0U) + 1U) * STORAGE_STORM_INTERVAL) > ((uint32_t)data[1] * 1000U))) {
                data[0] = 0U;
                break;
            }
            memset(&save_stats, 0, sizeof(save_stats));
            storage_storm_left  = data[2];
            storage_storm_force = data[3] != 0U;
            if (storage_storm_force && (storage_storm_left == 0U)) {
                storage_storm_left = 1;
            }
            storage_storm_last = timer_read32();
            action_pending     = SELFTEST_CMD_STORM_RAW;
            action_requested   = timer_read32();
            storm_length       = (uint32_t)data[1] * 1000U;
            break;
        case SELFTEST_CMD_STORAGE_SAVES:
            if (data[1] == 1U) {
                memset(&save_stats, 0, sizeof(save_stats));
            } else if (data[1] == 2U) {
                for (uint8_t n = MIN(data[2], STORAGE_SAVES_MAX); n > 0U; n--) {
                    if (storage_save() == WEAR_LEVELING_FAILED) {
                        break;
                    }
                }
            }
            save_stats.storm_left    = storage_storm_left;
            save_stats.force_pending = storage_storm_force;
            memcpy(&data[1], &save_stats, sizeof(save_stats));
            break;
        case SELFTEST_CMD_STORAGE_COUNTER: {
            uint8_t  status   = 0xFFU;
            uint32_t duration = 0;
            uint32_t value;

            if (data[1] == 1U) {
                memcpy(&value, &data[2], sizeof(value));
                status = (uint8_t)storage_counter_write(value, &duration);
            }
            value   = storage_counter_read();
            data[1] = status;
            memcpy(&data[2], &value, sizeof(value));
            memcpy(&data[6], &duration, sizeof(duration));
            break;
        }
        default:
            return false;
    }
    return true;
}

/* Called first in every pass of the main loop, which is not suspended. */
static void stage3_housekeeping(void) {
    static uint32_t erases_counted;
    uint32_t        erases = wear_leveling_banked_info()->erases;

    in_power_down = false;

    /* The erases of the settings storage, those of the start-up included. */
    if (erases != erases_counted) {
        bkp_write(BKP_ERASES, (uint16_t)(bkp_read(BKP_ERASES) + (erases - erases_counted)));
        erases_counted = erases;
    }

    /* A press of 0xE2 that the host did not answer with a resume. */
    if (pc13_pressed && !boot_pressed && (timer_elapsed32(pc13_press_time) >= 1000U)) {
        pc13_release();
    }

    if ((detach_mode != 0U) && (timer_elapsed32(action_requested) >= 100)) {
        uint8_t mode = detach_mode - 1U;

        detach_mode = 0;
        detach_and_attach(mode, detach_seconds);
    }
}
