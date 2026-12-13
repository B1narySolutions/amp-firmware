#!/usr/bin/env python3
"""Freeze the wire format, and cross-check tools/slp.py against the C protocol library.

Run by tools/run_host_tests.sh; on Windows, run tools/run_host_tests.ps1 first, which builds
build/host/slp_examples.
The C encoder's example frames must match tests/host/wire_examples.txt byte for byte, with one for
every message type. A deliberate protocol change updates that file (--update) and SLP_VERSION.
The constants in slp.py must equal the C header's. For every example frame the C encoder printed, the Python decoder must accept it, and Python's
encoder fed the same header and payload must produce the identical wire bytes. Also runs the
Python framing through the same COBS vectors and a random round trip.

    python tools/test_slp_py.py [--update]
"""

import os
import random
import re
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import slp  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent
HEADER = ROOT / "firmware" / "main" / "seed_link_proto" / "seed_link_proto.h"
GOLDEN = ROOT / "tests" / "host" / "wire_examples.txt"
EXE = ROOT / "build" / "host" / ("slp_examples.exe" if os.name == "nt" else "slp_examples")


# C names whose Python name isn't just the SLP_ prefix dropped.
PY_NAMES = {"SLP_STATUS": "STATUS", "SLP_MAX_BUILTINS": None, "SLP_HEADER_LEN": None, "SLP_CRC_LEN": None,
            "SLP_FX_COUNT": None}


def c_constants():
    """Every plain-number SLP_* constant in the C header, from #defines and enums."""
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", HEADER.read_text(encoding="utf-8"), flags=re.S)
    found = dict(re.findall(r"#define (SLP_\w+)\s+\(?(-?\w+)\)?\s*$", text, re.M))
    found.update(re.findall(r"\b(SLP_\w+)\s*=\s*(\w+)", text))
    return {name: int(value, 0) for name, value in found.items() if re.fullmatch(r"-?(0x[0-9A-Fa-f]+|\d+)", value)}


def main():
    fails = 0

    def check(cond, what):
        nonlocal fails
        if not cond:
            fails += 1
            print("FAIL", what)

    # The same constants on both sides. Only the ones Python has: it needs no link timing.
    constants = c_constants()
    compared = 0
    for name, value in constants.items():
        py = PY_NAMES.get(name, name.removeprefix("SLP_"))
        if py and hasattr(slp, py):
            compared += 1
            check(getattr(slp, py) == value, f"{name} is {value} in C, {getattr(slp, py)} in slp.py")
    check(compared >= 40, f"only {compared} constants compared: has the header's layout changed?")

    # COBS vectors and CRC check values.
    check(slp.cobs_encode(b"\x00") == b"\x01\x01", "cobs 00")
    check(slp.cobs_encode(b"\x11\x22\x00\x33") == b"\x03\x11\x22\x02\x33", "cobs 11 22 00 33")
    check(slp.cobs_encode(bytes(range(1, 255))) == b"\xff" + bytes(range(1, 255)), "cobs 254 run")
    check(slp.crc16(b"123456789") == 0x29B1, "crc16 check value")
    check(slp.crc32(b"123456789") == 0xCBF43926, "crc32 check value")
    rnd = random.Random(7)
    for _ in range(2000):
        data = bytes(rnd.choice([0, rnd.randrange(256)]) for _ in range(rnd.randrange(600)))
        check(slp.cobs_decode(slp.cobs_encode(data)) == data, "cobs round trip")

    # Every C example decodes in Python, unpacks, and re-encodes identically.
    if not EXE.exists():
        print(f"missing {EXE}: run tools/run_host_tests.sh (or .ps1) first")
        return 1
    out = subprocess.run([str(EXE)], capture_output=True, text=True, check=True).stdout
    if "--update" in sys.argv:
        GOLDEN.write_text(out, encoding="utf-8", newline="\n")
        print(f"wrote {GOLDEN.relative_to(ROOT)}")
    check(GOLDEN.exists() and GOLDEN.read_text(encoding="utf-8") == out,
          "the bytes on the wire differ from tests/host/wire_examples.txt (meant to? bump SLP_VERSION, rerun with --update)")
    examples = re.findall(r"### (.*?)\n```\npayload\s*(.*?)\nwire\s*(.*?)\n```", out)
    seen = set()
    for title, payload_hex, wire_hex in examples:
        wire = bytes.fromhex(wire_hex)
        frames = list(slp.Decoder().feed(wire))
        check(len(frames) == 1, f"decode: {title}")
        if not frames:
            continue
        f = frames[0]
        seen.add(f.type)
        check(f.payload == bytes.fromhex(payload_hex), f"payload: {title}")
        try:
            slp.UNPACKERS[f.type](f.payload)
        except ValueError as e:
            check(False, f"unpack {title}: {e}")
        check(slp.frame_encode(f.type, f.seq, f.payload, f.flags) == wire, f"re-encode: {title}")

    types = set(slp.TYPE_NAMES.values())
    in_header = set(re.findall(r"SLP_(\w+)\s*=\s*0x", HEADER.read_text(encoding="utf-8")))
    check(types == in_header, f"message types differ between C and Python: {sorted(types ^ in_header)}")
    for value in sorted(set(slp.TYPE_NAMES) - seen):
        check(False, f"no example frame for {slp.TYPE_NAMES[value]} in tests/host/examples.c")

    # Python-built messages decode with the Python unpackers.
    hello = slp.pack_hello(slp.ROLE_MOCK_SEED, 99, "mock", 48000, 48, [(1, "Fender Twin65")])
    check(slp.unpack_hello(hello)["builtins"] == [(1, "Fender Twin65")], "hello round trip")
    check(slp.unpack_set_params(slp.pack_set_params([(0x500, 58), (0x101, -1)])) == [(0x500, 58), (0x101, -1)], "params")

    print(f"{len(examples)} C examples and {compared} constants cross-checked, {fails} failures")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
