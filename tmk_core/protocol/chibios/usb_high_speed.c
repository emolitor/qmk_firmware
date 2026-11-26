// Copyright 2026 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string.h>

#include "usb_high_speed.h"
#include "usb_descriptor.h"

#if defined(USB_HIGH_SPEED_ENABLE)

#    if !defined(usb_is_high_speed)
#        error "USB_HIGH_SPEED_ENABLE needs usb_is_high_speed(usbp), which this MCU family does not define"
#    endif

/* A bulk endpoint has packets of 512 bytes at high speed and the host uses
   all of them: the endpoints queues, sized for full speed, cannot take that
   yet. */
#    if defined(VIRTSER_ENABLE) || defined(MIDI_ENABLE)
#        error "The virtual serial port and MIDI are not supported with USB_HIGH_SPEED_ENABLE"
#    endif

#    define HS_ENDPOINT_DESCRIPTOR_SIZE 7U
#    define HS_ENDPOINT_TYPE_MASK 0x03U
#    define HS_ENDPOINT_TYPE_INTERRUPT 0x03U
#    define HS_ENDPOINT_DIRECTION_IN 0x80U
#    define HS_ENDPOINT_PACKET_SIZE_MASK 0x07FFU

/* Largest packet of an interrupt endpoint at high speed in the default
   setting of an interface. */
#    define HS_INTERRUPT_PACKET_SIZE_MAX 64U

__attribute__((weak)) uint32_t usb_high_speed_polling_interval_us(uint8_t address, uint8_t full_speed_interval) {
    uint8_t epnum        = address & 0x0FU;
    bool    input_device = false;

#    if !defined(KEYBOARD_SHARED_EP)
    input_device |= epnum == KEYBOARD_IN_EPNUM;
#    endif
#    if defined(MOUSE_ENABLE) && !defined(MOUSE_SHARED_EP)
    input_device |= epnum == MOUSE_IN_EPNUM;
#    endif
#    if defined(SHARED_EP_ENABLE)
    input_device |= epnum == SHARED_IN_EPNUM;
#    endif
#    if defined(JOYSTICK_ENABLE) && !defined(JOYSTICK_SHARED_EP)
    input_device |= epnum == JOYSTICK_IN_EPNUM;
#    endif
#    if defined(DIGITIZER_ENABLE) && !defined(DIGITIZER_SHARED_EP)
    input_device |= epnum == DIGITIZER_IN_EPNUM;
#    endif

    if (input_device && ((address & HS_ENDPOINT_DIRECTION_IN) != 0U)) {
        return USB_HIGH_SPEED_POLLING_INTERVAL_US;
    }
    return (uint32_t)full_speed_interval * 1000U;
}

/* At high speed the interval of an interrupt endpoint is 2^(bInterval - 1)
   microframes of 125 microseconds, bInterval from 1 to 16. */
static uint8_t usb_high_speed_interval(uint32_t interval_us) {
    uint8_t  exponent    = 1;
    uint32_t microframes = interval_us / 125U;

    while ((microframes > 1U) && (exponent < 16U)) {
        microframes >>= 1;
        exponent++;
    }

    return exponent;
}

/*
 * Makes the high speed configuration from the full speed one, in place.
 *
 * Interrupt endpoints: the interval is expressed in microframes. For the IN
 * ones the packet size is doubled as well, up to the largest size such an
 * endpoint can have, the reports stay as they are: a host polling every
 * microframe has been seen to skip polls of an endpoint whose reports fill
 * its packets. The endpoints are still opened with their full speed size,
 * nothing longer is ever sent.
 */
