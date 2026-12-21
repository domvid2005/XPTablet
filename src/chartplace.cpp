#include "chartplace.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <array>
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
// the labels' best fit, placed or not (an approach's runways looked for where it puts them), and its agreeing names: x, y, X, Y
struct TextFit { bool have = false; Fit fit; std::vector<std::array<double, 4>> pts, all, grid; int distinct = 0; };   // (all: every name, at its label;
// grid: each latitude and longitude label: x, y, 1 a longitude (2 a latitude), its X (Y) on the ground)
// how many different places some ground points are (a navaid and the fix at it, "AZ" and "AUSTN", one place): 300 m apart or more
int distinctPlaces(const std::vector<std::array<double, 4>>& pts) {
    std::vector<std::pair<double, double>> seen;
    for (const auto& p : pts) {
        bool dup = false;
        for (const auto& q : seen) if (std::hypot(p[2] - q.first, p[3] - q.second) < 400) { dup = true; break; }
        if (!dup) seen.push_back({p[2], p[3]});
    }
    return (int)seen.size();
}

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

Result placeByText(const Input& in, TextFit* ex) {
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
    if (ex) {   // (what was read, fitted or not: to check a fit found otherwise by)
        ex->all.clear(); ex->grid.clear();
        for (const Obs& o : obs) if (o.kind == 0) ex->all.push_back({o.lx, o.ly, o.X, o.Y});
        for (const Obs& o : obs) if (o.kind != 0) ex->grid.push_back({o.x, o.y, (double)o.kind, o.kind == 1 ? o.X : o.Y});
    }
    if (nPts < 2 && (nLon < 2 || nLat < 2)) {
        char b[160]; std::snprintf(b, sizeof b, "too little to place it by (%d name(s), %d longitude and %d latitude label(s))", nPts, nLon, nLat);
        res.how = b; return res;
    }
    // ---- the largest agreeing set: tried from every two points, and every two longitudes with two latitudes
    const double tolPt = diagram ? 0.03 : 0.04, tolGrid = 0.012;
    double tolSnap = tolPt;   // (a name at its symbol: closer (0.015), once snapped and fitted again)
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
        for (const Obs& o : obs) if (residual(f, o) <= (o.kind == 0 ? (o.snapped ? tolSnap : tolPt) : tolGrid)) { out.push_back(&o); score += o.w; }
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
                double bestD = 0.06; int bi = -1;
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
            if (it > 0) inliers(best, set, sc);   // (the first time: the same set, its names now at their symbols)
            Fit f;
            if (!solve(set, f) || !sane(f)) break;
            best = f;
            tolSnap = 0.015;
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
    double across = 0, lineFromLevel = 0;   // (the points' spread across their line; their line's angle from level on the chart)
    {
        double mx = 0, my = 0; int n = 0;
        for (const Obs* o : set) if (o->kind == 0) { mx += o->x; my += o->y; ++n; }
        if (n >= 2) {
            mx /= n; my /= n;
            double sxx = 0, syy = 0, sxy = 0;
            for (const Obs* o : set) if (o->kind == 0) { sxx += (o->x - mx) * (o->x - mx); syy += (o->y - my) * (o->y - my); sxy += (o->x - mx) * (o->y - my); }
            const double th = 0.5 * std::atan2(2 * sxy, sxx - syy), nx = -std::sin(th), ny = std::cos(th);
            lineFromLevel = std::min(std::fabs(th), kPi - std::fabs(th));
            double t0 = 1e9, t1 = -1e9;
            for (const Obs* o : set) if (o->kind == 0) { const double t = (o->x - mx) * nx + (o->y - my) * ny; t0 = std::min(t0, t); t1 = std::max(t1, t); }
            across = t1 - t0;
        }
    }
    std::vector<std::array<double, 4>> namePts;
    for (const Obs* o : set) if (o->kind == 0) namePts.push_back({o->x, o->y, o->X, o->Y});
    const int places = distinctPlaces(namePts);   // (a navaid and the fix at it count once)
    const bool ptsOk = (int)names.size() >= 3 && places >= 3 && std::max(xmax - xmin, ymax - ymin) >= needSpread && (needSpread >= 0.25 || res.rms <= 0.006 || snapped >= 4) &&
                      // (in a line: only a final course well off level on a chart that comes out north up; a profile's row is level)
                      (across >= 0.06 || (lineFromLevel >= 25 * kPi / 180 && std::fabs(std::atan2(best.q, best.p)) <= 8 * kPi / 180));
    const bool mixOk = (int)names.size() >= 2 && sl + st >= 2 && std::max(xmax - xmin, ymax - ymin) >= 0.25;
    char b[200];
    std::snprintf(b, sizeof b, "%d name(s) (%d different, %d at their symbols), %d longitude and %d latitude label(s) agree, %.1f%% of its height apart",
                  sp, (int)names.size(), snapped, sl, st, res.rms * 100);
    res.how = b;
    if (!names.empty()) {   // (which, for the log)
        std::string list;
        for (const std::string& nm : names) { if (list.size() > 120) { list += ", ..."; break; } list += (list.empty() ? "" : ", ") + nm; }
        res.how += " [" + list + "]";
    }
    if (ex) {
        ex->have = sane(best); ex->fit = best; ex->pts.clear();
        for (const Obs* o : set) if (o->kind == 0) ex->pts.push_back({o->x, o->y, o->X, o->Y});

        ex->distinct = distinctPlaces(ex->pts);
    }
    const double rmsMax = diagram ? 0.02 : snapped >= 3 ? 0.015 : 0.03;
    if (!(gridOk || ptsOk || mixOk) || !sane(best) || res.rms > rmsMax) {   // (why, for the log)
        std::string why;
        if (!sane(best)) why += ", its scale or turn not an approach's (north up)";
        if (res.rms > rmsMax) why += ", too far apart";
        if (!(gridOk || ptsOk || mixOk)) {
            if (((int)names.size() < 3 || places < 3) && !(sl >= 2 && st >= 2)) why += ", too few";
            else if (std::max(xmax - xmin, ymax - ymin) < needSpread) why += ", too close together";
            else why += ", in a line";
        }
        res.how = "not placed (" + why.substr(2) + "): " + res.how; return res;
    }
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

// a runway drawn as its sides only: two close parallel lines (each its own path, or the long edges of an outline drawn around all the
// airport's runways at once, broken where others cross): one strip between them. edges: looked for (an approach's plan view)
void sidePairs(const std::vector<pdf::Shape>& shapes, double A, double minLen, double minRatio, std::vector<Strip>& st) {
    struct Seg { Cx a, b; double stroke; };
    std::vector<Seg> sg, caps;   // (caps: the short edges across a runway's ends)
    for (const pdf::Shape& sh : shapes) {
        if (sh.filled || sh.stroke <= 0 || sh.stroke >= 0.0012 || sh.pts.size() < 2) continue;   // (thin lines: a runway's sides, not a runway)
        const size_t n = sh.pts.size();
        for (size_t i = 0; i < n; ++i) {
            if (i + 1 == n && n < 4) break;   // (an outline's closing edge: only a polygon's)
            const auto& p = sh.pts[i]; const auto& q = sh.pts[(i + 1) % n];
            const Cx a(p.first * A, p.second), b(q.first * A, q.second);
            const double l = std::abs(b - a);
            if (l >= 0.003) sg.push_back({a, b, sh.stroke});
            if (l >= 0.0005 && l <= 0.008 && caps.size() < 20000) caps.push_back({a, b, sh.stroke});
        }
        if (sg.size() > 4000) break;
    }
    // (a runway's end: an edge across it there, as long as it's wide)
    auto capped = [&](const Cx& e, const Cx& u, double w) {
        for (const Seg& c : caps) {
            const Cx d = c.b - c.a; const double l = std::abs(d);
            if (std::fabs(l - w) > 0.0008 || std::fabs((std::conj(u) * (d / l)).real()) > 0.3) continue;
            if (std::abs((c.a + c.b) / 2.0 - e) <= 0.001) return true;
        }
        return false;
    };
    // (the pieces of one side, broken where another runway crosses it: one line)
    std::vector<bool> gone(sg.size(), false);
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t i = 0; i < sg.size(); ++i) {
            if (gone[i]) continue;
            for (size_t j = 0; j < sg.size(); ++j) {
                if (j == i || gone[j]) continue;
                const Cx di = sg[i].b - sg[i].a; const double li = std::abs(di); const Cx ui = di / li;
                const Cx dj = sg[j].b - sg[j].a; const double lj = std::abs(dj);
                if (std::fabs((std::conj(ui) * (dj / lj)).imag()) > std::sin(1.5 * kPi / 180)) continue;
                auto perp = [&](const Cx& p) { return std::fabs((std::conj(ui) * (p - sg[i].a)).imag()); };
                if (perp(sg[j].a) > 0.0006 || perp(sg[j].b) > 0.0006) continue;
                auto along = [&](const Cx& p) { return (std::conj(ui) * (p - sg[i].a)).real(); };
                const double b0 = std::min(along(sg[j].a), along(sg[j].b)), b1 = std::max(along(sg[j].a), along(sg[j].b));
                if (b0 > li + 0.006 || b1 < -0.006) continue;
                const double n0 = std::min(0.0, b0), n1 = std::max(li, b1);
                sg[i] = {sg[i].a + ui * n0, sg[i].a + ui * n1, std::max(sg[i].stroke, sg[j].stroke)};
                gone[j] = true; merged = true;
            }
        }
    }
    std::vector<Seg> ln;
    for (size_t i = 0; i < sg.size(); ++i) if (!gone[i] && std::abs(sg[i].b - sg[i].a) >= minLen) ln.push_back(sg[i]);
    for (size_t i = 0; i < ln.size(); ++i)
        for (size_t j = i + 1; j < ln.size(); ++j) {
            const Cx di = ln[i].b - ln[i].a; const double li = std::abs(di); const Cx ui = di / li;
            const Cx dj = ln[j].b - ln[j].a; const double lj = std::abs(dj);
            if (std::fabs((std::conj(ui) * (dj / lj)).imag()) > std::sin(1.5 * kPi / 180)) continue;
            auto rel = [&](const Cx& p) { return std::conj(ui) * (p - ln[i].a); };
            const Cx ra = rel(ln[j].a), rb = rel(ln[j].b);
            const double d = (ra.imag() + rb.imag()) / 2;   // (how far apart: the runway's width as drawn)
            if (std::fabs(d) < 0.0008 || std::fabs(d) > 0.006 || std::fabs(ra.imag() - rb.imag()) > 0.0006) continue;
            const double b0 = std::min(ra.real(), rb.real()), b1 = std::max(ra.real(), rb.real());
            const double o0 = std::max(0.0, b0), o1 = std::min(li, b1);
            if (o1 - o0 < 0.85 * std::max(li, lj)) continue;   // (both sides the runway's length)
            const double s0 = (0 + b0) / 2, s1 = (li + b1) / 2, w = std::fabs(d) + std::max(ln[i].stroke, ln[j].stroke);
            if (s1 - s0 < minLen || (s1 - s0) / w < minRatio) continue;
            const Cx nrm = ui * Cx(0, d / 2), e0 = ln[i].a + ui * s0 + nrm, e1 = ln[i].a + ui * s1 + nrm;
            if (!capped(e0, ui, std::fabs(d)) || !capped(e1, ui, std::fabs(d))) continue;   // (two runways side by side: no edge across them)
            st.push_back({e0, e1, w});
        }
}

