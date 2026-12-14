/*
 * C API of the LoupeMediaBox core.
 *
 * A stable ABI for other languages and compilers: Python (ctypes), MSVC hosts
 * linking a MinGW build, etc. Plain C, opaque handles, no exceptions cross
 * this boundary. Strings are UTF-8. Pixel buffers are BGRA8 premultiplied.
 *
 * Functions returning int use 0 = success / false, -1 = error, unless noted.
 * Single-threaded: use one box from one thread.
 */
#ifndef LMB_C_API_H
#define LMB_C_API_H

#include <stddef.h>
#include <stdint.h>

#include "lmb/export.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LMB_C_API_VERSION 2

typedef struct lmb_box lmb_box;
typedef struct lmb_layer lmb_layer; /* valid until the layer is removed */

/* ---- enums (values match the C++ enums) --------------------------------- */
enum { LMB_MOD_NONE = 0, LMB_MOD_SHIFT = 1, LMB_MOD_CTRL = 2, LMB_MOD_ALT = 4, LMB_MOD_ALTGR = 8 };
enum { LMB_BUTTON_NONE = 0, LMB_BUTTON_LEFT, LMB_BUTTON_RIGHT, LMB_BUTTON_MIDDLE, LMB_BUTTON_X1, LMB_BUTTON_X2 };
enum { LMB_CURSOR_ARROW = 0, LMB_CURSOR_OPEN_HAND, LMB_CURSOR_CLOSED_HAND, LMB_CURSOR_ZOOM_IN, LMB_CURSOR_CROSSHAIR, LMB_CURSOR_HIDDEN };
enum { LMB_PAN_AXIS_BOTH = 0, LMB_PAN_AXIS_HORIZONTAL_ONLY, LMB_PAN_AXIS_VERTICAL_ONLY };
enum { LMB_INTERPOLATION_AUTO = 0, LMB_INTERPOLATION_NEAREST, LMB_INTERPOLATION_BILINEAR };
enum { LMB_TRANSPARENCY_CHECKERBOARD = 0, LMB_TRANSPARENCY_SOLID_COLOR };
/* lmb::HardwareDecoding (LMB_BOX_HARDWARE_DECODING) */
enum {
    LMB_HWDEC_OFF = 0,
    LMB_HWDEC_AUTO,
    LMB_HWDEC_CUDA,
    LMB_HWDEC_VAAPI,
    LMB_HWDEC_VDPAU,
    LMB_HWDEC_D3D11VA,
    LMB_HWDEC_DXVA2
};

/* ---- general ------------------------------------------------------------- */
LMB_API const char* lmb_version(void);
/* The FFmpeg version in use, "" when FFmpeg was not found. Returns the length. */
LMB_API int lmb_ffmpeg_version(char* buf, int buf_size);
LMB_API int lmb_c_api_version(void);

/* ---- image loaders (lmb/image_loader.h), process-wide -------------------- */
/* A host decoder for a still image format. The registry asks the host's loaders
 * first (the last registered first), then the built-in ones ("PNG", "JPEG",
 * "GIF", "WebP", "TIFF", "BMP", "EPS", "PSD", "PDF", "HEIF", "QOI", "PNM", "ICO", "SVG", "TGA").
 * Callbacks may come from any thread and must not keep the data pointer.
 * probe: 1 when the data (at least the first 64 KB of a file) is this format.
 * load: decode all of it into the sink (lmb_image_sink_set_pixels), 1 = ok;
 * on failure return 0 (optionally with lmb_image_sink_set_error). */
typedef struct lmb_image_sink lmb_image_sink;
typedef int (*lmb_image_loader_probe)(void* user_data, const uint8_t* data, size_t size);
typedef int (*lmb_image_loader_load)(void* user_data, const uint8_t* data, size_t size, lmb_image_sink* sink);
typedef enum lmb_pixel_format {
    LMB_PIXELS_BGRA_PREMULTIPLIED = 0, /* the library's own format */
    LMB_PIXELS_RGBA = 1                /* straight (non-premultiplied) RGBA, e.g. from Pillow */
} lmb_pixel_format;
/* Copies the pixels (stride in bytes). 1 = ok, 0 = bad size or format. */
LMB_API int lmb_image_sink_set_pixels(lmb_image_sink* sink, const uint8_t* pixels, int width, int height, int stride,
                                      int format);
/* Animations: one call per frame (composed, all of the same size) with how long it
 * shows; two or more frames make a layer play them on the timeline. 1 = ok. */
LMB_API int lmb_image_sink_add_frame(lmb_image_sink* sink, const uint8_t* pixels, int width, int height, int stride,
                                     int format, int duration_ms);
LMB_API void lmb_image_sink_set_error(lmb_image_sink* sink, const char* message);
/* name: unique ("AVIF"; the same name replaces, also a built-in loader);
 * extensions: ".avif;.avifs" (a file with one of them counts as an image even
 * when probe can't tell from its first 64 KB), may be NULL. 1 = ok. */
LMB_API int lmb_register_image_loader(const char* name, const char* extensions, lmb_image_loader_probe probe,
                                      lmb_image_loader_load load, void* user_data);
/* The same for documents with pages: page_count gives how many (>= 1), load_page decodes one
 * (0-based) into the sink like load (layer.loadPage, Layer::pageCount). 1 = ok. */
typedef int (*lmb_image_loader_page_count)(void* user_data, const uint8_t* data, size_t size);
typedef int (*lmb_image_loader_load_page)(void* user_data, const uint8_t* data, size_t size, int page, lmb_image_sink* sink);
LMB_API int lmb_register_paged_image_loader(const char* name, const char* extensions, lmb_image_loader_probe probe,
                                            lmb_image_loader_load load, lmb_image_loader_page_count page_count,
                                            lmb_image_loader_load_page load_page, void* user_data);
LMB_API int lmb_unregister_image_loader(const char* name); /* 1 = removed (also a built-in one) */
LMB_API int lmb_image_loader_count(void);
/* The name of the index-th loader in the order they are asked; returns the length. */
LMB_API int lmb_image_loader_name(int index, char* buf, int buf_size);
LMB_API void lmb_reset_image_loaders(void); /* the built-in loaders only */

/* Decodes an image file (path in UTF-8, first frame) through the loaders: premultiplied BGRA,
 * rows of width * 4 bytes. NULL (+ error) on failure; free it with lmb_image_free. */
typedef struct lmb_image lmb_image;
LMB_API lmb_image* lmb_image_load(const char* path, char* error, int error_size);
LMB_API int lmb_image_width(const lmb_image* image);
LMB_API int lmb_image_height(const lmb_image* image);
LMB_API const uint8_t* lmb_image_data(const lmb_image* image);
LMB_API void lmb_image_free(lmb_image* image);

/* Limits for decoding files (process-wide): pixels of one picture (frame, layer, page) and of
 * one file's layers or animation frames together. Values are clamped (1 <= max_pixels <= 2^28,
 * max_total_pixels >= max_pixels). Lower them for files from untrusted sources. */
LMB_API void lmb_set_decode_limits(int64_t max_pixels, int64_t max_total_pixels);
LMB_API void lmb_get_decode_limits(int64_t* max_pixels, int64_t* max_total_pixels);

LMB_API lmb_box* lmb_box_create(void);
LMB_API void lmb_box_destroy(lmb_box* box);

/* ---- zoom properties (box.zoom.*) ----------------------------------------- */
typedef enum lmb_pan_limit {
    LMB_PAN_LIMIT_NONE = 0,  /* anywhere */
    LMB_PAN_LIMIT_VISIBLE,   /* at least LMB_ZOOM_PAN_LIMIT_MARGIN pixels stay in view */
    LMB_PAN_LIMIT_CONTAIN,   /* a larger image covers the view, a smaller one stays inside */
    LMB_PAN_LIMIT_CENTER     /* like CONTAIN, a smaller image centered */
} lmb_pan_limit;
typedef enum lmb_downscale_filter {
    LMB_DOWNSCALE_MIPMAP = 0,   /* the mipmap level just above the factor, bilinear (default) */
    LMB_DOWNSCALE_TRILINEAR,    /* the two levels around the factor blended */
    LMB_DOWNSCALE_LANCZOS       /* Lanczos-3 from the level above */
} lmb_downscale_filter;
typedef enum lmb_zoom_double_prop {
    LMB_ZOOM_FACTOR = 0,
    LMB_ZOOM_OFFSET_X,
    LMB_ZOOM_OFFSET_Y,
    LMB_ZOOM_MIN_FACTOR,
    LMB_ZOOM_MAX_FACTOR,
    LMB_ZOOM_STEP,
    LMB_ZOOM_PAN_LIMIT_MARGIN    /* device pixels kept in view with LMB_PAN_LIMIT_VISIBLE, default 32 */
} lmb_zoom_double_prop;

typedef enum lmb_zoom_int_prop {
    LMB_ZOOM_ZOOM_LOCKED = 0,  /* 0/1 */
    LMB_ZOOM_PAN_LOCKED,       /* 0/1 */
    LMB_ZOOM_PAN_AXIS,         /* LMB_PAN_AXIS_* */
    LMB_ZOOM_WHEEL_MODIFIERS,  /* LMB_MOD_* flags */
    LMB_ZOOM_PAN_MODIFIERS,    /* LMB_MOD_* flags */
    LMB_ZOOM_PAN_BUTTON,       /* LMB_BUTTON_* */
    LMB_ZOOM_INTERPOLATION,    /* LMB_INTERPOLATION_* */
    LMB_ZOOM_FIT_ON_LOAD,      /* 0/1 */
    LMB_ZOOM_ZOOM_MODE,        /* 0/1, setting it enters/exits zoom mode */
    LMB_ZOOM_PAN_MODE,         /* 0/1, setting it enters/exits pan mode */
    LMB_ZOOM_ENHANCED_UPSCALING, /* 0/1, default 1 */
    LMB_ZOOM_AUTO_FIT,           /* 0/1, default 0: stay fitted on resizes until zoomed/panned otherwise */
    LMB_ZOOM_DOWNSCALE_FILTER,   /* LMB_DOWNSCALE_*: below 100 % (not with nearest interpolation) */
    LMB_ZOOM_PAN_LIMIT           /* LMB_PAN_LIMIT_*: how far the image may leave the view, default NONE */
} lmb_zoom_int_prop;

