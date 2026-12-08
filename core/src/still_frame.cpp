// Enhanced still frames while paused (controlPanel.stillEnhancement): per
// video layer one background job decodes the neighbor frames with its own
// software decoder and merges them (media/still_enhance.cpp). The main thread
// (tick) starts a job once the shown frame stayed for a moment, cancels it
// when the frame changes or playback starts, and installs the result when it
// still belongs to the shown frame.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

#include "adjust.h"
#include "box_impl.h"
#include "thread_name.h"
#include "image_access.h"
#include "media/ffmpeg_source.h"
#include "media/deblur.h"
#include "media/still_enhance.h"

namespace lmb {

namespace detail {

namespace {
constexpr double kSettleDelay = 0.12; // seconds the frame must stay before a job starts (frame stepping)
std::atomic<int> g_jobLagForTests{0};  // ms a job works before its first stop check (a slow 5.3K decode)

template <typename F>
void forEachVideo(Layers& layers, F&& f) {
    for (std::size_t i = 0; i < layers.count(); ++i) {
        Layer& l = layers[i];
        if (l.isGroup())
            forEachVideo(l.children(), f);
        else if (auto* src = dynamic_cast<FfmpegSource*>(LayerAccess::media(l)); src && src->hasVideo())
            f(l, *src);
    }
}

// What the job thread shares with the main thread (the thread is detached: it
// may outlive the box when it is destroyed mid-job, so it owns everything it uses).
struct Work {
    std::atomic<bool> stop{false};
    std::atomic<bool> done{false};
    Image result; // valid once done (null: failed / stopped)
    std::shared_ptr<DeepImage> deep; // its 16-bit version (with StillRequest::deep)
    int radius = 0;                  // the neighbors per side it used
};

// What the layer's adjustments ask of its still (nothing while they are disabled).
struct StillRequest {
    DeblurSettings deblur;
    bool repair = false;
    bool merge = true;  // (the host may leave out single steps: StillEnhanceEvent::cancel)
    bool deep = false; // the adjustments use 16 bits: the merge result in 16 bits too
    bool operator==(const StillRequest&) const = default;
};

// (whether a slot changed the picture)
std::uint64_t checksum(const Image& img) {
    std::uint64_t h = 1469598103934665603ull;
    for (int y = 0; y < img.height(); ++y) {
        const std::uint8_t* p = img.scanLine(y);
        for (int x = 0; x < img.width() * 4; x += 8) {
            std::uint64_t v = 0;
            std::memcpy(&v, p + x, static_cast<std::size_t>(std::min(8, img.width() * 4 - x)));
            h = (h ^ v) * 1099511628211ull;
        }
    }
    return h ^ static_cast<std::uint64_t>(img.width()) << 32 ^ static_cast<std::uint64_t>(img.height());
}

std::uint32_t stepsOf(const StillRequest& r) {
    std::uint32_t s = 0;
    if (r.merge)
        s |= enhanceStepBit(EnhanceStep::Merge);
    if (r.merge && r.repair)
        s |= enhanceStepBit(EnhanceStep::RepairBlocks);
    if (r.deblur.spatial > 0)
        s |= enhanceStepBit(EnhanceStep::Deblur);
    if (r.deblur.motion > 0)
        s |= enhanceStepBit(EnhanceStep::MotionDeblur);
    return s;
}

// The request with the steps the host left out
StillRequest withSteps(StillRequest r, std::uint32_t steps) {
    r.merge = (steps & enhanceStepBit(EnhanceStep::Merge)) != 0;
    r.repair = r.repair && r.merge && (steps & enhanceStepBit(EnhanceStep::RepairBlocks)) != 0;
    if (!(steps & enhanceStepBit(EnhanceStep::Deblur)))
        r.deblur.spatial = 0;
    if (!(steps & enhanceStepBit(EnhanceStep::MotionDeblur)))
        r.deblur.motion = 0;
    if (!r.merge)
        r.deep = false; // (no merge: no 16-bit result)
    return r;
}

StillRequest requestOf(const Layer& l) {
    StillRequest r;
    if (!l.adjustments.enabled)
        return r;
    const AdjustmentSettings a = l.adjustments.settings();
    r.deblur.spatial = a.deblur;
    r.deblur.radius = a.deblurRadius;
    r.deblur.motion = a.motionDeblur;
    r.deblur.shutter = a.motionDeblurShutter;
    r.repair = a.repairBlocks;
    r.deep = usesDeep(a);
    return r;
}

void runJob(std::shared_ptr<Work> work, std::string path, std::shared_ptr<const std::vector<double>> times, double frameDuration,
            double centerPts, int radius, StillRequest request, Image input) {
    setThreadName("lmb still");
    const DeblurSettings& deblur = request.deblur;
    struct Done {
        Work& w;
        ~Done() { w.done = true; }
    } done{*work};
    if (const int lag = g_jobLagForTests.load(); lag > 0)
        std::this_thread::sleep_for(std::chrono::milliseconds(lag)); // (tests: no stop check in here)
    VideoInfo info;
    std::string error;
    std::unique_ptr<VideoDecoder> dec = openVideoDecoder(path, info, error, HardwareDecoding::Off); // never the GPU
    if (!dec || !info.hasVideo || work->stop)
        return;
    if (times)
        dec->setFrameTimes(times);
    // the frames of +-r around centerPts (decoded again for a larger window)
    std::vector<Image> frames;
    std::vector<double> pts;
    std::size_t center = 0;
    const auto acquire = [](int w, int h) { return ImageAccess::padded(w, h, 256); };
    auto decodeWindow = [&](int r) {
        frames.clear();
        pts.clear();
        double start = centerPts - r * frameDuration, end = centerPts + r * frameDuration;
        if (times && !times->empty()) {
            const std::vector<double>& t = *times;
            const auto it = std::lower_bound(t.begin(), t.end(), centerPts - frameDuration * 0.5);
            const auto j = static_cast<std::ptrdiff_t>(it - t.begin());
            start = t[static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, j - r))];
            end = t[static_cast<std::size_t>(std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(t.size()) - 1, j + r))];
        }
        dec->seekTo(std::max(0.0, start));
        for (int guard = 0; guard < 4 * r + 8 && !work->stop; ++guard) {
            Image img;
            double p = 0;
            if (dec->decodeNext(img, p, start - frameDuration * 0.5, acquire) != 1)
                break;
            if (p > end + frameDuration * 0.5)
                break;
            frames.push_back(std::move(img));
            pts.push_back(p);
        }
        if (work->stop || frames.size() < 2)
            return false;
        center = 0;
        for (std::size_t i = 1; i < pts.size(); ++i)
            if (std::abs(pts[i] - centerPts) < std::abs(pts[center] - centerPts))
                center = i;
        if (std::abs(pts[center] - centerPts) > frameDuration * 0.5)
            return false; // the shown frame must be among them
        if (!input.isNull() && input.size() == frames[center].size())
            frames[center] = input; // (the host's picture in place of the shown frame: provideStillInput)
        return true;
    };
    // automatic (radius 0): +-3 first; noisy footage gets more neighbors (noise falls with
    // their number), as many as fit in the memory budget for the frames
    const bool automatic = radius <= 0;
    int r = automatic ? 3 : radius;
    if (!decodeWindow(r))
        return;
    const std::size_t frameBytes = static_cast<std::size_t>(frames[center].stride()) * static_cast<std::size_t>(frames[center].height()) + 256u;
    constexpr std::size_t kBudget = std::size_t{768} << 20;
    const int memoryRadius = std::clamp(static_cast<int>((kBudget / frameBytes - 1) / 2), 1, 8);
    if (automatic && memoryRadius < r) { // very large frames: fewer
        r = memoryRadius;
        if (!decodeWindow(r))
            return;
    }
    std::vector<const Image*> ptrs;
    for (const Image& f : frames)
        ptrs.push_back(&f);
    MotionField field;
    StillEnhanceOptions options;
    options.field = deblur.motion > 0 && request.merge ? &field : nullptr;
    options.repairBlocks = request.repair;
    auto deep = request.deep ? std::make_shared<DeepImage>() : nullptr;
    options.deep = deep.get();
    StillEnhanceStats stats;
    Image result = request.merge ? enhanceStill(ptrs, center, work->stop, &stats, options) : Image();
    if (work->stop)
        return;
    if (request.merge && automatic && !result.isNull()) {
        const int wanted = stats.noiseSigma > 4.0 ? 8 : stats.noiseSigma > 2.0 ? 5 : r;
        const int more = std::min(wanted, memoryRadius);
        if (more > r) { // noisy: again with the larger window
            r = more;
            result = Image();
            if (!decodeWindow(r))
                return;
            ptrs.clear();
            for (const Image& f : frames)
                ptrs.push_back(&f);
            result = enhanceStill(ptrs, center, work->stop, &stats, options);
            if (work->stop)
                return;
        }
    }
    work->radius = r;
    if (result.isNull())
        deep.reset();
    if (deblur.active()) {
        if (result.isNull()) // no neighbor fit: deblur the frame itself (spatially; no motion known)
            result = frames[center];
        const Image before = deep ? result : Image();
        if (!result.isNull() && !deblurStill(result, &field, deblur, work->stop))
            return;
        if (deep) // the deblurring's change into the 16-bit version too
            for (int y = 0; y < result.height(); ++y) {
                const std::uint8_t* a = before.scanLine(y);
                const std::uint8_t* b = result.scanLine(y);
                std::uint16_t* d = deep->row(y);
                for (int i = 0; i < result.width() * 4; ++i)
                    d[i] = static_cast<std::uint16_t>(std::clamp(static_cast<int>(d[i]) + (b[i] - a[i]) * 257, 0, 65535));
            }
    }
    work->deep = std::move(deep);
    work->result = std::move(result);
}
} // namespace

