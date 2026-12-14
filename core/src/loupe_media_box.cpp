// LoupeMediaBox: the public API on top of BoxImpl, the mouse and keyboard handling, and
// render(). Rendering builds a per-pixel stack program from the visible layer tree
// (ProgramBuilder), runs it through the compositor (renderer.cpp), keeps a layer cache for
// the unchanged parts and recomposes only the dirty rectangle when pixels were edited
// (partial rendering); overlays, markers, minimap and the control panel are drawn on top.

#include "lmb/loupe_media_box.h"

#include <algorithm>
#include <functional>
#include <map>
#include <unordered_map>
#include <cstring>
#include <cmath>

#include "box_impl.h"
#include "box_members.h"
#include "layer_style_render.h"
#include "color/icc.h"
#include "adjust.h"
#include "media.h"
#include "media/ffmpeg_source.h"
#include "media/media_decoder.h"
#include "codecs/codecs.h"
#include "io/file_io.h"
#include "hover_preview.h"
#include "panel/panel_view.h"
#include "renderer.h"

namespace lmb {

namespace {
// Plain property bound to a BoxImpl field; every change requests a repaint.
template <typename T>
Property<T> repaintProperty(detail::BoxImpl& d, T detail::BoxImpl::*field) {
    return Property<T>([&d, field]() -> const T& { return d.*field; },
                       [&d, field](const T& v) {
                           if (d.*field == v)
                               return;
                           d.*field = v;
                           d.requestUpdate();
                       });
}
} // namespace

detail::BoxMembers::BoxMembers(detail::BoxImpl& d)
    : zoom(d),
      layers(d, nullptr),
      controlPanel(d),
      markers(d),
      sync(d),
      minimap(d),
      hotkeys(d),
      docks(d),
      document(d),
      editing(d),
      overlays(d),
      backgroundColor(repaintProperty(d, &detail::BoxImpl::backgroundColor)),
      transparencyBackground(repaintProperty(d, &detail::BoxImpl::transparencyBackground)),
      transparencyColor(repaintProperty(d, &detail::BoxImpl::transparencyColor)),
      checkerColor1(repaintProperty(d, &detail::BoxImpl::checkerColor1)),
      checkerColor2(repaintProperty(d, &detail::BoxImpl::checkerColor2)),
      checkerSize([&d]() -> const int& { return d.checkerSize; },
                  [&d](const int& v) {
                      const int c = std::max(1, v);
                      if (c != d.checkerSize) {
                          d.checkerSize = c;
                          d.requestUpdate();
                      }
                  }),
      showMessages(repaintProperty(d, &detail::BoxImpl::showMessages)),
      fullscreen([&d]() -> const bool& { return d.fullscreen; }, [&d](const bool& v) { d.setFullscreen(v); }),
      allowFullscreen([&d]() -> const bool& { return d.allowFullscreen; },
                      [&d](const bool& v) {
                          if (v == d.allowFullscreen)
                              return;
                          d.allowFullscreen = v;
                          d.panelSettingsChanged();
                      }),
      fullscreenScreen([&d]() -> const int& { return d.fullscreenScreen; },
                       [this, &d](const int& v) {
                           const int s = v < 0 ? -1 : v;
                           if (s == d.fullscreenScreen)
                               return;
                           d.fullscreenScreen = s;
                           onFullscreenScreenChange.notify(s);
                       }),
      hardwareDecoding([&d]() -> const HardwareDecoding& { return d.hardwareDecoding; },
                       [&d](const HardwareDecoding& v) { d.setHardwareDecoding(v); }),
      doubleClickAction([&d]() -> const DoubleClickAction& { return d.doubleClickAction; },
                        [&d](const DoubleClickAction& v) {
                            if (static_cast<int>(v) <= static_cast<int>(DoubleClickAction::Fullscreen))
                                d.doubleClickAction = v;
                        }),
      fullscreenHideCursor([&d]() -> const bool& { return d.fullscreenHideCursor; },
                           [&d](const bool& v) {
                               d.fullscreenHideCursor = v;
                               d.updateCursorHiding();
                           }),
      fullscreenMenuOnAlt([&d]() -> const bool& { return d.fullscreenMenuOnAlt; }, [&d](const bool& v) { d.fullscreenMenuOnAlt = v; }),
      partialRendering([&d]() -> const bool& { return d.partialRendering; },
                       [&d](const bool& v) {
                           if (d.partialRendering == v)
                               return;
                           d.partialRendering = v;
                           d.lastFrame.image = Image(); // (the kept frame goes: memory; the statistics stay)
                           d.lastFrame.key = 0;
                           d.lastFrame.versions.clear();
                           d.dirtyNotes.clear();
                       }) {}

LoupeMediaBox::LoupeMediaBox()
    : d_(std::make_unique<detail::BoxImpl>(*this)),
      m_(std::make_unique<detail::BoxMembers>(*d_)),
      zoom(m_->zoom),
      layers(m_->layers),
      controlPanel(m_->controlPanel),
      markers(m_->markers),
      sync(m_->sync),
      minimap(m_->minimap),
      hotkeys(m_->hotkeys),
      docks(m_->docks),
      document(m_->document),
      editing(m_->editing),
      overlays(m_->overlays),
      backgroundColor(m_->backgroundColor),
      transparencyBackground(m_->transparencyBackground),
      transparencyColor(m_->transparencyColor),
      checkerColor1(m_->checkerColor1),
      checkerColor2(m_->checkerColor2),
      checkerSize(m_->checkerSize),
      showMessages(m_->showMessages),
      fullscreen(m_->fullscreen),
      allowFullscreen(m_->allowFullscreen),
      fullscreenScreen(m_->fullscreenScreen),
      hardwareDecoding(m_->hardwareDecoding),
      doubleClickAction(m_->doubleClickAction),
      fullscreenHideCursor(m_->fullscreenHideCursor),
      fullscreenMenuOnAlt(m_->fullscreenMenuOnAlt),
      partialRendering(m_->partialRendering),
      onUpdateRequest(m_->onUpdateRequest),
      onZoomChange(m_->onZoomChange),
      onPan(m_->onPan),
      onCursorChange(m_->onCursorChange),
      onMouseMove(m_->onMouseMove),
      onLayerAdd(m_->onLayerAdd),
      onLayerRemove(m_->onLayerRemove),
      onLayerReorder(m_->onLayerReorder),
      onLayerVisibilityChange(m_->onLayerVisibilityChange),
      onLayerStyleChange(m_->onLayerStyleChange),
      onLayerAdjustmentChange(m_->onLayerAdjustmentChange),
      onLayerTransformChange(m_->onLayerTransformChange),
      onLayerPixelsChange(m_->onLayerPixelsChange),
      onEditPress(m_->onEditPress),
      onEditMove(m_->onEditMove),
      onEditRelease(m_->onEditRelease),
      onEditHover(m_->onEditHover),
      onEditLeave(m_->onEditLeave),
      onDoubleClick(m_->onDoubleClick),
      onEditKey(m_->onEditKey),
      onEditText(m_->onEditText),
      onDrawOverlay(m_->onDrawOverlay),
      onLayerRotationChange(m_->onLayerRotationChange),
      onMediaLoaded(m_->onMediaLoaded),
      onMediaError(m_->onMediaError),
      onBeforeZoomChange(m_->onBeforeZoomChange),
      onBeforePan(m_->onBeforePan),
      onBeforeLayerRemove(m_->onBeforeLayerRemove),
      onBeforeLayerReorder(m_->onBeforeLayerReorder),
      onBeforeLayerVisibilityChange(m_->onBeforeLayerVisibilityChange),
      onBeforeMediaLoad(m_->onBeforeMediaLoad),
      onPlay(m_->onPlay),
      onPause(m_->onPause),
      onTimeSkip(m_->onTimeSkip),
      onFrameSkip(m_->onFrameSkip),
      onTimeUpdate(m_->onTimeUpdate),
      onMediaEnd(m_->onMediaEnd),
      onRepeat(m_->onRepeat),
      onDurationChange(m_->onDurationChange),
      onVolumeChange(m_->onVolumeChange),
      onMuteChange(m_->onMuteChange),
      onSpeedChange(m_->onSpeedChange),
      onRepeatChange(m_->onRepeatChange),
      onTimeRangeEnter(m_->onTimeRangeEnter),
      onTimeRangeLeave(m_->onTimeRangeLeave),
      onTimeRangesChange(m_->onTimeRangesChange),
      onTimeRangeSelect(m_->onTimeRangeSelect),
      onTickRequest(m_->onTickRequest),
      onBeforePlay(m_->onBeforePlay),
      onBeforePause(m_->onBeforePause),
      onBeforeTimeSkip(m_->onBeforeTimeSkip),
      onBeforeFrameSkip(m_->onBeforeFrameSkip),
      onFullscreenChange(m_->onFullscreenChange),
      onFullscreenMenuRequest(m_->onFullscreenMenuRequest),
      onBeforeFullscreenChange(m_->onBeforeFullscreenChange),
      onFullscreenScreenChange(m_->onFullscreenScreenChange),
      onControlPanelVisibilityChange(m_->onControlPanelVisibilityChange),
      onMinimapVisibilityChange(m_->onMinimapVisibilityChange),
      onHotkey(m_->onHotkey),
      onDockGeometryChange(m_->onDockGeometryChange),
      onDockVisibilityChange(m_->onDockVisibilityChange),
      onBeforeDockShow(m_->onBeforeDockShow),
      onStillEnhanced(m_->onStillEnhanced),
      onBeforeStillEnhance(m_->onBeforeStillEnhance),
      onStillEnhance(m_->onStillEnhance),
      onDocumentSizeChange(m_->onDocumentSizeChange),
      onStillEnhancingChange(m_->onStillEnhancingChange),
      onBeforeHotkey(m_->onBeforeHotkey),
      onMarkerAdd(m_->onMarkerAdd),
      onMarkerRemove(m_->onMarkerRemove),
      onMarkerMove(m_->onMarkerMove),
      onBeforeMarkerAdd(m_->onBeforeMarkerAdd),
      onBeforeMarkerRemove(m_->onBeforeMarkerRemove),
      onBeforeMarkerMove(m_->onBeforeMarkerMove) {
    // the built-in panel follows everything it displays
    detail::BoxImpl* d = d_.get();
    auto refresh = [d] { d->panelRefresh(); };
    onPlay.connect(refresh);
    onPause.connect(refresh);
    onMediaEnd.connect(refresh);
    onTimeRangesChange.connect(refresh);
    onFullscreenChange.connect([d](bool) { d->panelRefresh(); });
    onVolumeChange.connect([d](double) { d->panelRefresh(); });
    onSpeedChange.connect([d](double) { d->panelRefresh(); });
    onMuteChange.connect([d](bool) { d->panelRefresh(); });
    onRepeatChange.connect([d](bool) { d->panelRefresh(); });
}

void LoupeMediaBox::requestUpdate() { d_->requestUpdate(); }
void LoupeMediaBox::requestTick() { onTickRequest.notify(); }

void LoupeMediaBox::enterFullscreen() { d_->setFullscreen(true); }
void LoupeMediaBox::exitFullscreen() { d_->setFullscreen(false); }
void LoupeMediaBox::toggleFullscreen() { d_->setFullscreen(!d_->fullscreen); }

void LoupeMediaBox::setDevicePixelRatio(double ratio) {
    if (!std::isfinite(ratio) || ratio <= 0 || ratio == d_->devicePixelRatio)
        return;
    d_->devicePixelRatio = std::clamp(ratio, 0.25, 8.0);
    d_->requestUpdate();
    d_->panelRefresh();
    d_->updateDocks(); // (sizes are logical pixels)
}
double LoupeMediaBox::devicePixelRatio() const { return d_->devicePixelRatio; }

LoupeMediaBox::~LoupeMediaBox() = default;

// The box's size is part of every host program built against it: 166 pointer-sized slots for
// all of 1.x (d_, m_, the member references and reserved_). A new member takes one slot from
// reserved_.
static_assert(sizeof(LoupeMediaBox) == 166 * sizeof(void*), "LoupeMediaBox must keep its size: take the new reference's slot from reserved_");

void LoupeMediaBox::setViewportSize(Size size) { d_->setViewportSize(size); }
Size LoupeMediaBox::viewportSize() const { return d_->viewport; }
Size LoupeMediaBox::contentSize() const { return d_->contentSize(); }
CursorShape LoupeMediaBox::cursor() const { return d_->cursor; }

namespace {
void collectMessages(const Layers& layers, std::vector<StatusMessage>& out) {
    for (std::size_t i = 0; i < layers.count(); ++i) {
        const Layer& l = layers[i];
        if (!l.visible)
            continue; // a hidden group hides its children's messages too
        if (l.isGroup()) {
            collectMessages(l.children(), out);
            continue;
        }
        if (!l.hasError())
            continue;
        const std::string& name = l.name.get();
        const std::string& err = l.errorMessage();
        // Hosts often name a layer after its file; the error already contains the path then.
        const bool redundant = name.empty() || name == l.source();
        out.push_back({.text = redundant ? err : name + ": " + err, .layer = &l});
    }
}
} // namespace

std::vector<StatusMessage> LoupeMediaBox::messages() const {
    std::vector<StatusMessage> out;
    if (d_->showMessages)
        collectMessages(layers, out);
    return out;
}

bool LoupeMediaBox::processMousePress(const MouseEvent& e) {
    detail::BoxImpl& d = *d_;
    d.altArmed = false; // (Alt + click is no Alt tap)
    if (d.panning)
        return true; // a second button during a pan
    if (d.ui().mousePress(e))
        return true;
    if (d.minimapPress(e))
        return true;
    if (d.markerClick(e))
        return true;
    if (d.edit.enabled && e.button == d.edit.button && !d.edit.pressed) { // the host's tool
        d.edit.pressed = true;
        onEditPress.notify(d.editEvent(e, e.button));
        return true;
    }
    if (!d.panLocked && d.panButton != MouseButton::None && e.button == d.panButton &&
        (d.panMode || e.modifiers == d.panModifiers)) {
        d.panning = true;
        d.panLast = e.position;
        d.updateIdleCursor();
        return true;
    }
    return false;
}

bool LoupeMediaBox::processMouseMove(const MouseEvent& e) {
    detail::BoxImpl& d = *d_;
    PointerInfo info;
    info.widgetPosition = e.position;
    info.imagePosition = d.widgetToImage(e.position);
    const Size content = d.contentSize();
    info.insideImage = RectF{0.0, 0.0, static_cast<double>(content.width), static_cast<double>(content.height)}
                           .contains(info.imagePosition);
    info.modifiers = e.modifiers;
    onMouseMove.notify(info);
    d.docksPointer(e.position, true); // reveals dock areas at the edges
    d.lastPointerMove = d.now();
    d.updateCursorHiding(); // (a hidden cursor comes back)
    if (d.minimapMove(e))
        return true;
    if (d.ui().mouseMove(e, d.panning))
        return true;
    d.editPointer(e.position, true); // the brush cursor follows
    if (d.edit.pressed) {
        onEditMove.notify(d.editEvent(e, MouseButton::None));
        return true;
    }
    if (!d.panning) {
        if (d.edit.enabled)
            onEditHover.notify(d.editEvent(e, MouseButton::None));
        return false;
    }
    double dx = e.position.x - d.panLast.x;
    double dy = e.position.y - d.panLast.y;
    if (d.panAxis == PanAxis::HorizontalOnly)
        dy = 0.0;
    else if (d.panAxis == PanAxis::VerticalOnly)
        dx = 0.0;
    d.panLast = e.position;
    d.setView(d.factor, d.offsetX + dx, d.offsetY + dy);
    return true;
}

bool LoupeMediaBox::processMouseRelease(const MouseEvent& e) {
    detail::BoxImpl& d = *d_;
    if (d.minimapRelease(e))
        return true;
    if (d.ui().mouseRelease(e))
        return true;
    if (d.edit.pressed && e.button == d.edit.button) {
        d.edit.pressed = false;
        onEditRelease.notify(d.editEvent(e, e.button));
        return true;
    }
    if (d.panning && e.button == d.panButton) {
        d.stopPanning();
        return true;
    }
    return false;
}

bool LoupeMediaBox::processMouseDoubleClick(const MouseEvent& e) {
    detail::BoxImpl& d = *d_;
    // the panel and the minimap take it as a press (fast clicks on their buttons)
    const RectF panelArea = d.ui().available() ? d.ui().area() : RectF{};
    if ((!panelArea.isEmpty() && panelArea.contains(e.position)) || d.panning)
        return processMousePress(e);
    onDoubleClick.notify(d.editEvent(e, e.button));
    switch (d.doubleClickAction) {
    case DoubleClickAction::Fit:
        zoom.zoomFit();
        return true;
    case DoubleClickAction::Fullscreen:
        if (d.allowFullscreen || d.fullscreen) {
            d.setFullscreen(!d.fullscreen);
            return true;
        }
        break;
    case DoubleClickAction::None: break;
    }
    return processMousePress(e);
}

bool LoupeMediaBox::processWheel(const WheelEvent& e) {
    detail::BoxImpl& d = *d_;
    if (d.ui().wheel(e))
        return true;
    if (d.zoomLocked || !std::isfinite(e.delta) || e.delta == 0.0)
        return false;
    if (!d.zoomMode && e.modifiers != d.wheelModifiers)
        return false;
    if (d.contentSize().isEmpty())
        return false;
    d.zoomAt(e.position, d.factor * std::pow(d.step, e.delta));
    return true;
}

bool LoupeMediaBox::processKeyPress(const KeyEvent& e) {
    // Alt alone (pressed and released with nothing in between): the host's menu in fullscreen
    if (e.key == Key::Alt) {
        if (!e.autoRepeat)
            d_->altArmed = true;
        return d_->fullscreen && d_->fullscreenMenuOnAlt;
    }
    d_->altArmed = false;
    const bool panelFocus = d_->ui().hasFocus();
    if (d_->ui().key(e, true))
        return true;
    if (panelFocus && e.key == Key::Tab) // Tab out of the panel: the adapter moves the focus on (no hotkey)
        return false;
    if (d_->edit.textInput && e.key != Key::Tab) { // the host's text tool has the keyboard
        onEditKey.notify(e);
        return true;
    }
    return d_->hotkeyKey(e, true);
}

bool LoupeMediaBox::processTextInput(const std::string& text) {
    if (!d_->edit.textInput || text.empty() || d_->ui().hasFocus())
        return false;
    std::string clean; // (no control characters: Enter, Backspace, Ctrl+letters come as keys)
    for (char c : text)
        if (static_cast<unsigned char>(c) >= 0x20 && c != 0x7F)
            clean += c;
    if (clean.empty())
        return false;
    onEditText.notify(clean);
    return true;
}
bool LoupeMediaBox::processKeyRelease(const KeyEvent& e) {
    if (e.key != Key::Alt)
        return false;
    const bool tapped = d_->altArmed;
    d_->altArmed = false;
    if (!tapped || !d_->fullscreen || !d_->fullscreenMenuOnAlt)
        return false;
    onFullscreenMenuRequest.notify();
    return true;
}
bool LoupeMediaBox::wantsKey(const KeyEvent& e) const {
    if (d_->ui().key(e, false))
        return true;
    if (d_->ui().hasFocus() && e.key == Key::Tab)
        return false;
    if (d_->edit.textInput && e.key != Key::Tab)
        return true;
    return d_->hotkeyKey(e, false);
}
void LoupeMediaBox::processFocusIn(FocusReason reason) { d_->ui().focusIn(reason); }
void LoupeMediaBox::processFocusOut() { d_->ui().focusOut(); }

void LoupeMediaBox::processMouseLeave() {
    if (d_->edit.enabled && !d_->edit.pressed)
        onEditLeave.notify();
    d_->editPointer({}, false);
    // Adapters grab the mouse while a button is held, so a pan continues
    // outside the widget. The built-in panel hides soon while playing.
    d_->ui().mouseLeave();
    d_->docksPointer(d_->pointer, false);
}

namespace {
detail::RenderParams makeParams(const detail::BoxImpl& d) {
    detail::RenderParams p;
    p.factor = d.factor;
    p.offsetX = d.offsetX;
    p.offsetY = d.offsetY;
    p.upscale = d.interpolation == Interpolation::Auto && d.enhancedUpscaling && d.factor > 1.0 + 1e-9;
    p.nearest = d.interpolation == Interpolation::Nearest || (d.interpolation == Interpolation::Auto && d.factor >= 1.0 && !p.upscale);
    p.downscale = d.downscaleFilter;
    p.drawBackground = true;
    p.backgroundColor = d.backgroundColor;
    p.transparency = d.transparencyBackground;
    p.transparencyColor = d.transparencyColor;
    p.checkerColor1 = d.checkerColor1;
    p.checkerColor2 = d.checkerColor2;
    p.checkerSize = d.checkerSize;
    return p;
}

// Turns the visible layer tree into the renderer's stack program.
//
// - Image layer:  Layer op with its blend mode and opacity.
// - Group:        isolated (Push ... Pop with the group's mode/opacity) when it
//                 has opacity < 1, a blend mode, or a child with scope
//                 WithinGroup; otherwise its children are emitted inline
//                 ("pass through"), which gives the same result.
// - BelowOnly:    the layer and the item directly below it are wrapped in
//                 their own Push ... Pop, so the blend sees only that item.
//
// Below 100 % with smooth interpolation every layer samples from the mipmap
// level just above the zoom factor (no moiré).
class ProgramBuilder {
public:
    ProgramBuilder(double factor, bool nearest, Size content) : content_(content), factor_(factor), nearest_(nearest) {
        level_ = levelFor(factor);
    }
    // For the view: vector layers are rendered for the visible part at the zoom factor.
    ProgramBuilder(const detail::RenderParams& p, Size content, Size viewport) : ProgramBuilder(p.factor, p.nearest, content) {
        offsetX_ = p.offsetX;
        offsetY_ = p.offsetY;
        viewport_ = viewport;
        upscale_ = p.upscale;
        downscale_ = p.downscale;
    }