std::vector<Strip> stripsOf(const std::vector<pdf::Shape>& shapes, double A, double minLen, double minRatio, size_t cap, double minW, bool edges = false) {
    std::vector<Strip> st;
    if (edges) sidePairs(shapes, A, minLen, minRatio, st);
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
        // (its width: filled, its own; an outline of four corners or more (a runway drawn hollow), its own too; a line, its stroke)
        const bool outline = !sh.filled && sh.pts.size() >= 4 && t1 - t0 > 2 * sh.stroke;
        const double len = s1 - s0, w = (sh.filled || outline ? t1 - t0 : 0) + sh.stroke, tm = (t0 + t1) / 2;
        if (len < minLen || w < minW || w > 0.035 || len / w < minRatio) continue;   // (long and thin, but not a hairline: a runway)
        double cx = mx - tm * dy, cy = my + tm * dx, wOut = w, b0 = 0, b1 = 0;
        // (a filled shape, or an outline: its middle line found across it at many places along it, the places where something drawn with it
        // (a taxiway's stub, a pad, a hold line) makes it wider left out; its bounding box's middle would sit off the runway's)
        if ((sh.filled || outline) && sh.pts.size() >= 4) {
            const size_t n = sh.pts.size();
            std::vector<double> ss(n), ts(n);
            for (size_t i = 0; i < n; ++i) { const double ex = sh.pts[i].first * A - mx, ey = sh.pts[i].second - my; ss[i] = ex * dx + ey * dy; ts[i] = -ex * dy + ey * dx; }
            struct Sec { double s, mid, w; };
            std::vector<Sec> secs;
            const int K = 41;
            for (int k = 1; k < K; ++k) {
                const double sc = s0 + (s1 - s0) * k / K;
                double lo = 1e9, hi = -1e9; int hits = 0;
                for (size_t i = 0; i < n; ++i) {
                    const size_t j = (i + 1) % n;
                    if ((ss[i] - sc) * (ss[j] - sc) > 0 || ss[i] == ss[j]) continue;
                    const double t = ts[i] + (sc - ss[i]) / (ss[j] - ss[i]) * (ts[j] - ts[i]);
                    lo = std::min(lo, t); hi = std::max(hi, t); ++hits;
                }
                if (hits >= 2 && hi > lo) secs.push_back({sc, (lo + hi) / 2, hi - lo});
            }
            if (secs.size() >= 8) {
                std::vector<double> ws; for (const Sec& q : secs) ws.push_back(q.w);
                std::nth_element(ws.begin(), ws.begin() + (long)ws.size() / 2, ws.end());
                const double wMed = ws[ws.size() / 2];
                double S = 0, Ss = 0, St = 0, Sss = 0, Sst = 0;
                for (const Sec& q : secs) {
                    if (q.w > 1.15 * wMed || q.w < 0.6 * wMed) continue;   // (wider there: something drawn with it; narrower: its end's taper)
                    S += 1; Ss += q.s; St += q.mid; Sss += q.s * q.s; Sst += q.s * q.mid;
                }
                const double den = S * Sss - Ss * Ss;
                if (S >= 6 && den > 1e-18) {
                    b1 = (S * Sst - Ss * St) / den; b0 = (St - b1 * Ss) / S;
                    if (std::fabs(b1) < 0.02) { cx = mx; cy = my; wOut = wMed + (outline ? sh.stroke : 0); }
                    else b0 = b1 = 0;
                }
            }
        }
        if (b0 == 0 && b1 == 0) st.push_back({Cx(cx + s0 * dx, cy + s0 * dy), Cx(cx + s1 * dx, cy + s1 * dy), w});
        else {
            auto at = [&](double s) { const double t = b0 + b1 * s; return Cx(cx + s * dx - t * dy, cy + s * dy + t * dx); };
            st.push_back({at(s0), at(s1), wOut});
        }
    }
    // a runway drawn in pieces (split where others cross it), or twice (filled and outlined): one strip. The gap: a crossing runway's
    // width at most (in a plan view, small: so a runway isn't joined to the approach course drawn on from its end)
    const double gap = edges ? 0.004 : 0.03;
    for (bool merged = true; merged;) {
        merged = false;
        for (size_t i = 0; i < st.size() && !merged; ++i)
            for (size_t j = i + 1; j < st.size() && !merged; ++j) {
                const Cx di = st[i].b - st[i].a, dj = st[j].b - st[j].a;
                const double li = std::abs(di), lj = std::abs(dj);
                const Cx ui = di / li;
                const double cosA = std::fabs((std::conj(ui) * (dj / lj)).real());
                if (cosA < std::cos(2 * kPi / 180)) continue;
                // (on one line: within half the wider one's width of it. A shape beside a runway, a shoulder or a parallel taxiway's
                // edge, is not merged into it: the strip would take one or the other's line and sit off the runway's middle)
                auto perp = [&](const Cx& p) { return std::fabs((std::conj(ui) * (p - st[i].a)).imag()); };
                const double tolP = 0.5 * std::max(st[i].w, st[j].w);
                if (perp(st[j].a) > tolP || perp(st[j].b) > tolP) continue;
                auto along = [&](const Cx& p) { return (std::conj(ui) * (p - st[i].a)).real(); };
                const double a0 = 0, a1 = li, b0 = std::min(along(st[j].a), along(st[j].b)), b1 = std::max(along(st[j].a), along(st[j].b));
                if (b0 > a1 + gap || b1 < a0 - gap) continue;
                const double n0 = std::min(a0, b0), n1 = std::max(a1, b1);
                // (its line: the bigger piece's, the runway itself rather than a bit drawn with it)
                const bool jBig = lj * st[j].w > li * st[i].w;
                const Cx base = jBig ? st[j].a : st[i].a;
                const double off = (std::conj(ui) * (base - st[i].a)).imag();
                const Cx sh = ui * Cx(0, off);
                Strip m{st[i].a + ui * n0 + sh, st[i].a + ui * n1 + sh, std::max(st[i].w, st[j].w)};
                st[i] = m; st.erase(st.begin() + (long)j); merged = true;
            }
    }
    std::sort(st.begin(), st.end(), [](const Strip& a, const Strip& b) { return std::abs(a.b - a.a) > std::abs(b.b - b.a); });
    if (st.size() > cap) st.resize(cap);
    return st;
}
}   // namespace