struct BoxImpl::StillState::Job {
    const Layer* layer = nullptr;
    long frame = -1;           // the layer's frame serial it is for
    double since = 0;          // when that frame became the shown one
    StillRequest request;      // what it was started with
    bool finished = false;     // done (installed or failed): nothing more for this frame
    std::shared_ptr<Work> work; // null until started
    std::uint64_t id = 0;      // StillEnhanceEvent::id (0: onBeforeStillEnhance not fired yet)
    bool hostOwned = false;    // onBeforeStillEnhance was cancelled: waiting for the host
    Image input;               // provideStillInput: the built-in enhancement works on this
    std::uint32_t steps = 0;   // the steps left after onBeforeStillEnhance
    StillRequest effective;    // the request without the steps the host left out
    ~Job() {
        if (work)
            work->stop = true;
    }
};

void setStillJobLagForTests(int ms) { g_jobLagForTests = ms; }

int BoxImpl::stillThreadsRunning() const {
    int n = 0;
    for (const auto* list : {&still.jobs, &still.retiring})
        for (const auto& job : *list)
            n += job->work && !job->work->done ? 1 : 0;
    return n;
}

void BoxImpl::reportStillBusy() {
    const bool busy = stillPending();
    if (busy == still.busy)
        return;
    still.busy = busy;
    box.onStillEnhancingChange.notify(busy);
}

