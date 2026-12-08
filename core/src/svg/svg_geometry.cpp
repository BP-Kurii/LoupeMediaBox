// SVG geometry: transforms, path data, arcs, flattening, and the stroker (joins, caps,
// dashes).

#include "svg/svg_geometry.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <string>

#include "flatten.h"

namespace lmb::detail::svg {

Affine Affine::inverse() const {
    const double dt = det();
    if (std::abs(dt) < 1e-300)
        return {0, 0, 0, 0, 0, 0};
    const double ia = d / dt, ib = -b / dt, ic = -c / dt, id = a / dt;
    return {ia, ib, ic, id, -(ia * e + ic * f), -(ib * e + id * f)};
}

double Affine::meanScale() const { return std::sqrt(std::abs(det())); }

namespace {
bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
void skipSpace(std::string_view& s) {
    while (!s.empty() && isSpace(s.front()))
        s.remove_prefix(1);
}
} // namespace

void skipSeparators(std::string_view& s) {
    skipSpace(s);
    if (!s.empty() && s.front() == ',') {
        s.remove_prefix(1);
        skipSpace(s);
    }
}

bool readNumber(std::string_view& s, double& v) {
    skipSpace(s);
    std::size_t i = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-'))
        ++i;
    const std::size_t digitsStart = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        ++i;
    bool any = i > digitsStart;
    if (i < s.size() && s[i] == '.') {
        ++i;
        const std::size_t f = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
            ++i;
        any = any || i > f;
    }
    if (!any)
        return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        std::size_t j = i + 1;
        if (j < s.size() && (s[j] == '+' || s[j] == '-'))
            ++j;
        if (j < s.size() && s[j] >= '0' && s[j] <= '9') { // "1em" is a number plus a unit
            while (j < s.size() && s[j] >= '0' && s[j] <= '9')
                ++j;
            i = j;
        }
    }
    std::string text(s.substr(s[0] == '+' ? 1 : 0, s[0] == '+' ? i - 1 : i));
    const auto r = std::from_chars(text.data(), text.data() + text.size(), v);
    if (r.ec != std::errc() || !std::isfinite(v))
        return false;
    s.remove_prefix(i);
    return true;
}

bool parseTransform(std::string_view s, Affine& out) {
    out = {};
    Affine total;
    for (;;) {
        skipSeparators(s);
        if (s.empty())
            break;
        std::size_t n = 0;
        while (n < s.size() && std::isalpha(static_cast<unsigned char>(s[n])))
            ++n;
        const std::string_view name = s.substr(0, n);
        s.remove_prefix(n);
        skipSpace(s);
        if (s.empty() || s.front() != '(')
            return false;
        s.remove_prefix(1);
        double v[6];
        int count = 0;
        for (;;) {
            skipSeparators(s);
            if (!s.empty() && s.front() == ')') {
                s.remove_prefix(1);
                break;
            }
            if (count == 6 || !readNumber(s, v[count]))
                return false;
            ++count;
        }
        Affine m;
        if (name == "matrix" && count == 6) {
            m = {v[0], v[1], v[2], v[3], v[4], v[5]};
        } else if (name == "translate" && (count == 1 || count == 2)) {
            m = Affine::translate(v[0], count == 2 ? v[1] : 0.0);
        } else if (name == "scale" && (count == 1 || count == 2)) {
            m = Affine::scale(v[0], count == 2 ? v[1] : v[0]);
        } else if (name == "rotate" && (count == 1 || count == 3)) {
            const double r = v[0] * std::numbers::pi / 180.0, cs = std::cos(r), sn = std::sin(r);
            m = {cs, sn, -sn, cs, 0, 0};
            if (count == 3)
                m = Affine::translate(v[1], v[2]) * m * Affine::translate(-v[1], -v[2]);
        } else if (name == "skewX" && count == 1) {
            m = {1, 0, std::tan(v[0] * std::numbers::pi / 180.0), 1, 0, 0};
        } else if (name == "skewY" && count == 1) {
            m = {1, std::tan(v[0] * std::numbers::pi / 180.0), 0, 1, 0, 0};
        } else {
            return false;
        }
        total = total * m;
    }
    out = total;
    return true;
}

