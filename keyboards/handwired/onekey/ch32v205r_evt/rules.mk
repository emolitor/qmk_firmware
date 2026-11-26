# No embedded flash driver yet: settings live in RAM and are lost at power off.
EEPROM_DRIVER = transient

# Flashed through the debug header with a WCH-Link.
PROGRAM_CMD = wlink flash $(BUILD_DIR)/$(TARGET).bin
