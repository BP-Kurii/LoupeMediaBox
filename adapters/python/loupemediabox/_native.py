"""ctypes binding of the LoupeMediaBox C API (lmb/c_api.h). Internal module.

The shared library is searched in this order:
1. the environment variable LMB_CORE_LIBRARY (full path),
2. next to this package (an installed copy),
3. the build folders of the source tree (build/*/bin), newest first,
4. the system's library (installed by a package manager, e.g. liblmb_core.so.0.1).
"""
import ctypes
import ctypes.util
import glob
import os
import sys
from pathlib import Path

C_API_VERSION = 2


def _library_names():
    if sys.platform.startswith("win"):
        return ["lmb_core.dll", "liblmb_core.dll"]
    if sys.platform == "darwin":
        return ["liblmb_core.dylib", "liblmb_core.*.dylib"]
    return ["liblmb_core.so", "liblmb_core.so.*"]


def _candidates():
    env = os.environ.get("LMB_CORE_LIBRARY")
    if env:
        yield Path(env)
    here = Path(__file__).resolve().parent
    for name in _library_names():
        yield from sorted(here.glob(name))
    if len(here.parents) < 3:  # (installed somewhere shallow: no source tree around)
        return
    repo = here.parents[2]  # adapters/python/loupemediabox -> repository root
    found = []
    for name in _library_names():
        found += [p for p in glob.glob(str(repo / "build" / "*" / "bin" / name)) if os.path.exists(p)]  # (no broken links)
    for path in sorted(found, key=os.path.getmtime, reverse=True):
        yield Path(path)


def _load():
    tried = []
    for path in _candidates():
        if not path.is_file():
            tried.append(str(path))
            continue
        if sys.platform.startswith("win"):
            os.add_dll_directory(str(path.parent))
        return ctypes.CDLL(str(path))
    system = ctypes.util.find_library("lmb_core")
    if system:
        return ctypes.CDLL(system)
    raise OSError(
        "LoupeMediaBox core library not found. Build it (cmake --build ...) or set "
        "LMB_CORE_LIBRARY to the full path of the shared library." + (f" Tried: {tried}" if tried else "")
    )


lib = _load()

c_double_p = ctypes.POINTER(ctypes.c_double)
c_int_p = ctypes.POINTER(ctypes.c_int)
c_ubyte_p = ctypes.POINTER(ctypes.c_ubyte)


class LmbEvent(ctypes.Structure):
    _fields_ = [
        ("type", ctypes.c_int),
        ("layer_index", ctypes.c_int),
        ("layer", ctypes.c_void_p),
        ("flag", ctypes.c_int),
        ("modifiers", ctypes.c_int),
        ("x", ctypes.c_double),
        ("y", ctypes.c_double),
        ("image_x", ctypes.c_double),
        ("image_y", ctypes.c_double),
        ("value", ctypes.c_double),
        ("message", ctypes.c_char_p),
        ("cancel", ctypes.c_int),
    ]


EVENT_CALLBACK = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.POINTER(LmbEvent))


class StylePatternC(ctypes.Structure):  # lmb_style_pattern
    _fields_ = [("data", ctypes.c_char_p), ("width", ctypes.c_int), ("height", ctypes.c_int), ("stride", ctypes.c_int)]


class TextSettingsC(ctypes.Structure):  # lmb_text_settings
    _fields_ = [
        ("text", ctypes.c_char_p),
        ("font_family", ctypes.c_char_p),
        ("size", ctypes.c_double),
        ("weight", ctypes.c_int),
        ("italic", ctypes.c_int),
        ("underline", ctypes.c_int),
        ("color", ctypes.c_uint32),
        ("align", ctypes.c_int),
        ("line_height", ctypes.c_double),
        ("letter_spacing", ctypes.c_double),
        ("box_width", ctypes.c_double),
        ("stroke_color", ctypes.c_uint32),
        ("stroke_width", ctypes.c_double),
    ]

# event types
EVENT_UPDATE_REQUEST = 1
EVENT_ZOOM_CHANGE = 2
EVENT_PAN = 3
EVENT_CURSOR_CHANGE = 4
EVENT_MOUSE_MOVE = 5
EVENT_LAYER_ADD = 6
EVENT_LAYER_REMOVE = 7
EVENT_LAYER_REORDER = 8
EVENT_LAYER_VISIBILITY_CHANGE = 9
EVENT_MEDIA_LOADED = 10
EVENT_MEDIA_ERROR = 11
EVENT_BEFORE_ZOOM_CHANGE = 12
EVENT_BEFORE_PAN = 13
EVENT_BEFORE_LAYER_REMOVE = 14
EVENT_BEFORE_LAYER_REORDER = 15
EVENT_BEFORE_LAYER_VISIBILITY_CHANGE = 16
EVENT_BEFORE_MEDIA_LOAD = 17
EVENT_LAYER_STYLE_CHANGE = 18
EVENT_PLAY = 19
EVENT_PAUSE = 20
EVENT_TIME_SKIP = 21
EVENT_FRAME_SKIP = 22
EVENT_TIME_UPDATE = 23
EVENT_MEDIA_END = 24
EVENT_REPEAT = 25
EVENT_DURATION_CHANGE = 26
EVENT_VOLUME_CHANGE = 27
EVENT_MUTE_CHANGE = 28
EVENT_SPEED_CHANGE = 29
EVENT_REPEAT_CHANGE = 30
EVENT_TIME_RANGE_ENTER = 31
EVENT_TIME_RANGE_LEAVE = 32
EVENT_TIME_RANGES_CHANGE = 33
EVENT_TICK_REQUEST = 34
EVENT_BEFORE_PLAY = 35
EVENT_BEFORE_PAUSE = 36
EVENT_BEFORE_TIME_SKIP = 37
EVENT_BEFORE_FRAME_SKIP = 38
EVENT_FULLSCREEN_CHANGE = 39
EVENT_BEFORE_FULLSCREEN_CHANGE = 40
EVENT_CONTROL_PANEL_VISIBILITY_CHANGE = 41
EVENT_MARKER_ADD = 42
EVENT_MARKER_REMOVE = 43
EVENT_MARKER_MOVE = 44
EVENT_BEFORE_MARKER_ADD = 45
EVENT_BEFORE_MARKER_REMOVE = 46
EVENT_BEFORE_MARKER_MOVE = 47
EVENT_MINIMAP_VISIBILITY_CHANGE = 48
EVENT_HOTKEY = 49
EVENT_BEFORE_HOTKEY = 50
EVENT_STILL_ENHANCED = 51
EVENT_FULLSCREEN_SCREEN_CHANGE = 52
EVENT_DOCK_GEOMETRY_CHANGE = 53
EVENT_DOCK_VISIBILITY_CHANGE = 54
EVENT_BEFORE_DOCK_SHOW = 55
EVENT_LAYER_ADJUSTMENT_CHANGE = 56
EVENT_LAYER_ROTATION_CHANGE = 57
EVENT_STILL_ENHANCING_CHANGE = 58
EVENT_DOCUMENT_SIZE_CHANGE = 59
EVENT_LAYER_TRANSFORM_CHANGE = 60
EVENT_TIME_RANGE_SELECT = 61
EVENT_LAYER_PIXELS_CHANGE = 62
EVENT_EDIT_PRESS = 63
EVENT_EDIT_MOVE = 64
EVENT_EDIT_RELEASE = 65
EVENT_EDIT_HOVER = 66
EVENT_EDIT_LEAVE = 67
EVENT_DOUBLE_CLICK = 68
EVENT_FULLSCREEN_MENU_REQUEST = 69
EVENT_BEFORE_STILL_ENHANCE = 70
EVENT_STILL_ENHANCE = 71
EVENT_EDIT_KEY = 72
EVENT_EDIT_TEXT = 73

