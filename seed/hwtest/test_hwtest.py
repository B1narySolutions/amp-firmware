"""Checks that the suite measures the simulated board's imperfections back, and that the serial
links understand what the firmware sends."""

import contextlib
import io
import json
import os
import pathlib
import pty
import tempfile
import termios
import unittest
import warnings
import zlib
from unittest import mock

import numpy as np
import serial

import analysis as an
import checks
import firmware_check
import report
import run
from device import CallbackTiming, ConnectionFailed, DeviceError, SerialDevice, SerialPort, find_port
from simulated_device import HIGH_PASS_HZ, SimulatedDevice
from suite import Suite


def setUpModule():
    np.seterr(all="ignore")
    # matplotlib calls pyparsing by names it has deprecated.
    warnings.filterwarnings("ignore", category=DeprecationWarning, module="matplotlib|pyparsing")


class SimulatedRun:
    def __init__(self, test_case, **device_options):
        directory = tempfile.TemporaryDirectory()
        test_case.addClassCleanup(directory.cleanup)
        self.out_dir = pathlib.Path(directory.name)
        self.device = SimulatedDevice(**device_options)
        self.suite = Suite(self.device, self.out_dir, log=lambda *_: None)

    def run(self):
        meta = {"label": "sim", "notes": "", "started": "now", "git": "test", "port": "simulated"}
        results = {"meta": meta}
        self.suite.run(results)
        self.checks = run.write_outputs(results, self.suite.plot_data, self.out_dir)
        self.results = results
        self.tests = results["tests"]
        return self


class LoopbackTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.run_ = SimulatedRun(cls).run()
        cls.device = cls.run_.device
        cls.tests = cls.run_.tests
        # White noise loses this much to A-weighting over 20 Hz-20 kHz.
        freqs = np.linspace(*an.AUDIO_BAND, 100000)
        cls.noise_a_dbfs = cls.device.noise_dbfs + 10 * np.log10(np.mean(an.a_weighting(freqs) ** 2))

    def test_routing(self):
        routing = self.tests["routing"]
        self.assertEqual(routing["loop"], "J5 to J1")
        self.assertAlmostEqual(routing["loop_gain_db"], self.device.gain_db, delta=0.2)
        self.assertAlmostEqual(routing["crosstalk_db"], self.device.crosstalk_db, delta=2.0)

    def test_noise(self):
        noise = self.tests["noise"]
        self.assertAlmostEqual(noise["noise_dbfs"], self.device.noise_dbfs, delta=1.0)
        self.assertAlmostEqual(noise["noise_a_dbfs"], self.noise_a_dbfs, delta=1.0)
        self.assertAlmostEqual(self.tests["noise_load"]["increase_a_db"], self.device.load_noise_db, delta=0.7)

    def test_hum(self):
        hum = self.tests["noise"]["hum"]
        self.assertAlmostEqual(hum["level_dbfs"], self.device.hum_dbfs, delta=0.5)
        self.assertEqual(hum["freq_hz"], self.device.hum_hz)

    def test_tones(self):
        tones = self.tests["tones"]
        expected_snr = self.device.gain_db - self.noise_a_dbfs
        self.assertAlmostEqual(tones["snr_a_db"], expected_snr, delta=1.0)
        self.assertAlmostEqual(tones["dynamic_range_a_db"], expected_snr, delta=1.5)
        self.assertLess(tones["thdn_-1dBFS_db"], -60)

    def test_sweep(self):
        sweep = self.tests["sweep"]
        self.assertAlmostEqual(sweep["latency_samples"], self.device.latency, delta=1.5)
        self.assertAlmostEqual(sweep["low_corner_hz"], HIGH_PASS_HZ, delta=1.5)
        self.assertTrue(15000 <= sweep["high_corner_hz"] <= 24000, sweep["high_corner_hz"])
        self.assertEqual(sweep["polarity"], "normal")

    def test_linearity(self):
        self.assertLessEqual(self.tests["linearity"]["gain_spread_db"], 0.3)

    def test_no_glitches(self):
        self.assertEqual(self.tests["continuity"]["glitches"], 0)

    def test_board_signals(self):
        self.assertAlmostEqual(self.tests["supply"]["mean_v"], self.device.supply_volts, delta=0.005)
        self.assertFalse(self.tests["headphone_detect"]["plugged_in"])

    def test_outputs(self):
        self.assertEqual(checks.failures(self.run_.checks), [])
        self.assertGreater((self.run_.out_dir / "report.md").stat().st_size, 1000)
        self.assertEqual(len(list(self.run_.out_dir.glob("*.png"))), 4)

    def test_stopping_after_any_test(self):
        for count in range(len(self.tests)):
            with self.subTest(completed=count):
                partial = {**self.run_.results, "tests": dict(list(self.tests.items())[:count])}
                evaluated = checks.evaluate(partial)
                for check in evaluated:
                    if check.path.startswith("tests."):
                        measured = check.path.split(".")[1] in partial["tests"]
                        self.assertEqual(check.status, checks.PASS if measured else checks.SKIP, check.name)
                self.assertIn("# Hardware test: sim", report.markdown(partial, evaluated, []))