    detail::RenderProgram build(const Layers& top) {
        program_.ops = emitStack(top);
        return std::move(program_);
    }

    // Leaf layers drawn from another picture when it returns one (the timeline preview:
    // media layers at another time); the picture is in the layer's decoded orientation.
    // `processed`: the images are turned, adjusted and converted already (LayerAccess::processFrame)
    ProgramBuilder& withSubstitute(std::function<std::shared_ptr<const Image>(const Layer&)> f, bool processed = false) {
        substitute_ = std::move(f);
        substituteProcessed_ = processed;
        return *this;
    }

    // Without layer.adjustments (saving with ISaveOptions::withAdjustments = false).
    ProgramBuilder& withoutAdjustments() {
        raw_ = true;
        return *this;
    }

    // Just one layer or group, as if it were alone and visible (its own
    // blend mode then acts on transparency, i.e. like Normal).
    detail::RenderProgram buildSingle(const Layer& layer) {
        program_.ops = emitItem(layer);
        return std::move(program_);
    }

private:
    using Ops = std::vector<detail::RenderOp>;

    Ops emitStack(const Layers& layers) {
        std::vector<Ops> chunks; // one per visible item, bottom to top
        for (std::size_t i = 0; i < layers.count(); ++i) {
            const Layer& l = layers[i];
            if (!l.visible)
                continue;
            Ops chunk = emitItem(l);
            if (chunk.empty())
                continue;
            if (l.blendScope == BlendScope::BelowOnly && !chunks.empty()) {
                Ops pair{{detail::RenderOp::Type::Push, -1, BlendMode::Normal, 1.0}};
                pair.insert(pair.end(), chunks.back().begin(), chunks.back().end());
                pair.insert(pair.end(), chunk.begin(), chunk.end());
                pair.push_back({detail::RenderOp::Type::Pop, -1, BlendMode::Normal, 1.0});
                chunks.back() = std::move(pair);
            } else {
                chunks.push_back(std::move(chunk));
            }
        }
        Ops out;
        for (Ops& c : chunks)
            out.insert(out.end(), c.begin(), c.end());
        return out;
    }

