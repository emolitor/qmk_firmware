# WCH CH32V205R EVT onekey

Supported hardware: the WCH CH32V205R evaluation board, USB on the high-speed
controller (PB6/PB7).

The key is pad PC13: connect it to ground to press it.

Flash through the debug header with a WCH-Link and `wlink`:

    qmk flash -kb handwired/onekey/ch32v205r_evt -km default

## Bootloader

The chip has no USB bootloader that QMK can enter: the board is flashed
through its debug header. QK_BOOT and QK_REBOOT both reset the MCU.

Holding the key while the board starts clears the settings (bootmagic), then
resets the MCU like QK_BOOT. The start-up that follows a QK_BOOT skips
bootmagic, so a key still held then does not clear the settings again in a
loop; a start-up from power on always runs it.
