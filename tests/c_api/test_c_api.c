/* Tests the C API from plain C (also proves that lmb/c_api.h is valid C). */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lmb/c_api.h"

static int failures = 0;

#define CHECK(expr)                                                         \
    do {                                                                    \
        if (!(expr)) {                                                      \
            printf("    FAILED %s:%d: CHECK(%s)\n", __FILE__, __LINE__, #expr); \
            ++failures;                                                     \
        }                                                                   \
    } while (0)

typedef struct {
    int updates;
    int zooms;
    double lastFactor;
    int layerAdds;
    int layerRemoves;
    int lastIndex;
    char lastError[256];
} Events;

static void on_event(void* user, lmb_event* e) {
    Events* ev = (Events*)user;
    switch (e->type) {
    case LMB_EVENT_UPDATE_REQUEST: ev->updates++; break;
    case LMB_EVENT_ZOOM_CHANGE: ev->zooms++; ev->lastFactor = e->value; break;
    case LMB_EVENT_LAYER_ADD: ev->layerAdds++; ev->lastIndex = e->layer_index; break;
    case LMB_EVENT_LAYER_REMOVE: ev->layerRemoves++; ev->lastIndex = e->layer_index; break;
    case LMB_EVENT_MEDIA_ERROR:
        strncpy(ev->lastError, e->message, sizeof ev->lastError - 1);
        ev->lastError[sizeof ev->lastError - 1] = '\0';
        break;
    default: break;
    }
}

/* Cancels every removal and every zoom above 2x. */
static void veto(void* user, lmb_event* e) {
    int* seen = (int*)user;
    if (e->type == LMB_EVENT_BEFORE_LAYER_REMOVE) {
        (*seen)++;
        e->cancel = 1;
    }
    if (e->type == LMB_EVENT_BEFORE_ZOOM_CHANGE && e->value > 2.0)
        e->cancel = 1;
    if (e->type == LMB_EVENT_BEFORE_MEDIA_LOAD && strcmp(e->message, "/forbidden.png") == 0)
        e->cancel = 1;
}

static void test_cancelable_events(void) {
    int seen = 0;
    lmb_box* box = lmb_box_create();
    lmb_box_set_event_callback(box, veto, &seen);
    lmb_layer* l = lmb_layers_add(box);
    CHECK(lmb_layers_remove(box, 0) == 1); /* canceled */
    CHECK(seen == 1 && lmb_layers_count(box) == 1);
    lmb_layers_clear(box);                  /* canceled too, must not loop forever */
    CHECK(lmb_layers_count(box) == 1);

    unsigned char px[4] = {0, 0, 0, 255};
    lmb_layer_set_image(l, px, 1, 1, 4);
    lmb_zoom_zoom_to(box, 1.5);
    CHECK(fabs(lmb_zoom_get_double(box, LMB_ZOOM_FACTOR) - 1.5) < 1e-12);
    lmb_zoom_zoom_to(box, 3.0);
    CHECK(fabs(lmb_zoom_get_double(box, LMB_ZOOM_FACTOR) - 1.5) < 1e-12);

    CHECK(lmb_layer_load(l, "/forbidden.png") == 0);
    CHECK(lmb_layer_has_error(l) == 0); /* canceled, not failed */
    lmb_box_destroy(box);
}

static void test_groups(void) {
    lmb_box* box = lmb_box_create();
    lmb_layer* g = lmb_layers_add_group(box, "Effects");
    CHECK(lmb_layer_is_group(g) == 1);
    lmb_layer* v = lmb_stack_insert(box, g, 0, 0, "Vignette");
    lmb_layer* sub = lmb_stack_insert(box, g, 1, 1, "Sub");
    CHECK(lmb_stack_count(box, g) == 2);
    CHECK(lmb_stack_count(box, NULL) == 1);
    CHECK(lmb_layer_parent(v) == g && lmb_layer_parent(g) == NULL);
    CHECK(lmb_layers_find(box, "Effects/Vignette") == v);
    CHECK(lmb_stack_find(box, g, "Sub") == sub);
    char path[64];
    lmb_layer_get_path(v, path, sizeof path);
    CHECK(strcmp(path, "Effects/Vignette") == 0);
    CHECK(lmb_stack_insert(box, v, 0, 0, NULL) == NULL); /* a normal layer has no children */
    CHECK(lmb_layer_move_to(box, v, NULL, 0) == 0);
    CHECK(lmb_layer_parent(v) == NULL && lmb_layers_index_of(box, v) == 0);
    CHECK(lmb_layer_move_to(box, g, sub, 0) == 1); /* never into itself */
    CHECK(lmb_layer_set_blend_scope(v, LMB_SCOPE_BELOW_ONLY) == 0 && lmb_layer_get_blend_scope(v) == LMB_SCOPE_BELOW_ONLY);
    CHECK(lmb_layer_set_blend_scope(v, 5) == -1);
    CHECK(lmb_layer_add_tag(v, "overlay") == 1 && lmb_layer_add_tag(v, "overlay") == 0);
    CHECK(lmb_layer_add_tag(sub, "overlay") == 1);
    CHECK(lmb_layer_has_tag(v, "overlay") == 1 && lmb_layer_tag_count(v) == 1);
    {
        char tag[16];
        lmb_layer_get_tag(v, 0, tag, sizeof tag);
        CHECK(strcmp(tag, "overlay") == 0);
        lmb_layer* found[4];
        CHECK(lmb_stack_find_by_tag(box, NULL, "overlay", found, 4) == 2);
        CHECK(found[0] == v && found[1] == sub);
        char err[64];
        CHECK(lmb_layer_save(v, "/tmp/never.png", err, sizeof err) == -1); /* empty layer */
    }
    CHECK(lmb_layer_remove_tag(v, "overlay") == 1 && lmb_layer_has_tag(v, "overlay") == 0);
    CHECK(lmb_stack_remove(box, g, 0) == 0 && lmb_stack_count(box, g) == 0);
    lmb_box_destroy(box);
}

static void test_masks(void) {
    lmb_box* box = lmb_box_create();
    lmb_zoom_set_int(box, LMB_ZOOM_FIT_ON_LOAD, 0);
    lmb_box_set_viewport_size(box, 4, 1);
    lmb_box_set_int(box, LMB_BOX_TRANSPARENCY_BACKGROUND, LMB_TRANSPARENCY_SOLID_COLOR);
    lmb_box_set_color(box, LMB_BOX_TRANSPARENCY_COLOR, 0xFF000000u);
    unsigned char white[16];
    memset(white, 255, sizeof white);
    lmb_layer* l = lmb_layers_add(box);
    lmb_layer_set_image(l, white, 4, 1, 16);
    const int cmds[] = {LMB_PATH_MOVE, LMB_PATH_LINE, LMB_PATH_LINE, LMB_PATH_LINE, LMB_PATH_CLOSE};
    const double xy[] = {0, 0, 2, 0, 2, 1, 0, 1};
    CHECK(lmb_layer_set_vector_mask(l, cmds, 5, xy, 8, LMB_FILL_NONZERO) == 1);
    CHECK(lmb_layer_has_vector_mask(l) == 1);
    CHECK(lmb_layer_set_vector_mask(l, cmds, 5, xy, 7, LMB_FILL_NONZERO) == 0); /* coordinate count mismatch */
    unsigned char frame[16];
    lmb_box_render(box, frame, 4, 1, 16);
    CHECK(frame[2] == 255 && frame[4 * 3 + 2] == 0); /* inside visible, outside hidden */
    lmb_layer_set_mask_inverted(l, 1);
    lmb_box_render(box, frame, 4, 1, 16);
    CHECK(frame[2] == 0 && frame[4 * 3 + 2] == 255);
    lmb_layer_set_mask_enabled(l, 0);
    CHECK(lmb_layer_get_mask_enabled(l) == 0 && lmb_layer_get_mask_inverted(l) == 1);
    CHECK(lmb_layer_set_mask(l, white, 4, 1, 16) == 1 && lmb_layer_has_mask(l) == 1);
    lmb_layer_clear_mask(l);
    lmb_layer_clear_vector_mask(l);
    CHECK(lmb_layer_has_mask(l) == 0 && lmb_layer_has_vector_mask(l) == 0);
    lmb_box_destroy(box);
}

static void test_basics(void) {
    CHECK(lmb_c_api_version() == LMB_C_API_VERSION);
    CHECK(strlen(lmb_version()) >= 5);
    /* NULL handles are harmless */
    lmb_box_destroy(NULL);
    CHECK(lmb_layers_count(NULL) == 0);
    CHECK(lmb_zoom_set_double(NULL, LMB_ZOOM_FACTOR, 2.0) == -1);
    /* decode limits: clamped, read back, restored */
    int64_t px = 0, total = 0;
    lmb_get_decode_limits(&px, &total);
    CHECK(px == (int64_t)1 << 28);
    CHECK(total >= px);
    lmb_set_decode_limits(1000, 10);
    int64_t px2 = 0, total2 = 0;
    lmb_get_decode_limits(&px2, &total2);
    CHECK(px2 == 1000);
    CHECK(total2 == 1000);
    lmb_set_decode_limits(px, total);
    lmb_get_decode_limits(NULL, NULL);
}

static void test_zoom_and_events(void) {
    Events ev;
    memset(&ev, 0, sizeof ev);
    lmb_box* box = lmb_box_create();
    CHECK(box != NULL);
    lmb_box_set_event_callback(box, on_event, &ev);
    lmb_zoom_set_int(box, LMB_ZOOM_FIT_ON_LOAD, 0);
    lmb_box_set_viewport_size(box, 200, 100);

    /* a 4x4 opaque red layer */
    unsigned char px[4 * 4 * 4];
    for (int i = 0; i < 16; ++i) {
        px[i * 4 + 0] = 0; px[i * 4 + 1] = 0; px[i * 4 + 2] = 255; px[i * 4 + 3] = 255;
    }
    lmb_layer* layer = lmb_layers_add(box);
    CHECK(layer != NULL);
    CHECK(ev.layerAdds == 1 && ev.lastIndex == 0);
    CHECK(lmb_layer_set_image(layer, px, 4, 4, 16) == 1);

    int w = 0, h = 0;
    lmb_box_get_content_size(box, &w, &h);
    CHECK(w == 4 && h == 4);

    /* the wheel zooms toward the cursor */
    double ix0, iy0, ix1, iy1;
    lmb_zoom_widget_to_image(box, 3.0, 2.0, &ix0, &iy0);
    CHECK(lmb_box_wheel(box, 3.0, 2.0, 1.0, LMB_MOD_NONE) == 1);
    CHECK(fabs(lmb_zoom_get_double(box, LMB_ZOOM_FACTOR) - 1.25) < 1e-12);
    CHECK(ev.zooms == 1 && fabs(ev.lastFactor - 1.25) < 1e-12);
    lmb_zoom_widget_to_image(box, 3.0, 2.0, &ix1, &iy1);
    CHECK(fabs(ix0 - ix1) < 1e-9 && fabs(iy0 - iy1) < 1e-9);

    /* modifiers */
    CHECK(lmb_zoom_set_int(box, LMB_ZOOM_WHEEL_MODIFIERS, LMB_MOD_CTRL) == 0);
    CHECK(lmb_box_wheel(box, 3.0, 2.0, 1.0, LMB_MOD_NONE) == 0);
    CHECK(lmb_box_wheel(box, 3.0, 2.0, -1.0, LMB_MOD_CTRL) == 1);

    /* pan by dragging */
    lmb_zoom_do(box, LMB_ZOOM_ORIGINAL);
    double ox = lmb_zoom_get_double(box, LMB_ZOOM_OFFSET_X);
    CHECK(lmb_box_mouse_press(box, 10, 10, LMB_BUTTON_LEFT, LMB_MOD_NONE) == 1);
    CHECK(lmb_box_cursor(box) == LMB_CURSOR_CLOSED_HAND);
    lmb_box_mouse_move(box, 25, 10, LMB_MOD_NONE);
    lmb_box_mouse_release(box, 25, 10, LMB_BUTTON_LEFT, LMB_MOD_NONE);
    CHECK(fabs(lmb_zoom_get_double(box, LMB_ZOOM_OFFSET_X) - (ox + 15.0)) < 1e-9);

    /* invalid property ids are rejected */
    CHECK(lmb_zoom_set_int(box, 999, 1) == -1);
    CHECK(lmb_zoom_set_int(box, LMB_ZOOM_PAN_AXIS, 7) == -1);
    CHECK(ev.updates > 0);

    /* render: the image pixel is red, outside is the background color */
    lmb_box_set_color(box, LMB_BOX_BACKGROUND_COLOR, 0xFF00FF00u);
    CHECK(lmb_box_get_color(box, LMB_BOX_BACKGROUND_COLOR) == 0xFF00FF00u);
    lmb_zoom_set_double(box, LMB_ZOOM_OFFSET_X, 0.0);
    lmb_zoom_set_double(box, LMB_ZOOM_OFFSET_Y, 0.0);
    unsigned char* frame = (unsigned char*)malloc(200 * 100 * 4);
    CHECK(lmb_box_render(box, frame, 200, 100, 800) == 0);
    CHECK(frame[0] == 0 && frame[1] == 0 && frame[2] == 255 && frame[3] == 255);
    CHECK(frame[4 * 50 + 1] == 255 && frame[4 * 50 + 2] == 0);
    CHECK(lmb_box_render(box, frame, 200, 100, 10) == -1); /* stride too small */
    free(frame);

    lmb_box_destroy(box);
}

static void test_layers(void) {
    Events ev;
    memset(&ev, 0, sizeof ev);
    lmb_box* box = lmb_box_create();
    lmb_box_set_event_callback(box, on_event, &ev);

    lmb_layer* a = lmb_layers_add(box);
    lmb_layer* b = lmb_layers_add(box);
    lmb_layer_set_name(a, "a");
    lmb_layer_set_name(b, "b");
    char name[8];
    CHECK(lmb_layer_get_name(b, name, sizeof name) == 1 && strcmp(name, "b") == 0);
    CHECK(lmb_layer_get_name(a, NULL, 0) == 1);
    CHECK(lmb_layers_index_of(box, b) == 1);
    CHECK(lmb_layers_move(box, 1, 0) == 0);
    CHECK(lmb_layers_index_of(box, b) == 0);
    CHECK(lmb_layers_at(box, 5) == NULL);
    CHECK(lmb_layers_insert(box, 9) == NULL);
    CHECK(lmb_layers_remove(box, 9) == -1);

    lmb_layer_set_opacity(a, 3.0);
    CHECK(lmb_layer_get_opacity(a) == 1.0);

    /* adjustments: clamped, an event per change, reset */
    CHECK(lmb_layer_adjustments_active(a) == 0);
    CHECK(lmb_layer_set_adjustment(a, LMB_ADJUST_BRIGHTNESS, 7.0) == 1);
    CHECK(lmb_layer_get_adjustment(a, LMB_ADJUST_BRIGHTNESS) == 1.0);
    CHECK(lmb_layer_set_adjustment(a, LMB_ADJUST_HUE, 270.0) == 1 && lmb_layer_get_adjustment(a, LMB_ADJUST_HUE) == -90.0);
    CHECK(lmb_layer_set_adjustment(a, 99, 1.0) == 0);
    CHECK(lmb_layer_adjustments_active(a) == 1);
    lmb_layer_set_adjustment(a, LMB_ADJUST_ENABLED, 0.0);
    CHECK(lmb_layer_adjustments_active(a) == 0 && lmb_layer_get_adjustment(a, LMB_ADJUST_ENABLED) == 0.0);
    lmb_layer_reset_adjustments(a);
    lmb_layer_set_adjustment(a, LMB_ADJUST_ENABLED, 1.0);
    CHECK(lmb_layer_get_adjustment(a, LMB_ADJUST_BRIGHTNESS) == 0.0 && lmb_layer_get_adjustment(a, LMB_ADJUST_CONTRAST) == 1.0);
    CHECK(lmb_layer_set_adjustment(a, LMB_ADJUST_GRAIN_VARIANCE, 5000.0) == 1 && lmb_layer_get_adjustment(a, LMB_ADJUST_GRAIN_VARIANCE) == 1000.0);
    CHECK(lmb_layer_get_adjustment(a, LMB_ADJUST_SHARPEN_RADIUS) == 1.0);
    lmb_layer_reset_adjustments(a);
    /* rotation */
    CHECK(lmb_layer_get_rotation(a) == LMB_ROTATION_NONE);
    CHECK(lmb_layer_set_rotation(a, LMB_ROTATION_270) == 1 && lmb_layer_get_rotation(a) == LMB_ROTATION_270);
    CHECK(lmb_layer_set_rotation(a, 4) == 0);
    {
        /* the turned size vs the decoded pixels */
        int lw = 0, lh = 0, iw = 0, ih = 0;
        lmb_layer_get_size(a, &lw, &lh);
        lmb_layer_get_image_size(a, &iw, &ih);
        CHECK(lw == ih && lh == iw);
        if (iw > 0 && ih > 0) {
            uint8_t* buf = (uint8_t*)malloc((size_t)iw * (size_t)ih * 4u);
            CHECK(lmb_layer_copy_image(a, buf, iw, ih, iw * 4) == 0);
            free(buf);
        }
    }
    lmb_layer_set_rotation(a, LMB_ROTATION_NONE);
    /* layer.transform */
    {
        lmb_layer_set_transform(a, LMB_TRANSFORM_X, 4.0);
        lmb_layer_set_transform(a, LMB_TRANSFORM_SCALE_X, 2.0);
        lmb_layer_set_transform(a, LMB_TRANSFORM_FLIP_VERTICAL, 1.0);
        CHECK(lmb_layer_get_transform(a, LMB_TRANSFORM_X) == 4.0 && lmb_layer_get_transform(a, LMB_TRANSFORM_FLIP_VERTICAL) == 1.0);
        double px = 0.0, py = 0.0;
        lmb_layer_map_transform(a, 1, &px, &py);
        CHECK(px == 4.0);
        lmb_layer_map_transform(a, 0, &px, &py);
        CHECK(px == 0.0 && py == 0.0);
        lmb_layer_reset_transform(a);
        CHECK(lmb_layer_get_transform(a, LMB_TRANSFORM_SCALE_X) == 1.0);
    }
    /* the document: width/height fix it (one side keeps the other), turn, reset */
    {
        int w = -1, hgt = -1;
        lmb_document_reset(box);
        lmb_document_set_width(box, 40);
        lmb_document_get_size(box, &w, &hgt);
        CHECK(w == 0 && hgt == 0); /* the height is still missing */
        lmb_document_set_height(box, 30);
        lmb_document_get_size(box, &w, &hgt);
        CHECK(w == 40 && hgt == 30 && lmb_document_is_automatic(box) == 0);
        lmb_document_set_width(box, 123);
        lmb_document_get_size(box, &w, &hgt);
        CHECK(w == 123 && hgt == 30);
        lmb_document_set_channels(box, 3);
        CHECK(lmb_document_get_channels(box) == 3);
        lmb_document_set_name(box, "doc");
        char docName[16];
        CHECK(lmb_document_get_name(box, docName, 16) == 3 && strcmp(docName, "doc") == 0);
        lmb_document_turn(box, 1);
        lmb_document_get_size(box, &w, &hgt);
        CHECK(w == 30 && hgt == 123);
        lmb_document_reset(box);
        lmb_document_get_size(box, &w, &hgt);
        CHECK(w == 0 && hgt == 0);
        char err[256], warn[256];
        CHECK(lmb_document_load(box, "/nonexistent/x.lmb", err, sizeof err, warn, sizeof warn) == -1 && err[0] != 0);
    }
    CHECK(lmb_layer_set_blend_mode(a, 1) == 0 && lmb_layer_get_blend_mode(a) == 1);
    CHECK(lmb_layer_set_blend_mode(a, 99) == -1);
    lmb_layer_set_visible(a, 0);
    CHECK(lmb_layer_get_visible(a) == 0);

    CHECK(lmb_layer_load(a, "/no/such/file.png") == 0);
    CHECK(lmb_layer_has_error(a) == 1);
    char err[64];
    const int len = lmb_layer_get_error(a, err, sizeof err);
    CHECK(len > 10 && strncmp(err, "cannot open file", 16) == 0);
    CHECK(strncmp(ev.lastError, "cannot open file", 16) == 0);

    lmb_layer_set_visible(a, 1);
    CHECK(lmb_box_message_count(box) == 1);
    {
        char msg[128];
        lmb_box_get_message(box, 0, msg, sizeof msg);
        CHECK(strncmp(msg, "a: cannot open file", 19) == 0);
        lmb_box_set_int(box, LMB_BOX_SHOW_MESSAGES, 0);
        CHECK(lmb_box_message_count(box) == 0);
        lmb_box_set_int(box, LMB_BOX_SHOW_MESSAGES, 1);
    }

    char small[4];
    lmb_layer_get_error(a, small, sizeof small); /* truncated, still terminated */
    CHECK(strlen(small) == 3);

    CHECK(lmb_layers_remove(box, 0) == 0);
    CHECK(ev.layerRemoves == 1 && ev.lastIndex == 0);
    lmb_layers_clear(box);
    CHECK(lmb_layers_count(box) == 0);

    char saveErr[128];
    CHECK(lmb_box_save_png(box, "/tmp/never_written.png", saveErr, sizeof saveErr) == -1);
    CHECK(strlen(saveErr) > 0);
    lmb_box_destroy(box);
}

typedef struct {
    int plays, ends, ticks, skips, frameSkips, durationChanges;
    double from, to, duration;
} PlayEvents;

static void on_play_event(void* user, lmb_event* e) {
    PlayEvents* p = (PlayEvents*)user;
    switch (e->type) {
    case LMB_EVENT_PLAY: p->plays++; break;
    case LMB_EVENT_MEDIA_END: p->ends++; break;
    case LMB_EVENT_TICK_REQUEST: p->ticks++; break;
    case LMB_EVENT_TIME_SKIP: p->skips++; p->from = e->x; p->to = e->y; break;
    case LMB_EVENT_FRAME_SKIP: p->frameSkips += e->flag; break;
    case LMB_EVENT_DURATION_CHANGE: p->durationChanges++; p->duration = e->value; break;
    case LMB_EVENT_BEFORE_TIME_SKIP: if (e->y > 0.5) e->cancel = 1; break;
    default: break;
    }
}

static void test_playback(void) {
    lmb_box* box = lmb_box_create();
    PlayEvents p;
    double start, end;
    clock_t t0;
    memset(&p, 0, sizeof p);
    lmb_box_set_event_callback(box, on_play_event, &p);
    lmb_layer* l = lmb_layers_add(box);
    CHECK(lmb_layer_load(l, LMB_TEST_DATA_DIR "/gif/anim_keep.gif") == 1);
    CHECK(lmb_layer_is_media(l) == 1);
    CHECK(fabs(lmb_layer_get_media_duration(l) - 0.6) < 1e-9);
    CHECK(p.durationChanges == 1 && fabs(p.duration - 0.6) < 1e-9);
    lmb_layer_set_delay(l, 0.25);
    CHECK(fabs(lmb_playback_get_double(box, LMB_PLAYBACK_DURATION) - 0.85) < 1e-9);
    lmb_layer_set_delay(l, 0.0);
    /* seeking, with a veto above 0.5 s */
    CHECK(lmb_playback_set_double(box, LMB_PLAYBACK_CURRENT_TIME, 0.2) == 0);
    CHECK(p.skips == 1 && p.from == 0.0 && p.to == 0.2);
    lmb_playback_set_double(box, LMB_PLAYBACK_CURRENT_TIME, 0.55);
    CHECK(fabs(lmb_playback_get_double(box, LMB_PLAYBACK_CURRENT_TIME) - 0.2) < 1e-9);
    /* frames */
    CHECK(lmb_playback_do(box, LMB_PLAYBACK_NEXT_FRAME) == 0);
    CHECK(fabs(lmb_playback_get_double(box, LMB_PLAYBACK_CURRENT_TIME) - 0.3) < 1e-9);
    CHECK(p.frameSkips == 1);
    /* properties */
    lmb_playback_set_double(box, LMB_PLAYBACK_SPEED, 9.0);
    CHECK(lmb_playback_get_double(box, LMB_PLAYBACK_SPEED) == 5.0);
    lmb_playback_set_double(box, LMB_PLAYBACK_SPEED, 1.0);
    CHECK(lmb_playback_set_int(box, LMB_PLAYBACK_REPEAT, 1) == 0 && lmb_playback_get_int(box, LMB_PLAYBACK_REPEAT) == 1);
    lmb_playback_set_int(box, LMB_PLAYBACK_REPEAT, 0);
    CHECK(lmb_playback_set_int(box, LMB_PLAYBACK_PLAYING, 1) == -1); /* read-only */
    /* time ranges: NaN = open end */
    CHECK(lmb_playback_add_time_range(box, 0.1, NAN) == 0);
    CHECK(lmb_playback_time_range_count(box) == 1);
    CHECK(lmb_playback_get_time_range(box, 0, &start, &end) == 0);
    CHECK(start == 0.1 && isnan(end));
    lmb_playback_clear_time_ranges(box);
    /* real-time playback driven by lmb_box_tick() */
    lmb_playback_do(box, LMB_PLAYBACK_PLAY);
    CHECK(p.plays == 1 && p.ticks == 1 && lmb_box_needs_tick(box) == 1);
    t0 = clock();
    while (lmb_box_needs_tick(box) && (double)(clock() - t0) / CLOCKS_PER_SEC < 3.0)
        lmb_box_tick(box);
    CHECK(p.ends == 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_PLAYING) == 0);
    lmb_box_destroy(box);
}