    // the mipmap level for an effective zoom (smooth below 100 %: no moiré)
    int levelFor(double zoom) const {
        if (nearest_ || !(zoom > 0.0) || zoom >= 1.0)
            return 0;
        return static_cast<int>(std::floor(std::log2(1.0 / zoom)));
    }

    Ops emitItem(const Layer& l) {
        if (!l.isGroup()) {
            if (l.image().isNull())
                return {};
            const std::uint64_t version = detail::LayerAccess::renderVersion(l);
            const bool moved = !l.transform.isIdentity();
            const Affine toDoc = moved ? l.transform.matrix() : Affine{};
            if (std::shared_ptr<const Image> s = substitute_ ? substitute_(l) : nullptr; s && !s->isNull()) {
                std::shared_ptr<const Image> shown = s;
                if (const int turns = static_cast<int>(l.rotation.get()); turns != 0 && !substituteProcessed_) {
                    auto turned = std::make_shared<Image>();
                    detail::rotateImage(*s, *turned, turns);
                    shown = turned;
                }
                program_.owned.push_back(shown);
                program_.layers.push_back(
                    {shown.get(), static_cast<double>(shown->width()) / l.size().width, 0.0, 0.0, false, &l, version, toDoc});
                const int index = static_cast<int>(program_.layers.size()) - 1;
                return {{detail::RenderOp::Type::Layer, index, l.blendMode, l.opacity, maskFor(l)}};
            }
            double ox = 0, oy = 0;
            // (vector and enhanced-upscaling rasters cover the view region of a layer at the origin;
            // a transformed layer uses its 100 % image and mipmaps for now)
            if (const Image* v = moved ? nullptr : detail::LayerAccess::vectorRaster(l, factor_, offsetX_, offsetY_, viewport_, ox, oy)) {
                program_.layers.push_back({v, factor_, ox, oy, false, &l, version, {}});
            } else if (const Image* u = upscale_ && !raw_ && !moved
                                            ? detail::LayerAccess::upscaledRaster(l, factor_, offsetX_, offsetY_, viewport_, ox, oy)
                                            : nullptr) {
                program_.layers.push_back({u, factor_, ox, oy, false, &l, version, {}});
            } else if (const Image* dn = downscale_ != DownscaleFilter::Mipmap && !nearest_ && !raw_ && !moved && factor_ < 1.0
                                             ? detail::LayerAccess::downscaledRaster(l, downscale_, factor_, offsetX_, offsetY_, viewport_, ox, oy)
                                             : nullptr) {
                program_.layers.push_back({dn, factor_, ox, oy, false, &l, version, {}});
            } else if (raw_) { // only turned (layer.rotation is geometry, not an adjustment)
                auto img = std::make_shared<Image>();
                detail::LayerAccess::unadjusted(l, *img);
                program_.owned.push_back(img);
                program_.layers.push_back({img.get(), 1.0, 0.0, 0.0, false, &l, version, toDoc});
            } else {
                // a scaled layer is seen at factor x its scale: the level for that
                const int level = moved ? levelFor(factor_ * std::sqrt(std::abs(toDoc.determinant()))) : level_;
                // the image pixels the view samples (plus the bilinear neighbors): with local adjustments on a
                // large frame only these are adjusted (zoomed in: the frame's full resolution, only less of it)
                Rect wanted;
                if (!moved && level == 0 && !viewport_.isEmpty() && factor_ > 0)
                    wanted = Rect{static_cast<int>(std::floor(-offsetX_ / factor_)) - 2, static_cast<int>(std::floor(-offsetY_ / factor_)) - 2,
                                  static_cast<int>(std::ceil(viewport_.width / factor_)) + 5, static_cast<int>(std::ceil(viewport_.height / factor_)) + 5};
                detail::LayerAccess::setViewWanted(l, wanted);
                const Image& img = detail::LayerAccess::mipmap(l, level, !viewport_.isEmpty());
                program_.layers.push_back({&img, static_cast<double>(img.width()) / l.size().width, 0.0, 0.0, false, &l, version, toDoc});
            }
            const int index = static_cast<int>(program_.layers.size()) - 1;
            const int effectLevel = moved ? levelFor(factor_ * std::sqrt(std::abs(toDoc.determinant()))) : level_;
            const double seen = moved ? factor_ * std::sqrt(std::abs(toDoc.determinant())) : factor_; // (a layer pixel on the screen)
            return withStyle(l, detail::LayerAccess::style(l, raw_ ? 1.0 : seen), {{detail::RenderOp::Type::Layer, index, l.blendMode, l.opacity, maskFor(l)}},
                             effectLevel, toDoc, version);
        }
        Ops inner = emitStack(l.children());
        if (inner.empty())
            return {};
        // a styled group: its effects from the children composed at document size (cached by a key
        // over everything that changes that picture), the group isolated between them
        const detail::StyleCache* st =
            l.style().active() ? detail::LayerAccess::groupStyle(l, treeKey(l), [&] { return mergedChildren(l); }) : nullptr;
        const int mask = maskFor(l);
        bool isolate = st || l.opacity < 1.0 || l.blendMode != BlendMode::Normal || mask >= 0;
        for (std::size_t i = 0; i < l.children().count() && !isolate; ++i)
            isolate = l.children()[i].blendScope == BlendScope::WithinGroup;
        if (!isolate)
            return inner;
        Ops out{{detail::RenderOp::Type::Push, -1, BlendMode::Normal, 1.0, -1, &l}};
        out.insert(out.end(), inner.begin(), inner.end());
        out.push_back({detail::RenderOp::Type::Pop, -1, l.blendMode, l.opacity, mask, &l});
        if (!st)
            return out;
        return withStyle(l, st, std::move(out), level_, Affine{}, detail::LayerAccess::renderVersion(l));
    }

