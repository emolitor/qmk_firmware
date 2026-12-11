# Settings in the MCU's flash, through the two-bank backing store that never
# programs a page twice: the controller programs whole 256 bytes pages and
# erases 1kB sectors.
EEPROM_DRIVER = wear_leveling
WEAR_LEVELING_DRIVER = custom
SRC += wear_leveling_banked.c wear_leveling_efl_banked.c
OPT_DEFS += -DHAL_USE_EFL

# Flashed through the debug pads with a WCH-Link.
PROGRAM_CMD = wlink flash $(BUILD_DIR)/$(TARGET).bin

# The flash driver runs its program and erase sequences from RAM, which makes
# the data segment executable. The linker would warn about it in every build.
EXTRALDFLAGS += -Wl,--no-warn-rwx-segments