class OtherCablesTest(unittest.TestCase):
    def test_headphone_loops(self):
        for board, loop, name in (
            ("rev2", (0, 0), "J4 to J1"),
            ("rev2", (0, 1), "J4 to J2"),
            ("combined", (0, 1), "PHONES to AUX IN"),
        ):
            with self.subTest(board=board, loop=name):
                simulated = SimulatedRun(type(self), loop=loop, board=board).run()
                routing = simulated.tests["routing"]
                self.assertEqual(routing["loop"], name)
                self.assertAlmostEqual(routing["loop_gain_db"], simulated.device.gain_db, delta=0.2)
                self.assertEqual(simulated.tests["sweep"]["polarity"], "inverted")
                self.assertTrue(simulated.tests["headphone_detect"]["plugged_in"])
                self.assertEqual(checks.failures(simulated.checks), [])

    def test_no_cable(self):
        simulated = SimulatedRun(type(self), loop=None).run()
        status = {check.name: check.status for check in simulated.checks}
        self.assertFalse(simulated.tests["routing"]["loopback"])
        self.assertEqual(status["Loopback cable found"], checks.FAIL)
        self.assertEqual(status["SNR, A-weighted"], checks.SKIP)
        self.assertNotEqual(status["Idle noise, A-weighted"], checks.SKIP)


class FaultTest(unittest.TestCase):
    def test_dropout(self):
        simulated = SimulatedRun(type(self), dropout_at=5 * an.SAMPLE_RATE + 17)
        self.assertEqual(simulated.suite.continuity(0)["glitches"], 1)

    def test_headphone_detect_stuck(self):
        simulated = SimulatedRun(type(self), loop=(0, 0))
        _, detect = simulated.suite.board_signals({"loopback": True, "out_channel": 1})
        self.assertFalse(detect["matches_loop"])

    def test_supply_off(self):
        with self.assertRaisesRegex(DeviceError, r"\+5V is low"):
            SimulatedRun(type(self), powered=False).run()


class UnpluggedPort:
    """Fails like pyserial's POSIX port does once the device is gone."""

    def read(self, size):
        raise serial.SerialException("read failed: [Errno 6] Device not configured")

    def readline(self):
        return self.read(1)

    def write(self, data):
        raise serial.SerialException("write failed: [Errno 6] Device not configured")

    @property
    def in_waiting(self):
        raise OSError(6, "Device not configured")

    def reset_input_buffer(self):
        raise termios.error(6, "Device not configured")

    def close(self):
        raise OSError(6, "Device not configured")


class UnpluggedAfter:
    """Passes everything to another fake port until that many `cue` writes, then is unplugged."""

    def __init__(self, port, cue, count):
        self._port = port
        self._cue = cue
        self._left = count

    def write(self, data):
        if data.startswith(self._cue):
            if self._left == 0:
                self._port = UnpluggedPort()
            self._left -= 1
        self._port.write(data)

    def __getattr__(self, name):
        return getattr(self._port, name)


