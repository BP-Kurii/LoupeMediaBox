"""Tkinter demo for LoupeMediaBox (no Qt needed).

    PYTHONPATH=adapters/python .venv/bin/python examples/python/lmb_tk_example.py [--docks] [images or videos ...]

--docks: a tool bar at the left edge (slides in when the cursor touches it)
and an own control panel at the bottom, both also in fullscreen.

Mouse: wheel zooms to the cursor, drag pans, Ctrl+click places a marker (with
"Markers" on), Ctrl+right click removes the nearest one. Keys (click into the
view first): Space play/pause, Left/Right -+10 s, Up/Down volume, , . frames,
+ - zoom, 0 fit, 1 100 %, N minimap, F/F11 fullscreen, Escape leaves it.
"""
import sys
import tkinter as tk
from tkinter import filedialog

from loupemediabox import DockMode, DockSide
from loupemediabox.tk import LoupeMediaBoxWidget


def install_docks(view):
    """Factories: Tk builds them again for the fullscreen window."""
    cp = view.controlPanel

    def tools(master):
        f = tk.Frame(master, background="#262a30", width=150)
        tk.Label(f, text="Tools", background="#262a30", foreground="#ddd", font=("TkDefaultFont", 10, "bold")).pack(pady=6)

        def pin():
            d = view.docks.left
            d.mode = DockMode.AutoReveal if d.mode == DockMode.Pinned else DockMode.Pinned

        for text, fn in (("Fit", view.zoom.zoomFit), ("100 %", view.zoom.zoomOriginal),
                         ("Minimap", view.box.toggleMinimap), ("Pin this bar", pin)):
            tk.Button(f, text=text, command=fn).pack(fill="x", padx=8, pady=3)
        return f

    def panel(master):
        f = tk.Frame(master, background="#1d2a38", height=44)
        play = tk.Button(f, text="Play", width=6, command=cp.togglePlay)
        play.pack(side="left", padx=6, pady=6)
        pos = tk.DoubleVar(master=f, value=0.0)
        scale = tk.Scale(f, from_=0, to=1000, orient="horizontal", showvalue=False, variable=pos,
                         command=lambda v: setattr(cp, "currentTime", float(v) / 1000 * cp.duration) if dragging[0] else None)
        scale.pack(side="left", fill="x", expand=True, padx=6)
        label = tk.Label(f, text="0.0 s", background="#1d2a38", foreground="#eee", width=8)
        label.pack(side="left", padx=6)
        dragging = [False]
        scale.bind("<ButtonPress-1>", lambda e: dragging.__setitem__(0, True))
        scale.bind("<ButtonRelease-1>", lambda e: dragging.__setitem__(0, False))

        def refresh(*_):
            if not f.winfo_exists():
                return
            play.configure(text="Pause" if cp.isPlaying() else "Play")
            d = cp.duration
            if not dragging[0]:
                pos.set(cp.currentTime / d * 1000 if d > 0 else 0)
            label.configure(text=f"{cp.currentTime:.1f} s")

        conns = [view.box.onTimeUpdate.connect(refresh), view.box.onPlay.connect(refresh), view.box.onPause.connect(refresh)]
        f.bind("<Destroy>", lambda e: [c.disconnect() for c in conns] if e.widget is f else None)
        refresh()
        return f

    view.setDockWidget(DockSide.Left, tools)
    view.setCustomControlPanel(panel)


def main():
    root = tk.Tk()
    root.title("LoupeMediaBox – Tkinter demo")
    root.geometry("1000x680")
    bar = tk.Frame(root)
    bar.pack(side="top", fill="x")
    view = LoupeMediaBoxWidget(root, width=1000, height=640)
    view.pack(side="top", fill="both", expand=True)

    def open_files():
        for path in filedialog.askopenfilenames(parent=root, title="Add images or videos as layers"):
            view.layers.add().load(path)

    markers = tk.BooleanVar(value=False)
    minimap = tk.BooleanVar(value=False)
    still = tk.BooleanVar(value=True)

    def button(text, command):
        tk.Button(bar, text=text, command=command).pack(side="left", padx=2, pady=2)

    def check(text, var, command):
        tk.Checkbutton(bar, text=text, variable=var, command=command).pack(side="left", padx=4)

    button("Open…", open_files)
    button("Fit", view.zoom.zoomFit)
    button("100 %", view.zoom.zoomOriginal)
    button("Play/Pause", view.controlPanel.togglePlay)
    button("Fullscreen", view.box.toggleFullscreen)
    check("Markers", markers, lambda: setattr(view.markers, "enabled", markers.get()))
    check("Minimap", minimap, lambda: setattr(view.minimap, "visible", minimap.get()))
    check("Better still", still, lambda: setattr(view.controlPanel, "stillEnhancement", still.get()))
    view.box.onMinimapVisibilityChange.connect(minimap.set)

    status = tk.Label(root, anchor="w")
    status.pack(side="bottom", fill="x")
    view.box.onZoomChange.connect(lambda f: status.configure(text=f"Zoom {f * 100:.0f} %"))

    args = sys.argv[1:]
    if "--docks" in args:
        args.remove("--docks")
        install_docks(view)
    for path in args:
        view.layers.add().load(path)
    view._canvas.focus_set()
    root.mainloop()


if __name__ == "__main__":
    main()
