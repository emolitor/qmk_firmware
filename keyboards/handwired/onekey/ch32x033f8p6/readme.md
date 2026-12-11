# WCH CH32X033F8P6 onekey

Supported hardware: a CH32X033F8P6 (QingKe V4C, 62 KB flash, 20 KB RAM) on a
bare board, flashed through a WCH-LinkE.

The key is pad PA4: connect it to ground to press it.

Flash through the debug pads (PC18 SWDIO, PC19 SWCLK) with `wlink`:

    qmk flash -kb handwired/onekey/ch32x033f8p6 -km default

The board is powered from USB VBUS (VDD 5 V), with D- and D+ on PC16 and
PC17. A board run at 3.3 V needs `CH32_USB_USBFS_VDD_5V` set to `FALSE` in
the board's `xmcuconf.h`.

## Status

Enumerates at full speed and works as a keyboard. The `selftest` keymap
replaces VIA by raw HID commands that check the settings store and USB
restarts.

ChibiOS needs the CH32X035 platform, its USBFS driver and its flash driver,
which are not in the ChibiOS commit this tree pins: build against the
`em-x03x-qmk` branch of a ChibiOS checkout with `CHIBIOS=<path>` on the make
command line. The USBFS driver is proposed upstream in
chibios-upstream/chibios#801.

Not exercised: bus suspend and resume, and a 3.3 V supply.

## Settings

The top 8 KB of the flash, two banks of 4 KB (the two-bank store,
drivers/wear_leveling/wear_leveling_banked.c), 120 bytes of settings:
enough without VIA.
