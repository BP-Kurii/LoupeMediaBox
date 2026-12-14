// The C API (lmb/c_api.h) over the C++ core: opaque handles, property ids, one event
// callback per box. Every entry point catches exceptions (LMB_GUARD), so nothing throws
// across the C boundary.

#include "lmb/c_api.h"
#include "lmb/painter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#include <unordered_map>
#include <optional>
#include <string>
#include <vector>

#include "lmb/lmb.h"
#include "color/icc.h"

// Every entry point catches all exceptions: nothing may unwind into C.
#define LMB_GUARD(fallback, ...)   \
    try {                          \
        __VA_ARGS__                \
    } catch (...) {                \
        return fallback;           \
    }

#define LMB_GUARD_VOID(...)        \
    try {                          \
        __VA_ARGS__                \
    } catch (...) {                \
    }

struct lmb_box {
    lmb::LoupeMediaBox core;
    lmb_event_callback callback = nullptr;
    void* userData = nullptr;
    std::vector<lmb::ScopedConnection> connections;
    std::vector<std::uint8_t> scratch; // lmb_box_render_rgb
    lmb::ScopedConnection drawOverlay; // lmb_box_set_draw_overlay_callback
    lmb::StillEnhanceEvent* stillEvent = nullptr; // during the still events

    lmb_box();
    ~lmb_box();
    void send(lmb_event& e) {
        if (callback)
            callback(userData, &e);
    }
    lmb_event layerEvent(int type, lmb::Layer& l) const {
        lmb_event e{};
        e.type = type;
        e.layer = reinterpret_cast<lmb_layer*>(&l);
        const auto idx = l.index(); // position within its own group
        e.layer_index = idx ? static_cast<int>(*idx) : -1;
        return e;
    }
};

namespace {

// lmb_box of a core box (lmb_box_synced_box): every lmb_box registers itself
std::mutex registryMutex;
std::unordered_map<const lmb::LoupeMediaBox*, lmb_box*>& registry() {
    static auto* r = new std::unordered_map<const lmb::LoupeMediaBox*, lmb_box*>();
    return *r;
}
lmb_box* boxOf(const lmb::LoupeMediaBox& core) {
    std::lock_guard<std::mutex> lock(registryMutex);
    const auto it = registry().find(&core);
    return it == registry().end() ? nullptr : it->second;
}

lmb::Layer* L(lmb_layer* l) { return reinterpret_cast<lmb::Layer*>(l); }
const lmb::Layer* L(const lmb_layer* l) { return reinterpret_cast<const lmb::Layer*>(l); }
lmb_layer* H(lmb::Layer& l) { return reinterpret_cast<lmb_layer*>(&l); }

lmb::Color fromArgb(std::uint32_t v) {
    return lmb::Color::fromRgba(static_cast<std::uint8_t>(v >> 16), static_cast<std::uint8_t>(v >> 8),
                                static_cast<std::uint8_t>(v), static_cast<std::uint8_t>(v >> 24));
}
std::uint32_t toArgb(lmb::Color c) {
    return (std::uint32_t{c.a} << 24) | (std::uint32_t{c.r} << 16) | (std::uint32_t{c.g} << 8) | std::uint32_t{c.b};
}

} // namespace

struct lmb_image_sink {
    lmb::Image image;
    std::vector<lmb::ImageFrame> frames; // lmb_image_sink_add_frame
    std::string error;
};

namespace {

// lmb_register_image_loader: a host loader made of C callbacks
class CallbackImageLoader final : public lmb::IImageLoader {
public:
    CallbackImageLoader(std::string name, std::vector<std::string> exts, lmb_image_loader_probe probe, lmb_image_loader_load loadFn,
                        void* user, lmb_image_loader_page_count countFn = nullptr, lmb_image_loader_load_page pageFn = nullptr)
        : name_(std::move(name)), exts_(std::move(exts)), probe_(probe), load_(loadFn), count_(countFn), page_(pageFn), user_(user) {}
    int pageCount(const std::uint8_t* data, std::size_t size) const override { return count_ ? count_(user_, data, size) : 1; }
    lmb::Image loadPage(const std::uint8_t* data, std::size_t size, int page, std::string& error) const override {
        if (!page_)
            return lmb::IImageLoader::loadPage(data, size, page, error);
        lmb_image_sink sink;
        const int ok = page_(user_, data, size, page, &sink);
        if (sink.image.isNull() && !sink.frames.empty())
            sink.image = std::move(sink.frames.front().image);
        if (ok == 0 || sink.image.isNull()) {
            error = sink.error.empty() ? name_ + ": cannot decode page " + std::to_string(page + 1) : sink.error;
            return {};
        }
        return std::move(sink.image);
    }
    std::string name() const override { return name_; }
    std::vector<std::string> extensions() const override { return exts_; }
    bool canLoad(const std::uint8_t* data, std::size_t size) const override { return probe_(user_, data, size) != 0; }
    lmb::Image load(const std::uint8_t* data, std::size_t size, std::string& error) const override {
        std::vector<lmb::ImageFrame> frames = loadFrames(data, size, error);
        return frames.empty() ? lmb::Image() : std::move(frames.front().image);
    }
    // one callback: a still image (set_pixels) or the frames (add_frame)
    std::vector<lmb::ImageFrame> loadFrames(const std::uint8_t* data, std::size_t size, std::string& error) const override {
        lmb_image_sink sink;
        const int ok = load_(user_, data, size, &sink);
        if (!sink.image.isNull())
            sink.frames.insert(sink.frames.begin(), lmb::ImageFrame{std::move(sink.image), 100});
        if (ok == 0 || sink.frames.empty()) {
            error = sink.error.empty() ? name_ + ": cannot decode image" : sink.error;
            return {};
        }
        return std::move(sink.frames);
    }

private:
    std::string name_;
    std::vector<std::string> exts_;
    lmb_image_loader_probe probe_;
    lmb_image_loader_load load_;
    lmb_image_loader_page_count count_;
    lmb_image_loader_load_page page_;
    void* user_;
};

int copyString(const std::string& s, char* buf, int size) {
    if (buf && size > 0) {
        const std::size_t n = std::min(s.size(), static_cast<std::size_t>(size - 1));
        std::memcpy(buf, s.data(), n);
        buf[n] = '\0';
    }
    return static_cast<int>(s.size());
}

lmb::Property<lmb::Color>* colorProp(lmb::LoupeMediaBox& b, int prop) {
    switch (prop) {
    case LMB_BOX_BACKGROUND_COLOR: return &b.backgroundColor;
    case LMB_BOX_TRANSPARENCY_COLOR: return &b.transparencyColor;
    case LMB_BOX_CHECKER_COLOR1: return &b.checkerColor1;
    case LMB_BOX_CHECKER_COLOR2: return &b.checkerColor2;
    default: return nullptr;
    }
}

lmb::Property<double>* doubleProp(lmb::Zoom& z, int prop) {
    switch (prop) {
    case LMB_ZOOM_FACTOR: return &z.factor;
    case LMB_ZOOM_OFFSET_X: return &z.offsetX;
    case LMB_ZOOM_OFFSET_Y: return &z.offsetY;
    case LMB_ZOOM_MIN_FACTOR: return &z.minFactor;
    case LMB_ZOOM_MAX_FACTOR: return &z.maxFactor;
    case LMB_ZOOM_STEP: return &z.step;
    case LMB_ZOOM_PAN_LIMIT_MARGIN: return &z.panLimitMargin;
    default: return nullptr;
    }
}

bool validTarget(const std::uint8_t* data, int w, int h, int stride) {
    return data != nullptr && w > 0 && h > 0 && stride >= w * 4;
}

} // namespace

lmb_box::~lmb_box() {
    std::lock_guard<std::mutex> lock(registryMutex);
    registry().erase(&core);
}

