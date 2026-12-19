.DEFAULT_GOAL := build
JOBS ?= 4

.PHONY: install download-models build model upload program-dfu monitor format format-check clang-format-version check check-patterns check-size check-comment-only update-engine-digests compiledb test viz viz-docs viz-report hwtest hwtest-build hwtest-upload hwtest-sim clean help
install: ## Install the ARM toolchain and dfu-util, and fetch pinned libDaisy and NAM Core into libs/.
	bash scripts/install.sh

download-models: ## Download the amp models in models/amps.json to models/local/ (Git-ignored).
	bash scripts/download_models.sh

build: ## Build libDaisy and the firmware, with every amp model embedded (the default).
	@command -v arm-none-eabi-g++ >/dev/null || { echo 'Missing ARM compiler; run make install.'; exit 1; }
	@test -f libs/libDaisy/core/Makefile || { echo 'Run make install first.'; exit 1; }
	$(MAKE) -C libs/libDaisy -j$(JOBS) OPT=-Os
	$(MAKE) -f make/firmware.mk all

# The running firmware enters the bootloader itself (else BOOT + RESET).
upload: build ## Build and flash through the Daisy bootloader (PORT=... picks a port; PROFILE=1 adds cycle counts).
	@command -v dfu-util >/dev/null || { echo 'Run make install first.'; exit 1; }
	SEED_PORT="$(PORT)" bash scripts/flash_boot.sh build/passthrough.bin

program-dfu: upload

monitor: ## Open the USB serial monitor (PORT=... picks a port).
	@bash scripts/monitor.sh "$(PORT)"

test: ## Run the host tests with ASan and UBSan, including the comparison with upstream NAM.
	@test -f libs/NeuralAmpModelerCore/Dependencies/eigen/Eigen/Core || { echo 'Missing NAM Core (the test reference); run make install.'; exit 1; }
	$(MAKE) -f tests/Makefile test

update-engine-digests: ## Accept the engine's current output bits as the reference, for a change meant to alter them.
	$(MAKE) -f tests/Makefile update-engine-digests

viz: ## Render the presentation figures to build/viz/.
	@test -f libs/NeuralAmpModelerCore/Dependencies/eigen/Eigen/Core || { echo 'Missing NAM Core (the accuracy reference); run make install.'; exit 1; }
	$(MAKE) -f viz/viz.mk viz

# The stats slide stays in build/viz/ only: its speedup is measured against our own first engine,
# which means little outside the project's presentations.
README_FIGURES = accuracy accuracy_over_time amp_frequency_response amp_gain_curve amp_drive_waveforms amp_harmonics cab_response cab_amp_response cab_spectrum cab_waveform
viz-docs: viz ## Render the figures and copy the README's to docs/images/.
	@mkdir -p docs/images
	cp $(addprefix build/viz/,$(addsuffix .png,$(README_FIGURES))) docs/images/

viz-report: ## Render light, print-sized figures for the written report to build/viz/report/.
	@test -f libs/NeuralAmpModelerCore/Dependencies/eigen/Eigen/Core || { echo 'Missing NAM Core (the accuracy reference); run make install.'; exit 1; }
	$(MAKE) -f viz/viz.mk viz-report

HWTEST_VENV_STAMP = .venv/.hwtest-requirements-installed
$(HWTEST_VENV_STAMP): hwtest/requirements.txt
	python3 -m venv .venv
	.venv/bin/python -m pip install --quiet -r hwtest/requirements.txt
	@touch $@

# The test firmware is for the rev 1 audio board. It plays without checking that +5V is up, which on
# a rev 2 board powered from USB drives the unpowered headphone amp past its rating.
REQUIRE_REV1 = @test "$(BOARD)" = rev1 || { echo 'The hardware tests are only for the rev 1 audio board and can damage a rev 2. Add BOARD=rev1 if that is what is connected.' >&2; exit 1; }

