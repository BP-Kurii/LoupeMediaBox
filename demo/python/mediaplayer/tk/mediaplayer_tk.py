#!/usr/bin/env python3
"""LoupeMediaBox demo: a media player like VLC, in Python with Tkinter (no Qt, no Pillow).

Playlist (list on the right), more files at once as layers with a start delay each (below
the playlist), the built-in control panel or an own one made of Tk widgets,
time ranges, speed, volume, fullscreen, the enhanced still frame and the layer effects.
Everything goes through the public API (widget.box).

    python3 mediaplayer_tk.py [files...]
    python3 mediaplayer_tk.py --selftest file     (needs a display; the window stays withdrawn)

The loupemediabox package comes from ../bin (tools/demos/stage.py) or the source tree.
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
for candidate in (os.path.join(HERE, "..", "..", "..", "..", "adapters", "python"), os.path.join(HERE, "..", "bin")):  # (the source tree first; bin/ in a shipped demo)
    if os.path.isdir(os.path.join(candidate, "loupemediabox")):
        sys.path.insert(0, os.path.abspath(candidate))
        break

import tkinter as tk  # noqa: E402
from tkinter import filedialog, ttk  # noqa: E402

import loupemediabox as lmb  # noqa: E402
from loupemediabox.tk import LoupeMediaBoxWidget  # noqa: E402

MEDIA_TYPES = [("Media", "*.mp4 *.mkv *.webm *.avi *.mov *.mpg *.mpeg *.m4v *.wmv *.flv *.ts *.mp3 *.wav *.ogg *.flac *.m4a "
                         "*.opus *.gif *.webp *.png *.apng *.jpg *.jpeg *.heic *.avif *.tif *.tiff *.bmp *.svg"),
               ("All files", "*")]

EFFECTS = [  # (label, attribute, from, to)
    ("Brightness", "brightness", -1.0, 1.0),
    ("Contrast", "contrast", 0.0, 3.0),
    ("Gamma", "gamma", 0.2, 3.0),
    ("Saturation", "saturation", 0.0, 3.0),
    ("Hue (°)", "hue", -180.0, 180.0),
    ("Shadows", "shadows", 0.0, 1.0),
    ("Highlights", "highlights", 0.0, 1.0),
    ("Sharpen", "sharpen", 0.0, 3.0),
    ("Denoise (spatial)", "denoiseLumaSpatial", 0.0, 10.0),
    ("Denoise (over time)", "denoiseLumaTemporal", 0.0, 10.0),
    ("Anti-flicker (frames)", "antiFlicker", 0.0, 50.0),
    ("Deblock", "deblock", 0.0, 1.0),
    ("Deband", "deband", 0.0, 1.0),
    ("Deblur (paused)", "deblur", 0.0, 1.0),
]
DEFAULTS = {"contrast": 1.0, "gamma": 1.0, "saturation": 1.0}


def format_time(s):
    s = max(0.0, s or 0.0)
    total = int(s)
    return f"{total // 3600}:{total // 60 % 60:02d}:{total % 60:02d}.{int((s - total) * 10)}"


class OwnPanel(tk.Frame):
    """An own control panel of Tk widgets; it drives box.controlPanel like the built-in one.
    Made by a factory, so fullscreen gets its own copy."""

    def __init__(self, master, player):
        super().__init__(master, background="#1e2024")
        self.player = player
        cp = player.box.controlPanel
        style = {"background": "#1e2024", "foreground": "white", "activebackground": "#3a3d44", "activeforeground": "white",
                 "relief": "flat", "borderwidth": 0, "padx": 6}
        self.play = tk.Button(self, text="▶", command=cp.togglePlay, **style)
        self.play.pack(side="left")
        for text, cmd in (("■", cp.stop), ("◀|", cp.prevFrame), ("|▶", cp.nextFrame)):
            tk.Button(self, text=text, command=cmd, **style).pack(side="left")
        self.time = tk.Scale(self, from_=0, to=10000, orient="horizontal", showvalue=False, background="#1e2024",
                             highlightthickness=0, troughcolor="#3a3d44", command=self._seek)
        self.time.pack(side="left", fill="x", expand=True, padx=6)
        self.label = tk.Label(self, background="#1e2024", foreground="white")
        self.label.pack(side="left")
        self.speed = ttk.Combobox(self, width=6, state="readonly", values=[f"{s:g}x" for s in (0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0)])
        self.speed.set("1x")
        self.speed.bind("<<ComboboxSelected>>", lambda _e: setattr(cp, "speed", float(self.speed.get()[:-1])))
        self.speed.pack(side="left", padx=4)
        self.repeat = tk.BooleanVar(value=cp.repeat)
        tk.Checkbutton(self, text="Repeat", variable=self.repeat, command=lambda: setattr(cp, "repeat", self.repeat.get()),
                       selectcolor="#3a3d44", **{k: v for k, v in style.items() if k != "padx"}).pack(side="left")
        self.mute = tk.Button(self, text="🔊", command=lambda: setattr(cp, "muted", not cp.muted), **style)
        self.volume = tk.Scale(self, from_=0, to=100, orient="horizontal", showvalue=False, length=90, background="#1e2024",
                               highlightthickness=0, troughcolor="#3a3d44", command=lambda v: setattr(cp, "volume", float(v)))
        tk.Button(self, text="⛶", command=lambda: setattr(player.box, "fullscreen", not player.box.fullscreen), **style).pack(side="right")
        self._updating = False
        self._seeking = False
        self.time.bind("<ButtonPress-1>", lambda _e: setattr(self, "_seeking", True))
        self.time.bind("<ButtonRelease-1>", lambda _e: setattr(self, "_seeking", False))
        self.refresh()

    def _seek(self, value):
        if self._updating:
            return
        cp = self.player.box.controlPanel
        cp.currentTime = float(value) / 10000.0 * cp.duration

    def refresh(self, *_):
        if not self.winfo_exists():
            return
        cp = self.player.box.controlPanel
        self._updating = True
        self.play.configure(text="❚❚" if cp.isPlaying() else "▶")
        d = cp.duration
        if not self._seeking:
            self.time.set(int(cp.currentTime / d * 10000) if d > 0 else 0)
        self.label.configure(text=f"{format_time(cp.currentTime)} / {format_time(d)}")
        self.repeat.set(cp.repeat)
        self.volume.set(int(cp.volume))
        self.mute.configure(text="🔇" if cp.muted else "🔊")
        if cp.hasAudio():
            self.mute.pack(side="left")
            self.volume.pack(side="left")
        else:
            self.mute.pack_forget()
            self.volume.pack_forget()
        self._updating = False


class Player:
    def __init__(self, root):
        self.root = root
        root.title("LoupeMediaBox Media Player")
        root.geometry("1100x680")
        panes = ttk.PanedWindow(root, orient="horizontal")
        panes.pack(fill="both", expand=True)
        self.view = LoupeMediaBoxWidget(panes, width=800, height=600)
        panes.add(self.view, weight=4)
        side = ttk.Frame(panes, padding=4)
        panes.add(side, weight=1)
        self.status = tk.StringVar()
        ttk.Label(root, textvariable=self.status, anchor="w", padding=(6, 2)).pack(fill="x")
        box = self.box
        box.zoom.autoFit = True
        box.controlPanel.hoverPreview = True
        box.doubleClickAction = lmb.DoubleClickAction.Fullscreen
        box.fullscreenHideCursor = True
        self.effects = {}
        self.files = []
        self.current = -1
        self.loop_list = tk.BooleanVar(value=False)
        self.panels = []  # the own panels made so far (the normal one and the fullscreen copy)
        box.onMediaEnd.connect(lambda: root.after_idle(lambda: self.playlist_step(+1, at_end=True)))
        box.onMediaLoaded.connect(lambda _l: self.update_status())
        box.onMediaError.connect(lambda _l, m: self.status.set(m))
        for signal in (box.onTimeUpdate, box.onPlay, box.onPause, box.onMediaLoaded):
            signal.connect(lambda *_: self.refresh_panels())
        box.onTimeUpdate.connect(lambda _t: self.update_status())
        self.build_playlist(side)
        self.build_layers(side)
        self.build_menus()

    @property
    def box(self):
        return self.view.box

    # ---- playlist --------------------------------------------------------------------
    def build_playlist(self, side):
        ttk.Label(side, text="Playlist").pack(anchor="w")
        self.list = tk.Listbox(side, activestyle="dotbox", exportselection=False)
        self.list.pack(fill="both", expand=True)
        self.list.bind("<Double-Button-1>", lambda _e: self.play_item(self.list.curselection()[0]) if self.list.curselection() else None)
        row = ttk.Frame(side)
        row.pack(fill="x", pady=2)
        ttk.Button(row, text="Add…", command=lambda: self.add_files(filedialog.askopenfilenames(filetypes=MEDIA_TYPES), False)).pack(side="left")
        ttk.Button(row, text="Remove", command=self.remove_selected).pack(side="left")
        ttk.Button(row, text="Clear", command=self.clear_playlist).pack(side="left")
        ttk.Checkbutton(side, text="Loop the playlist", variable=self.loop_list).pack(anchor="w")

    def add_files(self, files, play_first):
        first = len(self.files)
        for f in files:
            self.files.append(f)
            self.list.insert("end", os.path.basename(f))
        if play_first and len(self.files) > first:
            self.play_item(first)

    def play_item(self, row):
        if not 0 <= row < len(self.files):
            return False
        self.current = row
        self.list.selection_clear(0, "end")
        self.list.selection_set(row)
        for i in range(len(self.files)):
            self.list.itemconfigure(i, foreground="#0050c0" if i == row else "")
        box = self.box
        box.layers.clear()
        box.controlPanel.clearTimeRanges()
        layer = box.layers.add()
        path = self.files[row]
        layer.name = os.path.basename(path)
        loaded = layer.load(path)
        self.refresh_layers()
        if not loaded:
            return False  # (the box shows the error)
        for attr, value in self.effects.items():
            setattr(layer.adjustments, attr, value)
        box.zoom.zoomFit()
        box.controlPanel.play()
        self.root.title(f"{os.path.basename(path)} - LoupeMediaBox Media Player")
        self.update_status()
        return True

    def playlist_step(self, step, at_end=False):
        if at_end and self.box.controlPanel.repeat:
            return
        if not self.files:
            return
        nxt = self.current + step
        if nxt >= len(self.files):
            if at_end and not self.loop_list.get():
                return
            nxt = 0
        if nxt < 0:
            nxt = len(self.files) - 1
        self.play_item(nxt)

    def remove_selected(self):
        sel = self.list.curselection()
        if not sel:
            return
        r = sel[0]
        self.list.delete(r)
        del self.files[r]
        if r == self.current:
            self.current = -1
            self.box.layers.clear()
            self.refresh_layers()
        elif r < self.current:
            self.current -= 1

    def clear_playlist(self):
        self.list.delete(0, "end")
        self.files = []
        self.current = -1
        self.box.layers.clear()
        self.refresh_layers()

    # ---- layers: more files at once, each with a start delay -------------------------
    # (the timeline is as long as the latest end: delay + duration of each layer)
    def build_layers(self, side):
        ttk.Label(side, text="Layers (top first)").pack(anchor="w", pady=(8, 0))
        self.layer_list = tk.Listbox(side, height=5, exportselection=False)
        self.layer_list.pack(fill="x")
        self.layer_list.bind("<<ListboxSelect>>", lambda _e: self.show_layer())
        form = ttk.Frame(side)
        form.pack(fill="x", pady=2)
        self.delay_var = tk.DoubleVar(value=0.0)
        self.opacity_var = tk.IntVar(value=100)
        self.visible_var = tk.BooleanVar(value=True)
        ttk.Label(form, text="Starts after (s)").grid(row=0, column=0, sticky="w")
        self.delay_edit = ttk.Spinbox(form, from_=0.0, to=36000.0, increment=0.1, width=8, textvariable=self.delay_var,
                                      command=self.delay_changed)
        self.delay_edit.grid(row=0, column=1, sticky="w")
        self.delay_edit.bind("<Return>", lambda _e: self.delay_changed())
        self.delay_edit.bind("<FocusOut>", lambda _e: self.delay_changed())
        ttk.Label(form, text="Opacity (%)").grid(row=1, column=0, sticky="w")
        self.opacity_edit = ttk.Spinbox(form, from_=0, to=100, increment=5, width=8, textvariable=self.opacity_var,
                                        command=self.opacity_changed)
        self.opacity_edit.grid(row=1, column=1, sticky="w")
        self.opacity_edit.bind("<Return>", lambda _e: self.opacity_changed())
        self.visible_check = ttk.Checkbutton(form, text="Visible", variable=self.visible_var,
                                             command=lambda: self.set_layer("visible", self.visible_var.get(), True))
        self.visible_check.grid(row=2, column=1, sticky="w")
        row = ttk.Frame(side)
        row.pack(fill="x", pady=2)
        ttk.Button(row, text="Add as layer…", command=lambda: self.add_layers(filedialog.askopenfilenames(filetypes=MEDIA_TYPES))).pack(side="left")
        self.remove_layer_button = ttk.Button(row, text="Remove", command=self.remove_selected_layer)
        self.remove_layer_button.pack(side="left")
        self.show_layer()

    def add_layers(self, files):
        for f in files:
            layer = self.box.layers.add()
            layer.name = os.path.basename(f)
            if layer.load(f):
                for attr, value in self.effects.items():
                    setattr(layer.adjustments, attr, value)
        self.refresh_layers()
        self.select_layer(0)  # (the new top one)
        self.update_status()

    def selected_row(self):
        sel = self.layer_list.curselection()
        return sel[0] if sel else -1

    def select_layer(self, row):
        self.layer_list.selection_clear(0, "end")
        if 0 <= row < self.layer_list.size():
            self.layer_list.selection_set(row)
        self.show_layer()

    def selected_layer(self):
        # the layer list shows the top layer first
        row, n = self.selected_row(), self.box.layers.count()
        return self.box.layers[n - 1 - row] if 0 <= row < n else None

    def refresh_layers(self):
        row = self.selected_row()
        self.layer_list.delete(0, "end")
        layers = self.box.layers
        for i in reversed(range(layers.count())):
            layer = layers[i]
            text = layer.name
            if layer.delay > 0:
                text += f"  (+{layer.delay:.1f} s)"
            if not layer.visible:
                text += "  [hidden]"
            self.layer_list.insert("end", text)
        self.select_layer(min(row, self.layer_list.size() - 1))

    def show_layer(self):
        # the selected layer's settings into the editors
        layer = self.selected_layer()
        state = "!disabled" if layer is not None else "disabled"
        for w in (self.delay_edit, self.opacity_edit, self.visible_check, self.remove_layer_button):
            w.state([state])
        if layer is not None:
            self.delay_var.set(round(layer.delay, 2))
            self.opacity_var.set(round(layer.opacity * 100))
            self.visible_var.set(layer.visible)

    def set_layer(self, attr, value, refresh=False):
        layer = self.selected_layer()
        if layer is not None:
            setattr(layer, attr, value)
            if refresh:
                self.refresh_layers()
                self.update_status()

    def delay_changed(self):
        try:
            d = max(0.0, float(self.delay_var.get()))
        except (tk.TclError, ValueError):
            return
        layer = self.selected_layer()
        if layer is not None and abs(layer.delay - d) > 1e-9:
            self.set_layer("delay", d, True)

    def opacity_changed(self):
        try:
            o = min(100, max(0, int(self.opacity_var.get())))
        except (tk.TclError, ValueError):
            return
        self.set_layer("opacity", o / 100.0)

    def remove_selected_layer(self):
        if self.selected_layer() is not None:
            self.box.layers.remove(self.box.layers.count() - 1 - self.selected_row())
            self.refresh_layers()
            self.update_status()

    # ---- panels and effects ----------------------------------------------------------
    def set_own_panel(self, own):
        def factory(master):
            p = OwnPanel(master, self)
            self.panels.append(p)
            return p
        self.panels = []
        self.view.setCustomControlPanel(factory if own else None)

    def refresh_panels(self):
        self.panels = [p for p in self.panels if p.winfo_exists()]
        for p in self.panels:
            p.refresh()

    def set_effect(self, attr, value):
        self.effects[attr] = value
        for i in range(self.box.layers.count()):
            setattr(self.box.layers[i].adjustments, attr, value)

    def show_effects(self):
        win = tk.Toplevel(self.root)
        win.title("Effects")
        scales = []
        for row, (label, attr, lo, hi) in enumerate(EFFECTS):
            ttk.Label(win, text=label).grid(row=row, column=0, sticky="w", padx=6)
            var = tk.DoubleVar(value=self.effects.get(attr, DEFAULTS.get(attr, 0.0)))
            s = tk.Scale(win, from_=lo, to=hi, resolution=(hi - lo) / 200.0, orient="horizontal", length=260, variable=var,
                         command=lambda v, attr=attr: self.set_effect(attr, float(v)))
            s.grid(row=row, column=1, padx=6)
            scales.append((var, attr))

        def reset():
            for var, attr in scales:
                var.set(DEFAULTS.get(attr, 0.0))
                self.set_effect(attr, DEFAULTS.get(attr, 0.0))
        ttk.Button(win, text="Reset", command=reset).grid(row=len(EFFECTS), column=0, columnspan=2, pady=6)

    # ---- menus -----------------------------------------------------------------------
    def build_menus(self):
        box = self.box
        cp = box.controlPanel
        bar = tk.Menu(self.root)
        self.root.configure(menu=bar)
        media = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="Media", menu=media)
        media.add_command(label="Open…", accelerator="Ctrl+O", command=self.open_files)
        media.add_command(label="Add to playlist…", command=lambda: self.add_files(filedialog.askopenfilenames(filetypes=MEDIA_TYPES), False))
        media.add_command(label="Add as layer…", accelerator="Ctrl+L", command=lambda: self.add_layers(filedialog.askopenfilenames(filetypes=MEDIA_TYPES)))
        self.root.bind_all("<Control-l>", lambda _e: self.add_layers(filedialog.askopenfilenames(filetypes=MEDIA_TYPES)))
        media.add_command(label="Save frame as…", command=self.save_frame)
        media.add_separator()
        media.add_command(label="Quit", command=self.root.destroy)
        self.root.bind_all("<Control-o>", lambda _e: self.open_files())

        play = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="Playback", menu=play)
        play.add_command(label="Play / pause", command=cp.togglePlay)
        play.add_command(label="Stop", command=cp.stop)
        play.add_command(label="Next frame", command=cp.nextFrame)
        play.add_command(label="Previous frame", command=cp.prevFrame)
        play.add_separator()
        play.add_command(label="Next in playlist", command=lambda: self.playlist_step(+1))
        play.add_command(label="Previous in playlist", command=lambda: self.playlist_step(-1))
        speed = tk.Menu(play, tearoff=False)
        play.add_cascade(label="Speed", menu=speed)
        self.speed_var = tk.DoubleVar(value=1.0)
        for s in (0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 5.0):
            speed.add_radiobutton(label=f"{s:g}x", value=s, variable=self.speed_var, command=lambda: setattr(cp, "speed", self.speed_var.get()))
        self.repeat_var = tk.BooleanVar(value=False)
        play.add_checkbutton(label="Repeat", variable=self.repeat_var, command=lambda: setattr(cp, "repeat", self.repeat_var.get()))
        self.autoplay_var = tk.BooleanVar(value=True)
        play.add_checkbutton(label="Start playing when loaded", variable=self.autoplay_var,
                             command=lambda: setattr(cp, "autoPlay", self.autoplay_var.get()))

        ranges = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="Time ranges", menu=ranges)
        ranges.add_command(label="Mark start (I)", command=cp.markTimeRangeStart)
        ranges.add_command(label="Mark end (O)", command=cp.markTimeRangeEnd)
        ranges.add_command(label="Select next (PgDown)", command=cp.selectNextTimeRange)
        ranges.add_command(label="Select previous (PgUp)", command=cp.selectPrevTimeRange)
        ranges.add_command(label="Delete selected (Del)", command=cp.removeSelectedTimeRange)
        ranges.add_command(label="Clear all", command=cp.clearTimeRanges)
        ranges.add_separator()
        self.solo_var = tk.BooleanVar(value=False)
        ranges.add_checkbutton(label="Play the selected range only", variable=self.solo_var,
                               command=lambda: setattr(cp, "playSelectedTimeRangeOnly", self.solo_var.get()))
        self.ranges_var = tk.BooleanVar(value=True)
        ranges.add_checkbutton(label="Time ranges enabled", variable=self.ranges_var,
                               command=lambda: setattr(cp, "timeRangesEnabled", self.ranges_var.get()))

        audio = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="Audio", menu=audio)
        self.mute_var = tk.BooleanVar(value=False)
        audio.add_checkbutton(label="Mute", variable=self.mute_var, command=lambda: setattr(cp, "muted", self.mute_var.get()))
        audio.add_command(label="Volume up", command=lambda: setattr(cp, "volume", min(100.0, cp.volume + 10)))
        audio.add_command(label="Volume down", command=lambda: setattr(cp, "volume", max(0.0, cp.volume - 10)))

        video = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="Video", menu=video)
        self.still_var = tk.BooleanVar(value=True)
        video.add_checkbutton(label="Enhanced still frame (paused)", variable=self.still_var,
                              command=lambda: setattr(cp, "stillEnhancement", self.still_var.get()))
        video.add_command(label="Effects…", command=self.show_effects)
        video.add_command(label="Rotate 90°", command=self.rotate)
        self.hw_var = tk.IntVar(value=int(lmb.HardwareDecoding.Off))
        hw = tk.Menu(video, tearoff=False)
        video.add_cascade(label="Hardware decoding", menu=hw)
        for label, mode in (("Off (CPU)", lmb.HardwareDecoding.Off), ("Automatic (GPU if available)", lmb.HardwareDecoding.Auto)):
            hw.add_radiobutton(label=label, value=int(mode), variable=self.hw_var,
                               command=lambda: setattr(box, "hardwareDecoding", lmb.HardwareDecoding(self.hw_var.get())))

        view = tk.Menu(bar, tearoff=False)
        bar.add_cascade(label="View", menu=view)
        view.add_command(label="Fullscreen", accelerator="F11", command=lambda: setattr(box, "fullscreen", not box.fullscreen))
        self.root.bind_all("<F11>", lambda _e: setattr(box, "fullscreen", not box.fullscreen))
        view.add_command(label="Fit", command=box.zoom.zoomFit)
        view.add_command(label="Original size", command=box.zoom.zoomOriginal)
        view.add_separator()
        self.panel_var = tk.IntVar(value=0)
        view.add_radiobutton(label="Built-in control panel", value=0, variable=self.panel_var, command=lambda: self.set_own_panel(False))
        view.add_radiobutton(label="Own control panel (Tk widgets)", value=1, variable=self.panel_var, command=lambda: self.set_own_panel(True))
        self.preview_var = tk.BooleanVar(value=True)
        view.add_checkbutton(label="Timeline preview on hover", variable=self.preview_var,
                             command=lambda: setattr(cp, "hoverPreview", self.preview_var.get()))
        self.minimap_var = tk.BooleanVar(value=False)
        view.add_checkbutton(label="Minimap", variable=self.minimap_var, command=lambda: setattr(box.minimap, "visible", self.minimap_var.get()))

    def open_files(self):
        files = filedialog.askopenfilenames(filetypes=MEDIA_TYPES)
        if files:
            self.clear_playlist()
            self.add_files(files, True)

    def save_frame(self):
        path = filedialog.asksaveasfilename(defaultextension=".png", initialfile="frame.png")
        if path and not self.box.save(path):
            self.status.set("Saving failed")

    def rotate(self):
        for i in range(self.box.layers.count()):
            layer = self.box.layers[i]
            layer.rotation = lmb.Rotation((int(layer.rotation) + 1) % 4)

    def update_status(self):
        box = self.box
        if box.layers.count() == 0:
            self.status.set("")
            return
        layer = box.layers[0]
        w, h = layer.size()
        cp = box.controlPanel
        text = f"{w} x {h}   {format_time(cp.currentTime)} / {format_time(cp.duration)}   {cp.speed:g}x"
        if layer.isHardwareDecoded():
            text += "   GPU"
        if layer.isStillEnhanced():
            text += "   enhanced still"
        if box.layers.count() > 1:
            text += f"   {box.layers.count()} layers"
        self.status.set(text)


def self_test(player, path):
    """Check for CTest: plays the file, uses the panels, ranges, speed and effects."""
    failures = []

    def check(ok, what):
        if not ok:
            print("FAILED:", what)
            failures.append(what)

    def wait(ms):
        end = time.monotonic() + ms / 1000.0
        while time.monotonic() < end:
            player.root.update()
            time.sleep(0.005)

    box = player.box
    cp = box.controlPanel
    player.add_files([path, path], True)
    check(box.layers.count() == 1 and box.layers[0].isMedia(), "the file loads as media")
    wait(300)
    check(cp.duration > 0, "duration known")
    cp.pause()
    cp.currentTime = 0.4
    wait(100)
    cp.markTimeRangeStart()
    cp.currentTime = 0.8
    wait(100)
    cp.markTimeRangeEnd()
    check(cp.selectedTimeRange == 0, "a time range was made and selected")
    cp.speed = 2.0
    player.set_own_panel(True)
    wait(100)
    check(len(player.panels) == 1, "the own panel was made")
    player.set_own_panel(False)
    player.set_effect("brightness", 0.1)
    player.set_effect("shadows", 0.3)
    check(abs(box.layers[0].adjustments.brightness - 0.1) < 1e-9, "effects reach the layer")
    cp.clearTimeRanges()  # (else the end of the range ends the file: the playlist moves on by itself)
    cp.currentTime = 0.0
    cp.play()
    wait(300)
    before = player.current
    player.playlist_step(+1)
    check(box.layers.count() == 1 and player.current == (before + 1) % 2, "the next playlist entry plays")
    check(abs(box.layers[0].adjustments.shadows - 0.3) < 1e-9, "effects stay for the next entry")
    # a second file as a layer that starts 0.5 s later: the timeline gets longer by that
    cp.pause()
    alone = cp.duration
    player.add_layers([path])
    check(box.layers.count() == 2 and player.layer_list.size() == 2 and player.selected_row() == 0, "added as the top layer")
    player.delay_var.set(0.5)
    player.delay_changed()
    check(abs(box.layers[1].delay - 0.5) < 1e-9, "the delay reaches the layer")
    check(abs(cp.duration - (alone + 0.5)) < 0.05, "the timeline ends at the latest layer end")
    check("+0.5 s" in player.layer_list.get(0), "the list shows the delay")
    player.opacity_var.set(50)
    player.opacity_changed()
    check(abs(box.layers[1].opacity - 0.5) < 1e-9, "the opacity reaches the layer")
    cp.currentTime = 0.2
    wait(100)
    player.remove_selected_layer()
    check(box.layers.count() == 1 and abs(cp.duration - alone) < 0.05, "removed again")
    print(f"media player self test: {len(failures)} failure(s)" if failures else "media player self test: OK")
    return 1 if failures else 0


def main():
    try:
        root = tk.Tk()
    except tk.TclError as e:
        print("no display:", e)
        return 77  # (CTest: skipped)
    player = Player(root)
    args = sys.argv[1:]
    if len(args) == 2 and args[0] == "--selftest":
        root.withdraw()
        rc = self_test(player, args[1])
        root.destroy()
        return rc
    player.add_files(args, True)
    root.mainloop()
    return 0


if __name__ == "__main__":
    sys.exit(main())