lmb_box::lmb_box() {
    {
        std::lock_guard<std::mutex> lock(registryMutex);
        registry()[&core] = this;
    }
    lmb::LoupeMediaBox& b = core;
    connections.emplace_back(b.onUpdateRequest.connect([this] {
        lmb_event e{};
        e.type = LMB_EVENT_UPDATE_REQUEST;
        send(e);
    }));
    connections.emplace_back(b.onZoomChange.connect([this](double f) {
        lmb_event e{};
        e.type = LMB_EVENT_ZOOM_CHANGE;
        e.value = f;
        send(e);
    }));
    connections.emplace_back(b.onPan.connect([this](double x, double y) {
        lmb_event e{};
        e.type = LMB_EVENT_PAN;
        e.x = x;
        e.y = y;
        send(e);
    }));
    connections.emplace_back(b.onCursorChange.connect([this](lmb::CursorShape s) {
        lmb_event e{};
        e.type = LMB_EVENT_CURSOR_CHANGE;
        e.flag = static_cast<int>(s);
        send(e);
    }));
    connections.emplace_back(b.onMouseMove.connect([this](const lmb::PointerInfo& p) {
        lmb_event e{};
        e.type = LMB_EVENT_MOUSE_MOVE;
        e.x = p.widgetPosition.x;
        e.y = p.widgetPosition.y;
        e.image_x = p.imagePosition.x;
        e.image_y = p.imagePosition.y;
        e.flag = p.insideImage ? 1 : 0;
        e.modifiers = static_cast<int>(p.modifiers);
        send(e);
    }));
    connections.emplace_back(b.onLayerAdd.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_ADD, l);
        send(e);
    }));
    connections.emplace_back(b.onLayerRemove.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_REMOVE, l);
        send(e);
    }));
    connections.emplace_back(b.onLayerReorder.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_REORDER, l);
        send(e);
    }));
    connections.emplace_back(b.onLayerVisibilityChange.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_VISIBILITY_CHANGE, l);
        e.flag = l.visible ? 1 : 0;
        send(e);
    }));
    connections.emplace_back(b.onLayerStyleChange.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_STYLE_CHANGE, l);
        send(e);
    }));
    connections.emplace_back(b.onLayerAdjustmentChange.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_ADJUSTMENT_CHANGE, l);
        send(e);
    }));
    connections.emplace_back(b.onLayerPixelsChange.connect([this](lmb::Layer& l, lmb::Rect r) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_PIXELS_CHANGE, l);
        e.x = r.x;
        e.y = r.y;
        e.image_x = r.width;
        e.image_y = r.height;
        send(e);
    }));
    auto edit = [this](int type, const lmb::EditEvent& ev) {
        lmb_event e{};
        e.type = type;
        e.layer_index = -1;
        e.flag = static_cast<int>(ev.button);
        e.modifiers = static_cast<int>(ev.modifiers);
        e.x = ev.widget.x;
        e.y = ev.widget.y;
        e.image_x = ev.image.x;
        e.image_y = ev.image.y;
        send(e);
    };
    connections.emplace_back(b.onEditPress.connect([edit](const lmb::EditEvent& ev) { edit(LMB_EVENT_EDIT_PRESS, ev); }));
    connections.emplace_back(b.onEditMove.connect([edit](const lmb::EditEvent& ev) { edit(LMB_EVENT_EDIT_MOVE, ev); }));
    connections.emplace_back(b.onEditRelease.connect([edit](const lmb::EditEvent& ev) { edit(LMB_EVENT_EDIT_RELEASE, ev); }));
    connections.emplace_back(b.onEditHover.connect([edit](const lmb::EditEvent& ev) { edit(LMB_EVENT_EDIT_HOVER, ev); }));
    connections.emplace_back(b.onDoubleClick.connect([edit](const lmb::EditEvent& ev) { edit(LMB_EVENT_DOUBLE_CLICK, ev); }));
    connections.emplace_back(b.onEditKey.connect([this](const lmb::KeyEvent& k) {
        lmb_event e{};
        e.type = LMB_EVENT_EDIT_KEY;
        e.layer_index = -1;
        e.flag = static_cast<int>(k.key);
        e.modifiers = static_cast<int>(k.modifiers);
        e.value = k.autoRepeat ? 1.0 : 0.0;
        send(e);
    }));
    connections.emplace_back(b.onEditText.connect([this](const std::string& text) {
        lmb_event e{};
        e.type = LMB_EVENT_EDIT_TEXT;
        e.layer_index = -1;
        e.message = text.c_str();
        send(e);
    }));
    connections.emplace_back(b.onEditLeave.connect([this] {
        lmb_event e{};
        e.type = LMB_EVENT_EDIT_LEAVE;
        e.layer_index = -1;
        send(e);
    }));
    connections.emplace_back(b.onLayerTransformChange.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_TRANSFORM_CHANGE, l);
        send(e);
    }));
    connections.emplace_back(b.onLayerRotationChange.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_LAYER_ROTATION_CHANGE, l);
        e.flag = static_cast<int>(l.rotation.get());
        send(e);
    }));
    connections.emplace_back(b.onMediaLoaded.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_MEDIA_LOADED, l);
        send(e);
    }));
    connections.emplace_back(b.onMediaError.connect([this](lmb::Layer& l, const std::string& msg) {
        lmb_event e = layerEvent(LMB_EVENT_MEDIA_ERROR, l);
        e.message = msg.c_str();
        send(e);
    }));

    // cancelable events
    auto forward = [](lmb_event& e, lmb::Cancelable& c) {
        if (e.cancel != 0)
            c.cancel();
    };
    connections.emplace_back(b.onBeforeZoomChange.connect([this, forward](double f, lmb::Cancelable& c) {
        lmb_event e{};
        e.type = LMB_EVENT_BEFORE_ZOOM_CHANGE;
        e.value = f;
        send(e);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforePan.connect([this, forward](double x, double y, lmb::Cancelable& c) {
        lmb_event e{};
        e.type = LMB_EVENT_BEFORE_PAN;
        e.x = x;
        e.y = y;
        send(e);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeLayerRemove.connect([this, forward](lmb::Layer& l, lmb::Cancelable& c) {
        lmb_event e = layerEvent(LMB_EVENT_BEFORE_LAYER_REMOVE, l);
        send(e);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeLayerReorder.connect([this, forward](lmb::Layer& l, std::size_t to, lmb::Cancelable& c) {
        lmb_event e = layerEvent(LMB_EVENT_BEFORE_LAYER_REORDER, l);
        e.flag = static_cast<int>(to);
        send(e);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeLayerVisibilityChange.connect([this, forward](lmb::Layer& l, bool v, lmb::Cancelable& c) {
        lmb_event e = layerEvent(LMB_EVENT_BEFORE_LAYER_VISIBILITY_CHANGE, l);
        e.flag = v ? 1 : 0;
        send(e);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeMediaLoad.connect([this, forward](lmb::Layer& l, const std::string& path, lmb::Cancelable& c) {
        lmb_event e = layerEvent(LMB_EVENT_BEFORE_MEDIA_LOAD, l);
        e.message = path.c_str();
        send(e);
        forward(e, c);
    }));

    // playback
    auto simple = [this](int type, int flag = 0, double value = 0.0, double x = 0.0, double y = 0.0) {
        lmb_event e{};
        e.type = type;
        e.layer_index = -1;
        e.flag = flag;
        e.value = value;
        e.x = x;
        e.y = y;
        send(e);
        return e;
    };
    connections.emplace_back(b.onPlay.connect([simple] { simple(LMB_EVENT_PLAY); }));
    connections.emplace_back(b.onPause.connect([simple] { simple(LMB_EVENT_PAUSE); }));
    connections.emplace_back(b.onTimeSkip.connect([simple](double from, double to) { simple(LMB_EVENT_TIME_SKIP, 0, to, from, to); }));
    connections.emplace_back(b.onFrameSkip.connect([simple](int d) { simple(LMB_EVENT_FRAME_SKIP, d); }));
    connections.emplace_back(b.onTimeUpdate.connect([simple](double t) { simple(LMB_EVENT_TIME_UPDATE, 0, t); }));
    connections.emplace_back(b.onMediaEnd.connect([simple] { simple(LMB_EVENT_MEDIA_END); }));
    connections.emplace_back(b.onRepeat.connect([simple] { simple(LMB_EVENT_REPEAT); }));
    connections.emplace_back(b.onDurationChange.connect([simple](double d) { simple(LMB_EVENT_DURATION_CHANGE, 0, d); }));
    connections.emplace_back(b.onVolumeChange.connect([simple](double v) { simple(LMB_EVENT_VOLUME_CHANGE, 0, v); }));
    connections.emplace_back(b.onMuteChange.connect([simple](bool m) { simple(LMB_EVENT_MUTE_CHANGE, m ? 1 : 0); }));
    connections.emplace_back(b.onSpeedChange.connect([simple](double s) { simple(LMB_EVENT_SPEED_CHANGE, 0, s); }));
    connections.emplace_back(b.onRepeatChange.connect([simple](bool r) { simple(LMB_EVENT_REPEAT_CHANGE, r ? 1 : 0); }));
    connections.emplace_back(b.onTimeRangeEnter.connect([simple](std::size_t i) { simple(LMB_EVENT_TIME_RANGE_ENTER, static_cast<int>(i)); }));
    connections.emplace_back(b.onTimeRangeLeave.connect([simple](std::size_t i) { simple(LMB_EVENT_TIME_RANGE_LEAVE, static_cast<int>(i)); }));
    connections.emplace_back(b.onTimeRangesChange.connect([simple] { simple(LMB_EVENT_TIME_RANGES_CHANGE); }));
    connections.emplace_back(b.onFullscreenMenuRequest.connect([simple] { simple(LMB_EVENT_FULLSCREEN_MENU_REQUEST); }));
    connections.emplace_back(b.onTimeRangeSelect.connect([simple](int i) { simple(LMB_EVENT_TIME_RANGE_SELECT, i); }));
    connections.emplace_back(b.onTickRequest.connect([simple] { simple(LMB_EVENT_TICK_REQUEST); }));
    connections.emplace_back(b.onBeforePlay.connect([simple, forward](lmb::Cancelable& c) {
        lmb_event e = simple(LMB_EVENT_BEFORE_PLAY);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforePause.connect([simple, forward](lmb::Cancelable& c) {
        lmb_event e = simple(LMB_EVENT_BEFORE_PAUSE);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeTimeSkip.connect([simple, forward](double from, double to, lmb::Cancelable& c) {
        lmb_event e = simple(LMB_EVENT_BEFORE_TIME_SKIP, 0, to, from, to);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeFrameSkip.connect([simple, forward](int d, lmb::Cancelable& c) {
        lmb_event e = simple(LMB_EVENT_BEFORE_FRAME_SKIP, d);
        forward(e, c);
    }));
    connections.emplace_back(b.onFullscreenChange.connect([simple](bool on) { simple(LMB_EVENT_FULLSCREEN_CHANGE, on ? 1 : 0); }));
    connections.emplace_back(b.onBeforeFullscreenChange.connect([simple, forward](bool on, lmb::Cancelable& c) {
        lmb_event e = simple(LMB_EVENT_BEFORE_FULLSCREEN_CHANGE, on ? 1 : 0);
        forward(e, c);
    }));
    connections.emplace_back(b.onControlPanelVisibilityChange.connect(
        [simple](bool shown) { simple(LMB_EVENT_CONTROL_PANEL_VISIBILITY_CHANGE, shown ? 1 : 0); }));

    connections.emplace_back(b.onDockGeometryChange.connect([simple](lmb::DockSide s) { simple(LMB_EVENT_DOCK_GEOMETRY_CHANGE, static_cast<int>(s)); }));
    connections.emplace_back(b.onDockVisibilityChange.connect(
        [simple](lmb::DockSide s, bool v) { simple(LMB_EVENT_DOCK_VISIBILITY_CHANGE, static_cast<int>(s), v ? 1.0 : 0.0); }));
    connections.emplace_back(b.onBeforeDockShow.connect([simple, forward](lmb::DockSide s, lmb::Cancelable& c) {
        lmb_event e = simple(LMB_EVENT_BEFORE_DOCK_SHOW, static_cast<int>(s));
        forward(e, c);
    }));
    connections.emplace_back(b.onFullscreenScreenChange.connect([simple](int s) { simple(LMB_EVENT_FULLSCREEN_SCREEN_CHANGE, s); }));
    connections.emplace_back(b.onStillEnhancingChange.connect([simple](bool busy) { simple(LMB_EVENT_STILL_ENHANCING_CHANGE, busy ? 1 : 0); }));
    connections.emplace_back(b.onDocumentSizeChange.connect([simple](lmb::Size s) {
        simple(LMB_EVENT_DOCUMENT_SIZE_CHANGE, 0, 0.0, static_cast<double>(s.width), static_cast<double>(s.height));
    }));
    connections.emplace_back(b.onStillEnhanced.connect([this](lmb::Layer& l) {
        lmb_event e = layerEvent(LMB_EVENT_STILL_ENHANCED, l);
        send(e);
    }));
    connections.emplace_back(b.onBeforeStillEnhance.connect([this](lmb::StillEnhanceEvent& ev, lmb::Cancelable& c) {
        lmb_event e = layerEvent(LMB_EVENT_BEFORE_STILL_ENHANCE, *ev.layer);
        e.value = static_cast<double>(ev.id);
        e.flag = static_cast<int>(ev.steps);
        stillEvent = &ev;
        send(e);
        stillEvent = nullptr;
        ev.steps &= static_cast<std::uint32_t>(e.flag);
        if (e.cancel != 0)
            c.cancel();
    }));
    connections.emplace_back(b.onStillEnhance.connect([this](lmb::StillEnhanceEvent& ev) {
        lmb_event e = layerEvent(LMB_EVENT_STILL_ENHANCE, *ev.layer);
        e.value = static_cast<double>(ev.id);
        e.flag = static_cast<int>(ev.steps);
        stillEvent = &ev;
        send(e);
        stillEvent = nullptr;
    }));
    connections.emplace_back(b.onHotkey.connect([simple](lmb::HotkeyAction a) { simple(LMB_EVENT_HOTKEY, static_cast<int>(a)); }));
    connections.emplace_back(b.onBeforeHotkey.connect([simple, forward](lmb::HotkeyAction a, lmb::Cancelable& c) {
        lmb_event e = simple(LMB_EVENT_BEFORE_HOTKEY, static_cast<int>(a));
        forward(e, c);
    }));
    connections.emplace_back(b.onMinimapVisibilityChange.connect([simple](bool v) { simple(LMB_EVENT_MINIMAP_VISIBILITY_CHANGE, v ? 1 : 0); }));

    // markers
    auto marker = [this](int type, int index, double x, double y) {
        lmb_event e{};
        e.type = type;
        e.layer_index = -1;
        e.flag = index;
        e.image_x = x;
        e.image_y = y;
        send(e);
        return e;
    };
    auto idx = [](const lmb::Marker& m) { return static_cast<int>(m.index()); };
    connections.emplace_back(b.onMarkerAdd.connect([marker, idx](lmb::Marker& m) { marker(LMB_EVENT_MARKER_ADD, idx(m), m.x, m.y); }));
    connections.emplace_back(b.onMarkerRemove.connect([marker, idx](lmb::Marker& m) { marker(LMB_EVENT_MARKER_REMOVE, idx(m), m.x, m.y); }));
    connections.emplace_back(b.onMarkerMove.connect([marker, idx](lmb::Marker& m) { marker(LMB_EVENT_MARKER_MOVE, idx(m), m.x, m.y); }));
    connections.emplace_back(b.onBeforeMarkerAdd.connect([marker, forward](double x, double y, lmb::Cancelable& c) {
        lmb_event e = marker(LMB_EVENT_BEFORE_MARKER_ADD, -1, x, y);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeMarkerRemove.connect([marker, forward, idx](lmb::Marker& m, lmb::Cancelable& c) {
        lmb_event e = marker(LMB_EVENT_BEFORE_MARKER_REMOVE, idx(m), m.x, m.y);
        forward(e, c);
    }));
    connections.emplace_back(b.onBeforeMarkerMove.connect([marker, forward, idx](lmb::Marker& m, double x, double y, lmb::Cancelable& c) {
        lmb_event e = marker(LMB_EVENT_BEFORE_MARKER_MOVE, idx(m), x, y);
        forward(e, c);
    }));
}

extern "C" {

const char* lmb_version(void) { return LMB_VERSION_STRING; }

int lmb_ffmpeg_version(char* buf, int buf_size) {
    LMB_GUARD(0,
        const std::string v = lmb::ffmpegVersion();
        if (buf && buf_size > 0) {
            const std::size_t n = std::min(v.size(), static_cast<std::size_t>(buf_size - 1));
            std::memcpy(buf, v.data(), n);
            buf[n] = '\0';
        }
        return static_cast<int>(v.size());)
}
int lmb_c_api_version(void) { return LMB_C_API_VERSION; }

int lmb_image_sink_set_pixels(lmb_image_sink* sink, const uint8_t* pixels, int width, int height, int stride, int format) {
    LMB_GUARD(0,
        if (!sink || !pixels || width <= 0 || height <= 0 || stride < width * 4 ||
            (format != LMB_PIXELS_BGRA_PREMULTIPLIED && format != LMB_PIXELS_RGBA))
            return 0;
        lmb::Image img(width, height);
        if (img.isNull())
            return 0;
        for (int y = 0; y < height; ++y) {
            const std::uint8_t* s = pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride);
            std::uint8_t* d = img.scanLine(y);
            if (format == LMB_PIXELS_BGRA_PREMULTIPLIED) {
                std::memcpy(d, s, static_cast<std::size_t>(width) * 4u);
                continue;
            }
            for (int x = 0; x < width; ++x, s += 4, d += 4) {
                const unsigned a = s[3];
                d[0] = static_cast<std::uint8_t>((s[2] * a + 127) / 255);
                d[1] = static_cast<std::uint8_t>((s[1] * a + 127) / 255);
                d[2] = static_cast<std::uint8_t>((s[0] * a + 127) / 255);
                d[3] = static_cast<std::uint8_t>(a);
            }
        }
        sink->image = std::move(img);
        return 1;)
}

int lmb_image_sink_add_frame(lmb_image_sink* sink, const uint8_t* pixels, int width, int height, int stride, int format,
                             int durationMs) {
    LMB_GUARD(0,
        if (!sink)
            return 0;
        lmb::Image keep = std::move(sink->image); // (set_pixels' image, if any)
        if (lmb_image_sink_set_pixels(sink, pixels, width, height, stride, format) == 0) {
            sink->image = std::move(keep);
            return 0;
        }
        sink->frames.push_back({.image = std::move(sink->image), .durationMs = durationMs > 0 ? durationMs : 100});
        sink->image = std::move(keep);
        return 1;)
}

void lmb_image_sink_set_error(lmb_image_sink* sink, const char* message) {
    LMB_GUARD_VOID(if (sink) sink->error = message ? message : "";)
}

int lmb_register_image_loader(const char* name, const char* extensions, lmb_image_loader_probe probe,
                              lmb_image_loader_load load, void* user_data) {
    return lmb_register_paged_image_loader(name, extensions, probe, load, nullptr, nullptr, user_data);
}

int lmb_register_paged_image_loader(const char* name, const char* extensions, lmb_image_loader_probe probe, lmb_image_loader_load load,
                                    lmb_image_loader_page_count page_count, lmb_image_loader_load_page load_page, void* user_data) {
    LMB_GUARD(0,
        if (!name || !*name || !probe || !load)
            return 0;
        std::vector<std::string> exts;
        std::string all = extensions ? extensions : "";
        for (std::size_t start = 0; start <= all.size();) {
            const std::size_t end = std::min(all.find(';', start), all.size());
            std::string e = all.substr(start, end - start);
            std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!e.empty())
                exts.push_back(e[0] == '.' ? e : "." + e);
            start = end + 1;
        }
        lmb::registerImageLoader(std::make_shared<CallbackImageLoader>(name, std::move(exts), probe, load, user_data, page_count, load_page));
        return 1;)
}

int lmb_unregister_image_loader(const char* name) {
    LMB_GUARD(0, return name && lmb::unregisterImageLoader(name) ? 1 : 0;)
}

int lmb_image_loader_count(void) { LMB_GUARD(0, return static_cast<int>(lmb::imageLoaders().size());) }

int lmb_image_loader_name(int index, char* buf, int buf_size) {
    LMB_GUARD(0,
        const auto all = lmb::imageLoaders();
        if (index < 0 || static_cast<std::size_t>(index) >= all.size())
            return copyString("", buf, buf_size);
        return copyString(all[static_cast<std::size_t>(index)]->name(), buf, buf_size);)
}

void lmb_reset_image_loaders(void) { LMB_GUARD_VOID(lmb::resetImageLoaders();) }

void lmb_set_decode_limits(int64_t max_pixels, int64_t max_total_pixels) {
    LMB_GUARD_VOID(lmb::setDecodeLimits({.maxPixels = max_pixels, .maxTotalPixels = max_total_pixels});)
}
void lmb_get_decode_limits(int64_t* max_pixels, int64_t* max_total_pixels) {
    LMB_GUARD_VOID(
        const lmb::DecodeLimits l = lmb::decodeLimits();
        if (max_pixels)
            *max_pixels = l.maxPixels;
        if (max_total_pixels)
            *max_total_pixels = l.maxTotalPixels;)
}

struct lmb_image {
    lmb::Image image;
};
lmb_image* lmb_image_load(const char* path, char* error, int error_size) {
    LMB_GUARD(nullptr,
        std::string err;
        lmb::Image img = path ? lmb::Image::load(path, &err) : lmb::Image();
        if (img.isNull()) {
            copyString(path ? err : "no path", error, error_size);
            return nullptr;
        }
        return new lmb_image{std::move(img)};)
}
int lmb_image_width(const lmb_image* image) { return image ? image->image.width() : 0; }
int lmb_image_height(const lmb_image* image) { return image ? image->image.height() : 0; }
const std::uint8_t* lmb_image_data(const lmb_image* image) { return image ? image->image.data() : nullptr; }
void lmb_image_free(lmb_image* image) { delete image; }

lmb_box* lmb_box_create(void) { LMB_GUARD(nullptr, return new lmb_box();) }

void lmb_box_destroy(lmb_box* box) {
    if (!box)
        return;
    box->callback = nullptr; // no events while tearing down
    LMB_GUARD_VOID(delete box;)
}

// ---- zoom ---------------------------------------------------------------------

double lmb_zoom_get_double(const lmb_box* box, int prop) {
    if (!box)
        return 0.0;
    auto* p = doubleProp(const_cast<lmb_box*>(box)->core.zoom, prop);
    return p ? p->get() : 0.0;
}

int lmb_zoom_set_double(lmb_box* box, int prop, double value) {
    if (!box)
        return -1;
    auto* p = doubleProp(box->core.zoom, prop);
    if (!p)
        return -1;
    LMB_GUARD(-1, p->set(value); return 0;)
}

int lmb_zoom_get_int(const lmb_box* box, int prop) {
    if (!box)
        return 0;
    const lmb::Zoom& z = box->core.zoom;
    switch (prop) {
    case LMB_ZOOM_ZOOM_LOCKED: return z.zoomLocked ? 1 : 0;
    case LMB_ZOOM_PAN_LOCKED: return z.panLocked ? 1 : 0;
    case LMB_ZOOM_PAN_AXIS: return static_cast<int>(z.panAxis.get());
    case LMB_ZOOM_WHEEL_MODIFIERS: return static_cast<int>(z.wheelModifiers.get());
    case LMB_ZOOM_PAN_MODIFIERS: return static_cast<int>(z.panModifiers.get());
    case LMB_ZOOM_PAN_BUTTON: return static_cast<int>(z.panButton.get());
    case LMB_ZOOM_INTERPOLATION: return static_cast<int>(z.interpolation.get());
    case LMB_ZOOM_FIT_ON_LOAD: return z.fitOnLoad ? 1 : 0;
    case LMB_ZOOM_ENHANCED_UPSCALING: return z.enhancedUpscaling ? 1 : 0;
    case LMB_ZOOM_AUTO_FIT: return z.autoFit ? 1 : 0;
    case LMB_ZOOM_DOWNSCALE_FILTER: return static_cast<int>(z.downscaleFilter.get());
    case LMB_ZOOM_PAN_LIMIT: return static_cast<int>(z.panLimit.get());
    case LMB_ZOOM_ZOOM_MODE: return z.zoomModeActive() ? 1 : 0;
    case LMB_ZOOM_PAN_MODE: return z.panModeActive() ? 1 : 0;
    default: return 0;
    }
}

int lmb_zoom_set_int(lmb_box* box, int prop, int v) {
    if (!box)
        return -1;
    lmb::Zoom& z = box->core.zoom;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_ZOOM_ZOOM_LOCKED: z.zoomLocked = v != 0; return 0;
        case LMB_ZOOM_PAN_LOCKED: z.panLocked = v != 0; return 0;
        case LMB_ZOOM_PAN_AXIS:
            if (v < 0 || v > 2) return -1;
            z.panAxis = static_cast<lmb::PanAxis>(v);
            return 0;
        case LMB_ZOOM_WHEEL_MODIFIERS: z.wheelModifiers = static_cast<lmb::Modifiers>(v & 0x0F); return 0;
        case LMB_ZOOM_PAN_MODIFIERS: z.panModifiers = static_cast<lmb::Modifiers>(v & 0x0F); return 0;
        case LMB_ZOOM_PAN_BUTTON:
            if (v < 0 || v > 5) return -1;
            z.panButton = static_cast<lmb::MouseButton>(v);
            return 0;
        case LMB_ZOOM_INTERPOLATION:
            if (v < 0 || v > 2) return -1;
            z.interpolation = static_cast<lmb::Interpolation>(v);
            return 0;
        case LMB_ZOOM_FIT_ON_LOAD: z.fitOnLoad = v != 0; return 0;
        case LMB_ZOOM_ENHANCED_UPSCALING: z.enhancedUpscaling = v != 0; return 0;
        case LMB_ZOOM_AUTO_FIT: z.autoFit = v != 0; return 0;
        case LMB_ZOOM_PAN_LIMIT:
            if (v < 0 || v > 3) return -1;
            z.panLimit = static_cast<lmb::PanLimit>(v);
            return 0;
        case LMB_ZOOM_DOWNSCALE_FILTER:
            if (v < 0 || v > 2) return -1;
            z.downscaleFilter = static_cast<lmb::DownscaleFilter>(v);
            return 0;
        case LMB_ZOOM_ZOOM_MODE: v ? z.enterZoomMode() : z.exitZoomMode(); return 0;
        case LMB_ZOOM_PAN_MODE: v ? z.enterPanMode() : z.exitPanMode(); return 0;
        default: return -1;
        })
}

int lmb_zoom_do(lmb_box* box, int action) {
    if (!box)
        return -1;
    lmb::Zoom& z = box->core.zoom;
    LMB_GUARD(-1,
        switch (action) {
        case LMB_ZOOM_IN: z.zoomIn(); return 0;
        case LMB_ZOOM_OUT: z.zoomOut(); return 0;
        case LMB_ZOOM_ORIGINAL: z.zoomOriginal(); return 0;
        case LMB_ZOOM_FIT: z.zoomFit(); return 0;
        case LMB_ZOOM_FILL: z.zoomFill(); return 0;
        default: return -1;
        })
}

void lmb_zoom_zoom_to(lmb_box* box, double factor) {
    if (box) LMB_GUARD_VOID(box->core.zoom.zoomTo(factor);)
}
void lmb_zoom_zoom_at(lmb_box* box, double x, double y, double factor) {
    if (box) LMB_GUARD_VOID(box->core.zoom.zoomAt({x, y}, factor);)
}
void lmb_zoom_pan_by(lmb_box* box, double dx, double dy) {
    if (box) LMB_GUARD_VOID(box->core.zoom.panBy(dx, dy);)
}
void lmb_zoom_center_on(lmb_box* box, double ix, double iy) {
    if (box) LMB_GUARD_VOID(box->core.zoom.centerOn({ix, iy});)
}

void lmb_zoom_widget_to_image(const lmb_box* box, double x, double y, double* ix, double* iy) {
    if (!box) return;
    const lmb::PointF p = box->core.zoom.widgetToImage({x, y});
    if (ix) *ix = p.x;
    if (iy) *iy = p.y;
}

void lmb_zoom_image_to_widget(const lmb_box* box, double ix, double iy, double* x, double* y) {
    if (!box) return;
    const lmb::PointF p = box->core.zoom.imageToWidget({ix, iy});
    if (x) *x = p.x;
    if (y) *y = p.y;
}

void lmb_zoom_visible_image_rect(const lmb_box* box, double* x, double* y, double* w, double* h) {
    if (!box) return;
    const lmb::RectF r = box->core.zoom.visibleImageRect();
    if (x) *x = r.x;
    if (y) *y = r.y;
    if (w) *w = r.width;
    if (h) *h = r.height;
}

// ---- display ------------------------------------------------------------------

std::uint32_t lmb_box_get_color(const lmb_box* box, int prop) {
    if (!box) return 0;
    auto* p = colorProp(const_cast<lmb_box*>(box)->core, prop);
    return p ? toArgb(p->get()) : 0;
}

int lmb_box_set_color(lmb_box* box, int prop, std::uint32_t argb) {
    if (!box) return -1;
    auto* p = colorProp(box->core, prop);
    if (!p) return -1;
    LMB_GUARD(-1, p->set(fromArgb(argb)); return 0;)
}

int lmb_box_get_int(const lmb_box* box, int prop) {
    if (!box) return 0;
    switch (prop) {
    case LMB_BOX_TRANSPARENCY_BACKGROUND: return static_cast<int>(box->core.transparencyBackground.get());
    case LMB_BOX_CHECKER_SIZE: return box->core.checkerSize;
    case LMB_BOX_SHOW_MESSAGES: return box->core.showMessages ? 1 : 0;
    case LMB_BOX_FULLSCREEN: return box->core.fullscreen ? 1 : 0;
    case LMB_BOX_ALLOW_FULLSCREEN: return box->core.allowFullscreen ? 1 : 0;
    case LMB_BOX_HARDWARE_DECODING: return static_cast<int>(box->core.hardwareDecoding.get());
    case LMB_BOX_FULLSCREEN_SCREEN: return box->core.fullscreenScreen;
    case LMB_BOX_DOUBLE_CLICK_ACTION: return static_cast<int>(box->core.doubleClickAction.get());
    case LMB_BOX_FULLSCREEN_HIDE_CURSOR: return box->core.fullscreenHideCursor ? 1 : 0;
    case LMB_BOX_FULLSCREEN_MENU_ON_ALT: return box->core.fullscreenMenuOnAlt ? 1 : 0;
    case LMB_BOX_PARTIAL_RENDERING: return box->core.partialRendering ? 1 : 0;
    default: return 0;
    }
}

int lmb_box_set_int(lmb_box* box, int prop, int v) {
    if (!box) return -1;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_BOX_TRANSPARENCY_BACKGROUND:
            if (v < 0 || v > 1) return -1;
            box->core.transparencyBackground = static_cast<lmb::TransparencyBackground>(v);
            return 0;
        case LMB_BOX_CHECKER_SIZE: box->core.checkerSize = v; return 0;
        case LMB_BOX_SHOW_MESSAGES: box->core.showMessages = v != 0; return 0;
        case LMB_BOX_FULLSCREEN: box->core.fullscreen = v != 0; return 0;
        case LMB_BOX_ALLOW_FULLSCREEN: box->core.allowFullscreen = v != 0; return 0;
        case LMB_BOX_HARDWARE_DECODING:
            if (v < LMB_HWDEC_OFF || v > LMB_HWDEC_DXVA2) return -1;
            box->core.hardwareDecoding = static_cast<lmb::HardwareDecoding>(v);
            return 0;
        case LMB_BOX_FULLSCREEN_SCREEN: box->core.fullscreenScreen = v; return 0;
        case LMB_BOX_FULLSCREEN_HIDE_CURSOR: box->core.fullscreenHideCursor = v != 0; return 0;
        case LMB_BOX_FULLSCREEN_MENU_ON_ALT: box->core.fullscreenMenuOnAlt = v != 0; return 0;
        case LMB_BOX_PARTIAL_RENDERING: box->core.partialRendering = v != 0; return 0;
        case LMB_BOX_DOUBLE_CLICK_ACTION:
            if (v < 0 || v > 2) return -1;
            box->core.doubleClickAction = static_cast<lmb::DoubleClickAction>(v);
            return 0;
        default: return -1;
        })
}

// ---- adapter interface ----------------------------------------------------------

void lmb_box_set_viewport_size(lmb_box* box, int w, int h) {
    if (box) LMB_GUARD_VOID(box->core.setViewportSize({w, h});)
}

void lmb_box_set_device_pixel_ratio(lmb_box* box, double ratio) {
    if (box) LMB_GUARD_VOID(box->core.setDevicePixelRatio(ratio);)
}

double lmb_box_get_device_pixel_ratio(const lmb_box* box) { return box ? box->core.devicePixelRatio() : 1.0; }

void lmb_box_get_viewport_size(const lmb_box* box, int* w, int* h) {
    if (!box) return;
    const lmb::Size s = box->core.viewportSize();
    if (w) *w = s.width;
    if (h) *h = s.height;
}

void lmb_box_get_content_size(const lmb_box* box, int* w, int* h) {
    if (!box) return;
    const lmb::Size s = box->core.contentSize();
    if (w) *w = s.width;
    if (h) *h = s.height;
}

extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
lmb::MouseEvent mouse(double x, double y, int button, int mods) {
    return {{x, y}, (button >= 0 && button <= 5) ? static_cast<lmb::MouseButton>(button) : lmb::MouseButton::None,
            static_cast<lmb::Modifiers>(mods & 0x0F)};
}
} } // namespace, extern "C++"

int lmb_box_mouse_press(lmb_box* box, double x, double y, int button, int mods) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.processMousePress(mouse(x, y, button, mods)) ? 1 : 0;)
}
int lmb_box_mouse_move(lmb_box* box, double x, double y, int mods) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.processMouseMove(mouse(x, y, LMB_BUTTON_NONE, mods)) ? 1 : 0;)
}
int lmb_box_mouse_release(lmb_box* box, double x, double y, int button, int mods) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.processMouseRelease(mouse(x, y, button, mods)) ? 1 : 0;)
}
int lmb_box_wheel(lmb_box* box, double x, double y, double delta, int mods) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.processWheel({{x, y}, delta, static_cast<lmb::Modifiers>(mods & 0x0F)}) ? 1 : 0;)
}
int lmb_box_mouse_double_click(lmb_box* box, double x, double y, int button, int mods) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.processMouseDoubleClick(mouse(x, y, button, mods)) ? 1 : 0;)
}
void lmb_box_mouse_leave(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.processMouseLeave();)
}

