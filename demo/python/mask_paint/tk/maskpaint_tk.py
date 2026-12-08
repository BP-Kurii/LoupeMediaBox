#!/usr/bin/env python3
"""LoupeMediaBox demo: "Mask Paint", pixel-exact painting of label masks, in Python with Tkinter.

A label map over the image (class colors with an opacity), a pixel-exact brush with the
library's brush cursor, an eraser, a fill by color, undo/redo, the mask as a gray PNG
(../mask_core.py, shared with the PySide6 version).

    python3 maskpaint_tk.py [image [mask.png]]
    python3 maskpaint_tk.py --selftest out-dir     (needs a display; the window stays withdrawn)
"""
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import mask_core as mc  # noqa: E402  (also puts loupemediabox on the path)
import ui_actions  # noqa: E402  (demo/python/ui_actions.py)

import tkinter as tk  # noqa: E402
from tkinter import filedialog, ttk  # noqa: E402

import loupemediabox as lmb  # noqa: E402
from loupemediabox.tk import LoupeMediaBoxWidget  # noqa: E402


class MaskPaint:
    def __init__(self, root):
        self.root = root
        root.title("LoupeMediaBox Mask Paint")
        root.geometry("1200x800")
        self.status = tk.StringVar()
        ttk.Label(root, textvariable=self.status, anchor="w", padding=(6, 2)).pack(side="bottom", fill="x")
        self.view = LoupeMediaBoxWidget(root, width=950, height=720)
        self.view.pack(fill="both", expand=True)
        self.core = mc.MaskCore(self.view.box, self.refresh, self.status.set)
        self.view.box.onEditHover.connect(lambda e: self.show_pixel(e.x, e.y))
        self.view.box.onEditMove.connect(lambda e: self.show_pixel(e.x, e.y))
        self.build_panel()
        self.build_menus()
        self.refresh()

    def build_panel(self):
        panel = ttk.Frame(self.view, padding=6)
        self.tool_var = tk.StringVar(value=self.core.tool)
        for tool in mc.TOOLS:
            ttk.Radiobutton(panel, text=mc.TOOL_LABELS[tool], value=tool, variable=self.tool_var,
                            command=lambda t=tool: self.core.set_tool(t)).pack(anchor="w")
        ttk.Label(panel, text="Classes").pack(anchor="w", pady=(6, 0))
        self.classes = tk.Listbox(panel, height=10, exportselection=False)
        for i, (name, (r, g, b, a)) in enumerate(mc.CLASSES):
            self.classes.insert("end", f"{i}  {name}")
            if a:
                self.classes.itemconfigure(i, background=f"#{r:02x}{g:02x}{b:02x}")
        self.classes.bind("<<ListboxSelect>>", self.class_selected)
        self.classes.pack(fill="both", expand=True)
        ttk.Label(panel, text="Brush radius (px)").pack(anchor="w")
        self.size = tk.Scale(panel, from_=0, to=100, orient="horizontal", command=lambda v: self.core.set_radius(int(float(v))))
        self.size.set(self.core.radius)
        self.size.pack(fill="x")
        ttk.Label(panel, text="Fill tolerance").pack(anchor="w")
        tol = tk.Scale(panel, from_=0, to=255, orient="horizontal", command=lambda v: setattr(self.core, "tolerance", int(float(v))))
        tol.set(self.core.tolerance)
        tol.pack(fill="x")
        ttk.Label(panel, text="Mask opacity %").pack(anchor="w")
        op = tk.Scale(panel, from_=0, to=100, orient="horizontal", command=lambda v: self.core.set_overlay_opacity(float(v) / 100.0))
        op.set(60)
        op.pack(fill="x")
        self.show_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(panel, text="Show the mask", variable=self.show_var,
                        command=lambda: self.core.set_overlay_visible(self.show_var.get())).pack(anchor="w")
        self.view.setDockWidget(lmb.DockSide.Right, panel)
        self.view.box.docks.right.mode = lmb.DockMode.Pinned
        self.view.box.docks.right.size = 220

    def class_selected(self, _e):
        sel = self.classes.curselection()
        if sel and sel[0] != self.core.active_class:
            self.core.active_class = sel[0]

    def build_menus(self):
        b = self.view.box
        bar = tk.Menu(self.root)
        self.root.configure(menu=bar)
        f = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="File", menu=f)
        f.add_command(label="Open image…", command=self.open_image)
        f.add_command(label="Load mask…", command=self.load_mask)
        f.add_command(label="Save mask…", command=self.save_mask)
        f.add_command(label="Save the colored overlay…", command=self.save_overlay)
        f.add_separator()
        f.add_command(label="Quit", command=self.root.destroy)
        e = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="Edit", menu=e)
        e.add_command(label="Undo", accelerator="Ctrl+Z", command=self.core.undo)
        e.add_command(label="Redo", accelerator="Ctrl+Y", command=self.core.redo)
        self.root.bind_all("<Control-z>", lambda _e: self.core.undo())
        self.root.bind_all("<Control-y>", lambda _e: self.core.redo())
        self.root.bind_all("<bracketleft>", lambda _e: self.size.set(self.size.get() - 1))
        self.root.bind_all("<bracketright>", lambda _e: self.size.set(self.size.get() + 1))
        sel = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="Select", menu=sel)
        ui_actions.add_tk_actions(self.root, self.core.actions(), {"Edit": e, "Select": sel})
        w = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="View", menu=w)
        w.add_command(label="Fit", command=b.zoom.zoomFit)
        w.add_command(label="100 %", command=b.zoom.zoomOriginal)
        self.grid_var = tk.BooleanVar(value=True)
        w.add_checkbutton(label="Pixel grid", variable=self.grid_var, command=lambda: setattr(b.editing, "pixelGrid", self.grid_var.get()))

    def open_image(self):
        path = filedialog.askopenfilename(title="Open image")
        if path and self.core.open_image(path):
            self.root.title(os.path.basename(path) + " - LoupeMediaBox Mask Paint")

    def load_mask(self):
        path = filedialog.askopenfilename(title="Load mask", filetypes=[("Mask", "*.png")])
        if path:
            self.core.load_mask(path)

    def save_mask(self):
        path = filedialog.asksaveasfilename(title="Save mask", defaultextension=".png", initialfile="mask.png")
        if path:
            self.core.save_mask(path)

    def save_overlay(self):
        path = filedialog.asksaveasfilename(title="Save overlay", defaultextension=".png", initialfile="overlay.png")
        if path:
            try:
                self.core.save_overlay(path)
            except OSError as e:
                self.status.set(str(e))

    def show_pixel(self, x, y):
        c = self.core.label_at(x, y)
        if c >= 0:
            self.status.set(f"x {x}  y {y}   class {c} ({mc.CLASSES[c][0]})")

    def refresh(self):
        if not hasattr(self, "tool_var"):
            return  # (during construction)
        self.tool_var.set(self.core.tool)
        sel = self.classes.curselection()
        if not sel or sel[0] != self.core.active_class:
            self.classes.selection_clear(0, "end")
            self.classes.selection_set(self.core.active_class)


def main():
    try:
        root = tk.Tk()
    except tk.TclError as e:
        print("no display:", e)
        return 77  # (CTest: skipped)
    w = MaskPaint(root)
    args = sys.argv[1:]
    if len(args) == 2 and args[0] == "--selftest":
        root.withdraw()
        rc = mc.self_test(w.core, args[1], root.update)
        root.destroy()
        return rc
    if args and w.core.open_image(args[0]) and len(args) > 1:
        w.core.load_mask(args[1])
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
