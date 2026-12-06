# Settings in the MCU's flash. It programs whole pages and must not be
# trusted after a power cut: the two-bank backing store instead of the stock
# embedded flash one.
EEPROM_DRIVER = wear_leveling
WEAR_LEVELING_DRIVER = custom
SRC += wear_leveling_banked.c wear_leveling_efl_banked.c
OPT_DEFS += -DHAL_USE_EFL

# Flashed through the debug header with a WCH-Link.
PROGRAM_CMD = wlink flash $(BUILD_DIR)/$(TARGET).bin

# The USB controller is a high speed one: 8000 reports per second on a high
# speed port, full speed behind a full speed hub.
USB_HIGH_SPEED_ENABLE = yes

# The flash driver runs its program and erase sequences from RAM, which makes
# the data segment executable. The linker would warn about it in every build.
EXTRALDFLAGS += -Wl,--no-warn-rwx-segments