int lmb_box_key_press(lmb_box* box, int key, int mods, int autoRepeat) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.processKeyPress({static_cast<lmb::Key>(key), static_cast<lmb::Modifiers>(mods & 0x0F), autoRepeat != 0}) ? 1 : 0;)
}

int lmb_box_text_input(lmb_box* box, const char* utf8) {
    if (!box || !utf8) return 0;
    LMB_GUARD(0, return box->core.processTextInput(utf8) ? 1 : 0;)
}

int lmb_box_key_release(lmb_box* box, int key, int mods, int autoRepeat) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.processKeyRelease({static_cast<lmb::Key>(key), static_cast<lmb::Modifiers>(mods & 0x0F), autoRepeat != 0}) ? 1 : 0;)
}

int lmb_box_wants_key(const lmb_box* box, int key, int mods) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.wantsKey({static_cast<lmb::Key>(key), static_cast<lmb::Modifiers>(mods & 0x0F), false}) ? 1 : 0;)
}

void lmb_box_focus_in(lmb_box* box, int reason) {
    if (box && reason >= 0 && reason <= 3) LMB_GUARD_VOID(box->core.processFocusIn(static_cast<lmb::FocusReason>(reason));)
}

void lmb_box_focus_out(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.processFocusOut();)
}
int lmb_box_cursor(const lmb_box* box) { return box ? static_cast<int>(box->core.cursor()) : 0; }

int lmb_box_message_count(const lmb_box* box) {
    if (!box) return 0;
    LMB_GUARD(0, return static_cast<int>(box->core.messages().size());)
}

int lmb_box_get_message(const lmb_box* box, int index, char* buf, int size) {
    if (!box) return copyString("", buf, size);
    LMB_GUARD(copyString("", buf, size),
        const auto msgs = box->core.messages();
        if (index < 0 || index >= static_cast<int>(msgs.size())) return copyString("", buf, size);
        return copyString(msgs[static_cast<std::size_t>(index)].text, buf, size);)
}

int lmb_box_render(const lmb_box* box, std::uint8_t* data, int w, int h, int stride) {
    if (!box || !validTarget(data, w, h, stride)) return -1;
    LMB_GUARD(-1, box->core.render({data, w, h, stride}); return 0;)
}

int lmb_box_render_rgb(const lmb_box* box, std::uint8_t* rgb, int w, int h, int stride) {
    if (!box || !rgb || w <= 0 || h <= 0 || stride < w * 3) return -1;
    LMB_GUARD(-1,
        // BGRA rendered into a scratch buffer kept with the box, then packed to RGB
        std::vector<std::uint8_t>& bgra = const_cast<lmb_box*>(box)->scratch;
        bgra.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        box->core.render({bgra.data(), w, h, w * 4});
        for (int y = 0; y < h; ++y) {
            const std::uint8_t* s = bgra.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4u;
            std::uint8_t* d = rgb + static_cast<std::ptrdiff_t>(y) * stride;
            for (int x = 0; x < w; ++x, s += 4, d += 3) {
                d[0] = s[2];
                d[1] = s[1];
                d[2] = s[0];
            }
        }
        return 0;)
}

int lmb_box_render_composite(const lmb_box* box, std::uint8_t* data, int w, int h, int stride) {
    if (!box || !validTarget(data, w, h, stride)) return -1;
    LMB_GUARD(-1,
        const lmb::Image img = box->core.composite();
        if (img.width() != w || img.height() != h) return -1;
        for (int y = 0; y < h; ++y)
            std::memcpy(data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), img.scanLine(y),
                        static_cast<std::size_t>(img.stride()));
        return 0;)
}

int lmb_box_save_png(const lmb_box* box, const char* path, char* error, int error_size) {
    if (!box || !path) {
        copyString("invalid argument", error, error_size);
        return -1;
    }
    LMB_GUARD(-1,
        std::string err;
        if (box->core.save(path, lmb::PngSaveOptions(), &err)) return 0;
        copyString(err, error, error_size);
        return -1;)
}

int lmb_box_save(const lmb_box* box, const char* path, char* error, int error_size) { return lmb_box_save_ex(box, path, 1, error, error_size); }

extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
// The options for the extension with withAdjustments set; null (and the message) if the extension is unknown.
std::unique_ptr<lmb::ISaveOptions> optionsFor(const char* path, int withAdjustments, char* error, int errorSize) {
    std::unique_ptr<lmb::ISaveOptions> o = lmb::ISaveOptions::forPath(path);
    if (!o)
        copyString(std::string("unknown file extension: ") + path, error, errorSize);
    else
        o->withAdjustments = withAdjustments != 0;
    return o;
}
} } // namespace, extern "C++"

int lmb_box_save_ex(const lmb_box* box, const char* path, int with_adjustments, char* error, int error_size) {
    if (!box || !path) {
        copyString("invalid argument", error, error_size);
        return -1;
    }
    LMB_GUARD(-1,
        const auto options = optionsFor(path, with_adjustments, error, error_size);
        if (!options) return -1;
        std::string err;
        if (box->core.save(path, *options, &err)) return 0;
        copyString(err, error, error_size);
        return -1;)
}

int lmb_box_save_animation(const lmb_box* box, const char* path, double start, double end, double frame_rate, int loops, int colors,
                           int dither, char* error, int error_size) {
    if (!box || !path) {
        copyString("invalid argument", error, error_size);
        return -1;
    }
    LMB_GUARD(-1,
        std::unique_ptr<lmb::ISaveOptions> o = lmb::ISaveOptions::forPath(path);
        if (!o) { copyString(std::string("unknown file type: ") + path, error, error_size); return -1; }
        if (auto* g = dynamic_cast<lmb::GifSaveOptions*>(o.get())) {
            g->loops = loops;
            g->colors = colors;
            g->dither = dither != 0;
        } else if (auto* w = dynamic_cast<lmb::WebpSaveOptions*>(o.get())) {
            w->loops = loops;
        } else if (auto* p = dynamic_cast<lmb::PngSaveOptions*>(o.get())) {
            p->loops = loops;
        }
        std::string err;
        if (box->core.saveAnimation(path, *o, {start, end, frame_rate}, &err)) return 0;
        copyString(err, error, error_size);
        return -1;)
}

// ---- layers ---------------------------------------------------------------------

// ---- layer stacks (group == NULL: box.layers) ------------------------------------

extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
lmb::Layers* stackOf(lmb_box* box, lmb_layer* group) {
    if (!box) return nullptr;
    if (!group) return &box->core.layers;
    return L(group)->isGroup() ? &L(group)->children() : nullptr;
}
const lmb::Layers* constStackOf(const lmb_box* box, const lmb_layer* group) { // no overloads in extern "C"
    return stackOf(const_cast<lmb_box*>(box), const_cast<lmb_layer*>(group));
}
int countOf(const lmb::Layers* s) { return s ? static_cast<int>(s->count()) : 0; }
} } // namespace, extern "C++"

int lmb_stack_count(const lmb_box* box, const lmb_layer* group) { return countOf(constStackOf(box, group)); }

lmb_layer* lmb_stack_at(lmb_box* box, lmb_layer* group, int index) {
    lmb::Layers* s = stackOf(box, group);
    if (!s || index < 0 || index >= countOf(s)) return nullptr;
    return H((*s)[static_cast<std::size_t>(index)]);
}

lmb_layer* lmb_stack_insert(lmb_box* box, lmb_layer* group, int index, int asGroup, const char* name) {
    lmb::Layers* s = stackOf(box, group);
    if (!s || index < 0 || index > countOf(s)) return nullptr;
    LMB_GUARD(nullptr,
        const auto i = static_cast<std::size_t>(index);
        if (asGroup) return H(s->insertGroup(i, name ? name : ""));
        lmb::Layer& l = s->insert(i);
        if (name) l.name = std::string(name);
        return H(l);)
}

lmb_layer* lmb_stack_add_layered(lmb_box* box, lmb_layer* group, const char* path, char* error, int error_size, char* warnings,
                                 int warnings_size) {
    lmb::Layers* s = stackOf(box, group);
    if (!s || !path) {
        copyString("invalid argument", error, error_size);
        return nullptr;
    }
    LMB_GUARD(nullptr,
        std::string err;
        std::vector<std::string> notes;
        lmb::Layer* l = s->addLayered(path, &err, &notes);
        std::string joined;
        for (const std::string& w : notes)
            joined += (joined.empty() ? "" : "\n") + w;
        copyString(joined, warnings, warnings_size);
        if (!l) {
            copyString(err, error, error_size);
            return nullptr;
        }
        return H(*l);)
}

int lmb_stack_remove(lmb_box* box, lmb_layer* group, int index) {
    lmb::Layers* s = stackOf(box, group);
    if (!s || index < 0 || index >= countOf(s)) return -1;
    LMB_GUARD(-1, return s->remove(static_cast<std::size_t>(index)) ? 0 : 1;)
}

int lmb_stack_move(lmb_box* box, lmb_layer* group, int from, int to) {
    lmb::Layers* s = stackOf(box, group);
    const int n = countOf(s);
    if (!s || from < 0 || to < 0 || from >= n || to >= n) return -1;
    LMB_GUARD(-1, return s->move(static_cast<std::size_t>(from), static_cast<std::size_t>(to)) ? 0 : 1;)
}

lmb_layer* lmb_stack_find(lmb_box* box, lmb_layer* group, const char* path) {
    lmb::Layers* s = stackOf(box, group);
    if (!s || !path) return nullptr;
    LMB_GUARD(nullptr, lmb::Layer* l = s->find(path); return l ? H(*l) : nullptr;)
}

// ---- box.layers shortcuts ------------------------------------------------------------

int lmb_layers_count(const lmb_box* box) { return lmb_stack_count(box, nullptr); }
lmb_layer* lmb_layers_add(lmb_box* box) { return lmb_stack_insert(box, nullptr, lmb_layers_count(box), 0, nullptr); }
lmb_layer* lmb_layers_add_group(lmb_box* box, const char* name) {
    return lmb_stack_insert(box, nullptr, lmb_layers_count(box), 1, name);
}
lmb_layer* lmb_layers_insert(lmb_box* box, int index) { return lmb_stack_insert(box, nullptr, index, 0, nullptr); }
lmb_layer* lmb_layers_at(lmb_box* box, int index) { return lmb_stack_at(box, nullptr, index); }
int lmb_layers_index_of(const lmb_box* box, const lmb_layer* layer) {
    if (!box || !layer) return -1;
    const auto i = L(layer)->index(); // position within its own group
    return i ? static_cast<int>(*i) : -1;
}
int lmb_layers_remove(lmb_box* box, int index) { return lmb_stack_remove(box, nullptr, index); }
int lmb_layers_move(lmb_box* box, int from, int to) { return lmb_stack_move(box, nullptr, from, to); }
lmb_layer* lmb_layers_find(lmb_box* box, const char* path) { return lmb_stack_find(box, nullptr, path); }

// ---- tree ---------------------------------------------------------------------------

int lmb_layer_is_group(const lmb_layer* layer) { return layer && L(layer)->isGroup() ? 1 : 0; }
lmb_layer* lmb_layer_parent(const lmb_layer* layer) {
    if (!layer) return nullptr;
    lmb::Layer* p = L(layer)->parent();
    return p ? H(*p) : nullptr;
}
int lmb_layer_get_path(const lmb_layer* layer, char* buf, int size) {
    if (!layer) return copyString("", buf, size);
    LMB_GUARD(copyString("", buf, size), return copyString(L(layer)->path(), buf, size);)
}
int lmb_layer_move_to(lmb_box* box, lmb_layer* layer, lmb_layer* group, int index) {
    lmb::Layers* s = stackOf(box, group);
    if (!s || !layer || index < 0) return -1;
    LMB_GUARD(-1, return L(layer)->moveTo(*s, static_cast<std::size_t>(index)) ? 0 : 1;)
}
int lmb_layer_get_blend_scope(const lmb_layer* layer) { return layer ? static_cast<int>(L(layer)->blendScope.get()) : 0; }
int lmb_layer_set_blend_scope(lmb_layer* layer, int scope) {
    if (!layer || scope < 0 || scope > 2) return -1;
    LMB_GUARD(-1, L(layer)->blendScope = static_cast<lmb::BlendScope>(scope); return 0;)
}

