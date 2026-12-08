// The media timeline behind box.controlPanel (Phase 4).
//
// Timeline time T runs from 0 to the duration = max(delay + media duration).
// A media layer shows its frame for T - delay, clamped to the media: before
// its delay the first frame, after its end the last one.
//
// Time ranges are played in list order; at the end of a range playback jumps
// to the start of the next one; after the last range it stops (or, with
// repeat, starts the first one again).

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>

#include "box_impl.h"
#include "hover_preview.h"
#include "panel/panel_view.h"
#include "media.h"
#include "media/audio_engine.h"

namespace lmb {

namespace detail {

namespace {
template <typename F>
void forEachMedia(Layers& layers, F&& f) {
    for (std::size_t i = 0; i < layers.count(); ++i) {
        Layer& l = layers[i];
        if (l.isGroup())
            forEachMedia(l.children(), f);
        else if (l.isMedia())
            f(l);
    }
}
constexpr double kEpsilon = 1e-9;
} // namespace

double BoxImpl::now() const {
    if (clock)
        return clock();
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void BoxImpl::setHardwareDecoding(HardwareDecoding mode) {
    if (mode == hardwareDecoding)
        return;
    hardwareDecoding = mode;
    forEachMedia(box.layers, [&](Layer& l) { LayerAccess::media(l)->setHardwareDecoding(mode); });
}

void BoxImpl::updateDuration() {
    double d = 0;
    forEachMedia(box.layers, [&](Layer& l) { d = std::max(d, LayerAccess::delay(l) + l.mediaDuration()); });
    if (d == playback.duration)
        return;
    playback.duration = d;
    if (playback.time > d)
        setTime(d);
    if (d == 0 && playback.playing)
        pause();
    box.onDurationChange.notify(d);
    panelRefresh(); // appears / disappears with media
}

void BoxImpl::showTime() {
    bool changed = false;
    forEachMedia(box.layers, [&](Layer& l) { changed = LayerAccess::showMediaFrame(l, playback.time - LayerAccess::delay(l)) || changed; });
    if (changed)
        requestUpdate();
    ui().timeChanged();
    if (!playback.playing && mediaPending())
        box.onTickRequest.notify(); // keep ticking until the decoded frame arrives
}

void BoxImpl::syncAudio() {
    std::vector<AudioEngine::Track> tracks;
    forEachMedia(box.layers, [&](Layer& l) {
        if (auto a = LayerAccess::audio(l))
            tracks.push_back({std::move(a), LayerAccess::delay(l), static_cast<float>(LayerAccess::volume(l) / 100.0)});
    });
    if (playback.hasAudio != !tracks.empty()) {
        playback.hasAudio = !tracks.empty();
        panelSettingsChanged(); // mute / volume appear or disappear
    }
    if (tracks.empty() && !audio)
        return;
    if (!audio)
        audio = std::make_unique<AudioEngine>();
    audio->setTracks(std::move(tracks));
    pushAudioState();
}

void BoxImpl::pushAudioState() {
    if (audio)
        audio->setState(playback.playing, playback.time, playback.speed, playback.volume, playback.muted);
}

bool BoxImpl::mediaPending() const {
    bool pending = false;
    forEachMedia(const_cast<BoxImpl*>(this)->box.layers, [&](Layer& l) { pending = pending || LayerAccess::mediaPending(l); });
    return pending;
}

double BoxImpl::rangeStart(std::size_t i) const {
    const TimeRange& r = playback.ranges[i];
    return std::clamp(r.start.value_or(0.0), 0.0, playback.duration);
}

double BoxImpl::rangeEnd(std::size_t i) const {
    const TimeRange& r = playback.ranges[i];
    return std::clamp(r.end.value_or(playback.duration), rangeStart(i), playback.duration);
}

int BoxImpl::rangeContaining(double t) const {
    if (soloRange()) {
        const auto s = static_cast<std::size_t>(playback.selectedRange);
        return t >= rangeStart(s) - kEpsilon && t < rangeEnd(s) - kEpsilon ? playback.selectedRange : -1;
    }
    for (std::size_t i = 0; i < playback.ranges.size(); ++i)
        if (t >= rangeStart(i) - kEpsilon && t < rangeEnd(i) - kEpsilon)
            return static_cast<int>(i);
    return -1;
}

void BoxImpl::setTime(double t) {
    playback.time = std::clamp(std::isfinite(t) ? t : 0.0, 0.0, playback.duration);
    showTime();
    pushAudioState();
}

bool BoxImpl::seek(double t) {
    if (!std::isfinite(t))
        return false;
    t = std::clamp(t, 0.0, playback.duration);
    const double from = playback.time;
    Cancelable cancel;
    box.onBeforeTimeSkip.notify(from, t, cancel);
    if (cancel.canceled())
        return false;
    setTime(t);
    if (rangesActive())
        playback.activeRange = rangeContaining(playback.time);
    playback.lastTick = now();
    box.onTimeSkip.notify(from, playback.time);
    box.onTimeUpdate.notify(playback.time);
    return true;
}

bool BoxImpl::play() {
    if (playback.duration <= 0)
        return false;
    if (playback.playing)
        return true;
    Cancelable cancel;
    box.onBeforePlay.notify(cancel);
    if (cancel.canceled())
        return false;
    // where to start: inside a time range, or at the beginning when at the end
    if (rangesActive()) {
        playback.activeRange = rangeContaining(playback.time);
        if (playback.activeRange < 0) {
            playback.activeRange = static_cast<int>(firstRange());
            setTime(rangeStart(firstRange()));
        }
        box.onTimeRangeEnter.notify(static_cast<std::size_t>(playback.activeRange));
    } else if (playback.time >= playback.duration - kEpsilon) {
        setTime(0);
    }
    playback.playing = true;
    playback.lastTick = now();
    updateDeepRequests(); // playing: 8 bits
    pushAudioState();
    box.onPlay.notify();
    box.onTimeUpdate.notify(playback.time);
    box.onTickRequest.notify();
    return true;
}

bool BoxImpl::pause() {
    if (!playback.playing)
        return true;
    Cancelable cancel;
    box.onBeforePause.notify(cancel);
    if (cancel.canceled())
        return false;
    playback.playing = false;
    updateDeepRequests(); // paused: the shown frame in 16 bits where the adjustments use them
    pushAudioState();
    box.onPause.notify();
    box.onTickRequest.notify(); // (the frame is decoded again)
    return true;
}

void BoxImpl::stop() {
    if (!pause())
        return;
    seek(rangesActive() ? rangeStart(firstRange()) : 0.0);
}

void BoxImpl::stepFrame(int direction) {
    if (playback.duration <= 0 || !pause())
        return;
    // the nearest frame boundary of any media layer in that direction
    double target = -1;
    forEachMedia(box.layers, [&](Layer& l) {
        const double delay = LayerAccess::delay(l);
        const double local = std::clamp(playback.time - delay, 0.0, l.mediaDuration());
        double t;
        if (direction > 0) {
            t = playback.time < delay - kEpsilon ? delay : LayerAccess::nextFrameTime(l, local) + delay;
            if (t > playback.time + kEpsilon && (target < 0 || t < target))
                target = t;
        } else {
            t = LayerAccess::prevFrameTime(l, local) + delay;
            if (LayerAccess::prevFrameTime(l, local) >= 0 && t < playback.time - kEpsilon && t > target)
                target = t;
        }
    });
    if (target < 0 || target > playback.duration)
        return;
    Cancelable cancel;
    box.onBeforeFrameSkip.notify(direction, cancel);
    if (cancel.canceled())
        return;
    setTime(target);
    if (rangesActive())
        playback.activeRange = rangeContaining(playback.time);
    box.onFrameSkip.notify(direction);
    box.onTimeUpdate.notify(playback.time);
}

void BoxImpl::updateDeepRequests() {
    const bool playing = playback.playing;
    forEachMedia(box.layers, [&](Layer& l) {
        LayerAccess::updateDeepRequest(l);
        LayerAccess::updateFrameLevel(l, playing);
    });
}

namespace {
template <typename F>
bool anyLayer(const Layers& layers, F&& f) {
    bool any = false;
    for (std::size_t i = 0; i < layers.count(); ++i) { // (every layer: arrival flags are cleared on the way)
        const Layer& l = layers[i];
        any = (l.isGroup() ? anyLayer(l.children(), f) : f(l)) || any;
    }
    return any;
}
} // namespace

bool BoxImpl::rastersPending() const { return anyLayer(box.layers, [](const Layer& l) { return LayerAccess::rasterPending(l); }); }
bool BoxImpl::rastersArrived() const { return anyLayer(box.layers, [](const Layer& l) { return LayerAccess::rasterArrived(l); }); }

void BoxImpl::tick() {
    updateDeepRequests(); // (cheap; the playback may have ended by itself)
    if (rastersArrived())
        requestUpdate(); // a sharper raster of a zoomed EPS/PDF/SVG
    if (overlaysChanged())
        requestUpdate(); // (marching ants, a caret blinked)
    updateCursorHiding();
    if (hoverPreview && hoverPreview->serial() != hoverPreviewSeen) { // a preview frame arrived: draw it
        hoverPreviewSeen = hoverPreview->serial();
        requestUpdate();
    }
    panelRefresh(); // fade, auto hide
    updateDocks();   // slide in / out
    if (!playback.playing) {
        showTime(); // frames still decoding after a seek
        updateStill(); // paused: enhanced still frames
        return;
    }
    if (!still.jobs.empty())
        updateStill(); // (cancels them)
    const double t = now();
    const double dt = std::max(0.0, t - playback.lastTick) * playback.speed;
    playback.lastTick = t;
    advance(dt);
}

void BoxImpl::advance(double dt) {
    if (rangesActive()) { // only empty ranges: nothing to play
        bool any = false;
        for (std::size_t i = 0; i < playback.ranges.size() && !any; ++i)
            any = (!soloRange() || static_cast<int>(i) == playback.selectedRange) && rangeEnd(i) - rangeStart(i) > kEpsilon;
        if (!any) {
            playback.playing = false;
            pushAudioState();
            box.onMediaEnd.notify();
            return;
        }
    }
    double t = playback.time + dt;
    for (int guard = 0; guard < 1000 && playback.playing; ++guard) {
        if (rangesActive()) {
            if (playback.activeRange < 0 || playback.activeRange >= static_cast<int>(playback.ranges.size()) ||
                (soloRange() && playback.activeRange != playback.selectedRange))
                playback.activeRange = static_cast<int>(firstRange());
            const auto a = static_cast<std::size_t>(playback.activeRange);
            const double end = rangeEnd(a);
            if (t < end - kEpsilon)
                break;
            box.onTimeRangeLeave.notify(a);
            std::size_t next = soloRange() ? playback.ranges.size() : a + 1; // (solo: the end, or around again)
            if (next >= playback.ranges.size()) {
                if (!playback.repeat) {
                    setTime(end);
                    playback.playing = false;
                    pushAudioState();
                    box.onTimeUpdate.notify(playback.time);
                    box.onMediaEnd.notify();
                    return;
                }
                next = firstRange();
                box.onRepeat.notify();
            }
            playback.activeRange = static_cast<int>(next);
            box.onTimeRangeEnter.notify(next);
            t = rangeStart(next) + (t - end); // the overflow continues in the next range
        } else {
            if (t < playback.duration)
                break;
            if (!playback.repeat) {
                setTime(playback.duration);
                playback.playing = false;
                pushAudioState();
                box.onTimeUpdate.notify(playback.time);
                box.onMediaEnd.notify();
                return;
            }
            t = playback.duration > 0 ? std::fmod(t, playback.duration) : 0.0;
            box.onRepeat.notify();
        }
    }
    setTime(t);
    box.onTimeUpdate.notify(playback.time);
}

void BoxImpl::mediaLoaded(Layer& layer) {
    updateDuration();
    LayerAccess::showMediaFrame(layer, playback.time - LayerAccess::delay(layer));
    if (playback.autoPlay)
        play();
    else if (stillPending())
        box.onTickRequest.notify(); // the paused first frame gets enhanced
}

} // namespace detail

// ---- ControlPanel ------------------------------------------------------------

ControlPanel::ControlPanel(detail::BoxImpl& d)
    : currentTime([this]() -> const double& { return d_.playback.time; }, [this](const double& v) { d_.seek(v); }),
      volume([this]() -> const double& { return d_.playback.volume; },
             [this](const double& v) {
                 if (!std::isfinite(v))
                     return;
                 const double c = std::clamp(v, 0.0, 100.0);
                 if (c == d_.playback.volume)
                     return;
                 d_.playback.volume = c;
                 d_.pushAudioState();
                 d_.box.onVolumeChange.notify(c);
             }),
      muted([this]() -> const bool& { return d_.playback.muted; },
            [this](const bool& v) {
                if (v == d_.playback.muted)
                    return;
                d_.playback.muted = v;
                d_.pushAudioState();
                d_.box.onMuteChange.notify(v);
            }),
      speed([this]() -> const double& { return d_.playback.speed; },
            [this](const double& v) {
                if (!std::isfinite(v))
                    return;
                const double c = std::clamp(v, 0.1, 5.0);
                if (c == d_.playback.speed)
                    return;
                d_.tick(); // time so far at the old speed
                d_.playback.speed = c;
                d_.pushAudioState();
                d_.box.onSpeedChange.notify(c);
            }),
      repeat([this]() -> const bool& { return d_.playback.repeat; },
             [this](const bool& v) {
                 if (v == d_.playback.repeat)
                     return;
                 d_.playback.repeat = v;
                 d_.box.onRepeatChange.notify(v);
             }),
      autoPlay([this]() -> const bool& { return d_.playback.autoPlay; }, [this](const bool& v) { d_.playback.autoPlay = v; }),
      stillEnhancement([this]() -> const bool& { return d_.still.enabled; }, [this](const bool& v) { d_.setStillEnhancement(v); }),
      stillEnhancementRadius([this]() -> const int& { return d_.still.radius; },
                             [this](const int& v) {
                                 const int r = std::clamp(v, 0, 8);
                                 if (r == d_.still.radius)
                                     return;
                                 d_.still.radius = r;
                                 d_.cancelStillJobs(); // again with the new radius
                                 bool changed = false;
                                 detail::forEachMedia(d_.box.layers, [&](Layer& l) {
                                     changed = changed || l.isStillEnhanced();
                                     detail::LayerAccess::restoreStillFrame(l);
                                 });
                                 if (changed)
                                     d_.requestUpdate();
                                 d_.box.onTickRequest.notify();
                             }),
      timeRangesEnabled([this]() -> const bool& { return d_.playback.rangesEnabled; },
                        [this](const bool& v) {
                            if (v == d_.playback.rangesEnabled)
                                return;
                            d_.playback.rangesEnabled = v;
                            d_.playback.activeRange = d_.rangesActive() ? d_.rangeContaining(d_.playback.time) : -1;
                            d_.box.onTimeRangesChange.notify();
                        }),
      selectedTimeRange([this]() -> const int& { return d_.playback.selectedRange; }, [this](const int& v) { d_.selectRange(v); }),
      playSelectedTimeRangeOnly([this]() -> const bool& { return d_.playback.selectedOnly; },
                                [this](const bool& v) {
                                    if (v == d_.playback.selectedOnly)
                                        return;
                                    d_.playback.selectedOnly = v;
                                    if (d_.rangesActive())
                                        d_.playback.activeRange = d_.rangeContaining(d_.playback.time);
                                    d_.panelRefresh();
                                    d_.requestUpdate();
                                }),
      enabled([this]() -> const bool& { return d_.panel->enabled; },
              [this](const bool& v) {
                  if (v == d_.panel->enabled)
                      return;
                  d_.panel->enabled = v;
                  d_.panelSettingsChanged();
              }),
      opacity([this]() -> const double& { return d_.panel->opacity; },
              [this](const double& v) {
                  if (!std::isfinite(v) || std::clamp(v, 0.0, 1.0) == d_.panel->opacity)
                      return;
                  d_.panel->opacity = v;
                  d_.panelSettingsChanged();
              }),
      autoHide([this]() -> const bool& { return d_.panel->autoHide; },
               [this](const bool& v) {
                   if (v == d_.panel->autoHide)
                       return;
                   d_.panel->autoHide = v;
                   d_.panelSettingsChanged();
               }),
      autoHideDelay([this]() -> const double& { return d_.panel->autoHideDelay; },
                    [this](const double& v) {
                        if (!std::isfinite(v))
                            return;
                        d_.panel->autoHideDelay = v;
                        d_.panelSettingsChanged();
                    }),
      allowSeek([this]() -> const bool& { return d_.panel->allowSeek; },
          [this](const bool& v) {
              if (v == d_.panel->allowSeek)
                  return;
              d_.panel->allowSeek = v;
              d_.panelSettingsChanged();
          }),
      allowFrameStep([this]() -> const bool& { return d_.panel->allowFrameStep; },
          [this](const bool& v) {
              if (v == d_.panel->allowFrameStep)
                  return;
              d_.panel->allowFrameStep = v;
              d_.panelSettingsChanged();
          }),
      allowSpeedChange([this]() -> const bool& { return d_.panel->allowSpeedChange; },
          [this](const bool& v) {
              if (v == d_.panel->allowSpeedChange)
                  return;
              d_.panel->allowSpeedChange = v;
              d_.panelSettingsChanged();
          }),
      allowVolumeChange([this]() -> const bool& { return d_.panel->allowVolumeChange; },
          [this](const bool& v) {
              if (v == d_.panel->allowVolumeChange)
                  return;
              d_.panel->allowVolumeChange = v;
              d_.panelSettingsChanged();
          }),
      allowRepeatChange([this]() -> const bool& { return d_.panel->allowRepeatChange; },
          [this](const bool& v) {
              if (v == d_.panel->allowRepeatChange)
                  return;
              d_.panel->allowRepeatChange = v;
              d_.panelSettingsChanged();
          }),
      allowTimeRangeEdit([this]() -> const bool& { return d_.panel->allowTimeRangeEdit; },
          [this](const bool& v) {
              if (v == d_.panel->allowTimeRangeEdit)
                  return;
              d_.panel->allowTimeRangeEdit = v;
              d_.panelSettingsChanged();
          }),
      hoverPreview([this]() -> const bool& { return d_.panel->hoverPreview; },
          [this](const bool& v) {
              if (v == d_.panel->hoverPreview)
                  return;
              d_.panel->hoverPreview = v;
              d_.panelSettingsChanged();
          }),
      hoverPreviewWidth([this]() -> const double& { return d_.panel->hoverPreviewWidth; },
          [this](const double& v) {
              if (!std::isfinite(v) || std::clamp(v, 48.0, 480.0) == d_.panel->hoverPreviewWidth)
                  return;
              d_.panel->hoverPreviewWidth = std::clamp(v, 48.0, 480.0);
              d_.panelSettingsChanged();
          }),
      hoverPreviewExact([this]() -> const bool& { return d_.panel->hoverPreviewExact; },
          [this](const bool& v) {
              if (v == d_.panel->hoverPreviewExact)
                  return;
              d_.panel->hoverPreviewExact = v;
              d_.panelSettingsChanged();
          }),
      d_(d) {}

bool ControlPanel::isShown() const { return d_.ui().shown(); }

void ControlPanel::setImplementation(std::shared_ptr<IControlPanel> panel) {
    if (panel == d_.customPanel)
        return;
    IControlPanel& old = d_.ui();
    old.focusOut();
    old.mouseLeave();
    if (d_.customPanel)
        d_.customPanel->detach();
    d_.customPanel = std::move(panel);
    if (d_.customPanel)
        d_.customPanel->attach(d_.box);
    d_.panelSettingsChanged();
    d_.panelRefresh();
    d_.requestUpdate();
    d_.box.onTickRequest.notify(); // (a fade may start)
}
std::shared_ptr<IControlPanel> ControlPanel::implementation() const { return d_.customPanel; }
IControlPanel& ControlPanel::current() const { return d_.ui(); }
bool ControlPanel::hasAudio() const { return d_.playback.hasAudio; }

void ControlPanel::play() { d_.play(); }
void ControlPanel::pause() { d_.pause(); }
void ControlPanel::togglePlay() {
    if (d_.playback.playing)
        d_.pause();
    else
        d_.play();
}
void ControlPanel::stop() { d_.stop(); }
void ControlPanel::nextFrame() { d_.stepFrame(+1); }
void ControlPanel::prevFrame() { d_.stepFrame(-1); }
bool ControlPanel::isPlaying() const { return d_.playback.playing; }
bool ControlPanel::isStillEnhancing() const { return d_.still.busy; }
bool ControlPanel::provideStill(std::uint64_t id, Image still) { return d_.provideStill(id, std::move(still), false); }
bool ControlPanel::provideStillInput(std::uint64_t id, Image input) { return d_.provideStill(id, std::move(input), true); }
double ControlPanel::duration() const { return d_.playback.duration; }

namespace {
std::optional<double> clean(std::optional<double> v) {
    if (v && (!std::isfinite(*v) || *v < 0))
        return std::nullopt;
    return v;
}
} // namespace

std::size_t ControlPanel::addTimeRange(std::optional<double> start, std::optional<double> end) {
    d_.playback.ranges.push_back({clean(start), clean(end)});
    d_.box.onTimeRangesChange.notify();
    return d_.playback.ranges.size() - 1;
}

bool ControlPanel::removeTimeRange(std::size_t index) {
    if (index >= d_.playback.ranges.size())
        return false;
    d_.playback.ranges.erase(d_.playback.ranges.begin() + static_cast<std::ptrdiff_t>(index));
    const int sel = d_.playback.selectedRange;
    if (sel == static_cast<int>(index))
        d_.selectRange(-1);
    else if (sel > static_cast<int>(index))
        d_.selectRange(sel - 1); // (the same range, one place down)
    d_.playback.activeRange = d_.rangesActive() ? d_.rangeContaining(d_.playback.time) : -1;
    d_.box.onTimeRangesChange.notify();
    return true;
}

void ControlPanel::clearTimeRanges() {
    if (d_.playback.ranges.empty())
        return;
    d_.playback.ranges.clear();
    d_.playback.activeRange = -1;
    d_.selectRange(-1);
    d_.box.onTimeRangesChange.notify();
}

std::size_t ControlPanel::timeRangeCount() const { return d_.playback.ranges.size(); }

void detail::BoxImpl::selectRange(int index) {
    if (index < -1 || index >= static_cast<int>(playback.ranges.size()))
        index = -1;
    if (index == playback.selectedRange)
        return;
    playback.selectedRange = index;
    if (rangesActive())
        playback.activeRange = rangeContaining(playback.time); // (solo: another range plays)
    box.onTimeRangeSelect.notify(index);
    panelRefresh();
    requestUpdate();
}

std::size_t ControlPanel::markTimeRangeStart() {
    const std::size_t i = addTimeRange(d_.playback.time, std::nullopt);
    timeRangesEnabled = true;
    d_.selectRange(static_cast<int>(i));
    return i;
}

std::size_t ControlPanel::markTimeRangeEnd() {
    const double t = d_.playback.time;
    const int sel = d_.playback.selectedRange;
    if (sel < 0) {
        const std::size_t i = addTimeRange(std::nullopt, t);
        timeRangesEnabled = true;
        d_.selectRange(static_cast<int>(i));
        return i;
    }
    const auto i = static_cast<std::size_t>(sel);
    const double start = d_.rangeStart(i);
    if (t < start) // before the start: the range runs from here to its old start
        setTimeRange(i, {t, start});
    else
        setTimeRangeEnd(i, t);
    return i;
}

namespace {
// the ranges ordered by start (then index)
std::vector<std::size_t> rangesByStart(const detail::BoxImpl& d) {
    std::vector<std::size_t> order(d.playback.ranges.size());
    for (std::size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return d.rangeStart(a) < d.rangeStart(b); });
    return order;
}
bool stepRange(detail::BoxImpl& d, int direction) {
    const std::vector<std::size_t> order = rangesByStart(d);
    if (order.empty())
        return false;
    const int n = static_cast<int>(order.size());
    int pos = -1;
    for (int k = 0; k < n; ++k)
        if (static_cast<int>(order[static_cast<std::size_t>(k)]) == d.playback.selectedRange)
            pos = k;
    if (pos < 0) { // nothing selected: the next / previous one from the current time
        const double t = d.playback.time;
        pos = direction > 0 ? 0 : n - 1;
        for (int k = 0; k < n; ++k) {
            const int j = direction > 0 ? k : n - 1 - k;
            const double s = d.rangeStart(order[static_cast<std::size_t>(j)]);
            if (direction > 0 ? s > t + 1e-6 : s < t - 1e-6) {
                pos = j;
                break;
            }
        }
    } else {
        pos = ((pos + direction) % n + n) % n;
    }
    const std::size_t i = order[static_cast<std::size_t>(pos)];
    d.selectRange(static_cast<int>(i));
    d.seek(d.rangeStart(i));
    return true;
}
} // namespace

bool ControlPanel::selectNextTimeRange() { return stepRange(d_, 1); }
bool ControlPanel::selectPrevTimeRange() { return stepRange(d_, -1); }

bool ControlPanel::removeSelectedTimeRange() {
    const int sel = d_.playback.selectedRange;
    return sel >= 0 && removeTimeRange(static_cast<std::size_t>(sel));
}

TimeRange ControlPanel::timeRange(std::size_t index) const {
    if (index >= d_.playback.ranges.size())
        throw std::out_of_range("time range index out of range");
    return d_.playback.ranges[index];
}

void ControlPanel::setTimeRange(std::size_t index, TimeRange range) {
    if (index >= d_.playback.ranges.size())
        throw std::out_of_range("time range index out of range");
    d_.playback.ranges[index] = {clean(range.start), clean(range.end)};
    d_.box.onTimeRangesChange.notify();
}

void ControlPanel::setTimeRangeStart(std::size_t index, std::optional<double> start) {
    TimeRange r = timeRange(index);
    r.start = start;
    setTimeRange(index, r);
}

void ControlPanel::setTimeRangeEnd(std::size_t index, std::optional<double> end) {
    TimeRange r = timeRange(index);
    r.end = end;
    setTimeRange(index, r);
}

// ---- box -----------------------------------------------------------------------

void LoupeMediaBox::tick() { d_->tick(); }
bool LoupeMediaBox::needsTick() const {
    return d_->playback.playing || d_->mediaPending() || d_->ui().animating() || d_->stillPending() || d_->docksPending() || d_->rastersPending() ||
           (d_->hoverPreview && d_->hoverPreview->busy()) || d_->overlaysAnimating() ||
           (d_->fullscreen && d_->fullscreenHideCursor && d_->pointerInside && !d_->cursorHidden); // (until it hides)
}

} // namespace lmb
