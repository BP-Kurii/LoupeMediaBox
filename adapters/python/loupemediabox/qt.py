"""PySide6 widget for the LoupeMediaBox core (Python counterpart of the C++
Qt6 adapter):

    from loupemediabox.qt import LoupeMediaBoxWidget
    w = LoupeMediaBoxWidget()
    w.layers.add().load("image.png")
    w.zoom.wheelModifiers = Modifiers.Ctrl
    w.onZoomChange.connect(lambda f: print(f))

The core works in device pixels (HiDPI: 100 % = one image pixel per physical
pixel); the Qt signals report logical widget coordinates.
"""
import ctypes
import enum
import os
import sys
import weakref

from PySide6.QtCore import Property, QCoreApplication, QEvent, QObject, QPointF, QRectF, Qt, QTimer, Signal as QtSignal
from PySide6.QtGui import QColor, QContextMenuEvent, QCursor, QGuiApplication, QImage, QPainter, QPen, QPixmap
from PySide6.QtWidgets import QApplication, QMainWindow, QMenuBar, QWidget

from .core import Color, CursorShape, DockRole, DockSide, FocusReason, Key, LoupeMediaBox, Modifiers, MouseButton

_BUTTONS = {
    Qt.LeftButton: MouseButton.Left,
    Qt.RightButton: MouseButton.Right,
    Qt.MiddleButton: MouseButton.Middle,
    Qt.BackButton: MouseButton.X1,
    Qt.ForwardButton: MouseButton.X2,
}

_zoom_cursor = None


def _zoomCursor() -> QCursor:
    """Qt has no magnifier cursor; draw one (same as the C++ adapter)."""
    global _zoom_cursor
    if _zoom_cursor is None:
        pm = QPixmap(32, 32)
        pm.fill(Qt.transparent)
        p = QPainter(pm)
        p.setRenderHint(QPainter.Antialiasing)
        for color, width in ((QColor(Qt.white), 4.0), (QColor(Qt.black), 2.0)):
            p.setPen(QPen(color, width, Qt.SolidLine, Qt.RoundCap))
            p.drawEllipse(3, 3, 17, 17)
            p.drawLine(QPointF(18, 18), QPointF(28, 28))
        p.setPen(QPen(Qt.black, 2))
        p.drawLine(QPointF(8, 11.5), QPointF(15, 11.5))
        p.drawLine(QPointF(11.5, 8), QPointF(11.5, 15))
        p.end()
        _zoom_cursor = QCursor(pm, 11, 11)
    return _zoom_cursor


def _qcursor(shape: CursorShape):
    if shape == CursorShape.OpenHand:
        return QCursor(Qt.OpenHandCursor)
    if shape == CursorShape.ClosedHand:
        return QCursor(Qt.ClosedHandCursor)
    if shape == CursorShape.ZoomIn:
        return _zoomCursor()
    if shape == CursorShape.Crosshair:
        return QCursor(Qt.CrossCursor)
    if shape == CursorShape.Hidden:
        return QCursor(Qt.BlankCursor)
    return QCursor(Qt.ArrowCursor)


def _ContentProperty(attr: str, doc: str):
    """A Qt property of the designer content (layerDefinitions, ...): kept by the widget,
    built when the event loop runs (see LoupeMediaBoxWidget.applyContent)."""
    def get(w) -> str:
        return getattr(w, attr)

    def put(w, v) -> None:
        setattr(w, attr, str(v or ""))
        w._scheduleContent()
    return Property(str, get, put, doc=doc)


def _QtProperty(path: str, kind, doc: str = ""):
    """A Qt property forwarding to box.<path> (Qt Designer's property editor, .ui files,
    QUiLoader); the same ones as the C++ widget's Q_PROPERTYs. Enums are ints here."""
    part, _, name = path.rpartition(".")

    def target(w):
        return getattr(w.box, part) if part else w.box

    if kind is QColor:
        def getColor(w) -> QColor:
            c = getattr(target(w), name)
            return QColor(c.r, c.g, c.b, c.a)

        def setColor(w, v) -> None:  # a QColor, or a Color / (r, g, b[, a]) like box.backgroundColor
            setattr(target(w), name, Color(v.red(), v.green(), v.blue(), v.alpha()) if isinstance(v, QColor) else Color(*v))
        return Property(QColor, getColor, setColor, doc=doc)

    def get(w):
        return kind(getattr(target(w), name))

    def put(w, v) -> None:
        old = getattr(target(w), name)
        setattr(target(w), name, type(old)(v) if isinstance(old, enum.Enum) else v)
    return Property(kind, get, put, doc=doc)


_QT_KEYS = {
    int(Qt.Key_Space): Key.Space, int(Qt.Key_Plus): Key.Plus, int(Qt.Key_Comma): Key.Comma, int(Qt.Key_Minus): Key.Minus,
    int(Qt.Key_Period): Key.Period, int(Qt.Key_Escape): Key.Escape, int(Qt.Key_Alt): Key.Alt, int(Qt.Key_Tab): Key.Tab, int(Qt.Key_Backtab): Key.Tab,
    int(Qt.Key_Backspace): Key.Backspace, int(Qt.Key_Return): Key.Enter, int(Qt.Key_Enter): Key.Enter,
    int(Qt.Key_Insert): Key.Insert, int(Qt.Key_Delete): Key.Delete, int(Qt.Key_Pause): Key.Pause, int(Qt.Key_Home): Key.Home,
    int(Qt.Key_End): Key.End, int(Qt.Key_Left): Key.Left, int(Qt.Key_Up): Key.Up, int(Qt.Key_Right): Key.Right,
    int(Qt.Key_Down): Key.Down, int(Qt.Key_PageUp): Key.PageUp, int(Qt.Key_PageDown): Key.PageDown,
    int(Qt.Key_MediaPlay): Key.MediaPlayPause, int(Qt.Key_MediaPause): Key.MediaPlayPause,
    int(Qt.Key_MediaTogglePlayPause): Key.MediaPlayPause, int(Qt.Key_MediaStop): Key.MediaStop,
    int(Qt.Key_MediaNext): Key.MediaNext, int(Qt.Key_MediaPrevious): Key.MediaPrevious, int(Qt.Key_VolumeUp): Key.VolumeUp,
    int(Qt.Key_VolumeDown): Key.VolumeDown, int(Qt.Key_VolumeMute): Key.VolumeMute,
}


