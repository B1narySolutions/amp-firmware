"""Figures for the Phase 1 final report, written to build/viz/report/.

Run with make viz-report, which needs what make viz needs: the downloaded
models, NAM Core and build/viz/render. These are light, print-sized figures
(6.5 in wide, a vector PDF for LaTeX plus a PNG preview), unlike the dark
slides of figures.py, whose render, stimulus and analysis helpers they reuse.

The amp figures show the three amps the project specification asks for: the
Fender '65 Twin Reverb, the Vox AC30 and the Marshall JCM800. They render through the
firmware's A2-Lite engine with each amp's input and output trims from
models/amps.json, as NamAudio applies them, so input levels are levels at the
Seed's ADC. The cabinet EQ is off unless a figure says otherwise. The timing
and loopback figures plot numbers measured on the Rev 1 board on November 17,
2026; they are copied here, not measured.
"""

import json

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from matplotlib.colors import LinearSegmentedColormap

# The slide figures' helpers. Importing it sets its dark theme, which the
# light theme below replaces.
import figures as base

ROOT = base.ROOT
OUT = ROOT / "build" / "viz" / "report"
FS = base.FS
minus = base.minus

# Light print theme: the reference palette's light chart tokens. The three
# series colors are its categorical slots 1-3, which pass every
# color-vision check against each other on white.
SURFACE = "#ffffff"
TEXT = "#191919"
TEXT_SECONDARY = "#666666"
GRID = "#e7e7e7"
AXIS = "#c2c2c2"
MARKER_LINE = "#8c8c8c"
REFERENCE = "#c4c4c4"
SERIES = ["#257de0", "#f47230", "#00b894"]
CRITICAL = "#dc3c3d"
SEQUENTIAL = ["#ffffff", "#cce3fd", "#9dc8f7", "#6aabf1", "#338ced", "#2370cd", "#1757ac", "#0e3d7e"]

# Width of the report's text block; LaTeX includes every figure at this width.
WIDTH = 6.5

# Report names for the amps, by amp_id in models/amps.json, and the three the
# amp figures show, in palette order: the three amp types the project
# specification requires.
NAMES = {
    "Fender": "Fender '65 Twin Reverb",
    "Vox": "Vox AC30",
    "Marshall": "Marshall JCM800",
    "Princeton": "Fender '65 Princeton Reverb",
    "Randall": "Randall Satan 50",
}
FEATURED = ["Fender", "Vox", "Marshall"]

# A hard strum on passive pickups peaks at about -12 dBFS at the ADC; see
# models/README.md, where the output trims were measured at that level.
HARD_STRUM_DBFS = -12

plt.rcParams.update({
    "font.family": ["Arial", "DejaVu Sans"],
    "font.size": 8.5,
    "pdf.fonttype": 42,
    "figure.facecolor": SURFACE,
    "axes.facecolor": SURFACE,
    "savefig.facecolor": SURFACE,
    "axes.titlesize": 8.5,
    "axes.titleweight": "bold",
    "axes.titlelocation": "left",
    "axes.titlecolor": TEXT,
    "axes.titlepad": 5,
    "axes.labelsize": 8.5,
    "axes.labelcolor": TEXT_SECONDARY,
    "axes.edgecolor": AXIS,
    "axes.linewidth": 0.8,
    "axes.grid": True,
    "axes.axisbelow": True,
    "axes.spines.top": False,
    "axes.spines.right": False,
    "axes.spines.left": False,
    "grid.color": GRID,
    "grid.linewidth": 0.6,
    "xtick.labelsize": 8,
    "ytick.labelsize": 8,
    "xtick.labelcolor": TEXT_SECONDARY,
    "ytick.labelcolor": TEXT_SECONDARY,
    "xtick.major.size": 0,
    "ytick.major.size": 0,
    "xtick.minor.size": 0,
    "ytick.minor.size": 0,
    "text.color": TEXT,
    "lines.linewidth": 1.4,
    "lines.solid_capstyle": "round",
    "lines.solid_joinstyle": "round",
    "legend.frameon": False,
    "legend.fontsize": 8.5,
    "legend.labelcolor": TEXT_SECONDARY,
    "legend.handlelength": 1.8,
    "legend.columnspacing": 1.8,
})