void arcTo(VectorPath& path, PointF p0, double rx, double ry, double angleDeg, bool largeArc, bool sweep, PointF p1) {
    if (p0.x == p1.x && p0.y == p1.y)
        return;
    rx = std::abs(rx);
    ry = std::abs(ry);
    if (rx == 0.0 || ry == 0.0) {
        path.lineTo(p1.x, p1.y);
        return;
    }
    // SVG 1.1 implementation notes F.6.5: endpoint -> center parameterization
    const double phi = angleDeg * std::numbers::pi / 180.0, cs = std::cos(phi), sn = std::sin(phi);
    const double dx = (p0.x - p1.x) / 2, dy = (p0.y - p1.y) / 2;
    const double x1 = cs * dx + sn * dy, y1 = -sn * dx + cs * dy;
    const double lambda = (x1 * x1) / (rx * rx) + (y1 * y1) / (ry * ry);
    if (lambda > 1) {
        rx *= std::sqrt(lambda);
        ry *= std::sqrt(lambda);
    }
    const double num = rx * rx * ry * ry - rx * rx * y1 * y1 - ry * ry * x1 * x1;
    const double den = rx * rx * y1 * y1 + ry * ry * x1 * x1;
    double k = den > 0 ? std::sqrt(std::max(0.0, num / den)) : 0.0;
    if (largeArc == sweep)
        k = -k;
    const double cxp = k * rx * y1 / ry, cyp = -k * ry * x1 / rx;
    const double cx = cs * cxp - sn * cyp + (p0.x + p1.x) / 2, cy = sn * cxp + cs * cyp + (p0.y + p1.y) / 2;
    auto angle = [](double ux, double uy, double vx, double vy) {
        return std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    };
    const double t1 = angle(1, 0, (x1 - cxp) / rx, (y1 - cyp) / ry);
    double dt = angle((x1 - cxp) / rx, (y1 - cyp) / ry, (-x1 - cxp) / rx, (-y1 - cyp) / ry);
    if (!sweep && dt > 0)
        dt -= 2 * std::numbers::pi;
    else if (sweep && dt < 0)
        dt += 2 * std::numbers::pi;
    // split into segments of at most 90 degrees, each a cubic
    const int n = std::max(1, static_cast<int>(std::ceil(std::abs(dt) / (std::numbers::pi / 2) - 1e-9)));
    const double step = dt / n;
    const double kappa = 4.0 / 3.0 * std::tan(step / 4);
    auto point = [&](double t) {
        const double ex = rx * std::cos(t), ey = ry * std::sin(t);
        return PointF{cx + cs * ex - sn * ey, cy + sn * ex + cs * ey};
    };
    auto deriv = [&](double t) {
        const double ex = -rx * std::sin(t), ey = ry * std::cos(t);
        return PointF{cs * ex - sn * ey, sn * ex + cs * ey};
    };
    double t = t1;
    for (int i = 0; i < n; ++i) {
        const double tn = t + step;
        const PointF a = point(t), b = point(tn), da = deriv(t), db = deriv(tn);
        const PointF end = i == n - 1 ? p1 : b;
        path.cubicTo(a.x + kappa * da.x, a.y + kappa * da.y, b.x - kappa * db.x, b.y - kappa * db.y, end.x, end.y);
        t = tn;
    }
}

