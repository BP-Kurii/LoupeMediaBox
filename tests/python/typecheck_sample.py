"""Typical use of loupemediabox; CTest runs mypy on it (it must pass, with the stubs)."""
import loupemediabox as lmb

box = lmb.LoupeMediaBox()
box.zoom.factor = 2.0
box.zoom.panLimit = lmb.PanLimit.Center
box.zoom.downscaleFilter = lmb.DownscaleFilter.Lanczos
layer = box.layers.add()
layer.colorManaged = False
box.document.colorProfile = lmb.ColorProfile.displayP3()
box.onZoomChange.connect(lambda f: print(f))
x: float = box.zoom.factor
ok: bool = layer.loadFromMemory(b"")
profile = box.displayProfile  # Optional[ColorProfile]
