"""Runs the hardware test suite end to end: flashes the test firmware,
measures, flashes the main firmware back and checks it, then writes the
report. Run through make hwtest; see docs/hardware-tests.md."""

import argparse
import dataclasses
import datetime
import json
import os
import pathlib
import subprocess
import sys

import numpy as np

import checks
import firmware_check
import plots
import report
from device import ConnectionFailed, DeviceError, SerialDevice, find_port
from simulated_device import SimulatedDevice
from suite import Suite

ROOT = pathlib.Path(__file__).resolve().parent.parent


def parse_args():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--label", default=os.environ.get("LABEL", ""), help="name for this run, e.g. rev2-board1")
    parser.add_argument("--notes", default=os.environ.get("NOTES", ""), help="free text saved with the results")
    parser.add_argument("--simulate", action="store_true", help="run against a simulated loopback, no board needed")
    parser.add_argument(
        "--no-flash", action="store_true", help="the test firmware is already running; don't flash anything"
    )
    parser.add_argument(
        "--skip-firmware-check", action="store_true", help="don't flash the main firmware back and check it"
    )
    parser.add_argument(
        "--out", type=pathlib.Path, default=ROOT / "hwtest" / "results", help="directory for result folders"
    )
    return parser.parse_args()


def git_describe():
    command = ["git", "describe", "--always", "--dirty"]
    try:
        return subprocess.run(command, cwd=ROOT, capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def make(target):
    print(f"$ make {target}", flush=True)
    subprocess.run(["make", target], cwd=ROOT, check=True)


def create_run_dir(args, started):
    parts = [started.strftime("%Y-%m-%d_%H%M%S"), args.label, "sim" if args.simulate else ""]
    run_dir = args.out / "_".join(filter(None, parts))
    run_dir.mkdir(parents=True, exist_ok=True)
    return run_dir


def open_device(args):
    if args.simulate:
        return SimulatedDevice()
    print(
        "Disconnect the speaker and take off any headphones: with the cable in, "
        "the main firmware feeds its output back into its input.",
        flush=True,
    )
    if not args.no_flash:
        make("hwtest-upload")
    return SerialDevice(find_port())


def check_main_firmware(results):
    """Returns False if the connection failed during the check."""
    try:
        # Flashing would wait forever for a board that has been unplugged.
        find_port()
        make("upload")
        print("main firmware: timing per amp, then model switches", flush=True)
        results["firmware"] = firmware_check.run(find_port())
    except ConnectionFailed as error:
        results["firmware_error"] = str(error)
        print(f"Main firmware check stopped: {error}", file=sys.stderr)
        return False
    except (subprocess.CalledProcessError, DeviceError) as error:
        results["firmware_error"] = str(error)
        print(f"Main firmware check skipped: {error}", file=sys.stderr)
    return True


def write_outputs(results, plot_data, out_dir):
    evaluated = checks.evaluate(results)
    results["checks"] = [dataclasses.asdict(check) for check in evaluated]
    saved_plots = plots.save_plots(plot_data, out_dir)
    (out_dir / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    (out_dir / "report.md").write_text(report.markdown(results, evaluated, saved_plots))
    return evaluated


def link_latest(run_dir):
    latest = run_dir.parent / "latest"
    if latest.is_symlink() or not latest.exists():
        latest.unlink(missing_ok=True)
        latest.symlink_to(run_dir.name)


def main():
    # numpy on macOS's Accelerate BLAS warns spuriously after matmul; the
    # self-test checks the results are right.
    np.seterr(all="ignore")
    args = parse_args()
    started = datetime.datetime.now()
    run_dir = create_run_dir(args, started)

    try:
        device = open_device(args)
    except DeviceError as error:
        sys.exit(f"Stopped before measuring anything: {error}")
    results = {
        "meta": {
            "label": args.label,
            "notes": args.notes,
            "started": started.isoformat(timespec="seconds"),
            "git": git_describe(),
            "simulated": args.simulate,
            "port": device.port,
        }
    }
    suite = Suite(device, run_dir)
    try:
        suite.run(results)
    except DeviceError as error:
        results["error"] = str(error)
        print(f"Stopped: {error}", file=sys.stderr)
    finally:
        device.close()
    evaluated = write_outputs(results, suite.plot_data, run_dir)

    connected = True
    if not (args.simulate or args.skip_firmware_check or args.no_flash):
        connected = check_main_firmware(results)
        evaluated = write_outputs(results, suite.plot_data, run_dir)
    link_latest(run_dir)

    print()
    for check in evaluated:
        print(f"  {check.status:4}  {check.name}: {report.format_value(check.value)} ({check.limit})")
    print(f"\nReport: {run_dir / 'report.md'}")
    return 1 if checks.failures(evaluated) or "error" in results or not connected else 0


if __name__ == "__main__":
    sys.exit(main())
