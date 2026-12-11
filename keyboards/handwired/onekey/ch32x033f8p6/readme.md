# WCH CH32X033F8P6 onekey

Supported hardware: a CH32X033F8P6 (QingKe V4C, 62 KB flash, 20 KB RAM) on a
bare board, flashed and powered through a WCH-LinkE.

The key is pad PA4: connect it to ground to press it.

Flash through the debug pads (PC18 SWDIO, PC19 SWCLK) with `wlink`:

    qmk flash -kb handwired/onekey/ch32x033f8p6 -km default

## Status

Not usable as a keyboard yet: ChibiOS has no driver for the chip's USB
controller, so the image does not build past the USB code.

## Settings

The top 8 KB of the flash, two banks of 4 KB (the two-bank store,
drivers/wear_leveling/wear_leveling_banked.c), 120 bytes of settings:
enough without VIA.