# property and action ids (lmb_zoom_double_prop, lmb_zoom_int_prop, ...)
ZOOM_DOUBLE = {"factor": 0, "offsetX": 1, "offsetY": 2, "minFactor": 3, "maxFactor": 4, "step": 5, "panLimitMargin": 6}
ZOOM_INT = {"zoomLocked": 0, "panLocked": 1, "panAxis": 2, "wheelModifiers": 3, "panModifiers": 4,
            "panButton": 5, "interpolation": 6, "fitOnLoad": 7, "zoomMode": 8, "panMode": 9,
            "enhancedUpscaling": 10, "autoFit": 11, "downscaleFilter": 12, "panLimit": 13}
ZOOM_ACTION = {"zoomIn": 0, "zoomOut": 1, "zoomOriginal": 2, "zoomFit": 3, "zoomFill": 4}
BOX_COLOR = {"backgroundColor": 0, "transparencyColor": 1, "checkerColor1": 2, "checkerColor2": 3}
BOX_INT = {"transparencyBackground": 0, "checkerSize": 1, "showMessages": 2, "fullscreen": 3, "allowFullscreen": 4, "hardwareDecoding": 5, "fullscreenScreen": 6, "doubleClickAction": 7, "fullscreenHideCursor": 8,
           "fullscreenMenuOnAlt": 9, "partialRendering": 10}
PLAYBACK_DOUBLE = {"currentTime": 0, "volume": 1, "speed": 2, "duration": 3, "opacity": 4, "autoHideDelay": 5, "hoverPreviewWidth": 6}
PLAYBACK_INT = {"playing": 0, "muted": 1, "repeat": 2, "autoPlay": 3, "timeRangesEnabled": 4,
                "enabled": 5, "autoHide": 6, "shown": 7, "allowSeek": 8, "allowFrameStep": 9, "allowSpeedChange": 10,
                "allowVolumeChange": 11, "allowRepeatChange": 12, "allowTimeRangeEdit": 13, "hasAudio": 14,
                "stillEnhancement": 15, "stillEnhancementRadius": 16,
                "stillEnhancing": 17, "selectedTimeRange": 18, "playSelectedTimeRangeOnly": 19, "hoverPreview": 20, "hoverPreviewExact": 21}
PLAYBACK_ACTION = {"play": 0, "pause": 1, "togglePlay": 2, "stop": 3, "nextFrame": 4, "prevFrame": 5}


def _fn(name, restype, *argtypes):
    f = getattr(lib, name)
    f.restype = restype
    f.argtypes = list(argtypes)
    return f


B = ctypes.c_void_p  # lmb_box*
L = ctypes.c_void_p  # lmb_layer*
i, d, u32 = ctypes.c_int, ctypes.c_double, ctypes.c_uint32

lmb_version = _fn("lmb_version", ctypes.c_char_p)
lmb_c_api_version = _fn("lmb_c_api_version", i)
lmb_ffmpeg_version = _fn("lmb_ffmpeg_version", i, ctypes.c_char_p, i)
# image loaders (process-wide)
IMAGE_LOADER_PROBE = ctypes.CFUNCTYPE(i, ctypes.c_void_p, ctypes.POINTER(ctypes.c_ubyte), ctypes.c_size_t)
IMAGE_LOADER_LOAD = ctypes.CFUNCTYPE(i, ctypes.c_void_p, ctypes.POINTER(ctypes.c_ubyte), ctypes.c_size_t, ctypes.c_void_p)
PIXELS_BGRA_PREMULTIPLIED, PIXELS_RGBA = 0, 1
lmb_image_sink_set_pixels = _fn("lmb_image_sink_set_pixels", i, ctypes.c_void_p, ctypes.c_char_p, i, i, i, i)
lmb_image_sink_add_frame = _fn("lmb_image_sink_add_frame", i, ctypes.c_void_p, ctypes.c_char_p, i, i, i, i, i)
lmb_image_sink_set_error = _fn("lmb_image_sink_set_error", None, ctypes.c_void_p, ctypes.c_char_p)
lmb_register_image_loader = _fn("lmb_register_image_loader", i, ctypes.c_char_p, ctypes.c_char_p, IMAGE_LOADER_PROBE,
                                IMAGE_LOADER_LOAD, ctypes.c_void_p)
IMAGE_LOADER_PAGE_COUNT = ctypes.CFUNCTYPE(i, ctypes.c_void_p, ctypes.POINTER(ctypes.c_ubyte), ctypes.c_size_t)
IMAGE_LOADER_LOAD_PAGE = ctypes.CFUNCTYPE(i, ctypes.c_void_p, ctypes.POINTER(ctypes.c_ubyte), ctypes.c_size_t, i, ctypes.c_void_p)
lmb_register_paged_image_loader = _fn("lmb_register_paged_image_loader", i, ctypes.c_char_p, ctypes.c_char_p, IMAGE_LOADER_PROBE,
                                      IMAGE_LOADER_LOAD, IMAGE_LOADER_PAGE_COUNT, IMAGE_LOADER_LOAD_PAGE, ctypes.c_void_p)