LMB_API double lmb_zoom_get_double(const lmb_box* box, int prop);
LMB_API int lmb_zoom_set_double(lmb_box* box, int prop, double value);
LMB_API int lmb_zoom_get_int(const lmb_box* box, int prop);
LMB_API int lmb_zoom_set_int(lmb_box* box, int prop, int value);

typedef enum lmb_zoom_action {
    LMB_ZOOM_IN = 0,
    LMB_ZOOM_OUT,
    LMB_ZOOM_ORIGINAL,
    LMB_ZOOM_FIT,
    LMB_ZOOM_FILL
} lmb_zoom_action;

LMB_API int lmb_zoom_do(lmb_box* box, int action);
LMB_API void lmb_zoom_zoom_to(lmb_box* box, double factor);
LMB_API void lmb_zoom_zoom_at(lmb_box* box, double x, double y, double factor);
LMB_API void lmb_zoom_pan_by(lmb_box* box, double dx, double dy);
LMB_API void lmb_zoom_center_on(lmb_box* box, double image_x, double image_y);
LMB_API void lmb_zoom_widget_to_image(const lmb_box* box, double x, double y, double* image_x, double* image_y);
LMB_API void lmb_zoom_image_to_widget(const lmb_box* box, double image_x, double image_y, double* x, double* y);
LMB_API void lmb_zoom_visible_image_rect(const lmb_box* box, double* x, double* y, double* width, double* height);

/* ---- display properties (box.*) -------------------------------------------- */
typedef enum lmb_box_color_prop {
    LMB_BOX_BACKGROUND_COLOR = 0,
    LMB_BOX_TRANSPARENCY_COLOR,
    LMB_BOX_CHECKER_COLOR1,
    LMB_BOX_CHECKER_COLOR2
} lmb_box_color_prop;

typedef enum lmb_box_int_prop {
    LMB_BOX_TRANSPARENCY_BACKGROUND = 0, /* LMB_TRANSPARENCY_* */
    LMB_BOX_CHECKER_SIZE,
    LMB_BOX_SHOW_MESSAGES,               /* 0/1 */
    LMB_BOX_FULLSCREEN,                  /* 0/1; the adapter shows the box fullscreen */
    LMB_BOX_ALLOW_FULLSCREEN,            /* 0/1; the built-in controls offer fullscreen */
    LMB_BOX_HARDWARE_DECODING,           /* LMB_HWDEC_*, default OFF (GPU memory!); also switches loaded videos */
    LMB_BOX_FULLSCREEN_SCREEN,           /* monitor for fullscreen: -1 = the box's (default), n = the adapter's n-th */
    LMB_BOX_DOUBLE_CLICK_ACTION,         /* 0 none (a second press), 1 fit, 2 fullscreen */
    LMB_BOX_FULLSCREEN_HIDE_CURSOR,      /* 0/1, default 1: no cursor while it rests in fullscreen */
    LMB_BOX_FULLSCREEN_MENU_ON_ALT,      /* 0/1, default 1: Alt alone -> LMB_EVENT_FULLSCREEN_MENU_REQUEST */
    LMB_BOX_PARTIAL_RENDERING            /* 0/1, default 1: after pixel edits only their part of the view again */
} lmb_box_int_prop;

/* Colors as 0xAARRGGBB (straight alpha). */
LMB_API uint32_t lmb_box_get_color(const lmb_box* box, int prop);
LMB_API int lmb_box_set_color(lmb_box* box, int prop, uint32_t argb);
LMB_API int lmb_box_get_int(const lmb_box* box, int prop);
LMB_API int lmb_box_set_int(lmb_box* box, int prop, int value);

/* ---- adapter interface ------------------------------------------------------ */
LMB_API void lmb_box_set_viewport_size(lmb_box* box, int width, int height);
LMB_API void lmb_box_get_viewport_size(const lmb_box* box, int* width, int* height);
/* Physical pixels per logical pixel (HiDPI); scales the built-in control panel. */
LMB_API void lmb_box_set_device_pixel_ratio(lmb_box* box, double ratio);
LMB_API double lmb_box_get_device_pixel_ratio(const lmb_box* box);
LMB_API void lmb_box_get_content_size(const lmb_box* box, int* width, int* height);

/* Return 1 when the core used the event. */
LMB_API int lmb_box_mouse_press(lmb_box* box, double x, double y, int button, int modifiers);
LMB_API int lmb_box_mouse_move(lmb_box* box, double x, double y, int modifiers);
LMB_API int lmb_box_mouse_release(lmb_box* box, double x, double y, int button, int modifiers);
LMB_API int lmb_box_wheel(lmb_box* box, double x, double y, double delta_notches, int modifiers);
/* the second press of a double click (instead of lmb_box_mouse_press for it) */
LMB_API int lmb_box_mouse_double_click(lmb_box* box, double x, double y, int button, int modifiers);
LMB_API void lmb_box_mouse_leave(lmb_box* box);

/* Keyboard. Key codes are lmb::Key: 'A'..'Z', '0'..'9', ' ', '+', ',', '-', '.'
   as ASCII, the others below. Shift+Tab = LMB_KEY_TAB with LMB_MOD_SHIFT. */
enum {
    LMB_KEY_ESCAPE = 256, LMB_KEY_TAB, LMB_KEY_BACKSPACE, LMB_KEY_ENTER, LMB_KEY_INSERT, LMB_KEY_DELETE, LMB_KEY_PAUSE,
    LMB_KEY_HOME, LMB_KEY_END, LMB_KEY_LEFT, LMB_KEY_UP, LMB_KEY_RIGHT, LMB_KEY_DOWN, LMB_KEY_PAGE_UP, LMB_KEY_PAGE_DOWN,
    LMB_KEY_ALT, /* the Alt key itself (press + release: LMB_EVENT_FULLSCREEN_MENU_REQUEST in fullscreen) */
    LMB_KEY_F1 = 300, /* .. LMB_KEY_F1 + 11 = F12 */
    LMB_KEY_MEDIA_PLAY_PAUSE = 400, LMB_KEY_MEDIA_STOP, LMB_KEY_MEDIA_NEXT, LMB_KEY_MEDIA_PREVIOUS,
    LMB_KEY_VOLUME_UP, LMB_KEY_VOLUME_DOWN, LMB_KEY_VOLUME_MUTE
};
enum { LMB_FOCUS_OTHER = 0, LMB_FOCUS_TAB, LMB_FOCUS_BACKTAB, LMB_FOCUS_MOUSE };
/* 1 when the core used the key; for Tab, 0 means: move the focus to the next widget. */
LMB_API int lmb_box_key_press(lmb_box* box, int key, int modifiers, int auto_repeat);
LMB_API int lmb_box_key_release(lmb_box* box, int key, int modifiers, int auto_repeat);
LMB_API int lmb_box_wants_key(const lmb_box* box, int key, int modifiers); /* would lmb_box_key_press use it? */
/* Typed text from the toolkit's text input (UTF-8; control characters are dropped):
 * LMB_EVENT_EDIT_TEXT while LMB_EDITING_TEXT_INPUT is on. 1 when used. */
LMB_API int lmb_box_text_input(lmb_box* box, const char* utf8);
LMB_API void lmb_box_focus_in(lmb_box* box, int reason);
LMB_API void lmb_box_focus_out(lmb_box* box);
LMB_API int lmb_box_cursor(const lmb_box* box);

/* Messages to draw on top of the view (see StatusMessage in C++). */
LMB_API int lmb_box_message_count(const lmb_box* box);
LMB_API int lmb_box_get_message(const lmb_box* box, int index, char* buf, int buf_size);

/* Draws the view into a BGRA8 premultiplied buffer (stride in bytes). */
LMB_API int lmb_box_render(const lmb_box* box, uint8_t* data, int width, int height, int stride);
/* The same as packed 8-bit RGB (3 bytes per pixel, the view is opaque), for toolkits
 * that take RGB or PPM data (Tkinter's PhotoImage). */
LMB_API int lmb_box_render_rgb(const lmb_box* box, uint8_t* rgb, int width, int height, int stride);
/* All visible layers at 100 %, without background. Buffer size = content size. */
LMB_API int lmb_box_render_composite(const lmb_box* box, uint8_t* data, int width, int height, int stride);
/* Saves the composite as PNG. On failure writes a message to `error`. */
LMB_API int lmb_box_save_png(const lmb_box* box, const char* path, char* error, int error_size);
/* Saves the composite, format from the file extension (.png, .bmp). */
LMB_API int lmb_box_save(const lmb_box* box, const char* path, char* error, int error_size);
/* The same; with_adjustments = 0 leaves out the layers' adjustments (the rotation stays). */
LMB_API int lmb_box_save_ex(const lmb_box* box, const char* path, int with_adjustments, char* error, int error_size);
/* box.saveAnimation: the timeline from start to end (seconds, end < 0: the end) as an animation,
   the format from the extension (.gif, .webp, .png = APNG); frame_rate 0 = automatic; loops 0 =
   forever, -1 = once, n = n repeats; colors 2..256 and dither: GIF only. 0 or -1 + error. */
LMB_API int lmb_box_save_animation(const lmb_box* box, const char* path, double start, double end, double frame_rate, int loops,
                                   int colors, int dither, char* error, int error_size);

/* ---- layer stacks ------------------------------------------------------------- */
/* A stack is box.layers (group = NULL) or the children of a group layer.
 * Index 0 is the bottom layer. Indexes in events are positions within the
 * layer's own stack. */
LMB_API int lmb_stack_count(const lmb_box* box, const lmb_layer* group);
LMB_API lmb_layer* lmb_stack_at(lmb_box* box, lmb_layer* group, int index);
/* as_group: 1 creates a group. name may be NULL. NULL on a bad index/stack. */
LMB_API lmb_layer* lmb_stack_insert(lmb_box* box, lmb_layer* group, int index, int as_group, const char* name);
/* layers.addLayered: a PSD's layer tree as a group on top (other files: an image layer).
   NULL with a message in `error` on failure; `warnings` (may be NULL): what was left out,
   one per line. */
LMB_API lmb_layer* lmb_stack_add_layered(lmb_box* box, lmb_layer* group, const char* path, char* error, int error_size, char* warnings,
                                         int warnings_size);
LMB_API int lmb_stack_remove(lmb_box* box, lmb_layer* group, int index);       /* 0 done, 1 canceled, -1 bad index */
LMB_API int lmb_stack_move(lmb_box* box, lmb_layer* group, int from, int to);  /* 0 done, 1 canceled, -1 bad index */
LMB_API lmb_layer* lmb_stack_find(lmb_box* box, lmb_layer* group, const char* path); /* "Group/Sub/Name" */