class FakeTestFirmware:
    """A serial port whose other end answers like src/hwtest/main.cpp and hears what it plays."""

    def __init__(self, proto="2", corrupt_recording=False):
        self.proto = proto
        self.corrupt_recording = corrupt_recording
        self.output = b""
        self.stimulus = b""
        self.upload_size = 0

    def write(self, data):
        if self.upload_size:
            assert len(data) == self.upload_size
            self.upload_size, self.stimulus = 0, data
            self.output += f"OK put {len(data) // 8} crc={zlib.crc32(data):08x}\n".encode()
            return
        word, *argument = data.decode().split()
        if word == "id":
            self.output += f"HWTEST proto={self.proto} audio_board=rev2 sdram=ok\n".encode()
        elif word == "put":
            self.upload_size = int(argument[0]) * 8
        elif word == "run":
            self._send_recording("audio", self.stimulus)
        elif word == "sense":
            self._send_recording("sense", np.tile(np.float32([5.0, 1.0]), int(argument[0])).tobytes())
        elif word == "load" and int(argument[0]) <= 100:
            self.output += f"OK load {argument[0]}\n".encode()
        else:
            self.output += f"ERR unknown command: {word}\n".encode()

    def _send_recording(self, kind, data):
        header = (
            f"DATA kind={kind} bytes={len(data)} crc={zlib.crc32(data):08x} callbacks=2 max_us=30 overruns=1 load=0\n"
        )
        if self.corrupt_recording:
            data = bytes(len(data))
        self.output += header.encode() + data + b"END\n"

    def readline(self):
        line, newline, self.output = self.output.partition(b"\n")
        return line + newline

    def read(self, size):
        data, self.output = self.output[:size], self.output[size:]
        return data

    def reset_input_buffer(self):
        self.output = b""

    def close(self):
        pass


class SerialDeviceTest(unittest.TestCase):
    STIMULUS = np.float32([[0.5, -0.25], [0.125, 1.0], [0.0, -1.0]])

    def connect(self, **firmware_options):
        with mock.patch("device.serial.Serial", return_value=FakeTestFirmware(**firmware_options)):
            return SerialDevice("fake")

    def test_identify(self):
        self.assertEqual(self.connect().identify()["audio_board"], "rev2")

    def test_rejects_another_protocol(self):
        with self.assertRaisesRegex(DeviceError, "protocol 1, not 2"):
            self.connect(proto="1").identify()

    def test_play_record(self):
        recording, timing = self.connect().play_record(self.STIMULUS)
        np.testing.assert_array_equal(recording, self.STIMULUS)
        self.assertEqual(timing, CallbackTiming(callbacks=2, max_us=30, overruns=1))

    def test_record_sense(self):
        readings, _ = self.connect().record_sense(4)
        np.testing.assert_array_equal(readings, [[5.0, 1.0]] * 4)

    def test_corrupt_recording(self):
        with self.assertRaisesRegex(DeviceError, "Recording corrupted"):
            self.connect(corrupt_recording=True).play_record(self.STIMULUS)

    def test_error_reply(self):
        with self.assertRaisesRegex(DeviceError, "ERR unknown command"):
            self.connect().set_load(101)


    def test_identify_stops_when_the_connection_is_lost(self):
        port = UnpluggedPort()
        # macOS can flush a dead port without an error.
        port.reset_input_buffer = lambda: None
        with mock.patch("device.serial.Serial", return_value=port), self.assertRaisesRegex(DeviceError, "Lost the"):
            SerialDevice("fake").identify()