lmb_unregister_image_loader = _fn("lmb_unregister_image_loader", i, ctypes.c_char_p)
lmb_image_loader_count = _fn("lmb_image_loader_count", i)
lmb_image_loader_name = _fn("lmb_image_loader_name", i, i, ctypes.c_char_p, i)
lmb_reset_image_loaders = _fn("lmb_reset_image_loaders", None)
lmb_image_load = _fn("lmb_image_load", ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int)
lmb_image_width = _fn("lmb_image_width", ctypes.c_int, ctypes.c_void_p)
lmb_image_height = _fn("lmb_image_height", ctypes.c_int, ctypes.c_void_p)
lmb_image_data = _fn("lmb_image_data", ctypes.POINTER(ctypes.c_ubyte), ctypes.c_void_p)
lmb_image_free = _fn("lmb_image_free", None, ctypes.c_void_p)
lmb_set_decode_limits = _fn("lmb_set_decode_limits", None, ctypes.c_int64, ctypes.c_int64)
lmb_get_decode_limits = _fn("lmb_get_decode_limits", None, ctypes.POINTER(ctypes.c_int64), ctypes.POINTER(ctypes.c_int64))
lmb_box_create = _fn("lmb_box_create", B)
lmb_box_destroy = _fn("lmb_box_destroy", None, B)

lmb_zoom_get_double = _fn("lmb_zoom_get_double", d, B, i)
lmb_zoom_set_double = _fn("lmb_zoom_set_double", i, B, i, d)
lmb_zoom_get_int = _fn("lmb_zoom_get_int", i, B, i)
lmb_zoom_set_int = _fn("lmb_zoom_set_int", i, B, i, i)
lmb_zoom_do = _fn("lmb_zoom_do", i, B, i)
lmb_zoom_zoom_to = _fn("lmb_zoom_zoom_to", None, B, d)
lmb_zoom_zoom_at = _fn("lmb_zoom_zoom_at", None, B, d, d, d)
lmb_zoom_pan_by = _fn("lmb_zoom_pan_by", None, B, d, d)
lmb_zoom_center_on = _fn("lmb_zoom_center_on", None, B, d, d)
lmb_zoom_widget_to_image = _fn("lmb_zoom_widget_to_image", None, B, d, d, c_double_p, c_double_p)
lmb_zoom_image_to_widget = _fn("lmb_zoom_image_to_widget", None, B, d, d, c_double_p, c_double_p)
lmb_zoom_visible_image_rect = _fn("lmb_zoom_visible_image_rect", None, B, c_double_p, c_double_p, c_double_p, c_double_p)

lmb_box_get_color = _fn("lmb_box_get_color", u32, B, i)
lmb_box_set_color = _fn("lmb_box_set_color", i, B, i, u32)
lmb_box_get_int = _fn("lmb_box_get_int", i, B, i)
lmb_box_set_int = _fn("lmb_box_set_int", i, B, i, i)

lmb_box_set_viewport_size = _fn("lmb_box_set_viewport_size", None, B, i, i)
lmb_box_get_viewport_size = _fn("lmb_box_get_viewport_size", None, B, c_int_p, c_int_p)
lmb_box_set_device_pixel_ratio = _fn("lmb_box_set_device_pixel_ratio", None, B, ctypes.c_double)
lmb_box_get_device_pixel_ratio = _fn("lmb_box_get_device_pixel_ratio", ctypes.c_double, B)
lmb_box_get_content_size = _fn("lmb_box_get_content_size", None, B, c_int_p, c_int_p)
lmb_box_mouse_press = _fn("lmb_box_mouse_press", i, B, d, d, i, i)
lmb_box_mouse_double_click = _fn("lmb_box_mouse_double_click", i, B, d, d, i, i)
lmb_editing_get_int = _fn("lmb_editing_get_int", i, B, i)
lmb_editing_set_int = _fn("lmb_editing_set_int", i, B, i, i)
lmb_editing_get_double = _fn("lmb_editing_get_double", d, B, i)
lmb_editing_set_double = _fn("lmb_editing_set_double", i, B, i, d)
lmb_editing_get_grid_color = _fn("lmb_editing_get_grid_color", u32, B)
lmb_editing_set_grid_color = _fn("lmb_editing_set_grid_color", None, B, u32)
lmb_editing_set_brush_stamp = _fn("lmb_editing_set_brush_stamp", None, B, ctypes.c_char_p, i, i, i)
lmb_editing_set_text_cursor = _fn("lmb_editing_set_text_cursor", None, B, d, d, d, d)
lmb_editing_get_text_cursor = _fn("lmb_editing_get_text_cursor", i, B, c_double_p, c_double_p, c_double_p, c_double_p)
lmb_editing_get_text_cursor_in_widget = _fn("lmb_editing_get_text_cursor_in_widget", i, B, c_double_p, c_double_p, c_double_p, c_double_p)
_PU8 = ctypes.POINTER(ctypes.c_ubyte)
lmb_layer_lock_pixels = _fn("lmb_layer_lock_pixels", i, L, ctypes.POINTER(_PU8), ctypes.POINTER(i), ctypes.POINTER(i), ctypes.POINTER(i))
lmb_layer_unlock_pixels = _fn("lmb_layer_unlock_pixels", None, L, i, i, i, i)
lmb_layer_lock_mask_pixels = _fn("lmb_layer_lock_mask_pixels", i, L, ctypes.POINTER(_PU8), ctypes.POINTER(i), ctypes.POINTER(i), ctypes.POINTER(i))
lmb_layer_unlock_mask_pixels = _fn("lmb_layer_unlock_mask_pixels", None, L, i, i, i, i)
lmb_layer_get_edit_locked = _fn("lmb_layer_get_edit_locked", i, L)
lmb_layer_set_edit_locked = _fn("lmb_layer_set_edit_locked", None, L, i)
lmb_layer_pixels_modified = _fn("lmb_layer_pixels_modified", i, L)
lmb_layer_copy_region = _fn("lmb_layer_copy_region", i, L, i, i, i, ctypes.POINTER(i), ctypes.POINTER(i), ctypes.c_void_p, i)
lmb_layer_paste_region = _fn("lmb_layer_paste_region", i, L, i, ctypes.c_char_p, i, i, i, i, i)
lmb_box_mouse_move = _fn("lmb_box_mouse_move", i, B, d, d, i)
lmb_box_mouse_release = _fn("lmb_box_mouse_release", i, B, d, d, i, i)
lmb_box_wheel = _fn("lmb_box_wheel", i, B, d, d, d, i)
lmb_box_mouse_leave = _fn("lmb_box_mouse_leave", None, B)
lmb_box_key_press = _fn("lmb_box_key_press", i, B, i, i, i)
lmb_box_key_release = _fn("lmb_box_key_release", i, B, i, i, i)
lmb_box_wants_key = _fn("lmb_box_wants_key", i, B, i, i)
lmb_box_focus_in = _fn("lmb_box_focus_in", None, B, i)
lmb_box_focus_out = _fn("lmb_box_focus_out", None, B)
lmb_box_cursor = _fn("lmb_box_cursor", i, B)
lmb_box_message_count = _fn("lmb_box_message_count", i, B)
lmb_box_get_message = _fn("lmb_box_get_message", i, B, i, ctypes.c_char_p, i)
lmb_box_render = _fn("lmb_box_render", i, B, ctypes.c_void_p, i, i, i)
lmb_box_render_composite = _fn("lmb_box_render_composite", i, B, ctypes.c_void_p, i, i, i)
lmb_box_render_rgb = _fn("lmb_box_render_rgb", i, B, ctypes.c_void_p, i, i, i)
lmb_box_save_png = _fn("lmb_box_save_png", i, B, ctypes.c_char_p, ctypes.c_char_p, i)
lmb_box_save = _fn("lmb_box_save", i, B, ctypes.c_char_p, ctypes.c_char_p, i)
lmb_stack_add_layered = _fn("lmb_stack_add_layered", ctypes.c_void_p, B, ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p, i, ctypes.c_char_p, i)
lmb_box_save_ex = _fn("lmb_box_save_ex", i, B, ctypes.c_char_p, i, ctypes.c_char_p, i)
lmb_box_save_animation = _fn("lmb_box_save_animation", i, B, ctypes.c_char_p, ctypes.c_double, ctypes.c_double, ctypes.c_double, i, i, i,
                             ctypes.c_char_p, i)

