#include "chartplace.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <complex>
#include <set>

namespace xpt {
namespace chartplace {
namespace {

constexpr double kPi = 3.14159265358979323846;

// One thing on the chart that says where it is: a point (both coordinates), or a label giving only its longitude (X) or latitude (Y)
struct Obs {
    int kind = 0;        // 0 point, 1 longitude only, 2 latitude only
    double x = 0, y = 0; // on the chart: x = u * aspect, y = v (in the chart's heights, so both alike)
    double X = 0, Y = 0; // Web Mercator metres, less the airport's (X0, Y0)
    double w = 1;        // its weight
    std::string what;
    double w0 = 1;           // its weight as found
    double lx = 0, ly = 0;   // a name's own place (x, y: its symbol's, once snapped to it)
    bool snapped = false;
};
// the fit: X = tx + p x + q y, Y = ty + q x - p y (ChartFox's form: p = k cos a, q = k sin a)
struct Fit { double p = 0, q = 0, tx = 0, ty = 0; };

double kOf(const Fit& f) { return std::hypot(f.p, f.q); }
// how far an observation is from the fit, in the chart's heights
double residual(const Fit& f, const Obs& o) {
    const double k = kOf(f);
    if (k <= 0) return 1e9;
    const double px = f.tx + f.p * o.x + f.q * o.y, py = f.ty + f.q * o.x - f.p * o.y;
    if (o.kind == 0) return std::hypot(px - o.X, py - o.Y) / k;
    if (o.kind == 1) return std::fabs(px - o.X) / k;
    return std::fabs(py - o.Y) / k;
}
// weighted least squares of the observations (their X and Y rows) for p, q, tx, ty; false: not enough to fix them
bool solve(const std::vector<const Obs*>& obs, Fit& out) {
    double N[4][5] = {};
    auto row = [&](const double a[4], double b, double w) {
        for (int i = 0; i < 4; ++i) { for (int j = 0; j < 4; ++j) N[i][j] += w * a[i] * a[j]; N[i][4] += w * a[i] * b; }
    };
    for (const Obs* o : obs) {
        if (o->kind != 2) { const double a[4] = {o->x, o->y, 1, 0}; row(a, o->X, o->w); }
        if (o->kind != 1) { const double a[4] = {-o->y, o->x, 0, 1}; row(a, o->Y, o->w); }
    }
    for (int c = 0; c < 4; ++c) {   // (Gaussian elimination, the largest pivot)
        int pr = c;
        for (int r = c + 1; r < 4; ++r) if (std::fabs(N[r][c]) > std::fabs(N[pr][c])) pr = r;
        if (std::fabs(N[pr][c]) < 1e-9) return false;
        if (pr != c) for (int j = 0; j < 5; ++j) std::swap(N[c][j], N[pr][j]);
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double m = N[r][c] / N[c][c];
            for (int j = c; j < 5; ++j) N[r][j] -= m * N[c][j];
        }
    }
    out.p = N[0][4] / N[0][0]; out.q = N[1][4] / N[1][1]; out.tx = N[2][4] / N[2][2]; out.ty = N[3][4] / N[3][3];
    return std::isfinite(out.p) && std::isfinite(out.q) && std::isfinite(out.tx) && std::isfinite(out.ty);
}

std::string upper(std::string s) { for (char& c : s) c = (char)std::toupper((unsigned char)c); return s; }
bool allAlnumUpper(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s) if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
    return true;
}
// a word's middle, on the chart (x in heights)
void middle(const pdf::Word& w, double aspect, double& x, double& y) { x = (w.u0 + w.u1) * 0.5 * aspect; y = (w.v0 + w.v1) * 0.5; }

// two labels read as one coordinate (a table's, an ARP's): one straight after the other, close, on one line (both across the page,
// level; both up it, in a column). Grid labels in a corner are close too, but at right angles or not in line
bool coordinatePair(const std::vector<pdf::Word>& words, double A, int af, int al, int bf, int bl) {
    if (!(bf - al >= 1 && bf - al <= 2) && !(af - bl >= 1 && af - bl <= 2)) return false;
    double ax0 = 1e9, ay0 = 1e9, ax1 = -1e9, ay1 = -1e9, bx0 = 1e9, by0 = 1e9, bx1 = -1e9, by1 = -1e9;
    for (int k = af; k <= al; ++k) { const pdf::Word& w = words[(size_t)k]; ax0 = std::min(ax0, w.u0 * A); ax1 = std::max(ax1, w.u1 * A); ay0 = std::min(ay0, w.v0); ay1 = std::max(ay1, w.v1); }
    for (int k = bf; k <= bl; ++k) { const pdf::Word& w = words[(size_t)k]; bx0 = std::min(bx0, w.u0 * A); bx1 = std::max(bx1, w.u1 * A); by0 = std::min(by0, w.v0); by1 = std::max(by1, w.v1); }
    const double acx = (ax0 + ax1) / 2, acy = (ay0 + ay1) / 2, bcx = (bx0 + bx1) / 2, bcy = (by0 + by1) / 2;
    if (std::hypot(acx - bcx, acy - bcy) > 0.2) return false;
    const bool aAcross = ax1 - ax0 >= ay1 - ay0, bAcross = bx1 - bx0 >= by1 - by0;
    if (aAcross != bAcross) return false;
    if (aAcross) return std::fabs(acy - bcy) < 0.6 * std::max(ay1 - ay0, by1 - by0);
    return std::fabs(acx - bcx) < 0.6 * std::max(ax1 - ax0, bx1 - bx0);
}

}   // namespace

