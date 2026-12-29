.DEFAULT_GOAL := test
NAM_DIR = libs/NeuralAmpModelerCore
include make/models.mk
TEST_BIN = build/tests/nam_processor_test
CAB_TEST_BIN = build/tests/cab_filter_test
CONTROLS_TEST_BIN = build/tests/output_controls_test
BOARD_TEST_BIN = build/tests/board_test
CAPTURE_TEST_BIN = build/tests/capture_test
SELECTION_TEST_BIN = build/tests/amp_selection_test
SOURCES = tests/nam_processor_test.cpp src/audio/nam_processor.cpp
include make/warnings.mk
FLAGS = -std=c++20 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer $(WARNINGS)
INCLUDES = -Isrc -Itests
include tests/a2.mk

# Multiply-add fusion would make the bits depend on the compiler.
DIGEST_TEST_BIN = build/tests/engine_digest_test
ENGINE_DIGESTS = tests/engine_digests.txt
AUDIO_PATH_SOURCES = src/audio/nam_audio.cpp src/audio/cab_filter.cpp src/audio/output_controls.cpp src/models/amp_models.cpp src/models/a2_lite.cpp src/audio/nam_processor.cpp

# The models are downloaded locally and never committed. Without them, run only the tests that do
# not need them.
MISSING_MODELS = $(filter-out $(wildcard $(A2_MODELS)),$(A2_MODELS))

.PHONY: test
ifeq ($(MISSING_MODELS),)
test: $(TEST_BIN) $(CAB_TEST_BIN) $(CONTROLS_TEST_BIN) $(BOARD_TEST_BIN) $(CAPTURE_TEST_BIN) $(SELECTION_TEST_BIN) build/tests/nam_audio_test $(DIGEST_TEST_BIN) test-a2
	./$(TEST_BIN)
	./$(CAB_TEST_BIN)
	./$(CONTROLS_TEST_BIN)
	./$(BOARD_TEST_BIN)
	./$(CAPTURE_TEST_BIN)
	./$(SELECTION_TEST_BIN)
	./build/tests/nam_audio_test $(A2_REFERENCES)
	./$(DIGEST_TEST_BIN) $(ENGINE_DIGESTS)
	python3 -B tests/test_convert_a2.py
	python3 -B tests/test_check_patterns.py
	python3 -B tests/test_shared_lists.py
else
test: $(TEST_BIN) $(CAB_TEST_BIN) $(CONTROLS_TEST_BIN) $(BOARD_TEST_BIN) $(CAPTURE_TEST_BIN) $(SELECTION_TEST_BIN)
	./$(TEST_BIN)
	./$(CAB_TEST_BIN)
	./$(CONTROLS_TEST_BIN)
	./$(BOARD_TEST_BIN)
	./$(CAPTURE_TEST_BIN)
	./$(SELECTION_TEST_BIN)
	python3 -B tests/test_check_patterns.py
	python3 -B tests/test_shared_lists.py
	@echo 'Skipped the A2-Lite, engine digest and converter tests; missing $(MISSING_MODELS).' >&2
	@echo 'Run make download-models to enable them.' >&2
endif

$(TEST_BIN): $(SOURCES) src/audio/nam_processor.h src/models/amp_model.h tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -Ibuild/generated $(INCLUDES) $(SOURCES) -o $@

$(CAB_TEST_BIN): tests/cab_filter_test.cpp tests/audio_stimulus.h tests/allocation_guard.h src/audio/cab_filter.cpp src/audio/cab_filter.h src/audio/audio_format.h src/audio/constexpr_math.h tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(INCLUDES) tests/cab_filter_test.cpp src/audio/cab_filter.cpp -o $@

$(CONTROLS_TEST_BIN): tests/output_controls_test.cpp tests/audio_stimulus.h tests/allocation_guard.h src/audio/output_controls.cpp src/audio/output_controls.h src/audio/audio_format.h src/audio/constexpr_math.h tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(INCLUDES) tests/output_controls_test.cpp src/audio/output_controls.cpp -o $@

$(BOARD_TEST_BIN): tests/board_test.cpp tests/allocation_guard.h src/board/supply_gate.h src/board/debounce.h src/board/output_stage.h src/board/battery_sense.h src/board/headphone_amp.h src/board/speaker_amp.h src/board/speaker_level.h src/audio/constexpr_math.h src/audio/aux_input.h src/audio/audio_format.h tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(INCLUDES) tests/board_test.cpp -o $@

$(CAPTURE_TEST_BIN): tests/capture_test.cpp tests/allocation_guard.h src/hwtest/capture.h src/board/supply_gate.h tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(INCLUDES) tests/capture_test.cpp -o $@

$(SELECTION_TEST_BIN): tests/amp_selection_test.cpp src/amp_selection.cpp src/amp_selection.h src/models/amp_models.h src/models/amp_model.h tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) $(INCLUDES) tests/amp_selection_test.cpp src/amp_selection.cpp -o $@

$(DIGEST_TEST_BIN): tests/engine_digest_test.cpp $(AUDIO_PATH_SOURCES) $(wildcard src/audio/*.h src/models/*.h) $(A2_HEADER) tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -ffp-contract=off -Ibuild/generated $(INCLUDES) tests/engine_digest_test.cpp $(AUDIO_PATH_SOURCES) -o $@

.PHONY: update-engine-digests
update-engine-digests: $(DIGEST_TEST_BIN)
	./$(DIGEST_TEST_BIN) $(ENGINE_DIGESTS) --update

build/tests/nam_audio_test: tests/nam_audio_test.cpp tests/audio_stimulus.h tests/allocation_guard.h \
  src/audio/nam_audio.cpp src/audio/nam_audio.h src/audio/cab_filter.cpp src/audio/cab_filter.h src/audio/audio_format.h src/audio/constexpr_math.h src/audio/output_controls.cpp src/audio/output_controls.h src/models/a2_lite.cpp src/models/a2_lite.h src/models/amp_model.h \
  src/models/amp_models.cpp src/models/amp_models.h src/audio/nam_processor.cpp src/audio/nam_processor.h \
  $(A2_HEADER) tests/Makefile
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -Ibuild/generated $(INCLUDES) tests/nam_audio_test.cpp \
	  src/audio/nam_audio.cpp src/audio/cab_filter.cpp src/audio/output_controls.cpp src/models/amp_models.cpp src/models/a2_lite.cpp src/audio/nam_processor.cpp -o $@
