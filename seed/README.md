# NAM Seed3

Neural amp modeling on the Daisy Seed3 using libDaisy, with five A2-Lite models:
Fender '65 Twin Reverb, Vox AC30 Chimey, Marshall JCM800 (gain 5),
Fender '65 Princeton Reverb (edge of breakup, SM57), and Randall Satan 50
(Ola Englund's, mic'd center).

This firmware is one part of a capstone project, a portable touchscreen practice
guitar amp. The hardware it runs on is the carrier board in
[seed3-carrier-board](https://github.com/B1narySolutions/seed3-carrier-board).
Each repository keeps its own documentation alongside the work.

## Setup

On macOS, install [Homebrew](https://brew.sh) and Apple's Command Line Tools
(`xcode-select --install`). On Ubuntu the installer uses `apt-get`, and on Arch
it uses `pacman`; either way it requests `sudo` access when needed. Run from
`seed/`:

```sh
bash scripts/install.sh
bash scripts/download_models.sh
make
```

`make install` runs the same installer, and `make download-models` runs the
download script. It installs the ARM compiler and DFU
uploader, then fetches pinned versions of libDaisy and NAM Core. The download script saves the five
Tone3000 models to Git-ignored `models/local/`. The build embeds their weights
in the firmware. On Linux, the installer also installs the build and download
prerequisites, including the ARM C/C++ libraries, Python 3 and `screen`, and adds
a udev rule so `make upload` and `make monitor` can reach the Seed without root.

## Touchscreen, effects and tuner

The firmware also runs the link to the touchscreen in `../touchscreen`: amp select (including SD amp
profiles the touchscreen uploads), bypass, master volume and mute, the DSP load and the meters. It runs
the six effects the touchscreen's UI drives (`../touchscreen/seed-dsp/effects`: gate, compressor and
drive before the amp, chorus, delay and reverb after it) and its tuner page
(`../touchscreen/seed-dsp/tuner`). The protocol code is the touchscreen's own
`../touchscreen/firmware/main/seed_link_proto`, compiled unchanged, so both ends always match. Without a
touchscreen the firmware plays as it would without the link.

The link runs at 230400 baud: the amp board's 10k series resistors (R8, R9) are fine to 230400 and not
faster. Wiring to the touchscreen's H3: J3 1 GND to H3 2, J3 2 (TX, the Seed's) to H3 3 (the
touchscreen's RX), J3 3 (RX) to H3 4 (its TX); the touchscreen's SW1 on UART2. The cabinet EQ keeps each
amp's default; the touchscreen's CAB switch is ignored.

## Upload and play

```sh
make upload
make monitor
```

The firmware is too big for the Seed's 128 KB internal flash, so it runs under the Daisy bootloader:
the bootloader sits in the internal flash, the firmware in the 8 MB QSPI flash, and at power-up the
bootloader copies it into the AXI SRAM and starts it, 2 s after power-up. `make upload`
(`scripts/flash_boot.sh`) backs up what is on the Seed to `build/backups/`, installs the bootloader if
it isn't there yet, and flashes the firmware through it. `bash scripts/flash_boot.sh --restore FILE`
puts an internal-flash backup back, which removes the bootloader.

If this firmware is already running, `make upload` sends it `B` over USB
serial and it reboots into the bootloader on its own. Otherwise (first flash, other
firmware, or a hung board), hold **BOOT**, press and release **RESET**, then
release **BOOT** to enter DFU mode before running `make upload`.

The firmware starts with Fender selected. Press a key in the serial monitor
to switch models or bypass; no Enter is needed:

| Key | Selection |
| --- | --- |
| `0` | Clean bypass |
| `1` | Fender '65 Twin Reverb (the amp it boots into) |
| `2` | Vox AC30 Chimey |
| `3` | Marshall JCM800 (gain 5) |
| `4` | Fender '65 Princeton Reverb (edge of breakup) |
| `5` | Randall Satan 50 |
| `C` | Cabinet EQ on or off (each amp starts with it on, except the Princeton and Randall) |
| `+` `-` | Volume up or down 3 dB (a connected touchscreen sets it again) |
| `B` | Reboot into the Daisy bootloader for flashing |
| `U` | Reboot into the STM32's own DFU (to replace or remove the bootloader) |
| `G` `K` `O` `M` `H` `D` `R` `S` | Toggle an effect at the touchscreen's default settings, for bench tests without it: gate, compressor, drive (Tube Screamer), drive (Big Muff), chorus, delay, hall reverb, spring reverb |

Audio runs at 48 kHz. Input 1 (the guitar) goes through the amp and effects,
input 2 (AUX) is mixed in after them with a fixed 18 dB of gain, and both
outputs carry the mix: output 1 is the headphones and output 2 the speaker
send. Switching models or toggling bypass or the cabinet fades out, makes the
change and fades back in.

This firmware is for the **rev 2 audio board** (`legacy/audio-board/rev2` in
amp-hardware). The last firmware for rev 1, with its volume and tone knobs, is
the tag `audio-board-rev1`. On rev 2 it also:

- **Plays only while +5V is up.** `5V_SENSE` must read above 2.35 V (+5V at
  4.7 V) for 10 ms before audio starts, and audio stops when it falls below 2.2 V.
  On USB alone both outputs stay silent, because the headphone amp has no
  supply, and the console prints `>>> +5V LOW`.
- **Mutes the speaker while headphones are in.** The speaker fades out, then
  `SPK_EN` goes low; unplugging does the reverse. The speaker send also runs
  5 dB below the headphones' level, where the speaker amp starts to clip on
  the battery.
- **Resets if audio stops.** The STM32's watchdog (10 ms) is fed only from the
  audio callback, so a hang silences both outputs.

Volume comes from the touchscreen. Without one it starts at full, and the `+`
and `-` keys turn it. AUX level and battery voltage aren't on the touchscreen
yet.

The Twin, AC30 and JCM800 models capture the amps alone, which sounds harsh
without a speaker. A fixed cabinet EQ after the model stands in for one: it
cuts below 75 Hz, adds a speaker resonance at 110 Hz and presence at 2.5 kHz,
scoops 400 Hz, and rolls off at 24 dB/octave above 5 kHz. Press `C` to
compare with the raw amp. Bypass skips the cabinet too. The Princeton and Randall
captures already include their mic'd speakers, so they start with the cabinet EQ
off; `C` can still turn it on. Loading an amp, including leaving bypass,
resets the cabinet to that amp's default. It is an EQ, not a measured
cabinet impulse response.

Each amp has its own input and output trim, set in `models/amps.json`. The
output trims play every amp at about the same loudness, so switching amps
doesn't jump in volume. The Twin's input trim (−13.2 dB) feeds it the level its
capture was made at; the other captures don't record theirs. Bypass skips the
trims. [`models/README.md`](models/README.md) explains how they were measured.

If multiple serial ports are connected, use `make monitor PORT=/dev/cu.usbmodem…`.
Exit the monitor with **Ctrl-A**, then **K**, then **Y**.

### Serial status

The firmware prints one status line per second:

```
--- NAM A2-Lite | 48-sample blocks @ 48 kHz | budget 1000 us/block
--- amps: 0=bypass 1=Twin65 2=AC30 3=JCM800 4=Princeton 5=Randall | C=cabinet EQ | + and - = volume
--- effects: G=gate K=compressor O=Tube Screamer M=Big Muff H=chorus D=delay R=hall reverb S=spring reverb
--- update: B=Daisy bootloader U=STM32 DFU
[active Fender Twin65      ]  cab on   avg  55% ( 552 us)  peak  56% ( 562 us)  headroom   438 us  blocks 1000  overruns 0
>>> bypass
[bypass -                 ]  cab -    avg   0% (   3 us)  peak   0% (   3 us)  headroom   997 us  blocks 1000  overruns 0
```

| Field | Meaning |
| --- | --- |
| `[mode amp]` | `active` with the running model, `bypass`, or `failed` if the model did not load (audio is bypassed). |
| `cab` | Whether the cabinet EQ is on; `-` when no model is running. |
| `avg` | Mean audio-callback time over the last second, as a percentage of the block budget and in microseconds. |
| `peak` | Longest single callback over the last second. |
| `headroom` | Budget minus peak: how much slower the callback could get before an overrun. Negative means an overrun happened. |
| `blocks` | Callbacks in the last second (1000 at 48 samples per block and 48 kHz). |
| `overruns` | Callbacks that exceeded the budget in the last second. A `>>> OVERRUN` line follows when there were any. |

The header repeats every 20 lines, and `>>>` lines record model switches,
bypass, and cabinet toggles. Two more give the board's state at startup and
when it changes:

```
>>> +5V good (4950 mV)
>>> no headphones plugged in (J4): speaker output (J5) on
```

With headphones in, the second reads `headphones plugged in (J4): speaker output
(J5) muted`. While +5V is too low to play, `>>> +5V LOW` repeats every second
instead.

Bypass skips the model and the cabinet, so the
load drops to a few microseconds; leaving bypass reloads the selected model.
All five models share one architecture and cost the same.

## Results

These figures are rendered on the host by `make viz`, from the same engine source
the firmware runs. The accuracy figures use NAM's standard reamp signal when it
is at `models/local/reamp_signal.wav`, and a synthetic guitar DI otherwise.

### Accuracy

The firmware engine matches upstream NAM Core to within float rounding: the
difference is 121–124 dB below the output for every amp.

![Firmware engine vs. NAM Core: overlaid output and spectra](docs/images/accuracy.png)

The difference stays at that level across the whole 190 s reamp signal.

![Output and difference level over time for each amp](docs/images/accuracy_over_time.png)

### The four amps

Small-signal frequency response of each capture, without the cabinet EQ. The
Princeton's steep roll-off above 6 kHz is its mic'd speaker.

![Small-signal frequency response of the four amps](docs/images/amp_frequency_response.png)

Output level against input level. All four saturate well before full scale;
the Twin capture is cranked and breaks up first.

![Input vs. output level for a 220 Hz sine](docs/images/amp_gain_curve.png)

A 110 Hz sine at three drive levels, showing how each amp clips.

![Output waveform by drive level](docs/images/amp_drive_waveforms.png)

Harmonics 2–9 of a 220 Hz sine at −20 dBFS input.

![Harmonic distortion at −20 dBFS](docs/images/amp_harmonics.png)

### The cabinet

The cabinet EQ on its own, measured from the firmware filter's impulse response.

![Cabinet EQ response with each stage marked](docs/images/cab_response.png)

Each amp's small-signal response with and without it (the Princeton, which
never uses it, is left out of these figures). The cabinet keeps each
amp's voicing through the mids and removes what a speaker could not reproduce.

