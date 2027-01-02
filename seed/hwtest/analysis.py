"""Test signals and the measurements made on their recordings.

Levels are in dBFS where a full-scale sine is 0 dBFS (AES17): a sine's level is 20 log10(peak),
and noise is 20 log10(rms * sqrt(2)). The board's input and output share one sample clock, so a
tone's frequency in the recording is exactly the one played, and a least-squares fit at that
frequency separates it from noise and distortion without windowing."""

from __future__ import annotations

from dataclasses import dataclass
from typing import NamedTuple

import numpy as np

SAMPLE_RATE = 48000
BLOCK_SIZE = 48
AUDIO_BAND = (20.0, 20000.0)
SMALLEST_RATIO = 1e-30


def db(ratio):
    return 20.0 * np.log10(np.maximum(ratio, SMALLEST_RATIO))


def from_db(level):
    return 10 ** (level / 20.0)


def rms_dbfs(rms):
    return db(rms * np.sqrt(2.0))


def stereo(mono, channels=(True, True)):
    out = np.zeros((len(mono), 2), dtype=np.float32)
    out[:, np.flatnonzero(channels)] = np.asarray(mono)[:, None]
    return out


def fade(x, seconds=0.01):
    n = min(int(seconds * SAMPLE_RATE), len(x) // 2)
    if n == 0:
        return x
    ramp = 0.5 - 0.5 * np.cos(np.linspace(0.0, np.pi, n))
    x = x.copy()
    x[:n] *= ramp
    x[-n:] *= ramp[::-1]
    return x


def tone(freq, dbfs, seconds):
    t = np.arange(int(seconds * SAMPLE_RATE)) / SAMPLE_RATE
    return fade(from_db(dbfs) * np.sin(2 * np.pi * freq * t))


def silence(seconds):
    return np.zeros(int(seconds * SAMPLE_RATE))


def log_sweep(start_hz, end_hz, dbfs, seconds):
    t = np.arange(int(seconds * SAMPLE_RATE)) / SAMPLE_RATE
    k = np.log(end_hz / start_hz)
    phase = 2 * np.pi * start_hz * seconds / k * (np.exp(t * k / seconds) - 1.0)
    return fade(from_db(dbfs) * np.sin(phase), 0.05)


def settled(x, skip_seconds=0.05):
    """Drops the start and end of a segment, where the fades and the analog
    coupling capacitors are still settling."""
    n = int(skip_seconds * SAMPLE_RATE)
    return x[n : len(x) - n]


def a_weighting(freqs):
    """IEC 61672 A-weighting as a linear magnitude, 0 dB at 1 kHz."""
    f2 = np.asarray(freqs, dtype=float) ** 2
    ra = (12194.0**2 * f2**2) / ((f2 + 20.6**2) * np.sqrt((f2 + 107.7**2) * (f2 + 737.9**2)) * (f2 + 12194.0**2))
    return ra * from_db(2.0)


def band_rms(x, weighted=False):
    x = np.asarray(x, dtype=float)
    x = x - x.mean()
    n = len(x)
    window = np.hanning(n)
    power = np.abs(np.fft.rfft(x * window)) ** 2
    power[1:-1] *= 2.0
    freqs = np.fft.rfftfreq(n, 1.0 / SAMPLE_RATE)
    if weighted:
        power = power * a_weighting(freqs) ** 2
    in_band = (freqs >= AUDIO_BAND[0]) & (freqs <= AUDIO_BAND[1])
    return np.sqrt(power[in_band].sum() / (n * np.sum(window**2)))


def noise_dbfs(x, weighted=False):
    return float(rms_dbfs(band_rms(x, weighted)))


def flat_top(size):
    """HFT95 flat-top window: a sine reads its true level within 0.01 dB
    wherever it falls between bins, which a Hann window misses by up to 1.4 dB."""
    z = 2 * np.pi * np.arange(size) / size
    coefficients = (1.0, -1.9383379, 1.3045202, -0.4028270, 0.0350665)
    return sum(c * np.cos(k * z) for k, c in enumerate(coefficients))


class Spectrum(NamedTuple):
    freqs: np.ndarray
    level_db: np.ndarray


def averaged_spectrum(x, size=16384):
    """Welch average of flat-top segments, scaled so a sine reads its level
    in dBFS. The noise floor reads per bin, so it sits far below the band's
    total noise."""
    x = np.asarray(x, dtype=float)
    x = x - x.mean()
    window = flat_top(size)
    starts = range(0, max(len(x) - size, 0) + 1, size // 2)
    power = np.mean([np.abs(np.fft.rfft(x[s : s + size] * window)) ** 2 for s in starts], axis=0)
    amplitude = 2.0 * np.sqrt(power) / window.sum()
    return Spectrum(np.fft.rfftfreq(size, 1.0 / SAMPLE_RATE), db(amplitude))


def find_spurs(spectrum, threshold_db=12.0, count=8):
    """The loudest local peaks that stand out from the median of the bins around them."""
    freqs, level = spectrum
    half_width = 32
    spurs = []
    for i in range(1, len(level) - 1):
        in_band = AUDIO_BAND[0] <= freqs[i] <= AUDIO_BAND[1]
        if not in_band or level[i] < level[i - 1] or level[i] <= level[i + 1]:
            continue
        above_floor = level[i] - np.median(level[max(0, i - half_width) : i + half_width + 1])
        if above_floor > threshold_db:
            spurs.append(
                {
                    "freq_hz": round(float(freqs[i]), 1),
                    "level_dbfs": round(float(level[i]), 1),
                    "above_floor_db": round(float(above_floor), 1),
                }
            )
    spurs.sort(key=lambda spur: spur["level_dbfs"], reverse=True)
    return spurs[:count]


def mains_hum(spectrum):
    """The strongest harmonic of 50 or 60 Hz, up to 1 kHz."""
    freqs, level = spectrum
    strongest = {"freq_hz": None, "level_dbfs": -200.0}
    for mains in (50.0, 60.0):
        for harmonic in range(1, int(1000 // mains) + 1):
            i = int(np.argmin(np.abs(freqs - harmonic * mains)))
            peak = level[max(0, i - 2) : i + 3].max()
            if peak > strongest["level_dbfs"]:
                strongest = {"freq_hz": harmonic * mains, "level_dbfs": round(float(peak), 1)}
    return strongest


class ToneFit(NamedTuple):
    # Peak amplitudes; index 0 is the fundamental.
    amplitudes: np.ndarray
    residual: np.ndarray


def fit_tone(x, freq, harmonics=1):
    x = np.asarray(x, dtype=float)
    t = np.arange(len(x)) / SAMPLE_RATE
    columns = [np.ones_like(t)]
    for k in range(1, harmonics + 1):
        if k * freq < SAMPLE_RATE / 2:
            columns += [np.cos(2 * np.pi * k * freq * t), np.sin(2 * np.pi * k * freq * t)]
    basis = np.stack(columns, axis=1)
    coefficients, *_ = np.linalg.lstsq(basis, x, rcond=None)
    return ToneFit(np.hypot(coefficients[1::2], coefficients[2::2]), x - basis @ coefficients)


@dataclass(frozen=True)
class ToneMetrics:
    level_dbfs: float
    thdn_db: float
    thdn_a_db: float
    thd_db: float
    # Harmonics 2 to 6, relative to the fundamental.
    harmonics_dbc: list[float]


def tone_metrics(x, freq):
    fit = fit_tone(x, freq)
    level = fit.amplitudes[0]

    def thdn_db(weighted):
        return float(db(band_rms(fit.residual, weighted) * np.sqrt(2) / max(level, SMALLEST_RATIO)))

    fundamental, *overtones = fit_tone(x, freq, harmonics=10).amplitudes
    fundamental = max(fundamental, SMALLEST_RATIO)
    return ToneMetrics(
        level_dbfs=float(db(level)),
        thdn_db=thdn_db(weighted=False),
        thdn_a_db=thdn_db(weighted=True),
        thd_db=float(db(np.sqrt(np.sum(np.square(overtones))) / fundamental)),
        harmonics_dbc=[round(float(db(a / fundamental)), 1) for a in overtones[:5]],
    )


def impulse_response(played, recorded):
    n = 1 << int(np.ceil(np.log2(len(played) + len(recorded))))
    p = np.fft.rfft(played, n)
    r = np.fft.rfft(recorded, n)
    power = np.abs(p) ** 2
    return np.fft.irfft(r * np.conj(p) / (power + 1e-6 * power.max()), n)


def latency_and_polarity(ir):
    """The peak's position in samples, interpolated between them, and its sign."""
    peak = int(np.argmax(np.abs(ir[: len(ir) // 2])))
    polarity = 1 if ir[peak] > 0 else -1
    if peak == 0:
        return 0.0, polarity
    before, at, after = np.abs(ir[peak - 1 : peak + 2])
    curvature = before - 2 * at + after
    offset = 0.5 * (before - after) / curvature if curvature != 0 else 0.0
    return float(peak + offset), polarity


def frequency_response(ir, latency_samples, size=65536):
    """In dB relative to 1 kHz. The window is long enough to resolve the coupling capacitors'
    high-pass corners."""
    start = max(int(latency_samples) - 256, 0)
    segment = ir[start : start + size].copy()
    taper = int(0.1 * len(segment))
    segment[-taper:] *= np.hanning(2 * taper)[taper:]
    freqs = np.fft.rfftfreq(size, 1.0 / SAMPLE_RATE)
    level = db(np.abs(np.fft.rfft(segment, size)))
    return Spectrum(freqs, level - np.interp(1000.0, freqs, level))


def smooth_octave(spectrum, fraction=12):
    freqs, level = spectrum
    half_band = 2 ** (0.5 / fraction)
    cumulative = np.concatenate([[0.0], np.cumsum(10 ** (level / 10))])
    low = np.searchsorted(freqs, freqs / half_band)
    high = np.maximum(np.searchsorted(freqs, freqs * half_band, side="right"), low + 1)
    return Spectrum(freqs, 10 * np.log10((cumulative[high] - cumulative[low]) / (high - low)))


def deviation_db(response, low_hz, high_hz):
    """The lowest and highest level between two frequencies."""
    levels = response.level_db[(response.freqs >= low_hz) & (response.freqs <= high_hz)]
    return [round(float(levels.min()), 2), round(float(levels.max()), 2)]


def corner_hz(response, step):
    """The first -3 dB point from 1 kHz, downward for a step of -1 and upward for 1, or None."""
    freqs, level = response
    i = int(np.searchsorted(freqs, 1000.0))
    while 0 < i < len(freqs) - 1 and level[i] > -3.0 and 5.0 < freqs[i] < 23900.0:
        i += step
    return float(freqs[i]) if level[i] <= -3.0 else None


def response_summary(response):
    return {
        "low_corner_hz": corner_hz(response, -1),
        "high_corner_hz": corner_hz(response, 1),
        "dev_20_20k_db": deviation_db(response, 20.0, 20000.0),
        "dev_40_15k_db": deviation_db(response, 40.0, 15000.0),
    }


class Glitches(NamedTuple):
    samples: list[int]
    residual_dbfs: float
    threshold_dbfs: float


def find_glitches(x, freq, threshold_dbfs=-60.0):
    """A dropout or a repeated block leaves a burst in the residual far above the noise."""
    residual = fit_tone(x, freq, harmonics=10).residual
    noise = np.std(residual)
    threshold = max(from_db(threshold_dbfs), 8.0 * noise)
    samples = []
    for i in np.flatnonzero(np.abs(residual) > threshold):
        if not samples or i - samples[-1] > BLOCK_SIZE:
            samples.append(int(i))
    return Glitches(samples, float(rms_dbfs(noise)), float(db(threshold)))
