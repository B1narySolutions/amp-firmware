# Which board the firmware is for: rev2, the separate audio board, or combined, amp-hardware's
# combined-board. The rev 2 images keep the paths they had before there was a choice.
BOARDS = rev2 combined
BOARD ?= rev2
ifeq ($(filter $(BOARD),$(BOARDS)),)
$(error BOARD=$(BOARD) isn't one of: $(BOARDS))
endif

FIRMWARE_DIR_rev2 = build
HWTEST_DIR_rev2 = build/hwtest-fw
FIRMWARE_DIR_combined = build/combined
HWTEST_DIR_combined = build/hwtest-fw-combined
FIRMWARE_DIR = $(FIRMWARE_DIR_$(BOARD))
HWTEST_DIR = $(HWTEST_DIR_$(BOARD))