typedef struct {
    int fullscreen, panel, plays;
    int vetoFullscreen;
} PanelEvents;

static void on_panel_event(void* user, lmb_event* e) {
    PanelEvents* p = (PanelEvents*)user;
    switch (e->type) {
    case LMB_EVENT_FULLSCREEN_CHANGE: p->fullscreen = e->flag ? 1 : -1; break;
    case LMB_EVENT_BEFORE_FULLSCREEN_CHANGE: if (p->vetoFullscreen) e->cancel = 1; break;
    case LMB_EVENT_CONTROL_PANEL_VISIBILITY_CHANGE: p->panel = e->flag ? 1 : -1; break;
    case LMB_EVENT_PLAY: p->plays++; break;
    default: break;
    }
}

static void test_panel(void) {
    lmb_box* box = lmb_box_create();
    PanelEvents p;
    memset(&p, 0, sizeof p);
    lmb_box_set_event_callback(box, on_panel_event, &p);
    lmb_box_set_viewport_size(box, 800, 600);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_PANEL_SHOWN) == 0);
    CHECK(lmb_layer_load(lmb_layers_add(box), LMB_TEST_DATA_DIR "/gif/anim_keep.gif") == 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_PANEL_SHOWN) == 1 && p.panel == 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_PANEL_ENABLED) == 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_PANEL_AUTO_HIDE) == 1);
    CHECK(lmb_playback_get_double(box, LMB_PLAYBACK_PANEL_OPACITY) == 1.0);
    CHECK(lmb_playback_set_double(box, LMB_PLAYBACK_PANEL_AUTO_HIDE_DELAY, 3.5) == 0);
    CHECK(lmb_playback_get_double(box, LMB_PLAYBACK_PANEL_AUTO_HIDE_DELAY) == 3.5);
    CHECK(lmb_playback_set_int(box, LMB_PLAYBACK_PANEL_SHOWN, 0) == -1); /* read-only */
    /* the play button (center of the 68 px panel's control row) while the panel fades in */
    while (lmb_box_needs_tick(box))
        lmb_box_tick(box);
    lmb_box_mouse_move(box, 400, 569, 0);
    CHECK(lmb_box_mouse_press(box, 400, 569, LMB_BUTTON_LEFT, 0) == 1);
    lmb_box_mouse_release(box, 400, 569, LMB_BUTTON_LEFT, 0);
    CHECK(p.plays == 1);
    lmb_playback_do(box, LMB_PLAYBACK_PAUSE);
    /* fullscreen state with a veto */
    p.vetoFullscreen = 1;
    lmb_box_set_int(box, LMB_BOX_FULLSCREEN, 1);
    CHECK(lmb_box_get_int(box, LMB_BOX_FULLSCREEN) == 0 && p.fullscreen == 0);
    p.vetoFullscreen = 0;
    lmb_box_set_int(box, LMB_BOX_FULLSCREEN, 1);
    CHECK(lmb_box_get_int(box, LMB_BOX_FULLSCREEN) == 1 && p.fullscreen == 1);
    lmb_box_set_int(box, LMB_BOX_FULLSCREEN, 0);
    CHECK(p.fullscreen == -1);
    /* what the built-in controls offer */
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_HAS_AUDIO) == 0); /* a GIF */
    CHECK(lmb_playback_set_int(box, LMB_PLAYBACK_HAS_AUDIO, 1) == -1);
    CHECK(lmb_playback_set_int(box, LMB_PLAYBACK_ALLOW_SPEED_CHANGE, 0) == 0);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_ALLOW_SPEED_CHANGE) == 0);
    CHECK(lmb_box_set_int(box, LMB_BOX_ALLOW_FULLSCREEN, 0) == 0 && lmb_box_get_int(box, LMB_BOX_ALLOW_FULLSCREEN) == 0);
    /* hardware decoding: off by default (nothing is decoded here, the GPU stays untouched) */
    CHECK(lmb_box_get_int(box, LMB_BOX_HARDWARE_DECODING) == LMB_HWDEC_OFF);
    CHECK(lmb_box_set_int(box, LMB_BOX_HARDWARE_DECODING, LMB_HWDEC_CUDA) == 0 && lmb_box_get_int(box, LMB_BOX_HARDWARE_DECODING) == LMB_HWDEC_CUDA);
    CHECK(lmb_box_set_int(box, LMB_BOX_HARDWARE_DECODING, 99) == -1);
    CHECK(lmb_box_set_int(box, LMB_BOX_HARDWARE_DECODING, LMB_HWDEC_OFF) == 0);
    CHECK(lmb_layer_is_hardware_decoded(NULL) == 0);
    /* keyboard: Tab into the panel, to the play button, Space */
    lmb_box_focus_in(box, LMB_FOCUS_TAB);
    CHECK(lmb_box_wants_key(box, LMB_KEY_TAB, 0) == 1);
    CHECK(lmb_box_key_press(box, LMB_KEY_TAB, 0, 0) == 1); /* stop */
    CHECK(lmb_box_key_press(box, LMB_KEY_TAB, 0, 0) == 1); /* play (no frame step: allowed? yes -> prev) */
    lmb_box_focus_out(box);
    CHECK(lmb_box_key_press(box, LMB_KEY_TAB, 0, 0) == 0); /* no panel focus: the host moves on */
    CHECK(lmb_box_key_press(box, 'A', 0, 0) == 0);
    /* HiDPI */
    lmb_box_set_device_pixel_ratio(box, 2.0);
    CHECK(lmb_box_get_device_pixel_ratio(box) == 2.0);
    lmb_playback_set_int(box, LMB_PLAYBACK_PANEL_ENABLED, 0);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_PANEL_SHOWN) == 0 && p.panel == -1);
    lmb_box_destroy(box);
}