lmb_stack_count = _fn("lmb_stack_count", i, B, L)
lmb_stack_at = _fn("lmb_stack_at", L, B, L, i)
lmb_stack_insert = _fn("lmb_stack_insert", L, B, L, i, i, ctypes.c_char_p)
lmb_stack_remove = _fn("lmb_stack_remove", i, B, L, i)
lmb_stack_move = _fn("lmb_stack_move", i, B, L, i, i)
lmb_stack_find = _fn("lmb_stack_find", L, B, L, ctypes.c_char_p)
lmb_layer_is_group = _fn("lmb_layer_is_group", i, L)
lmb_layer_parent = _fn("lmb_layer_parent", L, L)
lmb_layer_get_path = _fn("lmb_layer_get_path", i, L, ctypes.c_char_p, i)
lmb_layer_move_to = _fn("lmb_layer_move_to", i, B, L, L, i)
lmb_layer_get_blend_scope = _fn("lmb_layer_get_blend_scope", i, L)
lmb_layer_set_blend_scope = _fn("lmb_layer_set_blend_scope", i, L, i)
lmb_layer_set_mask = _fn("lmb_layer_set_mask", i, L, ctypes.c_void_p, i, i, i)
lmb_layer_clear_mask = _fn("lmb_layer_clear_mask", None, L)
lmb_layer_has_mask = _fn("lmb_layer_has_mask", i, L)
lmb_layer_set_vector_mask = _fn("lmb_layer_set_vector_mask", i, L, ctypes.POINTER(ctypes.c_int), i,
                                ctypes.POINTER(ctypes.c_double), i, i)
lmb_layer_clear_vector_mask = _fn("lmb_layer_clear_vector_mask", None, L)
lmb_layer_has_vector_mask = _fn("lmb_layer_has_vector_mask", i, L)
lmb_layer_get_mask_enabled = _fn("lmb_layer_get_mask_enabled", i, L)
lmb_layer_set_mask_enabled = _fn("lmb_layer_set_mask_enabled", None, L, i)
lmb_layer_get_mask_inverted = _fn("lmb_layer_get_mask_inverted", i, L)
lmb_layer_set_mask_inverted = _fn("lmb_layer_set_mask_inverted", None, L, i)
lmb_layer_add_tag = _fn("lmb_layer_add_tag", i, L, ctypes.c_char_p)
lmb_layer_remove_tag = _fn("lmb_layer_remove_tag", i, L, ctypes.c_char_p)
lmb_layer_has_tag = _fn("lmb_layer_has_tag", i, L, ctypes.c_char_p)
lmb_layer_tag_count = _fn("lmb_layer_tag_count", i, L)
lmb_layer_get_tag = _fn("lmb_layer_get_tag", i, L, i, ctypes.c_char_p, i)
lmb_stack_find_by_tag = _fn("lmb_stack_find_by_tag", i, B, L, ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p), i)
lmb_layer_save = _fn("lmb_layer_save", i, L, ctypes.c_char_p, ctypes.c_char_p, i)
lmb_layer_save_ex = _fn("lmb_layer_save_ex", i, L, ctypes.c_char_p, i, ctypes.c_char_p, i)
lmb_layers_count = _fn("lmb_layers_count", i, B)
lmb_layers_add = _fn("lmb_layers_add", L, B)
lmb_layers_insert = _fn("lmb_layers_insert", L, B, i)
lmb_layers_at = _fn("lmb_layers_at", L, B, i)
lmb_layers_index_of = _fn("lmb_layers_index_of", i, B, L)
lmb_layers_remove = _fn("lmb_layers_remove", i, B, i)
lmb_layers_move = _fn("lmb_layers_move", i, B, i, i)
lmb_layers_clear = _fn("lmb_layers_clear", None, B)

