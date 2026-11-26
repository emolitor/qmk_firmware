/*
    ChibiOS - Copyright (C) 2006-2026 Giovanni Di Sirio.

    Licensed under the Apache License, Version 2.0 (the "License");
    you may not use this file except in compliance with the License.
    You may obtain a copy of the License at

        http://www.apache.org/licenses/LICENSE-2.0

    Unless required by applicable law or agreed to in writing, software
    distributed under the License is distributed on an "AS IS" BASIS,
    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
    See the License for the specific language governing permissions and
    limitations under the License.
*/

/**
 * @file    templates/xhalconf.h
 * @brief   XHAL configuration header.
 * @details XHAL configuration file, this file allows to enable or disable the
 *          various device drivers from your application. You may also use
 *          this file in order to override the device drivers default settings.
 *
 * @addtogroup XHAL_CONF
 * @{
 */

#ifndef XHALCONF_H
#define XHALCONF_H

#define __CHIBIOS_XHAL_CONF__
#define __CHIBIOS_XHAL_CONF_VER_1_0__

#include <xmcuconf.h>

/*===========================================================================*/
/* HAL general settings.                                                     */
/*===========================================================================*/

#if !defined(HAL_USE_MUTUAL_EXCLUSION)
#define HAL_USE_MUTUAL_EXCLUSION            TRUE
#endif
#if !defined(HAL_USE_REGISTRY)
#define HAL_USE_REGISTRY                    FALSE
#endif

/*===========================================================================*/
/* HAL enabled drivers.                                                      */
/*===========================================================================*/

#if !defined(HAL_USE_PAL)
#define HAL_USE_PAL                         TRUE
#endif
#if !defined(HAL_USE_ADC)
#define HAL_USE_ADC                         FALSE
#endif
#if !defined(HAL_USE_DAC)
#define HAL_USE_DAC                         FALSE
#endif
#if !defined(HAL_USE_CAN)
#define HAL_USE_CAN                         FALSE
#endif
#if !defined(HAL_USE_CRY)
#define HAL_USE_CRY                         FALSE
#endif
#if !defined(HAL_USE_EFL)
#define HAL_USE_EFL                         FALSE
#endif
#if !defined(HAL_USE_ETH)
#define HAL_USE_ETH                         FALSE
#endif
#if !defined(HAL_USE_GPT)
#define HAL_USE_GPT                         FALSE
#endif
#if !defined(HAL_USE_I2C)
#define HAL_USE_I2C                         FALSE
#endif
#if !defined(HAL_USE_I2S)
#define HAL_USE_I2S                         FALSE
#endif
#if !defined(HAL_USE_ICU)
#define HAL_USE_ICU                         FALSE
#endif
#if !defined(HAL_USE_PWM)
#define HAL_USE_PWM                         FALSE
#endif
#if !defined(HAL_USE_RTC)
#define HAL_USE_RTC                         FALSE
#endif
#if !defined(HAL_USE_SDC)
#define HAL_USE_SDC                         FALSE
#endif
#if !defined(HAL_USE_SIO)
#define HAL_USE_SIO                         FALSE
#endif
#if !defined(HAL_USE_SPI)
#define HAL_USE_SPI                         FALSE
#endif
#if !defined(HAL_USE_TRNG)
#define HAL_USE_TRNG                        FALSE
#endif
#if !defined(HAL_USE_USB)
#define HAL_USE_USB                         TRUE
#endif
#if !defined(HAL_USE_WDG)
#define HAL_USE_WDG                         FALSE
#endif
#if !defined(HAL_USE_WSPI)
#define HAL_USE_WSPI                        FALSE
#endif

/*===========================================================================*/
/* ADC driver settings.                                                      */
/*===========================================================================*/

#if !defined(ADC_USE_SYNCHRONIZATION)
#define ADC_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(ADC_USE_CONFIGURATIONS)
#define ADC_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* DAC driver settings.                                                      */
/*===========================================================================*/

#if !defined(DAC_USE_SYNCHRONIZATION)
#define DAC_USE_SYNCHRONIZATION             TRUE
#endif

/*===========================================================================*/
/* CAN driver settings.                                                      */
/*===========================================================================*/

#if !defined(CAN_USE_SYNCHRONIZATION)
#define CAN_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(CAN_USE_SLEEP_MODE)
#define CAN_USE_SLEEP_MODE                  TRUE
#endif
#if !defined(CAN_USE_CONFIGURATIONS)
#define CAN_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* GPT driver settings.                                                      */
/*===========================================================================*/

#if !defined(GPT_DEFAULT_FREQUENCY)
#define GPT_DEFAULT_FREQUENCY               1000000U
#endif
#if !defined(GPT_USE_CONFIGURATIONS)
#define GPT_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* I2C driver settings.                                                      */
/*===========================================================================*/