typedef struct {
    int adds, removes, moves;
    double lastX, lastY;
    int lastIndex;
} MarkerEvents;

static void on_marker_event(void* user, lmb_event* e) {
    MarkerEvents* m = (MarkerEvents*)user;
    switch (e->type) {
    case LMB_EVENT_MARKER_ADD: m->adds++; m->lastIndex = e->flag; m->lastX = e->image_x; m->lastY = e->image_y; break;
    case LMB_EVENT_MARKER_REMOVE: m->removes++; m->lastIndex = e->flag; break;
    case LMB_EVENT_MARKER_MOVE: m->moves++; m->lastIndex = e->flag; m->lastX = e->image_x; break;
    case LMB_EVENT_BEFORE_MARKER_ADD: if (e->image_x < 0) e->cancel = 1; break;    /* no markers left of the image */
    case LMB_EVENT_BEFORE_MARKER_MOVE: if (e->image_x > 1000) e->cancel = 1; break;
    default: break;
    }
}

static void test_markers(void) {
    lmb_box* box = lmb_box_create();
    MarkerEvents ev;
    memset(&ev, 0, sizeof ev);
    lmb_box_set_event_callback(box, on_marker_event, &ev);
    CHECK(lmb_markers_get_int(box, LMB_MARKERS_ENABLED) == 0);
    CHECK(lmb_markers_get_int(box, LMB_MARKERS_MODIFIERS) == LMB_MOD_CTRL);
    CHECK(lmb_markers_add(box, 10, 20) == 0 && ev.adds == 1 && ev.lastX == 10 && ev.lastY == 20);
    CHECK(lmb_markers_add(box, 30, 40) == 1 && ev.lastIndex == 1);
    CHECK(lmb_markers_add(box, -5, 40) == -1 && ev.adds == 2); /* canceled */
    CHECK(lmb_markers_count(box) == 2);
    double x = 0, y = 0;
    CHECK(lmb_markers_get(box, 1, &x, &y) == 0 && x == 30 && y == 40);
    CHECK(lmb_markers_get(box, 2, &x, &y) == -1);
    CHECK(lmb_markers_move(box, 1, 35, 45) == 0 && ev.moves == 1 && ev.lastX == 35);
    CHECK(lmb_markers_move(box, 1, 2000, 45) == -1); /* canceled */
    CHECK(lmb_markers_nearest(box, 12, 22, INFINITY) == 0);
    CHECK(lmb_markers_nearest(box, 100, 100, 5.0) == -1);
    CHECK(lmb_markers_remove_near(box, 34, 44, INFINITY) == 1 && ev.removes == 1 && ev.lastIndex == 1);
    CHECK(lmb_markers_remove(box, 5) == -1);
    CHECK(lmb_markers_set_int(box, LMB_MARKERS_STYLE, LMB_MARKER_DOT) == 0 && lmb_markers_get_int(box, LMB_MARKERS_STYLE) == LMB_MARKER_DOT);
    CHECK(lmb_markers_set_int(box, LMB_MARKERS_STYLE, 99) == -1);
    CHECK(lmb_markers_set_double(box, LMB_MARKERS_SIZE, 9.5) == 0 && lmb_markers_get_double(box, LMB_MARKERS_SIZE) == 9.5);
    CHECK(lmb_markers_set_color(box, 0xFF00FF00u) == 0 && lmb_markers_get_color(box) == 0xFF00FF00u);
    CHECK(lmb_markers_color_of(box, 0) == 0xFF00FF00u);
    {
        const uint32_t seq[2] = {0xFFFF0000u, 0xFF0000FFu};
        uint32_t back[4] = {0, 0, 0, 0};
        CHECK(lmb_markers_get_color_sequence(box, NULL, 0) == 8); /* the default sequence */
        CHECK(lmb_markers_set_color_sequence(box, seq, 2) == 0);
        CHECK(lmb_markers_get_color_sequence(box, back, 4) == 2 && back[1] == 0xFF0000FFu);
        CHECK(lmb_markers_set_int(box, LMB_MARKERS_COLOR_MODE, LMB_MARKER_COLOR_SEQUENCE) == 0);
        CHECK(lmb_markers_color_of(box, 0) == 0xFFFF0000u);
    }
    lmb_markers_enter_mode(box);
    CHECK(lmb_markers_mode_active(box) == 1);
    lmb_markers_exit_mode(box);
    lmb_markers_add(box, 1, 1);
    lmb_markers_remove_all(box);
    CHECK(lmb_markers_count(box) == 0 && ev.removes == 3);
    lmb_box_destroy(box);
}