    // what a group's composed children depend on (a styled group's cache key)
    static std::uint64_t treeKey(const Layer& group) {
        std::uint64_t key = 1469598103934665603ull;
        auto mix = [&key](std::uint64_t v) { key = (key ^ v) * 1099511628211ull; };
        auto bits = [](double v) {
            std::uint64_t b;
            std::memcpy(&b, &v, sizeof b);
            return b;
        };
        auto walk = [&](auto&& self, const Layer& g) -> void {
            mix(detail::LayerAccess::contentVersion(g));
            for (std::size_t i = 0; i < g.children().count(); ++i) {
                const Layer& c = g.children()[i];
                mix(reinterpret_cast<std::uintptr_t>(&c));
                mix(c.visible ? 1 : 0);
                if (!c.visible)
                    continue;
                mix(bits(c.opacity));
                mix(static_cast<std::uint64_t>(c.blendMode.get()) << 8 | static_cast<std::uint64_t>(c.blendScope.get()));
                if (c.isGroup()) {
                    self(self, c);
                    continue;
                }
                mix(detail::LayerAccess::contentVersion(c));
                mix(static_cast<std::uint64_t>(c.rotation.get()));
                const TransformSettings t = c.transform.settings();
                for (double v : {t.x, t.y, t.scaleX, t.scaleY, t.angle})
                    mix(bits(v));
                mix((t.flipHorizontal ? 1u : 0u) | (t.flipVertical ? 2u : 0u));
            }
        };
        walk(walk, group);
        return key;
    }

    // a group's children composed at document size, as if the group were alone
    Image mergedChildren(const Layer& group) const {
        ProgramBuilder b(1.0, true, content_);
        if (raw_)
            b.withoutAdjustments();
        const detail::RenderProgram prog = b.build(group.children());
        Image img(content_.width, content_.height);
        if (img.isNull() || prog.ops.empty())
            return img;
        detail::RenderParams p;
        p.factor = 1.0;
        p.nearest = true;
        p.drawBackground = false;
        detail::renderProgram(prog, content_, p, {img.data(), img.width(), img.height(), img.stride()});
        return img;
    }

    // the layer's own ops with its style's effects around them, in Photoshop's order:
    // each effect is an op of its own (blend mode, opacity x layer opacity) against the backdrop;
    // the last content op carries the layer's opacity and mask (a group: its Pop)
    Ops withStyle(const Layer& l, const detail::StyleCache* st, Ops content, int level, const Affine& toDoc, std::uint64_t version) {
        if (!st || content.empty())
            return content;
        const LayerStyle& s = l.style();
        content.back().opacity *= std::clamp(s.fillOpacity, 0.0, 1.0);
        const int effectMask = s.layerMaskHidesEffects ? content.back().mask : -1;
        Ops below, above;
        for (std::size_t i = 0; i < st->result.images.size(); ++i) {
            const detail::StyleImage& e = st->result.images[i];
            if (e.image.isNull())
                continue;
            const Image& img = detail::LayerAccess::styleLevel(l, i, level);
            const double scale = st->pixelScale * img.width() / e.image.width();
            const double origin = -st->result.margin / st->pixelScale;
            program_.layers.push_back({&img, scale, origin, origin, false, &l, version, toDoc});
            const int index = static_cast<int>(program_.layers.size()) - 1;
            (e.below ? below : above).push_back({detail::RenderOp::Type::Layer, index, e.mode, l.opacity * e.opacity, effectMask});
        }
        below.insert(below.end(), content.begin(), content.end());
        below.insert(below.end(), above.begin(), above.end());
        return below;
    }

    int maskFor(const Layer& l) {
        // a transformed layer's mask is in its own pixels and moves with it
        const bool moved = !l.isGroup() && !l.transform.isIdentity();
        const Size area = moved ? l.size() : content_;
        if (area.isEmpty())
            return -1;
        const Affine toDoc = moved ? l.transform.matrix() : Affine{};
        // zoomed in on a vector mask: rasterized at the zoom for the visible part (sharp edges)
        double mx = 0, my = 0;
        if (const Image* zm = !moved && !l.isGroup() && !raw_ ? detail::LayerAccess::maskRaster(l, area, factor_, offsetX_, offsetY_, viewport_, nearest_, mx, my)
                                                               : nullptr) {
            program_.layers.push_back({zm, factor_, mx, my, false, &l, detail::LayerAccess::renderVersion(l), {}});
            return static_cast<int>(program_.layers.size()) - 1;
        }
        const int level = moved ? levelFor(factor_ * std::sqrt(std::abs(toDoc.determinant()))) : level_;
        const Image* m = detail::LayerAccess::mask(l, area, level);
        if (!m)
            return -1;
        program_.layers.push_back(
            {m, static_cast<double>(m->width()) / area.width, 0.0, 0.0, false, &l, detail::LayerAccess::renderVersion(l), toDoc});
        return static_cast<int>(program_.layers.size()) - 1;
    }