// ---- tags ----------------------------------------------------------------------------

int lmb_layer_add_tag(lmb_layer* layer, const char* tag) {
    if (!layer || !tag) return 0;
    LMB_GUARD(0, return L(layer)->addTag(tag) ? 1 : 0;)
}
int lmb_layer_remove_tag(lmb_layer* layer, const char* tag) {
    if (!layer || !tag) return 0;
    LMB_GUARD(0, return L(layer)->removeTag(tag) ? 1 : 0;)
}
int lmb_layer_has_tag(const lmb_layer* layer, const char* tag) {
    if (!layer || !tag) return 0;
    LMB_GUARD(0, return L(layer)->hasTag(tag) ? 1 : 0;)
}
int lmb_layer_tag_count(const lmb_layer* layer) { return layer ? static_cast<int>(L(layer)->tags().size()) : 0; }
int lmb_layer_get_tag(const lmb_layer* layer, int index, char* buf, int size) {
    if (!layer || index < 0 || index >= lmb_layer_tag_count(layer)) return copyString("", buf, size);
    return copyString(L(layer)->tags()[static_cast<std::size_t>(index)], buf, size);
}
int lmb_stack_find_by_tag(lmb_box* box, lmb_layer* group, const char* tag, lmb_layer** out, int max) {
    lmb::Layers* s = stackOf(box, group);
    if (!s || !tag) return 0;
    LMB_GUARD(0,
        const std::vector<lmb::Layer*> found = s->findByTag(tag);
        for (int i = 0; out && i < max && i < static_cast<int>(found.size()); ++i)
            out[i] = H(*found[static_cast<std::size_t>(i)]);
        return static_cast<int>(found.size());)
}

int lmb_layer_save(const lmb_layer* layer, const char* path, char* error, int error_size) {
    return lmb_layer_save_ex(layer, path, 1, error, error_size);
}

int lmb_layer_save_ex(const lmb_layer* layer, const char* path, int with_adjustments, char* error, int error_size) {
    if (!layer || !path) {
        copyString("invalid argument", error, error_size);
        return -1;
    }
    LMB_GUARD(-1,
        const auto options = optionsFor(path, with_adjustments, error, error_size);
        if (!options) return -1;
        std::string err;
        if (L(layer)->save(path, *options, &err)) return 0;
        copyString(err, error, error_size);
        return -1;)
}

// ---- masks ---------------------------------------------------------------------------

int lmb_layer_set_mask(lmb_layer* layer, const std::uint8_t* data, int w, int h, int stride) {
    if (!layer || !validTarget(data, w, h, stride)) return 0;
    LMB_GUARD(0,
        lmb::Image img(w, h);
        if (img.isNull()) return 0;
        for (int y = 0; y < h; ++y)
            std::memcpy(img.scanLine(y), data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride),
                        static_cast<std::size_t>(img.stride()));
        L(layer)->setMask(img);
        return 1;)
}
void lmb_layer_clear_mask(lmb_layer* layer) {
    if (layer) LMB_GUARD_VOID(L(layer)->clearMask();)
}
int lmb_layer_has_mask(const lmb_layer* layer) { return layer && L(layer)->hasMask() ? 1 : 0; }

int lmb_layer_set_vector_mask(lmb_layer* layer, const int* commands, int count, const double* coords, int coordCount,
                              int fillRule) {
    if (!layer || count < 0 || coordCount < 0 || (count > 0 && !commands) || (coordCount > 0 && !coords) ||
        (fillRule != LMB_FILL_NONZERO && fillRule != LMB_FILL_EVENODD))
        return 0;
    LMB_GUARD(0,
        lmb::VectorPath path;
        int c = 0;
        auto need = [&](int n) { return c + n <= coordCount; };
        for (int i = 0; i < count; ++i) {
            const double* p = coords + c;
            switch (commands[i]) {
            case LMB_PATH_MOVE: if (!need(2)) return 0; path.moveTo(p[0], p[1]); c += 2; break;
            case LMB_PATH_LINE: if (!need(2)) return 0; path.lineTo(p[0], p[1]); c += 2; break;
            case LMB_PATH_QUAD: if (!need(4)) return 0; path.quadTo(p[0], p[1], p[2], p[3]); c += 4; break;
            case LMB_PATH_CUBIC: if (!need(6)) return 0; path.cubicTo(p[0], p[1], p[2], p[3], p[4], p[5]); c += 6; break;
            case LMB_PATH_CLOSE: path.close(); break;
            default: return 0;
            }
        }
        if (c != coordCount) return 0;
        L(layer)->setVectorMask(std::move(path), fillRule == LMB_FILL_EVENODD ? lmb::FillRule::EvenOdd : lmb::FillRule::NonZero);
        return 1;)
}
void lmb_layer_clear_vector_mask(lmb_layer* layer) {
    if (layer) LMB_GUARD_VOID(L(layer)->clearVectorMask();)
}
int lmb_layer_has_vector_mask(const lmb_layer* layer) { return layer && L(layer)->hasVectorMask() ? 1 : 0; }
int lmb_layer_get_mask_enabled(const lmb_layer* layer) { return layer && L(layer)->maskEnabled ? 1 : 0; }
void lmb_layer_set_mask_enabled(lmb_layer* layer, int v) {
    if (layer) LMB_GUARD_VOID(L(layer)->maskEnabled = v != 0;)
}
int lmb_layer_get_mask_inverted(const lmb_layer* layer) { return layer && L(layer)->maskInverted ? 1 : 0; }
void lmb_layer_set_mask_inverted(lmb_layer* layer, int v) {
    if (layer) LMB_GUARD_VOID(L(layer)->maskInverted = v != 0;)
}

void lmb_layers_clear(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.layers.clear();)
}

int lmb_layer_load(lmb_layer* layer, const char* path) {
    if (!layer || !path) return 0;
    LMB_GUARD(0, return L(layer)->load(path) ? 1 : 0;)
}

int lmb_layer_load_page(lmb_layer* layer, const char* path, int page) {
    if (!layer || !path) return 0;
    LMB_GUARD(0, return L(layer)->loadPage(path, page) ? 1 : 0;)
}

int lmb_layer_page(const lmb_layer* layer) {
    if (!layer) return 0;
    LMB_GUARD(0, return reinterpret_cast<const lmb::Layer*>(layer)->page();)
}

int lmb_page_count(const char* path) {
    if (!path) return 0;
    LMB_GUARD(0, return lmb::Layer::pageCount(path);)
}

int lmb_layer_load_from_memory(lmb_layer* layer, const void* data, size_t size) {
    if (!layer) return 0;
    LMB_GUARD(0, return L(layer)->loadFromMemory(data, size) ? 1 : 0;)
}

int lmb_layer_set_image(lmb_layer* layer, const std::uint8_t* data, int w, int h, int stride) {
    if (!layer || !data || w <= 0 || h <= 0 || stride < w * 4) return 0;
    LMB_GUARD(0,
        lmb::Image img(w, h);
        if (img.isNull()) return 0;
        for (int y = 0; y < h; ++y)
            std::memcpy(img.scanLine(y), data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride),
                        static_cast<std::size_t>(img.stride()));
        L(layer)->setImage(std::move(img));
        return 1;)
}

void lmb_layer_clear_image(lmb_layer* layer) {
    if (layer) LMB_GUARD_VOID(L(layer)->clearImage();)
}

void lmb_layer_get_size(const lmb_layer* layer, int* w, int* h) {
    if (!layer) return;
    const lmb::Size s = L(layer)->size();
    if (w) *w = s.width;
    if (h) *h = s.height;
}

int lmb_still_event_info(lmb_box* box, uint64_t* id, double* time, int* x, int* y, int* w, int* h) {
    if (!box || !box->stillEvent) return -1;
    const lmb::StillEnhanceEvent& e = *box->stillEvent;
    if (id) *id = e.id;
    if (time) *time = e.time;
    if (x) *x = e.visibleRegion.x;
    if (y) *y = e.visibleRegion.y;
    if (w) *w = e.visibleRegion.width;
    if (h) *h = e.visibleRegion.height;
    return 0;
}

int lmb_still_event_copy_result(lmb_box* box, std::uint8_t* data, int w, int h, int stride) {
    if (!box || !box->stillEvent || !box->stillEvent->result || !validTarget(data, w, h, stride)) return -1;
    const lmb::Image& img = *box->stillEvent->result;
    if (img.width() != w || img.height() != h) return -1;
    for (int y = 0; y < h; ++y)
        std::memcpy(data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), img.scanLine(y), static_cast<std::size_t>(w) * 4u);
    return 0;
}

int lmb_still_event_set_result(lmb_box* box, const std::uint8_t* data, int w, int h, int stride) {
    if (!box || !box->stillEvent || !box->stillEvent->result || !validTarget(data, w, h, stride)) return -1;
    lmb::Image& img = *box->stillEvent->result;
    if (img.width() != w || img.height() != h) return -1;
    for (int y = 0; y < h; ++y)
        std::memcpy(img.scanLine(y), data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), static_cast<std::size_t>(w) * 4u);
    return 0;
}

int lmb_playback_provide_still(lmb_box* box, uint64_t id, const std::uint8_t* data, int w, int h, int stride, int input) {
    if (!box || !validTarget(data, w, h, stride)) return 0;
    LMB_GUARD(0, {
        lmb::Image img(w, h);
        for (int y = 0; y < h; ++y)
            std::memcpy(img.scanLine(y), data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), static_cast<std::size_t>(w) * 4u);
        auto& cp = box->core.controlPanel;
        return (input ? cp.provideStillInput(id, std::move(img)) : cp.provideStill(id, std::move(img))) ? 1 : 0;
    })
}

void lmb_layer_get_image_size(const lmb_layer* layer, int* w, int* h) {
    if (!layer) return;
    const lmb::Image& img = L(layer)->image();
    if (w) *w = img.width();
    if (h) *h = img.height();
}

int lmb_layer_copy_image(const lmb_layer* layer, std::uint8_t* data, int w, int h, int stride) {
    if (!layer || !validTarget(data, w, h, stride)) return -1;
    const lmb::Image& img = L(layer)->image();
    if (img.width() != w || img.height() != h) return -1;
    for (int y = 0; y < h; ++y)
        std::memcpy(data + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), img.scanLine(y),
                    static_cast<std::size_t>(img.stride()));
    return 0;
}

int lmb_layer_get_visible(const lmb_layer* layer) { return layer && L(layer)->visible ? 1 : 0; }
void lmb_layer_set_visible(lmb_layer* layer, int visible) {
    if (layer) LMB_GUARD_VOID(L(layer)->visible = visible != 0;)
}
double lmb_layer_get_opacity(const lmb_layer* layer) { return layer ? L(layer)->opacity.get() : 0.0; }
void lmb_layer_set_opacity(lmb_layer* layer, double opacity) {
    if (layer) LMB_GUARD_VOID(L(layer)->opacity = opacity;)
}

int lmb_layer_get_blend_mode(const lmb_layer* layer) { return layer ? static_cast<int>(L(layer)->blendMode.get()) : 0; }
int lmb_layer_set_blend_mode(lmb_layer* layer, int mode) {
    if (!layer || mode < 0 || mode >= lmb::kBlendModeCount) return -1;
    LMB_GUARD(-1, L(layer)->blendMode = static_cast<lmb::BlendMode>(mode); return 0;)
}

int lmb_layer_get_name(const lmb_layer* layer, char* buf, int size) {
    if (!layer) return copyString("", buf, size);
    return copyString(L(layer)->name.get(), buf, size);
}
void lmb_layer_set_name(lmb_layer* layer, const char* name) {
    if (layer) LMB_GUARD_VOID(L(layer)->name = std::string(name ? name : "");)
}
int lmb_layer_has_error(const lmb_layer* layer) { return layer && L(layer)->hasError() ? 1 : 0; }
int lmb_layer_get_error(const lmb_layer* layer, char* buf, int size) {
    if (!layer) return copyString("", buf, size);
    return copyString(L(layer)->errorMessage(), buf, size);
}

// ---- events -----------------------------------------------------------------------

void lmb_box_set_event_callback(lmb_box* box, lmb_event_callback callback, void* user_data) {
    if (!box) return;
    box->callback = callback;
    box->userData = user_data;
}

// ---- media layers, playback -----------------------------------------------------

// ---- text layers ----
extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
void toC(const lmb::TextSettings& s, lmb_text_settings* o) {
    o->text = nullptr;
    o->font_family = nullptr;
    o->size = s.size;
    o->weight = s.weight;
    o->italic = s.italic ? 1 : 0;
    o->underline = s.underline ? 1 : 0;
    o->color = toArgb(s.color);
    o->align = static_cast<int>(s.align);
    o->line_height = s.lineHeight;
    o->letter_spacing = s.letterSpacing;
    o->box_width = s.boxWidth;
    o->stroke_color = toArgb(s.strokeColor);
    o->stroke_width = s.strokeWidth;
}
} } // namespace, extern "C++"

void lmb_text_settings_init(lmb_text_settings* settings) {
    if (settings)
        toC(lmb::TextSettings(), settings);
}
int lmb_layer_set_text(lmb_layer* layer, const lmb_text_settings* in) {
    if (!layer || !in || L(layer)->isGroup()) return 0;
    LMB_GUARD(0,
        lmb::TextSettings s;
        s.text = in->text ? in->text : "";
        if (in->font_family) s.fontFamily = in->font_family;
        s.size = in->size;
        s.weight = in->weight;
        s.italic = in->italic != 0;
        s.underline = in->underline != 0;
        s.color = fromArgb(in->color);
        s.align = in->align == LMB_TEXT_ALIGN_CENTER ? lmb::TextAlign::Center : in->align == LMB_TEXT_ALIGN_RIGHT ? lmb::TextAlign::Right : lmb::TextAlign::Left;
        s.lineHeight = in->line_height;
        s.letterSpacing = in->letter_spacing;
        s.boxWidth = in->box_width;
        s.strokeColor = fromArgb(in->stroke_color);
        s.strokeWidth = in->stroke_width;
        L(layer)->setText(s);
        return 1;)
}
int lmb_layer_is_text(const lmb_layer* layer) { return layer && L(layer)->isText() ? 1 : 0; }
int lmb_layer_get_text_settings(const lmb_layer* layer, lmb_text_settings* out) {
    if (!out) return 0;
    toC(layer ? L(layer)->textSettings() : lmb::TextSettings(), out);
    return layer && L(layer)->isText() ? 1 : 0;
}
int lmb_layer_get_text(const lmb_layer* layer, char* buf, int size) { return copyString(layer ? L(layer)->textSettings().text : "", buf, size); }
int lmb_layer_get_text_font_family(const lmb_layer* layer, char* buf, int size) {
    return copyString(layer ? L(layer)->textSettings().fontFamily : lmb::TextSettings().fontFamily, buf, size);
}
int lmb_layer_text_length(const lmb_layer* layer) { return layer ? L(layer)->textLength() : 0; }
void lmb_layer_text_caret(const lmb_layer* layer, int index, double* x, double* y, double* width, double* height) {
    const lmb::RectF r = layer ? L(layer)->textCaret(index) : lmb::RectF();
    if (x) *x = r.x;
    if (y) *y = r.y;
    if (width) *width = r.width;
    if (height) *height = r.height;
}
int lmb_layer_text_index_at(const lmb_layer* layer, double x, double y) { return layer ? L(layer)->textIndexAt({x, y}) : 0; }
int lmb_layer_text_range_rects(const lmb_layer* layer, int from, int to, double* rects, int maxRects) {
    if (!layer) return 0;
    LMB_GUARD(0,
        const auto all = L(layer)->textRangeRects(from, to);
        for (std::size_t i = 0; rects && i < all.size() && static_cast<int>(i) < maxRects; ++i) {
            rects[i * 4] = all[i].x;
            rects[i * 4 + 1] = all[i].y;
            rects[i * 4 + 2] = all[i].width;
            rects[i * 4 + 3] = all[i].height;
        }
        return static_cast<int>(all.size());)
}
int lmb_layer_text_line_start(const lmb_layer* layer, int index) { return layer ? L(layer)->textLineStart(index) : 0; }
int lmb_layer_text_line_end(const lmb_layer* layer, int index) { return layer ? L(layer)->textLineEnd(index) : 0; }
int lmb_font_families(char* buf, int size) {
    LMB_GUARD(copyString("", buf, size),
        std::string all;
        for (const std::string& f : lmb::availableFontFamilies())
            all += (all.empty() ? "" : "\n") + f;
        return copyString(all, buf, size);)
}

