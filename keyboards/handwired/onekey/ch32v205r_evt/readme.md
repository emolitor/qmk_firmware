# WCH CH32V205R EVT onekey

Supported hardware: the WCH CH32V205R evaluation board, USB on the high-speed
controller (PB6/PB7).

The key is pad PC13: connect it to ground to press it.

Flash through the debug header with a WCH-Link and `wlink`:

    qmk flash -kb handwired/onekey/ch32v205r_evt -km default