void BoxImpl::cancelStillJobs() {
    for (const auto& job : still.jobs)
        if (job->work && !job->work->done) {
            job->work->stop = true;
            still.retiring.push_back(job);
        }
    still.jobs.clear();
}

void BoxImpl::updateStill() {
    auto& jobs = still.jobs;
    std::erase_if(still.retiring, [](const auto& j) { return j->work->done.load(); });
    if (!still.enabled || playback.playing) {
        cancelStillJobs();
        reportStillBusy();
        return;
    }
    // the host's stills handed over since the last tick
    std::vector<StillState::Provided> provided;
    if (still.anyProvided.exchange(false)) {
        std::lock_guard<std::mutex> lock(still.provideMutex);
        provided.swap(still.provided);
    }
    for (StillState::Provided& p : provided) {
        const auto it = std::find_if(jobs.begin(), jobs.end(), [&](const auto& j) { return j->id == p.id; });
        if (it == jobs.end())
            continue; // (another frame by now)
        StillState::Job& job = **it;
        Layer* l = videoLayer(job.layer);
        if (!l || job.frame != LayerAccess::mediaFrame(*l))
            continue;
        if (p.input) {
            if (job.hostOwned && !job.work) {
                job.input = std::move(p.image);
                job.hostOwned = false; // the built-in enhancement starts with it below
            }
            continue;
        }
        if (job.work && !job.work->done) { // (the built-in one, still running, is not needed any more)
            job.work->stop = true;
            still.retiring.push_back(*it);
            job.work = nullptr;
        }
        job.finished = true;
        job.hostOwned = false;
        LayerAccess::setStillFrame(*l, std::move(p.image), nullptr);
        requestUpdate();
        box.onStillEnhanced.notify(*l);
    }
    // keep one job per current video layer, for its shown frame
    std::vector<std::shared_ptr<StillState::Job>> keep;
    std::vector<std::shared_ptr<StillState::Job>> asking, made; // events to fire after the loop
    const double t = now();
    forEachVideo(box.layers, [&](Layer& l, FfmpegSource& src) {
        const long frame = LayerAccess::mediaFrame(l);
        auto it = std::find_if(jobs.begin(), jobs.end(), [&](const auto& j) { return j->layer == &l; });
        std::shared_ptr<StillState::Job> job = it == jobs.end() ? nullptr : *it;
        const StillRequest request = requestOf(l);
        if (job && job->frame == frame && !(job->request == request)) { // other deblurring / repair: the still again
            LayerAccess::restoreStillFrame(l);
            requestUpdate();
            job.reset();
        }
        if (!job || job->frame != frame) { // a new frame: start over (a running job for the old one stops)
            job = std::make_shared<StillState::Job>();
            job->layer = &l;
            job->frame = frame;
            job->since = t;
            job->request = request;
            if (l.isStillEnhanced()) // (enhanced, e.g. after re-enabling: nothing to do)
                job->finished = true;
        }
        keep.push_back(job);
        if (job->finished || LayerAccess::mediaPending(l) || l.image().isNull() || LayerAccess::frameLevel(l) > 0)
            return; // (a reduced frame: the full one is on its way)
        if (!job->work) {
            if (t - job->since < kSettleDelay || !still.retiring.empty()) // (cancelled ones still running out: wait)
                return;
            if (job->id == 0) { // the host may take over: onBeforeStillEnhance (fired after this loop)
                job->id = ++still.nextId;
                asking.push_back(job);
                return;
            }
            if (job->hostOwned)
                return; // the host makes it (provideStill / provideStillInput)
            StillRequest asked = job->effective;
            if (!job->input.isNull())
                asked.deep = false; // (the 16-bit copy would be of the original frame)
            job->work = std::make_shared<Work>();
            std::thread(runJob, job->work, src.path(), src.frameTimes(), src.frameDuration(), src.shownPts(), std::clamp(still.radius, 0, 8),
                        asked, std::move(job->input))
                .detach();
            job->input = Image();
            return;
        }
        if (!job->work->done)
            return;
        job->finished = true;
        if (!job->work->result.isNull() && job->work->result.size() == l.image().size())
            made.push_back(job); // (onStillEnhance, then shown: after this loop)
        else
            job->work.reset();
    });
    // jobs replaced (another frame) or of removed layers stop here; running ones run out as `retiring`
    for (const auto& job : jobs)
        if (std::find(keep.begin(), keep.end(), job) == keep.end() && job->work && !job->work->done) {
            job->work->stop = true;
            still.retiring.push_back(job);
        }
    jobs = std::move(keep);
    // the events last: slots may change the layers (each layer is looked up again)
    for (const auto& job : asking) {
        Layer* l = videoLayer(job->layer);
        if (!l || job->frame != LayerAccess::mediaFrame(*l) || !l->image().size().width)
            continue;
        const auto* src = dynamic_cast<FfmpegSource*>(LayerAccess::media(*l));
        StillEnhanceEvent ev;
        ev.id = job->id;
        ev.layer = l;
        ev.time = src ? src->shownPts() : 0.0;
        ev.source = &l->image();
        ev.visibleRegion = visibleFrameRegion(*l);
        const std::uint32_t filters = LayerAccess::filterSteps(*l);
        ev.steps = stepsOf(job->request) | filters;
        const std::uint32_t offered = ev.steps;
        Cancelable cancel;
        box.onBeforeStillEnhance.notify(ev, cancel);
        l = videoLayer(job->layer); // (a slot may have removed it)
        if (!l)
            continue;
        const bool all = cancel.canceled() || ev.allCanceled;
        const std::uint32_t kept = all ? 0u : ev.steps & offered;
        LayerAccess::skipFilters(*l, filters & ~kept); // (for this frame only)
        if (all) {
            job->hostOwned = true; // the host makes the still (provideStill / provideStillInput)
            continue;
        }
        job->effective = withSteps(job->request, kept); // (job->request stays: it detects settings changes)
        job->steps = kept;
        if (!stepsOf(job->effective)) // nothing built-in left to do
            job->finished = true;
        requestUpdate();
    }
    for (const auto& job : made) {
        Layer* l = videoLayer(job->layer);
        if (!l || !job->work || job->frame != LayerAccess::mediaFrame(*l)) {
            job->work.reset();
            continue;
        }
        const auto* src = dynamic_cast<FfmpegSource*>(LayerAccess::media(*l));
        StillEnhanceEvent ev;
        ev.id = job->id;
        ev.layer = l;
        ev.time = src ? src->shownPts() : 0.0;
        ev.source = &l->image();
        ev.visibleRegion = visibleFrameRegion(*l);
        ev.result = &job->work->result;
        ev.steps = job->steps;
        const std::uint64_t before = checksum(job->work->result);
        box.onStillEnhance.notify(ev);
        l = videoLayer(job->layer); // (a slot may have removed it)
        if (l && job->work && job->frame == LayerAccess::mediaFrame(*l) && job->work->result.size() == l->image().size()) {
            still.lastRadius = job->work->radius;
            // (a slot that changed the picture: the 16-bit copy is of the built-in result; the adjustments then use the 8-bit picture)
            std::shared_ptr<DeepImage> deep = std::move(job->work->deep);
            if (deep && checksum(job->work->result) != before)
                deep.reset();
            LayerAccess::setStillFrame(*l, std::move(job->work->result), std::move(deep));
            requestUpdate();
            box.onStillEnhanced.notify(*l);
        }
        if (job->work)
            job->work.reset();
    }
    reportStillBusy();
}

