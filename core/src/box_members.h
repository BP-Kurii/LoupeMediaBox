#pragma once

// The storage of LoupeMediaBox's public members (sub-objects, properties, events). The box
// itself holds only references to them plus reserved slots, so its size never changes within
// a major version. A new member goes into the box (a reference, taking a reserved slot) and
// into LMB_BOX_MEMBERS, in the same order; the compiler catches a missing one either way.

#include <type_traits>

#include "lmb/loupe_media_box.h"

#define LMB_BOX_MEMBERS(X) \
    X(zoom) \
    X(layers) \
    X(controlPanel) \
    X(markers) \
    X(sync) \
    X(minimap) \
    X(hotkeys) \
    X(docks) \
    X(document) \
    X(editing) \
    X(overlays) \
    X(backgroundColor) \
    X(transparencyBackground) \
    X(transparencyColor) \
    X(checkerColor1) \
    X(checkerColor2) \
    X(checkerSize) \
    X(showMessages) \
    X(fullscreen) \
    X(allowFullscreen) \
    X(fullscreenScreen) \
    X(hardwareDecoding) \
    X(doubleClickAction) \
    X(fullscreenHideCursor) \
    X(fullscreenMenuOnAlt) \
    X(partialRendering) \
    X(onUpdateRequest) \
    X(onZoomChange) \
    X(onPan) \
    X(onCursorChange) \
    X(onMouseMove) \
    X(onLayerAdd) \
    X(onLayerRemove) \
    X(onLayerReorder) \
    X(onLayerVisibilityChange) \
    X(onLayerStyleChange) \
    X(onLayerAdjustmentChange) \
    X(onLayerTransformChange) \
    X(onLayerPixelsChange) \
    X(onEditPress) \
    X(onEditMove) \
    X(onEditRelease) \
    X(onEditHover) \
    X(onEditLeave) \
    X(onDoubleClick) \
    X(onEditKey) \
    X(onEditText) \
    X(onDrawOverlay) \
    X(onLayerRotationChange) \
    X(onMediaLoaded) \
    X(onMediaError) \
    X(onBeforeZoomChange) \
    X(onBeforePan) \
    X(onBeforeLayerRemove) \
    X(onBeforeLayerReorder) \
    X(onBeforeLayerVisibilityChange) \
    X(onBeforeMediaLoad) \
    X(onPlay) \
    X(onPause) \
    X(onTimeSkip) \
    X(onFrameSkip) \
    X(onTimeUpdate) \
    X(onMediaEnd) \
    X(onRepeat) \
    X(onDurationChange) \
    X(onVolumeChange) \
    X(onMuteChange) \
    X(onSpeedChange) \
    X(onRepeatChange) \
    X(onTimeRangeEnter) \
    X(onTimeRangeLeave) \
    X(onTimeRangesChange) \
    X(onTimeRangeSelect) \
    X(onTickRequest) \
    X(onBeforePlay) \
    X(onBeforePause) \
    X(onBeforeTimeSkip) \
    X(onBeforeFrameSkip) \
    X(onFullscreenChange) \
    X(onFullscreenMenuRequest) \
    X(onBeforeFullscreenChange) \
    X(onFullscreenScreenChange) \
    X(onControlPanelVisibilityChange) \
    X(onMinimapVisibilityChange) \
    X(onHotkey) \
    X(onDockGeometryChange) \
    X(onDockVisibilityChange) \
    X(onBeforeDockShow) \
    X(onStillEnhanced) \
    X(onBeforeStillEnhance) \
    X(onStillEnhance) \
    X(onDocumentSizeChange) \
    X(onStillEnhancingChange) \
    X(onBeforeHotkey) \
    X(onMarkerAdd) \
    X(onMarkerRemove) \
    X(onMarkerMove) \
    X(onBeforeMarkerAdd) \
    X(onBeforeMarkerRemove) \
    X(onBeforeMarkerMove)

namespace lmb::detail {

struct BoxMembers {
#define LMB_BOX_MEMBER(name) std::remove_reference_t<decltype(LoupeMediaBox::name)> name;
    LMB_BOX_MEMBERS(LMB_BOX_MEMBER)
#undef LMB_BOX_MEMBER

    explicit BoxMembers(BoxImpl& d);
    BoxMembers(const BoxMembers&) = delete;
    BoxMembers& operator=(const BoxMembers&) = delete;
};

} // namespace lmb::detail