lmb_layer_load = _fn("lmb_layer_load", i, L, ctypes.c_char_p)
lmb_layer_load_page = _fn("lmb_layer_load_page", i, L, ctypes.c_char_p, i)
lmb_layer_page = _fn("lmb_layer_page", i, L)
lmb_page_count = _fn("lmb_page_count", i, ctypes.c_char_p)
lmb_layer_load_from_memory = _fn("lmb_layer_load_from_memory", i, L, ctypes.c_void_p, ctypes.c_size_t)
lmb_layer_set_image = _fn("lmb_layer_set_image", i, L, ctypes.c_void_p, i, i, i)
lmb_layer_clear_image = _fn("lmb_layer_clear_image", None, L)
lmb_layer_get_size = _fn("lmb_layer_get_size", None, L, c_int_p, c_int_p)
lmb_layer_get_image_size = _fn("lmb_layer_get_image_size", None, L, c_int_p, c_int_p)
lmb_layer_copy_image = _fn("lmb_layer_copy_image", i, L, ctypes.c_void_p, i, i, i)
lmb_layer_get_visible = _fn("lmb_layer_get_visible", i, L)
lmb_layer_set_visible = _fn("lmb_layer_set_visible", None, L, i)
lmb_layer_get_opacity = _fn("lmb_layer_get_opacity", d, L)
lmb_layer_set_opacity = _fn("lmb_layer_set_opacity", None, L, d)
lmb_layer_get_blend_mode = _fn("lmb_layer_get_blend_mode", i, L)
lmb_layer_set_blend_mode = _fn("lmb_layer_set_blend_mode", i, L, i)
lmb_layer_get_name = _fn("lmb_layer_get_name", i, L, ctypes.c_char_p, i)
lmb_document_get_size = _fn("lmb_document_get_size", None, B, ctypes.POINTER(i), ctypes.POINTER(i))
lmb_document_set_width = _fn("lmb_document_set_width", None, B, i)
lmb_document_set_height = _fn("lmb_document_set_height", None, B, i)
lmb_document_reset = _fn("lmb_document_reset", None, B)
lmb_document_is_automatic = _fn("lmb_document_is_automatic", i, B)
lmb_document_turn = _fn("lmb_document_turn", None, B, i)
lmb_document_get_channels = _fn("lmb_document_get_channels", i, B)
lmb_document_set_channels = _fn("lmb_document_set_channels", None, B, i)
lmb_document_get_name = _fn("lmb_document_get_name", i, B, ctypes.c_char_p, i)
# color management: profiles as ICC bytes
_U8P = ctypes.c_char_p
lmb_color_profile_builtin = _fn("lmb_color_profile_builtin", i, ctypes.c_char_p, ctypes.c_char_p, i)
lmb_color_profile_info = _fn("lmb_color_profile_info", i, _U8P, ctypes.c_size_t, ctypes.POINTER(i), ctypes.POINTER(i),
                             ctypes.c_char_p, i)
lmb_color_profile_description = _fn("lmb_color_profile_description", i, _U8P, ctypes.c_size_t, ctypes.c_char_p, i)
lmb_document_set_color_profile = _fn("lmb_document_set_color_profile", i, B, _U8P, ctypes.c_size_t)
lmb_document_get_color_profile = _fn("lmb_document_get_color_profile", i, B, ctypes.c_char_p, i)
lmb_box_set_display_profile = _fn("lmb_box_set_display_profile", i, B, _U8P, ctypes.c_size_t)
lmb_box_get_display_profile = _fn("lmb_box_get_display_profile", i, B, ctypes.c_char_p, i)
lmb_layer_set_color_profile = _fn("lmb_layer_set_color_profile", i, L, _U8P, ctypes.c_size_t)
lmb_layer_get_color_profile = _fn("lmb_layer_get_color_profile", i, L, ctypes.c_char_p, i)
lmb_layer_get_color_managed = _fn("lmb_layer_get_color_managed", i, L)
lmb_layer_set_color_managed = _fn("lmb_layer_set_color_managed", None, L, i)
lmb_convert_colors = _fn("lmb_convert_colors", i, ctypes.c_void_p, i, i, i, _U8P, ctypes.c_size_t, _U8P, ctypes.c_size_t)
lmb_document_set_name = _fn("lmb_document_set_name", None, B, ctypes.c_char_p)
lmb_document_revision = _fn("lmb_document_revision", i, B)
lmb_playback_mark_time_range_start = _fn("lmb_playback_mark_time_range_start", i, B)
lmb_playback_mark_time_range_end = _fn("lmb_playback_mark_time_range_end", i, B)
lmb_playback_select_next_time_range = _fn("lmb_playback_select_next_time_range", i, B)
lmb_playback_select_prev_time_range = _fn("lmb_playback_select_prev_time_range", i, B)
lmb_playback_remove_selected_time_range = _fn("lmb_playback_remove_selected_time_range", i, B)

# a control panel of your own (IControlPanel over callbacks)
_V, _D, _P = ctypes.c_void_p, ctypes.c_double, ctypes.POINTER(ctypes.c_double)
PANEL_CALLBACKS = [
    ("available", ctypes.CFUNCTYPE(i, _V)),
    ("shown", ctypes.CFUNCTYPE(i, _V)),
    ("area", ctypes.CFUNCTYPE(None, _V, _P, _P, _P, _P)),
    ("render", ctypes.CFUNCTYPE(None, _V, ctypes.POINTER(ctypes.c_ubyte), i, i, i)),
    ("mouse_press", ctypes.CFUNCTYPE(i, _V, _D, _D, i, i)),
    ("mouse_move", ctypes.CFUNCTYPE(i, _V, _D, _D, i, i)),
    ("mouse_release", ctypes.CFUNCTYPE(i, _V, _D, _D, i, i)),
    ("wheel", ctypes.CFUNCTYPE(i, _V, _D, _D, _D, i)),
    ("mouse_leave", ctypes.CFUNCTYPE(None, _V)),
    ("key", ctypes.CFUNCTYPE(i, _V, i, i, i)),
    ("has_focus", ctypes.CFUNCTYPE(i, _V)),
    ("focus_in", ctypes.CFUNCTYPE(None, _V, i)),
    ("focus_out", ctypes.CFUNCTYPE(None, _V)),
    ("update", ctypes.CFUNCTYPE(None, _V, _D)),
    ("animating", ctypes.CFUNCTYPE(i, _V)),
    ("time_changed", ctypes.CFUNCTYPE(None, _V)),
    ("settings_changed", ctypes.CFUNCTYPE(None, _V)),
    ("detach", ctypes.CFUNCTYPE(None, _V)),
]


