// The taxi guide's reading and routing (see taxiroute.h).
#include "taxiroute.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <queue>
#include <set>

namespace xpt {

namespace {

constexpr double kPiT = 3.14159265358979323846;

std::string upper(std::string s) { for (char& c : s) c = (char)std::toupper((unsigned char)c); return s; }

// edits between two words: letters changed, added, dropped or two swapped
int editDist(const std::string& a, const std::string& b) {
    const size_t n = a.size(), m = b.size();
    std::vector<std::vector<int>> d(n + 1, std::vector<int>(m + 1));
    for (size_t i = 0; i <= n; ++i) d[i][0] = (int)i;
    for (size_t j = 0; j <= m; ++j) d[0][j] = (int)j;
    for (size_t i = 1; i <= n; ++i)
        for (size_t j = 1; j <= m; ++j) {
            const int c = a[i - 1] == b[j - 1] ? 0 : 1;
            d[i][j] = std::min({d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + c});
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
        }
    return d[n][m];
}
bool allDigits(const std::string& s) { if (s.empty()) return false; for (char c : s) if (!std::isdigit((unsigned char)c)) return false; return true; }
bool allAlpha(const std::string& s) { if (s.empty()) return false; for (char c : s) if (!std::isalpha((unsigned char)c)) return false; return true; }
// a runway's name as typed, as the scenery writes it: "9" 09, "9l" 09L, "27 R" (joined before) 27R
std::string runwayForm(const std::string& t) {
    size_t i = 0;
    while (i < t.size() && std::isdigit((unsigned char)t[i])) ++i;
    if (i == 0 || i > 2) return std::string();
    const std::string num = t.substr(0, i), side = t.substr(i);
    if (!(side.empty() || side == "L" || side == "R" || side == "C")) return std::string();
    const int n = std::atoi(num.c_str());
    if (n < 1 || n > 36) return std::string();
    char b[8]; std::snprintf(b, sizeof b, "%02d%s", n, side.c_str());
    return b;
}
// a taxiway-like word: a letter or two, and up to two digits after (A, B3, AA, TB12)
bool taxiwayLike(const std::string& t) {
    size_t i = 0;
    while (i < t.size() && std::isalpha((unsigned char)t[i])) ++i;
    if (i == 0 || i > 2) return false;
    size_t j = i;
    while (j < t.size() && std::isdigit((unsigned char)t[j])) ++j;
    return j == t.size() && j - i <= 2;
}

// metres about a point (east, north)
struct Local {
    double lat0 = 0, lon0 = 0, kx = 1, ky = 110540.0;
    void at(double lat, double lon) { lat0 = lat; lon0 = lon; kx = std::cos(lat * kPiT / 180.0) * 111320.0; }
    void xy(double lat, double lon, double& x, double& y) const { x = (lon - lon0) * kx; y = (lat - lat0) * ky; }
    void ll(double x, double y, double& lat, double& lon) const { lon = lon0 + x / kx; lat = lat0 + y / ky; }
};
struct V2 { double x = 0, y = 0; };
double dist(V2 a, V2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
// a point's nearest on a segment: its fraction along (0..1) and the distance to it
double project(V2 p, V2 a, V2 b, double& t) {
    const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    t = l2 > 1e-9 ? std::max(0.0, std::min(1.0, ((p.x - a.x) * dx + (p.y - a.y) * dy) / l2)) : 0.0;
    return std::hypot(a.x + dx * t - p.x, a.y + dy * t - p.y);
}
double bearingOf(V2 a, V2 b) { double h = std::atan2(b.x - a.x, b.y - a.y) * 180.0 / kPiT; if (h < 0) h += 360; return h; }
double angDiff(double a, double b) { return std::remainder(b - a, 360.0); }   // b's direction from a's: + clockwise (right)
bool segCross(V2 p1, V2 p2, V2 q1, V2 q2, double& t) {   // where p1-p2 meets q1-q2 (t along p)
    const double rx = p2.x - p1.x, ry = p2.y - p1.y, sx = q2.x - q1.x, sy = q2.y - q1.y;
    const double den = rx * sy - ry * sx;
    if (std::fabs(den) < 1e-9) return false;
    const double qpx = q1.x - p1.x, qpy = q1.y - p1.y;
    t = (qpx * sy - qpy * sx) / den;
    const double u = (qpx * ry - qpy * rx) / den;
    return t >= 0 && t <= 1 && u >= 0 && u <= 1;
}

// a runway, in metres: its ends, its direction, its half width
struct RwyL { V2 a, b; double ux = 0, uy = 0, len = 0, half = 22; std::string idA, idB; };
bool inRwy(const RwyL& r, V2 p, double half, double& along, double& cross) {
    const double px = p.x - r.a.x, py = p.y - r.a.y;
    along = px * r.ux + py * r.uy; cross = r.uy * px - r.ux * py;
    return along > -30 && along < r.len + 30 && std::fabs(cross) < half;
}
// how far from its centreline a runway's hold short is (where the painted line is usually): FAA's 250 ft for an airliner's runway,
// less for a small one
double holdDistOf(const RwyL& r) { return r.half >= 20 ? 76.0 : r.half >= 12 ? 61.0 : 38.0; }

} // namespace

std::string taxiKey(const std::string& s) { std::string o; for (char c : s) if (std::isalnum((unsigned char)c)) o += (char)std::toupper((unsigned char)c); return o; }

std::vector<std::string> AtcRead::vias() const {
    std::vector<std::string> v;
    for (const AtcItem& i : items) if (i.kind == AtcItem::TAXIWAY) v.push_back(i.id);
    return v;
}

// ---- reading ATC's clearance -------------------------------------------------------------------------------------------------
// Words in any case and order ATC would give them: "taxi to runway 10L via B3 B A2 A A1, hold short 10R", "10L via B A", "B3 B
// cross 10R A hold short 10L", "gate F4 via A B". Typos are put right against the airport's own taxiway names and the words a
// clearance uses; what could not be read is listed so it is never dropped silently.
AtcRead readAtcRoute(const std::string& text, const AptGeo& g) {
    AtcRead out;
    // the airport's names: taxiways (by key), runway ends, stands
    std::map<std::string, std::string> twy;   // key, name
    for (const auto& e : g.taxiEdges) if (!e.runway && !e.name.empty()) twy[taxiKey(e.name)] = e.name;
    std::set<std::string> rwys;
    for (const auto& r : g.runways) { if (!r.water) { rwys.insert(upper(r.idA)); rwys.insert(upper(r.idB)); } }
    // the words, split at anything not a letter or digit; then "A 2" / "A-2" joined to A2, and "10 R" to 10R
    std::vector<std::string> raw, typedRaw;
    {
        std::string cur, curT;
        for (size_t i = 0; i <= text.size(); ++i) {
            const char c = i < text.size() ? text[i] : ' ';
            if (std::isalnum((unsigned char)c)) { cur += (char)std::toupper((unsigned char)c); curT += c; }
            else if (!cur.empty()) { raw.push_back(cur); typedRaw.push_back(curT); cur.clear(); curT.clear(); }
        }
    }
    static const std::map<std::string, std::string> kAbbrev = {
        {"HS", "HOLDSHORT"}, {"HOLDSHORT", "HOLDSHORT"}, {"HLD", "HOLD"}, {"HLDSHORT", "HOLDSHORT"}, {"SHRT", "SHORT"}, {"SHT", "SHORT"},
        {"CRS", "CROSS"}, {"XING", "CROSS"}, {"CROSSING", "CROSS"}, {"X", "CROSS"},
        {"RWY", "RUNWAY"}, {"RY", "RUNWAY"}, {"RW", "RUNWAY"}, {"RNWY", "RUNWAY"}, {"TWY", "TAXIWAY"}, {"TXY", "TAXIWAY"}, {"TXWY", "TAXIWAY"},
        {"GT", "GATE"}, {"PRKG", "PARKING"}, {"PKG", "PARKING"}, {"STD", "STAND"}};
    static const std::set<std::string> kQuiet = {"HS", "RWY", "RY", "RW", "TWY", "TXY", "XING", "X"};   // (abbreviations as ATC writes them: not "fixes")
    static const char* kWords[] = {"HOLD", "SHORT", "CROSS", "VIA", "TAXI", "TO", "RUNWAY", "TAXIWAY", "GATE", "STAND", "PARKING", "AND", "THEN",
                                   "ON", "AT", "LEFT", "RIGHT", "CONTINUE", "EXPECT", "FULL", "LENGTH", "INTERSECTION", "THE", "OF", "VIA", "STRAIGHT",
                                   "TURN", "RAMP", "APRON", "SPOT", "HOLDING", "POINT", "FOLLOW", "MONITOR", "CONTACT", "GROUND", "TOWER", "WHEN", "READY"};
    auto exactWord = [&](const std::string& t) { for (const char* k : kWords) if (t == k) return true; return false; };
    // joined: letters then digits, when that makes a known taxiway (or the digits could be nothing else); a runway's number and its side
    std::vector<std::string> toks, typedToks;
    for (size_t i = 0; i < raw.size(); ++i) {
        const std::string& t = raw[i];
        if (i + 1 < raw.size()) {
            const std::string& n = raw[i + 1];
            if (allAlpha(t) && t.size() <= 2 && allDigits(n) && n.size() <= 2 && !exactWord(t) && !kAbbrev.count(t) && twy.count(t + n)) {
                toks.push_back(t + n); typedToks.push_back(typedRaw[i] + "-" + typedRaw[i + 1]); ++i; continue;
            }
            if (allAlpha(t) && t.size() <= 2 && allDigits(n) && n.size() <= 2 && !exactWord(t) && !kAbbrev.count(t) && !rwys.count(runwayForm(n))) {
                toks.push_back(t + n); typedToks.push_back(typedRaw[i] + "-" + typedRaw[i + 1]); ++i; continue;
            }
            if (allDigits(t) && t.size() <= 2 && (n == "L" || n == "R" || n == "C")) {
                toks.push_back(t + n); typedToks.push_back(typedRaw[i] + " " + typedRaw[i + 1]); ++i; continue;
            }
        }
        toks.push_back(t); typedToks.push_back(typedRaw[i]);
    }
    // each word: a clearance word, a taxiway, a runway, a stand's name, or a typo of one of them
    enum { M_NONE, M_HOLD, M_CROSS, M_RWY, M_STAND, M_TO } mode = M_NONE;
    auto fix = [&](const std::string& typed, const std::string& read) {
        for (const auto& f : out.fixes) if (f.first == typed && f.second == read) return;
        out.fixes.push_back({typed, read});
    };
    auto standOf = [&](const std::string& t) -> std::string {   // a stand by its name: "F4", "GATE F4", "Stand 12"
        for (const auto& st : g.stands) {
            std::string k = taxiKey(st.name);
            for (const char* pre : {"GATE", "STAND", "PARKING", "RAMP", "SPOT"}) { const size_t L = std::strlen(pre); if (k.size() > L && k.compare(0, L, pre) == 0) { k = k.substr(L); break; } }
            if (k == t) return st.name;
        }
        return std::string();
    };
    for (size_t i = 0; i < toks.size(); ++i) {
        std::string t = toks[i];
        const std::string& typed = typedToks[i];
        // a clearance word (or its abbreviation, or a typo of one: crosss, hlod)
        auto lower = [](std::string v) { if (v == "HOLDSHORT") return std::string("hold short"); for (char& c : v) c = (char)std::tolower((unsigned char)c); return v; };
        std::string word;
        if (exactWord(t)) word = t;
        else if (kAbbrev.count(t) && !twy.count(t)) { word = kAbbrev.at(t); if (!kQuiet.count(t)) fix(typed, lower(word)); }   // ("hld" read as "hold")
        if (word.empty() && !twy.count(t) && runwayForm(t).empty() && t.size() >= 4) {
            int bd = 99; std::string bw;
            for (const char* k : kWords) { const int d = editDist(t, k); if (d < bd) { bd = d; bw = k; } }
            if (bd <= (t.size() >= 7 ? 2 : 1)) { word = bw; fix(typed, lower(bw)); }
        }
        if (!word.empty()) {
            if (word == "HOLD" || word == "HOLDSHORT" || word == "SHORT") mode = M_HOLD;   // ("short" alone: as hold short)
            else if (word == "CROSS") mode = M_CROSS;
            else if (word == "RUNWAY") { if (mode != M_HOLD && mode != M_CROSS) mode = M_RWY; }
            else if (word == "GATE" || word == "STAND" || word == "PARKING" || word == "RAMP" || word == "SPOT") mode = M_STAND;
            else if (word == "TO") mode = M_TO;
            else if (word == "VIA" || word == "TAXI" || word == "THEN" || word == "AND") { if (mode == M_RWY || mode == M_TO || mode == M_STAND) mode = M_NONE; }
            continue;
        }
        // a stand's name (after "gate", "stand", "to")
        if (mode == M_STAND || mode == M_TO) {
            const std::string st = standOf(t);
            if (!st.empty()) { AtcItem it; it.kind = AtcItem::STAND; it.id = st; it.typed = typed; out.items.push_back(it); out.stand = st; mode = M_NONE; continue; }
            if (mode == M_STAND) {   // not a stand here: said, not dropped
                AtcItem it; it.kind = AtcItem::STAND; it.id = t; it.typed = typed; it.missing = true; out.items.push_back(it); mode = M_NONE; continue;
            }
        }
        // a runway
        const std::string rf = runwayForm(t);
        if (!rf.empty() && (rwys.count(rf) || !twy.count(t))) {
            std::string id = rf;
            if (!rwys.count(id)) {   // not one of this airport's: its nearest (27 for 72, 10L for 10R is not a typo: only the number's digits swapped)
                for (const std::string& r : rwys) if (editDist(r, id) == 1 && r.size() == id.size()) { fix(typed, r); id = r; break; }
            }
            AtcItem it; it.typed = typed; it.id = id; it.missing = !rwys.count(id);
            if (mode == M_HOLD) it.kind = AtcItem::HOLD_SHORT;
            else if (mode == M_CROSS) it.kind = AtcItem::CROSS;
            else if (out.runway.empty()) { it.kind = AtcItem::RUNWAY; out.runway = id; }   // ("10L via B A", "runway 10L", "to 10L")
            else it.kind = AtcItem::HOLD_SHORT;   // (another runway, said with no word: held short of, to be safe)
            out.items.push_back(it);
            continue;   // (the mode holds: "hold short 10L and 10R", "cross 10R 10L")
        }
        mode = mode == M_HOLD || mode == M_CROSS ? M_NONE : mode;
        // a taxiway: as the scenery names it, else the nearest name (a letter doubled, dropped or swapped), else not in the scenery
        AtcItem it; it.kind = AtcItem::TAXIWAY; it.typed = typed;
        if (twy.count(t)) { it.id = twy[t]; out.items.push_back(it); continue; }
        int bd = 99, nBest = 0; std::string bn;
        for (const auto& kv : twy) {
            const int d = editDist(t, kv.first);
            if (d < bd) { bd = d; bn = kv.second; nBest = 1; } else if (d == bd) ++nBest;
        }
        if (bd <= (t.size() >= 4 ? 2 : 1) && nBest == 1 && taxiwayLike(t)) {
            it.id = bn; it.fixed = true; it.unsure = true; fix(typed, bn + " (no " + t + " here)");
            out.items.push_back(it); continue;
        }
        if (taxiwayLike(t)) { it.id = t; it.missing = true; out.items.push_back(it); fix(typed, "(not in this scenery)"); continue; }
        fix(typed, "");   // (not understood: left out, and said)
    }
    // "hold short 10L" with no runway named: the runway to taxi to, its hold short the end
    if (out.runway.empty() && out.stand.empty())
        for (auto it = out.items.rbegin(); it != out.items.rend(); ++it) if (it->kind == AtcItem::HOLD_SHORT && !it->missing) { out.runway = it->id; break; }
    return out;
}

// ---- the route ------------------------------------------------------------------------------------------------------------------
TaxiRoute planTaxi(const AptGeo& g, double lat, double lon, float hdgTrue, const TaxiDest& dest, const AtcRead* atc) {
    TaxiRoute R;
    Local L; L.at(g.lat, g.lon);
    auto xyOf = [&](double la, double lo) { V2 v; L.xy(la, lo, v.x, v.y); return v; };
    const V2 me = xyOf(lat, lon);
    // the runways, in metres
    std::vector<RwyL> rw;
    for (const auto& r : g.runways) {
        if (r.water) continue;
        double la1, lo1, la2, lo2; latLonOf(r.a, la1, lo1); latLonOf(r.b, la2, lo2);
        RwyL x; x.a = xyOf(la1, lo1); x.b = xyOf(la2, lo2); x.len = dist(x.a, x.b);
        if (x.len < 50) continue;
        x.ux = (x.b.x - x.a.x) / x.len; x.uy = (x.b.y - x.a.y) / x.len; x.half = std::max(5.0, r.widthM * 0.5); x.idA = r.idA; x.idB = r.idB;
        rw.push_back(x);
    }
    // where to: a point in metres, and for a runway which one and from which end
    int dRwy = -1; bool dFromB = false;
    V2 target;
    std::string standName;
    if (dest.kind == 1) {
        for (size_t i = 0; i < rw.size(); ++i) {
            if (upper(rw[i].idA) == upper(dest.id)) { dRwy = (int)i; dFromB = false; }
            else if (upper(rw[i].idB) == upper(dest.id)) { dRwy = (int)i; dFromB = true; }
        }
        if (dRwy < 0) { R.notes.push_back("Runway " + dest.id + " is not at this airport in the scenery."); return R; }
        target = dFromB ? rw[(size_t)dRwy].b : rw[(size_t)dRwy].a;
        R.to = "Runway " + (dFromB ? rw[(size_t)dRwy].idB : rw[(size_t)dRwy].idA);
    } else if (dest.kind == 2) {
        bool found = false;
        for (const auto& st : g.stands) if (taxiKey(st.name) == taxiKey(dest.id)) { double la, lo; latLonOf(st.p, la, lo); target = xyOf(la, lo); standName = st.name; found = true; break; }
        if (!found) { R.notes.push_back(dest.id + " is not one of this scenery's stands."); return R; }
        R.to = standName;
    } else if (dest.kind == 3) { target = xyOf(dest.lat, dest.lon); R.to = dest.id.empty() ? "The point chosen" : dest.id; }
    else return R;

    // the network, in metres
    const size_t nN = g.taxiNodes.size(), nE = g.taxiEdges.size();
    std::vector<V2> np(nN);
    for (size_t i = 0; i < nN; ++i) np[i] = xyOf(g.taxiNodes[i].lat, g.taxiNodes[i].lon);
    std::vector<double> elen(nE);
    std::vector<int> erwy(nE, -1);   // the runway an edge is on or reaches into
    for (size_t e = 0; e < nE; ++e) {
        const V2 a = np[(size_t)g.taxiEdges[e].a], b = np[(size_t)g.taxiEdges[e].b];
        elen[e] = std::max(0.5, dist(a, b));
        for (size_t r = 0; r < rw.size() && erwy[e] < 0; ++r)
            for (double f : {0.0, 0.25, 0.5, 0.75, 1.0}) { double al, cr; if (inRwy(rw[r], V2{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f}, rw[r].half + 2, al, cr)) { erwy[e] = (int)r; break; } }
    }
    // the nearest point on the network to a place (not on a runway, unless there is nothing else near)
    auto nearestEdge = [&](V2 p, double& t, double& d, bool allowRunway) {
        int best = -1; d = 1e18; t = 0;
        for (size_t e = 0; e < nE; ++e) {
            if (!allowRunway && (g.taxiEdges[e].runway)) continue;
            double tt; const double dd = project(p, np[(size_t)g.taxiEdges[e].a], np[(size_t)g.taxiEdges[e].b], tt);
            if (dd < d) { d = dd; best = (int)e; t = tt; }
        }
        return best;
    };

    // where from: a stand (the aircraft on it), else the aircraft
    for (const auto& st : g.stands) { double la, lo; latLonOf(st.p, la, lo); if (dist(xyOf(la, lo), me) < 35) { R.from = st.name; R.atStand = true; break; } }
    if (R.from.empty()) R.from = "Here";

    // the destination runway's way in: the entry nearest its threshold (a full-length departure)
    auto runwayEntry = [&](int r, bool fromB, int& node, bool& onRunway) {
        const RwyL& x = rw[(size_t)r];
        node = -1; onRunway = false;
        double best = 1e18;
        for (size_t e = 0; e < nE; ++e) {
            if (g.taxiEdges[e].runway) continue;
            for (int end = 0; end < 2; ++end) {
                const int in = end ? g.taxiEdges[e].b : g.taxiEdges[e].a, out = end ? g.taxiEdges[e].a : g.taxiEdges[e].b;
                double al, cr, al2, cr2;
                if (!inRwy(x, np[(size_t)in], x.half + 3, al, cr) || inRwy(x, np[(size_t)out], x.half + 3, al2, cr2)) continue;   // (a way in: from outside onto it)
                const double fromThr = fromB ? x.len - al : al;
                if (fromThr < -40) continue;
                if (fromThr < best) { best = fromThr; node = in; onRunway = true; }
            }
        }
        if (node >= 0) return;
        // none in the network (its runway not joined): the taxiway node nearest its threshold beside it
        for (size_t i = 0; i < nN; ++i) {
            double al, cr;
            if (!inRwy(x, np[i], x.half + 160, al, cr) || inRwy(x, np[i], x.half + 3, al, cr)) continue;
            const double fromThr = fromB ? x.len - al : al;
            if (fromThr < -40) continue;
            const double score = fromThr + std::fabs(cr);
            if (score < best) { best = score; node = (int)i; }
        }
    };

    // the pieces of the route, as it is put together
    std::vector<V2> P; std::vector<TaxiSeg> S;
    auto addPt = [&](V2 p, const TaxiSeg& sg) { if (!P.empty() && dist(P.back(), p) < 0.3) return; if (!P.empty()) S.push_back(sg); P.push_back(p); };

    const bool noNet = nE == 0;
    double tStart = 0, dStart = 1e18;
    const int eStart = noNet ? -1 : nearestEdge(me, tStart, dStart, true);
    if (noNet || dStart > 400) {   // no taxi network here (or none near): a straight line, and the runway's hold short
        R.noNetwork = true;
        R.notes.push_back("This scenery has no taxi network here: only a straight line is drawn. Plan from the airport's chart.");
        P.push_back(me);
        V2 end = target;
        if (dRwy >= 0) {   // to the hold short beside the threshold, on the aircraft's side
            const RwyL& x = rw[(size_t)dRwy];
            double al, cr; inRwy(x, me, 1e9, al, cr);
            const double hd = holdDistOf(x), s = cr >= 0 ? 1.0 : -1.0;
            const double thrAl = dFromB ? x.len - 30 : 30;
            end = V2{x.a.x + x.ux * thrAl + x.uy * hd * s, x.a.y + x.uy * thrAl - x.ux * hd * s};
        }
        TaxiSeg sg; sg.q = 2; addPt(end, sg);
    } else {
        // the start: on the network at the nearest point (a lead-out from a stand, or a straight line from off the layout)
        const auto& E0 = g.taxiEdges[(size_t)eStart];
        const V2 sa = np[(size_t)E0.a], sb = np[(size_t)E0.b];
        const V2 onNet{sa.x + (sb.x - sa.x) * tStart, sa.y + (sb.y - sa.y) * tStart};
        if (dStart > 60 && !R.atStand) {
            R.offLayout = true;
            char b[160]; std::snprintf(b, sizeof b, "You are %.0f m from the nearest taxiway in the scenery: the route starts there.", dStart);
            R.notes.push_back(b);
        }
        P.push_back(me);
        if (dStart > 3) { TaxiSeg sg; sg.q = 3; addPt(onNet, sg); }
        // the goal: the runway's entry, or the point on the network nearest the stand or the point
        int goalNode = -1; bool entryOnRunway = false;
        int eGoal = -1; double tGoal = 0, dGoal = 0;
        V2 goalPt;
        if (dRwy >= 0) {
            runwayEntry(dRwy, dFromB, goalNode, entryOnRunway);
            if (goalNode < 0) { R.notes.push_back("Runway " + dest.id + " is not joined to the scenery's taxiways."); }
            else goalPt = np[(size_t)goalNode];
        } else {
            eGoal = nearestEdge(target, tGoal, dGoal, false);
            if (eGoal < 0) eGoal = nearestEdge(target, tGoal, dGoal, true);
            const V2 ga = np[(size_t)g.taxiEdges[(size_t)eGoal].a], gb = np[(size_t)g.taxiEdges[(size_t)eGoal].b];
            goalPt = V2{ga.x + (gb.x - ga.x) * tGoal, ga.y + (gb.y - ga.y) * tGoal};
        }
        // ATC's taxiways, in order (those not in the scenery left out of the search; said below)
        std::vector<std::string> vias;
        std::set<std::string> viaSet, holdRwys, crossRwys;
        std::map<std::string, bool> viaUnsure;
        if (atc) {
            std::set<std::string> have;
            for (const auto& e : g.taxiEdges) if (!e.name.empty()) have.insert(e.name);
            for (const AtcItem& it : atc->items) {
                if (it.kind == AtcItem::TAXIWAY) {
                    if (it.missing || !have.count(it.id)) {
                        R.notes.push_back(it.id + " is not in this scenery: the route goes the nearest way instead (amber). Check it against the chart.");
                        R.chips.push_back({it.id + "?", true});
                        continue;
                    }
                    if (!vias.empty() && vias.back() == it.id) continue;
                    vias.push_back(it.id); viaSet.insert(it.id);
                    R.chips.push_back({it.id + (it.unsure ? "?" : ""), it.unsure});
                    if (it.unsure) R.notes.push_back("\"" + it.typed + "\" read as " + it.id + ": check it against the clearance.");
                } else if (it.kind == AtcItem::HOLD_SHORT) holdRwys.insert(it.id);
                else if (it.kind == AtcItem::CROSS) crossRwys.insert(it.id);
            }
        }
        const int k = (int)vias.size();
        // the search: over (directed edge, how many of ATC's taxiways reached), so it keeps their order and never turns back
        const int nDE = (int)nE * 2;
        auto headOf = [&](int de) { const auto& e = g.taxiEdges[(size_t)(de / 2)]; return de % 2 ? e.a : e.b; };
        auto tailOf = [&](int de) { const auto& e = g.taxiEdges[(size_t)(de / 2)]; return de % 2 ? e.b : e.a; };
        std::vector<std::vector<int>> out(nN);
        for (size_t e = 0; e < nE; ++e) {
            out[(size_t)g.taxiEdges[e].a].push_back((int)e * 2);
            if (!g.taxiEdges[e].oneway) out[(size_t)g.taxiEdges[e].b].push_back((int)e * 2 + 1);
        }
        auto dirOf = [&](int de) { return bearingOf(np[(size_t)tailOf(de)], np[(size_t)headOf(de)]); };
        struct Step { int j2; double mult, add; };
        auto stepFor = [&](int j, int de) {
            const auto& e = g.taxiEdges[(size_t)(de / 2)];
            const bool isRwy = e.runway;
            if (k > 0) {
                if (j < k && e.name == vias[(size_t)j]) return Step{j + 1, 1.0, 0.0};
                if (j > 0 && e.name == vias[(size_t)j - 1]) return Step{j, 1.0, 0.0};
                if (e.name.empty()) return Step{j, 1.3, 0.0};
                if (isRwy) return Step{j, 8.0, 200.0};
                return Step{j, 3.0, 100.0};   // (another taxiway: not ATC's; used only when theirs do not join)
            }
            return Step{j, isRwy ? 6.0 : 1.0, 0.0};
        };
        const int nS = nDE * (k + 1);
        std::vector<double> cost((size_t)nS, std::numeric_limits<double>::infinity());
        std::vector<int> par((size_t)nS, -1);
        std::vector<char> skip((size_t)nS, 0);   // (reached by skipping ATC's next taxiway)
        typedef std::pair<double, int> QI;
        std::priority_queue<QI, std::vector<QI>, std::greater<QI>> pq;
        auto sid = [&](int de, int j) { return de * (k + 1) + j; };
        auto push = [&](int s, double c, int p, bool sk) { if (c < cost[(size_t)s]) { cost[(size_t)s] = c; par[(size_t)s] = p; skip[(size_t)s] = sk; pq.push({c, s}); } };
        const bool useHdg = !R.atStand && !R.offLayout;
        for (int d = 0; d < 2; ++d) {   // along the start edge, either way (turning round on it costs: a pushback or a 180)
            const int de = eStart * 2 + d;
            if (d == 1 && E0.oneway) continue;
            const double part = d == 0 ? (1 - tStart) * elen[(size_t)eStart] : tStart * elen[(size_t)eStart];
            double pen = 0;
            if (useHdg && std::fabs(angDiff(hdgTrue, dirOf(de))) > 100) pen += 400;
            const Step st = stepFor(0, de);
            push(sid(de, st.j2), part * st.mult + st.add + pen, -1, false);
        }
        // the goal: reached at a node (the runway's entry), or on the goal's edge (then along it to the point)
        int bestEnd = -1; double bestCost = std::numeric_limits<double>::infinity();
        auto goalExtra = [&](int de, double& extra) {
            const int h = headOf(de);
            if (goalNode >= 0) { extra = 0; return h == goalNode; }
            if (eGoal < 0) return false;
            const auto& eg = g.taxiEdges[(size_t)eGoal];
            if (de / 2 == eGoal) { extra = 0; return false; }
            if (h == eg.a) { extra = tGoal * elen[(size_t)eGoal]; return true; }
            if (h == eg.b && !eg.oneway) { extra = (1 - tGoal) * elen[(size_t)eGoal]; return true; }
            return false;
        };
        if (k == 0 && eGoal >= 0 && eGoal == eStart && (!E0.oneway || tGoal >= tStart)) pq = decltype(pq)();   // (the point is along the edge it is on: straight there)
        while (!pq.empty()) {
            const QI top = pq.top(); pq.pop();
            if (top.first > cost[(size_t)top.second] || top.first >= bestCost) continue;
            const int s = top.second, de = s / (k + 1), j = s % (k + 1);
            double extra = 0;
            if (j == k && goalExtra(de, extra) && top.first + extra < bestCost) { bestCost = top.first + extra; bestEnd = s; }
            if (j < k) push(sid(de, j + 1), top.first + 1500.0, s, true);   // ATC's next taxiway, not to be had: skipped (said)
            const int h = headOf(de);
            const double hin = dirOf(de);
            for (int de2 : out[(size_t)h]) {
                double pen = 0;
                const bool back = (de2 / 2) == (de / 2);
                if (back) { if (out[(size_t)h].size() > 1) continue; pen += 600; }   // (back the way it came: only at a dead end)
                const double turn = std::fabs(angDiff(hin, dirOf(de2)));
                if (turn > 120 && !back) pen += 250;   // (a hairpin: an airliner cannot)
                if (k == 0 && erwy[(size_t)(de2 / 2)] >= 0 && erwy[(size_t)(de2 / 2)] != erwy[(size_t)(de / 2)] && erwy[(size_t)(de2 / 2)] != dRwy) pen += 300;   // (a runway crossed: as few as can be)
                const Step st = stepFor(j, de2);
                push(sid(de2, st.j2), top.first + elen[(size_t)(de2 / 2)] * st.mult + st.add + pen, s, false);
            }
        }
        // the path, back from its end
        std::vector<int> chain;
        const bool sameEdge = k == 0 && eGoal >= 0 && eGoal == eStart && (!E0.oneway || tGoal >= tStart);
        bool reached = bestEnd >= 0 || sameEdge;
        if (!reached && !sameEdge) {   // nothing joins: the way to the reachable node nearest the goal, then a straight line (amber)
            double bd = 1e18;
            for (int s = 0; s < nS; ++s) if (std::isfinite(cost[(size_t)s])) { const double d = dist(np[(size_t)headOf(s / (k + 1))], goalPt); if (d < bd) { bd = d; bestEnd = s; } }
            R.notes.push_back("No taxiway in the scenery joins the way there: a straight line (amber) bridges the gap. Follow the airport's signs.");
        }
        if (!sameEdge) for (int s = bestEnd; s >= 0; s = par[(size_t)s]) chain.push_back(s);
        std::reverse(chain.begin(), chain.end());
        std::set<std::string> skipped;
        for (int s : chain) if (skip[(size_t)s]) { const int j = s % (k + 1); if (j > 0) skipped.insert(vias[(size_t)j - 1]); }
        // the points: the start edge's node it heads for, then each edge's head
        int prevDe = -1;
        for (int s : chain) {
            const int de = s / (k + 1);
            if (de == prevDe) continue;   // (a skip: the same edge)
            prevDe = de;
            const auto& e = g.taxiEdges[(size_t)(de / 2)];
            TaxiSeg sg; sg.name = e.name; sg.runway = e.runway;
            if (k > 0 && !viaSet.count(e.name)) sg.q = 1;   // (not ATC's: settled below for short links)
            addPt(np[(size_t)headOf(de)], sg);
        }
        if (reached && goalNode < 0 && eGoal >= 0) {   // along the goal's edge to the point
            const auto& eg = g.taxiEdges[(size_t)eGoal];
            TaxiSeg sg; sg.name = eg.name; sg.q = (k > 0 && !viaSet.count(eg.name)) ? 1 : 0;
            addPt(goalPt, sg);
        }
        if (!reached) { TaxiSeg sg; sg.q = 2; addPt(goalPt, sg); }
        // ATC's route: an unnamed link between two of theirs is fine (a short connector): only a long one, or another taxiway, is a guess
        if (k > 0) {
            for (size_t i = 0; i < S.size();) {
                if (S[i].q != 1 || !S[i].name.empty()) { ++i; continue; }
                size_t j = i; double len = 0;
                while (j < S.size() && S[j].q == 1 && S[j].name.empty()) { len += dist(P[j], P[j + 1]); ++j; }
                bool first = true; for (size_t m = 0; m < i; ++m) first &= S[m].q == 3;
                const bool last = j >= S.size() || S[j].q == 3;   // (an apron's taxilanes at either end: rarely named)
                if (len < 150 || first || last) for (size_t m = i; m < j; ++m) S[m].q = 0;
                i = j;
            }
            bool guessed = !skipped.empty();
            for (const AtcItem& it : atc->items) guessed |= it.kind == AtcItem::TAXIWAY && it.missing;
            if (!guessed) {   // ATC's taxiways all there, but not joined by them alone: the others the route uses between them
                std::vector<std::string> others;
                for (const TaxiSeg& sg : S) if (sg.q == 1 && !sg.name.empty() && !sg.runway && std::find(others.begin(), others.end(), sg.name) == others.end()) others.push_back(sg.name);
                if (!others.empty()) {
                    std::string list; for (const auto& o : others) list += (list.empty() ? "" : ", ") + o;
                    R.notes.push_back("Not in ATC's route: " + list + ", used to join theirs (amber). Check it against the clearance.");
                }
            }
            for (const std::string& v : skipped) {
                R.notes.push_back("The route could not follow " + v + ": the scenery's taxiways do not join it there (amber). Check it against the chart.");
                for (auto& c : R.chips) if (c.name == v) { c.name += "?"; c.amber = true; }
            }
        }
        // the end: the stand's lead-in, or the straight line onto a runway not joined
        if (dest.kind == 2) { TaxiSeg sg; sg.q = 3; addPt(target, sg); }
        if (dRwy >= 0 && goalNode >= 0 && !entryOnRunway) {
            const RwyL& x = rw[(size_t)dRwy];
            double al, cr; inRwy(x, P.back(), 1e9, al, cr);
            TaxiSeg sg; sg.q = 2; addPt(V2{x.a.x + x.ux * al, x.a.y + x.uy * al}, sg);
        }
        if (k == 0) {   // the taxiways in order, as the route uses them
            for (const TaxiSeg& sg : S) if (!sg.name.empty() && !sg.runway && sg.q != 3 && (R.chips.empty() || R.chips.back().name != sg.name)) R.chips.push_back({sg.name, false});
        }
        // the runways' hold shorts: every runway the route goes onto is held short of, unless ATC cleared it across
        (void)holdRwys;
        {
            // the distance along
            std::vector<double> cum(P.size(), 0);
            for (size_t i = 1; i < P.size(); ++i) cum[i] = cum[i - 1] + dist(P[i - 1], P[i]);
            // walk the route every 2 m: each runway entered (its hold-short distance from the centreline) is a hold short
            std::vector<char> inside(rw.size(), 0);   // (within the hold-short distance of its centreline)
            std::vector<int> pending(rw.size(), -1);   // (a hold short found, kept once the route goes onto the runway itself)
            std::vector<TaxiHold> found;
            const double total = cum.empty() ? 0 : cum.back();
            size_t si = 0;
            for (double d = 0; d <= total + 0.01; d += 2.0) {
                while (si + 1 < P.size() - 1 && cum[si + 1] < d) ++si;
                if (P.size() < 2) break;
                const double segL = std::max(1e-6, cum[si + 1] - cum[si]);
                const double f = std::max(0.0, std::min(1.0, (d - cum[si]) / segL));
                const V2 p{P[si].x + (P[si + 1].x - P[si].x) * f, P[si].y + (P[si + 1].y - P[si].y) * f};
                for (size_t r = 0; r < rw.size(); ++r) {
                    double al, cr;
                    const bool in = inRwy(rw[r], p, holdDistOf(rw[r]), al, cr);
                    if (in && pending[r] >= 0 && std::fabs(cr) < rw[r].half + 5) { R.holds.push_back(found[(size_t)pending[r]]); pending[r] = -1; }
                    if (!in) pending[r] = -1;   // (beside it, never onto it: a parallel taxiway close in)
                    if (in && !inside[r] && d > 5) {
                        // the painted hold line here, if the scenery has one in the 60 m before: there, exactly
                        V2 at = p; double atD = d;
                        double bestT = -1; V2 bestP;
                        for (const auto& ln : g.lines) {
                            if (ln.kind != 1) continue;
                            for (size_t q = 1; q < ln.pts.size(); ++q) {
                                double la1, lo1, la2, lo2; latLonOf(ln.pts[q - 1], la1, lo1); latLonOf(ln.pts[q], la2, lo2);
                                const V2 q1 = xyOf(la1, lo1), q2 = xyOf(la2, lo2);
                                for (size_t m = si > 3 ? si - 3 : 0; m <= si + 1 && m + 1 < P.size(); ++m) {
                                    double t;
                                    if (!segCross(P[m], P[m + 1], q1, q2, t)) continue;
                                    const double dd = cum[m] + t * (cum[m + 1] - cum[m]);
                                    if (dd > d - 60 && dd < d + 40 && dd > bestT) { bestT = dd; bestP = V2{P[m].x + (P[m + 1].x - P[m].x) * t, P[m].y + (P[m + 1].y - P[m].y) * t}; }
                                }
                            }
                        }
                        if (bestT >= 0) { at = bestP; atD = bestT; }
                        TaxiHold h; L.ll(at.x, at.y, h.lat, h.lon); h.atM = atD;
                        const bool nearA = std::fabs(al) < std::fabs(rw[r].len - al);
                        h.runway = nearA ? rw[r].idA : rw[r].idB;
                        h.dest = (int)r == dRwy;
                        if (h.dest) h.runway = dFromB ? rw[r].idB : rw[r].idA;
                        h.cross = !h.dest && (crossRwys.count(rw[r].idA) || crossRwys.count(rw[r].idB));
                        pending[r] = (int)found.size(); found.push_back(h);
                    }
                    inside[r] = in;
                }
            }
            for (size_t r = 0; r < rw.size(); ++r)   // (the route's end on its runway's edge, not past it: the runway taxied to)
                if (pending[r] >= 0 && found[(size_t)pending[r]].dest) R.holds.push_back(found[(size_t)pending[r]]);
            std::sort(R.holds.begin(), R.holds.end(), [](const TaxiHold& a, const TaxiHold& b) { return a.atM < b.atM; });
        }
    }
    // the result: points in lat/lon, the distance along, the length
    for (const V2& p : P) { TaxiPt t; L.ll(p.x, p.y, t.lat, t.lon); R.pts.push_back(t); }
    R.segs = S;
    R.cum.assign(P.size(), 0);
    for (size_t i = 1; i < P.size(); ++i) R.cum[i] = R.cum[i - 1] + dist(P[i - 1], P[i]);
    R.lengthM = R.cum.empty() ? 0 : R.cum.back();
    if (R.noNetwork && dRwy >= 0 && !R.pts.empty()) {
        TaxiHold h; h.lat = R.pts.back().lat; h.lon = R.pts.back().lon; h.atM = R.lengthM; h.dest = true;
        h.runway = dFromB ? rw[(size_t)dRwy].idB : rw[(size_t)dRwy].idA;
        R.holds.push_back(h);
    }
    R.ok = R.pts.size() >= 2;
    return R;
}

// ---- along it -------------------------------------------------------------------------------------------------------------------
TaxiProgress taxiProgress(const TaxiRoute& r, double lat, double lon, double prevAlongM) {
    TaxiProgress pr;
    if (r.pts.size() < 2) return pr;
    Local L; L.at(r.pts[0].lat, r.pts[0].lon);
    V2 me; L.xy(lat, lon, me.x, me.y);
    double best = 1e18;
    for (size_t i = 0; i + 1 < r.pts.size(); ++i) {
        V2 a, b; L.xy(r.pts[i].lat, r.pts[i].lon, a.x, a.y); L.xy(r.pts[i + 1].lat, r.pts[i + 1].lon, b.x, b.y);
        double t; const double d = project(me, a, b, t);
        const double along = r.cum[i] + t * (r.cum[i + 1] - r.cum[i]);
        // (never back along it past where it was: where the route crosses itself or doubles back, the nearer stretch ahead wins)
        const double score = d + (prevAlongM >= 0 && along < prevAlongM - 25 ? 1000.0 : 0.0) + (prevAlongM >= 0 && along > prevAlongM + 400 ? 200.0 : 0.0);
        if (score < best) { best = score; pr.alongM = along; pr.offM = d; pr.seg = (int)i; }
    }
    return pr;
}

TaxiPt taxiPointAt(const TaxiRoute& r, double alongM, float* trackDeg) {
    TaxiPt p;
    if (r.pts.empty()) return p;
    if (r.pts.size() == 1) return r.pts[0];
    alongM = std::max(0.0, std::min(r.lengthM, alongM));
    size_t i = 0;
    while (i + 2 < r.pts.size() && r.cum[i + 1] < alongM) ++i;
    const double L = std::max(1e-6, r.cum[i + 1] - r.cum[i]), f = (alongM - r.cum[i]) / L;
    p.lat = r.pts[i].lat + (r.pts[i + 1].lat - r.pts[i].lat) * f;
    p.lon = r.pts[i].lon + (r.pts[i + 1].lon - r.pts[i].lon) * f;
    if (trackDeg) {
        Local Lc; Lc.at(r.pts[i].lat, r.pts[i].lon);
        V2 a, b; Lc.xy(r.pts[i].lat, r.pts[i].lon, a.x, a.y); Lc.xy(r.pts[i + 1].lat, r.pts[i + 1].lon, b.x, b.y);
        *trackDeg = (float)bearingOf(a, b);
    }
    return p;
}

TaxiTurn nextTurn(const TaxiRoute& r, double alongM) {
    TaxiTurn tt;
    if (r.pts.size() < 3) return tt;
    auto trackBetween = [&](double d0, double d1) {   // the track from one distance along to another (over a curve: its chord)
        const TaxiPt a = taxiPointAt(r, d0), b = taxiPointAt(r, d1);
        Local L; L.at(a.lat, a.lon); V2 pa, pb; L.xy(a.lat, a.lon, pa.x, pa.y); L.xy(b.lat, b.lon, pb.x, pb.y);
        return bearingOf(pa, pb);
    };
    double lastAt = -1e9;
    for (size_t v = 1; v + 1 < r.pts.size(); ++v) {
        const double at = r.cum[v];
        if (r.segs[v].q == 3) break;   // (the stand's lead-in: the end, not a turn)
        if (at - lastAt < 15) continue;   // (pieces of one curve)
        const double inT = trackBetween(std::max(0.0, at - 30), at), outT = trackBetween(at, std::min(r.lengthM, at + 30));
        const double a = angDiff(inT, outT);
        // what it is onto: the next named taxiway within 80 m (through a short unnamed link)
        std::string onto;
        for (size_t w = v; w < r.segs.size() && r.cum[w] < at + 80; ++w) if (!r.segs[w].name.empty() && !r.segs[w].runway) { onto = r.segs[w].name; break; }
        const bool turn = std::fabs(a) > 35;
        const bool renamed = !r.segs[v - 1].name.empty() && !r.segs[v].name.empty() && r.segs[v].name != r.segs[v - 1].name && !r.segs[v].runway && !r.segs[v - 1].runway;
        if (turn) lastAt = at;
        if (at <= alongM + 3) continue;
        if (turn || renamed) {
            tt.have = true; tt.atM = at; tt.angle = (float)a; tt.dir = !turn ? 0 : a > 0 ? 1 : -1; tt.name = onto;
            return tt;
        }
    }
    return tt;
}

} // namespace xpt
