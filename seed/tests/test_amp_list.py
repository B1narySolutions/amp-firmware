"""The touchscreen's built-in amp list must match models/amps.json, in order:
the two firmwares identify an amp by its position."""

import json
import pathlib
import re
import unittest

SEED = pathlib.Path(__file__).resolve().parent.parent
MAIN = SEED.parent / "touchscreen" / "firmware" / "main"


class AmpListTest(unittest.TestCase):
    def setUp(self):
        self.names = [amp["name"] for amp in json.loads((SEED / "models" / "amps.json").read_text())]

    def test_touchscreen_lists_the_same_amps(self):
        source = (MAIN / "ui" / "ui_effects_data.c").read_text()
        table = re.search(r"ui_model_def_t m_amp\[\] = \{\n(.*?)\n\};", source, re.S)
        self.assertIsNotNone(table, "m_amp not found in ui_effects_data.c")
        self.assertEqual(re.findall(r'^\s*\{\s*"([^"]+)"', table.group(1), re.M), self.names)

    def test_amps_fit_the_link(self):
        # The Seed sends its amps' names in HELLO, which has fixed-size fields.
        header = (MAIN / "seed_link_proto" / "seed_link_proto.h").read_text()
        limits = dict(re.findall(r"#define (SLP_NAME_LEN|SLP_MAX_BUILTINS)\s+(\d+)", header))
        self.assertLessEqual(len(self.names), int(limits["SLP_MAX_BUILTINS"]))
        for name in self.names:
            self.assertLess(len(name.encode()), int(limits["SLP_NAME_LEN"]), name)


if __name__ == "__main__":
    unittest.main()
