PROTOCOL_DIR = protocol
CHIBIOS_DIR = $(PROTOCOL_DIR)/chibios


SRC += $(CHIBIOS_DIR)/usb_main.c
SRC += $(CHIBIOS_DIR)/chibios.c
SRC += usb_descriptor.c
SRC += $(CHIBIOS_DIR)/usb_driver.c
SRC += $(CHIBIOS_DIR)/usb_endpoints.c
SRC += $(CHIBIOS_DIR)/usb_report_handling.c
SRC += $(CHIBIOS_DIR)/usb_util.c

# High speed operation of a controller that is capable of it, set by the
# keyboard. The bulk endpoints of the virtual serial port and of MIDI are not
# supported at high speed yet: with one of them the device stays a full speed
# one.
ifeq ($(strip $(USB_HIGH_SPEED_ENABLE)), yes)
    ifeq ($(filter yes, $(strip $(VIRTSER_ENABLE)) $(strip $(MIDI_ENABLE))),)
        OPT_DEFS += -DUSB_HIGH_SPEED_ENABLE
        SRC += $(CHIBIOS_DIR)/usb_high_speed.c
    else
        $(info USB_HIGH_SPEED_ENABLE is ignored: VIRTSER_ENABLE and MIDI_ENABLE need a full speed device)
    endif
endif
SRC += $(LIBSRC)

VPATH += $(TMK_PATH)/$(PROTOCOL_DIR)
VPATH += $(TMK_PATH)/$(CHIBIOS_DIR)
VPATH += $(TMK_PATH)/$(CHIBIOS_DIR)/lufa_utils

OPT_DEFS += -DFIXED_CONTROL_ENDPOINT_SIZE=64
OPT_DEFS += -DFIXED_NUM_CONFIGURATIONS=1