VectorPath parsePathData(std::string_view s) {
    VectorPath path;
    PointF cur{}, start{}, lastCtrl{};
    char lastCmd = 0;
    char cmd = 0;
    bool haveCurrent = false;
    auto num = [&](double& v) {
        skipSeparators(s);
        return readNumber(s, v);
    };
    auto flag = [&](bool& f) {
        skipSeparators(s);
        if (s.empty() || (s.front() != '0' && s.front() != '1'))
            return false;
        f = s.front() == '1';
        s.remove_prefix(1);
        return true;
    };
    for (;;) {
        skipSeparators(s);
        if (s.empty())
            break;
        const char c = s.front();
        if (std::isalpha(static_cast<unsigned char>(c))) {
            cmd = c;
            s.remove_prefix(1);
        } else if (cmd == 0) {
            break; // numbers before the first command
        } else if (cmd == 'M') {
            cmd = 'L'; // implicit lineto after moveto
        } else if (cmd == 'm') {
            cmd = 'l';
        } else if (cmd == 'Z' || cmd == 'z') {
            break;
        }
        const bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
        const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
        if (up != 'M' && up != 'Z' && !haveCurrent)
            break; // path data must start with a moveto
        const PointF base = rel ? cur : PointF{0, 0};
        bool ok = true;
        switch (up) {
        case 'M': {
            double x = 0, y = 0;
            if (!(ok = num(x) && num(y)))
                break;
            cur = start = {base.x + x, base.y + y};
            path.moveTo(cur.x, cur.y);
            haveCurrent = true;
            break;
        }
        case 'L': case 'H': case 'V': {
            double x = 0, y = 0;
            if (up == 'L') ok = num(x) && num(y);
            else if (up == 'H') ok = num(x);
            else ok = num(y);
            if (!ok)
                break;
            if (up == 'L') cur = {base.x + x, base.y + y};
            else if (up == 'H') cur.x = (rel ? cur.x : 0) + x;
            else cur.y = (rel ? cur.y : 0) + y;
            path.lineTo(cur.x, cur.y);
            break;
        }
        case 'C': case 'S': {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0, x = 0, y = 0;
            if (up == 'C')
                ok = num(x1) && num(y1);
            ok = ok && num(x2) && num(y2) && num(x) && num(y);
            if (!ok)
                break;
            PointF c1;
            if (up == 'C')
                c1 = {base.x + x1, base.y + y1};
            else // reflection of the previous cubic's second control point
                c1 = (lastCmd == 'C' || lastCmd == 'S') ? PointF{2 * cur.x - lastCtrl.x, 2 * cur.y - lastCtrl.y} : cur;
            const PointF c2{base.x + x2, base.y + y2}, end{base.x + x, base.y + y};
            path.cubicTo(c1.x, c1.y, c2.x, c2.y, end.x, end.y);
            lastCtrl = c2;
            cur = end;
            break;
        }
        case 'Q': case 'T': {
            double x1 = 0, y1 = 0, x = 0, y = 0;
            if (up == 'Q')
                ok = num(x1) && num(y1);
            ok = ok && num(x) && num(y);
            if (!ok)
                break;
            PointF c1;
            if (up == 'Q')
                c1 = {base.x + x1, base.y + y1};
            else
                c1 = (lastCmd == 'Q' || lastCmd == 'T') ? PointF{2 * cur.x - lastCtrl.x, 2 * cur.y - lastCtrl.y} : cur;
            const PointF end{base.x + x, base.y + y};
            path.quadTo(c1.x, c1.y, end.x, end.y);
            lastCtrl = c1;
            cur = end;
            break;
        }
        case 'A': {
            double rx = 0, ry = 0, angle = 0, x = 0, y = 0;
            bool large = false, sweep = false;
            if (!(ok = num(rx) && num(ry) && num(angle) && flag(large) && flag(sweep) && num(x) && num(y)))
                break;
            const PointF end{base.x + x, base.y + y};
            arcTo(path, cur, rx, ry, angle, large, sweep, end);
            cur = end;
            break;
        }
        case 'Z':
            path.close();
            cur = start;
            break;
        default:
            ok = false;
        }
        if (!ok)
            break;
        lastCmd = up;
    }
    return path;
}

VectorPath transformPath(const VectorPath& p, const Affine& t) {
    VectorPath out;
    for (const VectorPath::Element& e : p.elements()) {
        const PointF a = t.map(e.p[0]), b = t.map(e.p[1]), c = t.map(e.p[2]);
        switch (e.command) {
        case VectorPath::Command::MoveTo: out.moveTo(a.x, a.y); break;
        case VectorPath::Command::LineTo: out.lineTo(a.x, a.y); break;
        case VectorPath::Command::QuadTo: out.quadTo(a.x, a.y, b.x, b.y); break;
        case VectorPath::Command::CubicTo: out.cubicTo(a.x, a.y, b.x, b.y, c.x, c.y); break;
        case VectorPath::Command::Close: out.close(); break;
        }
    }
    return out;
}

// ---- stroking ----------------------------------------------------------------