static void usb_high_speed_patch_configuration(uint8_t *configuration, size_t size) {
    size_t offset = 0;

    while ((offset + 2U) <= size) {
        uint8_t *item   = &configuration[offset];
        uint8_t  length = item[0];

        if ((length < 2U) || ((offset + length) > size)) {
            break;
        }
        if ((item[1] == DTYPE_Endpoint) && (length >= HS_ENDPOINT_DESCRIPTOR_SIZE) && ((item[3] & HS_ENDPOINT_TYPE_MASK) == HS_ENDPOINT_TYPE_INTERRUPT)) {
            item[6] = usb_high_speed_interval(usb_high_speed_polling_interval_us(item[2], item[6]));
            if ((item[2] & HS_ENDPOINT_DIRECTION_IN) != 0U) {
                uint16_t packet = (uint16_t)(item[4] | (item[5] << 8)) & HS_ENDPOINT_PACKET_SIZE_MASK;

                if ((packet * 2U) <= HS_INTERRUPT_PACKET_SIZE_MAX) {
                    packet *= 2U;
                } else if (packet < HS_INTERRUPT_PACKET_SIZE_MAX) {
                    packet = HS_INTERRUPT_PACKET_SIZE_MAX;
                }
                item[4] = (uint8_t)packet;
                item[5] = (uint8_t)(packet >> 8);
            }
        }
        offset += length;
    }
}

size_t usb_high_speed_make_configuration(uint8_t *buffer, size_t size, uint8_t dtype, bool high_speed) {
    const void *address = NULL;
    uint16_t    length  = get_usb_descriptor((uint16_t)DTYPE_Configuration << 8, 0, 0xFFFF, &address);

    if ((address == NULL) || (length > size)) {
        return 0;
    }
    memcpy(buffer, address, length);
    if (high_speed) {
        usb_high_speed_patch_configuration(buffer, length);
    }
    buffer[1] = dtype;

    return length;
}

bool usb_high_speed_get_descriptor(USBDriver *usbp, uint8_t dtype, uint8_t dindex, USBDescriptor *descriptor) {
    static _Alignas(4) uint8_t                            configuration[sizeof(USB_Descriptor_Configuration_t)];
    static _Alignas(4) USB_Descriptor_DeviceQualifier_t qualifier;
    const void                                           *address = NULL;
    size_t                                                size;
    bool                                                  high_speed = usb_is_high_speed(usbp);

    switch (dtype) {
        case DTYPE_DeviceQualifier: {
            if (dindex != 0U) {
                return false;
            }
            /* The device is the same at the other speed. */
            size = get_usb_descriptor((uint16_t)DTYPE_Device << 8, 0, sizeof(USB_Descriptor_Device_t), &address);
            if ((address == NULL) || (size != sizeof(USB_Descriptor_Device_t))) {
                return false;
            }
            const USB_Descriptor_Device_t *device = address;

            qualifier = (USB_Descriptor_DeviceQualifier_t){
                .Header                 = {.Size = sizeof(USB_Descriptor_DeviceQualifier_t), .Type = DTYPE_DeviceQualifier},
                .USBSpecification       = device->USBSpecification,
                .Class                  = device->Class,
                .SubClass               = device->SubClass,
                .Protocol               = device->Protocol,
                .Endpoint0Size          = device->Endpoint0Size,
                .NumberOfConfigurations = device->NumberOfConfigurations,
                .Reserved               = 0,
            };
            descriptor->ud_string = (const uint8_t *)&qualifier;
            descriptor->ud_size   = sizeof(qualifier);
            return true;
        }

        case DTYPE_Configuration:
            /* At full speed it is the descriptor QMK has, the caller's. */
            if (!high_speed) {
                return false;
            }
            break;

        case DTYPE_Other:
            /* The device has one configuration: a request for another one
               is left to the caller, which has no such descriptor. */
            if (dindex != 0U) {
                return false;
            }
            break;

        default:
            return false;
    }

    /* The configuration at high speed, or the one of the speed the link is
       not operating at. */
    size = usb_high_speed_make_configuration(configuration, sizeof(configuration), dtype, high_speed == (dtype == DTYPE_Configuration));
    if (size == 0U) {
        return false;
    }
    descriptor->ud_string = configuration;
    descriptor->ud_size   = size;

    return true;
}

#endif /* USB_HIGH_SPEED_ENABLE */