/* ---- tree ---------------------------------------------------------------------- */
enum { LMB_SCOPE_GLOBAL = 0, LMB_SCOPE_WITHIN_GROUP, LMB_SCOPE_BELOW_ONLY };
LMB_API int lmb_layer_is_group(const lmb_layer* layer);
LMB_API lmb_layer* lmb_layer_parent(const lmb_layer* layer); /* NULL at the top level */
LMB_API int lmb_layer_get_path(const lmb_layer* layer, char* buf, int buf_size);
/* Moves into `group` (NULL: box.layers) at index (clamped): 0 done, 1 canceled/rejected, -1 error. */
LMB_API int lmb_layer_move_to(lmb_box* box, lmb_layer* layer, lmb_layer* group, int index);
LMB_API int lmb_layer_get_blend_scope(const lmb_layer* layer);
LMB_API int lmb_layer_set_blend_scope(lmb_layer* layer, int scope);

/* ---- masks (layers and groups) ------------------------------------------------- */
/* Pixel mask from a BGRA8 premultiplied image (brightness x alpha = visibility). 1 = ok. */
LMB_API int lmb_layer_set_mask(lmb_layer* layer, const uint8_t* data, int width, int height, int stride);
LMB_API void lmb_layer_clear_mask(lmb_layer* layer);
LMB_API int lmb_layer_has_mask(const lmb_layer* layer);
/* Vector mask: commands with their coordinates in order (x, y pairs):
 * MOVE/LINE 2 numbers, QUAD 4 (control, end), CUBIC 6 (c1, c2, end), CLOSE 0. 1 = ok. */
enum { LMB_PATH_MOVE = 0, LMB_PATH_LINE, LMB_PATH_QUAD, LMB_PATH_CUBIC, LMB_PATH_CLOSE };
enum { LMB_FILL_NONZERO = 0, LMB_FILL_EVENODD };
LMB_API int lmb_layer_set_vector_mask(lmb_layer* layer, const int* commands, int command_count, const double* coords,
                                      int coord_count, int fill_rule);
LMB_API void lmb_layer_clear_vector_mask(lmb_layer* layer);
LMB_API int lmb_layer_has_vector_mask(const lmb_layer* layer);
LMB_API int lmb_layer_get_mask_enabled(const lmb_layer* layer);
LMB_API void lmb_layer_set_mask_enabled(lmb_layer* layer, int enabled);
LMB_API int lmb_layer_get_mask_inverted(const lmb_layer* layer);
LMB_API void lmb_layer_set_mask_inverted(lmb_layer* layer, int inverted);

/* ---- tags ------------------------------------------------------------------------ */
LMB_API int lmb_layer_add_tag(lmb_layer* layer, const char* tag);    /* 1 added, 0 already there */
LMB_API int lmb_layer_remove_tag(lmb_layer* layer, const char* tag); /* 1 removed, 0 not there */
LMB_API int lmb_layer_has_tag(const lmb_layer* layer, const char* tag);
LMB_API int lmb_layer_tag_count(const lmb_layer* layer);
LMB_API int lmb_layer_get_tag(const lmb_layer* layer, int index, char* buf, int buf_size);
/* Layers below `group` (NULL: everything) with the tag; writes up to `max` handles, returns the total. */
LMB_API int lmb_stack_find_by_tag(lmb_box* box, lmb_layer* group, const char* tag, lmb_layer** out, int max);

/* Saves one layer or group composed at 100 % (format from the extension). 0 = ok. */
LMB_API int lmb_layer_save(const lmb_layer* layer, const char* path, char* error, int error_size);
LMB_API int lmb_layer_save_ex(const lmb_layer* layer, const char* path, int with_adjustments, char* error, int error_size);

/* ---- layers (box.layers shortcuts) --------------------------------------------- */
LMB_API int lmb_layers_count(const lmb_box* box);
LMB_API lmb_layer* lmb_layers_add(lmb_box* box);
LMB_API lmb_layer* lmb_layers_add_group(lmb_box* box, const char* name);
LMB_API lmb_layer* lmb_layers_find(lmb_box* box, const char* path);
LMB_API lmb_layer* lmb_layers_insert(lmb_box* box, int index);   /* NULL on a bad index */
LMB_API lmb_layer* lmb_layers_at(lmb_box* box, int index);       /* NULL on a bad index */
LMB_API int lmb_layers_index_of(const lmb_box* box, const lmb_layer* layer); /* -1 if not found */
/* remove/move: 0 = done, 1 = canceled by an onBefore* handler, -1 = bad index */
LMB_API int lmb_layers_remove(lmb_box* box, int index);
LMB_API int lmb_layers_move(lmb_box* box, int from, int to);
LMB_API void lmb_layers_clear(lmb_box* box);

/* Return 1 on success, 0 on failure (see lmb_layer_get_error) or when the
 * load was canceled by LMB_EVENT_BEFORE_MEDIA_LOAD. */
LMB_API int lmb_layer_load(lmb_layer* layer, const char* path);
/* Pages (PDF/AI via Ghostscript, multi-page TIFF): 0-based; 1 on success. */
LMB_API int lmb_layer_load_page(lmb_layer* layer, const char* path, int page);
LMB_API int lmb_layer_page(const lmb_layer* layer);
/* How many pages a file has (1 for other images; 0: unreadable / a PDF without Ghostscript). */
LMB_API int lmb_page_count(const char* path);
/* An image, video or audio file in memory (copied; video/audio through a temporary file the layer keeps). */
LMB_API int lmb_layer_load_from_memory(lmb_layer* layer, const void* data, size_t size);
LMB_API int lmb_layer_set_image(lmb_layer* layer, const uint8_t* data, int width, int height, int stride);
LMB_API void lmb_layer_clear_image(lmb_layer* layer);
LMB_API void lmb_layer_get_size(const lmb_layer* layer, int* width, int* height);
/* The size of the decoded pixels (lmb_layer_copy_image): unturned, and for a video playing
 * zoomed out reduced to the view's level (lmb_layer_get_size stays the full, turned size). */
LMB_API void lmb_layer_get_image_size(const lmb_layer* layer, int* width, int* height);
/* Copies the layer image (BGRA8 premultiplied); the buffer must match the size. */
LMB_API int lmb_layer_copy_image(const lmb_layer* layer, uint8_t* data, int width, int height, int stride);

LMB_API int lmb_layer_get_visible(const lmb_layer* layer);
LMB_API void lmb_layer_set_visible(lmb_layer* layer, int visible);
LMB_API double lmb_layer_get_opacity(const lmb_layer* layer);
LMB_API void lmb_layer_set_opacity(lmb_layer* layer, double opacity);
/* Blend mode: the values of lmb::BlendMode (0 = Normal, 1 = Multiply, ... 19 = Divide). */
LMB_API int lmb_layer_get_blend_mode(const lmb_layer* layer);
LMB_API int lmb_layer_set_blend_mode(lmb_layer* layer, int mode);
/* String getters copy into buf (NUL-terminated, truncated if needed) and
 * return the full length in bytes; call with buf = NULL to ask for it. */
LMB_API int lmb_layer_get_name(const lmb_layer* layer, char* buf, int buf_size);
LMB_API void lmb_layer_set_name(lmb_layer* layer, const char* name);
/* ---- text layers (lmb/text.h) ---- */
enum { LMB_TEXT_ALIGN_LEFT = 0, LMB_TEXT_ALIGN_CENTER, LMB_TEXT_ALIGN_RIGHT };
typedef struct lmb_text_settings {
    const char* text;        /* UTF-8, '\n' starts a line (set: required; get: NULL, use lmb_layer_get_text) */
    const char* font_family; /* a CSS family list (set: NULL = "sans-serif"; get: NULL, use lmb_layer_get_text_font_family) */
    double size;             /* image pixels */
    int weight;              /* 100..900 */
    int italic, underline;   /* 0/1 */
    uint32_t color;          /* 0xAARRGGBB */
    int align;               /* LMB_TEXT_ALIGN_* */
    double line_height;      /* multiples of size */
    double letter_spacing;   /* pixels */
    double box_width;        /* > 0: wrap at this width */
    uint32_t stroke_color;   /* 0xAARRGGBB */
    double stroke_width;     /* 0: no outline */
} lmb_text_settings;
LMB_API void lmb_text_settings_init(lmb_text_settings* settings); /* the defaults (text "") */
LMB_API int lmb_layer_set_text(lmb_layer* layer, const lmb_text_settings* settings); /* 1: done (0 for groups) */
LMB_API int lmb_layer_is_text(const lmb_layer* layer);
LMB_API int lmb_layer_get_text_settings(const lmb_layer* layer, lmb_text_settings* out); /* 0: not a text layer (out: the defaults) */
LMB_API int lmb_layer_get_text(const lmb_layer* layer, char* buf, int buf_size);
LMB_API int lmb_layer_get_text_font_family(const lmb_layer* layer, char* buf, int buf_size);
/* The caret geometry in layer pixels as shown; indexes are code points (0..length). */
LMB_API int lmb_layer_text_length(const lmb_layer* layer);
LMB_API void lmb_layer_text_caret(const lmb_layer* layer, int index, double* x, double* y, double* width, double* height);
LMB_API int lmb_layer_text_index_at(const lmb_layer* layer, double x, double y);
/* x, y, width, height per rectangle into rects (4 doubles each, up to max_rects); returns how many there are */
LMB_API int lmb_layer_text_range_rects(const lmb_layer* layer, int from, int to, double* rects, int max_rects);
LMB_API int lmb_layer_text_line_start(const lmb_layer* layer, int index);
LMB_API int lmb_layer_text_line_end(const lmb_layer* layer, int index);
/* The installed font families, one per line ('\n' between them). */
LMB_API int lmb_font_families(char* buf, int buf_size);

/* ---- layer styles (lmb/layer_style.h): Photoshop's layer effects as JSON ----
 * The JSON of lmb::layerStyleToJson (the .lmb "style" object): {"dropShadow": {"enabled": true, ...}, ...,
 * "moreDropShadows": [{...}, ...] (more of a kind, drawn above the first)};
 * missing fields keep their defaults. Pattern fills name {"pattern": index} into `patterns`, or a built-in
 * pattern by name ({"pattern": "Bricks"}, the schema's pattern fields list them), or null (none). */