    detail::RenderProgram program_;
    int level_ = 0;
    bool raw_ = false; // without layer.adjustments
    bool upscale_ = false; // the enhanced upscaling raster for image layers
    Size content_;
    double factor_ = 1.0;
    bool nearest_ = true;
    DownscaleFilter downscale_ = DownscaleFilter::Mipmap; // the view below 100 %
    std::function<std::shared_ptr<const Image>(const Layer&)> substitute_;
    bool substituteProcessed_ = false;
    double offsetX_ = 0.0, offsetY_ = 0.0;
    Size viewport_; // empty: no vector rasters (exports at 100 %)
};
} // namespace

namespace {
// ---- layer cache ----
// The program's top-level items (single layers, isolated groups / blend
// scope pairs) are split into: below the first changing ("active") item,
// the active range, and above it. Below is rendered once into a view-sized
// buffer (exact for any blend mode: it is the accumulator the active items
// composite onto); above is buffered as long as its items composite with
// Normal (a buffer "over" the result equals compositing them one by one,
// up to rounding); the rest renders live. Buffers are valid for one view.
struct Item {
    std::size_t begin, end; // ops [begin, end)
    const Layer* key;       // identity across renders
    std::uint64_t print;    // what it draws (sources, versions, modes), view independent
    bool normal;            // composites with Normal at the top level
};

std::uint64_t mix(std::uint64_t h, std::uint64_t v) { return (h ^ v) * 1099511628211ull; }
std::uint64_t bits(double v) {
    std::uint64_t b;
    std::memcpy(&b, &v, sizeof b);
    return b;
}
std::uint32_t toArgbKey(Color c) {
    return static_cast<std::uint32_t>(c.a) << 24 | static_cast<std::uint32_t>(c.r) << 16 | static_cast<std::uint32_t>(c.g) << 8 | c.b;
}

std::vector<Item> splitItems(const detail::RenderProgram& prog) {
    std::vector<Item> items;
    int depth = 0;
    for (std::size_t i = 0; i < prog.ops.size(); ++i) {
        const detail::RenderOp& op = prog.ops[i];
        if (depth == 0)
            items.push_back({i, i + 1, nullptr, 1469598103934665603ull, false});
        Item& it = items.back();
        it.end = i + 1;
        std::uint64_t& h = it.print;
        h = mix(h, static_cast<std::uint64_t>(op.type));
        h = mix(h, static_cast<std::uint64_t>(op.mode));
        h = mix(h, bits(op.opacity));
        auto addLayer = [&](int index) {
            if (index < 0 || static_cast<std::size_t>(index) >= prog.layers.size())
                return;
            const detail::RenderLayer& l = prog.layers[static_cast<std::size_t>(index)];
            h = mix(h, reinterpret_cast<std::uintptr_t>(l.source));
            h = mix(h, l.version);
            if (!it.key)
                it.key = l.source;
        };
        if (op.type == detail::RenderOp::Type::Push) {
            if (!it.key)
                it.key = op.source;
            ++depth;
        } else if (op.type == detail::RenderOp::Type::Layer) {
            addLayer(op.layer);
        } else if (depth > 0) {
            --depth;
        }
        addLayer(op.mask);
        if (depth == 0)
            it.normal = op.mode == BlendMode::Normal;
    }
    return items;
}
} // namespace

const Image& detail::BoxImpl::minimapPicture(Size size, double scale) const {
    const Size content = contentSize();
    detail::RenderParams p = makeParams(*this);
    p.factor = scale;
    p.offsetX = p.offsetY = 0.0;
    p.nearest = false; // from the mipmaps: no moiré
    p.drawBackground = true;
    // vector layers draw their 100 % image here (their view raster belongs to the main view)
    const detail::RenderProgram prog = ProgramBuilder(scale, false, content).build(box.layers);
    std::uint64_t key = 1469598103934665603ull;
    for (std::uint64_t v : {static_cast<std::uint64_t>(size.width), static_cast<std::uint64_t>(size.height), bits(scale),
                            static_cast<std::uint64_t>(content.width), static_cast<std::uint64_t>(content.height),
                            static_cast<std::uint64_t>(toArgbKey(backgroundColor)), static_cast<std::uint64_t>(transparencyBackground),
                            static_cast<std::uint64_t>(toArgbKey(transparencyColor)), static_cast<std::uint64_t>(toArgbKey(checkerColor1)),
                            static_cast<std::uint64_t>(toArgbKey(checkerColor2)), static_cast<std::uint64_t>(checkerSize), displayRevision,
                            colorRevision})
        key = mix(key, v);
    for (const Item& it : splitItems(prog))
        key = mix(key, it.print);
    if (key != minimap.pictureKey || minimap.picture.width() != size.width || minimap.picture.height() != size.height) {
        if (minimap.picture.width() != size.width || minimap.picture.height() != size.height)
            minimap.picture = Image(size.width, size.height);
        if (!minimap.picture.isNull())
            detail::renderProgram(prog, content, p, {minimap.picture.data(), size.width, size.height, minimap.picture.stride()});
        if (const ColorTransform* xf = displayTransform(); xf && !minimap.picture.isNull())
            xf->apply(minimap.picture); // (drawn among the overlays, in the display's colors)
        minimap.pictureKey = key;
    }
    return minimap.picture;
}

namespace {
template <typename F>
void forEachMediaLayer(const Layers& layers, F&& f) {
    for (std::size_t i = 0; i < layers.count(); ++i) {
        const Layer& l = layers[i];
        if (l.isGroup())
            forEachMediaLayer(l.children(), f);
        else if (detail::LayerAccess::media(l))
            f(l);
    }
}
} // namespace

const Image* detail::BoxImpl::hoverPreviewPicture(double t, int width) {
    const Size content = contentSize();
    if (content.isEmpty() || width <= 0)
        return nullptr;
    const double scale = static_cast<double>(width) / content.width;
    const int height = std::max(1, static_cast<int>(std::lround(content.height * scale)));
    // the frames for t: animations from memory, videos from the preview cache
    std::map<const Layer*, std::shared_ptr<const Image>> frames;
    std::vector<HoverPreview::Video> missing;
    bool complete = true;
    forEachMediaLayer(box.layers, [&](const Layer& l) {
        MediaSource* src = LayerAccess::media(l);
        const double local = std::clamp(t - LayerAccess::delay(l), 0.0, l.mediaDuration());
        if (std::shared_ptr<const Image> a = src->frameAt(local)) {
            frames[&l] = std::move(a);
            return;
        }
        auto* video = dynamic_cast<FfmpegSource*>(src);
        if (!video || !video->hasVideo())
            return; // (audio only: its transparent picture)
        const HoverPreview::Video v{video->path(), local, video->frameDuration(), video->frameTimes(), panel->hoverPreviewExact};
        if (!hoverPreview)
            hoverPreview = std::make_unique<HoverPreview>();
        if (std::shared_ptr<const Image> img = hoverPreview->find(v))
            frames[&l] = std::move(img);
        else {
            missing.push_back(v);
            complete = false;
        }
    });
    if (!missing.empty()) {
        hoverPreview->request(std::move(missing), width);
        box.onTickRequest.notify(); // (tick until it is there)
    }
    hoverPictureFresh = complete;
    if (!complete) // the last picture until the frames are there
        return hoverPicture.isNull() ? nullptr : &hoverPicture;
    // the layers' adjustments and colors on the frames (kept while frame and settings stay)
    std::unordered_map<const Layer*, HoverFrame> processed;
    for (auto& [layer, img] : frames) {
        const std::uint64_t k = LayerAccess::adjustStamp(*layer) * 31 + static_cast<std::uint64_t>(layer->rotation.get());
        HoverFrame& h = processed[layer];
        if (const auto it = hoverFrames.find(layer); it != hoverFrames.end() && it->second.source == img.get() && it->second.key == k)
            h = std::move(it->second);
        else {
            auto out = std::make_shared<Image>();
            LayerAccess::processFrame(*layer, *img, *out, true, 0, nullptr, nullptr);
            h = {img.get(), k, std::move(out)};
        }
        img = h.processed;
    }
    hoverFrames = std::move(processed);
    std::uint64_t key = 1469598103934665603ull;
    for (std::uint64_t v : {bits(t), static_cast<std::uint64_t>(width), static_cast<std::uint64_t>(height),
                            static_cast<std::uint64_t>(content.width), static_cast<std::uint64_t>(content.height)})
        key = mix(key, v);
    for (const auto& [layer, h] : hoverFrames)
        key = mix(mix(key, reinterpret_cast<std::uintptr_t>(h.source)), h.key);
    detail::RenderParams p = makeParams(*this);
    p.factor = scale;
    p.offsetX = p.offsetY = 0.0;
    p.nearest = false;
    p.upscale = false;
    p.drawBackground = true;
    const detail::RenderProgram prog = ProgramBuilder(scale, false, content)
                                           .withSubstitute([&](const Layer& l) -> std::shared_ptr<const Image> {
                                               const auto it = frames.find(&l);
                                               return it == frames.end() ? nullptr : it->second;
                                           }, true)
                                           .build(box.layers);
    for (const Item& it : splitItems(prog))
        key = mix(key, it.print);
    if (key != hoverPictureKey || hoverPicture.width() != width || hoverPicture.height() != height) {
        if (hoverPicture.width() != width || hoverPicture.height() != height)
            hoverPicture = Image(width, height);
        detail::renderProgram(prog, content, p, {hoverPicture.data(), width, height, hoverPicture.stride()});
        hoverPictureKey = key;
    }
    hoverPictureTime = t;
    return &hoverPicture;
}

// ---- color ----
const detail::ColorTransform* detail::BoxImpl::displayTransform() const {
    const std::uint64_t key = colorRevision * 1000003u + displayRevision;
    if (displayKey != key) {
        displayXform = ColorTransform::create(document.colorProfile, displayProfile);
        displayKey = key;
    }
    return displayXform.get();
}

void detail::BoxImpl::documentProfileChanged() {
    ++colorRevision;
    for (std::size_t i = 0; i < box.layers.count(); ++i)
        LayerAccess::colorChanged(box.layers[i]);
    requestUpdate();
}

void detail::BoxImpl::tagWithDocumentProfile(Image& img) const {
    if (!document.colorProfile.isNull() && !document.colorProfile.isEquivalent(ColorProfile::srgb()))
        img.setIccProfile(document.colorProfile.iccData()); // (sRGB stays untagged: smaller files, the same meaning)
    img.setExif(box.document.exif());
}

void detail::BoxImpl::finishFrame(const RenderTarget& target, std::uint64_t frameKey, const RenderProgram* prog) const {
    if (const ColorTransform* xf = displayTransform(); xf && target.data) {
        auto* base = static_cast<std::uint8_t*>(target.data);
        for (int y = 0; y < target.height; ++y)
            xf->applyRow(base + static_cast<std::ptrdiff_t>(y) * target.stride, target.width);
    }
    if (frameKey != 0 && prog && target.data) { // box.partialRendering: the composed view, before the overlays
        Frame& fr = lastFrame;
        if (fr.image.width() != target.width || fr.image.height() != target.height)
            fr.image = Image(target.width, target.height);
        for (int y = 0; y < target.height && !fr.image.isNull(); ++y)
            std::memcpy(fr.image.scanLine(y), static_cast<const std::uint8_t*>(target.data) + static_cast<std::ptrdiff_t>(y) * target.stride,
                        static_cast<std::size_t>(target.width) * 4u);
        fr.key = frameKey;
        fr.versions.clear();
        for (const RenderLayer& l : prog->layers)
            if (l.source)
                fr.versions[l.source] = LayerAccess::renderVersion(*l.source);
        dirtyNotes.clear();
        ++fr.full;
    }
    drawOverlays(target);
}

namespace {
// box.partialRendering: what the last frame depends on besides the layers' pixels (the view,
// the program's structure, the display settings); a frame with the same key can be updated in parts.
std::uint64_t frameKeyOf(const detail::BoxImpl& d, const detail::RenderParams& p, const detail::RenderProgram& prog, Size content, Size target) {
    std::uint64_t k = 1469598103934665603ull;
    for (std::uint64_t v : {bits(p.factor), bits(p.offsetX), bits(p.offsetY), std::uint64_t{p.nearest}, std::uint64_t{p.upscale},
                            static_cast<std::uint64_t>(p.downscale), static_cast<std::uint64_t>(target.width), static_cast<std::uint64_t>(target.height),
                            static_cast<std::uint64_t>(content.width), static_cast<std::uint64_t>(content.height), std::uint64_t{p.drawBackground},
                            static_cast<std::uint64_t>(toArgbKey(p.backgroundColor)), static_cast<std::uint64_t>(p.transparency),
                            static_cast<std::uint64_t>(toArgbKey(p.transparencyColor)), static_cast<std::uint64_t>(toArgbKey(p.checkerColor1)),
                            static_cast<std::uint64_t>(toArgbKey(p.checkerColor2)), static_cast<std::uint64_t>(p.checkerSize), d.colorRevision,
                            d.displayRevision})
        k = mix(k, v);
    for (const detail::RenderOp& op : prog.ops)
        for (std::uint64_t v : {static_cast<std::uint64_t>(op.type), static_cast<std::uint64_t>(op.mode), bits(op.opacity),
                                static_cast<std::uint64_t>(static_cast<std::int64_t>(op.layer)), static_cast<std::uint64_t>(static_cast<std::int64_t>(op.mask)),
                                static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(op.source))})
            k = mix(k, v);
    for (const detail::RenderLayer& l : prog.layers)
        for (std::uint64_t v : {static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(l.source)),
                                static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(l.image)), bits(l.scale), bits(l.originX), bits(l.originY),
                                std::uint64_t{l.screen}, bits(l.toDoc.a), bits(l.toDoc.b), bits(l.toDoc.c), bits(l.toDoc.d), bits(l.toDoc.e),
                                bits(l.toDoc.f), l.image ? static_cast<std::uint64_t>(l.image->width()) * 65536u + static_cast<std::uint64_t>(l.image->height()) : 0u})
            k = mix(k, v);
    return k == 0 ? 1 : k;
}
} // namespace

