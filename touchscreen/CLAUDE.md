# CLAUDE.md

The amp's touchscreen UI, on a Waveshare ESP32-S3-Touch-LCD-7B (ESP-IDF 5.5.5, LVGL 9). The audio
runs on the Daisy Seed in `../seed`; this board sends it the settings and shows what it reports.

- Host tests: `bash tools/run_host_tests.sh` and `bash seed-dsp/test.sh` (`make check-touchscreen`
  from the repository root runs both).
- Firmware: `idf.py build` in `firmware/`. `firmware/sdkconfig` is Git-ignored: delete it after
  changing `firmware/sdkconfig.defaults`.
- On the board: `python tools/capture_log.py` records the console and fails if memory, the display
  or the link is unhealthy. `python tools/lab_day.py` prints the wiring and checks the link to a real
  Seed. Both need ESP-IDF's Python, which has pyserial. Start the capture before asking someone to
  touch the board.

## Where things are

- `firmware/main/rig/rig_state.h`: the one copy of the audio state. Every change goes through it.
- `firmware/main/seed_link_proto/seed_link_proto.h`: the link protocol's specification.
- `firmware/main/seed_link.c`: the ESP32's end of the link. `../seed/src/link/` is the Seed's.
- `firmware/main/ui/`: the screens. `ui_effects_data.c` defines the effects and their knobs.
- `seed-dsp/`: the effects and tuner the Seed runs, and the amp controls it doesn't run yet.
- `tools/mock_seed.py` and `tests/host/seed_sim.c`: two stand-ins for the Seed on a computer's serial
  port, through the "USB TO UART" port with switch SW1 on UART1. A real Seed needs SW1 on UART2.

## The sponsor's rules

- A knob is never dragged. Tapping it opens the one vertical slider; tapping outside closes it.
- An effect chip's first tap opens its panel. Each tap after that switches it on or off.
- Effects can be reordered, but the cabinet stays last.
- Nothing on screen is made up: every value is a real reading or says it isn't connected, and
  anything from a simulated Seed is labelled MOCK.

## Working with jasm4916

They run their own commits and pushes. Don't commit for them unless they ask, and never push.
