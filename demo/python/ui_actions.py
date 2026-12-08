"""The demo cores' menu commands (menu, label, shortcut, run, checked, separator before) into
PySide6 or Tk menus, so both UIs show the same commands."""


def add_qt_actions(actions, menus):
    """menus: {"Edit": QMenu, ...}"""
    from PySide6.QtGui import QKeySequence
    for menu, label, shortcut, run, checked, sep in actions:
        m = menus.get(menu)
        if m is None:
            continue
        if sep:
            m.addSeparator()
        a = m.addAction(label)
        if shortcut:
            a.setShortcut(QKeySequence(shortcut))
        a.triggered.connect(lambda _=False, run=run: run())
        if checked is not None:
            a.setCheckable(True)
            m.aboutToShow.connect(lambda a=a, checked=checked: a.setChecked(checked()))


def tk_sequence(shortcut):
    """"Ctrl+Shift+A" -> "<Control-Shift-A>", "Del" -> "<Delete>", "Shift+F5" -> "<Shift-F5>"."""
    parts = shortcut.split("+")
    key = parts[-1]
    mods = ["Control" if p == "Ctrl" else p for p in parts[:-1]]
    key = {"Del": "Delete"}.get(key, key)
    if len(key) == 1:
        key = key.upper() if "Shift" in mods else key.lower()
    return "<" + "-".join(mods + [key]) + ">"


def add_tk_actions(root, actions, menus):
    """menus: {"Edit": tk.Menu, ...}; the shortcuts are bound on the whole window."""
    import tkinter as tk
    for menu, label, shortcut, run, checked, sep in actions:
        m = menus.get(menu)
        if m is None:
            continue
        if sep:
            m.add_separator()
        if checked is not None:
            var = tk.BooleanVar(value=checked())
            m.add_checkbutton(label=label, variable=var, command=lambda run=run: run())
            m.configure(postcommand=_chain(m.cget("postcommand"), lambda var=var, checked=checked: var.set(checked())))
        else:
            m.add_command(label=label, accelerator=shortcut, command=lambda run=run: run())
        if shortcut:  # (not while typing in a text field: Del, Ctrl+A belong to it there)
            root.bind_all(tk_sequence(shortcut), lambda e, run=run: None if _typing(e) else run())


def _chain(old, new):
    if not old:
        return new
    if isinstance(old, str):  # (a Tcl command name: keep it)
        return lambda: (new(),)
    return lambda: (old(), new())


def _typing(event):
    import tkinter as tk
    from tkinter import ttk
    return isinstance(event.widget, (tk.Entry, tk.Text, tk.Spinbox, ttk.Entry))