bool placeable(int chartType) { return chartType == 3 || chartType == 6 || chartType == 7; }

bool parseLatLonLabel(const std::string& text, bool& isLat, double& deg, bool& seconds) {
    // read as: [hemisphere] digits ° digits[.digits] ' [digits[.digits] "] [hemisphere], spaces anywhere; ' may be ′ or ’, " may be ″
    // (the degree sign as charts' fonts give it: °, º, ˚, ⁰, ∘, *; the minute and second marks as ' ′ ’ ‘ ´ and " ″ ” “)
    std::string t;
    for (size_t i = 0; i < text.size();) {
        const unsigned char c = (unsigned char)text[i];
        unsigned int cp = c; size_t len = 1;
        if (c >= 0xF0 && i + 3 < text.size()) { cp = ((c & 7u) << 18) | (((unsigned char)text[i + 1] & 63u) << 12) | (((unsigned char)text[i + 2] & 63u) << 6) | ((unsigned char)text[i + 3] & 63u); len = 4; }
        else if (c >= 0xE0 && i + 2 < text.size()) { cp = ((c & 15u) << 12) | (((unsigned char)text[i + 1] & 63u) << 6) | ((unsigned char)text[i + 2] & 63u); len = 3; }
        else if (c >= 0xC0 && i + 1 < text.size()) { cp = ((c & 31u) << 6) | ((unsigned char)text[i + 1] & 63u); len = 2; }
        i += len;
        if (cp == 0xB0 || cp == 0xBA || cp == 0x2DA || cp == 0x2070 || cp == 0x2218 || cp == 0x25E6 || cp == '*') { t += 'd'; continue; }
        if (cp == 0x2032 || cp == 0x2019 || cp == 0x2018 || cp == 0xB4 || cp == 0x60) { t += '\''; continue; }
        if (cp == 0x2033 || cp == 0x201D || cp == 0x201C) { t += '"'; continue; }
        if (cp == ' ') continue;
        if (cp > 0x7F) return false;
        t += (char)std::toupper((int)cp);
    }
    if (t.size() < 4) return false;
    char hem = 0;
    size_t i = 0;
    if (t[0] == 'N' || t[0] == 'S' || t[0] == 'E' || t[0] == 'W') { hem = t[0]; i = 1; }
    auto number = [&](double& v) {
        const size_t s = i;
        while (i < t.size() && (std::isdigit((unsigned char)t[i]) || t[i] == '.')) ++i;
        if (i == s) return false;
        v = std::atof(t.substr(s, i - s).c_str());
        return true;
    };
    double d = 0, m = 0, sec = 0;
    if (!number(d) || i >= t.size() || t[i] != 'd') return false;
    ++i;
    seconds = false;
    if (i < t.size() && std::isdigit((unsigned char)t[i])) {
        if (!number(m) || i >= t.size() || t[i] != '\'') return false;
        ++i;
        if (i < t.size() && std::isdigit((unsigned char)t[i])) {
            if (!number(sec) || i >= t.size() || t[i] != '"') return false;
            ++i;
            seconds = true;
        }
    }
    if (i < t.size() && !hem && (t[i] == 'N' || t[i] == 'S' || t[i] == 'E' || t[i] == 'W')) { hem = t[i]; ++i; }
    if (i != t.size() || !hem || m >= 60 || sec >= 60) return false;
    isLat = hem == 'N' || hem == 'S';
    if (isLat ? d > 90 : d > 180) return false;
    deg = d + m / 60.0 + sec / 3600.0;
    if (hem == 'S' || hem == 'W') deg = -deg;
    return true;
}

