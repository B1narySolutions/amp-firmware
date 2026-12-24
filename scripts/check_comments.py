#!/usr/bin/env python3
"""Fails on the comments CLAUDE.md bans. Run with make check-comments."""

import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
NOT_CODE = {".md", ".patch", ".png", ".wav", ".json", ".lock"}
START = r"(?://|#|/\*|<!--|^\s*\*)"
BANNED = {
    "workaround or TODO: fix the cause, or open an issue": re.compile(START + r".*\b(TODO|FIXME|HACK|XXX|work-?around|for now|temporary|temporarily)\b", re.I),
    "section banner: split the file instead": re.compile(START + r".*[-=*]{8,}\s*(\*/)?$"),
    "Doxygen tag: let the signature say it": re.compile(START + r".*[@\\](brief|param|returns?|details)\b"),
    "label on a closing brace": re.compile(r"^\s*\}\s*//"),
}


def tracked():
    out = subprocess.run(["git", "ls-files", "--cached", "--others", "--exclude-standard"], cwd=ROOT, capture_output=True, text=True, check=True)
    paths = (ROOT / line for line in out.stdout.splitlines())
    return [path for path in paths if path.is_file() and path.suffix not in NOT_CODE and path != pathlib.Path(__file__).resolve()]


def main():
    failures = 0
    for path in tracked():
        for number, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            for reason, pattern in BANNED.items():
                if pattern.search(line):
                    print(f"{path.relative_to(ROOT)}:{number}: {reason}")
                    failures += 1
    print(f"{failures} banned comment(s)." if failures else "No banned comments.")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
