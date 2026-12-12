"""Qt Designer support of the PySide6 widget: its Qt properties, .ui files through QUiLoader and
pyside6-uic, and the registration script for pyside6-designer. Skipped when PySide6 is missing."""
import os
import subprocess
import sys
import tempfile
import unittest

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

try:
    from PySide6.QtCore import QBuffer, QByteArray
    from PySide6.QtGui import QColor
    from PySide6.QtUiTools import QUiLoader
    from PySide6.QtWidgets import QApplication
    HAVE_PYSIDE = True
except ImportError:  # pragma: no cover
    HAVE_PYSIDE = False

import loupemediabox as lmb

UI = """<?xml version="1.0" encoding="UTF-8"?>
<ui version="4.0">
 <class>Form</class>
 <widget class="QWidget" name="Form">
  <layout class="QVBoxLayout" name="layout">
   <item>
    <widget class="LoupeMediaBoxWidget" name="view">
     <property name="minimapVisible"><bool>true</bool></property>
     <property name="fitOnLoad"><bool>false</bool></property>
     <property name="panLimit"><number>3</number></property>
     <property name="backgroundColor"><color alpha="255"><red>1</red><green>2</green><blue>3</blue></color></property>
    </widget>
   </item>
  </layout>
 </widget>
 <customwidgets>
  <customwidget><class>LoupeMediaBoxWidget</class><extends>QWidget</extends><header>loupemediabox.qt</header></customwidget>
 </customwidgets>
</ui>
"""

PROPERTIES = ["backgroundColor", "fitOnLoad", "autoFit", "zoomLocked", "panLocked", "panLimit", "downscaleFilter",
              "controlPanelEnabled", "markersEnabled", "minimapVisible", "editingEnabled"]


@unittest.skipUnless(HAVE_PYSIDE, "PySide6 not installed")
class DesignerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        from loupemediabox.qt import LoupeMediaBoxWidget
        cls.Widget = LoupeMediaBoxWidget
        cls.app = QApplication.instance() or QApplication([])

    def test_qt_properties_forward_to_the_core(self):
        w = self.Widget()
        meta = w.metaObject()
        for name in PROPERTIES:  # the same as the C++ widget's Q_PROPERTYs
            self.assertGreaterEqual(meta.indexOfProperty(name), 0, name)
        self.assertTrue(w.property("fitOnLoad"))
        w.setProperty("fitOnLoad", False)
        self.assertFalse(w.box.zoom.fitOnLoad)
        w.setProperty("panLimit", int(lmb.PanLimit.Contain))
        self.assertEqual(w.box.zoom.panLimit, lmb.PanLimit.Contain)
        self.assertEqual(w.property("panLimit"), int(lmb.PanLimit.Contain))
        w.setProperty("editingEnabled", True)
        self.assertTrue(w.box.editing.enabled)
        w.setProperty("backgroundColor", QColor(10, 20, 30, 40))
        self.assertEqual(w.box.backgroundColor, lmb.Color(10, 20, 30, 40))
        # in Python a Color works as well; reading gives a QColor like the C++ widget
        w.backgroundColor = lmb.Color.fromHex(0x123456)
        self.assertEqual(w.box.backgroundColor, lmb.Color(0x12, 0x34, 0x56, 255))
        self.assertEqual(w.backgroundColor, QColor(0x12, 0x34, 0x56))

    def test_ui_file_loads_with_quiloader(self):
        loader = QUiLoader()
        loader.registerCustomWidget(self.Widget)
        buf = QBuffer()
        buf.setData(QByteArray(UI.encode()))
        buf.open(QBuffer.ReadOnly)
        form = loader.load(buf)
        self.addCleanup(form.deleteLater)
        view = form.findChild(self.Widget, "view")
        self.assertIsNotNone(view)
        self.assertTrue(view.box.minimap.visible)
        self.assertFalse(view.box.zoom.fitOnLoad)
        self.assertEqual(view.box.zoom.panLimit, lmb.PanLimit.Center)
        self.assertEqual(view.box.backgroundColor, lmb.Color(1, 2, 3, 255))

    def test_uic_imports_the_widget_from_the_package(self):
        uic = os.path.join(os.path.dirname(sys.executable), "pyside6-uic" + (".exe" if os.name == "nt" else ""))
        if not os.path.exists(uic):
            self.skipTest("pyside6-uic not found")
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, "form.ui")
            with open(path, "w", encoding="utf-8") as f:
                f.write(UI)
            out = subprocess.run([uic, path], capture_output=True, text=True, check=True).stdout
        self.assertIn("from loupemediabox.qt import LoupeMediaBoxWidget", out)

    def test_registration_script_for_pyside6_designer(self):
        from loupemediabox import designer
        folder = designer.plugin_dir()
        self.assertTrue(os.path.isfile(os.path.join(folder, "register_loupemediabox.py")))
        # what pyside6-designer does with it: run it in a fresh process (it registers the widget)
        code = ("import runpy, sys; from PySide6.QtWidgets import QApplication; app = QApplication([]); "
                "runpy.run_path(sys.argv[1]); print('registered')")
        env = dict(os.environ, PYTHONPATH=os.pathsep.join(sys.path))
        out = subprocess.run([sys.executable, "-c", code, os.path.join(folder, "register_loupemediabox.py")],
                             capture_output=True, text=True, env=env, timeout=120)
        self.assertEqual(out.returncode, 0, out.stderr)
        self.assertIn("registered", out.stdout)


if __name__ == "__main__":
    unittest.main()