typedef struct lmb_style_pattern {
    const uint8_t* data; /* premultiplied BGRA */
    int width, height, stride;
} lmb_style_pattern;
/* 1: done; 0: invalid JSON (error gets the message) or a group */
LMB_API int lmb_layer_set_style_json(lmb_layer* layer, const char* json, const lmb_style_pattern* patterns, int pattern_count,
                                     char* error, int error_size);
LMB_API int lmb_layer_get_style_json(const lmb_layer* layer, char* buf, int buf_size);
/* pattern `index` of the style's JSON: its size (data NULL), or copied into data; 0: none */
LMB_API int lmb_layer_get_style_pattern(const lmb_layer* layer, int index, uint8_t* data, int stride, int* width, int* height);
LMB_API int lmb_layer_style_default_json(char* buf, int buf_size); /* a LayerStyle with every default */
/* for dialogs: {"sections": [{"key", "label", "fields": [{"key", "type", "label", "min", "max", "step", "options"}]}],
 * "contours": {name: points}, "gradients": {name: stops}} (lmb::layerStyleSchemaJson) */
LMB_API int lmb_layer_style_schema_json(char* buf, int buf_size);
LMB_API void lmb_document_get_global_light(const lmb_box* box, double* angle, double* altitude);
LMB_API void lmb_document_set_global_light(lmb_box* box, double angle, double altitude);

/* media layers (animated images; later video/audio) on the box's timeline */
LMB_API int lmb_layer_is_media(const lmb_layer* layer);
LMB_API double lmb_layer_get_media_duration(const lmb_layer* layer); /* seconds */
LMB_API int lmb_layer_is_hardware_decoded(const lmb_layer* layer);   /* 1: the video is decoded on the GPU right now */
LMB_API int lmb_layer_is_still_enhanced(const lmb_layer* layer);     /* 1: the shown frame is the enhanced still */
LMB_API double lmb_layer_get_delay(const lmb_layer* layer);          /* seconds after the timeline start */
LMB_API void lmb_layer_set_delay(lmb_layer* layer, double seconds);
LMB_API double lmb_layer_get_volume(const lmb_layer* layer);         /* 0 .. 100 */
LMB_API void lmb_layer_set_volume(lmb_layer* layer, double volume);

/* ---- adjustments (layer.adjustments, lmb/adjustments.h) ------------------------- */
typedef enum lmb_adjust_prop {
    LMB_ADJUST_ENABLED = 0,     /* 0/1, default 1 */
    LMB_ADJUST_BRIGHTNESS,      /* -1 .. 1, default 0 */
    LMB_ADJUST_CONTRAST,        /* 0 .. 4, default 1 */
    LMB_ADJUST_GAMMA,           /* 0.1 .. 10, default 1 */
    LMB_ADJUST_SATURATION,      /* 0 .. 4, default 1 */
    LMB_ADJUST_HUE,             /* degrees -180 .. 180, default 0 */
    LMB_ADJUST_THRESHOLD,       /* 0/1, default 0 */
    LMB_ADJUST_THRESHOLD_LEVEL, /* 0 .. 1, default 0.5 */
    LMB_ADJUST_SHARPEN,         /* 0 .. 5, default 0 (off) */
    LMB_ADJUST_SHARPEN_RADIUS,  /* sigma 0.3 .. 10 image pixels, default 1 */
    LMB_ADJUST_GRAIN_VARIANCE,  /* 0 .. 1000 (8-bit levels squared), default 0 (off) */
    LMB_ADJUST_DENOISE_LUMA_SPATIAL,    /* 0 .. 254, default 0 (off) */
    LMB_ADJUST_DENOISE_LUMA_TEMPORAL,   /* 0 .. 254, default 0 */
    LMB_ADJUST_DENOISE_CHROMA_SPATIAL,  /* 0 .. 254, default 0 */
    LMB_ADJUST_DENOISE_CHROMA_TEMPORAL, /* 0 .. 254, default 0 */
    LMB_ADJUST_ANTI_FLICKER,            /* 0 .. 100 frames, default 0 (off) */
    LMB_ADJUST_DEBLUR,                  /* 0 .. 1, enhanced still only, default 0 */
    LMB_ADJUST_DEBLUR_RADIUS,           /* sigma 0.3 .. 10, default 1.5 */
    LMB_ADJUST_MOTION_DEBLUR,           /* 0 .. 1, enhanced still only, default 0 */
    LMB_ADJUST_MOTION_DEBLUR_SHUTTER,   /* 0.05 .. 1, default 0.5 */
    LMB_ADJUST_DEBLOCK,                 /* 0 .. 1, default 0 (off) */
    LMB_ADJUST_DERING,                  /* 0 .. 1, default 0 (off) */
    LMB_ADJUST_DEBAND,                  /* 0 .. 1, default 0 (off) */
    LMB_ADJUST_REPAIR_BLOCKS,           /* 0/1, enhanced still only, default 0 */
    LMB_ADJUST_SHADOWS,                 /* 0 .. 1, default 0 (off) */
    LMB_ADJUST_HIGHLIGHTS,              /* 0 .. 1, default 0 (off) */
    LMB_ADJUST_SHADOW_RADIUS            /* image pixels 0 .. 1000, 0 = automatic (2 %) */
} lmb_adjust_prop;
LMB_API double lmb_layer_get_adjustment(const lmb_layer* layer, int prop);
LMB_API int lmb_layer_set_adjustment(lmb_layer* layer, int prop, double value); /* 0 for an unknown prop */
LMB_API void lmb_layer_reset_adjustments(lmb_layer* layer);
LMB_API int lmb_layer_adjustments_active(const lmb_layer* layer); /* 1: the shown pixels differ from the image */
/* layer.rotation: clockwise quarter turns 0..3 (LMB_ROTATION_*); lmb_layer_get_size gives the turned size */
enum { LMB_ROTATION_NONE = 0, LMB_ROTATION_90 = 1, LMB_ROTATION_180 = 2, LMB_ROTATION_270 = 3 };
LMB_API int lmb_layer_get_rotation(const lmb_layer* layer);
LMB_API int lmb_layer_set_rotation(lmb_layer* layer, int rotation); /* 0 for an invalid value */

/* layer.transform (lmb/transform.h): position, scale, free rotation, mirroring on the document */
enum {
    LMB_TRANSFORM_X,               /* document position of the layer's top-left corner */
    LMB_TRANSFORM_Y,
    LMB_TRANSFORM_SCALE_X,         /* > 0 */
    LMB_TRANSFORM_SCALE_Y,
    LMB_TRANSFORM_ANGLE,           /* degrees clockwise around the layer's center */
    LMB_TRANSFORM_FLIP_HORIZONTAL, /* 0 / 1 */
    LMB_TRANSFORM_FLIP_VERTICAL
};
LMB_API double lmb_layer_get_transform(const lmb_layer* layer, int prop);
LMB_API void lmb_layer_set_transform(lmb_layer* layer, int prop, double value);
LMB_API void lmb_layer_reset_transform(lmb_layer* layer);
/* to_document = 1: layer pixel -> document, 0: back */
LMB_API void lmb_layer_map_transform(const lmb_layer* layer, int to_document, double* x, double* y);
LMB_API void lmb_layer_transform_bounds(const lmb_layer* layer, double* x, double* y, double* width, double* height);

/* ---- playback (box.controlPanel) ------------------------------------------------ */
typedef enum lmb_playback_double_prop {
    LMB_PLAYBACK_CURRENT_TIME = 0, /* seconds; setting it seeks */
    LMB_PLAYBACK_VOLUME,           /* 0 .. 100 */
    LMB_PLAYBACK_SPEED,            /* 0.1 .. 5.0 */
    LMB_PLAYBACK_DURATION,         /* read-only */
    LMB_PLAYBACK_PANEL_OPACITY,    /* built-in panel: 0 .. 1 */
    LMB_PLAYBACK_PANEL_AUTO_HIDE_DELAY, /* built-in panel: seconds */
    LMB_PLAYBACK_HOVER_PREVIEW_WIDTH    /* built-in panel: the timeline preview's width, logical pixels 48 .. 480 */
} lmb_playback_double_prop;

typedef enum lmb_playback_int_prop {
    LMB_PLAYBACK_PLAYING = 0,      /* read-only */
    LMB_PLAYBACK_MUTED,
    LMB_PLAYBACK_REPEAT,
    LMB_PLAYBACK_AUTO_PLAY,
    LMB_PLAYBACK_TIME_RANGES_ENABLED,
    LMB_PLAYBACK_PANEL_ENABLED,    /* built-in panel on/off */
    LMB_PLAYBACK_PANEL_AUTO_HIDE,
    LMB_PLAYBACK_PANEL_SHOWN,      /* read-only: visible or fading in */
    /* what the built-in controls offer (never restricts the API) */
    LMB_PLAYBACK_ALLOW_SEEK,
    LMB_PLAYBACK_ALLOW_FRAME_STEP,
    LMB_PLAYBACK_ALLOW_SPEED_CHANGE,
    LMB_PLAYBACK_ALLOW_VOLUME_CHANGE,
    LMB_PLAYBACK_ALLOW_REPEAT_CHANGE,
    LMB_PLAYBACK_ALLOW_TIME_RANGE_EDIT,
    LMB_PLAYBACK_HAS_AUDIO,        /* read-only: a media layer has sound */
    LMB_PLAYBACK_STILL_ENHANCEMENT, /* 0/1, default 1: enhanced still frames while paused */
    LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS, /* neighbor frames per side, 1 .. 8; 0 (default): automatic */
    LMB_PLAYBACK_STILL_ENHANCING,         /* read-only: an enhanced still is waiting or being made */
    LMB_PLAYBACK_SELECTED_TIME_RANGE,     /* -1: none */
    LMB_PLAYBACK_PLAY_SELECTED_TIME_RANGE_ONLY,
    LMB_PLAYBACK_HOVER_PREVIEW,             /* built-in panel: frame preview over the timeline, default 1 */
    LMB_PLAYBACK_HOVER_PREVIEW_EXACT        /* 1: the exact frame; 0 (default): the keyframe before (fast) */
} lmb_playback_int_prop;

typedef enum lmb_playback_action {
    LMB_PLAYBACK_PLAY = 0,
    LMB_PLAYBACK_PAUSE,
    LMB_PLAYBACK_TOGGLE_PLAY,
    LMB_PLAYBACK_STOP,
    LMB_PLAYBACK_NEXT_FRAME,
    LMB_PLAYBACK_PREV_FRAME
} lmb_playback_action;

