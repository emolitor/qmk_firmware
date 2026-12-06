/* TODO */

#include <ch.h>
#include <hal.h>

#include "matrix.h"
#include "action.h"
#include "action_util.h"
#include "mousekey.h"
#include "programmable_button.h"
#include "host.h"
#include "suspend.h"
#include "led.h"
#include "wait.h"

/** \brief suspend power down
 *
 * FIXME: needs doc
 */
void suspend_power_down(void) {
    suspend_power_down_quantum();
    // on AVR, this enables the watchdog for 15ms (max), and goes to
    // SLEEP_MODE_PWR_DOWN

    wait_ms(17);
}

/** \brief suspend wakeup condition
 *
 * run immediately after wakeup
 * FIXME: needs doc
 */
void suspend_wakeup_init(void) {
    // clear keyboard state, and send it: this runs from the main loop
    // (usb_event_queue_task), with the bus active again
    clear_keyboard();
    // a report sent while the bus was suspended, or just before, may have been
    // lost: a key released then would stay down on the host, so the keyboard
    // and extra reports are sent again whatever was sent last (the mouse and
    // programmable button reports always are)
    send_keyboard_report_force();
#ifdef EXTRAKEY_ENABLE
    host_extra_resend();
#endif /* EXTRAKEY_ENABLE */

    suspend_wakeup_init_quantum();
}