// box.partialRendering: when only edited pixels changed since the last frame (the dirty notes
// explain every layer version that moved), just their part of the view is composed again.
bool detail::BoxImpl::renderPartial(const RenderTarget& target, const RenderParams& p, const RenderProgram& prog, Size content,
                                    std::uint64_t key) const {
    Frame& fr = lastFrame;
    if (!partialRendering || key != fr.key || fr.image.width() != target.width || fr.image.height() != target.height)
        return false;
    RectF dirty;
    bool any = false;
    const double f = p.factor > 0.0 ? p.factor : 1.0;
    auto cellFor = [&](double zoom) { // the mipmap level's pixel size in full-size pixels
        return !p.nearest && zoom > 0.0 && zoom < 1.0 ? std::ldexp(1.0, static_cast<int>(std::floor(std::log2(1.0 / zoom)))) : 1.0;
    };
    for (const RenderLayer& l : prog.layers) {
        if (!l.source)
            return false;
        // the layer's version now (rasters made while building the program count too)
        const std::uint64_t now = LayerAccess::renderVersion(*l.source);
        const auto v = fr.versions.find(l.source);
        if (v == fr.versions.end())
            return false;
        if (v->second == now)
            continue;
        const auto n = dirtyNotes.find(l.source);
        if (n == dirtyNotes.end() || n->second.base != v->second || n->second.latest != now)
            return false; // changed otherwise (not only edited pixels)
        RectF r = n->second.doc;
        // on a reduced level the adjustments reach that many level pixels; a transformed layer
        // samples its own level (two of its pixels around, in document units)
        const Affine& m = l.toDoc;
        const bool moved = !(m.a == 1.0 && m.b == 0.0 && m.c == 0.0 && m.d == 1.0 && m.e == 0.0 && m.f == 0.0);
        const double cellL = cellFor(moved ? f * std::sqrt(std::abs(m.determinant())) : f);
        double grow = n->second.spread * (cellL - 1.0);
        if (moved)
            grow += 2.0 * cellL * std::sqrt(m.a * m.a + m.b * m.b + m.c * m.c + m.d * m.d);
        r = {r.x - grow, r.y - grow, r.width + 2 * grow, r.height + 2 * grow};
        dirty = dirty.united(r);
        any = true;
    }
    if (any && !dirty.isEmpty()) {
        // below 100 %: the mipmap level's pixels the edit reached, and their bilinear neighbors
        const double cell = cellFor(f);
        const double gx0 = (std::floor(dirty.x / cell) - 1.0) * cell, gy0 = (std::floor(dirty.y / cell) - 1.0) * cell;
        const double gx1 = (std::ceil(dirty.right() / cell) + 1.0) * cell, gy1 = (std::ceil(dirty.bottom() / cell) + 1.0) * cell;
        const double pad = p.nearest ? 1.0 : std::ceil(f) + 1.0;
        const int x0 = static_cast<int>(std::floor(gx0 * f + p.offsetX - pad)), x1 = static_cast<int>(std::ceil(gx1 * f + p.offsetX + pad));
        const int y0 = static_cast<int>(std::floor(gy0 * f + p.offsetY - pad)), y1 = static_cast<int>(std::ceil(gy1 * f + p.offsetY + pad));
        const Rect clip = Rect{x0, y0, x1 - x0, y1 - y0}.intersected({0, 0, target.width, target.height});
        if (!clip.isEmpty()) {
            renderProgram(prog, content, p, {fr.image.data(), fr.image.width(), fr.image.height(), fr.image.stride()}, &clip);
            if (const ColorTransform* xf = displayTransform())
                for (int y = clip.y; y < clip.bottom(); ++y)
                    xf->applyRow(fr.image.scanLine(y) + static_cast<std::size_t>(clip.x) * 4u, clip.width);
        }
    }
    for (int y = 0; y < target.height; ++y)
        std::memcpy(static_cast<std::uint8_t*>(target.data) + static_cast<std::ptrdiff_t>(y) * target.stride, fr.image.scanLine(y),
                    static_cast<std::size_t>(target.width) * 4u);
    for (const RenderLayer& l : prog.layers)
        fr.versions[l.source] = LayerAccess::renderVersion(*l.source);
    dirtyNotes.clear();
    ++fr.partial;
    drawOverlays(target);
    return true;
}

