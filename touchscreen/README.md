# Multi-FX Console UI — Waveshare ESP32-S3 7" (1024x600)

One-page touchscreen UI for a multi-effects unit: a reorderable effects chain,
a per-effect knob panel, and a single shared vertical slider that's the only
way any value ever gets adjusted (no dragging knobs directly — that was the
sponsor's #1 requirement).

An interactive browser prototype of the design lives in `preview/index.html`
(a single self-contained file — open it in a browser, or drag the `preview`
folder onto Netlify to host it). Try: tap a knob to open the slider, tap a
chip once to select it and again to toggle bypass, and drag a chip to reorder
the chain.

## The two interactions the sponsor asked for

1. **The multipurpose slider.** Tapping any knob never adjusts it directly —
   it opens one shared vertical slider, pre-loaded with that knob's label,
   color, and current value. Drag it, tap its track, or use the +/- buttons;
   tap anywhere outside the card (or the × button) to dismiss it. One
   component, reused for every knob on every effect.
2. **Tap-to-cycle effects, no separate bypass buttons.** Tapping a chip that
   isn't open just selects it and opens its panel. Tapping the *already
   open* chip toggles it between on and bypassed. Drag a chip (past a small
   move threshold, so it doesn't fight with a tap) to reorder the chain —
   the effect keeps its on/bypass state wherever it lands.

## Why two implementations of the same screen

LVGL Editor's XML format is great for laying out and restyling widgets
visually, but the actual behavior you asked for — a tap that means
different things depending on what's already selected, live drag-reordering,
one popup that retargets itself to whatever was tapped — is exactly the kind
of thing LVGL Pro's own docs say to write as plain C event callbacks on top
of the exported structure, not in XML. So:

- **`lvgl_pro/`** is what you'd open in the LVGL Editor to tweak colors,
  spacing, and fonts visually, and to export fresh C for the *static*
  structure. It's commented wherever a widget's real behavior lives in C
  instead.
- **`firmware/main/ui/`** is hand-written LVGL v9 C that already implements
  all of the interaction logic end to end. It's the one to actually build
  and flash; treat the XML as the visual-editing front end for it, not as a
  separate parallel version.

The XML was written from LVGL's published docs and never opened in the Editor, so a tag name may
need fixing there. Trust the C first.

## Building

From an **ESP-IDF 5.5 PowerShell** (Start menu), or a normal PowerShell after
running `C:\Espressiframeworks\esp-idf-v5.5.5\export.ps1`:

```
cd firmware
idf.py build
idf.py -p COMx flash
```

Use the board's **"USB"** Type-C port (native USB; Device Manager shows "USB Serial Device").
The console and the `DIAG` line are there too. The "USB TO UART" port carries the link to the
Daisy Seed (or to the simulated Seed on a PC), depending on the UART switch SW1. Read the console without the interactive monitor:

```
python tools/capture_log.py --port COMx --seconds 30 --out logs/run.txt
```

Board config (`board_init.c`, `io_expander.c`, `sdkconfig.defaults`) matches
Waveshare's official ESP-IDF example for the ESP32-S3-Touch-LCD-7B
(github.com/waveshareteam/ESP32-S3-Touch-LCD-7B, `17_lvgl_v9_demo`): pins, RGB
timings, GT911 reset sequence, IO expander at 0x24 (backlight PWM + battery ADC).

Host tests: `bash tools/run_host_tests.sh` on macOS and Linux, or
`powershell -File tools\run_host_tests.ps1` on Windows (needs Visual Studio Build Tools).

## The Daisy Seed link

The touchscreen drives the Seed over a UART, and the Seed reports its DSP load, active model and IN/OUT
peaks back. The protocol is specified in `firmware/main/seed_link_proto/seed_link_proto.h`. TONE3000 A2
amp profiles on the microSD card (`/nam/*.nam`) are converted on the ESP32 and uploaded to the Seed.
`python tools/lab_day.py` prints the wiring and checks the link.

## Tuner

**Tuner** in the bottom bar appears when the Seed has one. The Seed finds the pitch
(`seed-dsp/tuner.h`) and the touchscreen shows it: green within 3 cents, amber within 15, red beyond.

![In tune](docs/images/tuner_in_tune.png)
![Sharp](docs/images/tuner_sharp.png)

## Test Mode

Menu → Test Mode on the device shows live readings (firmware build ID, per-core CPU load,
heap, PSRAM, chip temperature, battery voltage and its 10 s range, backlight, panel refresh
rate, UI frame time and tap-to-frame latency, a touch test with an alignment ring, colour
bars) and the SEED3 link: connection, packet counts, link errors, round-trip time (Ping SEED),
the Seed's firmware, sample rate, DSP load, model and meters. The firmware also prints one
`DIAG {json}` line per second on the native USB port; the preview's Test Mode reads those over
Web Serial (Chrome/Edge). Nothing is simulated: with no Seed the panel says "Not connected", and
values from the simulated Seed (`tools/mock_seed.py`) are labelled MOCK.
