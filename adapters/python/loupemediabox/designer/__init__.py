"""Qt Designer support for the PySide6 widget.

    python -m loupemediabox.designer [files.ui]

starts PySide6's Qt Designer (pyside6-designer) with LoupeMediaBoxWidget in the widget box
(group "LoupeMediaBox"). Or set PYSIDE_DESIGNER_PLUGINS to `plugin_dir()` yourself. A .ui file
using it loads with QUiLoader after `loader.registerCustomWidget(LoupeMediaBoxWidget)`, and
pyside6-uic writes `from loupemediabox.qt import LoupeMediaBoxWidget`.
"""
import os


def plugin_dir() -> str:
    """The folder for PYSIDE_DESIGNER_PLUGINS (it holds register_loupemediabox.py)."""
    return os.path.dirname(os.path.abspath(__file__))
