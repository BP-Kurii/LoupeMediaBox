// The document (lmb/document.h).

#include <algorithm>
#include <cmath>
#include <vector>

#include "box_impl.h"
#include "codecs/codecs.h"

namespace lmb {

namespace {
void turnLayers(Layers& layers, int quarterTurns, Size doc) {
    for (std::size_t i = 0; i < layers.count(); ++i) {
        Layer& l = layers[i];
        if (l.isGroup()) {
            turnLayers(l.children(), quarterTurns, doc);
            continue;
        }
        // where the layer's center lands; R90 * F * S = F' * S' * R90 with x and y swapped
        TransformSettings t = l.transform.settings();
        const Size before = l.size();
        const PointF center = l.transform.mapToDocument({before.width / 2.0, before.height / 2.0});
        l.rotation = static_cast<Rotation>((static_cast<int>(l.rotation.get()) + quarterTurns) % 4);
        if (quarterTurns % 2) {
            std::swap(t.scaleX, t.scaleY);
            std::swap(t.flipHorizontal, t.flipVertical);
        }
        const Size after = l.size();
        const PointF c = detail::turnPoint(center, doc, quarterTurns);
        t.x = c.x - t.scaleX * after.width / 2.0;
        t.y = c.y - t.scaleY * after.height / 2.0;
        if (std::abs(t.x) < 1e-9) t.x = 0.0; // (keeps an untransformed layer exactly untransformed)
        if (std::abs(t.y) < 1e-9) t.y = 0.0;
        l.transform.setSettings(t);
    }
}
} // namespace

Document::Document(detail::BoxImpl& d)
    : width([&d]() -> const int& { return d.document.size.width; },
            [&d](const int& v) {
                // (one side of an undefined document waits for the other)
                d.document.pending.width = std::max(0, v);
                d.applyPendingDocument();
            }),
      height([&d]() -> const int& { return d.document.size.height; },
             [&d](const int& v) {
                 d.document.pending.height = std::max(0, v);
                 d.applyPendingDocument();
             }),
      channels([&d]() -> const int& { return d.document.channels; },
               [&d](const int& v) {
                   if (v == 1 || v == 3 || v == 4)
                       d.document.channels = v;
               }),
      name([&d]() -> const std::string& { return d.document.name; }, [&d](const std::string& v) { d.document.name = v; }),
      globalLightAngle([&d]() -> const double& { return d.document.lightAngle; },
                       [&d](const double& v) {
                           if (std::isfinite(v)) {
                               d.document.lightAngle = std::remainder(v, 360.0);
                               d.requestUpdate();
                           }
                       }),
      globalLightAltitude([&d]() -> const double& { return d.document.lightAltitude; },
                          [&d](const double& v) {
                              if (std::isfinite(v)) {
                                  d.document.lightAltitude = std::clamp(v, 0.0, 90.0);
                                  d.requestUpdate();
                              }
                          }),
      d_(d) {}


Size Document::size() const { return d_.document.size; }
int Document::revision() const { return d_.document.revision; }
bool Document::isAutomatic() const { return d_.document.automatic; }

void Document::setSize(Size s) {
    d_.document.pending = s;
    d_.applyPendingDocument();
}

ColorProfile Document::colorProfile() const {
    return d_.document.colorProfile.isNull() ? ColorProfile::srgb() : d_.document.colorProfile;
}

bool Document::setColorProfile(const ColorProfile& profile, std::string* error) {
    if (!profile.isNull() && !profile.canBeOutput()) {
        if (error)
            *error = "the profile can't be a working space (only matrix/TRC RGB profiles)";
        return false;
    }
    if (profile == d_.document.colorProfile)
        return true;
    d_.document.colorProfile = profile;
    d_.documentProfileChanged();
    return true;
}

namespace {
const std::vector<std::uint8_t>* firstExif(const Layers& ls) {
    for (std::size_t i = 0; i < ls.count(); ++i) {
        const Layer& l = ls[i];
        if (l.isGroup()) {
            if (const auto* e = firstExif(l.children()))
                return e;
        } else if (!l.image().exif().empty()) {
            return &l.image().exif();
        }
    }
    return nullptr;
}
} // namespace

std::vector<std::uint8_t> Document::exif() const {
    if (d_.document.exifSet)
        return d_.document.exif;
    const auto* e = firstExif(d_.box.layers);
    return e ? *e : std::vector<std::uint8_t>{};
}

void Document::setExif(std::vector<std::uint8_t> exif) {
    detail::exifSetOrientation(exif, 1); // (the pixels are what is shown)
    d_.document.exif = std::move(exif);
    d_.document.exifSet = true;
}

bool Document::exifAutomatic() const { return !d_.document.exifSet; }

void Document::reset() {
    d_.document.exifSet = false;
    d_.document.exif.clear();
    if (!d_.document.colorProfile.isNull()) {
        d_.document.colorProfile = ColorProfile();
        d_.documentProfileChanged();
    }
    d_.document.pending = Size{};
    d_.setDocumentSize(Size{}, false);
    d_.contentChanged();
}

void Document::turn(int quarterTurns) {
    const int q = ((quarterTurns % 4) + 4) % 4;
    if (q == 0 || !isDefined())
        return;
    const Size before = d_.document.size;
    const RectF area = d_.freeArea();
    const PointF center = d_.widgetToImage({area.x + area.width / 2.0, area.y + area.height / 2.0});
    turnLayers(d_.box.layers, q, before);
    std::vector<Marker*> ms;
    for (const auto& m : d_.markers.items)
        ms.push_back(m.get());
    for (Marker* m : ms) {
        const PointF p = detail::turnPoint({m->x, m->y}, before, q);
        m->moveTo(p.x, p.y);
    }
    d_.setDocumentSize(q % 2 ? Size{before.height, before.width} : before, d_.document.automatic);
    d_.document.pending = d_.document.size;
    d_.contentChanged();
    if (d_.viewport.isEmpty())
        return;
    if (center.x >= 0 && center.y >= 0 && center.x <= before.width && center.y <= before.height) {
        d_.centerOn(detail::turnPoint(center, before, q)); // the point in the middle of the view stays there
    } else { // the picture (smaller than the view) turns around its own center on screen
        const Size after = d_.document.size;
        const double f = d_.factor;
        const double cx = d_.offsetX + before.width * f / 2.0, cy = d_.offsetY + before.height * f / 2.0;
        d_.setView(f, cx - after.width * f / 2.0, cy - after.height * f / 2.0);
    }
}

} // namespace lmb
