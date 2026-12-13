# Checks for the whole repository. Each firmware builds from its own folder: make help in seed/, and
# idf.py in touchscreen/firmware/.
.DEFAULT_GOAL := help
.PHONY: check check-docs check-seed check-touchscreen build-touchscreen help

check: check-docs check-touchscreen build-touchscreen check-seed ## Run everything CI runs.

check-docs: ## Fail if a document or comment names a file or make target that doesn't exist.
	python3 -B scripts/check_docs.py

check-seed: ## Build and test the Seed firmware (make check in seed/).
	$(MAKE) -C seed check

check-touchscreen: ## Test the link protocol, the touchscreen's tools, and the effects and tuner.
	bash touchscreen/tools/run_host_tests.sh
	bash touchscreen/seed-dsp/test.sh

build-touchscreen: ## Build the ESP32-S3 firmware. Skipped, with a warning, without ESP-IDF.
	@if command -v idf.py >/dev/null; then cd touchscreen/firmware && idf.py build; \
	else echo 'WARNING: skipped the touchscreen build; source ESP-IDF 5.5.5 export.sh to enable it.' >&2; fi

help: ## List these commands.
	@awk -F ':.*## ' '/^[a-z0-9-]+:.*## / { printf "make %-20s %s\n", $$1, $$2 }' $(firstword $(MAKEFILE_LIST))
