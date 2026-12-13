#!/bin/bash
# Builds and runs the host tests on macOS or Linux, with clang + AddressSanitizer/UBSan: the unit
# tests (tests/host), the wire format, the Python tools and the generated headers. The counterpart of
# run_host_tests.ps1. Needs cmake, clang and python3.
#   bash tools/run_host_tests.sh [--examples]   (--examples prints one encoded frame per message)
# Also builds build/host/seed_sim, the Seed's receiver on a serial port:
#   build/host/seed_sim /dev/cu.usbmodemXXXX 60
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/host"

cmake -S "$root/tests/host" -B "$build" -DCMAKE_C_COMPILER=clang -DCMAKE_BUILD_TYPE=Debug >/dev/null
cmake --build "$build"
if [[ "${1:-}" == "--examples" ]]; then
    exec "$build/slp_examples"
fi
"$build/host_tests"
python3 -B "$root/tools/test_slp_py.py"
python3 -B "$root/tools/test_capture_log.py"
python3 -B "$root/tools/gen_params.py" --check
python3 -B "$root/tools/gen_nam_expected.py" --check
# The .nam converter against convert_a2.py, if tools/golden_pack.py has downloaded the models.
if [[ -d "$root/models/download" ]]; then
    python3 -B "$root/tools/nam_diff_test.py" | tail -n 1
else
    echo 'Skipped the .nam converter comparison; run python3 tools/golden_pack.py to enable it.' >&2
fi
