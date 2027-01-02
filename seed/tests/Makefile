.DEFAULT_GOAL := test
NAM_DIR = libs/NeuralAmpModelerCore
include make/models.mk
include make/warnings.mk
include tests/a2.mk
FLAGS = -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(WARNINGS)
SHARED = ../touchscreen
INCLUDES = -Isrc -Itests -Ibuild/generated -I$(SHARED)/firmware/main/seed_link_proto -I$(SHARED)/seed-dsp -DSLP_RX_TUNER
OBJ = build/tests/obj
ENGINE_DIGESTS = tests/engine_digests.txt

# To add a test, put its name in a list and its sources below. The compiler tracks the headers.
TESTS = nam_processor_test cab_filter_test output_controls_test board_test capture_test hwtest_firmware_test amp_selection_test control_loop_test
MODEL_TESTS = nam_audio_test engine_digest_test a2_test

AUDIO_PATH_SOURCES = src/audio/nam_audio.cpp src/audio/cab_filter.cpp src/audio/output_controls.cpp src/models/amp_models.cpp src/models/a2_lite.cpp src/audio/nam_processor.cpp
nam_processor_test_SOURCES = src/audio/nam_processor.cpp
cab_filter_test_SOURCES = src/audio/cab_filter.cpp
output_controls_test_SOURCES = src/audio/output_controls.cpp
amp_selection_test_SOURCES = src/amp_selection.cpp
LINK_DIR = $(SHARED)/firmware/main/seed_link_proto
control_loop_test_SOURCES = src/main.cpp src/amp_selection.cpp src/usb_console.cpp src/diagnostics.cpp src/usb_log.cpp src/link/touchscreen_link.cpp $(LINK_DIR)/seed_link_proto.c $(LINK_DIR)/slp_receiver.c $(SHARED)/seed-dsp/effects.cpp $(SHARED)/seed-dsp/tuner.cpp
nam_audio_test_SOURCES = $(AUDIO_PATH_SOURCES)
engine_digest_test_SOURCES = $(AUDIO_PATH_SOURCES)
a2_test_SOURCES = src/models/a2_lite.cpp src/models/amp_models.cpp src/audio/nam_processor.cpp

nam_audio_test_ARGUMENTS = $(A2_REFERENCES)
engine_digest_test_ARGUMENTS = $(ENGINE_DIGESTS)
a2_test_ARGUMENTS = $(A2_REFERENCES)

# Multiply-add fusion would make the bits depend on the compiler.
engine_digest_test_OBJ = $(OBJ)-digest
$(OBJ)-digest/%: FLAGS += -ffp-contract=off

# The fake libDaisy, and names for what the linker script and startup code provide on the board.
control_loop_test_OBJ = $(OBJ)-control-loop
$(OBJ)-control-loop/%: INCLUDES += -Itests/fakes
$(OBJ)-control-loop/src/main.cpp.o: INCLUDES += -Dmain=FirmwareMain -D_ssram1_bss=dma_bss -D_esram1_bss=dma_bss

objects = $(patsubst %,$(or $($(1)_OBJ),$(OBJ))/%.o,$(patsubst $(SHARED)/%,touchscreen/%,tests/$(1).cpp $($(1)_SOURCES)))
OBJECTS = $(sort $(foreach test,$(TESTS) $(MODEL_TESTS),$(call objects,$(test))))
COMPILE = $(FLAGS) $(INCLUDES) -MMD -MP -c $< -o $@

define OBJECT_RULES
$(1)/%.cpp.o: %.cpp tests/Makefile
	@mkdir -p $$(@D)
	$$(CXX) -std=c++20 $$(COMPILE)
$(1)/touchscreen/%.cpp.o: $(SHARED)/%.cpp tests/Makefile
	@mkdir -p $$(@D)
	$$(CXX) -std=c++20 $$(COMPILE)
$(1)/touchscreen/%.c.o: $(SHARED)/%.c tests/Makefile
	@mkdir -p $$(@D)
	$$(CC) $$(COMPILE)
$(1)/src/models/amp_models.cpp.o: | $(A2_HEADER)
endef
$(foreach dir,$(OBJ) $(OBJ)-digest $(OBJ)-control-loop,$(eval $(call OBJECT_RULES,$(dir))))

define TEST_RULES
build/tests/$(1): $(call objects,$(1))
	$$(CXX) $$(FLAGS) $$^ -o $$@
.PHONY: run-$(1)
run-$(1): build/tests/$(1) $($(1)_ARGUMENTS)
	./build/tests/$(1) $($(1)_ARGUMENTS)
endef
$(foreach test,$(TESTS) $(MODEL_TESTS),$(eval $(call TEST_RULES,$(test))))

# The models are downloaded locally and never committed. Without them, run only the tests that do
# not need them.
MISSING_MODELS = $(filter-out $(wildcard $(A2_MODELS)),$(A2_MODELS))

.PHONY: test run-python-tests
ifeq ($(MISSING_MODELS),)
test: $(addprefix run-,$(TESTS) $(MODEL_TESTS)) run-python-tests
	python3 -B tests/test_convert_a2.py
else
test: $(addprefix run-,$(TESTS)) run-python-tests
	@echo 'Skipped the A2-Lite, engine digest and converter tests; missing $(MISSING_MODELS).' >&2
	@echo 'Run make download-models to enable them.' >&2
endif

run-python-tests:
	python3 -B tests/test_check_patterns.py
	python3 -B tests/test_shared_lists.py

.PHONY: update-engine-digests
update-engine-digests: build/tests/engine_digest_test
	./build/tests/engine_digest_test $(ENGINE_DIGESTS) --update

-include $(OBJECTS:.o=.d)
