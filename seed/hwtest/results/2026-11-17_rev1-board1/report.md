# Hardware test: rev1-board1

- **When:** 2026-11-17
- **Board:** one rev 1 audio board with a Daisy Seed3, powered over USB
- **Loopback:** a mono cable from the line output to the guitar input, headphone jack empty
- **Source:** copied from the tables in the Proof of Concept report. The run's own `report.md`,
  `results.json`, plots and recordings were not kept here, so the firmware commit is not known.

**25 passed, 0 failed.** The limits are the ones in `hwtest/limits.json` at the tag `audio-board-rev1`,
still provisional. Don't compare the levels directly with a rev 2 run: rev 1 had a different input stage and output.

## Audio chain

| Check | Value | Limit | Result |
|---|---|---|---|
| SNR, A-weighted | 99.7 dB | ≥ 90 dB | PASS |
| SNR, unweighted 20 Hz–20 kHz | 96.5 dB | ≥ 85 dB | PASS |
| Dynamic range (AES17), A-weighted | 99.8 dB | ≥ 90 dB | PASS |
| THD+N at −1 dBFS | −77.7 dB | ≤ −70 dB | PASS |
| Idle noise, A-weighted | −99.9 dBFS | ≤ −90 dBFS | PASS |
| Mains hum | −108.4 dBFS | ≤ −100 dBFS | PASS |
| Noise increase with the CPU 80 % busy | 0 dB | ≤ 3 dB | PASS |
| Crosstalk between outputs | −95.6 dB | ≤ −60 dB | PASS |
| Gain linearity, −60 to 0 dBFS | 0.04 dB | ≤ 0.5 dB | PASS |
| Response 40 Hz–15 kHz | −0.48 / 0 dB | ±1 dB | PASS |
| Round-trip latency | 2.36 ms | ≤ 5 ms | PASS |
| Dropouts in 12 s under load | 0 | 0 | PASS |
| Volume knob noise | 0.011 % of travel | ≤ 2 % | PASS |
| Tone knob noise | 0.018 % of travel | ≤ 2 % | PASS |

There was no clipping up to 0 dBFS, the DC offset was about zero and the SDRAM self-test passed.

## Main firmware

| Mode | Peak callback |
|---|---|
| Bypass | 7 µs |
| Fender Twin65 | 579 µs |
| Vox AC30 | 580 µs |
| Marshall JCM800 | 581 µs |
| Fender Princeton65 | 568 µs |
| Randall Satan 50 | 568 µs |

The limit is 950 µs. There were no overruns and no allocations in the audio callback, and all 30 model
switches worked.
