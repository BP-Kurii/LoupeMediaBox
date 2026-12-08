"""The image editor's "Layer Style" dialog for PySide6 and Tk, built from the library's schema
(loupemediabox.layerStyleSchema): the effects on the left (like Photoshop), the chosen effect's
settings on the right; every change goes straight to the layer (the core's set_style_value), OK
keeps it (one undo step), Cancel puts the old style back."""
import loupemediabox as lmb


def _presets(schema, field):
    """(names, values) of a combo field."""
    if field["type"] == "enum":
        return field["options"], field["options"]
    if field["type"] == "pattern":  # the built-in patterns by name, none, a picture of the host, or a file
        return ["None"] + field["options"] + ["Own image", "Load image..."], [None] + field["options"] + [_OWN, _LOAD]
    group = schema["contours"] if field["type"] == "contour" else schema["gradients"]
    return list(group), list(group.values())


_OWN, _LOAD = object(), object()  # the pattern combos' last two entries
_IMAGE_FILES = "*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tif *.tiff *.psd"


def _index(values, v):
    """The combo entry of value v (-1: none; an Image: "Own image")."""
    if isinstance(v, lmb.Image):
        return values.index(_OWN) if _OWN in values else -1
    return values.index(v) if v in values else -1


def _choose(dialog, path, value):
    """A combo entry was chosen: set its value, or load a pattern from a file."""
    if value is _LOAD:
        file = dialog._ask_file()
        if file:
            dialog.core.style_load_pattern(path, file)
        dialog._refresh()
    elif value is _OWN:
        dialog._refresh()
    else:
        dialog._set(path, value)


def _hex(color):
    return "#%02x%02x%02x%02x" % tuple(color)


def _rgba(text):
    return tuple(int(text[i:i + 2], 16) for i in (1, 3, 5, 7))


# ---- PySide6 ----

class QtStyleDialog:
    def __init__(self, core, parent=None):
        from PySide6.QtWidgets import QDialog, QDialogButtonBox, QHBoxLayout, QListWidget, QStackedWidget, QVBoxLayout
        self.core = core
        self.schema = lmb.layerStyleSchema()
        self.dialog = QDialog(parent)
        self.dialog.setWindowTitle("Layer Style")
        self._updating = False
        self._refreshers = []
        self.items = {}  # list item -> "section.enabled"
        self.list = QListWidget()
        self.pages = QStackedWidget()
        self.list.currentRowChanged.connect(self.pages.setCurrentIndex)
        self.list.itemChanged.connect(self._item_changed)
        self._build(0)
        self.list.setFixedWidth(180)
        buttons = QDialogButtonBox(QDialogButtonBox.Ok | QDialogButtonBox.Cancel)
        buttons.accepted.connect(self.dialog.accept)
        buttons.rejected.connect(self.dialog.reject)
        row = QHBoxLayout()
        row.addWidget(self.list)
        row.addWidget(self.pages, 1)
        v = QVBoxLayout(self.dialog)
        v.addLayout(row, 1)
        v.addWidget(buttons)
        self.dialog.resize(640, 520)
        self._refresh()

    def _build(self, current):
        """The list and the pages from the core's entries (again after "Add another" / "Remove")."""
        from PySide6.QtCore import Qt
        from PySide6.QtGui import QColor, QIcon, QPixmap
        from PySide6.QtWidgets import (QCheckBox, QColorDialog, QComboBox, QDoubleSpinBox, QFormLayout, QHBoxLayout, QListWidgetItem,
                                       QPushButton, QScrollArea, QWidget)
        core = self.core
        self._updating = True
        self.list.clear()
        while self.pages.count():
            w = self.pages.widget(0)
            self.pages.removeWidget(w)
            w.deleteLater()
        self._refreshers = []
        self.items = {}

        def swatch(text):
            p = QPixmap(24, 14)
            p.fill(QColor(*_rgba(text)))
            return QIcon(p)

        for label, prefix, sec, index in core.style_entries():
            item = QListWidgetItem(label, self.list)
            if prefix:
                item.setFlags(item.flags() | Qt.ItemIsUserCheckable)
                self.items[id(item)] = (item, prefix + ".enabled")
            page = QWidget()
            form = QFormLayout(page)
            if sec.get("more"):  # more of this kind
                buttons = QHBoxLayout()
                add = QPushButton("Add another")
                add.clicked.connect(lambda _=False, k=sec["key"]: self._more(k, -1))
                buttons.addWidget(add)
                if index >= 0:
                    remove = QPushButton("Remove")
                    remove.clicked.connect(lambda _=False, k=sec["key"], i=index, row=self.list.count() - 1: self._more(k, i, row))
                    buttons.addWidget(remove)
                buttons.addStretch(1)
                form.addRow(buttons)
            for f in sec["fields"]:
                path = f["key"] if not prefix else prefix + "." + f["key"]
                t = f["type"]
                if t == "bool":
                    w = QCheckBox()
                    w.toggled.connect(lambda on, p=path: self._set(p, bool(on)))
                    self._refreshers.append(lambda w=w, p=path: w.setChecked(bool(core.style_value(p))))
                elif t == "number":
                    w = QDoubleSpinBox()
                    w.setRange(f["min"], f["max"])
                    w.setSingleStep(f["step"])
                    w.setDecimals(2 if f["step"] < 0.1 else 1 if f["step"] < 1 else 0)
                    w.valueChanged.connect(lambda v, p=path: self._set(p, float(v)))
                    self._refreshers.append(lambda w=w, p=path: w.setValue(float(core.style_value(p))))
                elif t == "color":
                    w = QPushButton()

                    def pick(_=False, p=path, w=w):
                        c = QColorDialog.getColor(QColor(*_rgba(core.style_value(p))), self.dialog, "Color", QColorDialog.ShowAlphaChannel)
                        if c.isValid():
                            self._set(p, _hex((c.red(), c.green(), c.blue(), c.alpha())))
                    w.clicked.connect(pick)
                    self._refreshers.append(lambda w=w, p=path: w.setIcon(swatch(core.style_value(p))))
                else:
                    w = QComboBox()
                    names, values = _presets(self.schema, f)
                    w.addItems(names)
                    w.currentIndexChanged.connect(lambda i, p=path, values=values: i >= 0 and not self._updating and _choose(self, p, values[i]))
                    self._refreshers.append(lambda w=w, p=path, values=values: w.setCurrentIndex(_index(values, core.style_value(p))))
                form.addRow(f["label"], w)
            scroll = QScrollArea()
            scroll.setWidget(page)
            scroll.setWidgetResizable(True)
            self.pages.addWidget(scroll)
        self._updating = False
        self.list.setCurrentRow(max(0, min(current, self.list.count() - 1)))
        self._refresh()

    def _more(self, kind, index, row=0):
        """"Add another" (index -1: shows the new one) or "Remove" (shows the entry before)."""
        from PySide6.QtCore import QTimer
        if index < 0:
            if not self.core.style_add_more(kind):
                return
            entries = self.core.style_entries()
            row = max(i for i, e in enumerate(entries) if e[2]["key"] == kind)
        elif self.core.style_remove_more(kind, index):
            row -= 1
        else:
            return
        QTimer.singleShot(0, lambda: self._build(row))  # (not inside the clicked button's handler)

    def _item_changed(self, item):
        from PySide6.QtCore import Qt
        entry = self.items.get(id(item))
        if entry and not self._updating:
            self._set(entry[1], item.checkState() == Qt.Checked)

    def _ask_file(self):
        from PySide6.QtWidgets import QFileDialog
        return QFileDialog.getOpenFileName(self.dialog, "Pattern", "", "Images (%s);;All files (*)" % _IMAGE_FILES)[0]

    def _set(self, path, value):
        if self._updating:
            return
        self.core.set_style_value(path, value)
        self._refresh()

    def _refresh(self):
        from PySide6.QtCore import Qt
        self._updating = True
        for r in self._refreshers:
            r()
        for item, path in self.items.values():
            item.setCheckState(Qt.Checked if self.core.style_value(path) else Qt.Unchecked)
        self._updating = False