static void test_sync(void) {
    lmb_box* a = lmb_box_create();
    lmb_box* b = lmb_box_create();
    unsigned char px[4 * 10 * 10];
    memset(px, 200, sizeof px);
    lmb_box_set_viewport_size(a, 100, 100);
    lmb_box_set_viewport_size(b, 100, 100);
    lmb_layer_set_image(lmb_layers_add(a), px, 10, 10, 40);
    lmb_layer_set_image(lmb_layers_add(b), px, 10, 10, 40);
    CHECK(lmb_sync_get_int(a, LMB_SYNC_ZOOM) == 1 && lmb_sync_get_int(a, LMB_SYNC_MODE) == LMB_SYNC_RELATIVE);
    CHECK(lmb_sync_set_int(a, LMB_SYNC_MODE, 7) == -1);
    lmb_box_sync_with(b, a);
    CHECK(lmb_box_synced_count(a) == 1 && lmb_box_synced_box(a, 0) == b && lmb_box_synced_box(a, 1) == NULL);
    lmb_zoom_set_double(a, LMB_ZOOM_FACTOR, 4.0);
    CHECK(lmb_zoom_get_double(b, LMB_ZOOM_FACTOR) == 4.0);
    lmb_markers_add(b, 3, 4);
    CHECK(lmb_markers_count(a) == 1);
    CHECK(lmb_sync_set_int(b, LMB_SYNC_ZOOM, 0) == 0);
    lmb_zoom_set_double(a, LMB_ZOOM_FACTOR, 2.0);
    CHECK(lmb_zoom_get_double(b, LMB_ZOOM_FACTOR) == 4.0);
    /* minimap */
    CHECK(lmb_minimap_get_int(a, LMB_MINIMAP_VISIBLE) == 0 && lmb_minimap_get_int(a, LMB_MINIMAP_CORNER) == LMB_MINIMAP_TOP_RIGHT);
    CHECK(lmb_minimap_set_int(a, LMB_MINIMAP_VISIBLE, 1) == 0);
    CHECK(lmb_minimap_get_int(a, LMB_MINIMAP_SHOWN) == 0); /* the whole image is in view */
    lmb_zoom_set_double(a, LMB_ZOOM_FACTOR, 30.0);
    CHECK(lmb_minimap_get_int(a, LMB_MINIMAP_SHOWN) == 0); /* 200 px: no room in 100x100 */
    CHECK(lmb_minimap_set_double(a, LMB_MINIMAP_SIZE, 50) == 0);
    CHECK(lmb_minimap_get_int(a, LMB_MINIMAP_SHOWN) == 1);
    CHECK(lmb_minimap_set_int(a, LMB_MINIMAP_CORNER, 9) == -1);
    CHECK(lmb_minimap_set_int(a, LMB_MINIMAP_SHOWN, 0) == -1);
    CHECK(lmb_minimap_get_double(a, LMB_MINIMAP_SIZE) == 50);
    /* dock areas */
    {
        double x = 0, y = 0, w = 0, h = 0;
        CHECK(lmb_dock_get_int(a, LMB_DOCK_LEFT, LMB_DOCK_ENABLED) == 0);
        CHECK(lmb_dock_set_int(a, LMB_DOCK_LEFT, LMB_DOCK_ENABLED, 1) == 0);
        CHECK(lmb_dock_set_double(a, LMB_DOCK_LEFT, LMB_DOCK_SIZE, 30) == 0 && lmb_dock_get_double(a, LMB_DOCK_LEFT, LMB_DOCK_SIZE) == 30);
        CHECK(lmb_dock_set_int(a, LMB_DOCK_LEFT, LMB_DOCK_MODE, LMB_DOCK_PINNED) == 0);
        CHECK(lmb_dock_geometry(a, LMB_DOCK_LEFT, &x, &y, &w, &h) == 1 && x == 0 && w == 30 && h == 100);
        lmb_docks_free_area(a, &x, &y, &w, &h);
        CHECK(x == 30 && w == 70);
        CHECK(lmb_dock_set_int(a, LMB_DOCK_LEFT, LMB_DOCK_MODE, 9) == -1);
        CHECK(lmb_dock_set_int(a, 7, LMB_DOCK_MODE, 0) == -1);
        CHECK(lmb_dock_set_int(a, LMB_DOCK_TOP, LMB_DOCK_ENABLED, 1) == 0 && lmb_dock_set_int(a, LMB_DOCK_TOP, LMB_DOCK_MODE, LMB_DOCK_HIDDEN) == 0);
        CHECK(lmb_dock_set_double(a, LMB_DOCK_TOP, LMB_DOCK_SLIDE_TIME, 0) == 0);
        lmb_dock_show(a, LMB_DOCK_TOP);
        CHECK(lmb_dock_get_int(a, LMB_DOCK_TOP, LMB_DOCK_SHOWN) == 1 && lmb_dock_get_double(a, LMB_DOCK_TOP, LMB_DOCK_PROGRESS) == 1.0);
        lmb_docks_hide_all(a);
        CHECK(lmb_dock_get_int(a, LMB_DOCK_TOP, LMB_DOCK_SHOWN) == 0);
        lmb_box_dock_hover(a, LMB_DOCK_TOP, 1);
        lmb_box_dock_hover(a, LMB_DOCK_TOP, 0);
        lmb_dock_set_int(a, LMB_DOCK_LEFT, LMB_DOCK_ENABLED, 0);
        lmb_dock_set_int(a, LMB_DOCK_TOP, LMB_DOCK_ENABLED, 0);
    }
    /* fullscreen monitor */
    CHECK(lmb_box_get_int(a, LMB_BOX_FULLSCREEN_SCREEN) == -1);
    CHECK(lmb_box_set_int(a, LMB_BOX_FULLSCREEN_SCREEN, 2) == 0 && lmb_box_get_int(a, LMB_BOX_FULLSCREEN_SCREEN) == 2);
    CHECK(lmb_box_set_int(a, LMB_BOX_FULLSCREEN_SCREEN, -9) == 0 && lmb_box_get_int(a, LMB_BOX_FULLSCREEN_SCREEN) == -1);
    /* enhanced still frames */
    CHECK(lmb_playback_get_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT) == 1 && lmb_playback_get_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS) == 0);
    CHECK(lmb_playback_set_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS, 20) == 0 && lmb_playback_get_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS) == 8);
    CHECK(lmb_playback_set_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS, -3) == 0 && lmb_playback_get_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS) == 0);
    CHECK(lmb_playback_set_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT, 0) == 0 && lmb_playback_get_int(a, LMB_PLAYBACK_STILL_ENHANCEMENT) == 0);
    CHECK(lmb_layer_is_still_enhanced(lmb_layers_at(a, 0)) == 0);
    /* hotkeys */
    {
        int keys[4], mods[4], acts[4], k = 0, m = 0;
        const int plusCtrl[1] = {'+'}, ctrl[1] = {LMB_MOD_CTRL};
        CHECK(lmb_hotkeys_get_int(a, LMB_HOTKEYS_ENABLED) == 1);
        CHECK(lmb_hotkeys_get(a, LMB_HOTKEY_PLAY_PAUSE, keys, mods, 4) == 2 && keys[0] == ' ' && mods[0] == 0);
        CHECK(lmb_hotkeys_action_for(a, ' ', 0) == LMB_HOTKEY_PLAY_PAUSE);
        CHECK(lmb_hotkeys_set(a, LMB_HOTKEY_ZOOM_IN, plusCtrl, ctrl, 1) == 0);
        CHECK(lmb_hotkeys_action_for(a, '+', 0) == -1 && lmb_hotkeys_action_for(a, '+', LMB_MOD_CTRL) == LMB_HOTKEY_ZOOM_IN);
        CHECK(lmb_hotkeys_set(a, LMB_HOTKEY_COUNT, NULL, NULL, 0) == -1);
        CHECK(lmb_hotkeys_conflict_count(a) == 0);
        CHECK(lmb_hotkeys_set(a, LMB_HOTKEY_ZOOM_FIT, (const int[]){' '}, NULL, 1) == 0);
        CHECK(lmb_hotkeys_conflict_count(a) == 1);
        CHECK(lmb_hotkeys_get_conflict(a, 0, &k, &m, acts, 4) == 2 && k == ' ' && acts[0] == LMB_HOTKEY_ZOOM_FIT &&
              acts[1] == LMB_HOTKEY_PLAY_PAUSE);
        CHECK(lmb_hotkeys_trigger(a, LMB_HOTKEY_TOGGLE_MINIMAP) == 1 && lmb_minimap_get_int(a, LMB_MINIMAP_VISIBLE) == 0);
        CHECK(lmb_hotkeys_set_double(a, LMB_HOTKEYS_SEEK_STEP, 3.0) == 0 && lmb_hotkeys_get_double(a, LMB_HOTKEYS_SEEK_STEP) == 3.0);
        lmb_hotkeys_reset(a);
        CHECK(lmb_hotkeys_conflict_count(a) == 0);
        lmb_hotkeys_clear(a);
        CHECK(lmb_hotkeys_action_for(a, ' ', 0) == -1);
    }
    lmb_box_destroy(b); /* leaves the group */
    CHECK(lmb_box_synced_count(a) == 0);
    lmb_box_destroy(a);
}

