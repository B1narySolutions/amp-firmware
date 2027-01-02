"""Checks the main firmware through its serial keys: each amp's callback timing, then model
switches."""

from __future__ import annotations

import re
import time

from device import SerialPort

# What src/main.cpp and src/diagnostics.cpp print.
SWITCH = re.compile(r">>> (?:(?P<amp>.*?) (?P<result>loaded|FAILED to load)|bypass)$")
STATUS = re.compile(
    r"\[\w+\s+.*?\]\s+cab \S+"
    r"\s+avg\s+\d+% \(\s*(?P<avg_us>\d+) us\)"
    r"\s+peak\s+\d+% \(\s*(?P<peak_us>\d+) us\)"
    r"\s+headroom\s+(?P<headroom_us>-?\d+) us"
    r"\s+blocks\s+\d+\s+overruns (?P<overruns>\d+)"
)
CALLBACK_ALLOCATIONS = re.compile(r"ERROR: (\d+) allocations in the audio callback")

BYPASS_KEY = "0"
AMP_KEYS = "12345"
BOOT_KEY = "1"


class FirmwareConsole:
    def __init__(self, port):
        self._serial = SerialPort(port, timeout=0.2)
        # Counted from every line read, because the firmware reports each allocation only once.
        self.callback_allocations = 0

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self._serial.close()

    def read_for(self, seconds):
        return list(self._lines(seconds))

    def select(self, key, timeout=10.0):
        """Returns the firmware's SWITCH match, or None if it didn't answer, and the seconds it took."""
        # Read out what is waiting rather than discarding it, so an ERROR line
        # in it still counts.
        while self._serial.in_waiting:
            self._read_line()
        start = time.monotonic()
        self._serial.write(key.encode())
        switch = next(filter(None, map(SWITCH.search, self._lines(timeout))), None)
        return switch, time.monotonic() - start

    def _lines(self, seconds):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            line = self._read_line()
            if line:
                yield line

    def _read_line(self):
        line = self._serial.readline().decode(errors="replace").strip()
        if match := CALLBACK_ALLOCATIONS.search(line):
            self.callback_allocations += int(match[1])
        return line


def loaded(switch):
    return switch is not None and switch["result"] != "FAILED to load"


def status_summary(lines):
    reports = [
        {key: int(value) for key, value in match.groupdict().items()} for match in map(STATUS.search, lines) if match
    ]
    # The first status line can include the block that loaded the model.
    reports = reports[1:] or reports
    if not reports:
        return {}
    return {
        "avg_us": max(r["avg_us"] for r in reports),
        "peak_us": max(r["peak_us"] for r in reports),
        "headroom_us": min(r["headroom_us"] for r in reports),
        "overruns": sum(r["overruns"] for r in reports),
        "status_lines": len(reports),
    }


def measure_amp(console, key, seconds):
    switch, _ = console.select(key)
    if switch is None:
        return {"key": key, "error": "no reply"}
    allocations_before = console.callback_allocations
    lines = console.read_for(seconds)
    return {
        "key": key,
        "name": switch["amp"] or "bypass",
        "loaded": loaded(switch),
        "callback_allocations": console.callback_allocations - allocations_before,
        **status_summary(lines),
    }


def measure_switches(console, count):
    times = []
    for i in range(count):
        switch, seconds = console.select(AMP_KEYS[i % len(AMP_KEYS)])
        if loaded(switch):
            times.append(seconds)
    return {
        "switches": count,
        "switch_failures": count - len(times),
        "switch_seconds_max": round(max(times), 3) if times else None,
        "switch_seconds_mean": round(sum(times) / len(times), 3) if times else None,
    }


def measure(console, log=print, seconds_per_amp=5, switches=30):
    amps = []
    # The firmware ignores a key for what is already selected, and it boots into amp 1, so
    # bypass goes first.
    for key in BYPASS_KEY + AMP_KEYS:
        amp = measure_amp(console, key, seconds_per_amp)
        log(f"  {amp.get('name', key)}: peak {amp.get('peak_us')} us, overruns {amp.get('overruns')}")
        amps.append(amp)

    switching = measure_switches(console, switches)
    log(f"  {switches} switches, {switching['switch_failures']} failed")

    console.select(BOOT_KEY)
    # Long enough for a status report that covers the last switches.
    console.read_for(1.5)
    return {
        "amps": amps,
        **switching,
        "load_failures": sum(not amp.get("loaded", False) for amp in amps),
        "max_peak_us": max(amp.get("peak_us", 0) for amp in amps),
        "total_overruns": sum(amp.get("overruns", 0) for amp in amps),
        "callback_allocations": console.callback_allocations,
    }


def run(port):
    with FirmwareConsole(port) as console:
        console.read_for(2.0)
        return measure(console)