# Results that later text quotes, such as the accuracy of every amp, are
# collected here and written to summary.json.
SUMMARY = {}


def load_amps():
    """Every amp in AmpId order, with its report name and linear trims."""
    manifest = json.loads((ROOT / "models" / "amps.json").read_text())
    return [{
        "id": index + 1,
        "key": amp["amp_id"],
        "name": NAMES.get(amp["amp_id"], amp["name"]),
        "path": ROOT / "models" / "local" / amp["file"],
        "includes_cabinet": amp["includes_cabinet"],
        "input_gain": 10 ** (amp["input_trim_db"] / 20),
        "output_gain": 10 ** (amp["output_trim_db"] / 20),
    } for index, amp in enumerate(manifest)]


def featured(amps):
    """The three amps the amp figures show, each with its series color."""
    chosen = [next(amp for amp in amps if amp["key"] == key) for key in FEATURED]
    return [{**amp, "color": color} for amp, color in zip(chosen, SERIES)]


def play(amp, signal, cabinet=False):
    """A signal through the amp as the firmware plays it: input trim, model,
    output trim, then the cabinet EQ when asked for. Output gain and the clamp
    are left out, as in figures.py."""
    kind = "engine-cab" if cabinet else "engine"
    return base.render(kind, amp["id"], signal * amp["input_gain"]) * amp["output_gain"]


def save(figure, name):
    """A vector PDF for the report and a PNG preview."""
    for suffix, options in ((".pdf", {}), (".png", {"dpi": 200})):
        figure.savefig(OUT / f"{name}{suffix}", **options)
    plt.close(figure)
    print(f"wrote {(OUT / name).relative_to(ROOT)}.pdf")


def legend(figure, handles):
    """One row of legend handles across the top of the figure."""
    figure.legend(handles=handles, loc="outside upper left", ncol=len(handles))


def amp_handles(amps, **line):
    return [plt.Line2D([], [], color=amp["color"], label=amp["name"], **line) for amp in amps]


def dbfs_ticks(axis, which, values):
    """Ticks with typographic minus signs on the x or y axis."""
    getattr(axis, f"set_{which}ticks")(values, [minus(value) for value in values])


def log_frequency_axis(axis, ticks=(100, 1000, 10000), labels=("100", "1k", "10k")):
    axis.set_xticks(ticks, labels)
    axis.xaxis.set_minor_formatter(matplotlib.ticker.NullFormatter())
    axis.set_xlabel("Frequency (Hz)")


def hard_strum_marker(axis, label=True):
    """A vertical line at the level of a hard strum on passive pickups."""
    axis.axvline(HARD_STRUM_DBFS, color=MARKER_LINE, linewidth=0.8, zorder=1)
    if label:
        axis.annotate("Hard strum,\npassive pickups", (HARD_STRUM_DBFS, 1), xycoords=("data", "axes fraction"), xytext=(-4, -2), textcoords="offset points", ha="right", va="top", fontsize=7.5, color=TEXT_SECONDARY)


# ------------------------------------------------------------- amp character


def breakup_waveforms_figure(amps, levels=(-48, -30, -18, -6), frequency=220):
    """Small multiples: two cycles of output per amp at four input levels, each
    trace scaled to its own peak so only the shape compares. At 220 Hz, like
    the gain curve and harmonics."""
    figure = plt.figure(figsize=(WIDTH, 4.1), layout="constrained")
    legend(figure, [plt.Line2D([], [], color=REFERENCE, label=f"Input ({frequency} Hz sine)")] + amp_handles(amps))
    axes = figure.subplots(len(amps), len(levels), sharex=True, sharey=True)
    period = FS // frequency * 2
    t = np.arange(period) / FS * 1000

    for row, amp in enumerate(amps):
        for column, level in enumerate(levels):
            # The last two cycles of a half second, when the amp has settled.
            stimulus = base.sine(frequency, 10 ** (level / 20), 0.5)
            output = play(amp, stimulus)[-period:]
            output -= output.mean()

            axis = axes[row, column]
            axis.plot(t, stimulus[-period:] / np.abs(stimulus).max(), color=REFERENCE, linewidth=1.1)
            axis.plot(t, output / np.abs(output).max(), color=amp["color"])
            axis.set_ylim(-1.25, 1.25)
            dbfs_ticks(axis, "y", [-1, 0, 1])
            if row == 0:
                axis.set_title(minus(f"{level} dBFS in"), loc="center")
            if column == 0:
                axis.set_ylabel(amp["name"].replace(" ", "\n", 1) if len(amp["name"]) > 12 else amp["name"], rotation=0, ha="right", va="center", color=TEXT, labelpad=6)
            if row == len(amps) - 1:
                axis.set_xlabel("Time (ms)")

    save(figure, "breakup_waveforms")