// a long thin box with words along most of it (a chart's dates down its side, "AK, 29 OCT 2026 to 24 DEC 2026", on a tinted band): a
// label's box, not a runway. A runway's own words ("7500 X 150") cover a little of it
void dropTextBoxes(std::vector<Strip>& st, const std::vector<pdf::Word>& words, double A) {
    st.erase(std::remove_if(st.begin(), st.end(), [&](const Strip& s) {
        const double L = std::abs(s.b - s.a);
        if (L <= 0) return false;
        const Cx u = (s.b - s.a) / L;
        std::vector<std::pair<double, double>> iv;
        for (const pdf::Word& w : words) {
            const Cx c((w.u0 + w.u1) / 2 * A, (w.v0 + w.v1) / 2);
            const Cx r = std::conj(u) * (c - s.a);
            if (std::fabs(r.imag()) > s.w / 2 + 0.002 || r.real() < 0 || r.real() > L) continue;
            double lo = 1e9, hi = -1e9;   // (its box's extent along the strip)
            for (int k = 0; k < 4; ++k) {
                const Cx q = std::conj(u) * (Cx((k & 1 ? w.u1 : w.u0) * A, k & 2 ? w.v1 : w.v0) - s.a);
                lo = std::min(lo, q.real()); hi = std::max(hi, q.real());
            }
            iv.push_back({std::max(0.0, lo), std::min(L, hi)});
        }
        std::sort(iv.begin(), iv.end());
        double cov = 0, end = -1;
        for (const auto& i : iv) {
            if (i.second <= end) continue;
            cov += i.second - std::max(i.first, end); end = i.second;
        }
        return cov > 0.5 * L;
    }), st.end());
}

