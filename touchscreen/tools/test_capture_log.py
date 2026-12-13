#!/usr/bin/env python3
"""Tests for capture_log.py's limits on the DIAG line (no board needed)."""

import json
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import capture_log  # noqa: E402

DIAG_C = Path(__file__).resolve().parent.parent / "firmware" / "main" / "diag.c"


def line(**changes):
    diag = {"heap_min": 49 * 1024, "lvgl_stuck": 0, "rgb_restarts": 0, "exio_lost": 0, "seed": {"err": 0, "ovr": 0}}
    return "I (1) DIAG " + json.dumps({**diag, **changes})


class LimitsTest(unittest.TestCase):
    def test_healthy_run_passes(self):
        self.assertEqual(capture_log.broken_limits([line(), line()]), [])

    def test_each_limit_fires_on_one_bad_second(self):
        for change in ({"heap_min": 40 * 1024}, {"lvgl_stuck": 2}, {"rgb_restarts": 1}, {"exio_lost": 1},
                       {"seed": {"err": 9, "ovr": 0}}, {"seed": {"err": 0, "ovr": 5}}):
            self.assertEqual(len(capture_log.broken_limits([line(), line(**change), line()])), 1, change)

    def test_silence_is_a_failure(self):
        self.assertTrue(capture_log.broken_limits(["boot text only"]))

    def test_the_firmware_prints_every_limited_field(self):
        printed = set(re.findall(r'\\"(\w+)\\":', DIAG_C.read_text(encoding="utf-8")))
        self.assertEqual({key for _, path, *_ in capture_log.LIMITS for key in path} - printed, set())


if __name__ == "__main__":
    unittest.main()