Layer* BoxImpl::videoLayer(const Layer* layer) {
    Layer* found = nullptr;
    forEachVideo(box.layers, [&](Layer& l, FfmpegSource&) {
        if (&l == layer)
            found = &l;
    });
    return found;
}

Rect BoxImpl::visibleFrameRegion(const Layer& l) const {
    const Size s = l.image().size();
    const Rect whole{0, 0, s.width, s.height};
    if (viewport.isEmpty() || !(factor > 0) || l.rotation != Rotation::None || !l.transform.isIdentity())
        return whole;
    // widget = image * factor + offset (the layer at the document origin)
    const double x0 = -offsetX / factor, y0 = -offsetY / factor;
    const int ix = static_cast<int>(std::floor(x0)), iy = static_cast<int>(std::floor(y0));
    return Rect{ix, iy, static_cast<int>(std::ceil(x0 + viewport.width / factor)) - ix, static_cast<int>(std::ceil(y0 + viewport.height / factor)) - iy}
        .intersected(whole);
}

bool BoxImpl::provideStill(std::uint64_t id, Image image, bool input) {
    if (id == 0 || id > still.nextId.load() || image.isNull())
        return false;
    {
        std::lock_guard<std::mutex> lock(still.provideMutex);
        still.provided.push_back({id, std::move(image), input});
    }
    still.anyProvided = true;
    return true;
}