class _AppEventFilter(QObject):
    """The widget's application-wide event filter: a child of the widget (Qt drops the filter
    with it) that holds the widget weakly, so the application never calls into a widget whose
    Python object is already gone (older PySide6 versions crashed there)."""

    def __init__(self, widget):
        super().__init__(widget)
        self._widget = weakref.ref(widget)

    def eventFilter(self, watched, e):
        widget = self._widget()
        return widget.eventFilter(watched, e) if widget is not None else False


class LoupeMediaBoxWidget(QWidget):
    onZoomChange = QtSignal(float)
    onPan = QtSignal(float, float)
    onMouseMove = QtSignal(QPointF, QPointF, bool)   # widget pos (logical), image pos, inside image
    onLayerAdd = QtSignal(int)
    onLayerRemove = QtSignal(int)                    # right before the layer is removed
    onLayerReorder = QtSignal(int)
    onLayerVisibilityChange = QtSignal(int, bool)
    onLayerStyleChange = QtSignal(int)
    onLayerAdjustmentChange = QtSignal(int)
    onLayerRotationChange = QtSignal(int)
    onLayerTransformChange = QtSignal(int)
    onMediaLoaded = QtSignal(int)
    onMediaError = QtSignal(int, str)
    # Cancelable (direct connections only): the last argument is a
    # loupemediabox.Cancelable, call .cancel() to stop the action.
    onBeforeZoomChange = QtSignal(float, object)
    onBeforePan = QtSignal(float, float, object)
    onBeforeLayerRemove = QtSignal(int, object)
    onBeforeLayerReorder = QtSignal(int, int, object)
    onBeforeLayerVisibilityChange = QtSignal(int, bool, object)
    onBeforeMediaLoad = QtSignal(int, str, object)
    # playback (box.controlPanel), times in seconds
    onPlay = QtSignal()
    onPause = QtSignal()
    onTimeSkip = QtSignal(float, float)
    onFrameSkip = QtSignal(int)
    onTimeUpdate = QtSignal(float)
    onMediaEnd = QtSignal()
    onRepeat = QtSignal()
    onDurationChange = QtSignal(float)
    onVolumeChange = QtSignal(float)
    onMuteChange = QtSignal(bool)
    onSpeedChange = QtSignal(float)
    onRepeatChange = QtSignal(bool)
    onTimeRangeEnter = QtSignal(int)
    onTimeRangeLeave = QtSignal(int)
    onTimeRangesChange = QtSignal()
    onTimeRangeSelect = QtSignal(int)
    onBeforePlay = QtSignal(object)
    onBeforePause = QtSignal(object)
    onBeforeTimeSkip = QtSignal(float, float, object)
    onBeforeFrameSkip = QtSignal(int, object)
    onFullscreenChange = QtSignal(bool)                # box.fullscreen, the panel's button; Escape leaves it
    onFullscreenMenuRequest = QtSignal()               # Alt tapped in fullscreen (the host's menus show by themselves)
    onBeforeFullscreenChange = QtSignal(bool, object)
    onFullscreenScreenChange = QtSignal(int)           # box.fullscreenScreen changed
    onControlPanelVisibilityChange = QtSignal(bool)    # the built-in panel appeared / disappeared
    # markers (box.markers), positions in image coordinates
    onMinimapVisibilityChange = QtSignal(bool)
    onStillEnhanced = QtSignal(int)                    # layer index: its paused frame is the enhanced still
    onBeforeStillEnhance = QtSignal(object, object)    # StillEnhanceEvent, cancel (direct connections only)
    onStillEnhance = QtSignal(object)                  # StillEnhanceEvent: the frame and the built-in result
    onStillEnhancingChange = QtSignal(bool)            # enhanced stills are being made / done
    onDocumentSizeChange = QtSignal(int, int)          # box.document's width, height (0, 0: none)
    onHotkey = QtSignal(object)                        # HotkeyAction
    onBeforeHotkey = QtSignal(object, object)          # HotkeyAction, cancel
    onMarkerAdd = QtSignal(int)
    onMarkerRemove = QtSignal(int)                     # right before the marker is removed
    onMarkerMove = QtSignal(int)
    onBeforeMarkerAdd = QtSignal(float, float, object)
    onBeforeMarkerRemove = QtSignal(int, object)
    onBeforeMarkerMove = QtSignal(int, float, float, object)
    # editing hooks (box.editing): an EditEvent with widgetX/Y in logical pixels
    onEditPress = QtSignal(object)
    onEditMove = QtSignal(object)
    onEditRelease = QtSignal(object)
    onEditHover = QtSignal(object)
    onEditLeave = QtSignal()
    onDoubleClick = QtSignal(object)
    onEditKey = QtSignal(object, object, bool)   # (key, modifiers, autoRepeat): editing.textInput
    onEditText = QtSignal(str)                   # editing.textInput: typed characters (input method included)
    onLayerPixelsChange = QtSignal(int, object)        # layer index, (x, y, w, h) of the changed image pixels
    # dock areas (the widget places their content itself)
    onDockVisibilityChange = QtSignal(object, bool)    # DockSide, shown
    onBeforeDockShow = QtSignal(object, object)        # DockSide, cancel

    # Qt properties for Qt Designer (see loupemediabox.designer); the core API is self.box.
    # As in the C++ widget the color is a QColor here (box.backgroundColor gives a Color).
    # The Qt properties (Qt Designer's property editor, .ui files, QUiLoader), generated from one
    # table with the other adapters' designer properties (tools/designer/generate_designer_properties.py).
    # BEGIN GENERATED DESIGNER PROPERTIES
    backgroundColor = _QtProperty("backgroundColor", QColor, "The color around the picture.")
    transparencyBackground = _QtProperty("transparencyBackground", int, "What shows behind transparent pixels: a checkerboard or a solid color.")  # TransparencyBackground
    transparencyColor = _QtProperty("transparencyColor", QColor, "The color behind transparent pixels (with TransparencyBackground SolidColor).")
    checkerColor1 = _QtProperty("checkerColor1", QColor, "The first color of the checkerboard.")
    checkerColor2 = _QtProperty("checkerColor2", QColor, "The second color of the checkerboard.")
    checkerSize = _QtProperty("checkerSize", int, "The size of a checkerboard square in pixels.")
    showMessages = _QtProperty("showMessages", bool, "Shows messages (e.g. a file that could not be loaded) in the view.")
    fitOnLoad = _QtProperty("zoom.fitOnLoad", bool, "Fits the picture into the view when the first one is loaded.")
    autoFit = _QtProperty("zoom.autoFit", bool, "Keeps a fitted picture fitted when the control is resized.")
    zoomLocked = _QtProperty("zoom.zoomLocked", bool, "The user cannot zoom with the mouse (the API still can).")
    panLocked = _QtProperty("zoom.panLocked", bool, "The user cannot pan with the mouse (the API still can).")
    panAxis = _QtProperty("zoom.panAxis", int, "The directions the user can pan in.")  # PanAxis
    panLimit = _QtProperty("zoom.panLimit", int, "How far the picture can be moved out of the view.")  # PanLimit
    panLimitMargin = _QtProperty("zoom.panLimitMargin", float, "With PanLimit Visible: how many pixels of the picture stay in view.")
    interpolation = _QtProperty("zoom.interpolation", int, "How pixels are drawn when zoomed in: Auto (smooth), Nearest (pixel-exact) or Bilinear.")  # Interpolation
    downscaleFilter = _QtProperty("zoom.downscaleFilter", int, "The filter used below 100 %.")  # DownscaleFilter
    enhancedUpscaling = _QtProperty("zoom.enhancedUpscaling", bool, "Smoother edges when zoomed in (with Interpolation Auto).")
    minZoom = _QtProperty("zoom.minFactor", float, "The smallest zoom factor (1 = 100 %).")
    maxZoom = _QtProperty("zoom.maxFactor", float, "The largest zoom factor (1 = 100 %).")
    zoomStep = _QtProperty("zoom.step", float, "The factor of one mouse wheel step.")
    autoPlay = _QtProperty("controlPanel.autoPlay", bool, "Starts playing when a video or audio file is loaded.")
    repeat = _QtProperty("controlPanel.repeat", bool, "Starts again at the end.")
    muted = _QtProperty("controlPanel.muted", bool, "No sound.")
    volume = _QtProperty("controlPanel.volume", float, "The volume (0 to 100).")
    speed = _QtProperty("controlPanel.speed", float, "The playback speed (0.1 to 5); the pitch stays.")
    timeRangesEnabled = _QtProperty("controlPanel.timeRangesEnabled", bool, "Plays only the time ranges when there are some (false: the whole timeline).")
    stillEnhancement = _QtProperty("controlPanel.stillEnhancement", bool, "A sharper, less noisy picture of a paused video frame.")
    stillEnhancementRadius = _QtProperty("controlPanel.stillEnhancementRadius", int, "Neighbor frames on each side for the paused picture (1 to 8; 0: automatic).")
    hardwareDecoding = _QtProperty("hardwareDecoding", int, "Decodes video on the GPU (off: the CPU).")  # HardwareDecoding
    controlPanelEnabled = _QtProperty("controlPanel.enabled", bool, "Shows the built-in control panel for video and audio.")
    controlPanelAutoHide = _QtProperty("controlPanel.autoHide", bool, "The control panel fades out while the mouse rests.")
    controlPanelAutoHideDelay = _QtProperty("controlPanel.autoHideDelay", float, "Seconds without mouse movement before the control panel fades out.")
    controlPanelOpacity = _QtProperty("controlPanel.opacity", float, "The opacity of the control panel (0 to 1).")
    allowSeek = _QtProperty("controlPanel.allowSeek", bool, "The user can seek on the timeline.")
    allowFrameStep = _QtProperty("controlPanel.allowFrameStep", bool, "The frame back / forward buttons.")
    allowSpeedChange = _QtProperty("controlPanel.allowSpeedChange", bool, "The speed button.")
    allowVolumeChange = _QtProperty("controlPanel.allowVolumeChange", bool, "The mute button and the volume slider.")
    allowRepeatChange = _QtProperty("controlPanel.allowRepeatChange", bool, "The repeat button.")
    allowTimeRangeEdit = _QtProperty("controlPanel.allowTimeRangeEdit", bool, "The time range buttons and dragging the edges of a range.")
    hoverPreview = _QtProperty("controlPanel.hoverPreview", bool, "A picture of the frame under the mouse above the timeline.")
    hoverPreviewWidth = _QtProperty("controlPanel.hoverPreviewWidth", float, "The width of that picture (48 to 480).")
    hoverPreviewExact = _QtProperty("controlPanel.hoverPreviewExact", bool, "The exact frame under the mouse (slower) instead of the nearest keyframe.")
    markersEnabled = _QtProperty("markers.enabled", bool, "The user can set markers by clicking.")
    markerStyle = _QtProperty("markers.style", int, "How markers look.")  # MarkerStyle
    markersNumbered = _QtProperty("markers.numbered", bool, "Markers show their number.")
    markerColorMode = _QtProperty("markers.colorMode", int, "One color for all markers, or a color sequence.")  # MarkerColorMode
    markerColor = _QtProperty("markers.color", QColor, "The color of the markers.")
    markerSize = _QtProperty("markers.size", float, "The radius of a marker in pixels.")
    markerLineWidth = _QtProperty("markers.lineWidth", float, "The line width of a marker in pixels.")
    minimapVisible = _QtProperty("minimap.visible", bool, "Shows an overview of the picture with the visible part.")
    minimapCorner = _QtProperty("minimap.corner", int, "The corner of the minimap.")  # MinimapCorner
    minimapSize = _QtProperty("minimap.size", float, "The longest side of the minimap in pixels.")
    minimapOpacity = _QtProperty("minimap.opacity", float, "The opacity of the minimap (0 to 1).")
    minimapClickToJump = _QtProperty("minimap.clickToJump", bool, "A click in the minimap moves the view there.")
    minimapZoomSlider = _QtProperty("minimap.zoomSlider", bool, "A zoom slider below the minimap.")
    minimapAutoHide = _QtProperty("minimap.autoHide", bool, "Hides the minimap while the whole picture is in view.")
    editingEnabled = _QtProperty("editing.enabled", bool, "Mouse input goes to the Edit events (for painting tools) instead of panning.")
    editingButton = _QtProperty("editing.button", int, "The mouse button that edits.")  # MouseButton
    pixelGrid = _QtProperty("editing.pixelGrid", bool, "Shows the pixel grid when zoomed in far.")
    pixelGridMinZoom = _QtProperty("editing.pixelGridMinZoom", float, "The zoom factor from which the pixel grid shows.")
    brushCursor = _QtProperty("editing.brushCursor", bool, "Shows a brush outline at the mouse.")
    brushRadius = _QtProperty("editing.brushRadius", float, "The radius of the brush outline in picture pixels.")
    brushExactMinZoom = _QtProperty("editing.brushExactMinZoom", float, "The zoom factor from which the brush outline follows the pixel grid.")
    hidePointer = _QtProperty("editing.hidePointer", bool, "Hides the mouse pointer while the brush outline shows.")
    documentWidth = _QtProperty("document.width", int, "The document's width in pixels (0 with the height: the first picture sets the size).")
    documentHeight = _QtProperty("document.height", int, "The document's height in pixels (0 with the width: the first picture sets the size).")
    documentName = _QtProperty("document.name", str, "The document's name (saved in .lmb files).")
    documentChannels = _QtProperty("document.channels", int, "What the document holds: 1 gray, 3 RGB, 4 RGBA.")
    globalLightAngle = _QtProperty("document.globalLightAngle", float, "The angle of the global light of the layer styles (degrees).")
    globalLightAltitude = _QtProperty("document.globalLightAltitude", float, "The altitude of the global light of the layer styles (0 to 90 degrees).")
    syncZoom = _QtProperty("sync.zoom", bool, "Synced boxes share the zoom.")
    syncPan = _QtProperty("sync.pan", bool, "Synced boxes share the visible part.")
    syncMarkers = _QtProperty("sync.markers", bool, "Synced boxes share the markers.")
    syncMode = _QtProperty("sync.mode", int, "Relative: the same spot at the same relative size, whatever the picture sizes. Absolute: pixels and zoom as they are.")  # SyncMode
    allowFullscreen = _QtProperty("allowFullscreen", bool, "The user can switch to fullscreen (button, double click, key).")
    fullscreenHideCursor = _QtProperty("fullscreenHideCursor", bool, "Hides the mouse pointer in fullscreen while it rests.")
    fullscreenMenuOnAlt = _QtProperty("fullscreenMenuOnAlt", bool, "The Alt key shows the window's menu in fullscreen.")
    doubleClickAction = _QtProperty("doubleClickAction", int, "What a double click does.")  # DoubleClickAction
    hotkeysEnabled = _QtProperty("hotkeys.enabled", bool, "The keyboard shortcuts of the box (zoom, play, ...).")
    # END GENERATED DESIGNER PROPERTIES
    # What the box starts with (Qt Designer, .ui files); see applyContent.
    layerDefinitions = _ContentProperty("_layerDefinitions", "The layers the box starts with, as JSON: an array of layers or a whole description.")
    documentFile = _ContentProperty("_documentFile", "A .lmb file (or a description .json) loaded before the layer definitions.")
    layerBaseDirectory = _ContentProperty("_layerBaseDirectory", "The folder relative sources are in (relative to the default base directory).")
    syncWithName = _ContentProperty("_syncWith", "The objectName of another LoupeMediaBoxWidget in the window to sync with.")

    def __init__(self, parent=None):
        super().__init__(parent)
        self.box = LoupeMediaBox()
        # Shortcuts in the spec's style: widget.zoom.offsetX = 100
        self.zoom = self.box.zoom
        self.layers = self.box.layers
        self.controlPanel = self.box.controlPanel
        self.markers = self.box.markers
        self.sync = self.box.sync
        self.minimap = self.box.minimap
        self.hotkeys = self.box.hotkeys
        self.docks = self.box.docks
        self.document = self.box.document
        self._dockWidgets = [None, None, None, None]
        self._layerDefinitions = self._documentFile = self._layerBaseDirectory = self._syncWith = ""
        self._defaultBase = ""
        self._contentPending = self._contentApplied = self._syncedByProperty = False
        self.contentWarnings: "list[str]" = []  # what went wrong building the designer content
        self._focusDock = -1
        self._frame = None
        # playback: a timer calls box.tick() while the core needs it
        self._tickTimer = QTimer(self)
        self._tickTimer.setTimerType(Qt.PreciseTimer)
        self._tickTimer.setInterval(10)
        self._tickTimer.timeout.connect(self._tick)
        self._altGrDown = False

        self.setMouseTracking(True)
        self.setFocusPolicy(Qt.StrongFocus)
        if QCoreApplication.instance() is not None:  # hotkeys.windowWide (cheap when off)
            self._appFilter = _AppEventFilter(self)
            QCoreApplication.instance().installEventFilter(self._appFilter)
        self.setAttribute(Qt.WA_OpaquePaintEvent)

        b = self.box
        self._connections = [
            b.onUpdateRequest.connect(self.update),
            b.onCursorChange.connect(lambda s: self.setCursor(_qcursor(s))),
            b.onZoomChange.connect(self.onZoomChange.emit),
            b.onPan.connect(lambda x, y: self.onPan.emit(x / self._dpr(), y / self._dpr())),
            b.onMouseMove.connect(lambda p: self.onMouseMove.emit(
                QPointF(p.widgetX / self._dpr(), p.widgetY / self._dpr()), QPointF(p.imageX, p.imageY), p.insideImage)),
            b.onLayerAdd.connect(lambda l: self.onLayerAdd.emit(self._index(l))),
            b.onLayerRemove.connect(lambda l: self.onLayerRemove.emit(self._index(l))),
            b.onLayerReorder.connect(lambda l: self.onLayerReorder.emit(self._index(l))),
            b.onLayerVisibilityChange.connect(lambda l: self.onLayerVisibilityChange.emit(self._index(l), l.visible)),
            b.onLayerStyleChange.connect(lambda l: self.onLayerStyleChange.emit(self._index(l))),
            b.onLayerAdjustmentChange.connect(lambda l: self.onLayerAdjustmentChange.emit(self._index(l))),
            b.onLayerRotationChange.connect(lambda l: self.onLayerRotationChange.emit(self._index(l))),
            b.onLayerTransformChange.connect(lambda l: self.onLayerTransformChange.emit(self._index(l))),
            b.onMediaLoaded.connect(lambda l: self.onMediaLoaded.emit(self._index(l))),
            b.onMediaError.connect(lambda l, m: self.onMediaError.emit(self._index(l), m)),
            b.onBeforeZoomChange.connect(self.onBeforeZoomChange.emit),
            b.onBeforePan.connect(lambda x, y, c: self.onBeforePan.emit(x / self._dpr(), y / self._dpr(), c)),
            b.onBeforeLayerRemove.connect(lambda l, c: self.onBeforeLayerRemove.emit(self._index(l), c)),
            b.onBeforeLayerReorder.connect(lambda l, to, c: self.onBeforeLayerReorder.emit(self._index(l), to, c)),
            b.onBeforeLayerVisibilityChange.connect(
                lambda l, v, c: self.onBeforeLayerVisibilityChange.emit(self._index(l), v, c)),
            b.onBeforeMediaLoad.connect(lambda l, p, c: self.onBeforeMediaLoad.emit(self._index(l), p, c)),
            b.onTickRequest.connect(lambda: self._tickTimer.isActive() or self._tickTimer.start()),
            b.onPlay.connect(self.onPlay.emit),
            b.onPause.connect(self.onPause.emit),
            b.onTimeSkip.connect(self.onTimeSkip.emit),
            b.onFrameSkip.connect(self.onFrameSkip.emit),
            b.onTimeUpdate.connect(self.onTimeUpdate.emit),
            b.onMediaEnd.connect(self.onMediaEnd.emit),
            b.onRepeat.connect(self.onRepeat.emit),
            b.onDurationChange.connect(self.onDurationChange.emit),
            b.onVolumeChange.connect(self.onVolumeChange.emit),
            b.onMuteChange.connect(self.onMuteChange.emit),
            b.onSpeedChange.connect(self.onSpeedChange.emit),
            b.onRepeatChange.connect(self.onRepeatChange.emit),
            b.onTimeRangeEnter.connect(self.onTimeRangeEnter.emit),
            b.onTimeRangeLeave.connect(self.onTimeRangeLeave.emit),
            b.onTimeRangesChange.connect(self.onTimeRangesChange.emit),
            b.onTimeRangeSelect.connect(self.onTimeRangeSelect.emit),
            b.onBeforePlay.connect(self.onBeforePlay.emit),
            b.onBeforePause.connect(self.onBeforePause.emit),
            b.onBeforeTimeSkip.connect(self.onBeforeTimeSkip.emit),
            b.onBeforeFrameSkip.connect(self.onBeforeFrameSkip.emit),
            b.onBeforeFullscreenChange.connect(self.onBeforeFullscreenChange.emit),
            b.onFullscreenChange.connect(self._fullscreenChanged),
            b.onFullscreenMenuRequest.connect(self._fullscreenMenuRequested),
            b.onFullscreenScreenChange.connect(self._fullscreenScreenChanged),
            b.onDockGeometryChange.connect(self._placeDock),
            b.onControlPanelVisibilityChange.connect(self.onControlPanelVisibilityChange.emit),
            b.onMinimapVisibilityChange.connect(self.onMinimapVisibilityChange.emit),
            b.onStillEnhanced.connect(lambda layer: self.onStillEnhanced.emit(layer.index() if layer.index() is not None else -1)),
            b.onBeforeStillEnhance.connect(lambda e, c: self.onBeforeStillEnhance.emit(e, c)),
            b.onStillEnhance.connect(lambda e: self.onStillEnhance.emit(e)),
            b.onStillEnhancingChange.connect(self.onStillEnhancingChange.emit),
            b.onDocumentSizeChange.connect(self.onDocumentSizeChange.emit),
            b.onHotkey.connect(self.onHotkey.emit),
            b.onBeforeHotkey.connect(self.onBeforeHotkey.emit),
            b.onMarkerAdd.connect(self.onMarkerAdd.emit),
            b.onMarkerRemove.connect(self.onMarkerRemove.emit),
            b.onMarkerMove.connect(self.onMarkerMove.emit),
            b.onBeforeMarkerAdd.connect(self.onBeforeMarkerAdd.emit),
            b.onBeforeMarkerRemove.connect(self.onBeforeMarkerRemove.emit),
            b.onBeforeMarkerMove.connect(self.onBeforeMarkerMove.emit),
            b.onEditPress.connect(lambda e: self.onEditPress.emit(self._logicalEdit(e))),
            b.onEditMove.connect(lambda e: self.onEditMove.emit(self._logicalEdit(e))),
            b.onEditRelease.connect(lambda e: self.onEditRelease.emit(self._logicalEdit(e))),
            b.onEditHover.connect(lambda e: self.onEditHover.emit(self._logicalEdit(e))),
            b.onEditLeave.connect(self.onEditLeave.emit),
            b.onDoubleClick.connect(lambda e: self.onDoubleClick.emit(self._logicalEdit(e))),
            b.onEditKey.connect(lambda k, m, r: self.onEditKey.emit(k, m, r)),
            b.onEditText.connect(lambda t: self.onEditText.emit(t)),
            b.onLayerPixelsChange.connect(lambda l, r: self.onLayerPixelsChange.emit(self._index(l), r)),
            b.onDockVisibilityChange.connect(self.onDockVisibilityChange.emit),
            b.onBeforeDockShow.connect(self.onBeforeDockShow.emit),
        ]
        self._fs = None  # (wasWindow, flags, geometry) while fullscreen

    def _logicalEdit(self, e):
        r = self._dpr()
        return e._replace(widgetX=e.widgetX / r, widgetY=e.widgetY / r)

    # ---- dock areas (lmb/docks.h) ----
    def setDockWidget(self, side, widget):
        """Puts a tool window at an edge (AutoReveal by default: shown while the cursor
        touches that edge). Its size comes from its sizeHint; None removes it."""
        i = int(side)
        old = self._dockWidgets[i]
        if old is widget:
            return
        if old is not None:
            old.removeEventFilter(self)
            old.hide()
            old.setParent(None)
        self._dockWidgets[i] = widget
        dock = self.box.docks[i]
        if widget is None:
            dock.enabled = False
            return
        widget.setParent(self)
        widget.installEventFilter(self)
        widget.setAutoFillBackground(True)
        hint = widget.sizeHint()
        extent = hint.width() if i in (int(DockSide.Left), int(DockSide.Right)) else hint.height()
        if extent > 0:
            dock.size = extent
        widget.hide()
        dock.enabled = True
        self._placeDock(DockSide(i))

    def dockWidget(self, side):
        return self._dockWidgets[int(side)]

    def setCustomControlPanel(self, panel):
        """An own control panel instead of the built-in one (the bottom area, ControlPanel role)."""
        self.box.docks.bottom.role = DockRole.ControlPanel
        self.setDockWidget(DockSide.Bottom, panel)

    def _placeDock(self, side):
        w = self._dockWidgets[int(side)]
        if w is None:
            return
        x, y, gw, gh = self.box.docks[side].geometry()  # device pixels
        if gw <= 0 or gh <= 0:
            if w.isVisible():
                if w.isAncestorOf(QApplication.focusWidget()):
                    self.setFocus(Qt.OtherFocusReason)
                w.hide()
            return
        r = self._dpr()
        from PySide6.QtCore import QRect
        w.setGeometry(QRect(round(x / r), round(y / r), round(gw / r), round(gh / r)))
        if not w.isVisible():
            w.show()
        w.raise_()

    def _dockOf(self, obj):
        while obj is not None:
            for i, w in enumerate(self._dockWidgets):
                if w is not None and obj is w:
                    return i
            obj = obj.parent()
        return -1

    def syncWith(self, other: "LoupeMediaBoxWidget"):
        """Zoom, pan and markers follow the other widget's (box.syncWith)."""
        self.box.syncWith(other.box)

    def unsync(self):
        self.box.unsync()

    def _fullscreenChanged(self, on):
        # a child widget becomes its own window on its monitor and comes back to its place
        if on and self._fs is None:
            self._fs = (self.isWindow(), self.windowFlags(), self.geometry())
            self._fsHost = None if self.isWindow() else self.window()  # (its menu bar shows on Alt)
            if not self._fs[0]:
                self.setWindowFlags(self._fs[1] | Qt.Window)
            self._moveFullscreenTo(self._fullscreenTarget())
            self.activateWindow()
            self.setFocus(Qt.OtherFocusReason)
        elif not on and self._fs is not None:
            self._hideFullscreenMenu()
            wasWindow, flags, geometry = self._fs
            self._fs = None
            if wasWindow:
                self.showNormal()
            else:
                self.setWindowState(Qt.WindowNoState)
                self.setWindowFlags(flags)
                self.setGeometry(geometry)
                self.show()
        self.onFullscreenChange.emit(on)

    def _fullscreenMenuRequested(self):
        """Alt tapped in fullscreen: the host window's menus over the box (the same QActions)."""
        menu = getattr(self, "_fsMenu", None)
        if menu is not None and menu.isVisible():
            self._hideFullscreenMenu()
        else:
            host = getattr(self, "_fsHost", None)
            source = None
            if isinstance(host, QMainWindow) and isinstance(host.menuWidget(), QMenuBar):
                source = host.menuWidget()
            elif host is not None:
                source = host.findChild(QMenuBar)
            if self._fs is not None and source is not None and source.actions():
                if menu is None:
                    menu = self._fsMenu = QMenuBar(self)
                    menu.triggered.connect(lambda _a: self._hideFullscreenMenu())
                for a in list(menu.actions()):
                    menu.removeAction(a)
                for a in source.actions():
                    menu.addAction(a)
                menu.setGeometry(0, 0, self.width(), menu.sizeHint().height())
                menu.raise_()
                menu.show()
        self.onFullscreenMenuRequest.emit()

    def _hideFullscreenMenu(self):
        menu = getattr(self, "_fsMenu", None)
        if menu is not None and menu.isVisible():
            menu.hide()
            self.setFocus(Qt.OtherFocusReason)

    def _fullscreenTarget(self):
        """box.fullscreenScreen (QGuiApplication.screens() index), else the widget's monitor."""
        screens = QGuiApplication.screens()
        i = self.box.fullscreenScreen
        return screens[i] if 0 <= i < len(screens) else self.screen()

    def _moveFullscreenTo(self, screen):
        if screen is not None:
            if self.isWindow() and self.windowState() & Qt.WindowFullScreen:
                self.setWindowState(self.windowState() & ~Qt.WindowFullScreen)  # window managers move a normal window only
            if self.windowHandle() is not None:
                self.windowHandle().setScreen(screen)
            self.setGeometry(screen.geometry())
        self.showFullScreen()

    def _fullscreenScreenChanged(self, index):
        if self._fs is not None:  # already fullscreen: over to the new monitor
            self._moveFullscreenTo(self._fullscreenTarget())
        self.onFullscreenScreenChange.emit(index)

    def _tick(self):
        self.box.tick()
        if not self.box.needsTick():
            self._tickTimer.stop()

    def addLayerFromFile(self, path) -> bool:
        layer = self.layers.add()
        layer.name = str(path)
        return layer.load(path)

    @staticmethod
    def toQImage(image) -> QImage:
        """loupemediabox.Image -> QImage (copy)."""
        if image is None:
            return QImage()
        q = QImage(image.data, image.width, image.height, image.stride, QImage.Format_ARGB32_Premultiplied)
        return q.copy()

    def sizeHint(self):
        from PySide6.QtCore import QSize
        return QSize(640, 480)

    # ---- internals ----
    def _dpr(self) -> float:
        return self.devicePixelRatioF()

    def _index(self, layer) -> int:
        i = self.layers.indexOf(layer)
        return -1 if i is None else i

    def _toCore(self, pos):
        r = self._dpr()
        return pos.x() * r, pos.y() * r

    def _modifiers(self, m) -> Modifiers:
        ctrl = bool(m & Qt.ControlModifier)
        alt = bool(m & Qt.AltModifier)
        altGr = self._altGrDown or bool(m & Qt.GroupSwitchModifier)
        if sys.platform.startswith("win") and ctrl and alt:
            # Windows reports AltGr as Ctrl+Alt; the right Alt key tells them apart.
            if ctypes.windll.user32.GetKeyState(0xA5) & 0x8000:  # VK_RMENU
                altGr, ctrl, alt = True, False, False
        out = Modifiers.None_
        if m & Qt.ShiftModifier:
            out |= Modifiers.Shift
        if ctrl:
            out |= Modifiers.Ctrl
        if alt:
            out |= Modifiers.Alt
        if altGr:
            out |= Modifiers.AltGr
        return out

    def _syncViewport(self):
        r = self._dpr()
        self.box.setDevicePixelRatio(r)  # scales the built-in panel
        self.box.setViewportSize(round(self.width() * r), round(self.height() * r))

    # ---- Qt events ----
    def _syncInputMethod(self):
        """editing.textInput turns the input method on and off like a text field does (attribute +
        QInputMethod.update); turned on silently, Wayland's text input swallows the keys."""
        try:
            on = bool(self.box.editing.textInput)
        except Exception:  # the box is closed
            return
        if self.testAttribute(Qt.WA_InputMethodEnabled) == on:
            return
        self.setAttribute(Qt.WA_InputMethodEnabled, on)
        if self.hasFocus():
            QGuiApplication.inputMethod().update(Qt.ImEnabled | Qt.ImHints | Qt.ImCursorRectangle)

    def _imeCursorRect(self):
        """the host's caret (editing.setTextCursor), else the last press (logical pixels)"""
        c = self.box.editing.textCursorInWidget()
        if c is None:
            p = getattr(self, "_typingAt", QPointF())
            return QRectF(p.x(), p.y() - 10, 1, 20)
        r = self.devicePixelRatioF()
        return QRectF(c[0] / r, c[1] / r, c[2] / r, c[3] / r)

    def inputMethodQuery(self, query):
        if query == Qt.ImEnabled:
            return bool(self.box.editing.textInput)
        if query == Qt.ImHints:
            return int((Qt.ImhMultiLine | Qt.ImhNoPredictiveText).value)
        if query == Qt.ImCursorRectangle:
            return self._imeCursorRect()
        if query == Qt.ImSurroundingText:
            return ""
        if query in (Qt.ImCursorPosition, Qt.ImAnchorPosition):
            return 0
        return super().inputMethodQuery(query)

    def paintEvent(self, _event):
        self._syncInputMethod()  # (also when the host turned textInput on or off from elsewhere)
        if self.box.editing.textInput and self.hasFocus():  # the caret moved: the IME windows follow
            c = self._imeCursorRect()
            if c != getattr(self, "_imeCursor", None):
                self._imeCursor = c
                QGuiApplication.inputMethod().update(Qt.ImCursorRectangle)
        self._syncViewport()
        w, h = self.box.viewportSize()
        if w <= 0 or h <= 0:
            return
        if self._frame is None or self._frame.width() != w or self._frame.height() != h:
            self._frame = QImage(w, h, QImage.Format_ARGB32_Premultiplied)
        self._frame.setDevicePixelRatio(self._dpr())
        bits = self._frame.bits()  # writable memoryview: the core renders straight into the QImage
        self.box.render(ctypes.addressof(ctypes.c_char.from_buffer(bits)), w, h, self._frame.bytesPerLine())
        del bits
        p = QPainter(self)
        p.drawImage(0, 0, self._frame)
        self._drawMessages(p)
        p.end()

    def _drawMessages(self, p):
        msgs = self.box.messages()
        if not msgs:
            return
        from PySide6.QtCore import QRectF
        from PySide6.QtGui import QFontMetrics
        p.setRenderHint(QPainter.Antialiasing)
        fm = QFontMetrics(self.font())
        pad, gap = 8, 6
        line_h = fm.height() + 2 * pad
        y = (self.height() - (len(msgs) * line_h + (len(msgs) - 1) * gap)) // 2
        for m in msgs:
            text = fm.elidedText(m, Qt.ElideMiddle, max(40, self.width() - 40))
            w = fm.horizontalAdvance(text) + 2 * pad
            rect = QRectF((self.width() - w) / 2, y, w, line_h)
            p.setPen(Qt.NoPen)
            p.setBrush(QColor(0, 0, 0, 190))
            p.drawRoundedRect(rect, 6, 6)
            p.setPen(QColor(255, 255, 255))
            p.drawText(rect, Qt.AlignCenter, text)
            y += line_h + gap

    def resizeEvent(self, event):
        self._syncViewport()
        super().resizeEvent(event)

    def mousePressEvent(self, e):
        self._hideFullscreenMenu()  # (a click into the picture closes the host's menus)
        x, y = self._toCore(e.position())
        used = self.box.processMousePress(x, y, _BUTTONS.get(e.button(), MouseButton.None_), self._modifiers(e.modifiers()))
        self._typingAt = e.position()
        self._syncInputMethod()  # (a text tool may have started typing)
        if e.button() == Qt.RightButton:
            self._rightClickUsed = used
        if used:
            e.accept()
        else:
            super().mousePressEvent(e)

    def mouseDoubleClickEvent(self, e):
        # Qt sends this instead of the second press
        x, y = self._toCore(e.position())
        used = self.box.processMouseDoubleClick(x, y, _BUTTONS.get(e.button(), MouseButton.None_), self._modifiers(e.modifiers()))
        if e.button() == Qt.RightButton:
            self._rightClickUsed = used
        if used:
            e.accept()
        else:
            super().mouseDoubleClickEvent(e)

    def contextMenuEvent(self, e):
        # a right click that removed a marker must not open a context menu
        if e.reason() == QContextMenuEvent.Mouse and getattr(self, "_rightClickUsed", False):
            self._rightClickUsed = False
            e.accept()
            return
        super().contextMenuEvent(e)

    def mouseMoveEvent(self, e):
        x, y = self._toCore(e.position())
        if self.box.processMouseMove(x, y, self._modifiers(e.modifiers())):
            e.accept()
        else:
            super().mouseMoveEvent(e)

    def mouseReleaseEvent(self, e):
        x, y = self._toCore(e.position())
        used = self.box.processMouseRelease(x, y, _BUTTONS.get(e.button(), MouseButton.None_), self._modifiers(e.modifiers()))
        self._syncInputMethod()
        if used:
            e.accept()
        else:
            super().mouseReleaseEvent(e)

    def wheelEvent(self, e):
        a = e.angleDelta()
        notches = (a.y() if a.y() != 0 else a.x()) / 120.0
        x, y = self._toCore(e.position())
        if self.box.processWheel(x, y, notches, self._modifiers(e.modifiers())):
            e.accept()
        else:
            super().wheelEvent(e)

    def leaveEvent(self, e):
        self.box.processMouseLeave()
        super().leaveEvent(e)

    @staticmethod
    def _toKey(k) -> int:
        k = int(k)
        if ord("A") <= k <= ord("Z") or ord("0") <= k <= ord("9"):
            return k  # same ASCII codes
        if int(Qt.Key_F1) <= k <= int(Qt.Key_F12):
            return 300 + k - int(Qt.Key_F1)
        return _QT_KEYS.get(k, Key.Unknown)

    def _keyEvent(self, e):
        key = self._toKey(e.key())
        mods = self._modifiers(e.modifiers())
        if e.key() == Qt.Key_Backtab:
            mods |= Modifiers.Shift
        return key, mods, e.isAutoRepeat()

    def event(self, e):
        # at interpreter exit the box is freed (weakref.finalize) before Qt tears the widget
        # down: its last events (focus out, hide) must not reach the freed box
        box = self.__dict__.get("box")
        if box is None or not box._finalizer.alive:
            return False
        if e.type() == QEvent.Show and self._contentPending:
            self.applyContent()  # (shown before the event loop ran: the content is there at once)
        # ShortcutOverride: a key the box uses goes to keyPressEvent instead of a window shortcut
        if e.type() == QEvent.ShortcutOverride:
            key, mods, _ = self._keyEvent(e)
            # (while the host's text tool types: every key but Tab, Ctrl+C and letters too)
            typing = self.box.editing.textInput and e.key() not in (Qt.Key_Tab, Qt.Key_Backtab)
            if typing or (key not in (Key.Unknown, Key.Tab) and self.box.wantsKey(key, mods)):
                e.accept()
                return True
        return super().event(e)

    # ---- designer content ----

    def _scheduleContent(self) -> None:
        if self._contentPending:
            return
        self._contentPending = True
        ref = weakref.ref(self)

        def run():  # (held weakly: the widget may be gone by then)
            w = ref()
            if w is not None and w._contentPending and w.box._finalizer.alive:
                w.applyContent()
        QTimer.singleShot(0, run)

    def setDefaultBaseDirectory(self, directory: str) -> None:
        """The folder used when layerBaseDirectory is empty or relative (default: the folder of
        the program's main script, else the current directory)."""
        self._defaultBase = str(directory)
        if self._contentApplied:
            self._scheduleContent()

    def _baseDirectory(self) -> str:
        fallback = self._defaultBase
        if not fallback:
            script = getattr(sys.modules.get("__main__"), "__file__", None)
            fallback = os.path.dirname(os.path.abspath(script)) if script else os.getcwd()
        return os.path.normpath(os.path.join(fallback, self._layerBaseDirectory)) if self._layerBaseDirectory else fallback

    def applyContent(self) -> None:
        """Builds the designer content now: the document file, then the layer definitions
        (replacing the layers), then the sync. Otherwise this runs when the event loop runs
        after a property changed (or when the widget is shown)."""
        self._contentPending = False
        warnings: "list[str]" = []
        base = self._baseDirectory()
        definitions = self._layerDefinitions.strip()
        if not definitions and not self._documentFile:
            if self._contentApplied:  # (emptied: its layers go)
                self.box.layers.clear()
            self._contentApplied = False
        else:
            if self._documentFile:
                path = os.path.join(base, self._documentFile)
                try:
                    if path.lower().endswith(".json"):
                        with open(path, encoding="utf-8") as f:
                            warnings += self.box.document.loadDescription(f.read(), os.path.dirname(os.path.abspath(path)))
                    else:
                        warnings += self.box.document.load(path)
                except (OSError, ValueError) as e:
                    warnings.append(str(e))
            if definitions:
                text = '{"layers": ' + definitions + "}" if definitions.startswith("[") else definitions
                try:
                    warnings += self.box.document.loadDescription(text, base)
                except ValueError as e:
                    warnings.append("layerDefinitions: " + str(e))
            self._contentApplied = True
        # the sync: another box of the window by its name
        other = None
        if self._syncWith:
            top = self.window()
            other = top if top.objectName() == self._syncWith else top.findChild(LoupeMediaBoxWidget, self._syncWith)
            if not isinstance(other, LoupeMediaBoxWidget) or other is self:
                warnings.append(f'syncWithName: no other LoupeMediaBoxWidget named "{self._syncWith}" in the window')
                other = None
        if other is not None:
            self.box.syncWith(other.box)
            self._syncedByProperty = True
        elif self._syncedByProperty:  # (only what this property did: a sync made in code stays)
            self.box.unsync()
            self._syncedByProperty = False
        self.contentWarnings = warnings

    def eventFilter(self, watched, e):
        # (older PySide6 versions still deliver to the app-wide filter while the Python
        # object is being torn down, after its attributes are gone)
        box = self.__dict__.get("box")
        if box is None or not box._finalizer.alive:
            return False
        t = e.type()
        # dock area content: the pointer / keyboard focus in it keeps the area open
        try:
            docks = self._dockWidgets
        except AttributeError:
            return False
        if t in (QEvent.Enter, QEvent.Leave):
            for i, w in enumerate(docks):
                if w is not None and watched is w:
                    self.box.processDockHover(i, t == QEvent.Enter)
        elif t in (QEvent.FocusIn, QEvent.FocusOut):
            now = self._dockOf(QApplication.focusWidget())
            if now != self._focusDock:
                if self._focusDock >= 0:
                    self.box.processDockFocus(self._focusDock, False)
                if now >= 0:
                    self.box.processDockFocus(now, True)
                self._focusDock = now
        # hotkeys.windowWide: keys of other widgets in this window, except text input
        if t in (QEvent.KeyPress, QEvent.ShortcutOverride) and isinstance(watched, QWidget) and watched is not self:
            try:
                wide = self.box.hotkeys.windowWide and self.isVisible() and not self.box.editing.textInput
            except Exception:  # the box is closed
                return False
            if (wide and watched.window() is self.window() and watched.isActiveWindow()
                    and not watched.testAttribute(Qt.WA_InputMethodEnabled)):
                key, mods, _ = self._keyEvent(e)
                if key not in (Key.Unknown, Key.Tab) and self.box.wantsKey(key, mods):
                    if t == QEvent.ShortcutOverride:
                        e.accept()
                        return False
                    self.box.processKeyPress(key, mods, e.isAutoRepeat())
                    return True
        return False

    def keyPressEvent(self, e):
        if e.key() == Qt.Key_AltGr:
            self._altGrDown = True
        key, mods, rep = self._keyEvent(e)
        self._syncInputMethod()
        typing = self.box.editing.textInput
        used = key != Key.Unknown and self.box.processKeyPress(key, mods, rep)
        self._syncInputMethod()  # (Escape may have ended the typing)
        # (Ctrl or Alt alone: a shortcut, not text; Ctrl+Alt is AltGr on Windows)
        m = e.modifiers()
        ctrl, alt = bool(m & (Qt.ControlModifier | Qt.MetaModifier)), bool(m & Qt.AltModifier)
        if typing and ctrl == alt and e.text() and self.box.processTextInput(e.text()):
            used = True
        if used:
            e.accept()
            return
        super().keyPressEvent(e)

    def inputMethodEvent(self, e):
        if e.commitString() and self.box.processTextInput(e.commitString()):
            e.accept()
            return
        super().inputMethodEvent(e)

    def keyReleaseEvent(self, e):
        if e.key() == Qt.Key_AltGr:
            self._altGrDown = False
        key, mods, rep = self._keyEvent(e)
        if key != Key.Unknown and self.box.processKeyRelease(key, mods, rep):
            e.accept()
            return
        super().keyReleaseEvent(e)

    def focusNextPrevChild(self, next):
        # Qt asks here on Tab / Shift+Tab: the built-in panel's controls come first
        if self.hasFocus() and self.box.processKeyPress(Key.Tab, Modifiers.None_ if next else Modifiers.Shift):
            return True
        return super().focusNextPrevChild(next)

    def focusInEvent(self, e):
        self._syncInputMethod()
        reasons = {Qt.TabFocusReason: FocusReason.Tab, Qt.BacktabFocusReason: FocusReason.Backtab,
                   Qt.MouseFocusReason: FocusReason.Mouse}
        self.box.processFocusIn(reasons.get(e.reason(), FocusReason.Other))
        super().focusInEvent(e)

    def focusOutEvent(self, e):
        self._altGrDown = False
        self.box.processFocusOut()
        super().focusOutEvent(e)
