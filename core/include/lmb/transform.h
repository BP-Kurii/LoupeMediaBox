#pragma once

// Where a layer sits on the document (`layer.transform`): position,
// scale, free rotation and mirroring, like moving / free-transforming a layer
// in Photoshop or GIMP. The layer keeps all its pixels; what falls outside the
// document is not shown or saved. Only the layer moves: the document, markers
// and view stay. Applies to image/media/vector layers (groups ignore it for now).
//
// A layer pixel p (in the layer as shown, i.e. after `layer.rotation`, size()
// w x h) lands in the document at
//   x, y + (sx w / 2, sy h / 2) + R(angle) * F * S * (p - (w / 2, h / 2))
// S = scale, F = the mirroring, R = clockwise rotation around the layer's
// center. Default (identity): the layer at the document origin, 1:1.

#include "lmb/export.h"
#include "lmb/property.h"
#include "lmb/types.h"

namespace lmb {

class Layer;

// x' = a x + c y + e, y' = b x + d y + f (the usual 2D affine matrix)
struct Affine {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

    PointF map(PointF p) const { return {a * p.x + c * p.y + e, b * p.x + d * p.y + f}; }
    RectF mapRect(const RectF& r) const { // the bounding box of the mapped corners
        const PointF p[4] = {map({r.x, r.y}), map({r.right(), r.y}), map({r.x, r.bottom()}), map({r.right(), r.bottom()})};
        double l = p[0].x, t = p[0].y, rr = p[0].x, bb = p[0].y;
        for (const PointF& q : p) {
            l = q.x < l ? q.x : l, t = q.y < t ? q.y : t;
            rr = q.x > rr ? q.x : rr, bb = q.y > bb ? q.y : bb;
        }
        return {l, t, rr - l, bb - t};
    }
    Affine then(const Affine& o) const { // first this, then o
        return {o.a * a + o.c * b, o.b * a + o.d * b, o.a * c + o.c * d, o.b * c + o.d * d, o.a * e + o.c * f + o.e,
                o.b * e + o.d * f + o.f};
    }
    double determinant() const { return a * d - b * c; }
    bool invertible() const { return determinant() != 0.0; }
    Affine inverted() const {
        const double det = determinant();
        if (det == 0.0)
            return Affine{0, 0, 0, 0, 0, 0};
        return {d / det, -b / det, -c / det, a / det, (c * f - d * e) / det, (b * e - a * f) / det};
    }
    bool isIdentity() const { return a == 1 && b == 0 && c == 0 && d == 1 && e == 0 && f == 0; }
    bool axisAligned() const { return b == 0 && c == 0; } // no rotation/shear (mirroring and scaling allowed)
    static Affine translation(double x, double y) { return {1, 0, 0, 1, x, y}; }
    static Affine scaling(double x, double y) { return {x, 0, 0, y, 0, 0}; }
    static Affine rotation(double degreesClockwise); // exact for multiples of 90
};

struct TransformSettings {
    double x = 0.0, y = 0.0;           // document position of the (unrotated) layer's top-left corner
    double scaleX = 1.0, scaleY = 1.0; // > 0 (clamped to 1e-4 .. 1e4)
    double angle = 0.0;                // degrees clockwise around the layer's center, -180 < angle <= 180
    bool flipHorizontal = false;       // mirrored left-right (in the layer, before the rotation)
    bool flipVertical = false;
    bool operator==(const TransformSettings&) const = default;
    Reserved<32> reserved{}; // room for fields of later 1.x versions (see Reserved)
};

class LMB_API LayerTransform {
public:
    LayerTransform(const LayerTransform&) = delete;
    LayerTransform& operator=(const LayerTransform&) = delete;

    Property<double> x;
    Property<double> y;
    Property<double> scaleX;
    Property<double> scaleY;
    Property<double> angle;
    Property<bool> flipHorizontal;
    Property<bool> flipVertical;

    TransformSettings settings() const;
    void setSettings(const TransformSettings& s); // one change event
    void reset();
    bool isIdentity() const;
    void moveBy(double dx, double dy);
    // Scales so the layer's (unrotated) size becomes width x height document pixels.
    void resizeTo(double width, double height);

    Affine matrix() const;              // layer pixels (as shown) -> document
    PointF mapToDocument(PointF p) const;
    PointF mapFromDocument(PointF p) const;
    RectF bounds() const;               // the layer's corners in the document (axis-aligned box)

private:
    friend class Layer;
    explicit LayerTransform(Layer& layer);
    Layer& layer_;
};

} // namespace lmb