bool BoxImpl::stillPending() const {
    if (!still.enabled || playback.playing)
        return false;
    bool pending = false;
    forEachVideo(const_cast<BoxImpl*>(this)->box.layers, [&](Layer& l, FfmpegSource&) {
        if (l.image().isNull())
            return;
        const auto it = std::find_if(still.jobs.begin(), still.jobs.end(), [&](const auto& j) { return j->layer == &l; });
        const bool other = it != still.jobs.end() && (*it)->frame == LayerAccess::mediaFrame(l) && !((*it)->request == requestOf(l));
        if (l.isStillEnhanced() && !other)
            return; // (enhanced as asked)
        if (it == still.jobs.end() || (*it)->frame != LayerAccess::mediaFrame(l) || !(*it)->finished || other)
            pending = true; // (also while the host makes it)
    });
    return pending;
}

void BoxImpl::setStillEnhancement(bool on) {
    if (on == still.enabled)
        return;
    still.enabled = on;
    cancelStillJobs();
    if (!on) {
        bool changed = false;
        forEachVideo(box.layers, [&](Layer& l, FfmpegSource&) {
            changed = changed || l.isStillEnhanced();
            LayerAccess::restoreStillFrame(l);
        });
        if (changed)
            requestUpdate();
        reportStillBusy();
    } else {
        box.onTickRequest.notify(); // a paused frame gets its job
    }
}

} // namespace detail

} // namespace lmb