std::vector<std::string> runwayLabels(const std::string& rwId) {
    std::vector<std::string> out;
    if (rwId.size() < 4 || rwId.compare(0, 2, "RW") != 0) return out;
    const std::string id = rwId.substr(2);   // "06L"
    std::string trimmed = id;
    if (trimmed.size() >= 2 && trimmed[0] == '0') trimmed.erase(0, 1);   // "6L"
    for (const std::string& v : {trimmed, id, "RW" + id, "RWY" + id, "RWY" + trimmed}) if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    return out;
}

Result placeByText(const Input& in) {
    Result res;
    const bool diagram = in.chartType == 3;
    if (!placeable(in.chartType)) { res.how = "not an airport diagram or an approach"; return res; }
    if (in.words.empty()) { res.how = "no words on it"; return res; }
    const double X0 = chartfox::mercX(in.aptLon), Y0 = chartfox::mercY(in.aptLat), A = in.aspect;
    std::vector<Obs> obs;
    // ---- latitude and longitude labels (a word, or two or three in a row): along an edge, a tick at their middle
    {
        struct Cand { int first, last; bool isLat; double deg, x, y; bool seconds; };
        std::vector<Cand> c;
        const int n = (int)in.words.size();
        for (int i = 0; i < n; ++i) {
            std::string joined;
            double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
            for (int j = i; j < n && j < i + 12; ++j) {   // (a label may come a letter at a time: turned ones often do)
                const pdf::Word& w = in.words[(size_t)j];
                if (j > i) {   // (the next word only when close: the same label)
                    const pdf::Word& p = in.words[(size_t)j - 1];
                    double ax, ay, bx, by; middle(p, A, ax, ay); middle(w, A, bx, by);
                    if (std::hypot(ax - bx, ay - by) > 0.05) break;
                }
                joined += w.text;
                x0 = std::min(x0, w.u0 * A); x1 = std::max(x1, w.u1 * A); y0 = std::min(y0, w.v0); y1 = std::max(y1, w.v1);
                bool isLat = false, sec = false; double deg = 0;
                if (parseLatLonLabel(joined, isLat, deg, sec)) { c.push_back({i, j, isLat, deg, (x0 + x1) * 0.5, (y0 + y1) * 0.5, sec}); break; }
            }
        }
        std::vector<bool> pair(c.size(), false);   // a latitude beside a longitude: a coordinate (a table's), not a grid label
        for (size_t a = 0; a < c.size(); ++a)
            for (size_t b = 0; b < c.size(); ++b)
                if (a != b && c[a].isLat != c[b].isLat && coordinatePair(in.words, A, c[a].first, c[a].last, c[b].first, c[b].last)) pair[a] = pair[b] = true;
        std::set<int> used;
        for (size_t a = 0; a < c.size(); ++a) {
            if (pair[a] || used.count(c[a].first)) continue;
            const double off = c[a].isLat ? c[a].deg - in.aptLat : c[a].deg - in.aptLon;
            if (std::fabs(off) > (diagram ? 0.4 : 1.5)) continue;
            used.insert(c[a].first);
            Obs o; o.kind = c[a].isLat ? 2 : 1; o.x = c[a].x; o.y = c[a].y; o.w = c[a].seconds ? 1.5 : 3.0;
            if (c[a].isLat) o.Y = chartfox::mercY(c[a].deg) - Y0; else o.X = chartfox::mercX(c[a].deg) - X0;
            o.what = c[a].isLat ? "latitude" : "longitude";
            obs.push_back(o);
        }
    }
    // ---- runway ends' numbers (a diagram) and runway fixes ("RW24R": an approach's), at their thresholds. A number may come a figure
    // at a time ("1", "4"): a word, or two or three close ones in a row, read together
    struct Run { std::string text; double x, y; };
    std::vector<Run> runs;
    for (size_t i = 0; i < in.words.size(); ++i) {
        std::string t; double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
        for (size_t j = i; j < in.words.size() && j < i + 3; ++j) {
            const pdf::Word& w = in.words[j];
            if (j > i) {
                double ax, ay, bx, by; middle(in.words[j - 1], A, ax, ay); middle(w, A, bx, by);
                const double em = std::max(in.words[j - 1].v1 - in.words[j - 1].v0, std::max((w.v1 - w.v0), (w.u1 - w.u0) * A));
                if (std::hypot(ax - bx, ay - by) > 1.5 * em + 0.002) break;
            }
            t += upper(w.text);
            x0 = std::min(x0, w.u0 * A); x1 = std::max(x1, w.u1 * A); y0 = std::min(y0, w.v0); y1 = std::max(y1, w.v1);
            runs.push_back({t, (x0 + x1) / 2, (y0 + y1) / 2});
        }
    }
    for (const Point& r : in.runways)
        for (const std::string& lab : runwayLabels(r.ident)) {
            if (!diagram && lab.compare(0, 2, "RW") != 0) continue;   // (an approach: only its runway fix's name)
            for (const auto& rw : runs) if (rw.text == lab) {
                Obs o; o.kind = 0; o.x = rw.x; o.y = rw.y; o.lx = o.x; o.ly = o.y;
                o.X = chartfox::mercX(r.lon) - X0; o.Y = chartfox::mercY(r.lat) - Y0; o.w = o.w0 = diagram ? 0.8 : 1.0; o.what = r.ident;
                obs.push_back(o);
            }
        }
    // ---- an approach's fixes and navaids, by name (the nearest of that name to the airport); localizers and DMEs left out (their
    // names stand by the course or in a box, not at them)
    if (!diagram) {
        static const std::set<std::string> kNot = {"RWY", "MAP", "ILS", "LOC", "DME", "GPS", "RNAV", "VOR", "NDB", "APP", "CRS", "TDZE", "ELEV", "HAT",
                                                  "MDA", "DA", "NA", "FAF", "IAF", "IF", "TO", "AT", "OR", "AND", "THE", "NM", "FT", "MSL", "AGL", "MIN",
                                                  "MAX", "KT", "KTS", "TWR", "GND", "ATIS", "APCH", "RADAR", "HOLD", "LEFT", "RIGHT", "TURN", "CLIMB"};
        for (const pdf::Word& w : in.words) {
            const std::string id = upper(w.text);
            if (id.size() < 2 || id.size() > 5 || !allAlnumUpper(id) || kNot.count(id) || std::isdigit((unsigned char)id[0])) continue;
            const Point* best = nullptr; double bestD = 1e18;
            for (const Point& p : in.points) {
                if (p.ident != id || (p.kind != 0 && p.kind != 2 && p.kind != 3)) continue;
                const double d = std::hypot((p.lat - in.aptLat) * 60, (p.lon - in.aptLon) * 60 * std::cos(in.aptLat * kPi / 180));
                if (d < bestD) { bestD = d; best = &p; }
            }
            if (!best || bestD > 60) continue;
            Obs o; o.kind = 0; middle(w, A, o.x, o.y); o.lx = o.x; o.ly = o.y;
            o.X = chartfox::mercX(best->lon) - X0; o.Y = chartfox::mercY(best->lat) - Y0; o.w = o.w0 = best->kind == 0 ? 1.0 : 0.7; o.what = id;
            obs.push_back(o);
        }
    }
    int nPts = 0, nLon = 0, nLat = 0;
    for (const Obs& o : obs) (o.kind == 0 ? nPts : o.kind == 1 ? nLon : nLat)++;
    if (nPts < 2 && (nLon < 2 || nLat < 2)) {
        char b[160]; std::snprintf(b, sizeof b, "too little to place it by (%d name(s), %d longitude and %d latitude label(s))", nPts, nLon, nLat);
        res.how = b; return res;
    }
    // ---- the largest agreeing set: tried from every two points, and every two longitudes with two latitudes
    const double tolPt = diagram ? 0.03 : 0.04, tolGrid = 0.012;
    const double cosLat = std::cos(in.aptLat * kPi / 180);
    const double minM = diagram ? 500 : 20000, maxM = diagram ? 25000 : 400000;   // (the sheet's height on the ground)
    auto sane = [&](const Fit& f) {
        const double k = kOf(f), sheetM = k * cosLat;
        if (!(sheetM >= minM && sheetM <= maxM)) return false;
        if (!diagram && std::fabs(std::atan2(f.q, f.p)) > 20 * kPi / 180) return false;   // (an approach's plan view: north up)
        // the airport on the chart (its middle, more or less): X0, Y0 is (0, 0) here
        const double a = std::atan2(f.q, f.p), c = std::cos(a), s = std::sin(a);
        const double x = (c * (-f.tx) + s * (-f.ty)) / k, y = (s * (-f.tx) - c * (-f.ty)) / k;
        const double u = x / A, v = y, m = diagram ? 0.02 : 0.12;
        return u >= -m && u <= 1 + m && v >= -m && v <= 1 + m;
    };
    auto inliers = [&](const Fit& f, std::vector<const Obs*>& out, double& score) {
        out.clear(); score = 0;
        for (const Obs& o : obs) if (residual(f, o) <= (o.kind == 0 ? tolPt : tolGrid)) { out.push_back(&o); score += o.w; }
    };
    Fit best; double bestScore = 0; bool have = false;
    auto consider = [&](const std::vector<const Obs*>& seed) {
        Fit f;
        if (!solve(seed, f) || !sane(f)) return;
        std::vector<const Obs*> in1; double sc;
        inliers(f, in1, sc);
        if (sc > bestScore + 1e-9) { bestScore = sc; best = f; have = true; }
    };
    std::vector<const Obs*> pts, lons, lats;
    for (const Obs& o : obs) (o.kind == 0 ? pts : o.kind == 1 ? lons : lats).push_back(&o);
    if (pts.size() > 80) pts.resize(80);
    for (size_t i = 0; i < pts.size(); ++i)
        for (size_t j = i + 1; j < pts.size(); ++j) {
            if (std::hypot(pts[i]->x - pts[j]->x, pts[i]->y - pts[j]->y) < 0.03 || std::hypot(pts[i]->X - pts[j]->X, pts[i]->Y - pts[j]->Y) < 100) continue;
            consider({pts[i], pts[j]});
        }
    const size_t L = std::min<size_t>(lons.size(), 10), T = std::min<size_t>(lats.size(), 10);
    for (size_t a = 0; a < L; ++a) for (size_t b = a + 1; b < L; ++b)
        for (size_t c = 0; c < T; ++c) for (size_t d = c + 1; d < T; ++d) consider({lons[a], lons[b], lats[c], lats[d]});
    if (!have) { res.how = "no fit puts the airport on the chart at a sane scale"; return res; }
    // ---- refined: least squares over the agreeing set, twice (the set looked at again each time)
    std::vector<const Obs*> set; double sc;
    for (int it = 0; it < 3; ++it) {
        inliers(best, set, sc);
        Fit f;
        if (!solve(set, f) || !sane(f)) break;
        best = f;
    }
    // ---- an approach's names snapped to their symbols: each moved to the symbol nearest where the fit puts its fix (near the name
    // too), then fitted again; a name with no symbol by it stays where it is
    if (!diagram && !in.marks.empty()) {
        std::vector<std::pair<double, double>> mk;
        for (const pdf::Mark& m : in.marks) mk.push_back({m.u * A, m.v});
        for (int it = 0; it < 3; ++it) {
            const double k = kOf(best);
            if (k <= 0) break;
            const double a = std::atan2(best.q, best.p), c = std::cos(a), sn = std::sin(a);
            for (Obs& o : obs) {
                if (o.kind != 0) continue;
                const double dX = o.X - best.tx, dY = o.Y - best.ty;
                const double px = (c * dX + sn * dY) / k, py = (sn * dX - c * dY) / k;   // (where the fit puts its fix)
                double bestD = 0.05; int bi = -1;
                for (size_t m = 0; m < mk.size(); ++m) {
                    const double dp = std::hypot(mk[m].first - px, mk[m].second - py), dl = std::hypot(mk[m].first - o.lx, mk[m].second - o.ly);
                    if (dl < 0.07 && dp < bestD) { bestD = dp; bi = (int)m; }
                }
                o.snapped = bi >= 0;
                o.x = bi >= 0 ? mk[(size_t)bi].first : o.lx; o.y = bi >= 0 ? mk[(size_t)bi].second : o.ly;
            }
            int nSnap = 0;
            for (const Obs& o : obs) nSnap += o.kind == 0 && o.snapped ? 1 : 0;
            for (Obs& o : obs) if (o.kind == 0) o.w = (nSnap >= 3 && !o.snapped) ? o.w0 * 0.15 : o.w0;   // (three at their symbols: a name off one counts little)
            inliers(best, set, sc);
            Fit f;
            if (!solve(set, f) || !sane(f)) break;
            best = f;
        }
    }
    inliers(best, set, sc);
    int sp = 0, sl = 0, st = 0;
    double sw = 0, se = 0, xmin = 1e9, xmax = -1e9, ymin = 1e9, ymax = -1e9;
    std::set<std::string> names;
    for (const Obs* o : set) {
        (o->kind == 0 ? sp : o->kind == 1 ? sl : st)++;
        const double r = residual(best, *o);
        sw += o->w; se += o->w * r * r;
        xmin = std::min(xmin, o->x); xmax = std::max(xmax, o->x); ymin = std::min(ymin, o->y); ymax = std::max(ymax, o->y);
        if (o->kind == 0) names.insert(o->what);
    }
    res.rms = sw > 0 ? std::sqrt(se / sw) : 1;
    res.matches = (int)set.size();
    const bool gridOk = sl >= 2 && st >= 2;
    int snapped = 0;
    for (const Obs* o : set) snapped += o->snapped ? 1 : 0;
    // (three or more names at their own symbols agreeing very closely: spread less will do, as an approach's fixes along its course)
    const double needSpread = (!diagram && snapped >= 3) ? 0.12 : 0.25;
    // (the names' points not in a line: an approach's profile has its fixes in a row, as the final course has them on the ground)
    double across = 0;
    {
        double mx = 0, my = 0; int n = 0;
        for (const Obs* o : set) if (o->kind == 0) { mx += o->x; my += o->y; ++n; }
        if (n >= 2) {
            mx /= n; my /= n;
            double sxx = 0, syy = 0, sxy = 0;
            for (const Obs* o : set) if (o->kind == 0) { sxx += (o->x - mx) * (o->x - mx); syy += (o->y - my) * (o->y - my); sxy += (o->x - mx) * (o->y - my); }
            const double th = 0.5 * std::atan2(2 * sxy, sxx - syy), nx = -std::sin(th), ny = std::cos(th);
            double t0 = 1e9, t1 = -1e9;
            for (const Obs* o : set) if (o->kind == 0) { const double t = (o->x - mx) * nx + (o->y - my) * ny; t0 = std::min(t0, t); t1 = std::max(t1, t); }
            across = t1 - t0;
        }
    }
    const bool ptsOk = (int)names.size() >= 3 && std::max(xmax - xmin, ymax - ymin) >= needSpread && (needSpread >= 0.25 || res.rms <= 0.006) && across >= 0.06;
    const bool mixOk = (int)names.size() >= 2 && sl + st >= 2 && std::max(xmax - xmin, ymax - ymin) >= 0.25;
    char b[200];
    std::snprintf(b, sizeof b, "%d name(s) (%d different, %d at their symbols), %d longitude and %d latitude label(s) agree, %.1f%% of its height apart",
                  sp, (int)names.size(), snapped, sl, st, res.rms * 100);
    res.how = b;
    if (!(gridOk || ptsOk || mixOk) || !sane(best) || res.rms > (diagram ? 0.02 : 0.03)) { res.how = "not placed: " + res.how; return res; }
    res.ok = true;
    chartfox::GeoRef& g = res.geo;
    g.k = kOf(best);
    g.angle = std::atan2(best.q, best.p) * 180.0 / kPi;
    g.tx = best.tx + X0; g.ty = best.ty + Y0;
    g.page = 1; g.pdfRotation = 0; g.autoPlaced = true;
    return res;
}