![Amp-only and amp-plus-cabinet frequency response](docs/images/cab_amp_response.png)

On a driven guitar riff, the cabinet cuts energy above 5 kHz by about 9–10 dB
and the top octave by far more; that region is the fizz of an amp heard without a speaker.

![Riff spectrum with and without the cabinet](docs/images/cab_spectrum.png)

The same low-pass rounds the edges of a clipped waveform.

![Driven 110 Hz waveform with and without the cabinet](docs/images/cab_waveform.png)

## Development

| Command | Purpose |
| --- | --- |
| `make` | Build firmware and embed all five models. |
| `make test` | Compare against upstream NAM and run sanitized host audio tests. |
| `make viz` | Render the figures above to `build/viz/` (sets up `.venv/` on first run). |
| `make viz-docs` | Render the figures and copy the ones above to `docs/images/`. |
| `make hwtest` | Measure the board through a loopback cable (SNR, noise, distortion, response, latency, dropouts) and recheck the main firmware; see [docs/hardware-tests.md](docs/hardware-tests.md). |
| `make clean` | Remove build outputs; keep downloaded models and dependencies. |
| `make format` | Format C/C++ source in `src/` and `tests/`. |
| `make compiledb` | Generate the clangd compilation database. |
| `make help` | List commands. |

Formatting and clangd setup require `clang-format` and `compiledb`
(`brew install clang-format compiledb` on macOS).
Host tests require a C++20 compiler.

See [docs/performance.md](docs/performance.md) for measured speedups, where
the time goes, and rejected experiments. `make upload PROFILE=1` prints
per-layer cycle counts.