LMB_API double lmb_playback_get_double(const lmb_box* box, int prop);
LMB_API int lmb_playback_set_double(lmb_box* box, int prop, double value);
LMB_API int lmb_playback_get_int(const lmb_box* box, int prop);
LMB_API int lmb_playback_set_int(lmb_box* box, int prop, int value);
LMB_API int lmb_playback_do(lmb_box* box, int action);

/* Time ranges: NaN = no start (timeline start) / no end (timeline end). */
LMB_API int lmb_playback_add_time_range(lmb_box* box, double start, double end); /* returns the index */
LMB_API int lmb_playback_remove_time_range(lmb_box* box, int index);
LMB_API void lmb_playback_clear_time_ranges(lmb_box* box);
LMB_API int lmb_playback_time_range_count(const lmb_box* box);
LMB_API int lmb_playback_get_time_range(const lmb_box* box, int index, double* start, double* end);
LMB_API int lmb_playback_set_time_range(lmb_box* box, int index, double start, double end);
/* at the current time: a new range from here / the selected one ends here; return its index */
LMB_API int lmb_playback_mark_time_range_start(lmb_box* box);
LMB_API int lmb_playback_mark_time_range_end(lmb_box* box);
/* select the next / previous range by start time and jump to it; 0 without ranges */
LMB_API int lmb_playback_select_next_time_range(lmb_box* box);
LMB_API int lmb_playback_select_prev_time_range(lmb_box* box);
LMB_API int lmb_playback_remove_selected_time_range(lmb_box* box);

/* ---- markers (box.markers) ---------------------------------------------------
 * Positions in image coordinates. Disabled by default (not drawn, no mouse);
 * the functions work anyway. */
enum { LMB_MARKER_CROSSHAIR = 0, LMB_MARKER_CROSS, LMB_MARKER_CIRCLE, LMB_MARKER_DOT };
enum { LMB_MARKER_COLOR_SINGLE = 0, LMB_MARKER_COLOR_SEQUENCE };
typedef enum lmb_marker_int_prop {
    LMB_MARKERS_ENABLED = 0,   /* 0/1, default 0 */
    LMB_MARKERS_STYLE,         /* LMB_MARKER_* */
    LMB_MARKERS_NUMBERED,      /* 0/1, default 1 */
    LMB_MARKERS_COLOR_MODE,    /* LMB_MARKER_COLOR_* */
    LMB_MARKERS_MODIFIERS      /* LMB_MOD_* flags held to place/remove outside marker mode, default CTRL */
} lmb_marker_int_prop;
typedef enum lmb_marker_double_prop {
    LMB_MARKERS_SIZE = 0,      /* radius, logical pixels, default 7 */
    LMB_MARKERS_LINE_WIDTH     /* logical pixels, default 1.5 */
} lmb_marker_double_prop;
LMB_API int lmb_markers_get_int(const lmb_box* box, int prop);
LMB_API int lmb_markers_set_int(lmb_box* box, int prop, int value);
LMB_API double lmb_markers_get_double(const lmb_box* box, int prop);
LMB_API int lmb_markers_set_double(lmb_box* box, int prop, double value);
LMB_API uint32_t lmb_markers_get_color(const lmb_box* box);            /* 0xAARRGGBB, single color mode */
LMB_API int lmb_markers_set_color(lmb_box* box, uint32_t argb);
/* The colors of the sequence mode: returns their count, copies at most `capacity`. */
LMB_API int lmb_markers_get_color_sequence(const lmb_box* box, uint32_t* argb, int capacity);
LMB_API int lmb_markers_set_color_sequence(lmb_box* box, const uint32_t* argb, int count);
LMB_API void lmb_markers_enter_mode(lmb_box* box);  /* plain clicks place / remove */
LMB_API void lmb_markers_exit_mode(lmb_box* box);
LMB_API int lmb_markers_mode_active(const lmb_box* box);

LMB_API int lmb_markers_add(lmb_box* box, double x, double y);          /* index, -1 when canceled */
LMB_API int lmb_markers_remove(lmb_box* box, int index);                /* 0, -1 invalid or canceled */
/* Nearest marker within max_distance image pixels (INFINITY: any): */
LMB_API int lmb_markers_remove_near(lmb_box* box, double x, double y, double max_distance); /* its index, -1 none */
LMB_API int lmb_markers_nearest(const lmb_box* box, double x, double y, double max_distance);
LMB_API void lmb_markers_remove_all(lmb_box* box);
LMB_API int lmb_markers_count(const lmb_box* box);
LMB_API int lmb_markers_get(const lmb_box* box, int index, double* x, double* y); /* 0, -1 invalid */
LMB_API int lmb_markers_move(lmb_box* box, int index, double x, double y);       /* 0, -1 invalid or canceled */
LMB_API uint32_t lmb_markers_color_of(const lmb_box* box, int index);            /* the color it is drawn in */

/* ---- minimap (lmb/minimap.h) ------------------------------------------------------ */
enum { LMB_MINIMAP_TOP_LEFT = 0, LMB_MINIMAP_TOP_RIGHT, LMB_MINIMAP_BOTTOM_LEFT, LMB_MINIMAP_BOTTOM_RIGHT };
typedef enum lmb_minimap_int_prop {
    LMB_MINIMAP_VISIBLE = 0,       /* 0/1, default 0 */
    LMB_MINIMAP_CORNER,            /* LMB_MINIMAP_TOP_LEFT ..., default TOP_RIGHT */
    LMB_MINIMAP_CLICK_TO_JUMP,     /* 0/1, default 1 */
    LMB_MINIMAP_ZOOM_SLIDER,       /* 0/1, default 0 */
    LMB_MINIMAP_AUTO_HIDE,         /* 0/1, default 1: hidden while the whole image is in view */
    LMB_MINIMAP_SHOWN              /* read-only: drawn right now */
} lmb_minimap_int_prop;
typedef enum lmb_minimap_double_prop {
    LMB_MINIMAP_SIZE = 0,          /* longest side, logical pixels, default 200 */
    LMB_MINIMAP_OPACITY            /* 0 .. 1, default 0.9 */
} lmb_minimap_double_prop;
LMB_API int lmb_minimap_get_int(const lmb_box* box, int prop);
LMB_API int lmb_minimap_set_int(lmb_box* box, int prop, int value);
LMB_API double lmb_minimap_get_double(const lmb_box* box, int prop);
LMB_API int lmb_minimap_set_double(lmb_box* box, int prop, double value);

/* ---- hotkeys (lmb/hotkeys.h) ------------------------------------------------------
 * Actions bound to key combinations (LMB_KEY_* + LMB_MOD_* flags, exact match). */
typedef enum lmb_hotkey_action {
    LMB_HOTKEY_ZOOM_IN = 0, LMB_HOTKEY_ZOOM_OUT, LMB_HOTKEY_ZOOM_ORIGINAL, LMB_HOTKEY_ZOOM_FIT, LMB_HOTKEY_ZOOM_FILL,
    LMB_HOTKEY_PAN_UP, LMB_HOTKEY_PAN_DOWN, LMB_HOTKEY_PAN_LEFT, LMB_HOTKEY_PAN_RIGHT,
    LMB_HOTKEY_PLAY_PAUSE, LMB_HOTKEY_NEXT_FRAME, LMB_HOTKEY_PREV_FRAME, LMB_HOTKEY_SEEK_FORWARD, LMB_HOTKEY_SEEK_BACKWARD,
    LMB_HOTKEY_GO_TO_BEGINNING, LMB_HOTKEY_GO_TO_END,
    LMB_HOTKEY_VOLUME_UP, LMB_HOTKEY_VOLUME_DOWN, LMB_HOTKEY_MUTE,
    LMB_HOTKEY_SHOW_MINIMAP, LMB_HOTKEY_HIDE_MINIMAP, LMB_HOTKEY_TOGGLE_MINIMAP,
    LMB_HOTKEY_TOGGLE_FULLSCREEN, LMB_HOTKEY_EXIT_FULLSCREEN,
    LMB_HOTKEY_TOGGLE_DOCKS,
    LMB_HOTKEY_MARK_TIME_RANGE_START, LMB_HOTKEY_MARK_TIME_RANGE_END, LMB_HOTKEY_PREV_TIME_RANGE, LMB_HOTKEY_NEXT_TIME_RANGE,
    LMB_HOTKEY_REMOVE_TIME_RANGE, LMB_HOTKEY_TOGGLE_SELECTED_TIME_RANGE_ONLY,
    LMB_HOTKEY_COUNT
} lmb_hotkey_action;
typedef enum lmb_hotkeys_int_prop {
    LMB_HOTKEYS_ENABLED = 0,       /* 0/1, default 1 */
    LMB_HOTKEYS_WINDOW_WIDE        /* 0/1, default 0: the Qt adapters also take the keys of the whole window */
} lmb_hotkeys_int_prop;
typedef enum lmb_hotkeys_double_prop {
    LMB_HOTKEYS_PAN_STEP = 0,      /* logical pixels, default 50 */
    LMB_HOTKEYS_SEEK_STEP,         /* seconds, default 10 */
    LMB_HOTKEYS_VOLUME_STEP        /* percent, default 5 */
} lmb_hotkeys_double_prop;
LMB_API int lmb_hotkeys_get_int(const lmb_box* box, int prop);
LMB_API int lmb_hotkeys_set_int(lmb_box* box, int prop, int value);
LMB_API double lmb_hotkeys_get_double(const lmb_box* box, int prop);
LMB_API int lmb_hotkeys_set_double(lmb_box* box, int prop, double value);
/* The combinations of an action: returns their count, copies at most `capacity`. */
LMB_API int lmb_hotkeys_get(const lmb_box* box, int action, int* keys, int* modifiers, int capacity);
LMB_API int lmb_hotkeys_set(lmb_box* box, int action, const int* keys, const int* modifiers, int count); /* count 0: unbound */
LMB_API int lmb_hotkeys_action_for(const lmb_box* box, int key, int modifiers); /* LMB_HOTKEY_*, -1 none */
LMB_API void lmb_hotkeys_reset(lmb_box* box);   /* the defaults */
LMB_API void lmb_hotkeys_clear(lmb_box* box);   /* unbinds all */
LMB_API int lmb_hotkeys_trigger(lmb_box* box, int action); /* 1 ran, 0 canceled / not possible now */
/* Combinations bound to several actions. */
LMB_API int lmb_hotkeys_conflict_count(const lmb_box* box);
/* Conflict `index`: its key/modifiers; returns the number of actions, copies at most `capacity`. */
LMB_API int lmb_hotkeys_get_conflict(const lmb_box* box, int index, int* key, int* modifiers, int* actions, int capacity);