/* a custom panel over C callbacks: a red bar over the bottom 10 rows */
static int bar_detached = 0, bar_presses = 0;
static int bar_available(void* u) { (void)u; return 1; }
static int bar_shown(void* u) { (void)u; return 1; }
static void bar_area(void* u, double* x, double* y, double* w, double* h) {
    (void)u;
    *x = 0; *y = 30; *w = 40; *h = 10;
}
static void bar_render(void* u, unsigned char* data, int width, int height, int stride) {
    (void)u;
    lmb_painter* p = lmb_painter_create(data, width, height, stride, 1.0, 0.0, 0.0);
    const double rect[] = {0, 0, 30, 1, 40, 30, 1, 40, 40, 1, 0, 40, 4};
    lmb_painter_fill_path(p, rect, (int)(sizeof rect / sizeof rect[0]), 0xffff0000u);
    lmb_painter_destroy(p);
}
static int bar_press(void* u, double x, double y, int button, int mods) {
    (void)u; (void)x; (void)button; (void)mods;
    if (y < 30) return 0;
    ++bar_presses;
    return 1;
}
static void bar_detach(void* u) { (void)u; ++bar_detached; }

static void test_custom_panel(void) {
    lmb_box* box = lmb_box_create();
    lmb_box_set_viewport_size(box, 40, 40);
    lmb_panel_callbacks cb;
    memset(&cb, 0, sizeof cb);
    cb.available = bar_available;
    cb.shown = bar_shown;
    cb.area = bar_area;
    cb.render = bar_render;
    cb.mouse_press = bar_press;
    cb.detach = bar_detach;
    lmb_control_panel_set_custom(box, &cb);
    CHECK(lmb_control_panel_is_custom(box) == 1);
    unsigned char px[40 * 40 * 4];
    CHECK(lmb_box_render(box, px, 40, 40, 160) == 0);
    {
        const unsigned char* p = px + 35 * 160 + 20 * 4; /* BGRA */
        CHECK(p[2] == 255 && p[1] == 0 && p[0] == 0 && p[3] == 255);
    }
    CHECK(lmb_box_mouse_press(box, 10, 35, LMB_BUTTON_LEFT, 0) == 1);
    CHECK(lmb_box_mouse_press(box, 10, 5, LMB_BUTTON_LEFT, 0) == 0 || bar_presses == 1);
    CHECK(bar_presses == 1);
    CHECK(lmb_painter_text_width("12", 10.0) > 0.0);
    lmb_control_panel_set_custom(box, NULL);
    CHECK(bar_detached == 1 && lmb_control_panel_is_custom(box) == 0);
    lmb_box_destroy(box);
}