class PanelCallbacks(ctypes.Structure):
    _fields_ = [("user", _V), *PANEL_CALLBACKS]


lmb_control_panel_set_custom = _fn("lmb_control_panel_set_custom", None, B, ctypes.POINTER(PanelCallbacks))
lmb_control_panel_is_custom = _fn("lmb_control_panel_is_custom", i, B)
lmb_box_request_update = _fn("lmb_box_request_update", None, B)
lmb_box_request_tick = _fn("lmb_box_request_tick", None, B)
lmb_painter_create = _fn("lmb_painter_create", _V, ctypes.c_void_p, i, i, i, _D, _D, _D)
lmb_painter_destroy = _fn("lmb_painter_destroy", None, _V)
lmb_painter_fill_path = _fn("lmb_painter_fill_path", None, _V, _P, i, ctypes.c_uint)
lmb_painter_fill_gradient_path = _fn("lmb_painter_fill_gradient_path", None, _V, _P, i, ctypes.c_uint, ctypes.c_uint, _D, _D)
lmb_painter_stroke_path = _fn("lmb_painter_stroke_path", None, _V, _P, i, _D, ctypes.c_uint, i)
lmb_painter_fill_rounded_rect = _fn("lmb_painter_fill_rounded_rect", None, _V, _D, _D, _D, _D, _D, ctypes.c_uint)
lmb_painter_text = _fn("lmb_painter_text", _D, _V, ctypes.c_char_p, _D, _D, _D, ctypes.c_uint)
lmb_painter_text_width = _fn("lmb_painter_text_width", _D, ctypes.c_char_p, _D)
lmb_painter_stroke_text = _fn("lmb_painter_stroke_text", None, _V, ctypes.c_char_p, _D, _D, _D, _D, ctypes.c_uint)

# overlays
lmb_overlays_add = _fn("lmb_overlays_add", _V, B)
lmb_overlays_remove = _fn("lmb_overlays_remove", i, B, _V)
lmb_overlays_clear = _fn("lmb_overlays_clear", None, B)
lmb_overlays_count = _fn("lmb_overlays_count", i, B)
lmb_overlay_get_int = _fn("lmb_overlay_get_int", i, _V, i)
lmb_overlay_set_int = _fn("lmb_overlay_set_int", None, _V, i, i)
lmb_overlay_get_double = _fn("lmb_overlay_get_double", _D, _V, i)
lmb_overlay_set_double = _fn("lmb_overlay_set_double", None, _V, i, _D)
lmb_overlay_get_color = _fn("lmb_overlay_get_color", ctypes.c_uint, _V, i)
lmb_overlay_set_color = _fn("lmb_overlay_set_color", None, _V, i, ctypes.c_uint)
lmb_overlay_set_path = _fn("lmb_overlay_set_path", None, _V, _P, i)
lmb_overlay_set_text = _fn("lmb_overlay_set_text", None, _V, ctypes.c_char_p, _D, _D, _D)
lmb_overlay_set_image = _fn("lmb_overlay_set_image", None, _V, ctypes.c_char_p, i, i, i, _D, _D, _D, _D)
lmb_overlay_clear = _fn("lmb_overlay_clear", None, _V)
lmb_overlay_restart_blink = _fn("lmb_overlay_restart_blink", None, _V)
DRAW_OVERLAY_CALLBACK = ctypes.CFUNCTYPE(None, _V, _V, i, i)
lmb_box_set_draw_overlay_callback = _fn("lmb_box_set_draw_overlay_callback", None, B, DRAW_OVERLAY_CALLBACK, _V)
lmb_document_save = _fn("lmb_document_save", i, B, ctypes.c_char_p, i, i, i, ctypes.c_char_p, i)
lmb_document_load = _fn("lmb_document_load", i, B, ctypes.c_char_p, ctypes.c_char_p, i, ctypes.c_char_p, i)
lmb_document_load_description = _fn("lmb_document_load_description", i, B, ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p, i,
                                    ctypes.c_char_p, i)
lmb_document_description = _fn("lmb_document_description", i, B, ctypes.c_char_p, ctypes.c_char_p, i)
lmb_layer_set_name = _fn("lmb_layer_set_name", None, L, ctypes.c_char_p)
lmb_layer_has_error = _fn("lmb_layer_has_error", i, L)
lmb_layer_get_error = _fn("lmb_layer_get_error", i, L, ctypes.c_char_p, i)

lmb_text_settings_init = _fn("lmb_text_settings_init", None, ctypes.POINTER(TextSettingsC))
lmb_layer_set_text = _fn("lmb_layer_set_text", i, L, ctypes.POINTER(TextSettingsC))
lmb_layer_is_text = _fn("lmb_layer_is_text", i, L)
lmb_layer_get_text_settings = _fn("lmb_layer_get_text_settings", i, L, ctypes.POINTER(TextSettingsC))
lmb_layer_get_text = _fn("lmb_layer_get_text", i, L, ctypes.c_char_p, i)
lmb_layer_get_text_font_family = _fn("lmb_layer_get_text_font_family", i, L, ctypes.c_char_p, i)
lmb_layer_text_length = _fn("lmb_layer_text_length", i, L)
lmb_layer_text_caret = _fn("lmb_layer_text_caret", None, L, i, c_double_p, c_double_p, c_double_p, c_double_p)
lmb_layer_text_index_at = _fn("lmb_layer_text_index_at", i, L, d, d)
lmb_layer_text_range_rects = _fn("lmb_layer_text_range_rects", i, L, i, i, c_double_p, i)
lmb_layer_text_line_start = _fn("lmb_layer_text_line_start", i, L, i)
lmb_layer_text_line_end = _fn("lmb_layer_text_line_end", i, L, i)
lmb_font_families = _fn("lmb_font_families", i, ctypes.c_char_p, i)
lmb_box_text_input = _fn("lmb_box_text_input", i, B, ctypes.c_char_p)

