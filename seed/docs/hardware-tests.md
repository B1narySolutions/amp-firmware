# Hardware tests

`make hwtest` measures the audio chain of a rev 2 audio board, or with
`BOARD=combined` a combined audio and power board, with a single cable
and no other equipment. It writes a report with pass/fail checks, plots and the
raw recordings. For a rev 1 board, use the version at the tag `audio-board-rev1`.

## Setup

1. **Disconnect the speaker and don't wear headphones.** The test plays at full
   scale. At the end the main firmware runs with its output still cabled to its
   input, which can howl.
2. Power the board (rev 2: 5 V on J6; combined: 12 V IN), and connect the Seed3 over USB, running
   any firmware from this repository.
3. Fit one loopback cable. Start with the first in the table.

   On a rev 2 board:

   | Cable | Tests | Wiring | Expected loop gain |
   | --- | --- | --- | --- |
   | J5 to J1 | Speaker send, guitar input | LINE+ to the plug's tip, LINE− to its sleeve; J4 empty | About −3 dB |
   | J4 to J1 | Headphone amp, guitar input | J4's tip to J1's tip, sleeve to sleeve, J4's ring unconnected | About −7 dB, inverted |
   | J4 to J2 | Headphone amp, AUX input | A stereo 3.5 mm cable | About −29 dB, inverted |

   On a combined board:

   | Cable | Tests | Wiring | Expected loop gain |
   | --- | --- | --- | --- |
   | LINE OUT to GUITAR | Line output, guitar input | A guitar cable; PHONES empty | About −3 dB |
   | PHONES to GUITAR | Headphone amp, guitar input | PHONES' tip to GUITAR's tip, sleeve to sleeve, PHONES' ring unconnected | About −3 dB, inverted |
   | PHONES to AUX IN | Headphone amp, AUX input | A stereo 3.5 mm cable | About −25 dB, inverted |

   The gains are calculated from the schematics, not measured.
4. Run:

   ```sh
   make hwtest LABEL=rev2-board1 NOTES="J5 to J1, bench supply, laptop on battery"
   ```

The run takes about two minutes:

1. It builds and flashes the test firmware (`src/hwtest/`).
2. It works out which cable is fitted and runs the measurements (see "What it
   measures").
3. It flashes the main firmware back and checks it through its serial keys:
   each amp's callback timing, then 30 model switches.
4. It prints a pass/fail summary and writes the results to
   `hwtest/results/<date>_<label>/`, with a `latest` link to the newest run.

The board is left running the main firmware. The command exits non-zero if
any check fails, the measurements stop early, or the connection fails during the main-firmware check.

If the measurements stop early, for example because the USB cable came out or the watchdog reset the
board, the report keeps the tests already finished, says why it stopped and marks the rest as skipped.
The main-firmware check still runs if the board's serial port comes back within 15 s.

Never loop the speaker output into an input. It is bridged and
swings about 10 Vrms.

**Without 5 V on the board** the test firmware stays silent and the suite stops with
`+5V is low`. USB powers the Daisy but not the headphone amp. On a rev 2 board its (U2's) inputs
are then rated for only ±0.3 V, while full scale is about ±1.4 V. The board's
resistors limit the current to about 0.07 mA, so damage is unlikely, but the
MAX9722A datasheet gives no current that is safe. With 5 V present the test
signal is within U2's ratings.

**Without the cable**, the suite finds no loopback. It then measures only the
input on its own (J1's switch shorts it to ground) and the board signals, and
skips the rest. Running once with the cable and once without separates
the input's noise from the whole chain's.

| Option | Effect |
| --- | --- |
| `LABEL=...`, `NOTES=...` | Name the run and save notes with it |
| `HWTEST_ARGS=--no-flash` | Use the test firmware already running (`make hwtest-upload` flashes it); skips the main-firmware check |
| `HWTEST_ARGS=--skip-firmware-check` | Leave the test firmware on the board and skip the main-firmware check |
| `PORT=/dev/cu.usbmodem...` | Choose the serial port when there are several |
| `make hwtest-sim` | Run the whole suite against a simulated loopback, with no board, and check that it measures back the faults the simulation adds |

## Why a loopback gives the bypass SNR

In bypass the firmware passes the input straight to the output, so the noise
comes from the input front end, the ADC and the DAC. A loopback runs the
same parts in the other order (DAC, then front end and ADC), so its SNR is
the bypass SNR. The test firmware generates the signal itself, so no external
generator or analyzer is needed. The measurement covers both directions of
the chain, so it is a lower bound for the ADC and the DAC on their own.

## What it measures

All levels are in dBFS, where a full-scale sine is 0 dBFS (AES17). The input
and output share one sample clock, so each tone is fitted at its exact
frequency. That separates the tone from noise and distortion without
windowing errors.

| Test | Stimulus | Results |
| --- | --- | --- |
| Routing | 1 kHz on each output alone | Which output reaches which input, the loop gain, and crosstalk from the other output |
| Noise | 4 s of silence, then again with the CPU 80 % busy | Noise 20 Hz–20 kHz (unweighted and A-weighted), DC offset, mains hum, spurs (for example from regulators or the display), and how much the CPU load adds |
| Tones | 1 kHz at −1 and −60 dBFS | **SNR** (full-scale output over the idle noise), THD+N, THD and harmonics, and AES17 dynamic range |
| Linearity | 1 kHz stepped from −60 to 0 dBFS | Gain and THD+N at each level, plus where compression and clipping begin |
| Sweep | 10 Hz–23 kHz log sweep | Frequency response and its −3 dB corners, **round-trip latency**, and polarity |
| Continuity | 12 s tone with the CPU 80 % busy | Dropped or repeated blocks, which show up as bursts in the residual |
| Board signals | `5V_SENSE` and `HP_DETECT` read for 1 s | The +5V level and its noise, and whether headphone detect is steady and agrees with the cable: in for the headphone jack (J4, PHONES), out for the others |
| Main firmware | Serial keys `0`–`5` | Average and peak callback time and overruns per amp, plus failures across 30 model switches |

The limits are in `hwtest/limits.json`. They are provisional, because the
project spec sets no audio numbers. Set them from the first boards measured.
Into the AUX jack the signal arrives about 26 dB lower than from J5 to J1, so the SNR,
dynamic range and THD+N limits are looser there (`into_aux`).

## Results

Each run's folder holds:

- `report.md`: the checks table, a short write-up of each test, and the plots
- `results.json`: every measurement, for comparing runs or boards
- `*.png`: the noise spectrum, frequency response, impulse response and
  linearity plots
- captures: every stimulus and recording as 32-bit float WAVs, which open
  in Audacity. Git ignores their folder; keep the reports in the repository
  and the captures elsewhere.

`hwtest/results/2026-11-17_rev1-board1/report.md` has the rev 1 board's results. No
rev 2 run is recorded yet.

## How it works

The test firmware turns the Seed3 into a two-channel audio interface that the
host controls over USB serial. The protocol is described at the top of
`src/hwtest/main.cpp`:

1. The host uploads a stimulus into SDRAM. If it stops partway, the firmware abandons the upload
   after 1 s of silence, so the next command, or a reboot into the bootloader, works without a reset.
2. The firmware plays it on both outputs while recording both inputs in the
   same audio callbacks. It checks `5V_SENSE` every block, and goes silent and
   stops if +5V falls below 4.4 V. The speaker amp stays muted throughout.
   If the audio callback stops, the watchdog resets the board, as in the main
   firmware.
3. The firmware sends the recording back, checked with a CRC.

All signal generation and analysis is in Python (`hwtest/analysis.py`), so a
new test needs no firmware change. To add one, write its measurement in
`hwtest/suite.py`, its section in `hwtest/report.py` and its limits in
`hwtest/limits.json`, then check in `hwtest/test_hwtest.py` that it measures back what
`hwtest/simulated_device.py` simulates. The test firmware uses the same clocks,
sample rate and block size as the main firmware. It links no models, to keep it
small. Like the main firmware it runs under the Daisy bootloader, so the two flash in turn
without reinstalling it. The board
starts with an SDRAM self-test, and its LED blinks fast so you can tell it
apart from the main firmware.