// ---- layer styles ----
int lmb_layer_set_style_json(lmb_layer* layer, const char* json, const lmb_style_pattern* patterns, int count, char* error, int errorSize) {
    if (!layer || !json) return 0;
    LMB_GUARD(0,
        std::vector<lmb::Pattern> list;
        for (int i = 0; patterns && i < count; ++i) {
            const lmb_style_pattern& p = patterns[i];
            auto img = std::make_shared<lmb::Image>(std::max(0, p.width), std::max(0, p.height));
            for (int y = 0; p.data && y < img->height(); ++y)
                std::memcpy(img->scanLine(y), p.data + static_cast<std::ptrdiff_t>(y) * p.stride, static_cast<std::size_t>(img->width()) * 4);
            list.push_back(std::move(img));
        }
        lmb::LayerStyle style;
        std::string err;
        if (!lmb::layerStyleFromJson(json, style, list, &err)) {
            copyString(err, error, errorSize);
            return 0;
        }
        L(layer)->setStyle(style);
        return 1;)
}
int lmb_layer_get_style_json(const lmb_layer* layer, char* buf, int size) {
    LMB_GUARD(copyString("", buf, size),
        std::vector<lmb::Pattern> patterns; // (numbered like lmb_layer_get_style_pattern)
        return copyString(lmb::layerStyleToJson(layer ? L(layer)->style() : lmb::LayerStyle(), &patterns), buf, size);)
}
int lmb_layer_get_style_pattern(const lmb_layer* layer, int index, std::uint8_t* data, int stride, int* width, int* height) {
    if (!layer) return 0;
    LMB_GUARD(0,
        std::vector<lmb::Pattern> list;
        lmb::layerStyleToJson(L(layer)->style(), &list);
        if (index < 0 || static_cast<std::size_t>(index) >= list.size() || !list[static_cast<std::size_t>(index)]) return 0;
        const lmb::Image& img = *list[static_cast<std::size_t>(index)];
        if (width) *width = img.width();
        if (height) *height = img.height();
        for (int y = 0; data && y < img.height(); ++y)
            std::memcpy(data + static_cast<std::ptrdiff_t>(y) * stride, img.scanLine(y), static_cast<std::size_t>(img.width()) * 4);
        return 1;)
}
int lmb_layer_style_schema_json(char* buf, int size) {
    LMB_GUARD(copyString("", buf, size), return copyString(lmb::layerStyleSchemaJson(), buf, size);)
}
int lmb_layer_style_default_json(char* buf, int size) {
    LMB_GUARD(copyString("", buf, size), return copyString(lmb::layerStyleToJson(lmb::LayerStyle()), buf, size);)
}
void lmb_document_get_global_light(const lmb_box* box, double* angle, double* altitude) {
    if (angle) *angle = box ? box->core.document.globalLightAngle.get() : 120.0;
    if (altitude) *altitude = box ? box->core.document.globalLightAltitude.get() : 30.0;
}
void lmb_document_set_global_light(lmb_box* box, double angle, double altitude) {
    if (!box) return;
    LMB_GUARD_VOID(box->core.document.globalLightAngle = angle; box->core.document.globalLightAltitude = altitude;)
}

int lmb_layer_is_media(const lmb_layer* layer) { return layer && L(layer)->isMedia() ? 1 : 0; }
double lmb_layer_get_media_duration(const lmb_layer* layer) { return layer ? L(layer)->mediaDuration() : 0.0; }
int lmb_layer_is_hardware_decoded(const lmb_layer* layer) { return layer && L(layer)->isHardwareDecoded() ? 1 : 0; }
int lmb_layer_is_still_enhanced(const lmb_layer* layer) { return layer && L(layer)->isStillEnhanced() ? 1 : 0; }
double lmb_layer_get_delay(const lmb_layer* layer) { return layer ? L(layer)->delay.get() : 0.0; }
void lmb_layer_set_delay(lmb_layer* layer, double seconds) {
    if (layer) LMB_GUARD_VOID(L(layer)->delay = seconds;)
}
double lmb_layer_get_volume(const lmb_layer* layer) { return layer ? L(layer)->volume.get() : 0.0; }
void lmb_layer_set_volume(lmb_layer* layer, double volume) {
    if (layer) LMB_GUARD_VOID(L(layer)->volume = volume;)
}

double lmb_layer_get_adjustment(const lmb_layer* layer, int prop) {
    if (!layer)
        return 0.0;
    const lmb::Adjustments& a = L(layer)->adjustments;
    switch (prop) {
    case LMB_ADJUST_ENABLED: return a.enabled.get() ? 1.0 : 0.0;
    case LMB_ADJUST_BRIGHTNESS: return a.brightness.get();
    case LMB_ADJUST_CONTRAST: return a.contrast.get();
    case LMB_ADJUST_GAMMA: return a.gamma.get();
    case LMB_ADJUST_SATURATION: return a.saturation.get();
    case LMB_ADJUST_HUE: return a.hue.get();
    case LMB_ADJUST_THRESHOLD: return a.threshold.get() ? 1.0 : 0.0;
    case LMB_ADJUST_THRESHOLD_LEVEL: return a.thresholdLevel.get();
    case LMB_ADJUST_SHARPEN: return a.sharpen.get();
    case LMB_ADJUST_SHARPEN_RADIUS: return a.sharpenRadius.get();
    case LMB_ADJUST_GRAIN_VARIANCE: return a.grainVariance.get();
    case LMB_ADJUST_DENOISE_LUMA_SPATIAL: return a.denoiseLumaSpatial.get();
    case LMB_ADJUST_DENOISE_LUMA_TEMPORAL: return a.denoiseLumaTemporal.get();
    case LMB_ADJUST_DENOISE_CHROMA_SPATIAL: return a.denoiseChromaSpatial.get();
    case LMB_ADJUST_DENOISE_CHROMA_TEMPORAL: return a.denoiseChromaTemporal.get();
    case LMB_ADJUST_ANTI_FLICKER: return a.antiFlicker.get();
    case LMB_ADJUST_DEBLUR: return a.deblur.get();
    case LMB_ADJUST_DEBLUR_RADIUS: return a.deblurRadius.get();
    case LMB_ADJUST_MOTION_DEBLUR: return a.motionDeblur.get();
    case LMB_ADJUST_MOTION_DEBLUR_SHUTTER: return a.motionDeblurShutter.get();
    case LMB_ADJUST_DEBLOCK: return a.deblock.get();
    case LMB_ADJUST_DERING: return a.dering.get();
    case LMB_ADJUST_DEBAND: return a.deband.get();
    case LMB_ADJUST_REPAIR_BLOCKS: return a.repairBlocks.get() ? 1.0 : 0.0;
    case LMB_ADJUST_SHADOWS: return a.shadows.get();
    case LMB_ADJUST_HIGHLIGHTS: return a.highlights.get();
    case LMB_ADJUST_SHADOW_RADIUS: return a.shadowRadius.get();
    default: return 0.0;
    }
}

int lmb_layer_set_adjustment(lmb_layer* layer, int prop, double value) {
    if (!layer)
        return 0;
    LMB_GUARD(0,
        lmb::Adjustments& a = L(layer)->adjustments;
        switch (prop) {
        case LMB_ADJUST_ENABLED: a.enabled = value != 0.0; return 1;
        case LMB_ADJUST_BRIGHTNESS: a.brightness = value; return 1;
        case LMB_ADJUST_CONTRAST: a.contrast = value; return 1;
        case LMB_ADJUST_GAMMA: a.gamma = value; return 1;
        case LMB_ADJUST_SATURATION: a.saturation = value; return 1;
        case LMB_ADJUST_HUE: a.hue = value; return 1;
        case LMB_ADJUST_THRESHOLD: a.threshold = value != 0.0; return 1;
        case LMB_ADJUST_THRESHOLD_LEVEL: a.thresholdLevel = value; return 1;
        case LMB_ADJUST_SHARPEN: a.sharpen = value; return 1;
        case LMB_ADJUST_SHARPEN_RADIUS: a.sharpenRadius = value; return 1;
        case LMB_ADJUST_GRAIN_VARIANCE: a.grainVariance = value; return 1;
        case LMB_ADJUST_DENOISE_LUMA_SPATIAL: a.denoiseLumaSpatial = value; return 1;
        case LMB_ADJUST_DENOISE_LUMA_TEMPORAL: a.denoiseLumaTemporal = value; return 1;
        case LMB_ADJUST_DENOISE_CHROMA_SPATIAL: a.denoiseChromaSpatial = value; return 1;
        case LMB_ADJUST_DENOISE_CHROMA_TEMPORAL: a.denoiseChromaTemporal = value; return 1;
        case LMB_ADJUST_ANTI_FLICKER: a.antiFlicker = value; return 1;
        case LMB_ADJUST_DEBLUR: a.deblur = value; return 1;
        case LMB_ADJUST_DEBLUR_RADIUS: a.deblurRadius = value; return 1;
        case LMB_ADJUST_MOTION_DEBLUR: a.motionDeblur = value; return 1;
        case LMB_ADJUST_MOTION_DEBLUR_SHUTTER: a.motionDeblurShutter = value; return 1;
        case LMB_ADJUST_DEBLOCK: a.deblock = value; return 1;
        case LMB_ADJUST_DERING: a.dering = value; return 1;
        case LMB_ADJUST_DEBAND: a.deband = value; return 1;
        case LMB_ADJUST_REPAIR_BLOCKS: a.repairBlocks = value != 0.0; return 1;
        case LMB_ADJUST_SHADOWS: a.shadows = value; return 1;
        case LMB_ADJUST_HIGHLIGHTS: a.highlights = value; return 1;
        case LMB_ADJUST_SHADOW_RADIUS: a.shadowRadius = value; return 1;
        default: return 0;
        })
    return 0;
}

void lmb_layer_reset_adjustments(lmb_layer* layer) {
    if (layer) LMB_GUARD_VOID(L(layer)->adjustments.reset();)
}

int lmb_layer_adjustments_active(const lmb_layer* layer) { return layer && L(layer)->adjustments.isActive() ? 1 : 0; }

double lmb_layer_get_transform(const lmb_layer* layer, int prop) {
    if (!layer) return 0.0;
    const lmb::TransformSettings t = L(layer)->transform.settings();
    switch (prop) {
    case LMB_TRANSFORM_X: return t.x;
    case LMB_TRANSFORM_Y: return t.y;
    case LMB_TRANSFORM_SCALE_X: return t.scaleX;
    case LMB_TRANSFORM_SCALE_Y: return t.scaleY;
    case LMB_TRANSFORM_ANGLE: return t.angle;
    case LMB_TRANSFORM_FLIP_HORIZONTAL: return t.flipHorizontal ? 1.0 : 0.0;
    case LMB_TRANSFORM_FLIP_VERTICAL: return t.flipVertical ? 1.0 : 0.0;
    default: return 0.0;
    }
}
void lmb_layer_set_transform(lmb_layer* layer, int prop, double v) {
    if (!layer) return;
    LMB_GUARD_VOID(
        lmb::TransformSettings t = L(layer)->transform.settings();
        switch (prop) {
        case LMB_TRANSFORM_X: t.x = v; break;
        case LMB_TRANSFORM_Y: t.y = v; break;
        case LMB_TRANSFORM_SCALE_X: t.scaleX = v; break;
        case LMB_TRANSFORM_SCALE_Y: t.scaleY = v; break;
        case LMB_TRANSFORM_ANGLE: t.angle = v; break;
        case LMB_TRANSFORM_FLIP_HORIZONTAL: t.flipHorizontal = v != 0.0; break;
        case LMB_TRANSFORM_FLIP_VERTICAL: t.flipVertical = v != 0.0; break;
        default: return;
        }
        L(layer)->transform.setSettings(t);)
}
void lmb_layer_reset_transform(lmb_layer* layer) {
    if (layer) LMB_GUARD_VOID(L(layer)->transform.reset();)
}
void lmb_layer_map_transform(const lmb_layer* layer, int to_document, double* x, double* y) {
    if (!layer || !x || !y) return;
    const lmb::PointF p = to_document ? L(layer)->transform.mapToDocument({*x, *y}) : L(layer)->transform.mapFromDocument({*x, *y});
    *x = p.x;
    *y = p.y;
}
void lmb_layer_transform_bounds(const lmb_layer* layer, double* x, double* y, double* w, double* h) {
    const lmb::RectF r = layer ? L(layer)->transform.bounds() : lmb::RectF{};
    if (x) *x = r.x;
    if (y) *y = r.y;
    if (w) *w = r.width;
    if (h) *h = r.height;
}

int lmb_layer_get_rotation(const lmb_layer* layer) { return layer ? static_cast<int>(L(layer)->rotation.get()) : 0; }
int lmb_layer_set_rotation(lmb_layer* layer, int rotation) {
    if (!layer || rotation < 0 || rotation > 3)
        return 0;
    LMB_GUARD(0, L(layer)->rotation = static_cast<lmb::Rotation>(rotation);)
    return 1;
}

double lmb_playback_get_double(const lmb_box* box, int prop) {
    if (!box)
        return 0.0;
    const lmb::ControlPanel& p = box->core.controlPanel;
    switch (prop) {
    case LMB_PLAYBACK_CURRENT_TIME: return p.currentTime;
    case LMB_PLAYBACK_VOLUME: return p.volume;
    case LMB_PLAYBACK_SPEED: return p.speed;
    case LMB_PLAYBACK_DURATION: return p.duration();
    case LMB_PLAYBACK_PANEL_OPACITY: return p.opacity;
    case LMB_PLAYBACK_HOVER_PREVIEW_WIDTH: return p.hoverPreviewWidth;
    case LMB_PLAYBACK_PANEL_AUTO_HIDE_DELAY: return p.autoHideDelay;
    default: return 0.0;
    }
}

int lmb_playback_set_double(lmb_box* box, int prop, double value) {
    if (!box)
        return -1;
    lmb::ControlPanel& p = box->core.controlPanel;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_PLAYBACK_CURRENT_TIME: p.currentTime = value; return 0;
        case LMB_PLAYBACK_VOLUME: p.volume = value; return 0;
        case LMB_PLAYBACK_SPEED: p.speed = value; return 0;
        case LMB_PLAYBACK_PANEL_OPACITY: p.opacity = value; return 0;
        case LMB_PLAYBACK_HOVER_PREVIEW_WIDTH: p.hoverPreviewWidth = value; return 0;
        case LMB_PLAYBACK_PANEL_AUTO_HIDE_DELAY: p.autoHideDelay = value; return 0;
        default: return -1;
        })
}

int lmb_playback_get_int(const lmb_box* box, int prop) {
    if (!box)
        return 0;
    const lmb::ControlPanel& p = box->core.controlPanel;
    switch (prop) {
    case LMB_PLAYBACK_PLAYING: return p.isPlaying() ? 1 : 0;
    case LMB_PLAYBACK_MUTED: return p.muted ? 1 : 0;
    case LMB_PLAYBACK_REPEAT: return p.repeat ? 1 : 0;
    case LMB_PLAYBACK_AUTO_PLAY: return p.autoPlay ? 1 : 0;
    case LMB_PLAYBACK_TIME_RANGES_ENABLED: return p.timeRangesEnabled ? 1 : 0;
    case LMB_PLAYBACK_PANEL_ENABLED: return p.enabled ? 1 : 0;
    case LMB_PLAYBACK_PANEL_AUTO_HIDE: return p.autoHide ? 1 : 0;
    case LMB_PLAYBACK_PANEL_SHOWN: return p.isShown() ? 1 : 0;
    case LMB_PLAYBACK_ALLOW_SEEK: return p.allowSeek ? 1 : 0;
    case LMB_PLAYBACK_ALLOW_FRAME_STEP: return p.allowFrameStep ? 1 : 0;
    case LMB_PLAYBACK_ALLOW_SPEED_CHANGE: return p.allowSpeedChange ? 1 : 0;
    case LMB_PLAYBACK_ALLOW_VOLUME_CHANGE: return p.allowVolumeChange ? 1 : 0;
    case LMB_PLAYBACK_ALLOW_REPEAT_CHANGE: return p.allowRepeatChange ? 1 : 0;
    case LMB_PLAYBACK_ALLOW_TIME_RANGE_EDIT: return p.allowTimeRangeEdit ? 1 : 0;
    case LMB_PLAYBACK_HAS_AUDIO: return p.hasAudio() ? 1 : 0;
    case LMB_PLAYBACK_STILL_ENHANCEMENT: return p.stillEnhancement ? 1 : 0;
    case LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS: return p.stillEnhancementRadius;
    case LMB_PLAYBACK_STILL_ENHANCING: return p.isStillEnhancing() ? 1 : 0;
    case LMB_PLAYBACK_SELECTED_TIME_RANGE: return p.selectedTimeRange.get();
    case LMB_PLAYBACK_PLAY_SELECTED_TIME_RANGE_ONLY: return p.playSelectedTimeRangeOnly ? 1 : 0;
    case LMB_PLAYBACK_HOVER_PREVIEW: return p.hoverPreview ? 1 : 0;
    case LMB_PLAYBACK_HOVER_PREVIEW_EXACT: return p.hoverPreviewExact ? 1 : 0;
    default: return 0;
    }
}

int lmb_playback_set_int(lmb_box* box, int prop, int value) {
    if (!box)
        return -1;
    lmb::ControlPanel& p = box->core.controlPanel;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_PLAYBACK_MUTED: p.muted = value != 0; return 0;
        case LMB_PLAYBACK_REPEAT: p.repeat = value != 0; return 0;
        case LMB_PLAYBACK_AUTO_PLAY: p.autoPlay = value != 0; return 0;
        case LMB_PLAYBACK_TIME_RANGES_ENABLED: p.timeRangesEnabled = value != 0; return 0;
        case LMB_PLAYBACK_SELECTED_TIME_RANGE: p.selectedTimeRange = value; return 0;
        case LMB_PLAYBACK_PLAY_SELECTED_TIME_RANGE_ONLY: p.playSelectedTimeRangeOnly = value != 0; return 0;
        case LMB_PLAYBACK_HOVER_PREVIEW: p.hoverPreview = value != 0; return 0;
        case LMB_PLAYBACK_HOVER_PREVIEW_EXACT: p.hoverPreviewExact = value != 0; return 0;
        case LMB_PLAYBACK_PANEL_ENABLED: p.enabled = value != 0; return 0;
        case LMB_PLAYBACK_PANEL_AUTO_HIDE: p.autoHide = value != 0; return 0;
        case LMB_PLAYBACK_ALLOW_SEEK: p.allowSeek = value != 0; return 0;
        case LMB_PLAYBACK_ALLOW_FRAME_STEP: p.allowFrameStep = value != 0; return 0;
        case LMB_PLAYBACK_ALLOW_SPEED_CHANGE: p.allowSpeedChange = value != 0; return 0;
        case LMB_PLAYBACK_ALLOW_VOLUME_CHANGE: p.allowVolumeChange = value != 0; return 0;
        case LMB_PLAYBACK_ALLOW_REPEAT_CHANGE: p.allowRepeatChange = value != 0; return 0;
        case LMB_PLAYBACK_ALLOW_TIME_RANGE_EDIT: p.allowTimeRangeEdit = value != 0; return 0;
        case LMB_PLAYBACK_STILL_ENHANCEMENT: p.stillEnhancement = value != 0; return 0;
        case LMB_PLAYBACK_STILL_ENHANCEMENT_RADIUS: p.stillEnhancementRadius = value; return 0;
        default: return -1;
        })
}