lmb_layer_set_style_json = _fn("lmb_layer_set_style_json", i, L, ctypes.c_char_p, ctypes.POINTER(StylePatternC), i, ctypes.c_char_p, i)
lmb_layer_get_style_json = _fn("lmb_layer_get_style_json", i, L, ctypes.c_char_p, i)
lmb_layer_get_style_pattern = _fn("lmb_layer_get_style_pattern", i, L, i, ctypes.c_char_p, i, c_int_p, c_int_p)
lmb_layer_style_default_json = _fn("lmb_layer_style_default_json", i, ctypes.c_char_p, i)
lmb_layer_style_schema_json = _fn("lmb_layer_style_schema_json", i, ctypes.c_char_p, i)
lmb_document_get_global_light = _fn("lmb_document_get_global_light", None, B, c_double_p, c_double_p)
lmb_document_set_global_light = _fn("lmb_document_set_global_light", None, B, d, d)

lmb_layer_is_media = _fn("lmb_layer_is_media", i, L)
lmb_layer_is_hardware_decoded = _fn("lmb_layer_is_hardware_decoded", i, L)
lmb_layer_is_still_enhanced = _fn("lmb_layer_is_still_enhanced", i, L)
lmb_layer_get_media_duration = _fn("lmb_layer_get_media_duration", d, L)
lmb_layer_get_delay = _fn("lmb_layer_get_delay", d, L)
lmb_layer_set_delay = _fn("lmb_layer_set_delay", None, L, d)
lmb_layer_get_volume = _fn("lmb_layer_get_volume", d, L)
lmb_layer_set_volume = _fn("lmb_layer_set_volume", None, L, d)
lmb_layer_get_adjustment = _fn("lmb_layer_get_adjustment", d, L, i)
lmb_layer_set_adjustment = _fn("lmb_layer_set_adjustment", i, L, i, d)
lmb_layer_reset_adjustments = _fn("lmb_layer_reset_adjustments", None, L)
lmb_layer_adjustments_active = _fn("lmb_layer_adjustments_active", i, L)
ADJUST = {"enabled": 0, "brightness": 1, "contrast": 2, "gamma": 3, "saturation": 4, "hue": 5, "threshold": 6,
          "thresholdLevel": 7, "sharpen": 8, "sharpenRadius": 9, "grainVariance": 10,
          "denoiseLumaSpatial": 11, "denoiseLumaTemporal": 12, "denoiseChromaSpatial": 13, "denoiseChromaTemporal": 14,
          "antiFlicker": 15, "deblur": 16, "deblurRadius": 17, "motionDeblur": 18, "motionDeblurShutter": 19, "deblock": 20, "dering": 21, "deband": 22, "repairBlocks": 23, "shadows": 24, "highlights": 25, "shadowRadius": 26}
