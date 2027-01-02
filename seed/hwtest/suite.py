"""The measurements, in the order they run. Each returns the values results.json keeps."""

from __future__ import annotations

import struct
from dataclasses import dataclass

import numpy as np

import analysis as an

LOAD_PERCENT = 80
LOOPBACK_GAIN_DB = -40.0
TONE_HZ = 1000.0

# Channel numbers, the same on both boards. Output 1 is the speaker send and input 0 the guitar.
HEADPHONES = 0
AUX = 1
CHANNEL_LETTERS = "LR"


@dataclass(frozen=True)
class Connectors:
    """Each channel's jack, by channel number."""

    outputs: tuple[str, str]
    inputs: tuple[str, str]


CONNECTORS = {
    "rev2": Connectors(outputs=("J4", "J5"), inputs=("J1", "J2")),
    # The combined board brings the speaker send out on LINE OUT.
    "combined": Connectors(outputs=("PHONES", "LINE OUT"), inputs=("GUITAR", "AUX IN")),
}


@dataclass(frozen=True)
class SweepPlot:
    response: an.Spectrum
    impulse_response: np.ndarray
    latency_samples: float


@dataclass
class PlotData:
    """What the plots need beyond results.json. None for a test that didn't run."""

    noise: an.Spectrum | None = None
    noise_load: an.Spectrum | None = None
    linearity: list[dict] | None = None
    sweep: SweepPlot | None = None


def write_wav(path, frames):
    """32-bit float, which the standard library's wave module can't write."""
    channels = frames.shape[1]
    data = np.ascontiguousarray(frames, dtype="<f4").tobytes()
    frame_bytes = channels * 4
    header = b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
    header += b"fmt "
    header += struct.pack("<IHHIIHH", 16, 3, channels, an.SAMPLE_RATE, an.SAMPLE_RATE * frame_bytes, frame_bytes, 32)
    header += b"data" + struct.pack("<I", len(data))
    path.write_bytes(header + data)