int lmb_playback_do(lmb_box* box, int action) {
    if (!box)
        return -1;
    lmb::ControlPanel& p = box->core.controlPanel;
    LMB_GUARD(-1,
        switch (action) {
        case LMB_PLAYBACK_PLAY: p.play(); return 0;
        case LMB_PLAYBACK_PAUSE: p.pause(); return 0;
        case LMB_PLAYBACK_TOGGLE_PLAY: p.togglePlay(); return 0;
        case LMB_PLAYBACK_STOP: p.stop(); return 0;
        case LMB_PLAYBACK_NEXT_FRAME: p.nextFrame(); return 0;
        case LMB_PLAYBACK_PREV_FRAME: p.prevFrame(); return 0;
        default: return -1;
        })
}

extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
std::optional<double> fromNan(double v) { return std::isnan(v) ? std::nullopt : std::optional<double>(v); }
double toNan(const std::optional<double>& v) { return v ? *v : std::numeric_limits<double>::quiet_NaN(); }
} } // namespace, extern "C++"

int lmb_playback_add_time_range(lmb_box* box, double start, double end) {
    if (!box)
        return -1;
    LMB_GUARD(-1, return static_cast<int>(box->core.controlPanel.addTimeRange(fromNan(start), fromNan(end)));)
}
int lmb_playback_remove_time_range(lmb_box* box, int index) {
    if (!box || index < 0)
        return 0;
    LMB_GUARD(0, return box->core.controlPanel.removeTimeRange(static_cast<std::size_t>(index)) ? 1 : 0;)
}
void lmb_playback_clear_time_ranges(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.controlPanel.clearTimeRanges();)
}
int lmb_playback_time_range_count(const lmb_box* box) { return box ? static_cast<int>(box->core.controlPanel.timeRangeCount()) : 0; }
int lmb_playback_get_time_range(const lmb_box* box, int index, double* start, double* end) {
    if (!box || index < 0 || static_cast<std::size_t>(index) >= box->core.controlPanel.timeRangeCount())
        return -1;
    const lmb::TimeRange r = box->core.controlPanel.timeRange(static_cast<std::size_t>(index));
    if (start) *start = toNan(r.start);
    if (end) *end = toNan(r.end);
    return 0;
}
int lmb_playback_set_time_range(lmb_box* box, int index, double start, double end) {
    if (!box || index < 0 || static_cast<std::size_t>(index) >= box->core.controlPanel.timeRangeCount())
        return -1;
    LMB_GUARD(-1, box->core.controlPanel.setTimeRange(static_cast<std::size_t>(index), {fromNan(start), fromNan(end)}); return 0;)
}
int lmb_playback_mark_time_range_start(lmb_box* box) {
    if (!box) return -1;
    LMB_GUARD(-1, return static_cast<int>(box->core.controlPanel.markTimeRangeStart());)
}
int lmb_playback_mark_time_range_end(lmb_box* box) {
    if (!box) return -1;
    LMB_GUARD(-1, return static_cast<int>(box->core.controlPanel.markTimeRangeEnd());)
}
int lmb_playback_select_next_time_range(lmb_box* box) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.controlPanel.selectNextTimeRange() ? 1 : 0;)
}
int lmb_playback_select_prev_time_range(lmb_box* box) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.controlPanel.selectPrevTimeRange() ? 1 : 0;)
}
int lmb_playback_remove_selected_time_range(lmb_box* box) {
    if (!box) return 0;
    LMB_GUARD(0, return box->core.controlPanel.removeSelectedTimeRange() ? 1 : 0;)
}

// ---- markers ---------------------------------------------------------------------

int lmb_markers_get_int(const lmb_box* box, int prop) {
    if (!box) return 0;
    const lmb::Markers& m = box->core.markers;
    switch (prop) {
    case LMB_MARKERS_ENABLED: return m.enabled ? 1 : 0;
    case LMB_MARKERS_STYLE: return static_cast<int>(m.style.get());
    case LMB_MARKERS_NUMBERED: return m.numbered ? 1 : 0;
    case LMB_MARKERS_COLOR_MODE: return static_cast<int>(m.colorMode.get());
    case LMB_MARKERS_MODIFIERS: return static_cast<int>(m.modifiers.get());
    default: return 0;
    }
}
int lmb_markers_set_int(lmb_box* box, int prop, int v) {
    if (!box) return -1;
    lmb::Markers& m = box->core.markers;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_MARKERS_ENABLED: m.enabled = v != 0; return 0;
        case LMB_MARKERS_STYLE:
            if (v < LMB_MARKER_CROSSHAIR || v > LMB_MARKER_DOT) return -1;
            m.style = static_cast<lmb::MarkerStyle>(v);
            return 0;
        case LMB_MARKERS_NUMBERED: m.numbered = v != 0; return 0;
        case LMB_MARKERS_COLOR_MODE:
            if (v < LMB_MARKER_COLOR_SINGLE || v > LMB_MARKER_COLOR_SEQUENCE) return -1;
            m.colorMode = static_cast<lmb::MarkerColorMode>(v);
            return 0;
        case LMB_MARKERS_MODIFIERS: m.modifiers = static_cast<lmb::Modifiers>(v & 0x0F); return 0;
        default: return -1;
        })
}
double lmb_markers_get_double(const lmb_box* box, int prop) {
    if (!box) return 0.0;
    switch (prop) {
    case LMB_MARKERS_SIZE: return box->core.markers.size;
    case LMB_MARKERS_LINE_WIDTH: return box->core.markers.lineWidth;
    default: return 0.0;
    }
}
int lmb_markers_set_double(lmb_box* box, int prop, double v) {
    if (!box) return -1;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_MARKERS_SIZE: box->core.markers.size = v; return 0;
        case LMB_MARKERS_LINE_WIDTH: box->core.markers.lineWidth = v; return 0;
        default: return -1;
        })
}
uint32_t lmb_markers_get_color(const lmb_box* box) { return box ? toArgb(box->core.markers.color) : 0; }
int lmb_markers_set_color(lmb_box* box, uint32_t argb) {
    if (!box) return -1;
    LMB_GUARD(-1, box->core.markers.color = fromArgb(argb); return 0;)
}
int lmb_markers_get_color_sequence(const lmb_box* box, uint32_t* argb, int capacity) {
    if (!box) return 0;
    const std::vector<lmb::Color>& seq = box->core.markers.colorSequence;
    for (int i = 0; argb && i < capacity && i < static_cast<int>(seq.size()); ++i)
        argb[i] = toArgb(seq[static_cast<std::size_t>(i)]);
    return static_cast<int>(seq.size());
}
int lmb_markers_set_color_sequence(lmb_box* box, const uint32_t* argb, int count) {
    if (!box || count < 0 || (count > 0 && !argb)) return -1;
    LMB_GUARD(-1,
        std::vector<lmb::Color> seq;
        for (int i = 0; i < count; ++i) seq.push_back(fromArgb(argb[i]));
        box->core.markers.colorSequence = seq;
        return 0;)
}
void lmb_markers_enter_mode(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.markers.enterMarkerMode();)
}
void lmb_markers_exit_mode(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.markers.exitMarkerMode();)
}
int lmb_markers_mode_active(const lmb_box* box) { return box && box->core.markers.markerModeActive() ? 1 : 0; }

int lmb_markers_add(lmb_box* box, double x, double y) {
    if (!box) return -1;
    LMB_GUARD(-1,
        lmb::Marker* m = box->core.markers.add(x, y);
        return m ? static_cast<int>(m->index()) : -1;)
}
int lmb_markers_remove(lmb_box* box, int index) {
    if (!box || index < 0 || static_cast<std::size_t>(index) >= box->core.markers.count()) return -1;
    LMB_GUARD(-1, return box->core.markers.remove(static_cast<std::size_t>(index)) ? 0 : -1;)
}
int lmb_markers_remove_near(lmb_box* box, double x, double y, double max_distance) {
    if (!box) return -1;
    LMB_GUARD(-1, return box->core.markers.removeNear(x, y, max_distance);)
}
int lmb_markers_nearest(const lmb_box* box, double x, double y, double max_distance) {
    if (!box) return -1;
    LMB_GUARD(-1, return box->core.markers.nearest(x, y, max_distance);)
}
void lmb_markers_remove_all(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.markers.removeAll();)
}
int lmb_markers_count(const lmb_box* box) { return box ? static_cast<int>(box->core.markers.count()) : 0; }
int lmb_markers_get(const lmb_box* box, int index, double* x, double* y) {
    if (!box || index < 0 || static_cast<std::size_t>(index) >= box->core.markers.count()) return -1;
    const lmb::Marker& m = box->core.markers[static_cast<std::size_t>(index)];
    if (x) *x = m.x;
    if (y) *y = m.y;
    return 0;
}
int lmb_markers_move(lmb_box* box, int index, double x, double y) {
    if (!box || index < 0 || static_cast<std::size_t>(index) >= box->core.markers.count()) return -1;
    LMB_GUARD(-1, return box->core.markers[static_cast<std::size_t>(index)].moveTo(x, y) ? 0 : -1;)
}
uint32_t lmb_markers_color_of(const lmb_box* box, int index) {
    if (!box || index < 0 || static_cast<std::size_t>(index) >= box->core.markers.count()) return 0;
    return toArgb(box->core.markers[static_cast<std::size_t>(index)].color());
}

// ---- minimap ---------------------------------------------------------------------

int lmb_minimap_get_int(const lmb_box* box, int prop) {
    if (!box) return 0;
    const lmb::Minimap& m = box->core.minimap;
    switch (prop) {
    case LMB_MINIMAP_VISIBLE: return m.visible ? 1 : 0;
    case LMB_MINIMAP_CORNER: return static_cast<int>(m.corner.get());
    case LMB_MINIMAP_CLICK_TO_JUMP: return m.clickToJump ? 1 : 0;
    case LMB_MINIMAP_ZOOM_SLIDER: return m.zoomSlider ? 1 : 0;
    case LMB_MINIMAP_AUTO_HIDE: return m.autoHide ? 1 : 0;
    case LMB_MINIMAP_SHOWN: return m.isShown() ? 1 : 0;
    default: return 0;
    }
}
int lmb_minimap_set_int(lmb_box* box, int prop, int v) {
    if (!box) return -1;
    lmb::Minimap& m = box->core.minimap;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_MINIMAP_VISIBLE: m.visible = v != 0; return 0;
        case LMB_MINIMAP_CORNER:
            if (v < LMB_MINIMAP_TOP_LEFT || v > LMB_MINIMAP_BOTTOM_RIGHT) return -1;
            m.corner = static_cast<lmb::MinimapCorner>(v);
            return 0;
        case LMB_MINIMAP_CLICK_TO_JUMP: m.clickToJump = v != 0; return 0;
        case LMB_MINIMAP_ZOOM_SLIDER: m.zoomSlider = v != 0; return 0;
        case LMB_MINIMAP_AUTO_HIDE: m.autoHide = v != 0; return 0;
        default: return -1; /* (SHOWN is read-only) */
        })
}
double lmb_minimap_get_double(const lmb_box* box, int prop) {
    if (!box) return 0.0;
    switch (prop) {
    case LMB_MINIMAP_SIZE: return box->core.minimap.size;
    case LMB_MINIMAP_OPACITY: return box->core.minimap.opacity;
    default: return 0.0;
    }
}
int lmb_minimap_set_double(lmb_box* box, int prop, double v) {
    if (!box) return -1;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_MINIMAP_SIZE: box->core.minimap.size = v; return 0;
        case LMB_MINIMAP_OPACITY: box->core.minimap.opacity = v; return 0;
        default: return -1;
        })
}

// ---- hotkeys ---------------------------------------------------------------------

static_assert(LMB_HOTKEY_COUNT == static_cast<int>(lmb::HotkeyAction::Count), "C hotkey actions out of step");
extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
bool validAction(int a) { return a >= 0 && a < LMB_HOTKEY_COUNT; }
} } // namespace, extern "C++"

int lmb_hotkeys_get_int(const lmb_box* box, int prop) {
    if (!box) return 0;
    switch (prop) {
    case LMB_HOTKEYS_ENABLED: return box->core.hotkeys.enabled ? 1 : 0;
    case LMB_HOTKEYS_WINDOW_WIDE: return box->core.hotkeys.windowWide ? 1 : 0;
    default: return 0;
    }
}
int lmb_hotkeys_set_int(lmb_box* box, int prop, int v) {
    if (!box) return -1;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_HOTKEYS_ENABLED: box->core.hotkeys.enabled = v != 0; return 0;
        case LMB_HOTKEYS_WINDOW_WIDE: box->core.hotkeys.windowWide = v != 0; return 0;
        default: return -1;
        })
}
double lmb_hotkeys_get_double(const lmb_box* box, int prop) {
    if (!box) return 0.0;
    switch (prop) {
    case LMB_HOTKEYS_PAN_STEP: return box->core.hotkeys.panStep;
    case LMB_HOTKEYS_SEEK_STEP: return box->core.hotkeys.seekStep;
    case LMB_HOTKEYS_VOLUME_STEP: return box->core.hotkeys.volumeStep;
    default: return 0.0;
    }
}
int lmb_hotkeys_set_double(lmb_box* box, int prop, double v) {
    if (!box) return -1;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_HOTKEYS_PAN_STEP: box->core.hotkeys.panStep = v; return 0;
        case LMB_HOTKEYS_SEEK_STEP: box->core.hotkeys.seekStep = v; return 0;
        case LMB_HOTKEYS_VOLUME_STEP: box->core.hotkeys.volumeStep = v; return 0;
        default: return -1;
        })
}
int lmb_hotkeys_get(const lmb_box* box, int action, int* keys, int* modifiers, int capacity) {
    if (!box || !validAction(action)) return 0;
    const auto& combos = box->core.hotkeys.shortcut(static_cast<lmb::HotkeyAction>(action)).combos();
    for (int i = 0; i < capacity && i < static_cast<int>(combos.size()); ++i) {
        if (keys) keys[i] = static_cast<int>(combos[static_cast<std::size_t>(i)].key);
        if (modifiers) modifiers[i] = static_cast<int>(combos[static_cast<std::size_t>(i)].modifiers);
    }
    return static_cast<int>(combos.size());
}
int lmb_hotkeys_set(lmb_box* box, int action, const int* keys, const int* modifiers, int count) {
    if (!box || !validAction(action) || count < 0 || (count > 0 && !keys)) return -1;
    LMB_GUARD(-1,
        std::vector<lmb::KeyCombo> combos;
        for (int i = 0; i < count; ++i)
            combos.emplace_back(static_cast<lmb::Key>(keys[i]), static_cast<lmb::Modifiers>((modifiers ? modifiers[i] : 0) & 0x0F));
        box->core.hotkeys.setShortcut(static_cast<lmb::HotkeyAction>(action), lmb::Shortcut(std::move(combos)));
        return 0;)
}
int lmb_hotkeys_action_for(const lmb_box* box, int key, int modifiers) {
    if (!box) return -1;
    const lmb::HotkeyAction a = box->core.hotkeys.actionFor({static_cast<lmb::Key>(key), static_cast<lmb::Modifiers>(modifiers & 0x0F)});
    return a == lmb::HotkeyAction::Count ? -1 : static_cast<int>(a);
}
void lmb_hotkeys_reset(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.hotkeys.resetToDefaults();)
}
void lmb_hotkeys_clear(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.hotkeys.clear();)
}
int lmb_hotkeys_trigger(lmb_box* box, int action) {
    if (!box || !validAction(action)) return 0;
    LMB_GUARD(0, return box->core.hotkeys.trigger(static_cast<lmb::HotkeyAction>(action)) ? 1 : 0;)
}
int lmb_hotkeys_conflict_count(const lmb_box* box) {
    if (!box) return 0;
    LMB_GUARD(0, return static_cast<int>(box->core.hotkeys.conflicts().size());)
}
int lmb_hotkeys_get_conflict(const lmb_box* box, int index, int* key, int* modifiers, int* actions, int capacity) {
    if (!box || index < 0) return 0;
    LMB_GUARD(0,
        const auto c = box->core.hotkeys.conflicts();
        if (static_cast<std::size_t>(index) >= c.size()) return 0;
        const auto& [combo, list] = c[static_cast<std::size_t>(index)];
        if (key) *key = static_cast<int>(combo.key);
        if (modifiers) *modifiers = static_cast<int>(combo.modifiers);
        for (int i = 0; actions && i < capacity && i < static_cast<int>(list.size()); ++i)
            actions[i] = static_cast<int>(list[static_cast<std::size_t>(i)]);
        return static_cast<int>(list.size());)
}

// ---- dock areas ------------------------------------------------------------------

extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
lmb::Dock* dockOf(lmb_box* box, int side) {
    return box && side >= LMB_DOCK_LEFT && side <= LMB_DOCK_BOTTOM ? &box->core.docks[static_cast<lmb::DockSide>(side)] : nullptr;
}
const lmb::Dock* constDockOf(const lmb_box* box, int side) { return dockOf(const_cast<lmb_box*>(box), side); }
} } // namespace, extern "C++"

