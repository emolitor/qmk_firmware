// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * CH32V205 drivers configuration: 144MHz from the 8MHz crystal, the
 * high-speed USB controller. QMK does not use the start of frame events.
 */

#ifndef XMCUCONF_H
#define XMCUCONF_H

#define __CH32V205_XMCUCONF__

/*
 * HAL driver system settings.
 * 8MHz crystal, PLL x18, 144MHz system clock, 72MHz peripheral buses.
 */
#define CH32_NO_INIT                        FALSE
#define CH32_HSE_ENABLED                    TRUE
#define CH32_SW                             CH32_SW_PLL
#define CH32_PLLSRC                         CH32_PLLSRC_HSE
#define CH32_PLLPRE_VALUE                   1
#if !defined(CH32_PLLMUL_VALUE)
#define CH32_PLLMUL_VALUE                   18
#endif
#define CH32_HPRE                           CH32_HPRE_DIV1
#define CH32_PPRE1                          CH32_PPRE1_DIV2
#define CH32_PPRE2                          CH32_PPRE2_DIV2
#define CH32_FLASH_PREFETCH                 TRUE

/*
 * USBHS PLL settings, 8MHz reference from the crystal.
 */
#define CH32_USBHSPLLSRC                    CH32_USBHSPLLSRC_HSE
#define CH32_USBHSPLLDIV_VALUE              1

/*
 * IRQ system settings.
 */
#define CH32_IRQ_USART1_PRIORITY            3
#define CH32_IRQ_USBHS_PRIORITY             2

/*
 * ST driver system settings.
 */
#define QINGKE_ST_IRQ_PRIORITY              2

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
 * USB driver system settings.
 */
#define CH32_USB_USE_USBHS                  TRUE
/* High speed with USB_HIGH_SPEED_ENABLE = yes in rules.mk, and only then:
   QMK's descriptors and the controller have to agree on the speeds the
   device can operate at. */
#if defined(CH32_USB_USBHS_HIGH_SPEED)
#error "CH32_USB_USBHS_HIGH_SPEED is set from USB_HIGH_SPEED_ENABLE in rules.mk, do not define it"
#endif
#if defined(USB_HIGH_SPEED_ENABLE)
#define CH32_USB_USBHS_HIGH_SPEED           TRUE
#else
#define CH32_USB_USBHS_HIGH_SPEED           FALSE
#endif
#if !defined(CH32_USB_USBHS_SOF_INTERRUPT)
#define CH32_USB_USBHS_SOF_INTERRUPT        FALSE
#endif

#endif /* XMCUCONF_H */
