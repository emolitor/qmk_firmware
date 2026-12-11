# List of all the board related files.
BOARDSRC = $(CHIBIOS)/os/hal/boards/WCH_CH32X035F8U6/board.c

# Required include directories
BOARDINC = $(CHIBIOS)/os/hal/boards/WCH_CH32X035F8U6

# Shared variables
ALLCSRC += $(BOARDSRC)
ALLINC  += $(BOARDINC)
