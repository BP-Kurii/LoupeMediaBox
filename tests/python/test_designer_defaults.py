"""The designer properties (tools/designer/generate_designer_properties.py) declare default values
for the property editors (Visual Studio, Qt Designer). They must be the core's own defaults, or the
designers would write needless settings into forms and show wrong values as "default".
Checked here through the Python binding, which uses the same names as .NET and C++ (camelCase).
"""
import enum
import sys
import unittest
from pathlib import Path

import loupemediabox as lmb

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "designer"))
from generate_designer_properties import PROPERTIES  # noqa: E402


def camel(name):
    return name[0].lower() + name[1:]


class DesignerDefaults(unittest.TestCase):
    def test_defaults_are_the_cores(self):
        box = lmb.LoupeMediaBox()
        for name, typ, _category, default, member, _description in PROPERTIES:
            with self.subTest(property=name):
                value = box
                for part in member.split("."):
                    value = getattr(value, camel(part))
                if typ == "color":
                    self.assertEqual((value.r, value.g, value.b), default)
                elif isinstance(value, enum.Enum):
                    self.assertEqual(value.name.rstrip("_"), default)  # (Python spells None as None_)
                elif isinstance(default, float):
                    self.assertAlmostEqual(value, default)
                else:
                    self.assertEqual(value, default)


if __name__ == "__main__":
    unittest.main()
