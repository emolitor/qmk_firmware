CONSOLE_ENABLE = yes
# VIA's dynamic keymap needs at least 100 bytes for macros, the CH32X033
# keeps 120 bytes of settings: raw HID alone, see raw_hid_receive().
RAW_ENABLE = yes
BOOTMAGIC_ENABLE = yes
MOUSEKEY_ENABLE = yes
NKRO_ENABLE = yes

# The bus events and the settings formats are counted by wrappers of the
# functions that see them (keymap.c). A wrapper only catches the calls made
# from another object file, and none if the link time optimisation merges
# them: it is off in this build.
EXTRALDFLAGS += -Wl,--wrap=__usbbnd_reset_impl -Wl,--wrap=__usbbnd_suspend_impl -Wl,--wrap=__usbbnd_wakeup_impl
EXTRALDFLAGS += -Wl,--wrap=__usbbnd_configure_impl -Wl,--wrap=__usbbnd_unconfigure_impl
EXTRALDFLAGS += -Wl,--wrap=usbWakeupHost -Wl,--wrap=eeprom_driver_format
ifeq ($(strip $(LTO_ENABLE)), yes)
    $(error the self-test keymap counts through link time wrappers, which LTO_ENABLE defeats)
endif

# SELFTEST_MSOS = yes: Microsoft OS 1.0 descriptors that let Windows suspend
# the device when it is not in use (test only). Windows keeps what it has read
# per vendor ID, product ID and device version: the build has a version of
# its own.
ifeq ($(strip $(SELFTEST_MSOS)), yes)
    OPT_DEFS += -DSELFTEST_MSOS -DDEVICE_VER=0x0002
endif

# SELFTEST_WAKEUP_DELAY = <ms>: USB_SUSPEND_WAKEUP_DELAY, the pause after a
# remote wake-up.
ifneq ($(strip $(SELFTEST_WAKEUP_DELAY)),)
    OPT_DEFS += -DUSB_SUSPEND_WAKEUP_DELAY=$(strip $(SELFTEST_WAKEUP_DELAY))
endif

# SELFTEST_SERIAL = <letters and digits>: a serial number in place of the
# chip's ID. Windows keeps SelectiveSuspendEnabled in the device nodes of a
# serial number once an MS OS build has set it, whatever runs later: the
# control without MS OS descriptors needs nodes of its own.
ifneq ($(strip $(SELFTEST_SERIAL)),)
    OPT_DEFS += -DSERIAL_NUMBER=\"$(strip $(SELFTEST_SERIAL))\"
endif

# SELFTEST_UNSAFE_ORDER = yes: the two-bank store erases the old bank before
# it commits the new one (test only, the negative control of the power-cut
# series in tests/qmk_storage.py). The image says so in the flags of 0xE0.
ifeq ($(strip $(SELFTEST_UNSAFE_ORDER)), yes)
    OPT_DEFS += -DWEAR_LEVELING_BANKED_TEST_UNSAFE_ORDER
endif
