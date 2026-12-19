# Performance

A ledger of A2-Lite inference speedups on the Daisy Seed, including the
experiments that were measured and rejected.

## How it is measured

All numbers are the audio callback time for one 48-sample block at 48 kHz,
averaged over one second, as printed on the serial status line. The budget
is 1000 us per block. The Seed runs at 480 MHz unless noted. The five amp
models share one shape and measure the same.

`make upload PROFILE=1` adds a per-layer cycle table every 5 s; see
`A2_LITE_PROFILE` in [`src/models/a2_lite.cpp`](../src/models/a2_lite.cpp). Timing differences of a few
microseconds can come from where code lands in memory, so confirm each
change with a normal (non-profiling) build.

Upstream NeuralAmpModelerCore's generic WaveNet has never been measured on
the Seed. The earliest baseline is this repository's first A2-Lite engine,
which already implemented upstream's equations by hand.

## Ledger

| # | Change | Commit | Avg callback | Change | Measured |
| --- | --- | --- | --- | --- | --- |
| 0 | First A2-Lite engine: sample-major, 400 MHz | `834edfc` | ~1300 us (over budget) | - | Commit message |
| 1 | Build app and model code with `-O3` instead of `-Os` | `196fdee` | - | Unknown | No |
| 2 | Layer-major block processing, tap weights in registers, 480 MHz boost | `1850fbf` | ~630 us | -51% (2.1x) | Commit message |
| 3 | Unattributed drift, likely replacing `nam::DSP` with `AmpModel` | `076d5dc` | 605 us | -4% | Endpoints only |
| 4 | Leaky ReLU as `max(x, 0.01x)`: one `vmaxnm` instead of compare, FPSCR transfer, and select | `db50f43` | 592 us | -13 us (-2.1%) | Yes |
| 5 | Seed each layer's sums from the bias; mirror only the frames taps read; no per-frame wrap check in `Push` | `a31f73e` | 583 us | -9 us (-1.5%) | Yes |
| 6 | Keep hot loops off newlib-nano's byte-at-a-time `memcpy`/`memset` | `ba72034` | **552 us** | -31 us (-5.3%) | Yes |
| 7 | Bypass skips the model (bypass only) | `3dc2317` | 3 us in bypass | -549 us in bypass | Yes |
| 8 | Each layer writes its output straight into the next layer's delay line, and the skip sums build up in the head's, instead of being copied in; the last layer skips its unused output | `e298661` | 575 to 537 us with the cabinet EQ, 562 to 524 us without | **-38 us** (-6.6%) | Yes |
| 9 | Run the head's 16 taps four per pass, on four outputs side by side, instead of one tap per pass | `bc6b6d6` | 537 to 523 us with the cabinet EQ, 524 to 510 us without | **-14 us** (-2.6%) | Yes |
| 10 | Fold the residual biases into the later layers' biases, compute the residual sums before any store, and build `a2_lite.o` with `-fmove-loop-invariants` | `f557046` | 523 to 493 us with the cabinet EQ, 510 to 480 us without | **-30 us** (-5.7%) | Yes |

In row 2, the clock boost alone accounts for roughly 1300 to 1083 us
(400/480); the restructure accounts for the rest, about -42%. That split is
an estimate; only the combined result was recorded.

The times in rows 8 to 10 aren't comparable with the rows above: the firmware now also
runs the touchscreen link, effects and tuner, which add to the callback.
Rows 8 and 9 were measured on 2026-12-13 and row 10 on 2026-12-14, in the
`audio-board-rev1` firmware with only the engine swapped, and all five amps
saved the same. The row 10 session also repeated rows 8 and 9, with the same
results.

Row 10's parts were also timed, with the cabinet EQ on, each build adding one
part to the one before:

| Build | Avg callback | Change |
| --- | --- | --- |
| Row 9 | 523 us | - |
| + `-fmove-loop-invariants` | 524-525 us | +1 to +2 us |
| + residual biases folded | 512 us | -12 to -13 us |
| + residual sums before the stores (row 10) | 493 us | -19 us |
| Row 10 without `-fmove-loop-invariants` | 497-498 us | +4 to +5 us |

The flag only pays off together with the other two.

The rev 2 firmware (`cceb062`, effects off) takes 499 us with the cabinet EQ
and 486 us without, against 529 and 516 us with row 9's engine: the same 30 us.
Its peak is 510 us, with no overruns. Measured on a bare Seed on USB power, so
with the outputs muted; the callback still runs the whole chain.

Up to row 7, the first working engine went from about 1300 us (over budget) to
552 us: 2.4x faster, with about 438 us of peak headroom and no overruns.
Peak callback time is about 562 us.

Other gains:

- Delay-line memory: 180 KB to 119 KB (`a31f73e`).
- Model load: prewarm computes each delay line's steady state directly
  instead of processing silence (`d51c039`). Not timed.
- Firmware no longer links NAM Core, Eigen, or nlohmann (`076d5dc`); NAM
  Core is only the test reference.

## Where the time goes

At 552 us (before row 8), A2-Lite takes about 264k of the 480k cycles per block:

| Stage | Cycles/block | Share |
| --- | --- | --- |
| Dilated taps (156 taps, ~895 cycles each) | ~140k | ~53% |
| Fixed per-layer work (23 layers, ~4.5k each) | ~104k | ~39% |
| Head | ~14k | ~5% |
| Input projection | ~0.9k | <1% |

The tap loop runs at about 2.4 cycles per multiply-add and uses nearly all
32 FPU registers. Layers with the widest dilation cost only 5-9% more than
the narrowest, so memory bandwidth is not the bottleneck.

## Effects

What each effect adds to the callback at the touchscreen's defaults, from
`touchscreen/seed-dsp/effects.h`. Measured on a Seed on 2026-10-19 and 2026-10-20,
before rows 8 and 9, when the amp, cabinet EQ and link took 572 us.

| Effect | Added |
| --- | --- |
| Gate | 9 us |
| Compressor | 18 us |
| Drive: Tube Screamer / Big Muff | 37 / 93 us |
| Chorus: Ensemble | 28 us |
| Delay | 14 us |
| Reverb: hall / spring | 36 / 68 us |
| The most expensive of each, all on | 231 us (815 us peak in total, no overruns) |

Rejected: the reverb's memory in the SDRAM (the hall took 76 us, against 36 in
the DTCM), clipping the Tube Screamer at 192 kHz instead of 96 (its aliasing is
already below -97 dB), and building the effects with `-Os` (up to 60% slower).

## Rejected experiments

Each was measured on the Seed and reverted.

| Experiment | Result | Why |
| --- | --- | --- |
| `-O2` instead of `-O3` | +46% (883 us) | Less loop optimization of the tap loop. |
| Two frames per tap-loop iteration | +13% per tap | The loop was not waiting on FMA latency; extra chains added register pressure. |
| Hot code in ITCM | +9 us | Code already ran from the instruction cache; literal-pool loads compete with ITCM fetches. |
| Fuse the output stage into the last tap pass | +1.8% per block | Kernel-6 layers end on a two-tap pass needing 33 floats in 32 registers; spills cost more than the saved reload. |

## Accuracy

Every change in rows 4-9 is bit-identical to the engine before it, across
block sizes 1-256. Row 10 rounds differently, so its bits change. All versions
match upstream NAM renders within `make test` tolerance (max error at most
5.4e-6).

## Remaining ideas

- Relaxed floating-point flags: gives up bit-exactness; gain unknown.
- Larger blocks: spreads per-layer overhead, at the cost of latency.
- Measure upstream NAM Core's WaveNet on the Seed for a true upstream
  baseline.
