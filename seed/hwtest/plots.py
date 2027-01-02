"""Draws the report's plots."""

import matplotlib

matplotlib.use("Agg")

import matplotlib.pyplot as plt
import numpy as np

from analysis import SAMPLE_RATE
from suite import LOAD_PERCENT


def plot_noise(data):
    fig, ax = plt.subplots(figsize=(9, 4.5))
    for spectrum, label in ((data.noise, "idle"), (data.noise_load, f"CPU at {LOAD_PERCENT} %")):
        if spectrum is not None:
            ax.semilogx(spectrum.freqs[1:], spectrum.level_db[1:], label=label, linewidth=0.8)
    ax.set(
        xlim=(10, 24000),
        xlabel="Frequency (Hz)",
        ylabel="Level (dBFS, sine-calibrated)",
        title="Input noise spectrum, silence out",
    )
    ax.grid(True, which="both", alpha=0.3)
    ax.legend()
    return fig


def plot_frequency_response(data):
    freqs, level = data.sweep.response
    swept = (freqs >= 10) & (freqs <= 23000)
    fig, ax = plt.subplots(figsize=(9, 4.5))
    ax.semilogx(freqs[swept], level[swept])
    ax.set(
        xlim=(10, 24000),
        ylim=(-12, 3),
        xlabel="Frequency (Hz)",
        ylabel="dB re 1 kHz",
        title="Loopback frequency response (1/12 octave)",
    )
    ax.grid(True, which="both", alpha=0.3)
    return fig


def plot_impulse_response(data):
    latency = data.sweep.latency_samples
    latency_ms = latency / SAMPLE_RATE * 1000
    start = max(int(latency) - 48, 0)
    samples = np.arange(start, start + 480)
    fig, ax = plt.subplots(figsize=(9, 3.5))
    ax.plot(samples / SAMPLE_RATE * 1000, data.sweep.impulse_response[samples])
    ax.axvline(latency_ms, color="gray", linestyle=":")
    ax.set(
        xlabel="Time after the stimulus (ms)",
        ylabel="Amplitude",
        title=f"Impulse response: latency {latency_ms:.2f} ms",
    )
    ax.grid(True, alpha=0.3)
    return fig


def plot_linearity(data):
    out_levels = [row["out_dbfs"] for row in data.linearity]
    fig, axes = plt.subplots(1, 2, figsize=(10, 4))
    for ax, key, ylabel, title in (
        (axes[0], "gain_db", "Loop gain (dB)", "Gain vs level"),
        (axes[1], "thdn_db", "THD+N (dB)", "THD+N vs level, 1 kHz"),
    ):
        ax.plot(out_levels, [row[key] for row in data.linearity], marker="o")
        ax.set(xlabel="Output level (dBFS)", ylabel=ylabel, title=title)
        ax.grid(True, alpha=0.3)
    return fig


PLOTS = (
    ("noise_spectrum.png", "noise", plot_noise),
    ("frequency_response.png", "sweep", plot_frequency_response),
    ("impulse_response.png", "sweep", plot_impulse_response),
    ("linearity.png", "linearity", plot_linearity),
)


def save_plots(data, out_dir):
    """Draws a plot for each test that ran and returns the file names."""
    saved = []
    for name, needed, draw in PLOTS:
        if getattr(data, needed) is None:
            continue
        fig = draw(data)
        fig.tight_layout()
        fig.savefig(out_dir / name, dpi=130)
        plt.close(fig)
        saved.append(name)
    return saved