def gain_curve_figure(amps):
    """Output level against input level for a 220 Hz sine. A slope of one is a
    clean amplifier; the curve flattens where the amp saturates."""
    levels = np.arange(-60, 1, 2)
    figure = plt.figure(figsize=(WIDTH, 3.0), layout="constrained")
    legend(figure, amp_handles(amps, marker="o", markersize=3.5, markeredgecolor=SURFACE, markeredgewidth=0.8))
    axis = figure.subplots()
    hard_strum_marker(axis)

    SUMMARY["gain_curve"] = {}
    for amp in amps:
        # Sine-equivalent peak of the settled output, so a clean amp at unity
        # gain would sit on the diagonal.
        out = [base.db(np.sqrt(2) * np.std(play(amp, base.sine(220, 10 ** (level / 20), 0.5))[FS // 4:])) for level in levels]
        axis.plot(levels, out, color=amp["color"], marker="o", markersize=3.5, markeredgecolor=SURFACE, markeredgewidth=0.8, zorder=3)
        SUMMARY["gain_curve"][amp["name"]] = {int(level): round(float(value), 1) for level, value in zip(levels, out)}

    axis.set_xlim(-61, 1)
    dbfs_ticks(axis, "x", range(-60, 1, 10))
    dbfs_ticks(axis, "y", range(-60, 1, 10))
    axis.set_ylim(-62, -5)
    axis.set_xlabel("Input level at the ADC (dBFS, sine peak)")
    axis.set_ylabel("Output level (dBFS)")
    save(figure, "gain_curve")


def harmonics_figure(amps, level=HARD_STRUM_DBFS, count=10, frequency=220):
    """Grouped bars of harmonics 2..count relative to the fundamental, at the
    level of a hard strum."""
    orders = np.arange(2, count + 1)
    width = 0.26

    # Measure first: the legend carries each amp's THD.
    relative, handles = [], []
    for amp in amps:
        levels = base.harmonic_levels(play(amp, base.sine(frequency, 10 ** (level / 20), 1.5)), frequency, count)
        relative.append(base.db(levels[1:] / levels[0]))
        thd = 100 * np.sqrt(np.sum(levels[1:] ** 2)) / levels[0]
        handles.append(matplotlib.patches.Patch(color=amp["color"], label=f"{amp['name']} (THD {thd:.0f}%)"))

    figure = plt.figure(figsize=(WIDTH, 2.8), layout="constrained")
    legend(figure, handles)
    axis = figure.subplots()

    # Bars hang from an -80 dB floor, so a taller bar is a stronger harmonic.
    for index, (amp, values) in enumerate(zip(amps, relative)):
        axis.bar(orders + (index - 1) * (width + 0.03), values + 80, bottom=-80, width=width, color=amp["color"])

    axis.set_xticks(orders, [f"{n}×" for n in orders])
    axis.set_xlabel(f"Harmonic (multiple of the {frequency} Hz fundamental)")
    dbfs_ticks(axis, "y", range(-80, 1, 20))
    axis.set_ylim(-80, 0)
    axis.set_ylabel("Level re fundamental (dB)")
    axis.grid(axis="x", visible=False)
    save(figure, "harmonics")


def frequency_response_figure(amps):
    """Small-signal frequency response, normalized at 1 kHz so the curves
    compare tone, not loudness."""
    figure = plt.figure(figsize=(WIDTH, 2.8), layout="constrained")
    legend(figure, amp_handles(amps))
    axis = figure.subplots()

    responses = []
    for amp in amps:
        freqs, response = base.frequency_response(amp["id"], amplitude=10 ** (-50 / 20))
        responses.append(response - np.interp(1000, freqs, response))
        axis.semilogx(freqs, responses[-1], color=amp["color"])

    # The axis spans the curves, in whole 10 dB steps.
    low, high = 10 * np.floor(np.min(responses) / 10), 10 * np.ceil(np.max(responses) / 10)
    axis.axhline(0, color=AXIS, linewidth=0.8, zorder=1)
    axis.set_xlim(40, 18000)
    axis.set_ylim(low, high)
    log_frequency_axis(axis, [50, 100, 200, 500, 1000, 2000, 5000, 10000], ["50", "100", "200", "500", "1k", "2k", "5k", "10k"])
    dbfs_ticks(axis, "y", range(int(low), int(high) + 1, 10))
    axis.set_ylabel("Level re 1 kHz (dB)")
    save(figure, "frequency_response")


def spectrogram_db(signal, size=2048, hop=256):
    """Short-time power spectrum in dB relative to its own loudest cell."""
    window = np.hanning(size)
    frames = np.lib.stride_tricks.sliding_window_view(signal, size)[::hop] * window
    power = np.abs(np.fft.rfft(frames, axis=1)) ** 2
    times = (np.arange(len(frames)) * hop + size / 2) / FS
    return times, np.fft.rfftfreq(size, 1 / FS), 10 * np.log10(power / power.max() + 1e-12)


def note_decay_figure(amps, frequency=220, start=-6, rate=15, seconds=4.0, top=4000, floor=-70):
    """One note dying away through each amp, like a string left to ring: a
    sine whose level falls by rate dB per second. Top: each output's level over
    time. Below: spectrograms, where the harmonics an amp adds show as lines
    above the fundamental and fade as the amp cleans up."""
    t = np.arange(int(seconds * FS)) / FS
    note = np.sin(2 * np.pi * frequency * t) * 10 ** ((start - rate * t) / 20)
    attack = int(0.005 * FS)
    note[:attack] *= np.linspace(0, 1, attack)
    rows = [("Input", note, REFERENCE)] + [(amp["name"], play(amp, note), amp["color"]) for amp in amps]

    figure = plt.figure(figsize=(WIDTH, 6.2), layout="constrained")
    legend(figure, [plt.Line2D([], [], color=color, label=title) for title, _, color in rows])
    axes = figure.subplots(len(rows) + 1, 1, sharex=True, height_ratios=[1.5] + [1] * len(rows))

    # Level over time: sine-equivalent peak in 50 ms windows.
    window = FS // 20
    level_axis = axes[0]
    for _, signal, color in rows:
        frames = len(signal) // window
        blocks = signal[: frames * window].reshape(frames, window)
        centres = (np.arange(frames) + 0.5) * window / FS
        level_axis.plot(centres, base.db(np.sqrt(2) * np.std(blocks, axis=1)), color=color)
    level_axis.set_title("Level over time")
    level_axis.set_ylim(-70, 0)
    dbfs_ticks(level_axis, "y", range(-60, 1, 20))
    level_axis.set_ylabel("Level (dBFS)")

    # Spectrograms, each relative to its own loudest moment. A 2048-sample
    # window keeps each harmonic's line thick enough to read in print.
    colormap = LinearSegmentedColormap.from_list("sequential-blue", SEQUENTIAL)
    for axis, (title, signal, _) in zip(axes[1:], rows):
        times, freqs, power = spectrogram_db(signal - signal.mean())
        shown = freqs <= top
        mesh = axis.imshow(power[:, shown].T, origin="lower", aspect="auto", extent=(times[0], times[-1], 0, freqs[shown][-1] / 1000), cmap=colormap, vmin=floor, vmax=0, interpolation="bilinear")
        axis.set_title(title)
        axis.set_ylim(0, top / 1000)
        axis.set_yticks(range(0, top // 1000 + 1, 1))
        axis.grid(False)
        axis.set_ylabel("kHz")

    axes[-1].set_xlim(0, seconds)
    axes[-1].set_xlabel("Time (s)")
    bar = figure.colorbar(mesh, ax=axes[1:], shrink=0.6, aspect=30, pad=0.02)
    bar.set_label("Level re loudest moment (dB)", color=TEXT_SECONDARY)
    bar.outline.set_visible(False)
    bar.set_ticks(range(floor, 1, 10), labels=[minus(value) for value in range(floor, 1, 10)])
    save(figure, "note_decay")


# ------------------------------------------------------------------ accuracy


def accuracy_figure(all_amps, amps):
    """Engine against NAM Core: an 8 ms overlay of each output, then the output
    spectrum over the spectrum of the difference. Accuracy compares the models
    alone, so no trims are applied. Every amp's numbers go into the summary."""
    signal, description, zoom_at = base.accuracy_input()
    SUMMARY["accuracy"] = {"input": description, "amps": {}}
    outputs = {}
    for amp in all_amps:
        engine, upstream = base.render("engine", amp["id"], signal), base.render("upstream", amp["path"], signal)
        outputs[amp["key"]] = (engine, upstream)
        SUMMARY["accuracy"]["amps"][amp["name"]] = {"max_difference": float(np.abs(engine - upstream).max()), "difference_db": round(float(base.esr_db(engine, upstream)), 1)}
        print(f"  {amp['name']}: max difference {np.abs(engine - upstream).max():.1e}, {base.esr_db(engine, upstream):.1f} dB")

    figure = plt.figure(figsize=(WIDTH, 3.9), layout="constrained")
    legend(figure, [
        plt.Line2D([], [], color=REFERENCE, linewidth=4.5, label="NAM Core (reference)"),
        plt.Line2D([], [], color=TEXT, linewidth=1.4, label="Our engine (amp color)"),
        plt.Line2D([], [], color=TEXT_SECONDARY, linewidth=1.0, label="Difference"),
    ])
    axes = figure.subplots(2, len(amps), height_ratios=[1, 1.25])

    for column, amp in enumerate(amps):
        engine, upstream = outputs[amp["key"]]
        error = engine - upstream

        # Waveform overlay: the engine drawn over a wider reference trace.
        top = axes[0, column]
        window = slice(int(zoom_at * FS), int((zoom_at + 0.008) * FS))
        t = np.arange(window.stop - window.start) / FS * 1000
        top.plot(t, upstream[window], color=REFERENCE, linewidth=4.5)
        top.plot(t, engine[window], color=amp["color"], linewidth=1.2)
        top.set_title(amp["name"])
        top.set_xlim(0, t[-1])
        top.set_xlabel("Time (ms)")
        top.yaxis.set_major_locator(matplotlib.ticker.MaxNLocator(4))
        top.yaxis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda value, _: minus(f"{value:g}")))

        # Spectra of the output and of the difference between the two engines.
        bottom = axes[1, column]
        freqs, signal_db = base.welch_db(engine - engine.mean())
        _, error_db = base.welch_db(error)
        bottom.semilogx(freqs[1:], signal_db[1:], color=amp["color"], linewidth=1.2)
        bottom.semilogx(freqs[1:], error_db[1:], color=TEXT_SECONDARY, linewidth=1.0)
        bottom.fill_between(freqs[1:], error_db[1:], signal_db[1:], color=amp["color"], alpha=0.1, linewidth=0)
        bottom.text(0.5, 0.5, minus(f"Difference\n{base.esr_db(engine, upstream):.0f} dB"), transform=bottom.transAxes, ha="center", va="center", fontsize=10, fontweight="bold", linespacing=1.2)
        bottom.set_xlim(30, 20000)
        bottom.set_ylim(-220, -10)
        log_frequency_axis(bottom)
        dbfs_ticks(bottom, "y", range(-200, -9, 50))
        if column == 0:
            top.set_ylabel("Output")
            bottom.set_ylabel("Power (dB)")

    save(figure, "accuracy")


# ------------------------------------------------- hardware results (copied)


def horizontal_bars(axis, labels, values, colors, value_format):
    """Bars that grow from zero, top to bottom in the given order, with each
    value just past its bar's end."""
    rows = np.arange(len(labels))
    axis.barh(rows, values, height=0.56, color=colors)
    for row, value in zip(rows, values):
        axis.annotate(value_format(value), (value, row), xytext=(4, 0), textcoords="offset points", va="center", fontsize=8, color=TEXT)
    axis.set_yticks(rows, labels)
    axis.tick_params(axis="y", labelcolor=TEXT)

    # Top to bottom, with room above the first bar for labels on vertical lines.
    axis.set_ylim(len(labels) - 0.5, -1.0)
    axis.grid(axis="y", visible=False)
    axis.spines["left"].set_visible(True)
    axis.spines["bottom"].set_visible(False)


def budget_lines(axis, limit=950, budget=1000):
    """The test's pass limit and the real-time budget, labelled at the top."""
    for x, text, ha, offset in ((limit, f"Test limit\n{limit} µs", "right", -4), (budget, f"Budget\n{budget:,} µs", "left", 4)):
        axis.axvline(x, color=MARKER_LINE if x == limit else TEXT, linewidth=0.9, zorder=1)
        axis.annotate(text, (x, 1), xycoords=("data", "axes fraction"), xytext=(offset, 0), textcoords="offset points", ha=ha, va="top", fontsize=7.5, color=TEXT_SECONDARY)


def callback_timing_figure(amps):
    """Peak audio callback time for each featured amp on the Rev 1 board
    (make hwtest, November 17, 2026)."""
    peaks = {"Fender": 579, "Vox": 580, "Marshall": 581, "Princeton": 568, "Randall": 568}
    figure = plt.figure(figsize=(WIDTH, 1.6), layout="constrained")
    axis = figure.subplots()
    horizontal_bars(axis, [amp["name"] for amp in amps], [peaks[amp["key"]] for amp in amps], SERIES[0], lambda value: f"{value} µs")
    budget_lines(axis)
    axis.set_xlim(0, 1130)
    axis.set_xticks(range(0, 1001, 200), [f"{value:,}" for value in range(0, 1001, 200)])
    axis.set_xlabel("Peak time to process one 48-sample block (µs)")
    save(figure, "callback_timing")


def engine_speedup_figure():
    """Average callback time after each measured change, from the ledger in
    docs/performance.md. The first two are approximate, from commit messages."""
    steps = [
        ("First engine, 400 MHz (over budget)", 1300, True),
        ("Layer-by-layer blocks, 480 MHz", 630, True),
        ("Code cleanup", 605, False),
        ("Faster leaky ReLU", 592, False),
        ("Leaner delay lines", 583, False),
        ("No byte-at-a-time memcpy", 552, False),
    ]
    figure = plt.figure(figsize=(WIDTH, 2.4), layout="constrained")
    axis = figure.subplots()
    colors = [CRITICAL if value > 1000 else SERIES[0] for _, value, _ in steps]
    labels = {value: f"{'~' if approximate else ''}{value:,} µs" for _, value, approximate in steps}
    horizontal_bars(axis, [label for label, _, _ in steps], [value for _, value, _ in steps], colors, lambda value: labels[value])
    axis.axvline(1000, color=TEXT, linewidth=0.9, zorder=1)
    axis.annotate("Budget 1,000 µs", (1000, 1), xycoords=("data", "axes fraction"), xytext=(4, 0), textcoords="offset points", ha="left", va="top", fontsize=7.5, color=TEXT_SECONDARY)
    axis.set_xlim(0, 1500)
    axis.set_xticks(range(0, 1401, 200), [f"{value:,}" for value in range(0, 1401, 200)])
    axis.set_xlabel("Average time to process one 48-sample block (µs)")
    save(figure, "engine_speedup")


def loopback_levels_figure():
    """Each unwanted product the loopback test measured (make hwtest on the
    Rev 1 board, November 17, 2026), as a level relative to a full-scale
    signal, beside its pass limit. Lower is better on every row.

    The test reports SNR as full-scale output over the idle noise, so the
    noise rows plot -SNR. THD+N is relative to a -1 dBFS tone, crosstalk to
    the driven channel and hum to the converter's full scale: all within
    about 1 dB of full scale. The CPU-load limit is 3 dB above the idle
    noise, and the measured increase was 0.0 dB."""
    results = [
        ("Distortion + noise, −1 dBFS tone", -77.7, -70),
        ("Crosstalk between outputs", -95.6, -60),
        ("Noise, unweighted (SNR 96.5 dB)", -96.5, -85),
        ("Noise, A-weighted (SNR 99.7 dB)", -99.7, -90),
        ("Noise, A-weighted, CPU 80% busy", -99.7 + 0.0, -99.7 + 3),
        ("Mains hum", -108.4, -100),
    ]
    # The critical color at 12 % on white, solid so the PDF has no transparency.
    fail_tint = "#fbe7e7"
    connector = "#9dc8f7"
    band = 0.62

    figure = plt.figure(figsize=(WIDTH, 2.5), layout="constrained")
    axis = figure.subplots()
    rows = np.arange(len(results))
    for row, (_, measured, limit) in zip(rows, results):
        axis.barh(row, 0 - limit, left=limit, height=band, color=fail_tint, zorder=1)
        axis.plot([limit, limit], [row - band / 2, row + band / 2], color=TEXT, linewidth=1.6, solid_capstyle="butt", zorder=3)
        axis.plot([measured, limit], [row, row], color=connector, linewidth=1.4, zorder=2)
        axis.plot(measured, row, "o", markersize=6.5, color=SERIES[0], markeredgecolor=SURFACE, markeredgewidth=1.0, zorder=4)
        axis.annotate(minus(f"{measured:.1f}"), (measured, row), xytext=(-7, 0), textcoords="offset points", ha="right", va="center", fontsize=8, color=TEXT)

    axis.axvline(HARD_STRUM_DBFS, color=MARKER_LINE, linewidth=0.9, linestyle=(0, (3, 2)), zorder=1)
    axis.annotate(minus(f"Hard strum\npeaks at {HARD_STRUM_DBFS} dBFS"), (HARD_STRUM_DBFS, 1), xycoords=("data", "axes fraction"), xytext=(-4, 0), textcoords="offset points", ha="right", va="top", fontsize=7.5, color=TEXT_SECONDARY)

    axis.set_yticks(rows, [label for label, _, _ in results])
    axis.tick_params(axis="y", labelcolor=TEXT)
    # Top to bottom, with room above the first row for the strum label.
    axis.set_ylim(len(results) - 0.5, -1.3)
    axis.grid(axis="y", visible=False)
    axis.spines["bottom"].set_visible(False)
    axis.set_xlim(-125, 0)
    axis.set_xticks(range(-120, 1, 20), [minus(value) for value in range(-120, 1, 20)])
    axis.set_xlabel("Level relative to a full-scale signal (dB); lower is better")
    legend(figure, [
        plt.Line2D([], [], linestyle="none", marker="o", markersize=6.5, color=SERIES[0], markeredgecolor=SURFACE, label="Measured"),
        plt.Line2D([], [], linestyle="none", marker="|", markersize=9, markeredgewidth=1.6, color=TEXT, label="Pass limit"),
        matplotlib.patches.Patch(color=fail_tint, label="Fails the limit"),
    ])
    save(figure, "loopback_levels")


# ------------------------------------------------------------------- cabinet


def cabinet_eq_figure():
    """The cabinet EQ alone: the exact response of its impulse response, with
    each stage marked where it acts."""
    impulse = np.zeros(FS)
    impulse[0] = 1.0
    freqs = np.fft.rfftfreq(FS, 1 / FS)
    response = base.db(np.fft.rfft(base.render("cab", "none", impulse)))

    figure = plt.figure(figsize=(WIDTH, 2.6), layout="constrained")
    axis = figure.subplots()
    axis.axhline(0, color=AXIS, linewidth=0.8)
    axis.semilogx(freqs[1:], response[1:], color=SERIES[0], linewidth=1.6)

    # One marker per stage; the low-pass stages share a corner, so they are
    # labelled once with their combined slope.
    stages = base.cabinet_stages()
    low_passes = sum(1 for shape, *_ in stages if shape == "LowPass")
    labelled = set()
    for shape, frequency, _, gain in stages:
        if (shape, frequency) in labelled:
            continue
        labelled.add((shape, frequency))
        if shape == "HighPass":
            text, offset, ha = f"High-pass {base.hz(frequency)}", (8, -14), "left"
        elif shape == "LowPass":
            text, offset, ha = f"Low-pass {base.hz(frequency)},\n{12 * low_passes} dB/octave", (8, 2), "left"
        else:
            text, offset, ha = minus(f"{gain:+g} dB at {base.hz(frequency)}"), (0, 9) if gain > 0 else (0, -16), "center"
        level = np.interp(frequency, freqs, response)
        axis.plot(frequency, level, "o", color=SERIES[0], markersize=5, markeredgecolor=SURFACE, markeredgewidth=1.2, zorder=3)
        axis.annotate(text, (frequency, level), xytext=offset, textcoords="offset points", ha=ha, fontsize=7.5, color=TEXT_SECONDARY)

    axis.set_xlim(20, 20000)
    axis.set_ylim(-60, 12)
    log_frequency_axis(axis, [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000], ["20", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k"])
    dbfs_ticks(axis, "y", range(-60, 11, 10))
    axis.set_ylabel("Gain (dB)")
    save(figure, "cabinet_eq")


def cabinet_effect_figure(amps):
    """For each featured amp whose capture has no speaker, the average spectrum
    of a hard-strummed riff with and without the cabinet EQ, and how much
    energy above the low-pass corner it removes."""
    amps = [amp for amp in amps if not amp["includes_cabinet"]]
    riff = base.guitar_riff(peak=10 ** (HARD_STRUM_DBFS / 20))
    corner = max(frequency for shape, frequency, *_ in base.cabinet_stages() if shape == "LowPass")

    figure = plt.figure(figsize=(WIDTH, 2.6), layout="constrained")
    legend(figure, [
        plt.Line2D([], [], color=REFERENCE, linewidth=1.8, label="Amp only"),
        plt.Line2D([], [], color=TEXT, linewidth=1.4, label="With cabinet EQ (amp color)"),
    ])
    axes = figure.subplots(1, len(amps), sharey=True)
    SUMMARY["cabinet_above_corner_db"] = {}

    for column, (axis, amp) in enumerate(zip(axes, amps)):
        spectra = []
        for cabinet in (False, True):
            output = play(amp, riff, cabinet=cabinet)
            freqs, power_db = base.welch_db(output - output.mean())
            spectra.append(10 ** (power_db / 10))

        # Fizz: energy above the low-pass corner, with the cabinet over without.
        amp_only, with_cab = spectra
        above = freqs > corner
        change = 10 * np.log10(np.sum(with_cab[above]) / np.sum(amp_only[above]))
        SUMMARY["cabinet_above_corner_db"][amp["name"]] = round(float(change), 1)

        centres, amp_only_db = base.smooth_sixth_octave(freqs, amp_only)
        _, with_cab_db = base.smooth_sixth_octave(freqs, with_cab)
        axis.semilogx(centres, amp_only_db, color=REFERENCE, linewidth=1.8)
        axis.semilogx(centres, with_cab_db, color=amp["color"], linewidth=1.4)
        axis.fill_between(centres, with_cab_db, amp_only_db, where=centres > corner, color=amp["color"], alpha=0.12, linewidth=0)
        axis.text(0.04, 0.2, minus(f"{change:.0f} dB above {base.hz(corner)}"), transform=axis.transAxes, ha="left", va="bottom", fontsize=9, fontweight="bold")
        axis.set_title(amp["name"])
        axis.set_xlim(40, 18000)
        log_frequency_axis(axis)
        if column == 0:
            axis.set_ylabel("Power (dB)")
            axis.yaxis.set_major_formatter(matplotlib.ticker.FuncFormatter(lambda value, _: minus(f"{value:g}")))

    save(figure, "cabinet_effect")


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    all_amps = load_amps()
    amps = featured(all_amps)

    breakup_waveforms_figure(amps)
    gain_curve_figure(amps)
    harmonics_figure(amps)
    frequency_response_figure(amps)
    note_decay_figure(amps)
    accuracy_figure(all_amps, amps)
    callback_timing_figure(amps)
    engine_speedup_figure()
    loopback_levels_figure()
    cabinet_eq_figure()
    cabinet_effect_figure(amps)

    (OUT / "summary.json").write_text(json.dumps(SUMMARY, indent=2) + "\n")
    print(f"wrote {(OUT / 'summary.json').relative_to(ROOT)}")


if __name__ == "__main__":
    main()