class SerialPortTest(unittest.TestCase):
    def test_every_operation_reports_a_lost_connection(self):
        with mock.patch("device.serial.Serial", return_value=UnpluggedPort()):
            port = SerialPort("fake", timeout=0.1)
        for name, operation in (
            ("read", lambda: port.read(4)),
            ("readline", port.readline),
            ("write", lambda: port.write(b"id")),
            ("in_waiting", lambda: port.in_waiting),
            ("reset_input_buffer", port.reset_input_buffer),
        ):
            with self.subTest(name), self.assertRaisesRegex(ConnectionFailed, "Lost the connection to fake"):
                operation()

    def test_closing_an_unplugged_port_keeps_the_first_error(self):
        with mock.patch("device.serial.Serial", return_value=UnpluggedPort()):
            port = SerialPort("fake", timeout=0.1)
        with self.assertRaisesRegex(DeviceError, "read failed"):
            try:
                port.read(1)
            finally:
                port.close()

    def test_open_errors(self):
        for error in (serial.SerialException(2, "No such file"), termios.error(6, "Device not configured")):
            with self.subTest(error=error), mock.patch("device.serial.Serial", side_effect=error):
                with self.assertRaisesRegex(ConnectionFailed, "Could not open fake"):
                    SerialPort("fake", timeout=0.1)

    def test_chosen_port_must_exist(self):
        with tempfile.NamedTemporaryFile() as port, mock.patch.dict(os.environ, PORT=port.name):
            self.assertEqual(find_port(timeout=0), port.name)
        with mock.patch.dict(os.environ, PORT=port.name), self.assertRaisesRegex(DeviceError, "No USB serial port"):
            find_port(timeout=0)

    def test_real_pyserial_port_hangs_up(self):
        board, terminal = pty.openpty()
        port = SerialPort(os.ttyname(terminal), timeout=0.1)
        self.addCleanup(port.close)
        os.close(terminal)
        os.close(board)
        with self.assertRaises(ConnectionFailed):
            port.readline()
        with self.assertRaises(ConnectionFailed):
            port.write(b"id")


KEY_REPLIES = {
    "0": ">>> bypass",
    "1": ">>> Fender Twin loaded",
    "2": ">>> Vox AC30 FAILED to load",
    "3": ">>> Marshall loaded",
    "4": ">>> Mesa loaded",
    "5": ">>> Soldano loaded",
}


class FakeMainFirmware:
    """A serial port whose other end answers keys like src/main.cpp and src/diagnostics.cpp."""

    def __init__(self):
        self.lines = []

    @property
    def in_waiting(self):
        return sum(map(len, self.lines))

    def write(self, data):
        if reply := KEY_REPLIES.get(data.decode()):
            self.lines += [reply, self.status(900, 0), self.status(700, 0), self.status(710, 1)]
            self.lines.append("ERROR: 2 allocations in the audio callback")

    def close(self):
        pass

    def readline(self):
        return f"{self.lines.pop(0)}\r\n".encode() if self.lines else b""

    @staticmethod
    def status(peak_us, overruns):
        return (
            f"[active Fender Twin       ]  cab on   avg  65% ( 650 us)  peak  {peak_us // 10}% ({peak_us:4} us)"
            f"  headroom {1000 - peak_us:5} us  blocks 1000  overruns {overruns}"
        )


class FirmwareCheckTest(unittest.TestCase):
    SECONDS = 0.1

    def setUp(self):
        with mock.patch("device.serial.Serial", return_value=FakeMainFirmware()):
            self.console = firmware_check.FirmwareConsole("fake")

    def test_amp(self):
        amp = firmware_check.measure_amp(self.console, "1", self.SECONDS)
        self.assertEqual(
            amp,
            {
                "key": "1",
                "name": "Fender Twin",
                "loaded": True,
                "callback_allocations": 2,
                "avg_us": 650,
                "peak_us": 710,
                "headroom_us": 290,
                "overruns": 1,
                "status_lines": 2,
            },
        )

    def test_bypass(self):
        amp = firmware_check.measure_amp(self.console, "0", self.SECONDS)
        self.assertEqual((amp["name"], amp["loaded"]), ("bypass", True))

    def test_failed_load(self):
        amp = firmware_check.measure_amp(self.console, "2", self.SECONDS)
        self.assertEqual((amp["name"], amp["loaded"]), ("Vox AC30", False))

    def test_no_reply(self):
        self.assertEqual(self.console.select("9", timeout=self.SECONDS)[0], None)

    def test_allocations_waiting_before_a_switch_count(self):
        self.console.select("1")
        self.console.select("0")
        self.assertEqual(self.console.callback_allocations, 2)

    def test_measure(self):
        firmware = firmware_check.measure(self.console, log=lambda *_: None, seconds_per_amp=self.SECONDS, switches=5)
        self.assertEqual([amp["key"] for amp in firmware["amps"]], list("012345"))
        self.assertEqual((firmware["switches"], firmware["switch_failures"]), (5, 1))

        values = {c.path: c.value for c in checks.evaluate({"firmware": firmware}) if c.path.startswith("firmware.")}
        self.assertEqual(
            values,
            {
                "firmware.load_failures": 1,
                "firmware.max_peak_us": 710,
                "firmware.total_overruns": 6,
                "firmware.callback_allocations": 24,
                "firmware.switch_failures": 1,
            },
        )

    def test_report_section(self):
        amps = [firmware_check.measure_amp(self.console, "1", self.SECONDS), {"key": "3", "error": "no reply"}]
        firmware = {"amps": amps, "switches": 30, "switch_failures": 0, "switch_seconds_max": 0.25}
        section = report.firmware_section(firmware)
        self.assertIn("| Fender Twin | 650 | 710 | 290 | 1 |", section)
        self.assertIn("| 3 | none | none | none | none |", section)