namespace {

using Poly = std::vector<PointF>;

double signedArea(const Poly& p) {
    double a = 0;
    for (std::size_t i = 0; i < p.size(); ++i) {
        const PointF& u = p[i];
        const PointF& v = p[(i + 1) % p.size()];
        a += u.x * v.y - v.x * u.y;
    }
    return a / 2;
}

void addPositive(std::vector<Poly>& out, Poly p) {
    if (p.size() < 3)
        return;
    if (signedArea(p) < 0)
        std::reverse(p.begin(), p.end());
    out.push_back(std::move(p));
}

int roundSegments(double radius, double tolerance) {
    if (radius <= tolerance)
        return 8;
    const double step = 2 * std::acos(std::clamp(1 - tolerance / radius, -1.0, 1.0));
    return std::clamp(static_cast<int>(std::ceil(2 * std::numbers::pi / step)), 8, 1024);
}

void addCircle(std::vector<Poly>& out, PointF c, double r, double tolerance) {
    const int n = roundSegments(r, tolerance);
    Poly p;
    p.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double t = 2 * std::numbers::pi * i / n;
        p.push_back({c.x + r * std::cos(t), c.y + r * std::sin(t)});
    }
    addPositive(out, std::move(p));
}

struct Polyline {
    Poly points;
    bool closed;
};

// Splits contours into dashes (open polylines).
std::vector<Polyline> applyDashes(const std::vector<Polyline>& lines, std::vector<double> dashes, double offset) {
    if (dashes.size() % 2) // an odd list is repeated to get an even one
        dashes.insert(dashes.end(), dashes.begin(), dashes.end());
    double total = 0;
    for (double d : dashes)
        total += d;
    std::vector<Polyline> out;
    if (!(total > 0) || !std::isfinite(total))
        return lines;
    // budget: a hostile pattern (tiny dashes on a huge path) would create
    // billions of pieces; then the stroke is drawn solid instead
    double length = 0;
    for (const Polyline& line : lines) {
        for (std::size_t i = 0; i + 1 < line.points.size(); ++i)
            length += std::hypot(line.points[i + 1].x - line.points[i].x, line.points[i + 1].y - line.points[i].y);
        if (line.closed && line.points.size() > 1)
            length += std::hypot(line.points.front().x - line.points.back().x, line.points.front().y - line.points.back().y);
    }
    if (!std::isfinite(length) || length / total * static_cast<double>(dashes.size()) > 200000.0)
        return lines;
    for (const Polyline& line : lines) {
        Poly pts = line.points;
        if (line.closed && !pts.empty())
            pts.push_back(pts.front());
        // dash state at the start (the offset shifts the pattern)
        double pos = std::fmod(offset, total);
        if (pos < 0)
            pos += total;
        std::size_t idx = 0;
        // skip whole entries before the offset; a zero-length dash at the start still paints (a dot with round caps)
        while (pos > dashes[idx] || (pos == dashes[idx] && dashes[idx] > 0)) {
            pos -= dashes[idx];
            idx = (idx + 1) % dashes.size();
        }
        double left = dashes[idx] - pos; // remaining length of the current dash or gap
        bool on = idx % 2 == 0;
        Poly cur;
        if (on && !pts.empty())
            cur.push_back(pts.front());
        for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
            PointF a = pts[i];
            const PointF b = pts[i + 1];
            double seg = std::hypot(b.x - a.x, b.y - a.y);
            while (seg > left) {
                const double t = left / seg;
                const PointF m{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
                if (on) {
                    cur.push_back(m);
                    out.push_back({std::move(cur), false});
                    cur.clear();
                } else {
                    cur = {m};
                }
                on = !on;
                seg -= left;
                a = m;
                idx = (idx + 1) % dashes.size();
                left = dashes[idx]; // total > 0, so this advances within one cycle
            }
            left -= seg;
            if (on)
                cur.push_back(b);
        }
        if (on && cur.size() >= 2)
            out.push_back({std::move(cur), false});
    }
    return out;
}