// ---- an airport diagram by its runways: each long filled (or thick) shape a runway strip, its ends matched to X-Plane's runway ends
namespace {
using Cx = std::complex<double>;
struct Strip { Cx a, b; double w = 0; };
// the similarity X + iY = T + C conj(x + iy) (the chart's y runs down the page)
Cx toGround(const Cx& T, const Cx& C, const Cx& z) { return T + C * std::conj(z); }
Cx toChart(const Cx& T, const Cx& C, const Cx& W) { return std::conj((W - T) / C); }

std::vector<Strip> stripsOf(const std::vector<pdf::Shape>& shapes, double A) {
    std::vector<Strip> st;
    for (const pdf::Shape& sh : shapes) {
        if (sh.pts.size() < 2 || (!sh.filled && sh.stroke <= 0)) continue;
        double mx = 0, my = 0;
        for (const auto& p : sh.pts) { mx += p.first * A; my += p.second; }
        mx /= sh.pts.size(); my /= sh.pts.size();
        double sxx = 0, syy = 0, sxy = 0;
        for (const auto& p : sh.pts) { const double dx = p.first * A - mx, dy = p.second - my; sxx += dx * dx; syy += dy * dy; sxy += dx * dy; }
        const double th = 0.5 * std::atan2(2 * sxy, sxx - syy), dx = std::cos(th), dy = std::sin(th);
        double s0 = 1e9, s1 = -1e9, t0 = 1e9, t1 = -1e9;
        for (const auto& p : sh.pts) {
            const double ex = p.first * A - mx, ey = p.second - my, s = ex * dx + ey * dy, t = -ex * dy + ey * dx;
            s0 = std::min(s0, s); s1 = std::max(s1, s); t0 = std::min(t0, t); t1 = std::max(t1, t);
        }
        const double len = s1 - s0, w = (sh.filled ? t1 - t0 : 0) + sh.stroke, tm = (t0 + t1) / 2;
        if (len < 0.04 || w < 0.0025 || w > 0.035 || len / w < 6) continue;   // (long and thin, but not a hairline: a runway)
        const double cx = mx - tm * dy, cy = my + tm * dx;
        st.push_back({Cx(cx + s0 * dx, cy + s0 * dy), Cx(cx + s1 * dx, cy + s1 * dy), w});
    }
    // a runway drawn in pieces (split where others cross it), or twice (filled and outlined): one strip
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t i = 0; i < st.size() && !merged; ++i)
            for (size_t j = i + 1; j < st.size() && !merged; ++j) {
                const Cx di = st[i].b - st[i].a, dj = st[j].b - st[j].a;
                const double li = std::abs(di), lj = std::abs(dj);
                const Cx ui = di / li;
                const double cosA = std::fabs((std::conj(ui) * (dj / lj)).real());
                if (cosA < std::cos(2 * kPi / 180)) continue;
                auto perp = [&](const Cx& p) { return std::fabs((std::conj(ui) * (p - st[i].a)).imag()); };
                if (perp(st[j].a) > std::max(st[i].w, st[j].w) || perp(st[j].b) > std::max(st[i].w, st[j].w)) continue;
                auto along = [&](const Cx& p) { return (std::conj(ui) * (p - st[i].a)).real(); };
                const double a0 = 0, a1 = li, b0 = std::min(along(st[j].a), along(st[j].b)), b1 = std::max(along(st[j].a), along(st[j].b));
                if (b0 > a1 + 0.03 || b1 < a0 - 0.03) continue;
                const double n0 = std::min(a0, b0), n1 = std::max(a1, b1);
                Strip m{st[i].a + ui * n0, st[i].a + ui * n1, std::max(st[i].w, st[j].w)};
                st[i] = m; st.erase(st.begin() + (long)j); merged = true;
            }
    }
    std::sort(st.begin(), st.end(), [](const Strip& a, const Strip& b) { return std::abs(a.b - a.a) > std::abs(b.b - b.a); });
    if (st.size() > 30) st.resize(30);
    return st;
}
}   // namespace