bool LoupeMediaBox::setDisplayProfile(const ColorProfile& profile, std::string* error) {
    if (!profile.isNull() && !profile.canBeOutput()) {
        if (error)
            *error = "the profile can't describe a display (only matrix/TRC RGB profiles)";
        return false;
    }
    if (profile == d_->displayProfile)
        return true;
    d_->displayProfile = profile;
    ++d_->displayRevision;
    d_->requestUpdate();
    return true;
}

const ColorProfile& LoupeMediaBox::displayProfile() const { return d_->displayProfile; }

void LoupeMediaBox::render(const RenderTarget& target) const {
    const detail::RenderParams p = makeParams(*d_);
    const Size content = d_->contentSize();
    detail::RenderProgram prog = ProgramBuilder(p, content, {target.width, target.height}).build(layers);
    // box.partialRendering: only the edited part again, when nothing else changed
    const std::uint64_t frameKey =
        d_->partialRendering && target.data ? frameKeyOf(*d_, p, prog, content, {target.width, target.height}) : 0;
    if (frameKey != 0 && d_->renderPartial(target, p, prog, content, frameKey))
        return;
    const detail::RenderProgram full = frameKey != 0 ? prog : detail::RenderProgram{}; // (the cache below adds its buffers to prog)
    auto finish = [&] { d_->finishFrame(target, frameKey, frameKey != 0 ? &full : nullptr); };
    detail::BoxImpl::RenderCache& c = d_->renderCache;
    if (!c.enabled || target.data == nullptr) { // switched off: plain, the cache state stays as it is
        detail::renderProgram(prog, content, p, target);
        finish();
        return;
    }
    std::uint64_t view = 1469598103934665603ull;
    for (std::uint64_t v : {bits(p.factor), bits(p.offsetX), bits(p.offsetY), std::uint64_t{p.nearest}, std::uint64_t{p.upscale}, static_cast<std::uint64_t>(target.width),
                            static_cast<std::uint64_t>(target.height), static_cast<std::uint64_t>(content.width),
                            static_cast<std::uint64_t>(content.height)})
        view = mix(view, v);
    const std::vector<Item> items = splitItems(prog);
    // which items changed lately (painting, video frames, edits)
    std::vector<bool> active(items.size());
    std::unordered_map<const Layer*, std::pair<std::uint64_t, int>> seen; // key -> print, renders since its last change
    for (std::size_t i = 0; i < items.size(); ++i) {
        auto it = c.items.find(items[i].key);
        int age = 0;
        if (it != c.items.end() && it->second.first == items[i].print)
            age = std::min(it->second.second + 1, 1000);
        seen[items[i].key] = {items[i].print, age};
        active[i] = age < detail::BoxImpl::RenderCache::kActiveRenders;
    }
    c.items = std::move(seen);
    const bool viewChanged = view != c.view;
    c.view = view;
    c.lastCached = 0;
    if (viewChanged || items.empty()) {
        // zooming / panning changes every pixel anyway: no buffers
        c.belowKey = c.aboveKey = 0;
        detail::renderProgram(prog, content, p, target);
        finish();
        return;
    }
    // below: up to the first active item (all items when nothing is active)
    std::size_t d0 = items.size(), d1 = items.size();
    for (std::size_t i = 0; i < items.size(); ++i)
        if (active[i]) {
            if (d0 == items.size())
                d0 = i;
            d1 = i;
        }
    // above: the Normal items after the last active one
    std::size_t a1 = d1 == items.size() ? items.size() : d1 + 1;
    while (a1 < items.size() && items[a1].normal)
        ++a1;
    const std::size_t aboveBegin = d1 == items.size() ? items.size() : d1 + 1;

    detail::RenderParams bufferParams = p;
    bufferParams.drawBackground = false;
    auto buffer = [&](std::size_t from, std::size_t to, Image& img, std::uint64_t& key, int& builds) {
        std::uint64_t k = view;
        for (std::size_t i = from; i < to; ++i)
            k = mix(k, items[i].print);
        if (k != key || img.width() != target.width || img.height() != target.height) {
            detail::RenderProgram part;
            part.layers = prog.layers;
            part.ops.assign(prog.ops.begin() + static_cast<std::ptrdiff_t>(items[from].begin),
                            prog.ops.begin() + static_cast<std::ptrdiff_t>(items[to - 1].end));
            if (img.width() != target.width || img.height() != target.height)
                img = Image(target.width, target.height);
            else
                std::memset(img.data(), 0, static_cast<std::size_t>(img.stride()) * static_cast<std::size_t>(img.height()));
            detail::renderProgram(part, content, bufferParams, {img.data(), img.width(), img.height(), img.stride()});
            key = k;
            ++builds;
        }
        prog.layers.push_back({&img, 1.0, 0.0, 0.0, true, nullptr, 0, {}});
        return detail::RenderOp{detail::RenderOp::Type::Layer, static_cast<int>(prog.layers.size()) - 1, BlendMode::Normal, 1.0};
    };
    std::vector<detail::RenderOp> ops;
    if (d0 > 0) {
        ops.push_back(buffer(0, d0, c.below, c.belowKey, c.belowBuilds));
        c.lastCached += static_cast<int>(d0);
    }
    if (d0 < items.size())
        ops.insert(ops.end(), prog.ops.begin() + static_cast<std::ptrdiff_t>(items[d0].begin),
                   prog.ops.begin() + static_cast<std::ptrdiff_t>(items[d1].end));
    if (a1 > aboveBegin) {
        ops.push_back(buffer(aboveBegin, a1, c.above, c.aboveKey, c.aboveBuilds));
        c.lastCached += static_cast<int>(a1 - aboveBegin);
    }
    if (a1 < items.size())
        ops.insert(ops.end(), prog.ops.begin() + static_cast<std::ptrdiff_t>(items[a1].begin), prog.ops.end());
    prog.ops = std::move(ops);
    detail::renderProgram(prog, content, p, target);
    finish();
}

Image LoupeMediaBox::renderToImage() const {
    Image img(d_->viewport.width, d_->viewport.height);
    if (!img.isNull())
        render({img.data(), img.width(), img.height(), img.stride()});
    return img;
}

Image LoupeMediaBox::composite(bool withAdjustments) const {
    const Size content = d_->contentSize();
    Image img(content.width, content.height);
    if (img.isNull())
        return img;
    detail::RenderParams p;
    p.factor = 1.0;
    p.nearest = true;
    p.drawBackground = false;
    ProgramBuilder builder(1.0, true, content);
    if (!withAdjustments)
        builder.withoutAdjustments();
    detail::renderProgram(builder.build(layers), content, p, {img.data(), img.width(), img.height(), img.stride()});
    d_->tagWithDocumentProfile(img);
    return img;
}

Image LoupeMediaBox::compositeOf(const Layer& layer, bool withAdjustments) const {
    const Size content = d_->contentSize();
    ProgramBuilder builder(1.0, true, content);
    if (!withAdjustments)
        builder.withoutAdjustments();
    const detail::RenderProgram program = builder.buildSingle(layer);
    if (program.ops.empty())
        return {}; // nothing to draw (empty layer or group)
    Image img(content.width, content.height);
    if (img.isNull())
        return img;
    detail::RenderParams p;
    p.factor = 1.0;
    p.nearest = true;
    p.drawBackground = false;
    detail::renderProgram(program, content, p, {img.data(), img.width(), img.height(), img.stride()});
    d_->tagWithDocumentProfile(img);
    return img;
}

