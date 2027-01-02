"""The link to a board running the test firmware. src/hwtest/main.cpp describes the protocol."""

from __future__ import annotations

import contextlib
import glob
import os
import re
import termios
import time
import zlib
from dataclasses import dataclass
from typing import Protocol

import numpy as np
import serial

from analysis import SAMPLE_RATE

PROTOCOL = "2"
PORT_PATTERNS = ("/dev/cu.usbmodem*", "/dev/ttyACM*")


class DeviceError(RuntimeError):
    pass


class ConnectionFailed(DeviceError):
    """The serial port could not be opened, or went away while in use."""


# pyserial's SerialException is an OSError, but it lets termios.error out of opening a port and of
# reset_input_buffer, and a plain OSError out of in_waiting and close.
SERIAL_ERRORS = (OSError, termios.error)


class SerialPort:
    """A pyserial port whose errors are all ConnectionFailed."""

    def __init__(self, port, timeout):
        self.port = port
        try:
            self._serial = serial.Serial(port, 115200, timeout=timeout)
        except SERIAL_ERRORS as error:
            raise ConnectionFailed(f"Could not open {port}: {error}") from error

    def close(self):
        # Closing a port whose board is gone can fail, and would hide the error that led here.
        with contextlib.suppress(*SERIAL_ERRORS):
            self._serial.close()

    @property
    def in_waiting(self):
        with self._reporting_loss():
            return self._serial.in_waiting

    def read(self, size):
        with self._reporting_loss():
            return self._serial.read(size)

    def readline(self):
        with self._reporting_loss():
            return self._serial.readline()

    def write(self, data):
        with self._reporting_loss():
            self._serial.write(data)

    def reset_input_buffer(self):
        with self._reporting_loss():
            self._serial.reset_input_buffer()

    @contextlib.contextmanager
    def _reporting_loss(self):
        try:
            yield
        except SERIAL_ERRORS as error:
            raise ConnectionFailed(
                f"Lost the connection to {self.port} (cable unplugged, or the board reset): {error}"
            ) from error


@dataclass(frozen=True)
class CallbackTiming:
    callbacks: int
    max_us: int
    overruns: int


class Device(Protocol):
    port: str

    def identify(self) -> dict[str, str]: ...

    def set_load(self, percent: int) -> None: ...

    def play_record(self, stimulus: np.ndarray) -> tuple[np.ndarray, CallbackTiming]:
        """Plays (frames, 2) samples and returns what both inputs recorded meanwhile."""

    def record_sense(self, blocks: int) -> tuple[np.ndarray, CallbackTiming]:
        """Returns (blocks, 2) readings: +5V in volts, and 1 with headphones in or 0 without."""

    def close(self) -> None: ...


def find_port(timeout=15.0):
    patterns = (glob.escape(os.environ["PORT"]),) if os.environ.get("PORT") else PORT_PATTERNS
    deadline = time.monotonic() + timeout
    while True:
        ports = sorted(port for pattern in patterns for port in glob.glob(pattern))
        if len(ports) == 1:
            return ports[0]
        if len(ports) > 1:
            raise DeviceError("Several USB serial ports; choose one with PORT=...: " + ", ".join(ports))
        if time.monotonic() > deadline:
            raise DeviceError("No USB serial port found. Is the Seed connected and running (not in DFU mode)?")
        time.sleep(0.25)


def parse_fields(line):
    return dict(re.findall(r"(\w+)=(\S+)", line))


def crc32_hex(data):
    return f"{zlib.crc32(data):08x}"


class SerialDevice:
    def __init__(self, port, timeout=5.0):
        self.port = port
        self._serial = SerialPort(port, timeout)

    def close(self):
        self._serial.close()

    def identify(self, attempts=8):
        for _ in range(attempts):
            self._serial.reset_input_buffer()
            try:
                reply = self._command("id", timeout=1.5)
            except ConnectionFailed:
                raise
            except DeviceError:
                continue
            if reply.startswith("HWTEST"):
                return self._check_protocol(parse_fields(reply))
        raise DeviceError(f"{self.port} is not running the hardware test firmware (make hwtest-upload)")

    def set_load(self, percent):
        self._command(f"load {percent}")

    def play_record(self, stimulus):
        frames = len(stimulus)
        self._upload(np.ascontiguousarray(stimulus, dtype="<f4").tobytes(), frames)
        return self._record(f"run {frames}", frames / SAMPLE_RATE + 10.0)

    def record_sense(self, blocks):
        return self._record(f"sense {blocks}", blocks / 1000.0 + 10.0)

    @staticmethod
    def _check_protocol(fields):
        # Older test firmware plays without checking that +5V is up.
        if fields.get("proto") != PROTOCOL:
            raise DeviceError(
                f"The board runs another version of the test firmware (protocol {fields.get('proto')}, "
                f"not {PROTOCOL}): run make hwtest-upload"
            )
        return fields

    def _command(self, text, timeout=10.0):
        self._serial.write(f"{text}\n".encode())
        return self._read_reply(timeout)

    def _read_reply(self, timeout=10.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            line = self._serial.readline().decode(errors="replace").strip()
            if line.startswith("ERR"):
                raise DeviceError(line)
            if line:
                return line
        raise DeviceError("No reply from the board")

    def _upload(self, payload, frames):
        self._serial.write(f"put {frames}\n".encode())
        self._serial.write(payload)
        reply = self._read_reply(timeout=30.0 + len(payload) / 200e3)
        expected = crc32_hex(payload)
        if parse_fields(reply).get("crc") != expected:
            raise DeviceError(f"Upload corrupted: {reply} (expected crc={expected})")

    def _record(self, command, timeout):
        header = parse_fields(self._command(command, timeout))
        size = int(header["bytes"])
        data = self._read_bytes(size, timeout)
        if len(data) != size or crc32_hex(data) != header["crc"]:
            raise DeviceError(f"Recording corrupted or incomplete ({len(data)} of {size} bytes)")
        if self._read_reply() != "END":
            raise DeviceError("Missing END after the recording")
        recording = np.frombuffer(data, dtype="<f4").reshape(-1, 2).astype(np.float64)
        timing = CallbackTiming(int(header["callbacks"]), int(header["max_us"]), int(header["overruns"]))
        return recording, timing

    def _read_bytes(self, size, timeout):
        data = bytearray()
        deadline = time.monotonic() + timeout
        while len(data) < size and time.monotonic() < deadline:
            data += self._serial.read(size - len(data))
        return bytes(data)
