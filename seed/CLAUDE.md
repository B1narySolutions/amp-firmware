# CLAUDE.md

Neural amp modeling firmware for the Daisy Seed (STM32H750, Cortex-M7 at 480 MHz). It has 1000 us to
process each 48-sample block at 48 kHz. Run everything from `seed/`.

- `make help` lists the commands. `make check` is everything CI runs: run it before calling a change
  done.
- One host test: `make -f tests/Makefile build/tests/board_test && ./build/tests/board_test`. The
  A2-Lite comparison with upstream NAM: `make -f tests/Makefile test-a2`.
- `tests/control_loop_test.cpp` runs the real `main.cpp`, link, console and diagnostics with the
  hardware faked (`tests/fakes/`).
- Without the downloaded models, `make test` skips the engine's tests and says so.

## Where things are

Headers say which thread may call what, where it matters.

- `src/main.cpp`: startup, and the main loop that applies every request.
- `src/audio_engine.h`: the audio callback, pausing it to change the model, and the board's outputs.
- `src/amp_selection.h`: which amp, uploaded profile or bypass runs, and when to load it.
- `src/usb_console.h`: USB serial bench commands. `src/diagnostics.h`: callback timing, allocation
  guard, and 1 Hz status / profile reporting. `src/usb_log.h`: how either of them prints.
- `src/status.h`: every reading the USB status line and the touchscreen show.
- `src/link/`: the touchscreen's messages. `src/board/`: the boards. `rev2.h` has the pins both
  share, and `board_io.h` is what differs, chosen with `BOARD=rev2` (the default) or `BOARD=combined`.
- `src/audio/nam_audio.h`: the amp's signal path. `src/models/a2_lite.h`: the engine, where the time
  goes.
- `models/amps.json`: the list of amps. The build or `make test` fails if `AmpId`, the engine's shape
  or the touchscreen's amp list disagrees with it.

## What the checks can't decide

- `make update-engine-digests` and raising a budget in `make/size_limits.json` are only for changes
  meant to alter the output or the size. Say why in the commit.
- The digests cover the host build. The firmware's compiler fuses multiply-adds, so its bits differ.
- Read `docs/performance.md` before optimizing: it has the experiments already rejected. Add a row
  for anything you measure. Only the status line of a normal (not `PROFILE=1`) build on a real Seed
  counts as a measurement, because code placement alone moves it by a few microseconds.
- Give any new processing path the `tests/allocation_guard.h` assert.
