include make/board.mk
TARGET = hwtest
CPP_SOURCES = src/hwtest/main.cpp src/hwtest/usb_port.cpp src/board/board_io_$(BOARD).cpp
C_INCLUDES = -Isrc -I$(LIBDAISY_DIR)/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc
CPP_STANDARD = -std=gnu++20
OPT = -O2
LIBDAISY_DIR = libs/libDaisy
SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
# The main firmware's bootloader, so the two can be flashed in turn without reinstalling it.
APP_TYPE = BOOT_SRAM
LDSCRIPT = make/STM32H750IB_sram_app.lds
# Set before libDaisy's Makefile, whose plain BUILD_DIR = build an override
# beats; its rules expand the directory as they are read.
override BUILD_DIR := $(HWTEST_DIR)
include $(SYSTEM_FILES_DIR)/Makefile
include make/warnings.mk
CPPFLAGS += $(FIRMWARE_WARNINGS)


$(OBJECTS): make/hwtest.mk
$(BUILD_DIR)/$(TARGET).elf: make/hwtest.mk $(LIBDAISY_DIR)/build/libdaisy.a
