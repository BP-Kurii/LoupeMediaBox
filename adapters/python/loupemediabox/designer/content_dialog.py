"""pyside6-designer: the "Edit Layers..." dialog of LoupeMediaBoxWidget (its context menu, or a
double click): the layer definitions (JSON), the base directory, the document file and the sync
partner, with buttons to add picture files, import a .lmb file's layers and check the result.
The same dialog as the C++ widget's in Qt Designer."""
import json
import os
import weakref

from PySide6.QtCore import QDir, QFileInfo
from PySide6.QtGui import QAction, QFont
from PySide6.QtDesigner import (QDesignerCustomWidgetInterface, QDesignerFormWindowInterface, QExtensionFactory,
                                QPyDesignerTaskMenuExtension)
from PySide6.QtWidgets import (QDialog, QDialogButtonBox, QFileDialog, QFormLayout, QHBoxLayout, QLabel, QLineEdit,
                               QPlainTextEdit, QPushButton, QVBoxLayout)

from loupemediabox.core import LoupeMediaBox
from loupemediabox.qt import LoupeMediaBoxWidget

TASK_MENU_IID = "org.qt-project.Qt.Designer.TaskMenu"

HELP = ("The layers the box starts with, bottom first, as JSON: "
        '<code>[{"source": "photo.jpg"}, {"name": "Title", "text": {"text": "Hello", "size": 48}}, '
        '{"kind": "group", "opacity": 0.5, "children": [...]}]</code>. Each layer may have opacity, blendMode, '
        'visible, transform, adjustments and a style (<code>{"dropShadow": {"enabled": true}}</code>). '
        "Build complex ones in an editor, save a .lmb and import it.")


def parse(text):
    """The text as a dict with "layers" (an array alone is the layers); raises ValueError."""
    text = text.strip()
    if not text:
        return {"layers": []}
    value = json.loads(text)
    if isinstance(value, list):
        return {"layers": value}
    if not isinstance(value, dict):
        raise ValueError("an array of layers or a description object")
    return value


def serialize(description):
    """What goes into the property: the layers array alone when there is nothing else."""
    if set(description) == {"layers"}:
        return json.dumps(description["layers"], indent=2)
    return json.dumps(description, indent=2)


class ContentDialog(QDialog):
    def __init__(self, box, form=None, parent=None):
        super().__init__(parent)
        self._box = box
        self._form = form
        self.setWindowTitle("LoupeMediaBox: Layers")
        self.resize(720, 560)
        layout = QVBoxLayout(self)
        help = QLabel(HELP, self)
        help.setWordWrap(True)
        layout.addWidget(help)
        self.json = QPlainTextEdit(self)
        self.json.setFont(QFont("monospace"))
        self.json.setPlainText(box.layerDefinitions)
        layout.addWidget(self.json, 1)
        tools = QHBoxLayout()
        for label, slot in (("Add Files...", self.addFiles), ("Import .lmb...", self.importLmb), ("Check", self.check)):
            button = QPushButton(label, self)
            button.clicked.connect(slot)
            tools.addWidget(button)
        tools.addStretch(1)
        layout.addLayout(tools)
        fields = QFormLayout()
        self.base = QLineEdit(box.layerBaseDirectory, self)
        self.base.setPlaceholderText("the program's folder (in Designer: the form's folder)")
        self.document = QLineEdit(box.documentFile, self)
        self.document.setPlaceholderText("a .lmb or description .json loaded first (optional)")
        self.sync = QLineEdit(box.syncWithName, self)
        self.sync.setPlaceholderText("objectName of another LoupeMediaBoxWidget (optional)")
        fields.addRow("Layer base directory:", self.base)
        fields.addRow("Document file:", self.document)
        fields.addRow("Sync with:", self.sync)
        layout.addLayout(fields)
        self.status = QLabel(self)
        self.status.setWordWrap(True)
        layout.addWidget(self.status)
        buttons = QDialogButtonBox(QDialogButtonBox.Ok | QDialogButtonBox.Cancel, self)
        buttons.accepted.connect(self._accept)
        buttons.rejected.connect(self.reject)
        layout.addWidget(buttons)

    def formDirectory(self):
        name = self._form.fileName() if self._form is not None else ""
        return QFileInfo(name).absolutePath() if name else QDir.currentPath()

    def baseDirectory(self):
        return os.path.normpath(os.path.join(self.formDirectory(), self.base.text() or "."))

    def addFiles(self):
        try:
            description = parse(self.json.toPlainText())
        except ValueError as e:
            self.status.setText(f"JSON error: {e}")
            return
        files, _ = QFileDialog.getOpenFileNames(self, "Add Layers", self.baseDirectory())
        if not files:
            return
        base = QDir(self.baseDirectory())
        layers = description.setdefault("layers", [])
        for f in files:
            layers.append({"name": QFileInfo(f).completeBaseName(), "source": base.relativeFilePath(f)})
        self.json.setPlainText(serialize(description))
        self.check()

    def importLmb(self):
        path, _ = QFileDialog.getOpenFileName(self, "Import Layers", self.baseDirectory(), "LoupeMediaBox (*.lmb)")
        if not path:
            return
        scratch = LoupeMediaBox()
        try:
            scratch.document.load(path)
        except OSError as e:
            self.status.setText(str(e))
            return
        whole = json.loads(scratch.document.description(self.baseDirectory()))
        # the document and the layers (the rest are the widget's own properties here)
        self.json.setPlainText(serialize({"document": whole.get("document", {}), "layers": whole.get("layers", [])}))
        self.check()

    def check(self):
        try:
            description = parse(self.json.toPlainText())
        except ValueError as e:
            self.status.setText(f"JSON error: {e}")
            return
        scratch = LoupeMediaBox()
        try:
            warnings = scratch.document.loadDescription(description, self.baseDirectory())
        except ValueError as e:
            self.status.setText(str(e))
            return
        count = len(scratch.layers)
        self.status.setText("\n".join([f"{count} layer{'' if count == 1 else 's'} at the top level."] + warnings))

    def _accept(self):
        text = self.json.toPlainText().strip()
        if text:
            try:
                text = serialize(parse(text))
            except ValueError as e:
                self.status.setText(f"JSON error: {e}")
                return
        cursor = self._form.cursor() if self._form is not None else None
        for name, value in (("layerDefinitions", text), ("layerBaseDirectory", self.base.text()),
                            ("documentFile", self.document.text()), ("syncWithName", self.sync.text())):
            if cursor is not None:
                cursor.setWidgetProperty(self._box, name, value)  # (undo, marks the form changed)
            else:
                self._box.setProperty(name, value)
        self.accept()