#if !defined(I2C_USE_SYNCHRONIZATION)
#define I2C_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(I2C_USE_CONFIGURATIONS)
#define I2C_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* I2S driver settings.                                                      */
/*===========================================================================*/

#if !defined(I2S_USE_SYNCHRONIZATION)
#define I2S_USE_SYNCHRONIZATION             TRUE
#endif

/*===========================================================================*/
/* ICU driver settings.                                                      */
/*===========================================================================*/

#if !defined(ICU_USE_CONFIGURATIONS)
#define ICU_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* PWM driver settings.                                                      */
/*===========================================================================*/

#if !defined(PWM_USE_CONFIGURATIONS)
#define PWM_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* PAL driver settings.                                                      */
/*===========================================================================*/

#if !defined(PAL_USE_CALLBACKS)
#define PAL_USE_CALLBACKS                   FALSE
#endif
#if !defined(PAL_USE_WAIT)
#define PAL_USE_WAIT                        FALSE
#endif

/*===========================================================================*/
/* ETH driver settings.                                                      */
/*===========================================================================*/

#if !defined(ETH_USE_SYNCHRONIZATION)
#define ETH_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(ETH_USE_EVENTS)
#define ETH_USE_EVENTS                      FALSE
#endif
#if !defined(ETH_USE_CONFIGURATIONS)
#define ETH_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* SDC driver settings.                                                      */
/*===========================================================================*/

#if !defined(SDC_USE_SYNCHRONIZATION)
#define SDC_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(SDC_USE_CONFIGURATIONS)
#define SDC_USE_CONFIGURATIONS              FALSE
#endif
#if !defined(SDC_INIT_RETRY)
#define SDC_INIT_RETRY                      100
#endif
#if !defined(SDC_MMC_SUPPORT)
#define SDC_MMC_SUPPORT                     FALSE
#endif
#if !defined(SDC_NICE_WAITING)
#define SDC_NICE_WAITING                    TRUE
#endif
#if !defined(SDC_INIT_OCR_V20)
#define SDC_INIT_OCR_V20                    0x50FF8000U
#endif
#if !defined(SDC_INIT_OCR)
#define SDC_INIT_OCR                        0x80100000U
#endif

/*===========================================================================*/
/* SIO driver settings.                                                      */
/*===========================================================================*/

#if !defined(SIO_DEFAULT_BITRATE)
#define SIO_DEFAULT_BITRATE                 38400
#endif
#if !defined(SIO_USE_SYNCHRONIZATION)
#define SIO_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(SIO_USE_STREAMS_INTERFACE)
#define SIO_USE_STREAMS_INTERFACE           SIO_USE_SYNCHRONIZATION
#endif
#if !defined(SIO_USE_BUFFERING)
#define SIO_USE_BUFFERING                   FALSE
#endif
#if !defined(SIO_USE_CONFIGURATIONS)
#define SIO_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* SPI driver settings.                                                      */
/*===========================================================================*/

#if !defined(SPI_USE_SYNCHRONIZATION)
#define SPI_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(SPI_USE_ASSERT_ON_ERROR)
#define SPI_USE_ASSERT_ON_ERROR             FALSE
#endif
#if !defined(SPI_USE_CONFIGURATIONS)
#define SPI_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* USB driver settings.                                                      */
/*===========================================================================*/

#if !defined(USB_USE_SYNCHRONIZATION)
#define USB_USE_SYNCHRONIZATION             TRUE
#endif
#if !defined(USB_USE_CONFIGURATIONS)
#define USB_USE_CONFIGURATIONS              FALSE
#endif

/*===========================================================================*/
/* Serial USB settings.                                                      */
/*===========================================================================*/

#if !defined(SERIAL_USB_USE_MODULE)
#define SERIAL_USB_USE_MODULE               FALSE
#endif
#if !defined(SERIAL_USB_BUFFERS_SIZE)
#define SERIAL_USB_BUFFERS_SIZE             256U
#endif
#if !defined(SERIAL_USB_BUFFERS_NUMBER)
#define SERIAL_USB_BUFFERS_NUMBER           2U
#endif
#if !defined(SERIAL_USB_SEND_ZLP)
#define SERIAL_USB_SEND_ZLP                 TRUE
#endif
#if !defined(SERIAL_USB_RX_PACKET_MODE)
#define SERIAL_USB_RX_PACKET_MODE           FALSE
#endif

/*===========================================================================*/
/* WSPI driver settings.                                                     */
/*===========================================================================*/

#if !defined(WSPI_USE_SYNCHRONIZATION)
#define WSPI_USE_SYNCHRONIZATION            TRUE
#endif

#endif /* XHALCONF_H */

/** @} */