class LostConnectionTest(unittest.TestCase):
    """Runs run.py's main() on fake ports, as make hwtest does."""

    def run_main(self, *ports, args=()):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        out = pathlib.Path(directory.name)
        self.stderr = io.StringIO()
        with contextlib.ExitStack() as stack:
            for patch in (
                mock.patch("sys.argv", ["run.py", "--label", "lost", "--out", str(out), *args]),
                mock.patch("run.make"),
                mock.patch("run.find_port", return_value="fake"),
                mock.patch("serial.Serial", side_effect=ports),
                mock.patch.object(firmware_check.FirmwareConsole, "read_for", return_value=[]),
                contextlib.redirect_stdout(io.StringIO()),
                contextlib.redirect_stderr(self.stderr),
            ):
                stack.enter_context(patch)
            status = run.main()
        self.results = json.loads((out / "latest" / "results.json").read_text())
        self.report = (out / "latest" / "report.md").read_text()
        self.statuses = {check["name"]: check["status"] for check in self.results["checks"]}
        return status

    def test_during_measurements(self):
        # Two recordings for the routing and one for the idle noise.
        port = UnpluggedAfter(FakeTestFirmware(), b"run", 3)
        self.assertEqual(self.run_main(port, args=["--no-flash"]), 1)

        self.assertEqual(list(self.results["tests"]), ["routing", "noise"])
        self.assertIn("Lost the connection to fake", self.results["error"])
        self.assertIn(f"Stopped: {self.results['error']}", self.stderr.getvalue())
        self.assertIn(f"**Measurements stopped early:** {self.results['error']}", self.report)
        self.assertIn("## Noise", self.report)
        self.assertIn("![noise_spectrum.png]", self.report)
        self.assertEqual(self.statuses["Loopback cable found"], checks.PASS)
        self.assertEqual(self.statuses["Noise increase under CPU load"], checks.SKIP)
        self.assertEqual(self.statuses["No overruns in the test firmware"], checks.SKIP)

    def test_during_main_firmware_check(self):
        test_firmware = FakeTestFirmware()
        main_firmware = UnpluggedAfter(FakeMainFirmware(), b"2", 0)
        # Without this, the fake board's overruns would fail the run by themselves.
        with mock.patch("run.checks.failures", return_value=[]):
            self.assertEqual(self.run_main(test_firmware, main_firmware), 1)

        self.assertIn("timing", self.results["tests"])
        self.assertNotIn("error", self.results)
        self.assertIn("Lost the connection to fake", self.results["firmware_error"])
        self.assertIn(f"Main firmware check stopped: {self.results['firmware_error']}", self.stderr.getvalue())
        self.assertIn(f"**Main firmware check not completed:** {self.results['firmware_error']}", self.report)
        self.assertEqual(self.statuses["Main firmware: every amp loads"], checks.SKIP)

    def test_does_not_flash_a_board_that_stays_unplugged(self):
        results = {}
        with mock.patch("run.find_port", side_effect=DeviceError("No USB serial port found")):
            with mock.patch("run.make") as make, contextlib.redirect_stderr(io.StringIO()):
                run.check_main_firmware(results)
        make.assert_not_called()
        self.assertEqual(results["firmware_error"], "No USB serial port found")

    def test_port_gone_before_measuring(self):
        with self.assertRaisesRegex(SystemExit, "Could not open fake"):
            self.run_main(serial.SerialException(2, "No such file"), args=["--no-flash"])


if __name__ == "__main__":
    unittest.main()
