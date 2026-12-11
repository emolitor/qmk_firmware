// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * CH32X035 and CH32X033 settings for QMK.
 *
 * The clock is the 48MHz HSI divided by 2: the kernel measured on a
 * CH32X033 runs at 86 to 103% of its 48MHz speed at 24MHz, code fetches
 * from the flash setting the pace (one wait state against three), for less
 * power. A keyboard can select CH32_HPRE_DIV1 for 48MHz.
 */

#ifndef XMCUCONF_H
#define XMCUCONF_H

#define __CH32X035_XMCUCONF__

/*
 * HAL driver system settings.
 */
#define CH32_NO_INIT                        FALSE
#if !defined(CH32_HPRE)
#define CH32_HPRE                           CH32_HPRE_DIV2
#endif

/*
 * IRQ system settings.
 */
#define CH32_IRQ_USART1_PRIORITY            6
#define CH32_IRQ_USART2_PRIORITY            6
#define CH32_IRQ_USART3_PRIORITY            6
#define CH32_IRQ_USART4_PRIORITY            6
#define CH32_IRQ_USBFS_PRIORITY             5
#define QINGKE_ST_IRQ_PRIORITY              4

/*
 * SIO driver system settings.
 */
#define CH32_SIO_USE_USART1                 FALSE
#define CH32_SIO_USE_USART2                 FALSE
#define CH32_SIO_USE_USART3                 FALSE
#define CH32_SIO_USE_USART4                 FALSE
#define CH32_SIO_USE_USART5                 FALSE
#define CH32_SIO_USE_USART6                 FALSE
#define CH32_SIO_USE_USART7                 FALSE
#define CH32_SIO_USE_USART8                 FALSE

/*
 * USB driver system settings: the full-speed USBFS controller on PC16 (D-)
 * and PC17 (D+), clocked by the HSI whatever the HB clock. The board is
 * powered from VBUS, 5V. QMK does not use the start of frame events.
 */
#define CH32_USB_USE_USBFS                  TRUE
#define CH32_USB_USBFS_VDD_5V               TRUE
#if !defined(CH32_USB_USBFS_SOF_NOTIFY)
#define CH32_USB_USBFS_SOF_NOTIFY           FALSE
#endif

#endif /* XMCUCONF_H */
