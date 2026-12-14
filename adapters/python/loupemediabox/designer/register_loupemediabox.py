"""Registers LoupeMediaBoxWidget with PySide6's Qt Designer. pyside6-designer runs every
register*.py in the folders listed in PYSIDE_DESIGNER_PLUGINS (see loupemediabox.designer)."""
import os
import sys

try:
    import loupemediabox  # noqa: F401
except ImportError:  # (run from the source tree: the package's parent folder)
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))

from PySide6.QtDesigner import QPyDesignerCustomWidgetCollection  # noqa: E402

from loupemediabox.designer.content_dialog import LoupeMediaBoxPlugin  # noqa: E402

# what a new instance looks like in the form; "header" is the Python module for pyside6-uic
DOM_XML = """
<ui language='c++'>
    <widget class='LoupeMediaBoxWidget' name='loupeMediaBox'>
        <property name='geometry'>
            <rect><x>0</x><y>0</y><width>320</width><height>240</height></rect>
        </property>
        <property name='toolTip'><string>LoupeMediaBox: images, video and audio</string></property>
    </widget>
</ui>
"""

# a plugin object (not registerCustomWidget): it adds the "Edit Layers..." task menu
QPyDesignerCustomWidgetCollection.addCustomWidget(
    LoupeMediaBoxPlugin(DOM_XML, "Images, video and audio with zoom, pan and layers"))