Result place(const Input& in) {
    Result text = placeByText(in);
    const bool diagram = in.chartType == 3;
    if (!diagram || in.shapes.empty() || in.rwyEnds.empty()) return text;
    const double A = in.aspect, X0 = chartfox::mercX(in.aptLon), Y0 = chartfox::mercY(in.aptLat), cosLat = std::cos(in.aptLat * kPi / 180);
    const std::vector<Strip> strips = stripsOf(in.shapes, A);
    struct Rwy { Cx a, b; };
    std::vector<Rwy> rw;
    for (const auto& r : in.rwyEnds) rw.push_back({Cx(chartfox::mercX(r.lonA) - X0, chartfox::mercY(r.latA) - Y0), Cx(chartfox::mercX(r.lonB) - X0, chartfox::mercY(r.latB) - Y0)});
    auto sane = [&](const Cx& T, const Cx& C) {
        const double sheetM = std::abs(C) * cosLat;
        if (!(sheetM >= 500 && sheetM <= 25000)) return false;
        const Cx z = toChart(T, C, Cx(0, 0));   // (the airport on the chart)
        return z.real() / A >= -0.02 && z.real() / A <= 1.02 && z.imag() >= -0.02 && z.imag() <= 1.02;
    };
    // each X-Plane runway matched to the strip whose ends fall on its ends (either way round), within tol of the chart's height
    struct Pair { int s, r; bool flip; double err; };
    auto match = [&](const Cx& T, const Cx& C, double tol, std::vector<Pair>& out) {
        out.clear();
        std::vector<bool> used(strips.size(), false);
        for (int r = 0; r < (int)rw.size(); ++r) {
            const Cx ca = toChart(T, C, rw[(size_t)r].a), cb = toChart(T, C, rw[(size_t)r].b);
            int bs = -1; bool bf = false; double be = tol;
            for (int s = 0; s < (int)strips.size(); ++s) {
                if (used[(size_t)s]) continue;
                const double e0 = std::max(std::abs(strips[(size_t)s].a - ca), std::abs(strips[(size_t)s].b - cb));
                const double e1 = std::max(std::abs(strips[(size_t)s].a - cb), std::abs(strips[(size_t)s].b - ca));
                if (e0 < be) { be = e0; bs = s; bf = false; }
                if (e1 < be) { be = e1; bs = s; bf = true; }
            }
            if (bs >= 0) { used[(size_t)bs] = true; out.push_back({bs, r, bf, be}); }
        }
    };
    auto refit = [&](const std::vector<Pair>& pr, Cx& T, Cx& C) {   // least squares over the matched ends
        std::vector<std::pair<Cx, Cx>> c;   // (conj of the chart point, the ground point)
        for (const Pair& p : pr) {
            const Strip& s = strips[(size_t)p.s]; const Rwy& r = rw[(size_t)p.r];
            c.push_back({std::conj(s.a), p.flip ? r.b : r.a}); c.push_back({std::conj(s.b), p.flip ? r.a : r.b});
        }
        if (c.size() < 2) return false;
        Cx mu(0, 0), mw(0, 0);
        for (const auto& q : c) { mu += q.first; mw += q.second; }
        mu /= (double)c.size(); mw /= (double)c.size();
        Cx num(0, 0); double den = 0;
        for (const auto& q : c) { num += (q.second - mw) * std::conj(q.first - mu); den += std::norm(q.first - mu); }
        if (den <= 0) return false;
        C = num / den; T = mw - C * mu;
        return std::isfinite(C.real()) && std::isfinite(T.real());
    };
    Cx T, C; std::vector<Pair> pairs; bool have = false;
    if (text.ok) {   // from the labels' fit: its runways looked for where it puts them
        const double a = text.geo.angle * kPi / 180;
        C = std::polar(text.geo.k, a); T = Cx(text.geo.tx - X0, text.geo.ty - Y0);
        match(T, C, 0.06, pairs);
        have = !pairs.empty();
    }
    if (!have) {   // the runways alone: each strip as each runway, both ways round; the most runways agreeing (then north up the nearest)
        double bestScore = -1;
        for (size_t s = 0; s < strips.size() && s < 12; ++s)
            for (size_t r = 0; r < rw.size(); ++r)
                for (int f = 0; f < 2; ++f) {
                    const Cx ga = f ? rw[r].b : rw[r].a, gb = f ? rw[r].a : rw[r].b;
                    const Cx dz = std::conj(strips[s].b - strips[s].a);
                    if (std::abs(dz) < 1e-9) continue;
                    const Cx c = (gb - ga) / dz, t = ga - c * std::conj(strips[s].a);
                    if (!sane(t, c)) continue;
                    std::vector<Pair> pr; match(t, c, 0.025, pr);
                    const double score = pr.size() - std::fabs(std::arg(c)) / (10 * kPi);
                    if (score > bestScore) { bestScore = score; T = t; C = c; pairs = pr; have = true; }
                }
    }
    if (!have) return text;
    for (int it = 0; it < 3; ++it) {
        Cx t = T, c = C;
        if (!refit(pairs, t, c) || !sane(t, c)) break;
        T = t; C = c;
        match(T, C, 0.02, pairs);
    }
    double se = 0; int ne = 0;
    for (const Pair& p : pairs) {
        const Strip& s = strips[(size_t)p.s]; const Rwy& r = rw[(size_t)p.r];
        se += std::norm(s.a - toChart(T, C, p.flip ? r.b : r.a)) + std::norm(s.b - toChart(T, C, p.flip ? r.a : r.b)); ne += 2;
    }
    const double rms = ne ? std::sqrt(se / ne) : 1;
    const int n = (int)pairs.size();
    // enough: two runways or more agreeing; one (an airport of one runway, its strip the only one) only near north up
    const bool ok = sane(T, C) && rms <= 0.012 && (n >= 2 || (n == 1 && rw.size() == 1 && strips.size() <= 2 && std::fabs(std::arg(C)) < 30 * kPi / 180));
    char b[220];
    std::snprintf(b, sizeof b, "%d of %d runway(s) matched to their drawn shapes (%d long shape(s)), %.1f%% of its height apart", n, (int)rw.size(), (int)strips.size(), rms * 100);
    if (!ok) { text.how += std::string("; ") + b; return text; }
    Result res;
    res.ok = true; res.rms = rms; res.matches = n * 2;
    res.how = std::string(b) + (text.ok ? " (from " + text.how + ")" : "");
    chartfox::GeoRef& g = res.geo;
    g.k = std::abs(C); g.angle = std::arg(C) * 180.0 / kPi; g.tx = T.real() + X0; g.ty = T.imag() + Y0;
    g.page = 1; g.pdfRotation = 0; g.autoPlaced = true;
    return res;
}

}   // namespace chartplace
}   // namespace xpt