static int draw_calls = 0;
static void draw_cb(void* user, lmb_painter* p, int w, int h) {
    (void)user; (void)p;
    if (w == 4 && h == 4) ++draw_calls;
}

static void test_editing(void) {
    lmb_box* box = lmb_box_create();
    lmb_layer* l = lmb_layers_add(box);
    uint8_t px[4 * 4 * 4];
    memset(px, 255, sizeof px);
    CHECK(lmb_layer_set_image(l, px, 4, 4, 16) == 1);
    uint8_t* data = NULL;
    int w = 0, h = 0, stride = 0;
    CHECK(lmb_layer_lock_pixels(l, &data, &w, &h, &stride) == 0 && data && w == 4 && stride == 16);
    data[0] = 7;
    lmb_layer_unlock_pixels(l, 0, 0, 1, 1);
    CHECK(lmb_layer_pixels_modified(l) == 1);
    lmb_layer_set_edit_locked(l, 1);
    CHECK(lmb_layer_lock_pixels(l, &data, &w, &h, &stride) == -1);
    CHECK(lmb_editing_set_int(box, LMB_EDITING_ENABLED, 1) == 0 && lmb_editing_get_int(box, LMB_EDITING_ENABLED) == 1);
    CHECK(lmb_box_set_int(box, LMB_BOX_DOUBLE_CLICK_ACTION, 1) == 0 && lmb_box_get_int(box, LMB_BOX_DOUBLE_CLICK_ACTION) == 1);
    /* overlays and the draw callback */
    {
        lmb_overlay* o = lmb_overlays_add(box);
        CHECK(o != NULL && lmb_overlays_count(box) == 1);
        const double rect[] = {0, 0, 0, 1, 2, 0, 1, 2, 2, 1, 0, 2, 4};
        lmb_overlay_set_path(o, rect, (int)(sizeof rect / sizeof rect[0]));
        lmb_overlay_set_color(o, LMB_OVERLAY_FILL_COLOR, 0xff00ff00u);
        lmb_overlay_set_double(o, LMB_OVERLAY_STROKE_WIDTH, 0.0);
        lmb_overlay_set_double(o, LMB_OVERLAY_BLINK_INTERVAL, 0.5);
        CHECK(lmb_overlay_get_double(o, LMB_OVERLAY_BLINK_INTERVAL) == 0.5);
        CHECK(lmb_box_needs_tick(box));
        lmb_overlay_restart_blink(o);
        lmb_overlay_set_double(o, LMB_OVERLAY_BLINK_INTERVAL, 0.0);
        CHECK(lmb_overlay_get_color(o, LMB_OVERLAY_FILL_COLOR) == 0xff00ff00u);
        lmb_overlay_set_int(o, LMB_OVERLAY_SPACE, 1);
        CHECK(lmb_overlay_get_int(o, LMB_OVERLAY_SPACE) == 1);
        lmb_box_set_viewport_size(box, 4, 4);
        uint8_t out[4 * 4 * 4];
        CHECK(lmb_box_render(box, out, 4, 4, 16) == 0);
        CHECK(out[1] == 255 && out[0] == 0); /* green at (0, 0) */
        lmb_box_set_draw_overlay_callback(box, draw_cb, NULL);
        CHECK(lmb_box_render(box, out, 4, 4, 16) == 0 && draw_calls == 1);
        lmb_box_set_draw_overlay_callback(box, NULL, NULL);
        CHECK(lmb_overlays_remove(box, o) == 1 && lmb_overlays_count(box) == 0);
    }
    lmb_box_destroy(box);
}

