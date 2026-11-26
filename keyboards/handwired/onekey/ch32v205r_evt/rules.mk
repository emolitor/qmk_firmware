# No embedded flash driver yet: settings live in RAM and are lost at power off.
EEPROM_DRIVER = transient

# Flashed through the debug header with a WCH-Link.
PROGRAM_CMD = wlink flash $(BUILD_DIR)/$(TARGET).bin

# The USB controller is a high speed one: 8000 reports per second on a high
# speed port, full speed behind a full speed hub.
USB_HIGH_SPEED_ENABLE = yes
