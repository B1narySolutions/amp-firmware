"""What the two firmwares each write down must match: the built-in amps, in order
because an amp is identified by its position, and the effects' default knobs."""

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


class EffectDefaultsTest(unittest.TestCase):
    def test_console_keys_use_the_touchscreens_defaults(self):
        source = (MAIN / "ui" / "ui_effects_data.c").read_text()

        def numbers(text):
            return [int(n) for n in re.findall(r"\d+", text)]

        # {'O', SLP_FX_DRIVE, 0, {45, 60, 60}, ...} in usb_console.cpp's kKeys.
        console = (SEED / "src" / "usb_console.cpp").read_text()
        keys = re.findall(r"\{'(\w)', SLP_FX_(\w+), (\d+), \{([^}]*)\}", console)
        self.assertGreaterEqual(len(keys), 8)
        for key, effect, model, knobs in keys:
            # An effect with models has its defaults per model, the others in g_default_knob_values.
            models = re.search(rf"ui_model_def_t m_{effect.lower()}\[\] = \{{\n(.*?)\n\}};", source, re.S)
            if models:
                defaults = re.findall(r"\{([\d, ]+)\} \}", models.group(1))[int(model)]
            else:
                defaults = re.search(rf"g_default_knob_values.*?\[FX_{effect}\]\s*= \{{([^}}]*)\}}", source, re.S).group(1)
            self.assertEqual(numbers(knobs), numbers(defaults), f"key {key}")


if __name__ == "__main__":
    unittest.main()
