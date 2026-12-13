# CLAUDE.md

Neural amp modeling firmware for the Daisy Seed (STM32H750, Cortex-M7 at 480 MHz). It has 1000 us to
process each 48-sample block at 48 kHz. Run everything from `seed/`.

- `make help` lists the commands. `make check` is everything CI runs: run it before calling a change
  done.
- One host test: `make -f tests/Makefile build/tests/board_test && ./build/tests/board_test`. The
  A2-Lite comparison with upstream NAM: `make -f tests/Makefile test-a2`.
- Without the downloaded models, `make test` skips the engine's tests and says so.

## Where things are

Each header says what its module does and which thread may call it.

- `src/main.cpp`: hardware setup, the audio callback, and the main loop that applies every request.
- `src/link/`: the touchscreen's messages. `src/board/`: the rev 2 audio board.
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

## Code comments

This code is presented and open-sourced, so write for a reader seeing it cold:

- Split a function into steps with blank lines, each with a one-line comment saying what it does:
  about one comment line per three or four lines of code.
- Keep comments that explain why: a measured trade-off, a hardware constraint, an ownership rule.
- Don't restate the code or the function's name.
- Check precise claims ("only when…", "never…") against the code, including bypass and failure
  paths. This is where comments have gone wrong.
- For a change meant to touch only comments, run `make check-comment-only`.