void strokePolyline(std::vector<Poly>& out, Poly pts, bool closed, const StrokeStyle& st, double tol) {
    const double hw = st.width / 2;
    // drop repeated points
    Poly p;
    for (const PointF& q : pts)
        if (p.empty() || std::hypot(q.x - p.back().x, q.y - p.back().y) > 1e-9)
            p.push_back(q);
    if (closed && p.size() > 1 && std::hypot(p.front().x - p.back().x, p.front().y - p.back().y) <= 1e-9)
        p.pop_back();
    if (p.size() == 1) { // zero length: only round/square caps paint a dot
        if (st.cap == LineCap::Round)
            addCircle(out, p[0], hw, tol);
        else if (st.cap == LineCap::Square)
            addPositive(out, {{p[0].x - hw, p[0].y - hw}, {p[0].x + hw, p[0].y - hw}, {p[0].x + hw, p[0].y + hw}, {p[0].x - hw, p[0].y + hw}});
        return;
    }
    if (p.size() < 2)
        return;
    if (closed && p.size() < 3)
        closed = false;
    if (!closed && st.cap == LineCap::Square) { // extend the ends by half the width
        auto extend = [hw](PointF& end, PointF towards) {
            const double dx = end.x - towards.x, dy = end.y - towards.y, l = std::hypot(dx, dy);
            end = {end.x + dx / l * hw, end.y + dy / l * hw};
        };
        extend(p.front(), p[1]);
        extend(p.back(), p[p.size() - 2]);
    }
    const std::size_t n = p.size();
    const std::size_t segs = closed ? n : n - 1;
    auto normal = [&](std::size_t i) { // left normal of segment i, length hw
        const PointF a = p[i], b = p[(i + 1) % n];
        const double dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
        return PointF{-dy / l * hw, dx / l * hw};
    };
    for (std::size_t i = 0; i < segs; ++i) {
        const PointF a = p[i], b = p[(i + 1) % n], nm = normal(i);
        addPositive(out, {{a.x + nm.x, a.y + nm.y}, {b.x + nm.x, b.y + nm.y}, {b.x - nm.x, b.y - nm.y}, {a.x - nm.x, a.y - nm.y}});
    }
    // joins at interior vertices (all vertices of closed contours)
    for (std::size_t k = closed ? 0 : 1; k < (closed ? n : n - 1); ++k) {
        const std::size_t in = (k + segs - 1) % segs, outSeg = k % segs;
        const PointF v = p[k];
        const PointF n0 = normal(in), n1 = normal(outSeg);
        const PointF d0{p[k].x - p[in].x, p[k].y - p[in].y}, d1{p[(k + 1) % n].x - p[k].x, p[(k + 1) % n].y - p[k].y};
        const double cross = d0.x * d1.y - d0.y * d1.x;
        const double dot = (n0.x * n1.x + n0.y * n1.y) / (hw * hw); // cos of the turn
        if (st.join == LineJoin::Round) {
            addCircle(out, v, hw, tol);
            continue;
        }
        if (std::abs(cross) < 1e-12 && dot > 0)
            continue; // straight on
        // the outer side is opposite to the turn direction
        const double s = cross > 0 ? -1.0 : 1.0;
        const PointF a{v.x + s * n0.x, v.y + s * n0.y}, b{v.x + s * n1.x, v.y + s * n1.y};
        const double ratio = std::sqrt(2.0 / std::max(1e-12, 1.0 + dot)); // miter length / half width
        if (st.join == LineJoin::Miter && ratio <= st.miterLimit) {
            const double scale = s / (1.0 + dot);
            const PointF m{v.x + (n0.x + n1.x) * scale, v.y + (n0.y + n1.y) * scale};
            addPositive(out, {v, a, m, b});
        } else {
            addPositive(out, {v, a, b});
        }
    }
    if (!closed && st.cap == LineCap::Round) {
        addCircle(out, p.front(), hw, tol);
        addCircle(out, p.back(), hw, tol);
    }
}

} // namespace

std::vector<std::vector<PointF>> strokeToPolygons(const VectorPath& path, const StrokeStyle& style, double tolerance) {
    std::vector<Poly> out;
    if (!(style.width > 0))
        return out;
    std::vector<Polyline> lines;
    for (FlatContour& c : flattenPath(path, tolerance))
        lines.push_back({std::move(c.points), c.closed});
    // a negative value or an all-zero list means a solid stroke (SVG 2)
    double sum = 0;
    bool valid = true;
    for (double d : style.dashes) {
        valid = valid && d >= 0;
        sum += d;
    }
    if (!style.dashes.empty() && valid && sum > 0)
        lines = applyDashes(lines, style.dashes, style.dashOffset);
    std::size_t points = 0;
    for (const Polyline& l : lines) {
        const std::size_t before = out.size();
        strokePolyline(out, l.points, l.closed, style, tolerance);
        for (std::size_t i = before; i < out.size(); ++i)
            points += out[i].size();
        if (points > 4'000'000) // budget against hostile documents (round joins on huge paths)
            break;
    }
    return out;
}

} // namespace lmb::detail::svg