hwtest-build:
	@command -v arm-none-eabi-g++ >/dev/null || { echo 'Missing ARM compiler; run make install.'; exit 1; }
	@test -f libs/libDaisy/core/Makefile || { echo 'Run make install first.'; exit 1; }
	$(MAKE) -C libs/libDaisy -j$(JOBS) OPT=-Os
	$(MAKE) -f make/hwtest.mk all

hwtest-upload: hwtest-build ## Flash only the hardware test firmware (BOARD=rev1).
	$(REQUIRE_REV1)
	@command -v dfu-util >/dev/null || { echo 'Run make install first.'; exit 1; }
	SEED_PORT="$(PORT)" bash scripts/flash_boot.sh build/hwtest-fw/hwtest.bin

hwtest: $(HWTEST_VENV_STAMP) ## Measure a rev 1 board through a loopback cable (BOARD=rev1; docs/hardware-tests.md).
	$(REQUIRE_REV1)
	.venv/bin/python -B hwtest/run.py $(HWTEST_ARGS)

hwtest-sim: $(HWTEST_VENV_STAMP) ## Run the hardware test suite against a simulated loopback, with no board.
	.venv/bin/python -B hwtest/test_hwtest.py

model: ## Convert the downloaded models to the embedded header.
	$(MAKE) -f make/firmware.mk build/generated/embedded_a2_data.h

compiledb: model ## Generate compile_commands.json for clangd.
	@command -v compiledb >/dev/null || { echo 'Missing compiledb; install it with brew install compiledb or pip install compiledb.'; exit 1; }
	@command -v arm-none-eabi-g++ >/dev/null || { echo 'Missing ARM compiler; run make install.'; exit 1; }
	@test -f libs/libDaisy/core/Makefile || { echo 'Run make install first.'; exit 1; }
	compiledb -n -f make -B -f make/firmware.mk compile-objects GCC_PATH="$$(dirname "$$(command -v arm-none-eabi-g++)")"
	cd libs/libDaisy && compiledb -n -o ../../compile_commands.json make -B OPT=-Os GCC_PATH="$$(dirname "$$(command -v arm-none-eabi-g++)")"

FORMAT_SOURCES = find src tests -type f \( -name '*.c' -o -name '*.cpp' -o -name '*.h' -o -name '*.hpp' \)
# CI installs this clang-format from PyPI. Other versions can wrap lines differently.
CLANG_FORMAT_VERSION = 23.1.3

clang-format-version:
	@echo $(CLANG_FORMAT_VERSION)

format: ## Format the C and C++ under src/ and tests/.
	@command -v clang-format >/dev/null || { echo 'Missing clang-format; install it with brew install clang-format or your package manager.'; exit 1; }
	$(FORMAT_SOURCES) -exec clang-format -i --style=file {} +

format-check: ## Fail if any of it is unformatted.
	@command -v clang-format >/dev/null || { echo 'Missing clang-format; install it with brew install clang-format or your package manager.'; exit 1; }
	@clang-format --version | grep -q ' $(CLANG_FORMAT_VERSION)' || echo 'Note: CI uses clang-format $(CLANG_FORMAT_VERSION); yours may format differently.' >&2
	$(FORMAT_SOURCES) -exec clang-format --dry-run -Werror --style=file {} +

check-patterns: ## Fail on banned code patterns and on model weights in Git.
	python3 -B scripts/check_patterns.py

check-size: ## Hold both firmware images to make/size_limits.json.
	python3 -B scripts/check_size.py

BASE ?= origin/main
check-comment-only: ## Fail unless both firmware images are byte-identical to BASE's (default origin/main).
	bash scripts/check_comment_only.sh $(BASE)

check: build hwtest-build check-size test format-check check-patterns hwtest-sim ## Run everything CI runs on the Seed. Do this before calling a change done.

clean: ## Remove build outputs, but not the models or libs/.
	rm -rf build
	@if test -f libs/libDaisy/Makefile; then $(MAKE) -C libs/libDaisy clean; fi

help: ## List these commands.
	@awk -F ':.*## ' '/^[a-z0-9-]+:.*## / { printf "make %-22s %s\n", $$1, $$2 }' $(firstword $(MAKEFILE_LIST))