class Suite:
    def __init__(self, device, out_dir, log=print):
        self.device = device
        self.captures = out_dir / "captures"
        self.captures.mkdir(parents=True, exist_ok=True)
        self.log = log
        self.plot_data = PlotData()
        self.timing = {"max_us": 0, "overruns": 0, "callbacks": 0}

    def run(self, results):
        """Adds each result as soon as it is measured, so a DeviceError loses none before it."""
        identity = results["device"] = self.device.identify()
        tests = results["tests"] = {}

        # First, because the rest analyze the input the loopback reaches.
        self.log("routing: which output reaches which input")
        routing = tests["routing"] = self.routing(CONNECTORS[identity["audio_board"]])
        in_ch = routing["in_channel"]
        if not routing["loopback"]:
            self.log("  no loopback found: measuring the input alone (plug output into input for the full suite)")

        self.log("noise: idle, then with the CPU loaded")
        tests["noise"] = self.noise(in_ch)
        tests["noise_load"] = self.noise_under_load(in_ch, tests["noise"])

        if routing["loopback"]:
            self.log("tones: SNR, THD+N, dynamic range")
            tests["tones"] = self.tones(in_ch, tests["noise"])
            self.log("linearity: -60 to 0 dBFS")
            tests["linearity"] = self.linearity(in_ch)
            self.log("sweep: frequency response and latency")
            tests["sweep"] = self.sweep(in_ch)
            self.log("continuity: 12 s tone under load, looking for dropouts")
            tests["continuity"] = self.continuity(in_ch)

        self.log("board: +5V and headphone detect")
        tests["supply"], tests["headphone_detect"] = self.board_signals(routing)
        self.device.set_load(0)
        tests["timing"] = self.timing

    def capture(self, name, stimulus, load=0):
        self.device.set_load(load)
        recording, timing = self.device.play_record(stimulus)
        write_wav(self.captures / f"{name}_stimulus.wav", stimulus)
        write_wav(self.captures / f"{name}_recording.wav", recording)
        self.timing["max_us"] = max(self.timing["max_us"], timing.max_us)
        self.timing["overruns"] += timing.overruns
        self.timing["callbacks"] += timing.callbacks
        return recording

    def routing(self, connectors):
        played_dbfs = -10.0
        gains = np.zeros((2, 2))
        for out_ch, letter in enumerate(CHANNEL_LETTERS):
            only_this_output = (out_ch == 0, out_ch == 1)
            stimulus = an.stereo(an.tone(TONE_HZ, played_dbfs, 0.8), only_this_output)
            recording = self.capture(f"routing_out{letter}", stimulus)
            for in_ch in range(2):
                metrics = an.tone_metrics(an.settled(recording[:, in_ch], 0.1), TONE_HZ)
                gains[out_ch, in_ch] = metrics.level_dbfs - played_dbfs

        out_ch, in_ch = (int(i) for i in np.unravel_index(np.argmax(gains), gains.shape))
        gain = gains[out_ch, in_ch]
        loopback = bool(gain > LOOPBACK_GAIN_DB)
        return {
            "loopback": loopback,
            "loop": f"{connectors.outputs[out_ch]} to {connectors.inputs[in_ch]}" if loopback else None,
            "out_channel": out_ch,
            "output": CHANNEL_LETTERS[out_ch],
            "input": CHANNEL_LETTERS[in_ch],
            "in_channel": in_ch,
            "loop_gain_db": round(float(gain), 2),
            "crosstalk_db": round(float(gains[1 - out_ch, in_ch] - gain), 1) if loopback else None,
            "gain_matrix_db": {
                f"out{out_letter}_to_in{in_letter}": round(float(gains[o, i]), 1)
                for o, out_letter in enumerate(CHANNEL_LETTERS)
                for i, in_letter in enumerate(CHANNEL_LETTERS)
            },
        }

    def noise(self, in_ch):
        idle, self.plot_data.noise = self._noise_at_load(in_ch, "noise", 0)
        return idle

    def noise_under_load(self, in_ch, idle):
        loaded, self.plot_data.noise_load = self._noise_at_load(in_ch, "noise_load", LOAD_PERCENT)
        loaded["increase_a_db"] = round(loaded["noise_a_dbfs"] - idle["noise_a_dbfs"], 1)
        return loaded

    def _noise_at_load(self, in_ch, name, load):
        recording = an.settled(self.capture(name, an.stereo(an.silence(4.0)), load), 0.5)
        x, other_input = recording[:, in_ch], recording[:, 1 - in_ch]
        spectrum = an.averaged_spectrum(x)
        result = {
            "load_percent": load,
            "noise_dbfs": round(an.noise_dbfs(x), 1),
            "noise_a_dbfs": round(an.noise_dbfs(x, weighted=True), 1),
            "dc_offset_fs": round(float(np.mean(x)), 6),
            "hum": an.mains_hum(spectrum),
            "spurs": an.find_spurs(spectrum),
            "other_input_noise_a_dbfs": round(an.noise_dbfs(other_input, weighted=True), 1),
        }
        return result, spectrum

    def tones(self, in_ch, noise):
        loud = self._tone_at(in_ch, "tone_-1dBFS", -1.0, 2.0)
        quiet = self._tone_at(in_ch, "tone_-60dBFS", -60.0, 3.0)
        # Full-scale out arrives at loud's level + 1 dB; SNR is that over the
        # idle noise. AES17 dynamic range is 60 dB minus the -60 dBFS tone's
        # A-weighted THD+N ratio.
        full_scale = loud.level_dbfs + 1.0
        return {
            "full_scale_out_at_input_dbfs": round(full_scale, 2),
            "snr_db": round(full_scale - noise["noise_dbfs"], 1),
            "snr_a_db": round(full_scale - noise["noise_a_dbfs"], 1),
            "dynamic_range_a_db": round(60.0 - quiet.thdn_a_db, 1),
            "thdn_-1dBFS_db": round(loud.thdn_db, 1),
            "thdn_-1dBFS_percent": round(100 * an.from_db(loud.thdn_db), 4),
            "thd_-1dBFS_db": round(loud.thd_db, 1),
            "harmonics_-1dBFS_dbc": loud.harmonics_dbc,
        }

    def _tone_at(self, in_ch, name, dbfs, seconds):
        recording = self.capture(name, an.stereo(an.tone(TONE_HZ, dbfs, seconds)))
        return an.tone_metrics(an.settled(recording[:, in_ch]), TONE_HZ)

    def linearity(self, in_ch):
        levels = np.arange(-60.0, 0.1, 3.0)
        stimulus = np.concatenate([an.tone(TONE_HZ, level, 0.3) for level in levels])
        recording = self.capture("linearity", an.stereo(stimulus))[:, in_ch]
        rows = [
            self._linearity_row(float(level), segment)
            for level, segment in zip(levels, np.split(recording, len(levels)))
        ]
        self.plot_data.linearity = rows

        gains = [row["gain_db"] for row in rows]
        reference = next(row["gain_db"] for row in rows if row["out_dbfs"] == -21.0)
        return {
            "rows": rows,
            "gain_spread_db": round(max(gains) - min(gains), 2),
            "compression_starts_dbfs": next(
                (row["out_dbfs"] for row in rows if row["gain_db"] < reference - 0.5), None
            ),
            "clipping_starts_dbfs": self._clipping_start(rows),
        }

    @staticmethod
    def _linearity_row(out_dbfs, segment):
        metrics = an.tone_metrics(an.settled(segment), TONE_HZ)
        return {
            "out_dbfs": out_dbfs,
            "in_dbfs": round(metrics.level_dbfs, 2),
            "gain_db": round(metrics.level_dbfs - out_dbfs, 2),
            "thdn_db": round(metrics.thdn_db, 1),
            "thd_db": round(metrics.thd_db, 1),
        }

    @staticmethod
    def _clipping_start(rows):
        """Clipping shows as harmonics (THD above 1 %) at every level from its start up to full
        scale. Quiet levels alone can pass 1 % on noise."""
        start = None
        for row in reversed(rows):
            if row["thd_db"] <= -40.0:
                break
            start = row["out_dbfs"]
        return start

    def sweep(self, in_ch):
        played = np.concatenate([an.log_sweep(10.0, 23000.0, -12.0, 5.0), an.silence(1.5)])
        recording = self.capture("sweep", an.stereo(played))[:, in_ch]
        ir = an.impulse_response(played, recording)
        latency, polarity = an.latency_and_polarity(ir)
        response = an.smooth_octave(an.frequency_response(ir, latency))
        self.plot_data.sweep = SweepPlot(response, ir, latency)
        return {
            "latency_samples": round(latency, 2),
            "latency_ms": round(latency / an.SAMPLE_RATE * 1000.0, 3),
            "polarity": "inverted" if polarity < 0 else "normal",
            **an.response_summary(response),
        }

    def continuity(self, in_ch):
        freq, seconds = 997.0, 12.0
        recording = self.capture("continuity", an.stereo(an.tone(freq, -6.0, seconds)), LOAD_PERCENT)
        glitches = an.find_glitches(an.settled(recording[:, in_ch], 0.2), freq)
        return {
            "seconds": seconds,
            "load_percent": LOAD_PERCENT,
            "glitches": len(glitches.samples),
            "glitch_samples": glitches.samples[:20],
            "residual_dbfs": round(glitches.residual_dbfs, 1),
            "threshold_dbfs": round(glitches.threshold_dbfs, 1),
        }

    def board_signals(self, routing):
        readings, _ = self.device.record_sense(1000)
        volts, plugged = readings[:, 0], readings[:, 1] > 0.5
        supply = {"mean_v": round(float(volts.mean()), 3), "peak_to_peak_v": round(float(np.ptp(volts)), 4)}
        detect = {"plugged_in": bool(plugged.mean() > 0.5), "changes": int(np.count_nonzero(np.diff(plugged)))}
        if routing["loopback"]:
            detect["matches_loop"] = detect["plugged_in"] == (routing["out_channel"] == HEADPHONES)
        return supply, detect
