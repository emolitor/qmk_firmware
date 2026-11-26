# List of all the board related files.
BOARDSRC = $(CHIBIOS)/os/hal/boards/WCH_CH32V205R_EVT/board.c

# Required include directories
BOARDINC = $(CHIBIOS)/os/hal/boards/WCH_CH32V205R_EVT

# Shared variables
ALLCSRC += $(BOARDSRC)
ALLINC  += $(BOARDINC)