class ContentTaskMenu(QPyDesignerTaskMenuExtension):
    def __init__(self, box, parent):
        super().__init__(parent)
        self._box = box
        self._edit = QAction("Edit Layers...", self)
        self._edit.triggered.connect(self._run)

    def _run(self):
        ContentDialog(self._box, QDesignerFormWindowInterface.findFormWindow(self._box), self._box.window()).exec()

    def preferredEditAction(self):
        return self._edit

    def taskActions(self):
        return [self._edit]


class ContentTaskMenuFactory(QExtensionFactory):
    def createExtension(self, obj, iid, parent):
        if iid == TASK_MENU_IID and isinstance(obj, LoupeMediaBoxWidget):
            return ContentTaskMenu(obj, parent)
        return None


class LoupeMediaBoxPlugin(QDesignerCustomWidgetInterface):
    """The widget in pyside6-designer's widget box, with the "Edit Layers..." task menu."""

    def __init__(self, domXml, toolTip):
        super().__init__()
        self._initialized = False
        self._core = None
        self._domXml = domXml
        self._toolTip = toolTip

    def initialize(self, core):
        if self._initialized:
            return
        self._initialized = True
        self._core = core
        manager = core.extensionManager()
        if manager is not None:
            manager.registerExtensions(ContentTaskMenuFactory(manager), TASK_MENU_IID)

    def isInitialized(self):
        return self._initialized

    def createWidget(self, parent):
        box = LoupeMediaBoxWidget(parent)
        manager = self._core.formWindowManager() if self._core is not None else None
        if manager is not None:
            # the preview finds relative sources next to the .ui file (the program: next to its script)
            ref = weakref.ref(box)

            def useFormFolder(*_):
                box = ref()
                if box is None:
                    return
                form = QDesignerFormWindowInterface.findFormWindow(box)
                if form is not None and form.fileName():
                    box.setDefaultBaseDirectory(QFileInfo(form.fileName()).absolutePath())
            from PySide6.QtCore import QTimer
            QTimer.singleShot(0, useFormFolder)  # (in its form by then)
            manager.activeFormWindowChanged.connect(useFormFolder)
        return box

    def domXml(self):
        return self._domXml

    def group(self):
        return "LoupeMediaBox"

    def icon(self):
        from PySide6.QtGui import QIcon
        return QIcon(os.path.join(os.path.dirname(os.path.abspath(__file__)), "loupe_media_box.png"))

    def includeFile(self):
        return "loupemediabox.qt"

    def isContainer(self):
        return False

    def name(self):
        return "LoupeMediaBoxWidget"

    def toolTip(self):
        return self._toolTip

    def whatsThis(self):
        return self._toolTip
