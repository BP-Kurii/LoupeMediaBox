// Synchronized boxes (lmb/sync.h): groups of boxes whose zoom, pan and
// markers follow each other. A group is shared by its members; a change is
// passed on while the group's `depth` guard is set, so the receivers don't
// send it back.

#include <algorithm>
#include <cmath>

#include "box_impl.h"

namespace lmb {

namespace detail {

struct BoxImpl::SyncGroup {
    std::vector<BoxImpl*> members;
    int depth = 0; // > 0 while a change is passed on
};

namespace {
struct Passing {
    explicit Passing(BoxImpl::SyncGroup& g) : group(g) { ++group.depth; }
    ~Passing() { --group.depth; }
    BoxImpl::SyncGroup& group;
};

bool relative(const BoxImpl& to, const BoxImpl& from) {
    return to.syncMode == SyncMode::Relative && !to.contentSize().isEmpty() && !from.contentSize().isEmpty();
}
} // namespace

bool BoxImpl::syncing() const { return syncGroup && syncGroup->depth > 0; }

void BoxImpl::syncWith(BoxImpl& other) {
    if (&other == this || (syncGroup && syncGroup == other.syncGroup))
        return;
    if (!other.syncGroup) {
        other.syncGroup = std::make_shared<SyncGroup>();
        other.syncGroup->members.push_back(&other);
    }
    // this box (and its old group) join other's group
    std::vector<BoxImpl*> joining = syncGroup ? syncGroup->members : std::vector<BoxImpl*>{this};
    for (BoxImpl* b : joining) {
        b->syncGroup = other.syncGroup;
        other.syncGroup->members.push_back(b);
    }
    // the view and markers of the group
    {
        Passing guard(*syncGroup);
        if ((syncZoom && other.syncZoom) || (syncPan && other.syncPan))
            for (BoxImpl* b : joining)
                b->followView(other);
    }
    if (syncMarkers && other.syncMarkers) {
        const BoxImpl& source = !other.markers.items.empty() || markers.items.empty() ? other : *this;
        for (BoxImpl* b : syncGroup->members) {
            if (b == &source || !b->syncMarkers)
                continue;
            Passing guard(*syncGroup);
            while (!b->markers.items.empty())
                b->removeMarker(b->markers.items.size() - 1, true);
            for (const auto& m : source.markers.items) {
                const PointF p = b->mapPoint(source, {m->x_, m->y_});
                b->addMarker(p.x, p.y, true);
            }
        }
    }
}

void BoxImpl::unsync() {
    if (!syncGroup)
        return;
    auto& ms = syncGroup->members;
    ms.erase(std::remove(ms.begin(), ms.end(), this), ms.end());
    if (ms.size() == 1)
        ms.front()->syncGroup.reset(); // the last one is alone now
    syncGroup.reset();
}

void BoxImpl::followView(const BoxImpl& from) {
    const bool zoom = syncZoom && from.syncZoom, pan = syncPan && from.syncPan;
    if ((!zoom && !pan) || viewport.isEmpty() || from.viewport.isEmpty() || contentSize().isEmpty() || from.contentSize().isEmpty())
        return;
    const Size fc = from.contentSize(), tc = contentSize();
    // from's state: the image point at its viewport center, its zoom
    const PointF fromCenter = from.widgetToImage(from.freeCenter());
    double f = factor;
    PointF center = widgetToImage(freeCenter());
    if (relative(*this, from)) {
        const double fromFit = from.fitFactor(), toFit = fitFactor();
        if (zoom && fromFit > 0 && toFit > 0)
            f = from.factor / fromFit * toFit;
        if (pan)
            center = {fromCenter.x / fc.width * tc.width, fromCenter.y / fc.height * tc.height};
    } else {
        if (zoom)
            f = from.factor;
        if (pan)
            center = fromCenter;
    }
    f = clampFactor(f);
    const PointF c = freeCenter();
    setView(f, c.x - center.x * f, c.y - center.y * f);
}

void BoxImpl::pushView() {
    if (!syncGroup || syncGroup->depth > 0)
        return;
    Passing guard(*syncGroup);
    const std::vector<BoxImpl*> members = syncGroup->members; // (a slot may change the group)
    for (BoxImpl* b : members)
        if (b != this)
            b->followView(*this);
}

PointF BoxImpl::mapPoint(const BoxImpl& from, PointF p) const {
    if (!relative(*this, from))
        return p;
    const Size fc = from.contentSize(), tc = contentSize();
    return {p.x / fc.width * tc.width, p.y / fc.height * tc.height};
}

void BoxImpl::pushMarkerAdd(const Marker& m) {
    if (!syncGroup || syncGroup->depth > 0 || !syncMarkers)
        return;
    Passing guard(*syncGroup);
    const std::vector<BoxImpl*> members = syncGroup->members;
    for (BoxImpl* b : members)
        if (b != this && b->syncMarkers) {
            const PointF p = b->mapPoint(*this, {m.x_, m.y_});
            b->addMarker(p.x, p.y, true);
        }
}

void BoxImpl::pushMarkerRemove(std::size_t index) {
    if (!syncGroup || syncGroup->depth > 0 || !syncMarkers)
        return;
    Passing guard(*syncGroup);
    const std::vector<BoxImpl*> members = syncGroup->members;
    for (BoxImpl* b : members)
        if (b != this && b->syncMarkers)
            b->removeMarker(index, true);
}

void BoxImpl::pushMarkerMove(const Marker& m) {
    if (!syncGroup || syncGroup->depth > 0 || !syncMarkers)
        return;
    const std::size_t index = markerIndex(m);
    Passing guard(*syncGroup);
    const std::vector<BoxImpl*> members = syncGroup->members;
    for (BoxImpl* b : members)
        if (b != this && b->syncMarkers && index < b->markers.items.size()) {
            const PointF p = b->mapPoint(*this, {m.x_, m.y_});
            b->moveMarker(*b->markers.items[index], p.x, p.y, true);
        }
}

bool BoxImpl::adoptGroupView() {
    if (!syncGroup || !(syncZoom || syncPan) || viewport.isEmpty() || contentSize().isEmpty())
        return false; // (not yet: the fit stays pending, and this runs again with the viewport)
    for (BoxImpl* b : syncGroup->members)
        if (b != this && !b->contentSize().isEmpty() && !b->viewport.isEmpty() && ((syncZoom && b->syncZoom) || (syncPan && b->syncPan))) {
            Passing guard(*syncGroup);
            followView(*b);
            return true;
        }
    return false;
}

} // namespace detail

// ---- public API -----------------------------------------------------------------

Sync::Sync(detail::BoxImpl& d)
    : zoom([&d]() -> const bool& { return d.syncZoom; }, [&d](const bool& v) { d.syncZoom = v; }),
      pan([&d]() -> const bool& { return d.syncPan; }, [&d](const bool& v) { d.syncPan = v; }),
      markers([&d]() -> const bool& { return d.syncMarkers; }, [&d](const bool& v) { d.syncMarkers = v; }),
      mode([&d]() -> const SyncMode& { return d.syncMode; }, [&d](const SyncMode& v) { d.syncMode = v; }),
      d_(d) {}

void LoupeMediaBox::syncWith(LoupeMediaBox& other) { d_->syncWith(*other.d_); }
void LoupeMediaBox::unsync() { d_->unsync(); }
bool LoupeMediaBox::isSynced() const { return d_->syncGroup != nullptr; }

std::vector<LoupeMediaBox*> LoupeMediaBox::syncedBoxes() const {
    std::vector<LoupeMediaBox*> out;
    if (d_->syncGroup)
        for (detail::BoxImpl* b : d_->syncGroup->members)
            if (b != d_.get())
                out.push_back(&b->box);
    return out;
}

} // namespace lmb