/* ---- dock areas (lmb/docks.h) -------------------------------------------------------
 * Host tool windows at the edges; the core says when and where (widget pixels). */
enum { LMB_DOCK_LEFT = 0, LMB_DOCK_TOP, LMB_DOCK_RIGHT, LMB_DOCK_BOTTOM };
enum { LMB_DOCK_AUTO_REVEAL = 0, LMB_DOCK_PINNED, LMB_DOCK_HIDDEN };
enum { LMB_DOCK_ROLE_TOOLS = 0, LMB_DOCK_ROLE_CONTROL_PANEL };
typedef enum lmb_dock_int_prop {
    LMB_DOCK_ENABLED = 0,   /* 0/1: the area has content */
    LMB_DOCK_MODE,          /* LMB_DOCK_AUTO_REVEAL (default), LMB_DOCK_PINNED, LMB_DOCK_HIDDEN */
    LMB_DOCK_ROLE,          /* LMB_DOCK_ROLE_* */
    LMB_DOCK_SHOWN          /* read-only */
} lmb_dock_int_prop;
typedef enum lmb_dock_double_prop {
    LMB_DOCK_SIZE = 0,      /* logical pixels, default 240 */
    LMB_DOCK_REVEAL_ZONE,   /* logical pixels, default 8 */
    LMB_DOCK_HIDE_DELAY,    /* seconds, default 0.6 */
    LMB_DOCK_SLIDE_TIME,    /* seconds, default 0.15 */
    LMB_DOCK_PROGRESS       /* read-only: 0 hidden .. 1 shown */
} lmb_dock_double_prop;
LMB_API int lmb_dock_get_int(const lmb_box* box, int side, int prop);
LMB_API int lmb_dock_set_int(lmb_box* box, int side, int prop, int value);
LMB_API double lmb_dock_get_double(const lmb_box* box, int side, int prop);
LMB_API int lmb_dock_set_double(lmb_box* box, int side, int prop, double value);
/* Where the content goes now; returns 1 when shown, 0 (empty rectangle) when hidden. */
LMB_API int lmb_dock_geometry(const lmb_box* box, int side, double* x, double* y, double* width, double* height);
LMB_API void lmb_dock_show(lmb_box* box, int side);
LMB_API void lmb_dock_hide(lmb_box* box, int side);
LMB_API void lmb_dock_toggle(lmb_box* box, int side);
LMB_API void lmb_docks_hide_all(lmb_box* box);
/* docks.allHidden: every area out of the way, the pinned ones too (Photoshop's Tab) */
LMB_API int lmb_docks_get_all_hidden(const lmb_box* box);
LMB_API void lmb_docks_set_all_hidden(lmb_box* box, int hidden);
LMB_API void lmb_docks_toggle_all(lmb_box* box);

/* ---- editing hooks (box.editing, lmb/editing.h) ----------------------- */
enum {
    LMB_EDITING_ENABLED = 0, /* 0/1: the edit button goes to LMB_EVENT_EDIT_* instead of panning */
    LMB_EDITING_BUTTON,      /* LMB_BUTTON_*, default LEFT */
    LMB_EDITING_PRESSED,     /* read-only: a stroke is going on */
    LMB_EDITING_PIXEL_GRID,  /* 0/1 */
    LMB_EDITING_BRUSH_CURSOR, /* 0/1 */
    LMB_EDITING_HIDE_POINTER, /* 0/1: no system cursor while the brush cursor shows */
    LMB_EDITING_TEXT_INPUT    /* 0/1: keys (but Tab) to LMB_EVENT_EDIT_KEY, typed text to LMB_EVENT_EDIT_TEXT */
};
enum {
    LMB_EDITING_PIXEL_GRID_MIN_ZOOM = 0, /* default 8 */
    LMB_EDITING_BRUSH_RADIUS,            /* image pixels, default 12 */
    LMB_EDITING_BRUSH_EXACT_MIN_ZOOM     /* default 8 */
};
LMB_API int lmb_editing_get_int(const lmb_box* box, int prop);
LMB_API int lmb_editing_set_int(lmb_box* box, int prop, int value);
LMB_API double lmb_editing_get_double(const lmb_box* box, int prop);
LMB_API int lmb_editing_set_double(lmb_box* box, int prop, double value);
LMB_API uint32_t lmb_editing_get_grid_color(const lmb_box* box);    /* 0xAARRGGBB */
LMB_API void lmb_editing_set_grid_color(lmb_box* box, uint32_t argb);
/* Your own brush: one byte per pixel (nonzero = covered), rows of `stride` bytes; its
   center (width / 2, height / 2) on the pointer's pixel. NULL: the disk again. */
LMB_API void lmb_editing_set_brush_stamp(lmb_box* box, const uint8_t* coverage, int width, int height, int stride);
/* The text caret (image coordinates; width and height 0: unknown) for the input method's
   windows; the adapters read it in widget device pixels (1 when there is one: typing and a caret). */
LMB_API void lmb_editing_set_text_cursor(lmb_box* box, double x, double y, double width, double height);
LMB_API int lmb_editing_get_text_cursor(const lmb_box* box, double* x, double* y, double* width, double* height);
LMB_API int lmb_editing_get_text_cursor_in_widget(const lmb_box* box, double* x, double* y, double* width, double* height);
/* Pixel access: premultiplied BGRA of the layer (image layers only, not edit-locked).
   0 and the buffer, -1 when not possible; unlock tells what changed (an empty rect: nothing). */
LMB_API int lmb_layer_lock_pixels(lmb_layer* layer, uint8_t** data, int* width, int* height, int* stride);
LMB_API void lmb_layer_unlock_pixels(lmb_layer* layer, int x, int y, int width, int height);
LMB_API int lmb_layer_lock_mask_pixels(lmb_layer* layer, uint8_t** data, int* width, int* height, int* stride);
LMB_API void lmb_layer_unlock_mask_pixels(lmb_layer* layer, int x, int y, int width, int height);
LMB_API int lmb_layer_get_edit_locked(const lmb_layer* layer);
LMB_API void lmb_layer_set_edit_locked(lmb_layer* layer, int locked);
LMB_API int lmb_layer_pixels_modified(const lmb_layer* layer);
/* Undo snapshots: copies a part into `out` (BGRA, `out_stride` bytes per row; the part is
   clamped to the image: its size comes back in *width, *height). out = NULL only asks the size.
   paste puts a BGRA part back at (x, y) like an edit (0 ok, -1 not possible). mask = 1: the mask. */
LMB_API int lmb_layer_copy_region(const lmb_layer* layer, int mask, int x, int y, int* width, int* height, uint8_t* out, int out_stride);
LMB_API int lmb_layer_paste_region(lmb_layer* layer, int mask, const uint8_t* data, int width, int height, int stride, int x, int y);

/* ---- overlays (box.overlays, lmb/overlays.h): shapes, texts, pictures over the image ---- */
typedef struct lmb_overlay lmb_overlay; /* valid until removed, cleared or the box is destroyed */
typedef struct lmb_painter lmb_painter; /* lmb_painter_* below */
LMB_API lmb_overlay* lmb_overlays_add(lmb_box* box);
LMB_API int lmb_overlays_remove(lmb_box* box, lmb_overlay* overlay);
LMB_API void lmb_overlays_clear(lmb_box* box);
LMB_API int lmb_overlays_count(const lmb_box* box);
enum {
    LMB_OVERLAY_VISIBLE = 0, LMB_OVERLAY_Z, LMB_OVERLAY_SPACE /* 0 image, 1 widget */, LMB_OVERLAY_ANTIALIASED,
    LMB_OVERLAY_TEXT_ALIGN /* 0 left, 1 center, 2 right */, LMB_OVERLAY_KEEP_IN_VIEW
};
enum {
    LMB_OVERLAY_OPACITY = 0, LMB_OVERLAY_STROKE_WIDTH, LMB_OVERLAY_DASH_LENGTH, LMB_OVERLAY_DASH_OFFSET, LMB_OVERLAY_DASH_SPEED,
    LMB_OVERLAY_TEXT_OFFSET_X, LMB_OVERLAY_TEXT_OFFSET_Y, LMB_OVERLAY_TEXT_PADDING, LMB_OVERLAY_BLINK_INTERVAL /* seconds, 0: steady */
};
enum { LMB_OVERLAY_STROKE_COLOR = 0, LMB_OVERLAY_FILL_COLOR, LMB_OVERLAY_GAP_COLOR }; /* 0xAARRGGBB */
LMB_API int lmb_overlay_get_int(const lmb_overlay* overlay, int prop);
LMB_API void lmb_overlay_set_int(lmb_overlay* overlay, int prop, int value);
LMB_API double lmb_overlay_get_double(const lmb_overlay* overlay, int prop);
LMB_API void lmb_overlay_set_double(lmb_overlay* overlay, int prop, double value);
LMB_API uint32_t lmb_overlay_get_color(const lmb_overlay* overlay, int prop);
LMB_API void lmb_overlay_set_color(lmb_overlay* overlay, int prop, uint32_t argb);
/* the content: a path (the lmb_painter_* encoding), a text at (x, y), or a BGRA picture in a rectangle */
LMB_API void lmb_overlay_set_path(lmb_overlay* overlay, const double* path, int count);
LMB_API void lmb_overlay_set_text(lmb_overlay* overlay, const char* utf8, double x, double y, double size);
LMB_API void lmb_overlay_set_image(lmb_overlay* overlay, const uint8_t* bgra, int width, int height, int stride, double x, double y,
                                   double target_width, double target_height);
LMB_API void lmb_overlay_clear(lmb_overlay* overlay);
/* a blinking overlay (LMB_OVERLAY_BLINK_INTERVAL) shown at once, from now on (new content does that too) */
LMB_API void lmb_overlay_restart_blink(lmb_overlay* overlay);
/* Every frame after the overlays: draw with the painter (widget device pixels). NULL: none. */
typedef void (*lmb_draw_overlay_callback)(void* user, lmb_painter* painter, int width, int height);
LMB_API void lmb_box_set_draw_overlay_callback(lmb_box* box, lmb_draw_overlay_callback callback, void* user);