Result place(const Input& in) {
    TextFit tf;
    Result text = placeByText(in, &tf);
    const bool diagram = in.chartType == 3;
    // an approach placed by fewer than five names only once its plan view's runways confirm it (a wrong fit of a few names is worse than
    // none)
    auto unconfirmed = [&](Result r, const char* why) {
        if (!diagram && r.ok && tf.distinct < 5) { r.ok = false; r.how = std::string("not placed (fewer than five places named, ") + why + "): " + r.how; }
        else if (!diagram && !r.ok && r.how.find(why) == std::string::npos) r.how += std::string("; ") + why;
        return r;
    };
    if (!placeable(in.chartType) || in.shapes.empty() || in.rwyEnds.empty()) return unconfirmed(text, "no runways to confirm them");
    const double A = in.aspect, X0 = chartfox::mercX(in.aptLon), Y0 = chartfox::mercY(in.aptLat), cosLat = std::cos(in.aptLat * kPi / 180);
    // (a diagram's runways: long; an approach's, in its plan view at its scale: short, a little thick)
    std::vector<Strip> strips = diagram ? stripsOf(in.shapes, A, 0.04, 6, 30, 0.0025) : stripsOf(in.shapes, A, 0.008, 4, 3000, 0.0012, true);
    dropTextBoxes(strips, in.words, A);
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
    struct Pair { int s, r; bool flip; double err; Strip st; };   // (st: the strip as matched: a diagram's drawn longer than the runway, its runway's part)
    auto match = [&](const Cx& T, const Cx& C, double tol, std::vector<Pair>& out) {
        out.clear();
        // each strip one runway's, the closest pairs first (so a runway is never taken for its parallel neighbour when that one's line
        // is drawn too); then an approach's plan view drawing two close parallel runways as one line: that line both's, fitted between
        // them, when it's as wide as they are apart
        struct Cand { int r, s; bool flip; double err; };
        std::vector<Cand> cs;
        std::vector<std::pair<Cx, Cx>> at(rw.size());
        for (int r = 0; r < (int)rw.size(); ++r) {
            const Cx ca = toChart(T, C, rw[(size_t)r].a), cb = toChart(T, C, rw[(size_t)r].b);
            at[(size_t)r] = {ca, cb};
            for (int s = 0; s < (int)strips.size(); ++s) {
                const double e0 = std::max(std::abs(strips[(size_t)s].a - ca), std::abs(strips[(size_t)s].b - cb));
                const double e1 = std::max(std::abs(strips[(size_t)s].a - cb), std::abs(strips[(size_t)s].b - ca));
                if (std::min(e0, e1) < tol) cs.push_back({r, s, e1 < e0, std::min(e0, e1)});
            }
        }
        std::sort(cs.begin(), cs.end(), [](const Cand& x, const Cand& y) { return x.err < y.err; });
        std::vector<int> rOf(strips.size(), -1);
        std::vector<bool> rDone(rw.size(), false);
        for (const Cand& c : cs) {
            if (rDone[(size_t)c.r] || rOf[(size_t)c.s] >= 0) continue;
            rDone[(size_t)c.r] = true; rOf[(size_t)c.s] = c.r;
            out.push_back({c.s, c.r, c.flip, c.err, strips[(size_t)c.s]});
        }
        // a diagram's runway drawn longer than it is (an overrun, a blast pad or a stopway drawn on with it, at either end or both, the
        // whole one shape): matched when X-Plane's runway lies along the strip's middle line and within it, the strip its runway's part
        if (diagram)
            for (int r = 0; r < (int)rw.size(); ++r) {
                if (rDone[(size_t)r]) continue;
                const Cx ca = at[(size_t)r].first, cb = at[(size_t)r].second;
                const double lr = std::abs(cb - ca);
                if (lr <= 0) continue;
                int bs = -1; double be = 1e9; Strip bst;
                for (int s = 0; s < (int)strips.size(); ++s) {
                    if (rOf[(size_t)s] >= 0) continue;
                    const Strip& st = strips[(size_t)s];
                    const double ls = std::abs(st.b - st.a);
                    if (ls <= lr * 1.02 || ls > lr * 1.7) continue;   // (longer than it, but not much more: its runway's, not a taxiway's)
                    const Cx u = (st.b - st.a) / ls;
                    const Cx pa = std::conj(u) * (ca - st.a), pb = std::conj(u) * (cb - st.a);   // (along it, across it)
                    const double across = std::max(std::fabs(pa.imag()), std::fabs(pb.imag()));
                    if (across > std::min(tol, 0.5 * st.w + 0.004)) continue;
                    const double lo = std::min(pa.real(), pb.real()), hi = std::max(pa.real(), pb.real());
                    if (lo < -0.004 || hi > ls + 0.004) continue;   // (the runway within the strip, not running on past it)
                    if (std::fabs((std::conj(u) * ((cb - ca) / lr)).imag()) > std::sin(2 * kPi / 180)) continue;
                    if (across < be) { be = across; bs = s; bst = {st.a + u * pa.real(), st.a + u * pb.real(), st.w}; }
                }
                if (bs < 0) continue;
                rDone[(size_t)r] = true; rOf[(size_t)bs] = r;
                out.push_back({bs, r, false, be, bst});   // (its ends: X-Plane's a and b, in order)
            }
        if (!diagram)
            for (const Cand& c : cs) {
                if (rDone[(size_t)c.r] || rOf[(size_t)c.s] < 0) continue;
                const auto& o = at[(size_t)rOf[(size_t)c.s]]; const auto& me = at[(size_t)c.r];
                const Cx u = (o.second - o.first) / std::abs(o.second - o.first);
                const double sep = std::fabs((std::conj(u) * ((me.first + me.second) / 2.0 - o.first)).imag());
                if (strips[(size_t)c.s].w < 0.7 * sep) continue;   // (a line narrower than the two are apart: one runway's only)
                rDone[(size_t)c.r] = true;
                out.push_back({c.s, c.r, c.flip, c.err, strips[(size_t)c.s]});
            }
    };
    auto refit = [&](const std::vector<Pair>& pr, Cx& T, Cx& C) {   // least squares over the matched ends
        std::vector<std::pair<Cx, Cx>> c;   // (conj of the chart point, the ground point)
        for (const Pair& p : pr) {
            const Strip& s = p.st; const Rwy& r = rw[(size_t)p.r];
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
    // the same, weighting where each runway's ends fall across it more than along it: a runway's line, as drawn, is where it is, but its
    // drawn ends can run on past X-Plane's (a blast pad or stopway drawn with it, one end only, say) and pull the fit across the runways
    // otherwise. (Along it still counts: runways all parallel are placed along by their ends alone.)
    auto refitAxis = [&](const std::vector<Pair>& pr, Cx& T, Cx& C, double wAlong, const std::vector<double>* endW = nullptr) {
        double M[4][5] = {};
        auto row = [&](const double j[4], double target, double w) {
            for (int a = 0; a < 4; ++a) { for (int b = 0; b < 4; ++b) M[a][b] += w * j[a] * j[b]; M[a][4] += w * j[a] * target; }
        };
        for (size_t pi = 0; pi < pr.size(); ++pi) {
            const Pair& p = pr[pi];
            const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
            const Cx ga = p.flip ? r.b : r.a, gb = p.flip ? r.a : r.b;
            if (std::abs(gb - ga) <= 0) continue;
            const Cx u = (gb - ga) / std::abs(gb - ga);
            for (int e = 0; e < 2; ++e) {
                const double wa = endW ? (*endW)[2 * pi + (size_t)e] : wAlong;
                const Cx w = std::conj(e ? st.b : st.a), W = e ? gb : ga;   // (W = T + C w: the ground point from the chart's)
                const double jx[4] = {1, 0, w.real(), -w.imag()}, jy[4] = {0, 1, w.imag(), w.real()};
                double ja[4], jl[4];
                for (int k = 0; k < 4; ++k) { ja[k] = u.real() * jx[k] + u.imag() * jy[k]; jl[k] = -u.imag() * jx[k] + u.real() * jy[k]; }
                row(ja, u.real() * W.real() + u.imag() * W.imag(), wa);
                row(jl, -u.imag() * W.real() + u.real() * W.imag(), 1.0);
            }
        }
        for (int c = 0; c < 4; ++c) {   // (Gauss-Jordan, pivoting)
            int pv = c;
            for (int r2 = c + 1; r2 < 4; ++r2) if (std::fabs(M[r2][c]) > std::fabs(M[pv][c])) pv = r2;
            if (std::fabs(M[pv][c]) < 1e-12 * (1 + std::fabs(M[0][0]))) return false;
            for (int k = 0; k < 5; ++k) std::swap(M[c][k], M[pv][k]);
            for (int r2 = 0; r2 < 4; ++r2) {
                if (r2 == c) continue;
                const double f = M[r2][c] / M[c][c];
                for (int k = c; k < 5; ++k) M[r2][k] -= f * M[c][k];
            }
        }
        const Cx t(M[0][4] / M[0][0], M[1][4] / M[1][1]), c(M[2][4] / M[2][2], M[3][4] / M[3][3]);
        if (!std::isfinite(t.real()) || !std::isfinite(t.imag()) || !std::isfinite(c.real()) || !std::isfinite(c.imag()) || std::abs(c) <= 0) return false;
        T = t; C = c;
        return true;
    };
    // its runways fitted: across them first, then along by the ends that don't run on past X-Plane's (a drawn shape can be longer than the
    // runway, a blast pad drawn with it; seldom shorter)
    auto fitRunways = [&](const std::vector<Pair>& pr, Cx& T, Cx& C) {
        if (pr.size() < 2) return refit(pr, T, C);
        Cx t = T, c = C;
        if (!refit(pr, t, c) || !refitAxis(pr, t, c, 0.05)) return false;
        std::vector<double> w(2 * pr.size(), 0.3);
        for (int it = 0; it < 4; ++it) {
            for (size_t pi = 0; pi < pr.size(); ++pi) {
                const Pair& p = pr[pi];
                const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
                const Cx ga = p.flip ? r.b : r.a, gb = p.flip ? r.a : r.b;
                const double L = std::abs(gb - ga);
                if (L <= 0) continue;
                const Cx u = (gb - ga) / L;
                double ext[2];
                for (int e = 0; e < 2; ++e) {
                    const Cx drawn = t + c * std::conj(e ? st.b : st.a), W = e ? gb : ga;
                    ext[e] = (std::conj(e ? u : -u) * (drawn - W)).real();   // (how far the drawn end runs on past X-Plane's)
                }
                // (one end of each at most let go, the one running on further: both let go, the fit could grow its scale freely)
                const int fe = ext[1] > ext[0] ? 1 : 0;
                w[2 * pi] = w[2 * pi + 1] = 0.3;
                if (ext[fe] > 0.015 * L) w[2 * pi + (size_t)fe] = 0.0;
            }
            if (!refitAxis(pr, t, c, 0.3, &w)) break;
        }
        T = t; C = c;
        return true;
    };
    // a matched runway's disagreement: across it, and along it where X-Plane's end is past the drawn one
    auto pairErrAxis = [&](const Pair& p, const Cx& T, const Cx& C) {
        const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
        const Cx ga = p.flip ? r.b : r.a, gb = p.flip ? r.a : r.b;
        const double L = std::abs(gb - ga);
        if (L <= 0) return 1.0;
        const Cx u = (gb - ga) / L;
        double se = 0;
        for (int e = 0; e < 2; ++e) {
            const Cx d = std::conj(e ? u : -u) * (T + C * std::conj(e ? st.b : st.a) - (e ? gb : ga));   // (ground units: along, across)
            const double along = d.real() > 0 ? 0 : d.real();
            se += along * along + d.imag() * d.imag();
        }
        return std::sqrt(se / 2) / std::abs(C);   // (back in the chart's heights)
    };
    if (!diagram) {   // ---- an approach: its runways in its plan view, as drawn, with its fixes' names: fitted together
        // from a first fit (T, C) and its names at their symbols (pts: x, y, X, Y): the runways looked for where it puts them, then each
        // runway end (weight 4) and name (1) fitted, the runways and names looked at again each time
        struct Joint { int places = 0, tight = 0, runways = 0, strips = 0; double nameRms = 1; };   // (tight: places whose names sit at their symbols)
        Joint jLast;   // (the last jointFrom's: to choose between fits that each agree, as two close parallel runways can)
        auto jointFrom = [&](Cx T, Cx C, const std::vector<std::array<double, 4>>& pts, Result& out) {
            jLast = Joint();
            std::vector<Pair> pr;
            match(T, C, 0.012, pr);
            if (pr.empty()) {   // (for the log: how near the nearest drawn line comes to where each runway would be)
                std::string closest;
                for (size_t r = 0; r < rw.size(); ++r) {
                    const Cx ca = toChart(T, C, rw[r].a), cb = toChart(T, C, rw[r].b);
                    double be = 1e9;
                    for (const Strip& st : strips) be = std::min(be, std::min(std::max(std::abs(st.a - ca), std::abs(st.b - cb)), std::max(std::abs(st.a - cb), std::abs(st.b - ca))));
                    char b[96]; std::snprintf(b, sizeof b, "%s%s %.1f%%", closest.empty() ? "" : ", ", in.rwyEnds[r].id.c_str(), be * 100); closest += b;
                }
                out.how = "its runways not found in its plan view (the nearest lines: " + closest + " of its height off; " + std::to_string(strips.size()) + " short lines)";
                return false;
            }
            std::vector<bool> nameIn(pts.size(), true);
            auto joint = [&]() {
                std::vector<std::pair<std::pair<Cx, Cx>, double>> c;
                // (two runways or more drawn: they set it, their four ends and more; the names, where a symbol was found near each, only
                // steady it: an FAA plan view's fixes on the final course are ticks across it with no symbol, their names beside them)
                const double wn = pr.size() >= 2 ? 0.0 : 1.0;
                for (size_t i = 0; i < pts.size(); ++i) if (nameIn[i]) c.push_back({{std::conj(Cx(pts[i][0], pts[i][1])), Cx(pts[i][2], pts[i][3])}, wn});
                for (const Pair& p : pr) {
                    const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
                    c.push_back({{std::conj(st.a), p.flip ? r.b : r.a}, 4.0}); c.push_back({{std::conj(st.b), p.flip ? r.a : r.b}, 4.0});
                }
                double sw = 0; Cx mu(0, 0), mw(0, 0);
                for (const auto& q : c) { sw += q.second; mu += q.second * q.first.first; mw += q.second * q.first.second; }
                if (sw <= 0) return false;
                mu /= sw; mw /= sw;
                Cx num(0, 0); double den = 0;
                for (const auto& q : c) { num += q.second * (q.first.second - mw) * std::conj(q.first.first - mu); den += q.second * std::norm(q.first.first - mu); }
                if (den <= 0) return false;
                C = num / den; T = mw - C * mu;
                return std::isfinite(C.real()) && std::isfinite(T.real());
            };
            std::vector<std::array<double, 4>> agree;
            for (int it = 0; it < 4; ++it) {
                if (!joint()) break;
                match(T, C, 0.006, pr);
                if (pr.empty()) break;
                agree.clear();
                for (size_t i = 0; i < pts.size(); ++i) {
                    const Cx z = toChart(T, C, Cx(pts[i][2], pts[i][3]));
                    nameIn[i] = std::abs(z - Cx(pts[i][0], pts[i][1])) <= 0.012;
                    if (nameIn[i]) agree.push_back(pts[i]);
                }
            }
            if (pr.size() >= 2) { Cx t = T, c = C; if (fitRunways(pr, t, c)) { T = t; C = c; } }
            {   // (its airport where its runways are drawn: a plan view's fixes are not quite to scale (Ketchikan's RNAV 29: its fixes 15 nm
                // out pulling its one runway 160 m off its own drawing), and the Map is looked at by its airport. Its turn and scale stay the
                // names' and runways' together; it's moved so its runways' middles fall on theirs)
                Cx dm(0, 0); int nm = 0;
                for (const Pair& p : pr) {
                    const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
                    dm += (r.a + r.b) / 2.0 - toGround(T, C, (st.a + st.b) / 2.0); ++nm;
                }
                if (nm) T += dm / (double)nm;
            }
            double se = 0, rmsR = 1; int ne = 0;
            for (const Pair& p : pr) {
                const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
                se += std::norm(st.a - toChart(T, C, p.flip ? r.b : r.a)) + std::norm(st.b - toChart(T, C, p.flip ? r.a : r.b)); ne += 2;
            }
            if (ne) rmsR = std::sqrt(se / ne);
            int places = distinctPlaces(agree);
            const int tight = places;
            if (pr.size() >= 2) {   // (set by its runways: a name beside where it puts that fix agrees too, by its label)
                std::vector<std::array<double, 4>> byLabel = agree;
                for (const auto& n : tf.all) if (std::abs(toChart(T, C, Cx(n[2], n[3])) - Cx(n[0], n[1])) <= 0.06) byLabel.push_back(n);
                const int pl = distinctPlaces(byLabel);
                if (pl > places) { places = pl; agree = byLabel; }
            }
            {
                double sn = 0;
                for (const auto& q : agree) sn += std::norm(toChart(T, C, Cx(q[2], q[3])) - Cx(q[0], q[1]));
                std::set<int> used;
                for (const Pair& p : pr) used.insert(p.s);
                jLast.places = places; jLast.tight = tight; jLast.runways = (int)pr.size(); jLast.strips = (int)used.size(); jLast.nameRms = agree.empty() ? 1 : std::sqrt(sn / (double)agree.size());
            }
            const double sheetM = std::abs(C) * cosLat;
            const Cx za = toChart(T, C, Cx(0, 0));
            const bool ok = !pr.empty() && places >= 2 && rmsR <= 0.004 && std::fabs(std::arg(C)) <= 20 * kPi / 180 && sheetM >= 20000 && sheetM <= 400000 &&
                            za.real() / A >= -0.12 && za.real() / A <= 1.12 && za.imag() >= -0.12 && za.imag() <= 1.12;
            char b[220];
            std::snprintf(b, sizeof b, "%d name(s) (%d place(s)) and %d runway(s) as drawn in its plan view agree (the runways' ends %.2f%% of its height apart)",
                          (int)agree.size(), places, (int)pr.size(), rmsR * 100);
            out = Result(); out.how = b;
            if (!ok) return false;
            out.ok = true; out.rms = rmsR; out.matches = (int)agree.size() + 2 * (int)pr.size();
            chartfox::GeoRef& g = out.geo;
            g.k = std::abs(C); g.angle = std::arg(C) * 180.0 / kPi; g.tx = T.real() + X0; g.ty = T.imag() + Y0;
            g.page = 1; g.pdfRotation = 0; g.autoPlaced = true;
            return true;
        };
        Result r1, r2;
        // (fits that each agree: the strongest by what is checked closely: runways each on a line of their own (two places' worth each),
        // and places whose names sit at their symbols; then places by their labels (loose: a label can stand an inch from its fix), then
        // runways, then its names the closest. Two close parallel runways can each be taken for the other, a fit then off by the distance
        // between them; and a final course drawn bold up to the threshold can be taken for both drawn as one line, a fit then off by a
        // runway's length (San Jose's RNAV 12R, more of its names near their labels by chance))
        Result best; Joint bestJ;
        std::vector<std::pair<Result, Joint>> seen;   // (every fit that agreed: the best checked against the others)
        auto consider = [&](const Result& r) {
            const Joint& j = jLast;
            seen.push_back({r, j});
            const int k = j.tight + 2 * j.strips, bk = bestJ.tight + 2 * bestJ.strips;
            // (as strong otherwise: its runways' ends the closer, by more than a little: they're drawn to scale where its fixes' symbols,
            // far out, may not be (Ketchikan's RNAV 29: its names a hair closer one way, its runway 150 m off); then its names the closer)
            const bool sameRest = j.places == bestJ.places && j.runways == bestJ.runways;
            const bool rwyCloser = sameRest && r.rms < best.rms - 0.0005, rwyFarther = sameRest && r.rms > best.rms + 0.0005;
            if (!best.ok || k > bk || (k == bk && (j.places > bestJ.places || (j.places == bestJ.places && (j.runways > bestJ.runways ||
                (j.runways == bestJ.runways && (rwyCloser || (!rwyFarther && j.nameRms < bestJ.nameRms - 1e-5)))))))) { best = r; bestJ = j; }
        };
        std::vector<std::pair<double, double>> mk;
        for (const pdf::Mark& m : in.marks) mk.push_back({m.u * A, m.v});
        // (its names at their symbols: the symbol nearest where a fit puts each place, near its name. A name stands beside its symbol;
        // fitted at their labels, a plan view of one short runway is pulled off it: Ketchikan's RNAV 29, 150 m)
        auto atSymbols = [&](const Cx& bT, const Cx& bC) {
            std::vector<std::array<double, 4>> pts;
            for (const auto& n : tf.all) {
                const Cx p = toChart(bT, bC, Cx(n[2], n[3]));
                double bd = 0.02; int bi = -1;
                for (size_t m = 0; m < mk.size(); ++m) {
                    const double dp = std::abs(Cx(mk[m].first, mk[m].second) - p), dl = std::hypot(mk[m].first - n[0], mk[m].second - n[1]);
                    if (dl < 0.10 && dp < bd) { bd = dp; bi = (int)m; }
                }
                if (bi >= 0) pts.push_back({mk[(size_t)bi].first, mk[(size_t)bi].second, n[2], n[3]});
            }
            return pts;
        };
        if (tf.have) {
            const Cx t0(tf.fit.tx, tf.fit.ty), c0(tf.fit.p, tf.fit.q);
            if (jointFrom(t0, c0, tf.pts, r1)) consider(r1);
            const std::vector<std::array<double, 4>> sp = atSymbols(t0, c0);
            Result rs;
            if (distinctPlaces(sp) >= 2 && jointFrom(t0, c0, sp, rs)) { rs.how += " (its names at their symbols)"; consider(rs); if (!r1.ok) r1 = rs; }
        }
        // ---- or found from its runways: each short strip as each runway (both ways round), north up, at an approach's scale; the one with
        // the most named places by their labels, then its names moved to their symbols and all fitted together
        {
            int bestN = 0; double bestAng = 1e9, bestScore = 10.5; Cx bT, bC; bool have = false;   // (at least one named place and two runways, or two places)
            struct ByRunways { Cx t, c; int n; double rms; };
            struct Seed { Cx t, c; double score; };
            std::vector<Seed> seeds;
            std::vector<ByRunways> byRunways;
            for (size_t s2 = 0; s2 < strips.size(); ++s2) {
                const Cx dz = std::conj(strips[s2].b - strips[s2].a);
                if (std::abs(dz) > 0.12) continue;   // (a runway in a plan view: short)
                for (size_t r = 0; r < rw.size(); ++r)
                    for (int f = 0; f < 2; ++f) {
                        const Cx ga = f ? rw[r].b : rw[r].a, gb = f ? rw[r].a : rw[r].b;
                        Cx c = (gb - ga) / dz;
                        const double sheetM = std::abs(c) * cosLat, ang = std::fabs(std::arg(c));
                        if (sheetM < 20000 || sheetM > 400000 || ang > 20 * kPi / 180) continue;
                        Cx t = ga - c * std::conj(strips[s2].a);
                        // (more runways where it puts them: all fitted, the fit closer; the names then looked for by their labels)
                        std::vector<Pair> pr0;
                        match(t, c, 0.012, pr0);
                        if (pr0.size() >= 2) {
                            Cx t2 = t, c2 = c;
                            if (refit(pr0, t2, c2) && std::fabs(std::arg(c2)) <= 20 * kPi / 180 && std::abs(c2) * cosLat >= 20000 && std::abs(c2) * cosLat <= 400000) { t = t2; c = c2; }
                        }
                        if (pr0.size() >= 2) {   // (two runways or more agreeing closely: kept, for a chart whose words are drawn as shapes)
                            double se = 0;
                            for (const Pair& p : pr0) {
                                const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
                                se += std::norm(st.a - toChart(t, c, p.flip ? r.b : r.a)) + std::norm(st.b - toChart(t, c, p.flip ? r.a : r.b));
                            }
                            const double rms = std::sqrt(se / (2.0 * pr0.size()));
                            if (rms <= 0.002 && std::fabs(std::arg(c)) <= 20 * kPi / 180 && std::abs(c) * cosLat >= 20000 && std::abs(c) * cosLat <= 400000)
                                byRunways.push_back({t, c, (int)pr0.size(), rms});
                        }
                        std::vector<std::array<double, 4>> byLabel;
                        for (const auto& n : tf.all) if (std::abs(toChart(t, c, Cx(n[2], n[3])) - Cx(n[0], n[1])) <= 0.09) byLabel.push_back(n);   // (a navaid's name in its box: an inch or so off)
                        const int places = distinctPlaces(byLabel);
                        const double score = places * 10.0 + (double)pr0.size();
                        if (score > bestScore || (score == bestScore && have && ang < bestAng)) { bestScore = score; bestN = places; bestAng = ang; bT = t; bC = c; have = true; }
                        if (score >= 10.5) seeds.push_back({t, c, score});
                    }
            }
            if (have && bestN >= 2) {
                // (the best-scored first, and the next ones too: a guess at a big scale can find more names by their labels than the right
                // one does by chance, but then its runways don't agree)
                std::vector<Seed> tops = seeds;
                std::stable_sort(tops.begin(), tops.end(), [](const Seed& x, const Seed& y) { return x.score > y.score; });
                if (tops.size() > 40) tops.resize(40);
                if (tops.empty()) tops.push_back({bT, bC, bestScore});
                for (const Seed& sd : tops) {
                    bT = sd.t; bC = sd.c;
                    const std::vector<std::array<double, 4>> pts = atSymbols(bT, bC);
                    Result rs;
                    if (jointFrom(bT, bC, pts, rs)) { rs.how += " (found from its runways)"; consider(rs); }
                    else if (r2.how.empty()) r2 = rs;
                }
            }
            if (best.ok) {
                // another fit as strong in every way but where it puts the chart (by more than 1% of its height about the airport): the
                // chart says no more for one than for the other, and a wrong fit is worse than none. A weaker one that far off: logged
                auto apart = [&](const chartfox::GeoRef& a, const chartfox::GeoRef& b) {
                    double w = 0;
                    const Cx Ta(a.tx - X0, a.ty - Y0), Ca = std::polar(a.k, a.angle * kPi / 180), Tb(b.tx - X0, b.ty - Y0), Cb = std::polar(b.k, b.angle * kPi / 180);
                    for (int i = 0; i < 4; ++i) {   // (the ground 3 km about the airport, on each chart)
                        const double an = i * kPi / 2;
                        const Cx g(3000 / cosLat * std::cos(an), 3000 / cosLat * std::sin(an));
                        w = std::max(w, std::abs(toChart(Ta, Ca, g) - toChart(Tb, Cb, g)));
                    }
                    return w;
                };
                const int bk = bestJ.tight + 2 * bestJ.strips;
                double runner = 0;
                for (const auto& o : seen) {
                    const double d = apart(o.first.geo, best.geo);
                    if (d <= 0.01) continue;
                    const Joint& j = o.second;
                    if (j.tight + 2 * j.strips == bk && j.places == bestJ.places && j.runways == bestJ.runways) {
                        char b[200]; std::snprintf(b, sizeof b, "not placed (two fits as strong, %.1f%% of its height apart): ", d * 100);
                        Result t = best; t.ok = false; t.how = b + best.how; return t;
                    }
                    runner = std::max(runner, d);
                }
                if (runner > 0) { char b[120]; std::snprintf(b, sizeof b, " (a weaker fit %.1f%% of its height away)", runner * 100); best.how += b; }
                return best;
            }
            // ---- by its runways alone, with no name to go by (a chart whose words are drawn as shapes): two runways or more agreeing
            // closely, north up, at an approach's scale, and only one such fit (an airport's sketch at another scale too: not placed)
            if (tf.all.empty() && !byRunways.empty()) {
                int most = 0;
                for (const ByRunways& b : byRunways) most = std::max(most, b.n);
                std::vector<ByRunways> fits;
                for (const ByRunways& b : byRunways) {
                    if (b.n < most) continue;
                    bool same = false;
                    for (const ByRunways& f : fits)
                        if (std::abs(b.c - f.c) < 0.01 * std::abs(f.c) && std::abs(toChart(b.t, b.c, Cx(0, 0)) - toChart(f.t, f.c, Cx(0, 0))) < 0.005) { same = true; break; }
                    if (!same) fits.push_back(b);
                }
                char b[200];
                if (fits.size() == 1) {
                    Cx T = fits[0].t, C = fits[0].c;
                    std::vector<Pair> pr;
                    for (int it = 0; it < 3; ++it) { match(T, C, 0.006, pr); Cx t2 = T, c2 = C; if (pr.size() < 2 || !refit(pr, t2, c2)) break; T = t2; C = c2; }
                    double se = 0; int ne = 0;
                    for (const Pair& p : pr) {
                        const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
                        se += std::norm(st.a - toChart(T, C, p.flip ? r.b : r.a)) + std::norm(st.b - toChart(T, C, p.flip ? r.a : r.b)); ne += 2;
                    }
                    const double rmsR = ne ? std::sqrt(se / ne) : 1;
                    const Cx za = toChart(T, C, Cx(0, 0));
                    std::snprintf(b, sizeof b, "by its runways alone: %d runway(s) as drawn in its plan view agree (their ends %.2f%% of its height apart)", (int)pr.size(), rmsR * 100);
                    if (pr.size() >= 2 && rmsR <= 0.002 && std::fabs(std::arg(C)) <= 20 * kPi / 180 && za.real() / A >= -0.12 && za.real() / A <= 1.12 && za.imag() >= -0.12 && za.imag() <= 1.12) {
                        Result res; res.ok = true; res.rms = rmsR; res.matches = 2 * (int)pr.size(); res.how = b;
                        chartfox::GeoRef& g = res.geo;
                        g.k = std::abs(C); g.angle = std::arg(C) * 180.0 / kPi; g.tx = T.real() + X0; g.ty = T.imag() + Y0;
                        g.page = 1; g.pdfRotation = 0; g.autoPlaced = true;
                        return res;
                    }
                } else std::snprintf(b, sizeof b, "by its runways alone: %d different fits of its runways (an airport sketch too?)", (int)fits.size());
                r2.how += r2.how.empty() ? b : std::string("; ") + b;
            }
        }
        Result t = unconfirmed(text, "its runways not confirmed in its plan view");
        if (!r1.how.empty()) t.how += "; from its fixes, with its runways: " + r1.how;
        if (!r2.how.empty()) t.how += "; from its runways: " + r2.how;
        return t;
    }
    // what a diagram's words say of a fit: its runway numbers by their runways' ends (beside them, or on along the runway from there: a
    // threshold can be displaced), its latitude and longitude labels by their lines. lab: thresholds with a number read (ok: one by its end)
    struct Says { int lab = 0, labOk = 0, grid = 0, gridOk = 0; };
    auto wordsSay = [&](const Cx& T, const Cx& C) {
        Says w;
        std::vector<std::pair<Cx, bool>> thr;   // (each threshold's ground point; a number by it)
        for (const auto& n : tf.all) {
            const Cx g(n[2], n[3]);
            {   // (a runway's number nowhere near any runway drawn, as in its data table, "RWY 10L-28R": no word on this fit either way. A
                // threshold's number stands off its end, on along its line (Ketchikan's "11", beyond its chevrons and centerline marks))
                const Cx L(n[0], n[1]);
                bool near = strips.empty();
                for (const Strip& st : strips) {
                    const double l = std::abs(st.b - st.a);
                    if (l <= 0) continue;
                    const Cx r = std::conj((st.b - st.a) / l) * (L - st.a);   // (along it, across it)
                    const double out = r.real() < 0 ? -r.real() : r.real() > l ? r.real() - l : 0;
                    if (std::fabs(r.imag()) <= 0.08 && out <= 0.15) near = true;
                }
                if (!near) continue;
            }
            int ti = -1;
            for (size_t i = 0; i < thr.size(); ++i) if (std::abs(thr[i].first - g) < 1e-9) ti = (int)i;
            if (ti < 0) { thr.push_back({g, false}); ti = (int)thr.size() - 1; }
            // (its runway in X-Plane: the end nearest the threshold, within 1 km, and the other end)
            double bd = 1e18; Cx e, o;
            for (const Rwy& r : rw) {
                const double da = std::abs(r.a - g) * cosLat, db = std::abs(r.b - g) * cosLat;
                if (da < bd) { bd = da; e = r.a; o = r.b; }
                if (db < bd) { bd = db; e = r.b; o = r.a; }
            }
            if (bd > 1000) continue;
            const Cx pe = toChart(T, C, e), po = toChart(T, C, o), L(n[0], n[1]);
            const double len = std::abs(po - pe);
            if (len <= 0) continue;
            const Cx u = (po - pe) / len, d = std::conj(u) * (L - pe);   // (along the runway from its end, across it)
            // (beside its end; on along the runway from there; or off its end on its line, past its chevrons and centerline marks)
            const bool by = std::abs(L - pe) <= 0.06 || (std::fabs(d.imag()) <= 0.04 && d.real() >= -0.06 && d.real() <= 0.45 * len) ||
                            (std::fabs(d.imag()) <= 0.025 && d.real() >= -0.13 && d.real() < 0);
            if (by) thr[(size_t)ti].second = true;
        }
        for (const auto& t : thr) { ++w.lab; w.labOk += t.second ? 1 : 0; }
        for (const auto& g : tf.grid) {
            const Cx W = T + C * std::conj(Cx(g[0], g[1]));
            const double r = std::fabs((g[2] == 1 ? W.real() : W.imag()) - g[3]) / std::abs(C);
            ++w.grid; w.gridOk += r <= 0.025 ? 1 : 0;
        }
        return w;
    };
    Cx T, C; std::vector<Pair> pairs; bool have = false;
    const bool one = rw.size() == 1;   // (an airport of one runway: any long shape fits it exactly; its words decide which)
    if (text.ok && !one) {   // from the labels' fit: its runways looked for where it puts them
        const double a = text.geo.angle * kPi / 180;
        C = std::polar(text.geo.k, a); T = Cx(text.geo.tx - X0, text.geo.ty - Y0);
        match(T, C, 0.06, pairs);
        have = !pairs.empty();
    }
    if (!have) {   // the runways alone: each strip as each runway, both ways round; the most runways agreeing (then north up the nearest)
        double bestScore = -1;
        // (one runway: the words by it, and the boldest long shape, before north up: a diagram can be drawn turned)
        size_t boldest = 0;
        for (size_t s = 1; s < strips.size() && s < 12; ++s)
            if (std::abs(strips[s].b - strips[s].a) * strips[s].w > std::abs(strips[boldest].b - strips[boldest].a) * strips[boldest].w) boldest = s;
        for (size_t s = 0; s < strips.size() && s < 12; ++s)
            for (size_t r = 0; r < rw.size(); ++r)
                for (int f = 0; f < 2; ++f) {
                    const Cx ga = f ? rw[r].b : rw[r].a, gb = f ? rw[r].a : rw[r].b;
                    const Cx dz = std::conj(strips[s].b - strips[s].a);
                    if (std::abs(dz) < 1e-9) continue;
                    const Cx c = (gb - ga) / dz, t = ga - c * std::conj(strips[s].a);
                    if (!sane(t, c)) continue;
                    std::vector<Pair> pr; match(t, c, 0.025, pr);
                    // (as many runways matched at a smaller scale to taxiways drawn as short strips: the boldest shapes the runways, and
                    // the closest fit, first)
                    double bold = 0, err = 0;
                    for (const Pair& p : pr) { bold += std::abs(strips[(size_t)p.s].b - strips[(size_t)p.s].a) * strips[(size_t)p.s].w; err += p.err; }
                    std::vector<double> bs;
                    for (size_t k = 0; k < strips.size() && k < 12; ++k) bs.push_back(std::abs(strips[k].b - strips[k].a) * strips[k].w);
                    std::sort(bs.rbegin(), bs.rend());
                    double top = 0;
                    for (size_t k = 0; k < pr.size() && k < bs.size(); ++k) top += bs[k];
                    double score = pr.size() + (top > 0 ? 0.5 * bold / top : 0) - (pr.empty() ? 0 : 5 * err / pr.size()) - std::fabs(std::arg(c)) / (10 * kPi);
                    if (one) { const Says w = wordsSay(t, c); score += 1.0 * w.labOk + 0.3 * w.gridOk + (s == boldest ? 0.2 : 0); }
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
    // a runway that disagrees with the others (drawn otherwise, or laid out otherwise in X-Plane's scenery) left out, two or more kept
    auto pairErr = [&](const Pair& p) { return pairErrAxis(p, T, C); };
    auto pairErrAcross = [&](const Pair& p) {   // (across it alone: a runway laid out elsewhere, not one drawn longer)
        const Strip& st = p.st; const Rwy& r = rw[(size_t)p.r];
        const Cx ga = p.flip ? r.b : r.a, gb = p.flip ? r.a : r.b;
        const double L = std::abs(gb - ga);
        if (L <= 0) return 1.0;
        const Cx u = (gb - ga) / L;
        const double e0 = (std::conj(u) * (T + C * std::conj(st.a) - ga)).imag(), e1 = (std::conj(u) * (T + C * std::conj(st.b) - gb)).imag();
        return std::sqrt((e0 * e0 + e1 * e1) / 2) / std::abs(C);
    };
    std::string left;
    while (pairs.size() >= 3) {   // (each left out in turn, the others fitted alone: the one whose leaving out fits the rest best)
        int bestW = -1; double bestRest = 1e9, bestOut = 0; Cx bt, bc;
        for (size_t w = 0; w < pairs.size(); ++w) {
            std::vector<Pair> rest = pairs; rest.erase(rest.begin() + (long)w);
            Cx t = T, c = C;
            if (!refit(rest, t, c) || !sane(t, c)) continue;
            const Cx keepT = T, keepC = C;
            T = t; C = c;
            double se2 = 0; for (const Pair& p : rest) { const double e = pairErrAcross(p); se2 += e * e; }
            const double restRms = std::sqrt(se2 / rest.size()), outErr = pairErrAcross(pairs[w]);
            T = keepT; C = keepC;
            if (restRms < bestRest) { bestRest = restRms; bestW = (int)w; bestOut = outErr; bt = t; bc = c; }
        }
        if (bestW < 0 || bestOut <= std::max(0.008, 3 * bestRest)) break;
        char lb[80]; std::snprintf(lb, sizeof lb, "%s%s %.1f%% off", left.empty() ? "" : ", ", in.rwyEnds[(size_t)pairs[(size_t)bestW].r].id.c_str(), bestOut * 100);
        left += lb;
        pairs.erase(pairs.begin() + bestW); T = bt; C = bc;
    }
    if (pairs.size() >= 2) { Cx t = T, c = C; if (fitRunways(pairs, t, c) && sane(t, c)) { T = t; C = c; } }
    double se = 0; int ne = 0;
    for (const Pair& p : pairs) { const double e = pairErr(p); se += 2 * e * e; ne += 2; }
    const double rms = ne ? std::sqrt(se / ne) : 1;
    const int n = (int)pairs.size();
    // enough: two runways or more agreeing, and its words not against them; one (an airport of one runway) by its numbers or its grid
    // labels, or with no words to go by, its strip the only one and near north up
    const Says say = wordsSay(T, C);
    const bool against = (say.lab >= (one ? 1 : 3) && say.labOk == 0) || (say.grid >= (one ? 3 : 4) && (one ? say.gridOk * 2 <= say.grid : say.gridOk == 0));
    const bool oneOk = n == 1 && one && ((say.labOk >= 1 || (say.gridOk >= 3 && say.gridOk * 2 > say.grid)) ||
                                         (say.lab == 0 && say.grid < 3 && strips.size() <= 2 && std::fabs(std::arg(C)) < 30 * kPi / 180));
    const bool ok = sane(T, C) && rms <= 0.012 && !against && (n >= 2 || oneOk);
    char b[400];
    std::snprintf(b, sizeof b, "%d of %d runway(s) matched to their drawn shapes (%d long shape(s)), %.1f%% of its height apart", n, (int)rw.size(), (int)strips.size(), rms * 100);
    if (!left.empty()) std::snprintf(b + std::strlen(b), sizeof b - std::strlen(b), " (left out: %s)", left.c_str());
    if (say.lab || say.grid)
        std::snprintf(b + std::strlen(b), sizeof b - std::strlen(b), "; by it: %d of %d runway number(s), %d of %d grid label(s)%s", say.labOk, say.lab, say.gridOk, say.grid,
                      against ? " (against it: not placed)" : "");
    if (!ok) { text.how += std::string("; ") + b; return text; }
    Result res;
    res.ok = true; res.rms = rms; res.matches = n * 2;
    res.how = std::string(b) + (text.ok ? " (from " + text.how + ")" : "");
    chartfox::GeoRef& g = res.geo;
    g.k = std::abs(C); g.angle = std::arg(C) * 180.0 / kPi; g.tx = T.real() + X0; g.ty = T.imag() + Y0;
    g.page = 1; g.pdfRotation = 0; g.autoPlaced = true;
    return res;
}

int runwaysAt(const Input& in, const chartfox::GeoRef& g, int* drawn) {
    if (drawn) *drawn = 0;
    if (in.chartType != 3 || in.rwyEnds.empty() || in.shapes.empty() || !(g.k > 0)) return -1;
    const double A = in.aspect, X0 = chartfox::mercX(in.aptLon), Y0 = chartfox::mercY(in.aptLat);
    std::vector<Strip> strips = stripsOf(in.shapes, A, 0.04, 6, 30, 0.0025);
    dropTextBoxes(strips, in.words, A);
    if (drawn) *drawn = (int)strips.size();
    if (strips.empty()) return -1;
    const Cx C = std::polar(g.k, g.angle * kPi / 180), T(g.tx - X0, g.ty - Y0);
    int n = 0;
    for (const auto& r : in.rwyEnds) {
        const Cx ca = toChart(T, C, Cx(chartfox::mercX(r.lonA) - X0, chartfox::mercY(r.latA) - Y0));
        const Cx cb = toChart(T, C, Cx(chartfox::mercX(r.lonB) - X0, chartfox::mercY(r.latB) - Y0));
        const double lr = std::abs(cb - ca);
        if (!(lr > 0) || !std::isfinite(lr)) continue;
        for (const Strip& st : strips) {
            const double ls = std::abs(st.b - st.a);
            if (ls <= 0) continue;
            const Cx u = (st.b - st.a) / ls;
            if (std::fabs((std::conj(u) * ((cb - ca) / lr)).imag()) > std::sin(5 * kPi / 180)) continue;   // (the same way)
            const Cx pa = std::conj(u) * (ca - st.a), pb = std::conj(u) * (cb - st.a);
            if (std::max(std::fabs(pa.imag()), std::fabs(pb.imag())) > 0.03) continue;                     // (on its line)
            if (std::max(pa.real(), pb.real()) < 0 || std::min(pa.real(), pb.real()) > ls) continue;       // (overlapping it)
            ++n; break;
        }
    }
    return n;
}

}   // namespace chartplace
}   // namespace xpt
