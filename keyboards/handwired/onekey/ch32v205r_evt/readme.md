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

## Settings

The settings are kept in the last 16 KB of the MCU's flash, which the linker
script in `ld/` keeps out of the firmware image. The flash programs whole
pages of 256 bytes and a page must not be programmed twice, so the stock
embedded flash driver cannot be used: the keyboard uses the two-bank backing
store of `drivers/wear_leveling/wear_leveling_banked.c`. There are 248 bytes
of settings; a save programs one page, and every 30 saves the settings move
to the other bank.

To clear them, hold the key while the board starts or use QK_CLEAR_EEPROM.
