#!/usr/bin/env python3
"""LoupeMediaBox demo: an image editor like GIMP/Photoshop, in Python with Tkinter (no Qt).

Tools left and the layers panel right in the box's dock areas (pinned; Tab hides both):
layers and groups, styles, masks, transforms, effects, the document, .lmb open/save,
export, and brush / eraser / mask painting with undo (../editor_core.py).

    python3 imageeditor_tk.py [images...]
    python3 imageeditor_tk.py --selftest out-dir     (needs a display; the window stays withdrawn)
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import editor_core as ec  # noqa: E402  (also puts loupemediabox on the path)
import ui_actions  # noqa: E402  (demo/python/ui_actions.py)
import style_dialog  # noqa: E402  (demo/python/style_dialog.py)

import tkinter as tk  # noqa: E402
from tkinter import colorchooser, filedialog, simpledialog, ttk  # noqa: E402

import loupemediabox as lmb  # noqa: E402
from loupemediabox.tk import LoupeMediaBoxWidget  # noqa: E402


class Editor:
    def __init__(self, root):
        self.root = root
        root.title("LoupeMediaBox Image Editor")
        root.geometry("1300x820")
        self.status = tk.StringVar()
        ttk.Label(root, textvariable=self.status, anchor="w", padding=(6, 2)).pack(side="bottom", fill="x")
        self.view = LoupeMediaBoxWidget(root, width=1000, height=700)
        self.view.pack(fill="both", expand=True)
        self._updating = False
        self._refresh_pending = False
        self.core = ec.EditorCore(self.view.box, self.schedule_refresh)
        b = self.view.box
        for s in (b.onLayerAdd, b.onLayerRemove, b.onLayerReorder, b.onLayerVisibilityChange):
            s.connect(lambda *_: self.schedule_refresh())
        self.build_tools()
        self.build_layers()
        self.build_menus()
        self.refresh()

    @property
    def box(self):
        return self.view.box

    # ---- panels (children of the box widget: its dock areas) ----
    def build_tools(self):
        panel = ttk.Frame(self.view, padding=6)
        self.tool_var = tk.StringVar(value=self.core.tool)
        for tool in ec.TOOLS:
            ttk.Radiobutton(panel, text=ec.TOOL_LABELS[tool], value=tool, variable=self.tool_var,
                            command=lambda t=tool: self.core.set_tool(t)).pack(fill="x", anchor="w")
        self.color_button = tk.Button(panel, text="Color", command=self.pick_color)
        self.color_button.pack(fill="x", pady=4)
        ttk.Label(panel, text="Size").pack(anchor="w")
        tk.Scale(panel, from_=0, to=200, orient="horizontal", command=lambda v: setattr(self.box.editing, "brushRadius", float(v))).pack(fill="x")
        ttk.Label(panel, text="Strength").pack(anchor="w")
        strength = tk.Scale(panel, from_=1, to=100, orient="horizontal", command=lambda v: setattr(self.core, "strength", float(v) / 100.0))
        strength.set(100)
        strength.pack(fill="x")
        self.update_color_button()
        self.view.setDockWidget(lmb.DockSide.Left, panel)
        self.box.docks.left.mode = lmb.DockMode.Pinned
        self.box.docks.left.size = 150

    def pick_color(self):
        r, g, b_, _a = self.core.color
        rgb, _hex = colorchooser.askcolor(color=f"#{r:02x}{g:02x}{b_:02x}", title="Brush color")
        if rgb:
            self.core.color = (int(rgb[0]), int(rgb[1]), int(rgb[2]), 255)
            self.update_color_button()

    def update_color_button(self):
        r, g, b_, _a = self.core.color
        self.color_button.configure(background=f"#{r:02x}{g:02x}{b_:02x}")

    def build_layers(self):
        panel = ttk.Frame(self.view, padding=6)
        self.tree = ttk.Treeview(panel, columns=("style", "mask"), height=14)
        self.tree.heading("#0", text="Layer")
        self.tree.heading("style", text="Style")
        self.tree.heading("mask", text="")
        self.tree.column("mask", width=40)
        self.tree.pack(fill="both", expand=True)
        self.tree.bind("<<TreeviewSelect>>", self.tree_selected)
        self.tree.bind("<Double-Button-1>", self.toggle_visible)
        self.layer_of = {}
        row = ttk.Frame(panel)
        row.pack(fill="x", pady=2)
        for text, action in (("+", self.core.add_empty_layer), ("G", self.core.add_group), ("Open", self.import_layer),
                             ("↑", lambda: self.core.move_current(+1)), ("↓", lambda: self.core.move_current(-1)),
                             ("→G", self.core.into_group_below), ("G←", self.core.out_of_group), ("✕", self.core.remove_current)):
            ttk.Button(row, text=text, width=4, command=action).pack(side="left")
        self.props = ttk.LabelFrame(panel, text="Layer (double click in the list: visible)", padding=4)
        self.props.pack(fill="x")
        self.name_var = tk.StringVar()
        e = ttk.Entry(self.props, textvariable=self.name_var)
        e.bind("<Return>", lambda _e: self.set_prop("name", self.name_var.get()))
        self.grid_row("Name", e)
        self.opacity = tk.Scale(self.props, from_=0, to=100, orient="horizontal", command=lambda v: self.set_prop("opacity", float(v) / 100.0))
        self.grid_row("Opacity", self.opacity)
        self.blend = ttk.Combobox(self.props, state="readonly", values=[m.name for m in ec.BLEND_MODES])
        self.blend.bind("<<ComboboxSelected>>", lambda _e: self.set_prop("blendMode", ec.BLEND_MODES[self.blend.current()]))
        self.grid_row("Blend", self.blend)
        self.scope = ttk.Combobox(self.props, state="readonly", values=["Global", "Within group", "Layer below only"])
        self.scope.bind("<<ComboboxSelected>>", lambda _e: self.set_prop("blendScope", ec.SCOPES[self.scope.current()]))
        self.grid_row("Scope", self.scope)
        masks = ttk.Frame(self.props)
        ttk.Button(masks, text="Add mask", command=lambda: self.core.add_mask()).pack(side="left")
        ttk.Button(masks, text="Remove", command=lambda: self.core.current is not None and (self.core.current.clearMask(), self.refresh())).pack(side="left")
        self.mask_on = tk.BooleanVar()
        ttk.Checkbutton(masks, text="on", variable=self.mask_on, command=lambda: self.set_prop("maskEnabled", self.mask_on.get())).pack(side="left")
        self.mask_inv = tk.BooleanVar()
        ttk.Checkbutton(masks, text="inverted", variable=self.mask_inv, command=lambda: self.set_prop("maskInverted", self.mask_inv.get())).pack(side="left")
        self.grid_row("Mask", masks)
        self.tvars = {k: tk.DoubleVar() for k in ("x", "y", "scale", "angle")}
        pos = ttk.Frame(self.props)
        for k in ("x", "y"):
            s = ttk.Spinbox(pos, from_=-100000, to=100000, increment=1, width=8, textvariable=self.tvars[k], command=self.apply_transform)
            s.bind("<Return>", lambda _e: self.apply_transform())
            s.pack(side="left")
        self.grid_row("Position", pos)
        for k, label, lo, hi, step in (("scale", "Scale %", 1, 10000, 5), ("angle", "Angle °", -180, 180, 5)):
            s = ttk.Spinbox(self.props, from_=lo, to=hi, increment=step, width=8, textvariable=self.tvars[k], command=self.apply_transform)
            s.bind("<Return>", lambda _e: self.apply_transform())
            self.grid_row(label, s)
        self.flip_h, self.flip_v = tk.BooleanVar(), tk.BooleanVar()
        flips = ttk.Frame(self.props)
        ttk.Checkbutton(flips, text="mirror ↔", variable=self.flip_h, command=self.apply_transform).pack(side="left")
        ttk.Checkbutton(flips, text="mirror ↕", variable=self.flip_v, command=self.apply_transform).pack(side="left")
        self.grid_row("", flips)
        extra = ttk.Frame(self.props)
        ttk.Button(extra, text="Reset transform",
                   command=lambda: self.core.current is not None and (self.core.current.transform.reset(), self.refresh())).pack(side="left")
        ttk.Button(extra, text="Effects…", command=self.show_effects).pack(side="left")
        ttk.Button(extra, text="Layer Style…", command=lambda: style_dialog.edit_layer_style_tk(self.core, self.root)).pack(side="left")
        self.grid_row("", extra)
        self.view.setDockWidget(lmb.DockSide.Right, panel)
        self.box.docks.right.mode = lmb.DockMode.Pinned
        self.box.docks.right.size = 360

    def grid_row(self, label, widget):
        r = self.props.grid_size()[1]
        ttk.Label(self.props, text=label).grid(row=r, column=0, sticky="w")
        widget.grid(row=r, column=1, sticky="ew")
        self.props.columnconfigure(1, weight=1)

    def tree_selected(self, _e):
        if self._updating:
            return
        sel = self.tree.selection()
        layer = self.layer_of.get(sel[0]) if sel else None
        # (refresh() selects the current item too: that event comes later and changes nothing)
        if layer is not None and layer is not self.core.current:
            self.core.select(layer)

    def toggle_visible(self, e):
        item = self.tree.identify_row(e.y)
        layer = self.layer_of.get(item)
        if layer is not None:
            layer.visible = not layer.visible
            self.refresh()

    def set_prop(self, name, value):
        c = self.core.current
        if c is None or self._updating:
            return
        setattr(c, name, value)
        if name in ("name", "blendMode"):
            self.schedule_refresh()

    def apply_transform(self):
        c = self.core.current
        if c is None or self._updating or c.isGroup():
            return
        try:
            x, y, scale, angle = (self.tvars[k].get() for k in ("x", "y", "scale", "angle"))
        except tk.TclError:
            return  # (half typed)
        t = c.transform
        t.x, t.y = x, y
        t.scaleX = t.scaleY = max(0.01, scale) / 100.0
        t.angle = angle
        t.flipHorizontal, t.flipVertical = self.flip_h.get(), self.flip_v.get()

    def show_effects(self):
        layer = self.core.current
        if layer is None:
            return
        win = tk.Toplevel(self.root)
        win.title("Effects: " + layer.name)
        for r, (label, attr, lo, hi) in enumerate(ec.EFFECTS):
            ttk.Label(win, text=label).grid(row=r, column=0, sticky="w", padx=6)
            var = tk.DoubleVar(value=getattr(layer.adjustments, attr))
            tk.Scale(win, from_=lo, to=hi, resolution=(hi - lo) / 200.0, orient="horizontal", length=260, variable=var,
                     command=lambda v, attr=attr: self.core.set_effect(attr, float(v))).grid(row=r, column=1, padx=6)
        ttk.Button(win, text="Reset", command=lambda: (layer.adjustments.reset(), win.destroy())).grid(row=len(ec.EFFECTS), column=0, columnspan=2)

    # ---- refresh ----
    def schedule_refresh(self):
        if not self._refresh_pending:
            self._refresh_pending = True
            self.root.after_idle(self.refresh)

    refresh_count = 0

    def refresh(self):
        self._refresh_pending = False
        self.refresh_count += 1
        if not hasattr(self, "tree"):
            return  # (during construction)
        self._updating = True
        self.tool_var.set(self.core.tool)
        self.tree.delete(*self.tree.get_children())
        self.layer_of = {}
        parents = {}
        for layer, depth in self.core.walk():
            parent = parents.get(depth - 1, "")
            name = (layer.name or ("(group)" if layer.isGroup() else "(layer)")) + ("" if layer.visible else "  (hidden)")
            item = self.tree.insert(parent, "end", text=name, open=True,
                                    values=(f"{lmb.BlendMode(layer.blendMode).name} {round(layer.opacity * 100)} %", "mask" if layer.hasMask() else ""))
            self.layer_of[item] = layer
            parents[depth] = item
            if layer is self.core.current:
                self.tree.selection_set(item)
        c = self.core.current
        if c is not None:
            self.name_var.set(c.name)
            self.opacity.set(round(c.opacity * 100))
            self.blend.current(ec.BLEND_MODES.index(lmb.BlendMode(c.blendMode)))
            self.scope.current(ec.SCOPES.index(lmb.BlendScope(c.blendScope)))
            self.mask_on.set(c.maskEnabled)
            self.mask_inv.set(c.maskInverted)
            t = c.transform
            self.tvars["x"].set(t.x)
            self.tvars["y"].set(t.y)
            self.tvars["scale"].set(t.scaleX * 100)
            self.tvars["angle"].set(t.angle)
            self.flip_h.set(t.flipHorizontal)
            self.flip_v.set(t.flipVertical)
        self._updating = False

    # ---- menus ----
    def build_menus(self):
        b = self.box
        bar = tk.Menu(self.root)
        self.root.configure(menu=bar)

        def menu(label):
            m = tk.Menu(bar, tearoff=False)
            bar.add_cascade(label=label, menu=m)
            return m

        f = menu("File")
        f.add_command(label="New…", command=self.new_dialog)
        f.add_command(label="Open image…", command=self.open_image)
        f.add_command(label="Open .lmb…", command=self.open_lmb)
        f.add_command(label="Save .lmb…", command=self.save_lmb)
        f.add_separator()
        f.add_command(label="Import as layer…", command=self.import_layer)
        f.add_command(label="Export picture…", command=self.export)
        f.add_command(label="Export layer…", command=self.export_layer)
        f.add_separator()
        f.add_command(label="Quit", command=self.root.destroy)
        e = menu("Edit")
        e.add_command(label="Undo", accelerator="Ctrl+Z", command=self.core.undo)
        self.root.bind_all("<Control-z>", lambda _e: self.core.undo())
        ui_actions.add_tk_actions(self.root, self.core.actions(), {"Edit": e, "Select": menu("Select"), "Text": menu("Text")})
        d = menu("Document")
        d.add_command(label="Size…", command=self.size_dialog)
        d.add_command(label="Turn 90° clockwise", command=lambda: b.document.turn(1))
        d.add_command(label="Turn 90° counter-clockwise", command=lambda: b.document.turn(-1))
        d.add_command(label="Automatic size", command=b.document.reset)
        w = menu("View")
        ui_actions.add_tk_actions(self.root, self.core.actions(), {"View": w})  # (fullscreen with the panels at the edges)
        w.add_command(label="Fit", command=b.zoom.zoomFit)
        w.add_command(label="100 %", command=b.zoom.zoomOriginal)
        self.grid_var = tk.BooleanVar(value=True)
        w.add_checkbutton(label="Pixel grid (from 800 %)", variable=self.grid_var, command=lambda: setattr(b.editing, "pixelGrid", self.grid_var.get()))
        self.mini_var = tk.BooleanVar(value=False)
        w.add_checkbutton(label="Minimap", variable=self.mini_var, command=lambda: setattr(b.minimap, "visible", self.mini_var.get()))
        self.nearest_var = tk.BooleanVar(value=False)
        w.add_checkbutton(label="Pixel-exact zoom (nearest)", variable=self.nearest_var,
                          command=lambda: setattr(b.zoom, "interpolation", lmb.Interpolation.Nearest if self.nearest_var.get() else lmb.Interpolation.Auto))
        w.add_command(label="Hide / show the panels (Tab)", command=b.docks.toggleAll)

    def ask_size(self, title, w, h):
        text = simpledialog.askstring(title, "Width x height", initialvalue=f"{w}x{h}", parent=self.root)
        wh = (text or "").split("x")
        if len(wh) == 2 and wh[0].strip().isdigit() and wh[1].strip().isdigit():
            return min(30000, max(1, int(wh[0]))), min(30000, max(1, int(wh[1])))
        return None

    def new_dialog(self):
        s = self.ask_size("New document", 1920, 1080)
        if s:
            self.core.new_document(*s)

    def size_dialog(self):
        s = self.ask_size("Document size", *self.box.document.size())
        if s:
            self.box.document.setSize(*s)

    def report(self, error):
        if error:
            self.status.set(str(error))

    def open_image(self):
        path = filedialog.askopenfilename(title="Open image (PSD/TIFF with layers)")
        if path:
            self.report(self.core.open_image(path))

    def import_layer(self):
        path = filedialog.askopenfilename(title="Open as layer")
        if path:
            self.report(self.core.import_layer(path))

    def open_lmb(self):
        path = filedialog.askopenfilename(title="Open document", filetypes=[("LoupeMediaBox", "*.lmb")])
        if path:
            try:
                self.core.open_lmb(path)
            except OSError as e:
                self.report(e)

    def save_lmb(self):
        path = filedialog.asksaveasfilename(title="Save document", defaultextension=".lmb", initialfile="picture.lmb")
        if path:
            try:
                self.core.save_lmb(path)
            except OSError as e:
                self.report(e)

    def export(self):
        path = filedialog.asksaveasfilename(title="Export", defaultextension=".png", initialfile="picture.png")
        if path:
            try:
                self.box.save(path)
            except OSError as e:
                self.report(e)

    def export_layer(self):
        c = self.core.current
        if c is None:
            return
        path = filedialog.asksaveasfilename(title="Export layer", defaultextension=".png", initialfile=(c.name or "layer") + ".png")
        if path:
            try:
                c.save(path)
            except OSError as e:
                self.report(e)


def main():
    try:
        root = tk.Tk()
    except tk.TclError as e:
        print("no display:", e)
        return 77  # (CTest: skipped)
    editor = Editor(root)
    args = sys.argv[1:]
    if len(args) == 2 and args[0] == "--selftest":
        root.withdraw()
        rc = ec.self_test(editor.core, args[1], root.update, lambda: editor.refresh_count)
        # the Layer Style dialog (not modal here): its "On" checkbox switches an effect live, Cancel undoes it
        core = editor.core
        core.add_empty_layer()
        core.style_begin()
        d = style_dialog.TkStyleDialog(core, root)
        d.top.withdraw()
        stroke = [s["label"] for s in d.schema["sections"]].index("Stroke")
        d.show(stroke)
        d.fields["enabled"][0].invoke()
        live = core.current.style().stroke.enabled
        rows = d.left.size()  # "Add another": a second stroke, its entry shown
        d.add_button.invoke()
        live = live and d.left.size() == rows + 1 and len(core.current.style().moreStrokes) == 1
        live = live and d.entries[d.shown][0] == "Stroke 2" and "disabled" not in d.remove_button.state()
        d.remove_button.invoke()
        live = live and d.left.size() == rows and core.current.style().moreStrokes == []
        d._close(False)
        core.style_cancel()
        if not (live and not core.current.style().stroke.enabled):
            print("FAILED: the Layer Style dialog")
            rc = 1
        root.destroy()
        return rc
    if not args:
        editor.core.new_document(1600, 1000)
    elif editor.core.open_image(args[0]) is None:
        for path in args[1:]:
            editor.core.import_layer(path)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