/* ---- a control panel of your own (IControlPanel, lmb/control_panel_view.h) ------ */
/* Callbacks the core calls instead of the built-in panel; NULL entries use the
   defaults (not used / nothing to do). Coordinates are widget device pixels;
   render draws into the premultiplied BGRA frame (use lmb_painter_*). */
typedef struct lmb_panel_callbacks {
    void* user;
    int (*available)(void* user);                         /* required */
    int (*shown)(void* user);                             /* required */
    void (*area)(void* user, double* x, double* y, double* width, double* height); /* required */
    void (*render)(void* user, unsigned char* data, int width, int height, int stride); /* required */
    int (*mouse_press)(void* user, double x, double y, int button, int modifiers);
    int (*mouse_move)(void* user, double x, double y, int modifiers, int panning);
    int (*mouse_release)(void* user, double x, double y, int button, int modifiers);
    int (*wheel)(void* user, double x, double y, double delta_notches, int modifiers);
    void (*mouse_leave)(void* user);
    int (*key)(void* user, int key, int modifiers, int apply);
    int (*has_focus)(void* user);
    void (*focus_in)(void* user, int reason);
    void (*focus_out)(void* user);
    void (*update)(void* user, double now);
    int (*animating)(void* user);
    void (*time_changed)(void* user);
    void (*settings_changed)(void* user);
    void (*detach)(void* user);                           /* replaced, or the box is destroyed */
} lmb_panel_callbacks;
/* NULL: the built-in panel again. The struct is copied. */
LMB_API void lmb_control_panel_set_custom(lmb_box* box, const lmb_panel_callbacks* callbacks);
LMB_API int lmb_control_panel_is_custom(const lmb_box* box);
LMB_API void lmb_box_request_update(lmb_box* box);
LMB_API void lmb_box_request_tick(lmb_box* box);

/* ---- painter (lmb/painter.h): anti-aliased drawing onto a BGRA frame ---------- */
/* Paths are arrays of doubles: 0 x y = move, 1 x y = line, 2 cx cy x y = quad,
   3 c1x c1y c2x c2y x y = cubic, 4 = close. Colors are 0xAARRGGBB. */
LMB_API lmb_painter* lmb_painter_create(unsigned char* data, int width, int height, int stride, double alpha, double origin_x,
                                        double origin_y);
LMB_API void lmb_painter_destroy(lmb_painter* painter);
LMB_API void lmb_painter_fill_path(lmb_painter* painter, const double* path, int count, unsigned int argb);
LMB_API void lmb_painter_fill_gradient_path(lmb_painter* painter, const double* path, int count, unsigned int top_argb,
                                            unsigned int bottom_argb, double y0, double y1);
LMB_API void lmb_painter_stroke_path(lmb_painter* painter, const double* path, int count, double width, unsigned int argb,
                                     int round_caps);
LMB_API void lmb_painter_fill_rounded_rect(lmb_painter* painter, double x, double y, double width, double height, double radius,
                                           unsigned int argb);
LMB_API double lmb_painter_text(lmb_painter* painter, const char* utf8, double x, double baseline, double size, unsigned int argb);
LMB_API double lmb_painter_text_width(const char* utf8, double size);
LMB_API void lmb_painter_stroke_text(lmb_painter* painter, const char* utf8, double x, double baseline, double size, double width,
                                     unsigned int argb);

/* ---- the document (box.document, lmb/document.h) -------------------- */
/* width/height 0: no document yet (the first layer sets it). */
LMB_API void lmb_document_get_size(const lmb_box* box, int* width, int* height);
/* Fixes the size (0 for one side: waits for the other; both set by a defined document's other side). */
LMB_API void lmb_document_set_width(lmb_box* box, int width);
LMB_API void lmb_document_set_height(lmb_box* box, int height);
LMB_API void lmb_document_reset(lmb_box* box);                       /* no document: the next layer sets it */
LMB_API int lmb_document_is_automatic(const lmb_box* box);           /* 1: set by the first layer */
LMB_API void lmb_document_turn(lmb_box* box, int quarter_turns);     /* the whole picture, clockwise */
LMB_API int lmb_document_get_channels(const lmb_box* box);           /* 1, 3 or 4 */
LMB_API void lmb_document_set_channels(lmb_box* box, int channels);
LMB_API int lmb_document_get_name(const lmb_box* box, char* buf, int buf_size);
LMB_API void lmb_document_set_name(lmb_box* box, const char* name);
LMB_API int lmb_document_revision(const lmb_box* box);               /* saves of the .lmb (0: never) */

/* ---- color management; profiles travel as ICC data ------------- */
typedef enum lmb_color_model {
    LMB_COLOR_MODEL_UNKNOWN = 0,
    LMB_COLOR_MODEL_RGB,
    LMB_COLOR_MODEL_GRAY,
    LMB_COLOR_MODEL_CMYK,
    LMB_COLOR_MODEL_LAB,
    LMB_COLOR_MODEL_XYZ
} lmb_color_model;
/* A built-in profile ("sRGB", "Display P3", "Adobe RGB", "ProPhoto RGB", "Rec. 2020",
 * "Linear sRGB"): its ICC data; returns the length (0: unknown name). */
LMB_API int lmb_color_profile_builtin(const char* name, uint8_t* buf, int buf_size);
/* Checks ICC data: 1 = usable, with its model (LMB_COLOR_MODEL_*) and whether it can be a
 * document/display profile; 0 = not usable (the reason in `error`). Either pointer may be NULL. */
LMB_API int lmb_color_profile_info(const uint8_t* icc, size_t size, int* model, int* can_be_output, char* error, int error_size);
/* The profile's own name; returns the length (-1: not usable). */
LMB_API int lmb_color_profile_description(const uint8_t* icc, size_t size, char* buf, int buf_size);
/* The working space: NULL/0 = sRGB. 1 = ok, 0 = not usable as a working space. */
LMB_API int lmb_document_set_color_profile(lmb_box* box, const uint8_t* icc, size_t size);
LMB_API int lmb_document_get_color_profile(const lmb_box* box, uint8_t* buf, int buf_size); /* ICC length */
/* The monitor: NULL/0 = an sRGB monitor (no profile). 1 = ok. get: 0 when none is set. */
LMB_API int lmb_box_set_display_profile(lmb_box* box, const uint8_t* icc, size_t size);
LMB_API int lmb_box_get_display_profile(const lmb_box* box, uint8_t* buf, int buf_size);
/* The layer's pixels' profile (after load: the file's; NULL/0 = none, taken as sRGB). 1 = ok. */
LMB_API int lmb_layer_set_color_profile(lmb_layer* layer, const uint8_t* icc, size_t size);
LMB_API int lmb_layer_get_color_profile(const lmb_layer* layer, uint8_t* buf, int buf_size); /* 0: none */
LMB_API int lmb_layer_get_color_managed(const lmb_layer* layer);       /* default 1 */
LMB_API void lmb_layer_set_color_managed(lmb_layer* layer, int managed);
/* Converts premultiplied BGRA pixels in place from one profile to another (NULL/0: sRGB). 1 = ok. */
LMB_API int lmb_convert_colors(uint8_t* bgra, int width, int height, int stride, const uint8_t* src_icc, size_t src_size,
                               const uint8_t* dst_icc, size_t dst_size);
/* The .lmb file (box.document.save/load). Return 0 on success, -1 with a message in `error`.
   load: replaces layers, markers, time ranges; `warnings` gets one line per missing source ("\n"-separated). */
LMB_API int lmb_document_save(lmb_box* box, const char* path, int layer_images, int preview, int png_compression,
                              char* error, int error_size);
LMB_API int lmb_document_load(lmb_box* box, const char* path, char* error, int error_size, char* warnings, int warnings_size);
/* Descriptions (the .lmb manifest's JSON without pictures, see Document::loadDescription): only the
   parts the JSON has change; sources relative to `base_dir` (NULL/"": the current directory).
   Return 0 on success, -1 with a message in `error`; `warnings` as for lmb_document_load. */
LMB_API int lmb_document_load_description(lmb_box* box, const char* json, const char* base_dir, char* error, int error_size,
                                          char* warnings, int warnings_size);
/* The box as a description (UTF-8 JSON); returns its length like the other string getters. */
LMB_API int lmb_document_description(lmb_box* box, const char* base_dir, char* buf, int buf_size);
LMB_API void lmb_docks_free_area(const lmb_box* box, double* x, double* y, double* width, double* height);
/* Adapters: the pointer / keyboard focus is in an area's native content. */
LMB_API void lmb_box_dock_hover(lmb_box* box, int side, int inside);
LMB_API void lmb_box_dock_focus(lmb_box* box, int side, int inside);

/* ---- synchronized boxes (lmb/sync.h) -------------------------------------------
 * Zoom, pan and markers follow the other boxes of the group (same thread). */
enum { LMB_SYNC_RELATIVE = 0, LMB_SYNC_ABSOLUTE };
typedef enum lmb_sync_int_prop {
    LMB_SYNC_ZOOM = 0,     /* 0/1, default 1 */
    LMB_SYNC_PAN,          /* 0/1, default 1 */
    LMB_SYNC_MARKERS,      /* 0/1, default 1 */
    LMB_SYNC_MODE          /* LMB_SYNC_RELATIVE / LMB_SYNC_ABSOLUTE: how this box follows */
} lmb_sync_int_prop;
LMB_API int lmb_sync_get_int(const lmb_box* box, int prop);
LMB_API int lmb_sync_set_int(lmb_box* box, int prop, int value);
LMB_API void lmb_box_sync_with(lmb_box* box, lmb_box* other); /* joins other's group, takes over its view and markers */
LMB_API void lmb_box_unsync(lmb_box* box);
LMB_API int lmb_box_synced_count(const lmb_box* box);         /* the other boxes in the group */
LMB_API lmb_box* lmb_box_synced_box(const lmb_box* box, int index);

/* The core has no event loop: while playing, call lmb_box_tick() from a timer.
 * Start it on LMB_EVENT_TICK_REQUEST, stop when lmb_box_needs_tick() is 0. */
LMB_API void lmb_box_tick(lmb_box* box);
LMB_API int lmb_box_needs_tick(const lmb_box* box);