bool LoupeMediaBox::saveAnimation(const std::string& path, const AnimationRange& range, std::string* error) const {
    const std::unique_ptr<ISaveOptions> options = ISaveOptions::forPath(path);
    if (!options) {
        if (error)
            *error = "unknown file type: " + path;
        return false;
    }
    return saveAnimation(path, *options, range, error);
}

bool LoupeMediaBox::saveAnimation(const std::string& path, const ISaveOptions& options, const AnimationRange& range,
                                  std::string* error) const {
    auto fail = [&](std::string m) {
        if (error)
            *error = std::move(m);
        return false;
    };
    const Size content = d_->contentSize();
    if (content.isEmpty())
        return fail("nothing to save");
    std::unique_ptr<IAnimationWriter> writer = options.animationWriter(path, content, error);
    if (!writer)
        return false;
    const double total = d_->playback.duration;
    const double start = std::clamp(range.start, 0.0, total);
    const double end = range.end < 0.0 ? total : std::clamp(range.end, start, total);
    // the media layers and when they change
    struct Video {
        const Layer* layer = nullptr;
        double delay = 0.0;
        std::unique_ptr<detail::VideoDecoder> dec;
        detail::TemporalState prev, state; // the temporal filters (denoise, anti-flicker) along the frames
        bool hasPrev = false;
        std::uint32_t frame = 0;
        std::shared_ptr<const Image> cur, shown; // the decoded frame, the processed one
        Image next;
        double nextPts = 0.0;
        bool haveNext = false, ended = false;
    };
    std::vector<double> times;
    std::vector<const Layer*> animations;
    std::vector<Video> videos;
    std::string openError;
    forEachMediaLayer(layers, [&](const Layer& l) {
        detail::MediaSource* src = detail::LayerAccess::media(l);
        const double delay = detail::LayerAccess::delay(l);
        if (auto* a = dynamic_cast<detail::AnimationSource*>(src)) {
            animations.push_back(&l);
            for (double s : a->frameStarts())
                times.push_back(delay + s);
            return;
        }
        auto* v = dynamic_cast<detail::FfmpegSource*>(src);
        if (!v || !v->hasVideo())
            return; // (audio only: its transparent picture)
        Video vid;
        vid.layer = &l;
        vid.delay = delay;
        detail::VideoInfo info;
        vid.dec = detail::openVideoDecoder(v->path(), info, openError, HardwareDecoding::Off);
        if (!vid.dec)
            return;
        if (const auto ft = v->frameTimes()) {
            vid.dec->setFrameTimes(ft);
            for (double s : *ft)
                times.push_back(delay + s);
        } else {
            const double fd = std::max(v->frameDuration(), 1e-3);
            for (double s = 0.0; s < l.mediaDuration(); s += fd)
                times.push_back(delay + s);
        }
        vid.dec->seekTo(std::max(0.0, start - delay));
        videos.push_back(std::move(vid));
    });
    if (!openError.empty() && videos.empty() && animations.empty() && total > 0.0)
        return fail(openError);
    if (range.frameRate > 0.0) {
        times.clear();
        for (long i = 0;; ++i) {
            const double t = start + static_cast<double>(i) / range.frameRate;
            if (t >= end - 1e-9 || i > 1000000)
                break;
            times.push_back(t);
        }
    }
    times.push_back(start);
    std::sort(times.begin(), times.end());
    std::vector<double> frames; // the frame times within [start, end), at least 1/50 s apart
    for (double t : times) {
        if (t < start - 1e-9 || (t >= end - 1e-9 && end > start))
            continue;
        if (frames.empty() || t - frames.back() >= 0.02 - 1e-9)
            frames.push_back(std::max(t, start));
    }
    if (frames.empty())
        frames.push_back(start);
    auto videoFrame = [&](Video& v, double t) -> std::shared_ptr<const Image> { // the frame showing at t
        const double local = std::max(0.0, t - v.delay);
        while (!v.ended) {
            if (!v.haveNext) {
                double pts = 0.0;
                if (v.dec->decodeNext(v.next, pts, -1e300, [](int w, int h) { return Image(w, h); }) != 1) {
                    v.ended = true;
                    break;
                }
                v.nextPts = pts;
                v.haveNext = true;
            }
            if (v.cur && v.nextPts > local + 1e-6)
                break;
            v.cur = std::make_shared<const Image>(std::move(v.next));
            v.next = Image();
            v.haveNext = false;
        }
        return v.cur;
    };
    detail::RenderParams p;
    p.factor = 1.0;
    p.nearest = true;
    p.drawBackground = false;
    // GIF has no color profile: its pictures go to sRGB; the other formats carry the document's profile
    const bool toSrgb = dynamic_cast<const GifSaveOptions*>(&options) != nullptr;
    const std::shared_ptr<const detail::ColorTransform> srgb =
        toSrgb ? detail::ColorTransform::create(document.colorProfile(), ColorProfile::srgb()) : nullptr;
    // animation frames processed once per frame of the source (not per output frame)
    // (keyed by the source frame, which the entry keeps alive: decoded on demand, its address stays unique)
    std::map<std::pair<const Layer*, const Image*>, std::pair<std::shared_ptr<const Image>, std::shared_ptr<const Image>>> animCache;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const double t = frames[i], next = i + 1 < frames.size() ? frames[i + 1] : (end > t + 1e-9 ? end : t + 0.1); // (a still: 0.1 s)
        std::map<const Layer*, std::shared_ptr<const Image>> subst;
        for (const Layer* l : animations) {
            const double local = std::clamp(t - detail::LayerAccess::delay(*l), 0.0, l->mediaDuration());
            const std::shared_ptr<const Image> a = detail::LayerAccess::media(*l)->frameAt(local);
            if (!a)
                continue;
            auto& slot = animCache[{l, a.get()}];
            if (!slot.second) {
                auto img = std::make_shared<Image>();
                detail::LayerAccess::processFrame(*l, *a, *img, options.withAdjustments, 0, nullptr, nullptr);
                slot = {a, std::move(img)};
                for (auto it = animCache.begin(); it != animCache.end();) // (only the current frame per layer stays)
                    it = it->first.first == l && it->first.second != a.get() ? animCache.erase(it) : std::next(it);
            }
            subst[l] = animCache[{l, a.get()}].second;
        }
        for (Video& v : videos) {
            const std::shared_ptr<const Image> before = v.cur;
            std::shared_ptr<const Image> raw = videoFrame(v, t);
            if (!raw)
                continue;
            if (raw != before || !v.shown) { // a new frame: adjusted along the others
                auto img = std::make_shared<Image>();
                detail::LayerAccess::processFrame(*v.layer, *raw, *img, options.withAdjustments, v.frame++, v.hasPrev ? &v.prev : nullptr, &v.state);
                std::swap(v.prev, v.state);
                v.hasPrev = true;
                v.shown = std::move(img);
            }
            subst[v.layer] = v.shown;
        }
        ProgramBuilder builder(1.0, true, content);
        if (!options.withAdjustments)
            builder.withoutAdjustments();
        const detail::RenderProgram prog = builder
                                               .withSubstitute(
                                                   [&](const Layer& l) -> std::shared_ptr<const Image> {
                                                       const auto it = subst.find(&l);
                                                       return it == subst.end() ? nullptr : it->second;
                                                   },
                                                   true)
                                               .build(layers);
        Image img(content.width, content.height);
        detail::renderProgram(prog, content, p, {img.data(), img.width(), img.height(), img.stride()});
        if (srgb)
            srgb->apply(img);
        else
            d_->tagWithDocumentProfile(img);
        img.setExif(document.exif());
        const int ms = static_cast<int>(std::llround(next * 1000.0) - std::llround(t * 1000.0));
        if (!writer->addFrame(img, ms, error))
            return false;
    }
    return writer->finish(error);
}
bool LoupeMediaBox::save(const std::string& path, const ISaveOptions& options, std::string* error) const {
    const Image img = composite(options.withAdjustments);
    if (img.isNull()) {
        if (error)
            *error = "nothing to save: no visible layer with an image";
        return false;
    }
    return options.save(img, path, error);
}

bool LoupeMediaBox::save(const std::string& path, std::string* error) const {
    const std::unique_ptr<ISaveOptions> options = ISaveOptions::forPath(path);
    if (!options) {
        if (error)
            *error = "unknown file extension (supported: .png, .bmp, .jpg, .gif, .tif, .webp, .tga, .ico, .pnm, .qoi): " + path;
        return false;
    }
    return save(path, *options, error);
}

} // namespace lmb