int lmb_dock_get_int(const lmb_box* box, int side, int prop) {
    const lmb::Dock* d = constDockOf(box, side);
    if (!d) return 0;
    switch (prop) {
    case LMB_DOCK_ENABLED: return d->enabled ? 1 : 0;
    case LMB_DOCK_MODE: return static_cast<int>(d->mode.get());
    case LMB_DOCK_ROLE: return static_cast<int>(d->role.get());
    case LMB_DOCK_SHOWN: return d->isShown() ? 1 : 0;
    default: return 0;
    }
}
int lmb_dock_set_int(lmb_box* box, int side, int prop, int v) {
    lmb::Dock* d = dockOf(box, side);
    if (!d) return -1;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_DOCK_ENABLED: d->enabled = v != 0; return 0;
        case LMB_DOCK_MODE:
            if (v < LMB_DOCK_AUTO_REVEAL || v > LMB_DOCK_HIDDEN) return -1;
            d->mode = static_cast<lmb::DockMode>(v);
            return 0;
        case LMB_DOCK_ROLE:
            if (v < LMB_DOCK_ROLE_TOOLS || v > LMB_DOCK_ROLE_CONTROL_PANEL) return -1;
            d->role = static_cast<lmb::DockRole>(v);
            return 0;
        default: return -1;
        })
}
double lmb_dock_get_double(const lmb_box* box, int side, int prop) {
    const lmb::Dock* d = constDockOf(box, side);
    if (!d) return 0.0;
    switch (prop) {
    case LMB_DOCK_SIZE: return d->size;
    case LMB_DOCK_REVEAL_ZONE: return d->revealZone;
    case LMB_DOCK_HIDE_DELAY: return d->hideDelay;
    case LMB_DOCK_SLIDE_TIME: return d->slideTime;
    case LMB_DOCK_PROGRESS: return d->progress();
    default: return 0.0;
    }
}
int lmb_dock_set_double(lmb_box* box, int side, int prop, double v) {
    lmb::Dock* d = dockOf(box, side);
    if (!d) return -1;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_DOCK_SIZE: d->size = v; return 0;
        case LMB_DOCK_REVEAL_ZONE: d->revealZone = v; return 0;
        case LMB_DOCK_HIDE_DELAY: d->hideDelay = v; return 0;
        case LMB_DOCK_SLIDE_TIME: d->slideTime = v; return 0;
        default: return -1;
        })
}
int lmb_dock_geometry(const lmb_box* box, int side, double* x, double* y, double* w, double* h) {
    const lmb::Dock* d = constDockOf(box, side);
    const lmb::RectF g = d ? d->geometry() : lmb::RectF{};
    if (x) *x = g.x;
    if (y) *y = g.y;
    if (w) *w = g.width;
    if (h) *h = g.height;
    return g.isEmpty() ? 0 : 1;
}
void lmb_dock_show(lmb_box* box, int side) {
    if (lmb::Dock* d = dockOf(box, side)) LMB_GUARD_VOID(d->show();)
}
void lmb_dock_hide(lmb_box* box, int side) {
    if (lmb::Dock* d = dockOf(box, side)) LMB_GUARD_VOID(d->hide();)
}
void lmb_dock_toggle(lmb_box* box, int side) {
    if (lmb::Dock* d = dockOf(box, side)) LMB_GUARD_VOID(d->toggle();)
}
void lmb_document_get_size(const lmb_box* box, int* width, int* height) {
    const lmb::Size s = box ? box->core.document.size() : lmb::Size{};
    if (width) *width = s.width;
    if (height) *height = s.height;
}
void lmb_document_set_width(lmb_box* box, int width) {
    if (box) LMB_GUARD_VOID(box->core.document.width = width;)
}
void lmb_document_set_height(lmb_box* box, int height) {
    if (box) LMB_GUARD_VOID(box->core.document.height = height;)
}
void lmb_document_reset(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.document.reset();)
}
int lmb_document_is_automatic(const lmb_box* box) { return box && box->core.document.isAutomatic() ? 1 : 0; }
void lmb_document_turn(lmb_box* box, int quarter_turns) {
    if (box) LMB_GUARD_VOID(box->core.document.turn(quarter_turns);)
}
int lmb_document_get_channels(const lmb_box* box) { return box ? box->core.document.channels.get() : 4; }
void lmb_document_set_channels(lmb_box* box, int channels) {
    if (box) LMB_GUARD_VOID(box->core.document.channels = channels;)
}
int lmb_document_get_name(const lmb_box* box, char* buf, int size) {
    if (!box) return copyString("", buf, size);
    return copyString(box->core.document.name.get(), buf, size);
}
void lmb_document_set_name(lmb_box* box, const char* name) {
    if (box) LMB_GUARD_VOID(box->core.document.name = std::string(name ? name : "");)
}

// ---- color management ----
extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
lmb::ColorProfile profileFrom(const uint8_t* icc, size_t size, bool& ok) {
    ok = true;
    if (!icc || size == 0)
        return {};
    lmb::ColorProfile p = lmb::ColorProfile::fromIcc(icc, size);
    ok = !p.isNull();
    return p;
}
int copyBytes(const std::vector<std::uint8_t>& v, uint8_t* buf, int size) {
    if (buf && !v.empty() && size >= static_cast<int>(v.size()))
        std::memcpy(buf, v.data(), v.size());
    return static_cast<int>(v.size());
}
} } // namespace, extern "C++"

int lmb_color_profile_builtin(const char* name, uint8_t* buf, int size) {
    LMB_GUARD(0, return name ? copyBytes(lmb::ColorProfile::builtin(name).iccData(), buf, size) : 0;)
}
int lmb_color_profile_info(const uint8_t* icc, size_t size, int* model, int* canBeOutput, char* error, int errorSize) {
    LMB_GUARD(0,
        std::string err;
        const lmb::ColorProfile p = lmb::ColorProfile::fromIcc(icc, icc ? size : 0, &err);
        if (model) *model = static_cast<int>(p.colorModel());
        if (canBeOutput) *canBeOutput = p.canBeOutput() ? 1 : 0;
        copyString(err, error, errorSize);
        return p.isNull() ? 0 : 1;)
}
int lmb_color_profile_description(const uint8_t* icc, size_t size, char* buf, int bufSize) {
    LMB_GUARD(-1,
        const lmb::ColorProfile p = lmb::ColorProfile::fromIcc(icc, icc ? size : 0);
        return p.isNull() ? -1 : copyString(p.description(), buf, bufSize);)
}
int lmb_document_set_color_profile(lmb_box* box, const uint8_t* icc, size_t size) {
    LMB_GUARD(0,
        bool ok = false;
        const lmb::ColorProfile p = profileFrom(icc, size, ok);
        return box && ok && box->core.document.setColorProfile(p) ? 1 : 0;)
}
int lmb_document_get_color_profile(const lmb_box* box, uint8_t* buf, int size) {
    LMB_GUARD(0, return box ? copyBytes(box->core.document.colorProfile().iccData(), buf, size) : 0;)
}
int lmb_box_set_display_profile(lmb_box* box, const uint8_t* icc, size_t size) {
    LMB_GUARD(0,
        bool ok = false;
        const lmb::ColorProfile p = profileFrom(icc, size, ok);
        return box && ok && box->core.setDisplayProfile(p) ? 1 : 0;)
}
int lmb_box_get_display_profile(const lmb_box* box, uint8_t* buf, int size) {
    LMB_GUARD(0, return box ? copyBytes(box->core.displayProfile().iccData(), buf, size) : 0;)
}
int lmb_layer_set_color_profile(lmb_layer* layer, const uint8_t* icc, size_t size) {
    LMB_GUARD(0,
        bool ok = false;
        lmb::ColorProfile p = profileFrom(icc, size, ok);
        if (!layer || !ok)
            return 0;
        L(layer)->setColorProfile(std::move(p));
        return 1;)
}
int lmb_layer_get_color_profile(const lmb_layer* layer, uint8_t* buf, int size) {
    LMB_GUARD(0, return layer ? copyBytes(L(layer)->colorProfile().iccData(), buf, size) : 0;)
}
int lmb_layer_get_color_managed(const lmb_layer* layer) { return layer && L(layer)->colorManaged.get() ? 1 : 0; }
void lmb_layer_set_color_managed(lmb_layer* layer, int managed) {
    if (layer) LMB_GUARD_VOID(L(layer)->colorManaged = managed != 0;)
}
int lmb_convert_colors(uint8_t* bgra, int w, int h, int stride, const uint8_t* srcIcc, size_t srcSize, const uint8_t* dstIcc,
                       size_t dstSize) {
    LMB_GUARD(0,
        if (!validTarget(bgra, w, h, stride))
            return 0;
        bool ok1 = false, ok2 = false;
        const lmb::ColorProfile s = profileFrom(srcIcc, srcSize, ok1), d = profileFrom(dstIcc, dstSize, ok2);
        if (!ok1 || !ok2 || !(d.isNull() || d.canBeOutput()))
            return 0;
        if (const auto xf = lmb::detail::ColorTransform::create(s, d))
            for (int y = 0; y < h; ++y)
                xf->applyRow(bgra + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), w);
        return 1;)
}

extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
// IControlPanel over C callbacks
struct CallbackPanel final : lmb::IControlPanel {
    lmb_panel_callbacks cb;
    explicit CallbackPanel(const lmb_panel_callbacks& c) : cb(c) {}
    bool available() const override { return cb.available && cb.available(cb.user) != 0; }
    bool shown() const override { return cb.shown && cb.shown(cb.user) != 0; }
    lmb::RectF area() const override {
        lmb::RectF r;
        if (cb.area)
            cb.area(cb.user, &r.x, &r.y, &r.width, &r.height);
        return r;
    }
    void render(const lmb::RenderTarget& t) override {
        if (cb.render)
            cb.render(cb.user, t.data, t.width, t.height, t.stride);
    }
    static int mods(lmb::Modifiers m) { return static_cast<int>(m); }
    bool mousePress(const lmb::MouseEvent& e) override {
        return cb.mouse_press && cb.mouse_press(cb.user, e.position.x, e.position.y, static_cast<int>(e.button), mods(e.modifiers)) != 0;
    }
    bool mouseMove(const lmb::MouseEvent& e, bool panning) override {
        return cb.mouse_move && cb.mouse_move(cb.user, e.position.x, e.position.y, mods(e.modifiers), panning ? 1 : 0) != 0;
    }
    bool mouseRelease(const lmb::MouseEvent& e) override {
        return cb.mouse_release && cb.mouse_release(cb.user, e.position.x, e.position.y, static_cast<int>(e.button), mods(e.modifiers)) != 0;
    }
    bool wheel(const lmb::WheelEvent& e) override {
        return cb.wheel && cb.wheel(cb.user, e.position.x, e.position.y, e.delta, mods(e.modifiers)) != 0;
    }
    void mouseLeave() override {
        if (cb.mouse_leave) cb.mouse_leave(cb.user);
    }
    bool key(const lmb::KeyEvent& e, bool apply) override {
        return cb.key && cb.key(cb.user, static_cast<int>(e.key), mods(e.modifiers), apply ? 1 : 0) != 0;
    }
    bool hasFocus() const override { return cb.has_focus && cb.has_focus(cb.user) != 0; }
    void focusIn(lmb::FocusReason r) override {
        if (cb.focus_in) cb.focus_in(cb.user, static_cast<int>(r));
    }
    void focusOut() override {
        if (cb.focus_out) cb.focus_out(cb.user);
    }
    void update(double now) override {
        if (cb.update) cb.update(cb.user, now);
    }
    bool animating() const override { return cb.animating && cb.animating(cb.user) != 0; }
    void timeChanged() override {
        if (cb.time_changed) cb.time_changed(cb.user);
    }
    void settingsChanged() override {
        if (cb.settings_changed) cb.settings_changed(cb.user);
    }
    void detach() override {
        if (cb.detach) cb.detach(cb.user);
    }
};

lmb::VectorPath pathFrom(const double* p, int count) {
    lmb::VectorPath v;
    for (int i = 0; p && i < count;) {
        const int cmd = static_cast<int>(p[i]);
        const int need = cmd == 0 || cmd == 1 ? 2 : cmd == 2 ? 4 : cmd == 3 ? 6 : 0;
        if (cmd < 0 || cmd > 4 || i + 1 + need > count)
            break;
        const double* a = p + i + 1;
        switch (cmd) {
        case 0: v.moveTo(a[0], a[1]); break;
        case 1: v.lineTo(a[0], a[1]); break;
        case 2: v.quadTo(a[0], a[1], a[2], a[3]); break;
        case 3: v.cubicTo(a[0], a[1], a[2], a[3], a[4], a[5]); break;
        default: v.close(); break;
        }
        i += 1 + need;
    }
    return v;
}
lmb::Color argb(unsigned int c) {
    return lmb::Color::fromRgba(static_cast<std::uint8_t>(c >> 16), static_cast<std::uint8_t>(c >> 8), static_cast<std::uint8_t>(c),
                                static_cast<std::uint8_t>(c >> 24));
}
} } // namespace, extern "C++"

struct lmb_painter {
    lmb::Painter painter;
};

extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
lmb::Overlay* OV(lmb_overlay* o) { return reinterpret_cast<lmb::Overlay*>(o); }
const lmb::Overlay* OVc(const lmb_overlay* o) { return reinterpret_cast<const lmb::Overlay*>(o); }
} } // namespace, extern "C++"

lmb_overlay* lmb_overlays_add(lmb_box* box) {
    if (!box) return nullptr;
    LMB_GUARD(nullptr, return reinterpret_cast<lmb_overlay*>(&box->core.overlays.add());)
}
int lmb_overlays_remove(lmb_box* box, lmb_overlay* o) {
    if (!box || !o) return 0;
    LMB_GUARD(0, return box->core.overlays.remove(*OV(o)) ? 1 : 0;)
}
void lmb_overlays_clear(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.overlays.clear();)
}
int lmb_overlays_count(const lmb_box* box) { return box ? static_cast<int>(box->core.overlays.count()) : 0; }
int lmb_overlay_get_int(const lmb_overlay* o, int prop) {
    if (!o) return 0;
    const lmb::Overlay& v = *OVc(o);
    switch (prop) {
    case LMB_OVERLAY_VISIBLE: return v.visible ? 1 : 0;
    case LMB_OVERLAY_Z: return v.z;
    case LMB_OVERLAY_SPACE: return static_cast<int>(v.space.get());
    case LMB_OVERLAY_ANTIALIASED: return v.antialiased ? 1 : 0;
    case LMB_OVERLAY_TEXT_ALIGN: return static_cast<int>(v.textAlign.get());
    case LMB_OVERLAY_KEEP_IN_VIEW: return v.keepInView ? 1 : 0;
    default: return 0;
    }
}
void lmb_overlay_set_int(lmb_overlay* o, int prop, int x) {
    if (!o) return;
    LMB_GUARD_VOID(
        lmb::Overlay& v = *OV(o);
        switch (prop) {
        case LMB_OVERLAY_VISIBLE: v.visible = x != 0; break;
        case LMB_OVERLAY_Z: v.z = x; break;
        case LMB_OVERLAY_SPACE: v.space = x == 1 ? lmb::OverlaySpace::Widget : lmb::OverlaySpace::Image; break;
        case LMB_OVERLAY_ANTIALIASED: v.antialiased = x != 0; break;
        case LMB_OVERLAY_TEXT_ALIGN: v.textAlign = static_cast<lmb::OverlayAlign>(std::clamp(x, 0, 2)); break;
        case LMB_OVERLAY_KEEP_IN_VIEW: v.keepInView = x != 0; break;
        default: break;
        })
}
double lmb_overlay_get_double(const lmb_overlay* o, int prop) {
    if (!o) return 0.0;
    const lmb::Overlay& v = *OVc(o);
    switch (prop) {
    case LMB_OVERLAY_OPACITY: return v.opacity;
    case LMB_OVERLAY_STROKE_WIDTH: return v.strokeWidth;
    case LMB_OVERLAY_DASH_LENGTH: return v.dashLength;
    case LMB_OVERLAY_DASH_OFFSET: return v.dashOffset;
    case LMB_OVERLAY_DASH_SPEED: return v.dashSpeed;
    case LMB_OVERLAY_TEXT_OFFSET_X: return v.textOffsetX;
    case LMB_OVERLAY_TEXT_OFFSET_Y: return v.textOffsetY;
    case LMB_OVERLAY_TEXT_PADDING: return v.textPadding;
    case LMB_OVERLAY_BLINK_INTERVAL: return v.blinkInterval;
    default: return 0.0;
    }
}
void lmb_overlay_set_double(lmb_overlay* o, int prop, double x) {
    if (!o) return;
    LMB_GUARD_VOID(
        lmb::Overlay& v = *OV(o);
        switch (prop) {
        case LMB_OVERLAY_OPACITY: v.opacity = x; break;
        case LMB_OVERLAY_STROKE_WIDTH: v.strokeWidth = x; break;
        case LMB_OVERLAY_DASH_LENGTH: v.dashLength = x; break;
        case LMB_OVERLAY_DASH_OFFSET: v.dashOffset = x; break;
        case LMB_OVERLAY_DASH_SPEED: v.dashSpeed = x; break;
        case LMB_OVERLAY_TEXT_OFFSET_X: v.textOffsetX = x; break;
        case LMB_OVERLAY_TEXT_OFFSET_Y: v.textOffsetY = x; break;
        case LMB_OVERLAY_TEXT_PADDING: v.textPadding = x; break;
        case LMB_OVERLAY_BLINK_INTERVAL: v.blinkInterval = x; break;
        default: break;
        })
}
uint32_t lmb_overlay_get_color(const lmb_overlay* o, int prop) {
    if (!o) return 0;
    const lmb::Overlay& v = *OVc(o);
    switch (prop) {
    case LMB_OVERLAY_STROKE_COLOR: return toArgb(v.strokeColor);
    case LMB_OVERLAY_FILL_COLOR: return toArgb(v.fillColor);
    case LMB_OVERLAY_GAP_COLOR: return toArgb(v.gapColor);
    default: return 0;
    }
}
void lmb_overlay_set_color(lmb_overlay* o, int prop, uint32_t c) {
    if (!o) return;
    LMB_GUARD_VOID(
        lmb::Overlay& v = *OV(o);
        switch (prop) {
        case LMB_OVERLAY_STROKE_COLOR: v.strokeColor = argb(c); break;
        case LMB_OVERLAY_FILL_COLOR: v.fillColor = argb(c); break;
        case LMB_OVERLAY_GAP_COLOR: v.gapColor = argb(c); break;
        default: break;
        })
}
void lmb_overlay_set_path(lmb_overlay* o, const double* path, int count) {
    if (o) LMB_GUARD_VOID(OV(o)->setPath(pathFrom(path, count));)
}
void lmb_overlay_set_text(lmb_overlay* o, const char* utf8, double x, double y, double size) {
    if (o) LMB_GUARD_VOID(OV(o)->setText(utf8 ? utf8 : "", {x, y}, size);)
}
void lmb_overlay_set_image(lmb_overlay* o, const uint8_t* bgra, int w, int h, int stride, double x, double y, double tw, double th) {
    if (!o) return;
    LMB_GUARD_VOID(
        if (!bgra || w <= 0 || h <= 0 || stride < w * 4) {
            OV(o)->setImage(lmb::Image(), {});
            return;
        }
        lmb::Image img(w, h);
        for (int r = 0; r < h; ++r)
            std::memcpy(img.scanLine(r), bgra + static_cast<std::size_t>(r) * static_cast<std::size_t>(stride), static_cast<std::size_t>(w) * 4u);
        OV(o)->setImage(img, {x, y, tw, th});)
}
void lmb_overlay_clear(lmb_overlay* o) {
    if (o) LMB_GUARD_VOID(OV(o)->clear();)
}
void lmb_overlay_restart_blink(lmb_overlay* o) {
    if (o) LMB_GUARD_VOID(OV(o)->restartBlink();)
}
void lmb_box_set_draw_overlay_callback(lmb_box* box, lmb_draw_overlay_callback cb, void* user) {
    if (!box) return;
    LMB_GUARD_VOID(
        box->drawOverlay = lmb::ScopedConnection();
        if (cb)
            box->drawOverlay = lmb::ScopedConnection(box->core.onDrawOverlay.connect([box, cb, user](lmb::Painter& p) {
                // (a borrowed painter: lmb_painter is just its wrapper; not destroyed here)
                const lmb::Size v = box->core.viewportSize();
                cb(user, reinterpret_cast<lmb_painter*>(&p), v.width, v.height);
            }));
        box->core.requestUpdate();)
}