static void test_time_range_selection(void) {
    lmb_box* box = lmb_box_create();
    /* without media: the API still keeps ranges and the selection */
    lmb_playback_add_time_range(box, 0.0, 1.0);
    lmb_playback_add_time_range(box, 2.0, 3.0);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_SELECTED_TIME_RANGE) == -1);
    lmb_playback_set_int(box, LMB_PLAYBACK_SELECTED_TIME_RANGE, 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_SELECTED_TIME_RANGE) == 1);
    lmb_playback_set_int(box, LMB_PLAYBACK_PLAY_SELECTED_TIME_RANGE_ONLY, 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_PLAY_SELECTED_TIME_RANGE_ONLY) == 1);
    CHECK(lmb_playback_remove_selected_time_range(box) == 1);
    CHECK(lmb_playback_time_range_count(box) == 1 && lmb_playback_get_int(box, LMB_PLAYBACK_SELECTED_TIME_RANGE) == -1);
    CHECK(lmb_playback_select_next_time_range(box) == 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_SELECTED_TIME_RANGE) == 0);
    CHECK(lmb_playback_mark_time_range_start(box) == 1);
    CHECK(lmb_playback_get_int(box, LMB_PLAYBACK_HOVER_PREVIEW) == 1);
    lmb_playback_set_double(box, LMB_PLAYBACK_HOVER_PREVIEW_WIDTH, 1000.0);
    CHECK(lmb_playback_get_double(box, LMB_PLAYBACK_HOVER_PREVIEW_WIDTH) == 480.0);
    lmb_box_destroy(box);
}

/* a made-up format: "LMBX", width, height (one byte each), then straight RGBA */
static int lmbx_probe(void* user, const uint8_t* data, size_t size) {
    (void)user;
    return size >= 4 && memcmp(data, "LMBX", 4) == 0;
}
static int lmbx_load(void* user, const uint8_t* data, size_t size, lmb_image_sink* sink) {
    int w, h;
    ++*(int*)user;
    if (size < 6) {
        lmb_image_sink_set_error(sink, "lmbx: too short");
        return 0;
    }
    w = data[4];
    h = data[5];
    if (size < 6 + (size_t)w * (size_t)h * 4) {
        lmb_image_sink_set_error(sink, "lmbx: truncated");
        return 0;
    }
    return lmb_image_sink_set_pixels(sink, data + 6, w, h, w * 4, LMB_PIXELS_RGBA);
}

/* "ANI2": two 1x1 frames (red, then blue), 300 ms each */
static int ani_probe(void* user, const uint8_t* data, size_t size) {
    (void)user;
    return size >= 4 && memcmp(data, "ANI2", 4) == 0;
}
static int ani_load(void* user, const uint8_t* data, size_t size, lmb_image_sink* sink) {
    const uint8_t red[4] = {255, 0, 0, 255}, blue[4] = {0, 0, 255, 255};
    (void)user, (void)data, (void)size;
    return lmb_image_sink_add_frame(sink, red, 1, 1, 4, LMB_PIXELS_RGBA, 300) &&
           lmb_image_sink_add_frame(sink, blue, 1, 1, 4, LMB_PIXELS_RGBA, 300);
}

static void test_animated_loader(void) {
    lmb_box* box = lmb_box_create();
    lmb_layer* layer = lmb_layers_add(box);
    CHECK(lmb_register_image_loader("ANI2", NULL, ani_probe, ani_load, NULL) == 1);
    CHECK(lmb_layer_load_from_memory(layer, "ANI2", 4) == 1);
    CHECK(lmb_layer_is_media(layer) == 1);
    CHECK(fabs(lmb_layer_get_media_duration(layer) - 0.6) < 1e-9);
    lmb_reset_image_loaders();
    lmb_box_destroy(box);
}

static void test_image_loaders(void) {
    int loads = 0, i, n = lmb_image_loader_count();
    char name[32];
    const uint8_t good[6 + 8] = {'L', 'M', 'B', 'X', 2, 1, 255, 0, 0, 255, 0, 0, 255, 128};
    const uint8_t bad[6] = {'L', 'M', 'B', 'X', 9, 9};
    lmb_box* box = lmb_box_create();
    lmb_layer* layer;
    uint8_t px[8];
    CHECK(n == 15);
    CHECK(lmb_image_loader_name(0, name, sizeof name) == 3 && strcmp(name, "PNG") == 0);
    CHECK(lmb_register_image_loader("LMBX", ".lmbx;LMBY", lmbx_probe, lmbx_load, &loads) == 1);
    CHECK(lmb_image_loader_count() == n + 1);
    lmb_image_loader_name(0, name, sizeof name);
    CHECK(strcmp(name, "LMBX") == 0);
    layer = lmb_layers_add(box);
    CHECK(lmb_layer_load_from_memory(layer, good, sizeof good) == 1);
    CHECK(loads == 1);
    CHECK(lmb_layer_copy_image(layer, px, 2, 1, 8) == 0);
    CHECK(px[0] == 0 && px[1] == 0 && px[2] == 255 && px[3] == 255); /* red, BGRA */
    CHECK(px[4] == 128 && px[5] == 0 && px[6] == 0 && px[7] == 128);  /* blue at half alpha, premultiplied */
    CHECK(lmb_layer_load_from_memory(layer, bad, sizeof bad) == 0);
    lmb_layer_get_error(layer, name, sizeof name);
    CHECK(strcmp(name, "lmbx: truncated") == 0);
    /* removing it: the format is unknown again; built-ins can be removed and reset too */
    CHECK(lmb_unregister_image_loader("LMBX") == 1 && lmb_unregister_image_loader("LMBX") == 0);
    CHECK(lmb_layer_load_from_memory(layer, good, sizeof good) == 0);
    CHECK(lmb_unregister_image_loader("TGA") == 1 && lmb_image_loader_count() == n - 1);
    lmb_reset_image_loaders();
    CHECK(lmb_image_loader_count() == n);
    for (i = 0; i < n; ++i)
        CHECK(lmb_image_loader_name(i, name, sizeof name) > 0);
    lmb_box_destroy(box);
}