LMB_API int lmb_layer_has_error(const lmb_layer* layer);
LMB_API int lmb_layer_get_error(const lmb_layer* layer, char* buf, int buf_size);

/* ---- events -------------------------------------------------------------------- */
typedef enum lmb_event_type {
    LMB_EVENT_UPDATE_REQUEST = 1,
    LMB_EVENT_ZOOM_CHANGE,             /* value = factor */
    LMB_EVENT_PAN,                     /* x, y = offsetX, offsetY */
    LMB_EVENT_CURSOR_CHANGE,           /* flag = LMB_CURSOR_* */
    LMB_EVENT_MOUSE_MOVE,              /* x, y = widget, image_x/y, flag = inside image, modifiers */
    LMB_EVENT_LAYER_ADD,               /* layer, layer_index */
    LMB_EVENT_LAYER_REMOVE,            /* layer, layer_index (fired before removal) */
    LMB_EVENT_LAYER_REORDER,           /* layer, layer_index (new) */
    LMB_EVENT_LAYER_VISIBILITY_CHANGE, /* layer, layer_index, flag = visible */
    LMB_EVENT_MEDIA_LOADED,            /* layer, layer_index */
    LMB_EVENT_MEDIA_ERROR,             /* layer, layer_index, message */

    /* Cancelable: set event->cancel = 1 in the callback to stop the action. */
    LMB_EVENT_BEFORE_ZOOM_CHANGE,              /* value = new factor */
    LMB_EVENT_BEFORE_PAN,                      /* x, y = new offsetX, offsetY */
    LMB_EVENT_BEFORE_LAYER_REMOVE,             /* layer, layer_index */
    LMB_EVENT_BEFORE_LAYER_REORDER,            /* layer, layer_index = from, flag = to */
    LMB_EVENT_BEFORE_LAYER_VISIBILITY_CHANGE,  /* layer, layer_index, flag = new visibility */
    LMB_EVENT_BEFORE_MEDIA_LOAD,               /* layer, layer_index, message = path ("" from memory) */

    LMB_EVENT_LAYER_STYLE_CHANGE,              /* layer, layer_index (opacity, blend mode or the layer style's effects) */

    /* playback */
    LMB_EVENT_PLAY,
    LMB_EVENT_PAUSE,
    LMB_EVENT_TIME_SKIP,               /* x = from, y = to (seconds) */
    LMB_EVENT_FRAME_SKIP,              /* flag = +1 / -1 */
    LMB_EVENT_TIME_UPDATE,             /* value = current time */
    LMB_EVENT_MEDIA_END,
    LMB_EVENT_REPEAT,
    LMB_EVENT_DURATION_CHANGE,         /* value = duration */
    LMB_EVENT_VOLUME_CHANGE,           /* value = 0 .. 100 */
    LMB_EVENT_MUTE_CHANGE,             /* flag = muted */
    LMB_EVENT_SPEED_CHANGE,            /* value */
    LMB_EVENT_REPEAT_CHANGE,           /* flag */
    LMB_EVENT_TIME_RANGE_ENTER,        /* flag = range index */
    LMB_EVENT_TIME_RANGE_LEAVE,        /* flag = range index */
    LMB_EVENT_TIME_RANGES_CHANGE,
    LMB_EVENT_TICK_REQUEST,            /* start calling lmb_box_tick() from a timer */
    LMB_EVENT_BEFORE_PLAY,             /* cancelable */
    LMB_EVENT_BEFORE_PAUSE,            /* cancelable */
    LMB_EVENT_BEFORE_TIME_SKIP,        /* cancelable; x = from, y = to */
    LMB_EVENT_BEFORE_FRAME_SKIP,       /* cancelable; flag = +1 / -1 */
    LMB_EVENT_FULLSCREEN_CHANGE,       /* flag = new state */
    LMB_EVENT_BEFORE_FULLSCREEN_CHANGE, /* cancelable; flag = new state */
    LMB_EVENT_CONTROL_PANEL_VISIBILITY_CHANGE, /* flag = shown */
    LMB_EVENT_MARKER_ADD,              /* flag = index, image_x/image_y = position */
    LMB_EVENT_MARKER_REMOVE,           /* flag = index (the marker still exists) */
    LMB_EVENT_MARKER_MOVE,             /* flag = index, image_x/image_y = new position */
    LMB_EVENT_BEFORE_MARKER_ADD,       /* cancelable; image_x/image_y */
    LMB_EVENT_BEFORE_MARKER_REMOVE,    /* cancelable; flag = index */
    LMB_EVENT_BEFORE_MARKER_MOVE,      /* cancelable; flag = index, image_x/image_y = new position */
    LMB_EVENT_MINIMAP_VISIBILITY_CHANGE, /* flag = minimap.visible */
    LMB_EVENT_HOTKEY,                  /* flag = LMB_HOTKEY_* action that ran */
    LMB_EVENT_BEFORE_HOTKEY,           /* cancelable; flag = LMB_HOTKEY_* */
    LMB_EVENT_STILL_ENHANCED,          /* layer: its paused video frame was replaced by the enhanced still */
    LMB_EVENT_FULLSCREEN_SCREEN_CHANGE, /* flag = the new fullscreen monitor (-1: the box's) */
    LMB_EVENT_DOCK_GEOMETRY_CHANGE,    /* flag = LMB_DOCK_* side: move its content to lmb_dock_geometry() */
    LMB_EVENT_DOCK_VISIBILITY_CHANGE,  /* flag = side, value = 1 shown / 0 hidden */
    LMB_EVENT_BEFORE_DOCK_SHOW,        /* cancelable; flag = side */
    LMB_EVENT_LAYER_ADJUSTMENT_CHANGE, /* layer, layer_index: layer.adjustments changed */
    LMB_EVENT_LAYER_ROTATION_CHANGE,   /* layer, layer_index, flag = rotation (LMB_ROTATION_*) */
    LMB_EVENT_STILL_ENHANCING_CHANGE,  /* flag = 1: enhanced stills are being made, 0: done */
    LMB_EVENT_DOCUMENT_SIZE_CHANGE,    /* x = width, y = height (0: no document) */
    LMB_EVENT_LAYER_TRANSFORM_CHANGE,  /* layer, layer_index */
    LMB_EVENT_TIME_RANGE_SELECT,       /* index = the selected range (-1: none) */
    LMB_EVENT_LAYER_PIXELS_CHANGE,     /* layer; x, y = the changed rectangle's corner, image_x, image_y = its width, height */
    /* editing (x, y widget; image_x, image_y image coordinates; flag = button; modifiers) */
    LMB_EVENT_EDIT_PRESS,
    LMB_EVENT_EDIT_MOVE,
    LMB_EVENT_EDIT_RELEASE,
    LMB_EVENT_EDIT_HOVER,
    LMB_EVENT_EDIT_LEAVE,
    LMB_EVENT_DOUBLE_CLICK,            /* any button (flag) */
    LMB_EVENT_FULLSCREEN_MENU_REQUEST, /* Alt tapped in fullscreen: show the host window's menu */
    LMB_EVENT_BEFORE_STILL_ENHANCE,    /* layer, value = id, flag = the steps (LMB_ENHANCE_STEP bits; change it to leave steps out), cancel = 1: all (the host makes it); lmb_still_event_* during the callback */
    LMB_EVENT_STILL_ENHANCE,           /* layer, value = id, flag = the steps that ran; the frame: lmb_layer_copy_image, the built-in result: lmb_still_event_copy_result / set_result */
    LMB_EVENT_EDIT_KEY,                /* LMB_EDITING_TEXT_INPUT: flag = the key (LMB_KEY_*), modifiers, value = 1 for an auto-repeat */
    LMB_EVENT_EDIT_TEXT                /* LMB_EDITING_TEXT_INPUT: message = the typed characters (UTF-8) */
} lmb_event_type;

typedef struct lmb_event {
    int type;
    int layer_index;
    lmb_layer* layer;
    int flag;
    int modifiers;
    double x;
    double y;
    double image_x;
    double image_y;
    double value;
    const char* message; /* valid during the callback only */
    int cancel;          /* BEFORE_* events: set to 1 to cancel */
} lmb_event;

typedef void (*lmb_event_callback)(void* user_data, lmb_event* event);

/* ---- the enhanced still for host models (StillEnhanceEvent, lmb/control_panel.h) ---- */
enum {
    LMB_ENHANCE_STEP_MERGE, LMB_ENHANCE_STEP_REPAIR_BLOCKS, LMB_ENHANCE_STEP_DEBLUR, LMB_ENHANCE_STEP_MOTION_DEBLUR,
    LMB_ENHANCE_STEP_DEBLOCK, LMB_ENHANCE_STEP_DERING, LMB_ENHANCE_STEP_DEBAND, LMB_ENHANCE_STEP_DENOISE_SPATIAL,
    LMB_ENHANCE_STEP_DENOISE_TEMPORAL, LMB_ENHANCE_STEP_ANTI_FLICKER, LMB_ENHANCE_STEP_SHADOWS_HIGHLIGHTS, LMB_ENHANCE_STEP_SHARPEN,
    LMB_ENHANCE_STEP_GRAIN, LMB_ENHANCE_STEP_TONE
};
/* During LMB_EVENT_BEFORE_STILL_ENHANCE / STILL_ENHANCE only (else 0 / -1): the id, the frame's
 * media time and the part of the frame the view shows. The frame itself: lmb_layer_copy_image. */
LMB_API int lmb_still_event_info(lmb_box* box, uint64_t* id, double* time, int* x, int* y, int* width, int* height);
/* LMB_EVENT_STILL_ENHANCE only: the built-in result (its size: lmb_layer_get_image_size), and replace it. */
LMB_API int lmb_still_event_copy_result(lmb_box* box, uint8_t* data, int width, int height, int stride);
LMB_API int lmb_still_event_set_result(lmb_box* box, const uint8_t* data, int width, int height, int stride);
/* The host's still (any thread, later): input = 0 replaces the shown frame, 1 (after a cancel)
 * runs the built-in enhancement on it. 1: accepted. */
LMB_API int lmb_playback_provide_still(lmb_box* box, uint64_t id, const uint8_t* data, int width, int height, int stride, int input);

/* One callback per box receives every event; NULL removes it. */
LMB_API void lmb_box_set_event_callback(lmb_box* box, lmb_event_callback callback, void* user_data);

#ifdef __cplusplus
}
#endif

#endif /* LMB_C_API_H */