void lmb_control_panel_set_custom(lmb_box* box, const lmb_panel_callbacks* cb) {
    if (!box) return;
    LMB_GUARD_VOID(
        if (cb && (!cb->available || !cb->shown || !cb->area || !cb->render)) return; // (required)
        box->core.controlPanel.setImplementation(cb ? std::make_shared<CallbackPanel>(*cb) : nullptr);)
}
int lmb_control_panel_is_custom(const lmb_box* box) { return box && box->core.controlPanel.implementation() ? 1 : 0; }
void lmb_box_request_update(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.requestUpdate();)
}
void lmb_box_request_tick(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.requestTick();)
}

lmb_painter* lmb_painter_create(unsigned char* data, int width, int height, int stride, double alpha, double ox, double oy) {
    if (!data || width <= 0 || height <= 0 || stride < width * 4) return nullptr;
    LMB_GUARD(nullptr, return new lmb_painter{lmb::Painter(lmb::RenderTarget{data, width, height, stride}, alpha, ox, oy)};)
}
void lmb_painter_destroy(lmb_painter* p) { delete p; }
void lmb_painter_fill_path(lmb_painter* p, const double* path, int count, unsigned int c) {
    if (p) LMB_GUARD_VOID(p->painter.fill(pathFrom(path, count), argb(c));)
}
void lmb_painter_fill_gradient_path(lmb_painter* p, const double* path, int count, unsigned int top, unsigned int bottom, double y0,
                                    double y1) {
    if (p) LMB_GUARD_VOID(p->painter.fillGradient(pathFrom(path, count), argb(top), argb(bottom), y0, y1);)
}
void lmb_painter_stroke_path(lmb_painter* p, const double* path, int count, double width, unsigned int c, int round) {
    if (p) LMB_GUARD_VOID(p->painter.stroke(pathFrom(path, count), width, argb(c), round != 0);)
}
void lmb_painter_fill_rounded_rect(lmb_painter* p, double x, double y, double w, double h, double r, unsigned int c) {
    if (p) LMB_GUARD_VOID(p->painter.fill(lmb::VectorPath().addRoundedRect({x, y, w, h}, r), argb(c));)
}
double lmb_painter_text(lmb_painter* p, const char* utf8, double x, double baseline, double size, unsigned int c) {
    if (!p || !utf8) return 0.0;
    LMB_GUARD(0.0, return p->painter.text(utf8, x, baseline, size, argb(c));)
}
double lmb_painter_text_width(const char* utf8, double size) {
    if (!utf8) return 0.0;
    LMB_GUARD(0.0, return lmb::Painter::textWidth(utf8, size);)
}
void lmb_painter_stroke_text(lmb_painter* p, const char* utf8, double x, double baseline, double size, double width, unsigned int c) {
    if (p && utf8) LMB_GUARD_VOID(p->painter.strokeText(utf8, x, baseline, size, width, argb(c));)
}

void lmb_editing_set_text_cursor(lmb_box* box, double x, double y, double w, double h) {
    if (box) LMB_GUARD_VOID(box->core.editing.setTextCursor({x, y, w, h});)
}
extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
int rectOut(const lmb::RectF& r, double* x, double* y, double* w, double* h) {
    if (x) *x = r.x;
    if (y) *y = r.y;
    if (w) *w = r.width;
    if (h) *h = r.height;
    return r.width > 0 || r.height > 0 ? 1 : 0;
}
} } // namespace, extern "C++"
int lmb_editing_get_text_cursor(const lmb_box* box, double* x, double* y, double* w, double* h) {
    return box ? rectOut(box->core.editing.textCursor(), x, y, w, h) : rectOut({}, x, y, w, h);
}
int lmb_editing_get_text_cursor_in_widget(const lmb_box* box, double* x, double* y, double* w, double* h) {
    return box ? rectOut(box->core.editing.textCursorInWidget(), x, y, w, h) : rectOut({}, x, y, w, h);
}
int lmb_editing_get_int(const lmb_box* box, int prop) {
    if (!box) return 0;
    const lmb::Editing& e = box->core.editing;
    switch (prop) {
    case LMB_EDITING_ENABLED: return e.enabled ? 1 : 0;
    case LMB_EDITING_BUTTON: return static_cast<int>(e.button.get());
    case LMB_EDITING_PRESSED: return e.isPressed() ? 1 : 0;
    case LMB_EDITING_PIXEL_GRID: return e.pixelGrid ? 1 : 0;
    case LMB_EDITING_BRUSH_CURSOR: return e.brushCursor ? 1 : 0;
    case LMB_EDITING_HIDE_POINTER: return e.hidePointer ? 1 : 0;
    case LMB_EDITING_TEXT_INPUT: return e.textInput ? 1 : 0;
    default: return 0;
    }
}
double lmb_editing_get_double(const lmb_box* box, int prop) {
    if (!box) return 0.0;
    const lmb::Editing& e = box->core.editing;
    switch (prop) {
    case LMB_EDITING_PIXEL_GRID_MIN_ZOOM: return e.pixelGridMinZoom;
    case LMB_EDITING_BRUSH_RADIUS: return e.brushRadius;
    case LMB_EDITING_BRUSH_EXACT_MIN_ZOOM: return e.brushExactMinZoom;
    default: return 0.0;
    }
}
int lmb_editing_set_double(lmb_box* box, int prop, double v) {
    if (!box) return -1;
    LMB_GUARD(-1,
        lmb::Editing& e = box->core.editing;
        switch (prop) {
        case LMB_EDITING_PIXEL_GRID_MIN_ZOOM: e.pixelGridMinZoom = v; return 0;
        case LMB_EDITING_BRUSH_RADIUS: e.brushRadius = v; return 0;
        case LMB_EDITING_BRUSH_EXACT_MIN_ZOOM: e.brushExactMinZoom = v; return 0;
        default: return -1;
        })
}
uint32_t lmb_editing_get_grid_color(const lmb_box* box) {
    if (!box) return 0;
    const lmb::Color c = box->core.editing.pixelGridColor.get();
    return static_cast<uint32_t>(c.a) << 24 | static_cast<uint32_t>(c.r) << 16 | static_cast<uint32_t>(c.g) << 8 | c.b;
}
void lmb_editing_set_grid_color(lmb_box* box, uint32_t argb) {
    if (box) LMB_GUARD_VOID(box->core.editing.pixelGridColor = lmb::Color::fromRgba(static_cast<uint8_t>(argb >> 16), static_cast<uint8_t>(argb >> 8),
                                                                                 static_cast<uint8_t>(argb), static_cast<uint8_t>(argb >> 24));)
}
void lmb_editing_set_brush_stamp(lmb_box* box, const uint8_t* cov, int w, int h, int stride) {
    if (!box) return;
    LMB_GUARD_VOID(
        if (!cov || w <= 0 || h <= 0 || stride < w) {
            box->core.editing.setBrushStamp(lmb::Image());
            return;
        }
        lmb::Image stamp(w, h);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint8_t v = cov[static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x)] ? 255 : 0;
                stamp.setPixelColor(x, y, lmb::Color::fromRgb(v, v, v));
            }
        box->core.editing.setBrushStamp(stamp);)
}
int lmb_editing_set_int(lmb_box* box, int prop, int v) {
    if (!box) return -1;
    LMB_GUARD(-1,
        lmb::Editing& e = box->core.editing;
        switch (prop) {
        case LMB_EDITING_ENABLED: e.enabled = v != 0; return 0;
        case LMB_EDITING_PIXEL_GRID: e.pixelGrid = v != 0; return 0;
        case LMB_EDITING_BRUSH_CURSOR: e.brushCursor = v != 0; return 0;
        case LMB_EDITING_HIDE_POINTER: e.hidePointer = v != 0; return 0;
        case LMB_EDITING_TEXT_INPUT: e.textInput = v != 0; return 0;
        case LMB_EDITING_BUTTON:
            if (v < LMB_BUTTON_NONE || v > LMB_BUTTON_X2) return -1;
            e.button = static_cast<lmb::MouseButton>(v);
            return 0;
        default: return -1;
        })
}
extern "C++" { namespace { // C++ linkage for the helpers (MSVC applies the enclosing C linkage)
int lockedBuffer(lmb::Image* img, uint8_t** data, int* w, int* h, int* stride) {
    if (!img) return -1;
    if (data) *data = img->data();
    if (w) *w = img->width();
    if (h) *h = img->height();
    if (stride) *stride = img->stride();
    return 0;
}
} } // namespace, extern "C++"
int lmb_layer_lock_pixels(lmb_layer* layer, uint8_t** data, int* w, int* h, int* stride) {
    if (!layer) return -1;
    LMB_GUARD(-1, return lockedBuffer(L(layer)->lockPixels(), data, w, h, stride);)
}
void lmb_layer_unlock_pixels(lmb_layer* layer, int x, int y, int w, int h) {
    if (layer) LMB_GUARD_VOID(L(layer)->unlockPixels({x, y, w, h});)
}
int lmb_layer_lock_mask_pixels(lmb_layer* layer, uint8_t** data, int* w, int* h, int* stride) {
    if (!layer) return -1;
    LMB_GUARD(-1, return lockedBuffer(L(layer)->lockMaskPixels(), data, w, h, stride);)
}
void lmb_layer_unlock_mask_pixels(lmb_layer* layer, int x, int y, int w, int h) {
    if (layer) LMB_GUARD_VOID(L(layer)->unlockMaskPixels({x, y, w, h});)
}
int lmb_layer_get_edit_locked(const lmb_layer* layer) { return layer && L(layer)->editLocked.get() ? 1 : 0; }
void lmb_layer_set_edit_locked(lmb_layer* layer, int locked) {
    if (layer) LMB_GUARD_VOID(L(layer)->editLocked = locked != 0;)
}
int lmb_layer_pixels_modified(const lmb_layer* layer) { return layer && L(layer)->pixelsModified() ? 1 : 0; }
int lmb_layer_copy_region(const lmb_layer* layer, int mask, int x, int y, int* w, int* h, uint8_t* out, int stride) {
    if (!layer || !w || !h) return -1;
    LMB_GUARD(-1,
        const lmb::Rect r{x, y, *w, *h};
        const lmb::Image part = mask ? L(layer)->copyMaskRegion(r) : L(layer)->copyRegion(r);
        *w = part.width();
        *h = part.height();
        if (part.isNull()) return -1;
        if (out) {
            if (stride < part.width() * 4) return -1;
            for (int row = 0; row < part.height(); ++row)
                std::memcpy(out + static_cast<std::size_t>(row) * static_cast<std::size_t>(stride), part.scanLine(row),
                            static_cast<std::size_t>(part.width()) * 4u);
        }
        return 0;)
}
int lmb_layer_paste_region(lmb_layer* layer, int mask, const uint8_t* data, int w, int h, int stride, int x, int y) {
    if (!layer || !data || w <= 0 || h <= 0 || stride < w * 4) return -1;
    LMB_GUARD(-1,
        lmb::Image part(w, h);
        for (int row = 0; row < h; ++row)
            std::memcpy(part.scanLine(row), data + static_cast<std::size_t>(row) * static_cast<std::size_t>(stride), static_cast<std::size_t>(w) * 4u);
        const bool ok = mask ? L(layer)->pasteMaskRegion(part, x, y) : L(layer)->pasteRegion(part, x, y);
        return ok ? 0 : -1;)
}

int lmb_document_revision(const lmb_box* box) { return box ? box->core.document.revision() : 0; }
int lmb_document_save(lmb_box* box, const char* path, int layer_images, int preview, int png_compression, char* error,
                      int error_size) {
    if (!box || !path) {
        copyString("invalid argument", error, error_size);
        return -1;
    }
    LMB_GUARD(-1,
        lmb::LmbSaveOptions o;
        o.layerImages = layer_images != 0;
        o.preview = preview != 0;
        o.pngCompression = std::clamp(png_compression, 0, 9);
        std::string err;
        if (box->core.document.save(path, o, &err)) return 0;
        copyString(err, error, error_size);
        return -1;)
}
int lmb_document_load(lmb_box* box, const char* path, char* error, int error_size, char* warnings, int warnings_size) {
    copyString("", warnings, warnings_size);
    if (!box || !path) {
        copyString("invalid argument", error, error_size);
        return -1;
    }
    LMB_GUARD(-1,
        std::string err;
        std::vector<std::string> w;
        const bool ok = box->core.document.load(path, &err, &w);
        std::string joined;
        for (const std::string& line : w)
            joined += (joined.empty() ? "" : "\n") + line;
        copyString(joined, warnings, warnings_size);
        if (ok) return 0;
        copyString(err, error, error_size);
        return -1;)
}

int lmb_document_load_description(lmb_box* box, const char* json, const char* base_dir, char* error, int error_size,
                                  char* warnings, int warnings_size) {
    copyString("", warnings, warnings_size);
    if (!box || !json) {
        copyString("invalid argument", error, error_size);
        return -1;
    }
    LMB_GUARD(-1,
        std::string err;
        std::vector<std::string> w;
        const bool ok = box->core.document.loadDescription(json, base_dir ? base_dir : "", &err, &w);
        std::string joined;
        for (const std::string& line : w)
            joined += (joined.empty() ? "" : "\n") + line;
        copyString(joined, warnings, warnings_size);
        if (ok) return 0;
        copyString(err, error, error_size);
        return -1;)
}
int lmb_document_description(lmb_box* box, const char* base_dir, char* buf, int buf_size) {
    if (!box) return copyString("", buf, buf_size);
    LMB_GUARD(copyString("", buf, buf_size), return copyString(box->core.document.description(base_dir ? base_dir : ""), buf, buf_size);)
}

int lmb_docks_get_all_hidden(const lmb_box* box) { return box && box->core.docks.allHidden.get() ? 1 : 0; }
void lmb_docks_set_all_hidden(lmb_box* box, int hidden) {
    if (box) LMB_GUARD_VOID(box->core.docks.allHidden = hidden != 0;)
}
void lmb_docks_toggle_all(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.docks.toggleAll();)
}
void lmb_docks_hide_all(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.docks.hideAll();)
}
void lmb_docks_free_area(const lmb_box* box, double* x, double* y, double* w, double* h) {
    const lmb::RectF a = box ? box->core.docks.freeArea() : lmb::RectF{};
    if (x) *x = a.x;
    if (y) *y = a.y;
    if (w) *w = a.width;
    if (h) *h = a.height;
}
void lmb_box_dock_hover(lmb_box* box, int side, int inside) {
    if (box && side >= LMB_DOCK_LEFT && side <= LMB_DOCK_BOTTOM)
        LMB_GUARD_VOID(box->core.processDockHover(static_cast<lmb::DockSide>(side), inside != 0);)
}
void lmb_box_dock_focus(lmb_box* box, int side, int inside) {
    if (box && side >= LMB_DOCK_LEFT && side <= LMB_DOCK_BOTTOM)
        LMB_GUARD_VOID(box->core.processDockFocus(static_cast<lmb::DockSide>(side), inside != 0);)
}

// ---- synchronized boxes ----------------------------------------------------------

int lmb_sync_get_int(const lmb_box* box, int prop) {
    if (!box) return 0;
    const lmb::Sync& s = box->core.sync;
    switch (prop) {
    case LMB_SYNC_ZOOM: return s.zoom ? 1 : 0;
    case LMB_SYNC_PAN: return s.pan ? 1 : 0;
    case LMB_SYNC_MARKERS: return s.markers ? 1 : 0;
    case LMB_SYNC_MODE: return static_cast<int>(s.mode.get());
    default: return 0;
    }
}
int lmb_sync_set_int(lmb_box* box, int prop, int v) {
    if (!box) return -1;
    lmb::Sync& s = box->core.sync;
    LMB_GUARD(-1,
        switch (prop) {
        case LMB_SYNC_ZOOM: s.zoom = v != 0; return 0;
        case LMB_SYNC_PAN: s.pan = v != 0; return 0;
        case LMB_SYNC_MARKERS: s.markers = v != 0; return 0;
        case LMB_SYNC_MODE:
            if (v < LMB_SYNC_RELATIVE || v > LMB_SYNC_ABSOLUTE) return -1;
            s.mode = static_cast<lmb::SyncMode>(v);
            return 0;
        default: return -1;
        })
}
void lmb_box_sync_with(lmb_box* box, lmb_box* other) {
    if (box && other) LMB_GUARD_VOID(box->core.syncWith(other->core);)
}
void lmb_box_unsync(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.unsync();)
}
int lmb_box_synced_count(const lmb_box* box) { return box ? static_cast<int>(box->core.syncedBoxes().size()) : 0; }
lmb_box* lmb_box_synced_box(const lmb_box* box, int index) {
    if (!box || index < 0) return nullptr;
    const std::vector<lmb::LoupeMediaBox*> others = box->core.syncedBoxes();
    if (static_cast<std::size_t>(index) >= others.size()) return nullptr;
    return boxOf(*others[static_cast<std::size_t>(index)]);
}

void lmb_box_tick(lmb_box* box) {
    if (box) LMB_GUARD_VOID(box->core.tick();)
}
int lmb_box_needs_tick(const lmb_box* box) { return box && box->core.needsTick() ? 1 : 0; }

} // extern "C"