def edit_layer_style_qt(core, parent=None):
    """Shows the dialog for the current layer; True: the style was kept."""
    if not core.style_begin():
        return False
    d = QtStyleDialog(core, parent)
    if d.dialog.exec():
        core.style_commit()
        return True
    core.style_cancel()
    return False


# ---- Tk ----

class TkStyleDialog:
    def __init__(self, core, root):
        import tkinter as tk
        from tkinter import colorchooser, ttk
        self.core = core
        self.schema = lmb.layerStyleSchema()
        self.top = tk.Toplevel(root)
        self.top.title("Layer Style")
        self.top.transient(root)
        self.result = False
        self._updating = False
        self._refreshers = []
        left = tk.Listbox(self.top, width=24, exportselection=False)
        left.grid(row=0, column=0, sticky="ns", padx=6, pady=6)
        self.left = left
        self.page = ttk.Frame(self.top)
        self.page.grid(row=0, column=1, sticky="nsew", padx=6, pady=6)
        self.top.columnconfigure(1, weight=1)
        more = ttk.Frame(self.top)  # more of the shown kind
        more.grid(row=1, column=0, sticky="w", padx=6, pady=6)
        self.add_button = ttk.Button(more, text="Add another", command=lambda: self._more(True))
        self.add_button.pack(side="left")
        self.remove_button = ttk.Button(more, text="Remove", command=lambda: self._more(False))
        self.remove_button.pack(side="left", padx=4)
        buttons = ttk.Frame(self.top)
        buttons.grid(row=1, column=1, sticky="e", padx=6, pady=6)
        ttk.Button(buttons, text="OK", command=lambda: self._close(True)).pack(side="left", padx=4)
        ttk.Button(buttons, text="Cancel", command=lambda: self._close(False)).pack(side="left")
        self.top.protocol("WM_DELETE_WINDOW", lambda: self._close(False))
        self._tk, self._ttk, self._colorchooser = tk, ttk, colorchooser
        self._fill_list()
        left.bind("<<ListboxSelect>>", lambda _e: self.show(left.curselection()[0] if left.curselection() else 0))
        left.selection_set(0)
        self.show(0)

    def _fill_list(self):
        sel = self.left.curselection()
        self.left.delete(0, "end")
        self.entries = self.core.style_entries()
        for label, prefix, _sec, _index in self.entries:
            mark = "" if not prefix else ("[x] " if self.core.style_value(prefix + ".enabled") else "[  ] ")
            self.left.insert("end", mark + label)
        if sel:
            self.left.selection_set(sel[0])

    def _more(self, add):
        """"Add another" (then the new one is shown) or "Remove" (the entry before)."""
        _label, _prefix, sec, index = self.entries[self.shown]
        if add:
            if not self.core.style_add_more(sec["key"]):
                return
        elif index < 0 or not self.core.style_remove_more(sec["key"], index):
            return
        row = self.shown - 1
        self.left.selection_clear(0, "end")
        self._fill_list()
        if add:
            row = max(i for i, e in enumerate(self.entries) if e[2]["key"] == sec["key"])
        self.left.selection_set(row)
        self.show(row)

    def show(self, index):
        tk, ttk = self._tk, self._ttk
        for w in self.page.winfo_children():
            w.destroy()
        self._refreshers = []
        _label, prefix, sec, more_index = self.entries[index]
        self.shown = index
        self.add_button.state(["!disabled"] if sec.get("more") else ["disabled"])
        self.remove_button.state(["!disabled"] if more_index >= 0 else ["disabled"])
        self.fields = {}
        for row, f in enumerate(sec["fields"]):
            path = f["key"] if not prefix else prefix + "." + f["key"]
            ttk.Label(self.page, text=f["label"]).grid(row=row, column=0, sticky="w", pady=1)
            t = f["type"]
            if t == "bool":
                var = tk.BooleanVar()
                w = ttk.Checkbutton(self.page, variable=var, command=lambda p=path, var=var: self._set(p, bool(var.get())))
                self._refreshers.append(lambda var=var, p=path: var.set(bool(self.core.style_value(p))))
            elif t == "number":
                var = tk.DoubleVar()
                w = ttk.Spinbox(self.page, from_=f["min"], to=f["max"], increment=f["step"], textvariable=var, width=10,
                                command=lambda p=path, var=var: self._set(p, float(var.get())))
                w.bind("<FocusOut>", lambda _e, p=path, var=var: self._set_number(p, var))
                w.bind("<Return>", lambda _e, p=path, var=var: self._set_number(p, var))
                self._refreshers.append(lambda var=var, p=path: var.set(float(self.core.style_value(p))))
            elif t == "color":
                w = tk.Button(self.page, width=10)

                def pick(p=path):
                    rgba = _rgba(self.core.style_value(p))
                    got = self._colorchooser.askcolor(color="#%02x%02x%02x" % rgba[:3], parent=self.top)
                    if got and got[0]:
                        self._set(p, _hex((*[int(x) for x in got[0]], rgba[3])))
                w.configure(command=pick)
                self._refreshers.append(lambda w=w, p=path: w.configure(bg=self.core.style_value(p)[:7], text=self.core.style_value(p)))
            else:
                names, values = _presets(self.schema, f)
                w = ttk.Combobox(self.page, values=names, state="readonly", width=20)
                w.bind("<<ComboboxSelected>>", lambda _e, w=w, p=path, values=values: _choose(self, p, values[w.current()]))

                def refresh_combo(w=w, p=path, values=values):
                    i = _index(values, self.core.style_value(p))
                    w.current(i) if i >= 0 else w.set("")
                self._refreshers.append(refresh_combo)
            w.grid(row=row, column=1, sticky="w", pady=1)
            self.fields[f["key"]] = (w, path)
        self._refresh()

    def _ask_file(self):
        from tkinter import filedialog
        return filedialog.askopenfilename(parent=self.top, title="Pattern", filetypes=[("Images", _IMAGE_FILES), ("All files", "*")])

    def _set_number(self, path, var):
        try:
            self._set(path, float(var.get()))
        except Exception:  # (not a number: back to the value)
            self._refresh()

    def _set(self, path, value):
        if self._updating:
            return
        self.core.set_style_value(path, value)
        self._refresh()
        if path.endswith(".enabled"):
            self._fill_list()

    def _refresh(self):
        self._updating = True
        for r in self._refreshers:
            r()
        self._updating = False

    def _close(self, ok):
        self.result = ok
        self.top.destroy()


def edit_layer_style_tk(core, root):
    """Shows the dialog for the current layer (modal); True: the style was kept."""
    if not core.style_begin():
        return False
    d = TkStyleDialog(core, root)
    d.top.grab_set()
    root.wait_window(d.top)
    if d.result:
        core.style_commit()
        return True
    core.style_cancel()
    return False