static void test_color_management(void) {
    static uint8_t p3[4096], buf[4096];
    char text[64];
    int model = -1, output = -1, n = lmb_color_profile_builtin("Display P3", p3, sizeof p3);
    lmb_box* box = lmb_box_create();
    lmb_layer* layer = lmb_layers_add(box);
    uint8_t px[4] = {0, 0, 255, 255}; /* red, BGRA */
    CHECK(n > 128 && n < (int)sizeof p3);
    CHECK(lmb_color_profile_builtin("no such profile", p3, sizeof p3) == 0);
    CHECK(lmb_color_profile_info(p3, (size_t)n, &model, &output, text, sizeof text) == 1);
    CHECK(model == LMB_COLOR_MODEL_RGB && output == 1);
    CHECK(lmb_color_profile_description(p3, (size_t)n, text, sizeof text) == 10 && strcmp(text, "Display P3") == 0);
    CHECK(lmb_color_profile_info(px, sizeof px, NULL, NULL, text, sizeof text) == 0 && text[0] != 0);
    /* document and display */
    CHECK(lmb_document_set_color_profile(box, p3, (size_t)n) == 1);
    CHECK(lmb_document_get_color_profile(box, buf, sizeof buf) == n && memcmp(buf, p3, (size_t)n) == 0);
    CHECK(lmb_document_set_color_profile(box, px, sizeof px) == 0); /* not a profile */
    CHECK(lmb_box_get_display_profile(box, buf, sizeof buf) == 0);
    CHECK(lmb_box_set_display_profile(box, p3, (size_t)n) == 1);
    CHECK(lmb_box_get_display_profile(box, buf, sizeof buf) == n);
    CHECK(lmb_box_set_display_profile(box, NULL, 0) == 1);
    /* a layer: the file's profile */
    CHECK(lmb_layer_load(layer, LMB_TEST_DATA_DIR "/icc/embedded_adobe.png") == 1);
    CHECK(lmb_layer_get_color_profile(layer, buf, sizeof buf) > 128);
    CHECK(lmb_layer_get_color_managed(layer) == 1);
    lmb_layer_set_color_managed(layer, 0);
    CHECK(lmb_layer_get_color_managed(layer) == 0);
    CHECK(lmb_layer_set_color_profile(layer, NULL, 0) == 1 && lmb_layer_get_color_profile(layer, buf, sizeof buf) == 0);
    /* pixels: sRGB red in P3 is less saturated */
    CHECK(lmb_convert_colors(px, 1, 1, 4, NULL, 0, p3, (size_t)n) == 1);
    CHECK(px[2] < 255 && px[2] > 200 && px[1] > 20 && px[3] == 255);
    lmb_box_destroy(box);
}

/* the enhanced still for host models: cancel all, then provide the host's picture */
typedef struct {
    lmb_box* box;
    uint64_t id;
    int steps;
    int infoOk;
    int afters;
} StillHook;

static void stillCallback(void* user, lmb_event* e) {
    StillHook* h = (StillHook*)user;
    if (e->type == LMB_EVENT_BEFORE_STILL_ENHANCE) {
        uint64_t id = 0;
        int x, y, w, hh;
        double t = -1;
        h->infoOk = lmb_still_event_info(h->box, &id, &t, &x, &y, &w, &hh) == 0 && id == (uint64_t)e->value && t >= 0 && w > 0 && hh > 0;
        h->id = id;
        h->steps = e->flag;
        e->cancel = 1; /* the host makes it */
    } else if (e->type == LMB_EVENT_STILL_ENHANCE) {
        ++h->afters;
    }
}

static void test_still_hook(void) {
    lmb_box* box = lmb_box_create();
    StillHook h = {box, 0, 0, 0, 0};
    lmb_layer* l = lmb_layers_add(box);
    CHECK(lmb_still_event_info(box, NULL, NULL, NULL, NULL, NULL, NULL) == -1); /* (outside the events) */
    if (lmb_layer_load(l, LMB_TEST_DATA_DIR "/video/noisy_static.mp4") != 1) {
        printf("    (no FFmpeg: the still hook test skipped)\n");
        lmb_box_destroy(box);
        return;
    }
    lmb_box_set_event_callback(box, stillCallback, &h);
    lmb_playback_set_double(box, LMB_PLAYBACK_CURRENT_TIME, 0.2);
    clock_t t0 = clock();
    while (h.id == 0 && (double)(clock() - t0) / CLOCKS_PER_SEC < 5.0)
        lmb_box_tick(box);
    CHECK(h.id != 0 && h.infoOk);
    CHECK((h.steps & (1 << LMB_ENHANCE_STEP_MERGE)) != 0);
    int w = 0, hh = 0;
    lmb_layer_get_image_size(l, &w, &hh);
    uint8_t* px = (uint8_t*)malloc((size_t)w * (size_t)hh * 4u);
    CHECK(lmb_layer_copy_image(l, px, w, hh, w * 4) == 0);
    for (int i = 0; i < w * hh * 4; i += 4)
        px[i + 1] = 7; /* the "model" */
    CHECK(lmb_playback_provide_still(box, h.id + 50, px, w, hh, w * 4, 0) == 0);
    CHECK(lmb_playback_provide_still(box, h.id, px, w, hh, w * 4, 0) == 1);
    t0 = clock();
    while (lmb_box_needs_tick(box) && (double)(clock() - t0) / CLOCKS_PER_SEC < 5.0)
        lmb_box_tick(box);
    CHECK(lmb_layer_is_still_enhanced(l) == 1 && h.afters == 0);
    CHECK(lmb_layer_copy_image(l, px, w, hh, w * 4) == 0 && px[(10 * w + 10) * 4 + 1] == 7);
    free(px);
    lmb_box_destroy(box);
}

static void test_layer_style(void) {
    lmb_box* box = lmb_box_create();
    lmb_layer* l = lmb_layers_add(box);
    unsigned char px[16 * 16 * 4];
    memset(px, 255, sizeof px);
    lmb_layer_set_image(l, px, 16, 16, 64);
    /* a pattern overlay with one pattern, and a drop shadow */
    unsigned char pat[2 * 2 * 4] = {0, 0, 255, 255, 255, 0, 0, 255, 255, 0, 0, 255, 0, 0, 255, 255};
    lmb_style_pattern p = {pat, 2, 2, 8};
    char error[128] = "";
    CHECK(lmb_layer_set_style_json(l, "{\"dropShadow\": {\"enabled\": true, \"distance\": 3}, \"patternOverlay\": {\"enabled\": true, \"fill\": {\"pattern\": 0}}}",
                                   &p, 1, error, (int)sizeof error) == 1);
    CHECK(lmb_layer_set_style_json(l, "[1]", NULL, 0, error, (int)sizeof error) == 0);
    CHECK(error[0] != 0);
    char json[8192];
    CHECK(lmb_layer_get_style_json(l, json, (int)sizeof json) > 0);
    CHECK(strstr(json, "\"distance\":3") != NULL);
    int w = 0, h = 0;
    CHECK(lmb_layer_get_style_pattern(l, 0, NULL, 0, &w, &h) == 1 && w == 2 && h == 2);
    unsigned char back[16];
    CHECK(lmb_layer_get_style_pattern(l, 0, back, 8, &w, &h) == 1 && back[2] == 255 && back[4] == 255);
    CHECK(lmb_layer_get_style_pattern(l, 1, NULL, 0, &w, &h) == 0);
    CHECK(lmb_layer_style_default_json(json, (int)sizeof json) > 0 && strstr(json, "\"bevel\"") != NULL);
    double angle = 0, altitude = 0;
    lmb_document_get_global_light(box, &angle, &altitude);
    CHECK(angle == 120.0 && altitude == 30.0);
    lmb_document_set_global_light(box, 45.0, 60.0);
    lmb_document_get_global_light(box, &angle, &altitude);
    CHECK(angle == 45.0 && altitude == 60.0);
    /* a built-in pattern by name */
    CHECK(lmb_layer_set_style_json(l, "{\"stroke\": {\"pattern\": {\"pattern\": \"Bricks\"}}}", NULL, 0, error, (int)sizeof error) == 1);
    CHECK(lmb_layer_get_style_json(l, json, (int)sizeof json) > 0 && strstr(json, "\"Bricks\"") != NULL);
    lmb_box_destroy(box);
    /* an image file decoded (e.g. for an own pattern) */
    lmb_image* img = lmb_image_load(LMB_TEST_DATA_DIR "/icc/embedded_adobe.png", error, (int)sizeof error);
    CHECK(img != NULL && lmb_image_width(img) > 0 && lmb_image_height(img) > 0 && lmb_image_data(img) != NULL);
    lmb_image_free(img);
    CHECK(lmb_image_load(LMB_TEST_DATA_DIR "/missing.png", error, (int)sizeof error) == NULL && error[0] != 0);
}

int main(void) {
    test_layer_style();
    test_still_hook();
    test_basics();
    test_color_management();
    test_image_loaders();
    test_animated_loader();
    test_time_range_selection();
    test_editing();
    test_custom_panel();
    test_cancelable_events();
    test_groups();
    test_masks();
    test_zoom_and_events();
    test_layers();
    test_playback();
    test_panel();
    test_markers();
    test_sync();
    printf("C API: %s (%d failed check(s))\n", failures == 0 ? "OK" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
