"""A board with a loopback cable and known imperfections, which test_hwtest.py checks that the
suite measures back."""

import numpy as np

from analysis import BLOCK_SIZE, SAMPLE_RATE, from_db
from device import PROTOCOL, CallbackTiming, DeviceError

# Calculated from the schematics, with a 1 Vrms Daisy output. By (output, input), as in suite.py.
LOOP_GAIN_DB = {
    "rev2": {(1, 0): -2.9, (0, 0): -7.2, (0, 1): -29.2},
    "combined": {(1, 0): -3.0, (0, 0): -3.0, (0, 1): -25.0},
}
HIGH_PASS_HZ = 5.0
LOW_PASS_HZ = 22000.0


def band_limit(x):
    """One-pole high-pass and low-pass, like the coupling capacitors and the codec's filters."""
    high_pass = np.exp(-2 * np.pi * HIGH_PASS_HZ / SAMPLE_RATE)
    low_pass = np.exp(-2 * np.pi * LOW_PASS_HZ / SAMPLE_RATE)
    y = np.empty_like(x)
    previous = high = low = 0.0
    for i, sample in enumerate(x):
        high = high_pass * (high + sample - previous)
        previous = sample
        low = (1 - low_pass) * high + low_pass * low
        y[i] = low
    return y


def distort(x):
    return x + 3e-4 * x**2 - 1e-3 * x**3


class SimulatedDevice:
    port = "simulated"
    latency = 107
    noise_dbfs = -100.0
    load_noise_db = 2.0
    hum_dbfs = -110.0
    hum_hz = 60.0
    crosstalk_db = -80.0
    supply_volts = 4.95

    def __init__(self, loop=(1, 0), dropout_at=None, seed=1, powered=True, board="rev2"):
        """loop is the cable's (output, input), or None without one."""
        self.loop = loop
        self.board = board
        self.powered = powered
        self.dropout_at = dropout_at
        self.gain_db = LOOP_GAIN_DB[board].get(loop, 0.0)
        self._rng = np.random.default_rng(seed)
        self._load = 0

    def identify(self):
        return {
            "proto": PROTOCOL,
            "audio_board": self.board,
            "board": "simulated",
            "sr": str(SAMPLE_RATE),
            "block": str(BLOCK_SIZE),
            "maxframes": "960000",
            "sdram": "ok",
            "supply_mv": "4950" if self.powered else "0",
        }

    def set_load(self, percent):
        self._load = percent

    def close(self):
        pass

    def play_record(self, stimulus):
        if not self.powered:
            raise DeviceError("ERR +5V is low (0 mV), so the outputs are silent: power the board")
        stimulus = np.asarray(stimulus, dtype=np.float64)
        frames = len(stimulus)
        recording = np.zeros((frames, 2))
        if self.loop:
            output, input_ = self.loop
            recording[:, input_] = self._through_cable(stimulus, output)
        recording += self._noise(frames) + self._hum(frames)[:, None]
        if self.dropout_at is not None:
            recording[self.dropout_at : self.dropout_at + BLOCK_SIZE] = 0.0
        return recording, self._timing(frames // BLOCK_SIZE, 100 + 8 * self._load)

    def record_sense(self, blocks):
        volts = (self.supply_volts if self.powered else 0.0) + 0.002 * self._rng.standard_normal(blocks)
        headphones_in = self.loop is not None and self.loop[0] == 0
        return np.stack([volts, np.full(blocks, float(headphones_in))], axis=1), self._timing(blocks, 20)

    def _through_cable(self, stimulus, output):
        mix = stimulus[:, output] + from_db(self.crosstalk_db) * stimulus[:, 1 - output]
        # Both boards' headphone amps invert.
        if output == 0:
            mix = -mix
        delayed = np.concatenate([np.zeros(self.latency), mix])[: len(mix)]
        return distort(band_limit(delayed * from_db(self.gain_db)))

    def _noise(self, frames):
        level_dbfs = self.noise_dbfs + (self.load_noise_db if self._load else 0.0)
        return from_db(level_dbfs) / np.sqrt(2) * self._rng.standard_normal((frames, 2))

    def _hum(self, frames):
        t = np.arange(frames) / SAMPLE_RATE
        return from_db(self.hum_dbfs) * np.sin(2 * np.pi * self.hum_hz * t)

    @staticmethod
    def _timing(callbacks, max_us):
        return CallbackTiming(callbacks=callbacks, max_us=max_us, overruns=0)