lmb_layer_get_rotation = _fn("lmb_layer_get_rotation", i, L)
lmb_layer_set_rotation = _fn("lmb_layer_set_rotation", i, L, i)
lmb_layer_get_transform = _fn("lmb_layer_get_transform", ctypes.c_double, L, i)
lmb_layer_set_transform = _fn("lmb_layer_set_transform", None, L, i, ctypes.c_double)
lmb_layer_reset_transform = _fn("lmb_layer_reset_transform", None, L)
lmb_layer_map_transform = _fn("lmb_layer_map_transform", None, L, i, ctypes.POINTER(ctypes.c_double), ctypes.POINTER(ctypes.c_double))
lmb_layer_transform_bounds = _fn("lmb_layer_transform_bounds", None, L, *([ctypes.POINTER(ctypes.c_double)] * 4))
lmb_playback_get_double = _fn("lmb_playback_get_double", d, B, i)
lmb_playback_set_double = _fn("lmb_playback_set_double", i, B, i, d)
lmb_still_event_info = _fn("lmb_still_event_info", i, B, ctypes.POINTER(ctypes.c_uint64), ctypes.POINTER(d), c_int_p, c_int_p, c_int_p, c_int_p)
lmb_still_event_copy_result = _fn("lmb_still_event_copy_result", i, B, ctypes.c_void_p, i, i, i)
lmb_still_event_set_result = _fn("lmb_still_event_set_result", i, B, ctypes.c_void_p, i, i, i)
lmb_playback_provide_still = _fn("lmb_playback_provide_still", i, B, ctypes.c_uint64, ctypes.c_void_p, i, i, i, i)
lmb_playback_get_int = _fn("lmb_playback_get_int", i, B, i)
lmb_playback_set_int = _fn("lmb_playback_set_int", i, B, i, i)
lmb_playback_do = _fn("lmb_playback_do", i, B, i)
lmb_playback_add_time_range = _fn("lmb_playback_add_time_range", i, B, d, d)
lmb_playback_remove_time_range = _fn("lmb_playback_remove_time_range", i, B, i)
lmb_playback_clear_time_ranges = _fn("lmb_playback_clear_time_ranges", None, B)
lmb_playback_time_range_count = _fn("lmb_playback_time_range_count", i, B)
lmb_playback_get_time_range = _fn("lmb_playback_get_time_range", i, B, i, ctypes.POINTER(d), ctypes.POINTER(d))
lmb_playback_set_time_range = _fn("lmb_playback_set_time_range", i, B, i, d, d)
MARKERS_INT = {"enabled": 0, "style": 1, "numbered": 2, "colorMode": 3, "modifiers": 4}
MARKERS_DOUBLE = {"size": 0, "lineWidth": 1}
lmb_markers_get_int = _fn("lmb_markers_get_int", i, B, i)
lmb_markers_set_int = _fn("lmb_markers_set_int", i, B, i, i)
lmb_markers_get_double = _fn("lmb_markers_get_double", d, B, i)
lmb_markers_set_double = _fn("lmb_markers_set_double", i, B, i, d)
lmb_markers_get_color = _fn("lmb_markers_get_color", u32, B)
lmb_markers_set_color = _fn("lmb_markers_set_color", i, B, u32)
lmb_markers_get_color_sequence = _fn("lmb_markers_get_color_sequence", i, B, ctypes.POINTER(u32), i)
lmb_markers_set_color_sequence = _fn("lmb_markers_set_color_sequence", i, B, ctypes.POINTER(u32), i)
lmb_markers_enter_mode = _fn("lmb_markers_enter_mode", None, B)
lmb_markers_exit_mode = _fn("lmb_markers_exit_mode", None, B)
lmb_markers_mode_active = _fn("lmb_markers_mode_active", i, B)
lmb_markers_add = _fn("lmb_markers_add", i, B, d, d)
lmb_markers_remove = _fn("lmb_markers_remove", i, B, i)
lmb_markers_remove_near = _fn("lmb_markers_remove_near", i, B, d, d, d)
lmb_markers_nearest = _fn("lmb_markers_nearest", i, B, d, d, d)
lmb_markers_remove_all = _fn("lmb_markers_remove_all", None, B)
lmb_markers_count = _fn("lmb_markers_count", i, B)
lmb_markers_get = _fn("lmb_markers_get", i, B, i, ctypes.POINTER(d), ctypes.POINTER(d))
lmb_markers_move = _fn("lmb_markers_move", i, B, i, d, d)
lmb_markers_color_of = _fn("lmb_markers_color_of", u32, B, i)
MINIMAP_INT = {"visible": 0, "corner": 1, "clickToJump": 2, "zoomSlider": 3, "autoHide": 4, "shown": 5}
MINIMAP_DOUBLE = {"size": 0, "opacity": 1}
lmb_minimap_get_int = _fn("lmb_minimap_get_int", i, B, i)
lmb_minimap_set_int = _fn("lmb_minimap_set_int", i, B, i, i)
lmb_minimap_get_double = _fn("lmb_minimap_get_double", d, B, i)
lmb_minimap_set_double = _fn("lmb_minimap_set_double", i, B, i, d)
HOTKEYS_INT = {"enabled": 0, "windowWide": 1}
HOTKEYS_DOUBLE = {"panStep": 0, "seekStep": 1, "volumeStep": 2}
IP = ctypes.POINTER(i)
lmb_hotkeys_get_int = _fn("lmb_hotkeys_get_int", i, B, i)
lmb_hotkeys_set_int = _fn("lmb_hotkeys_set_int", i, B, i, i)
lmb_hotkeys_get_double = _fn("lmb_hotkeys_get_double", d, B, i)
lmb_hotkeys_set_double = _fn("lmb_hotkeys_set_double", i, B, i, d)
lmb_hotkeys_get = _fn("lmb_hotkeys_get", i, B, i, IP, IP, i)
lmb_hotkeys_set = _fn("lmb_hotkeys_set", i, B, i, IP, IP, i)
lmb_hotkeys_action_for = _fn("lmb_hotkeys_action_for", i, B, i, i)
lmb_hotkeys_reset = _fn("lmb_hotkeys_reset", None, B)
lmb_hotkeys_clear = _fn("lmb_hotkeys_clear", None, B)
lmb_hotkeys_trigger = _fn("lmb_hotkeys_trigger", i, B, i)
lmb_hotkeys_conflict_count = _fn("lmb_hotkeys_conflict_count", i, B)
lmb_hotkeys_get_conflict = _fn("lmb_hotkeys_get_conflict", i, B, i, IP, IP, IP, i)
DOCK_INT = {"enabled": 0, "mode": 1, "role": 2, "shown": 3}
DOCK_DOUBLE = {"size": 0, "revealZone": 1, "hideDelay": 2, "slideTime": 3, "progress": 4}
DP = ctypes.POINTER(d)
lmb_dock_get_int = _fn("lmb_dock_get_int", i, B, i, i)
lmb_dock_set_int = _fn("lmb_dock_set_int", i, B, i, i, i)
lmb_dock_get_double = _fn("lmb_dock_get_double", d, B, i, i)
lmb_dock_set_double = _fn("lmb_dock_set_double", i, B, i, i, d)
lmb_dock_geometry = _fn("lmb_dock_geometry", i, B, i, DP, DP, DP, DP)
lmb_dock_show = _fn("lmb_dock_show", None, B, i)
lmb_dock_hide = _fn("lmb_dock_hide", None, B, i)
lmb_dock_toggle = _fn("lmb_dock_toggle", None, B, i)
lmb_docks_hide_all = _fn("lmb_docks_hide_all", None, B)
lmb_docks_get_all_hidden = _fn("lmb_docks_get_all_hidden", i, B)
lmb_docks_set_all_hidden = _fn("lmb_docks_set_all_hidden", None, B, i)
lmb_docks_toggle_all = _fn("lmb_docks_toggle_all", None, B)
lmb_docks_free_area = _fn("lmb_docks_free_area", None, B, DP, DP, DP, DP)
lmb_box_dock_hover = _fn("lmb_box_dock_hover", None, B, i, i)
lmb_box_dock_focus = _fn("lmb_box_dock_focus", None, B, i, i)
SYNC_INT = {"zoom": 0, "pan": 1, "markers": 2, "mode": 3}
lmb_sync_get_int = _fn("lmb_sync_get_int", i, B, i)
lmb_sync_set_int = _fn("lmb_sync_set_int", i, B, i, i)
lmb_box_sync_with = _fn("lmb_box_sync_with", None, B, B)
lmb_box_unsync = _fn("lmb_box_unsync", None, B)
lmb_box_synced_count = _fn("lmb_box_synced_count", i, B)
lmb_box_synced_box = _fn("lmb_box_synced_box", B, B, i)
lmb_box_tick = _fn("lmb_box_tick", None, B)
lmb_box_needs_tick = _fn("lmb_box_needs_tick", i, B)

lmb_box_set_event_callback = _fn("lmb_box_set_event_callback", None, B, EVENT_CALLBACK, ctypes.c_void_p)

if lmb_c_api_version() != C_API_VERSION:
    raise ImportError(f"LoupeMediaBox C API version mismatch: library {lmb_c_api_version()}, Python {C_API_VERSION}")


def get_string(fn, handle):
    """Calls a C string getter twice: once for the length, once for the data."""
    n = fn(handle, None, 0)
    buf = ctypes.create_string_buffer(n + 1)
    fn(handle, buf, n + 1)
    return buf.value.decode("utf-8", errors="replace")


def size_pair(fn, handle):
    w, h = ctypes.c_int(), ctypes.c_int()
    fn(handle, ctypes.byref(w), ctypes.byref(h))
    return w.value, h.value
