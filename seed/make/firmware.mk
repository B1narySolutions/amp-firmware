include make/board.mk
TARGET = passthrough
CPP_SOURCES = src/main.cpp src/amp_selection.cpp src/audio_engine.cpp src/usb_console.cpp src/diagnostics.cpp src/usb_log.cpp src/link/touchscreen_link.cpp src/link/link_uart.cpp src/board/board_io_$(BOARD).cpp src/audio/nam_processor.cpp src/audio/nam_audio.cpp src/audio/cab_filter.cpp src/audio/output_controls.cpp src/models/amp_models.cpp src/models/a2_lite.cpp
C_INCLUDES = -Isrc -Ibuild/generated
CPP_STANDARD = -std=gnu++20
OPT = -O3
LIBDAISY_DIR = libs/libDaisy
SYSTEM_FILES_DIR = $(LIBDAISY_DIR)/core
# The firmware is too big for the 128 KB internal flash, so it runs under the Daisy bootloader: the
# app lives in the QSPI flash and the bootloader copies it into the AXI SRAM at power-up
# (scripts/flash_boot.sh installs the bootloader and flashes the app).
APP_TYPE = BOOT_SRAM
LDSCRIPT = make/STM32H750IB_sram_app.lds
SLP_DIR = ../touchscreen/firmware/main/seed_link_proto
C_SOURCES += $(SLP_DIR)/seed_link_proto.c $(SLP_DIR)/slp_receiver.c
C_INCLUDES += -I$(SLP_DIR)
FX_DIR = ../touchscreen/seed-dsp
CPP_SOURCES += $(FX_DIR)/effects.cpp $(FX_DIR)/tuner.cpp
C_INCLUDES += -I$(FX_DIR)
# Changes the receiver's config struct, so C and C++ must both see it.
C_DEFS += -DSLP_RX_TUNER
# Set before libDaisy's Makefile, whose plain BUILD_DIR = build an override beats.
override BUILD_DIR := $(FIRMWARE_DIR)
include $(SYSTEM_FILES_DIR)/Makefile

# LoadAmpModel catches a failed load so audio still starts in bypass.
# That never covers running out of heap: newlib-nano's libstdc++ is
# built without exceptions, so operator new (diagnostics.cpp) aborts.
CPPFLAGS += -fexceptions
include make/warnings.mk
CPPFLAGS += $(FIRMWARE_WARNINGS)
# nano.specs memcpy and memset copy one byte per iteration. Keep GCC from
# turning A2-Lite's per-call weight copies and per-block fills into calls
# to them; plain loops compile to word loads and stores.
$(BUILD_DIR)/a2_lite.o: CPPFLAGS += -fno-tree-loop-distribute-patterns
# libDaisy's flags include -fno-move-loop-invariants, which leaves A2-Lite's
# 0.01 slope being reloaded for every frame. Let GCC load it once per layer.
$(BUILD_DIR)/a2_lite.o: CPPFLAGS += -fmove-loop-invariants

# The stamp changes only when PROFILE does, and rebuilds the objects then.
PROFILE_STAMP = $(BUILD_DIR)/profile.stamp
$(shell mkdir -p $(BUILD_DIR); echo '$(PROFILE)' | cmp -s - $(PROFILE_STAMP) || echo '$(PROFILE)' > $(PROFILE_STAMP))
ifdef PROFILE
CPPFLAGS += -DA2_LITE_PROFILE
endif
include make/models.mk


# Used in dry-run mode to generate clangd commands without requiring a link.
.PHONY: compile-objects
compile-objects: $(OBJECTS)

$(OBJECTS): make/firmware.mk $(PROFILE_STAMP)
$(BUILD_DIR)/amp_models.o: $(A2_HEADER)
$(BUILD_DIR)/$(TARGET).elf: make/firmware.mk $(LIBDAISY_DIR)/build/libdaisy.a
