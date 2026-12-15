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

// ---- standard taxi routes, as published -----------------------------------------------------------------------------------------
// Each route: where from, to which runway (the ramp after landing, or "any"), its taxiways in order, what to do on the way, and the
// stands it serves (when the publication lists them: "S08-S12,S70-S73"). More airports are added as rows. The sources, as of 2026-12:
//   KPHX  FAA Domestic Notice dom21022, "Phoenix Sky Harbor International Airport (PHX) Standardized Taxi Routes" (until further notice)
//   KDEN  FAA Domestic Notice dom25010, "Denver International Airport (KDEN) Standard Taxi Routes" (effective 12 June 2025)
//   KLAX  FAA Domestic Notice dom24032, "Los Angeles International Airport (KLAX) Standard Taxi Routes" (effective 20 September 2024)
//   LPPR  AIP Portugal, LPPR AD 2.20 4.6 "Standard Taxi Routes" (normal visibility; NAV Portugal eAIP, 26 November 2026)
//   TXKF  AIP Bermuda, TXKF AD 2.20 10 "Standard Taxi Route Procedures" (AIRAC 27 November 2025)
namespace {
struct ProcRow { const char* apt; const char* name; const char* from; const char* to; const char* vias; const char* note; const char* stands; };
const ProcRow kProcRows[] = {
    {"KPHX", "North Route", "Terminals 2, 3 and 4, south side", "08", "D T C", "Monitor Ground 119.75 on T. Hold short of C and contact Ground for approval to continue.", ""},
    {"KPHX", "North Route", "Terminals 2, 3 and 4, south side", "26", "D T B", "Monitor Ground 119.75 on T. Hold short of C and contact Ground for approval to continue.", ""},
    {"KPHX", "North Route", "Terminals 3 and 4, north side", "08", "C", "", ""},
    {"KPHX", "North Route", "Terminals 3 and 4, north side", "26", "B", "", ""},
    {"KPHX", "North Route", "Landing or crossing runway 7L/25R", "ramp", "E T C", "Monitor Ground 132.55 on E, 119.75 on T. Hold short of C and contact Ground for approval to continue.", ""},
    {"KPHX", "South Route", "Terminals 3 and 4, north side", "07L", "C S D D9 E", "Monitor Ground 132.55 on S. Hold short of D and contact Ground 132.55 for approval to continue.", ""},
    {"KPHX", "South Route", "Terminals 3 and 4, north side", "25R", "C S E", "Monitor Ground 132.55 on S. Hold short of D and contact Ground 132.55 for approval to continue.", ""},
    {"KPHX", "South Route", "Landing runway 8", "ramp", "B S D", "Monitor Ground 119.75 on B, 132.55 on S. Hold short of D and contact Ground 132.55 for approval to continue.", ""},
    {"KPHX", "South Route", "Landing runway 26", "ramp", "C S D", "Cross B. Monitor Ground 119.75 on C, 132.55 on S. Hold short of D and contact Ground 132.55 for approval to continue.", ""},
    {"KPHX", "East Route", "Terminals 3 and 4, north side", "25R", "C R", "Monitor Tower 120.9 on R. Do not hold short of D unless told to.", ""},
    {"KPHX", "East Route", "Landing or crossing runway 7L/25R", "ramp", "E R C", "Monitor Ground 132.55 on E, 119.75 on R. Hold short of C and contact Ground for approval to continue.", ""},
    {"KPHX", "West Route", "Terminal 4, south side", "07L", "D D9 E", "", ""},
    {"KDEN", "Freeze Route", "Exiting runway 34R/16L", "ramp", "F Z", "South on F, left on Z. At Z4 contact Ground 121.85. Hold short of L.", ""},
    {"KDEN", "East Route", "The west airfield", "08", "Z M", "East on Z, left on M. Monitor Tower 132.35. Hold short of runway 8.", ""},
    {"KDEN", "North Route", "The east airfield", "08", "L EF M", "North on L, right on EF, left on M. Monitor Tower 132.35. Hold short of runway 8.", ""},
    {"KDEN", "Long Route", "The east airfield", "17L", "EE P7 ED", "At P7 monitor Tower 124.3. Do not turn onto ED from M or L. Hold short of runway 17L.", ""},
    {"KLAX", "North Route", "Via C", "any", "C N", "North on N. At checkpoint 1 contact Ground 121.65. Hold short of N2. N is not in the tower's view.", ""},
    {"KLAX", "North Route", "Via B", "any", "B N", "North on N. At checkpoint 1 contact Ground 121.65. Hold short of N2. N is not in the tower's view.", ""},
    {"KLAX", "South Route", "Via E", "any", "E P", "South on P. At checkpoint 2 contact Ground 121.75. Hold short of C. P is not in the tower's view.", ""},
    {"KLAX", "South Route", "Via D", "any", "D P", "South on P. At checkpoint 2 contact Ground 121.75. Hold short of C. P is not in the tower's view.", ""},
    {"KLAX", "Coastal Route", "Toward Y", "any", "Y", "South on Y. At checkpoint 3 contact Ground 121.75. Hold short of C. Y is not in the tower's view.", ""},
    {"KLAX", "Sunset Route", "Westbound on C", "any", "C", "West on C toward Y. Contact Ground 121.65 when first in line near Y. Hold short of Y.", ""},
    {"LPPR", "Standard Route", "Stands S08-S12", "17", "S1 S2 S4 S6 E1 E2 E3 E4 E5", "From Apron S, expect to depart from intersection E5 or G; tell ATC before taxiing if unable.", "S08-S12"},
    {"LPPR", "Standard Route", "Stands S20-S25", "17", "S2 S4 S6 E1 E2 E3 E4 E5", "From Apron S, expect to depart from intersection E5 or G; tell ATC before taxiing if unable.", "S20-S25"},
    {"LPPR", "Standard Route", "Stands S30-S37", "17", "S3 S4 S6 E1 E2 E3 E4 E5", "From Apron S, expect to depart from intersection E5 or G; tell ATC before taxiing if unable.", "S30-S37"},
    {"LPPR", "Standard Route", "Stands S38-S50", "17", "S4 S6 E1 E2 E3 E4 E5", "From Apron S, expect to depart from intersection E5 or G; tell ATC before taxiing if unable.", "S38-S50"},
    {"LPPR", "Standard Route", "Stands S51-S57 and S70-S73", "17", "S5 E1 E2 E3 E4 E5", "From Apron S, expect to depart from intersection E5 or G; tell ATC before taxiing if unable.", "S51-S57,S70-S73"},
    {"LPPR", "Standard Route", "Stands S60-S66", "17", "S6 E1 E2 E3 E4 E5", "From Apron S, expect to depart from intersection E5 or G; tell ATC before taxiing if unable.", "S60-S66"},
    {"LPPR", "Standard Route", "Apron T", "17", "T Y A3", "", "T01-T04"},
    {"LPPR", "Standard Route", "Apron W", "17", "A2 A3", "", "W"},
    {"LPPR", "Standard Route", "Stands S08-S12", "35", "S1 B", "From Apron S, expect to depart from intersection C or D; tell ATC before taxiing if unable.", "S08-S12"},
    {"LPPR", "Standard Route", "Stands S20-S25", "35", "S2 B", "From Apron S, expect to depart from intersection C or D; tell ATC before taxiing if unable.", "S20-S25"},
    {"LPPR", "Standard Route", "Stands S30-S37", "35", "S3 S2 B", "From Apron S, expect to depart from intersection C or D; tell ATC before taxiing if unable.", "S30-S37"},
    {"LPPR", "Standard Route", "Stands S38-S50", "35", "S4 S2 B", "From Apron S, expect to depart from intersection C or D; tell ATC before taxiing if unable.", "S38-S50"},
    {"LPPR", "Standard Route", "Stands S51-S57 and S70-S73", "35", "S5 S4 S2 B", "From Apron S, expect to depart from intersection C or D; tell ATC before taxiing if unable.", "S51-S57,S70-S73"},
    {"LPPR", "Standard Route", "Stands S60-S66", "35", "S6 S4 S2 B", "From Apron S, expect to depart from intersection C or D; tell ATC before taxiing if unable.", "S60-S66"},
    {"LPPR", "Standard Route", "Apron T", "35", "T Y A2 A1", "", "T01-T04"},
    {"LPPR", "Standard Route", "Apron W", "35", "A1", "", "W"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "B S1", "Do not vacate via A3 unless ATC clears it.", "S08-S12"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "B S2", "", "S20-S25"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "B S2 S3", "", "S30-S37"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "C S4", "", "S38-S50"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "C S4 S5", "", "S51-S57,S70-S73"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "D S6", "", "S60-S66"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "J Y T", "", "T01-T04"},
    {"LPPR", "Standard Route", "Landing runway 17", "ramp", "H", "", "W"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "F1 E3 E2 E1 S6 S4 S2 S1", "Heavy aircraft to S08 to S12: A3, A2, A1.", "S08-S12"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "F1 E3 E2 E1 S6 S4 S2", "", "S20-S25"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "F1 E3 E2 E1 S6 S4 S3", "", "S30-S37"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "F1 E3 E2 E1 S6 S4", "", "S38-S50"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "F1 E3 E2 E1 S5", "", "S51-S57,S70-S73"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "F1 E3 E2 E1 S6", "", "S60-S66"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "A3 Y T", "", "T01-T04"},
    {"LPPR", "Standard Route", "Landing runway 35", "ramp", "A3 A2", "", "W"},
    {"TXKF", "Standard Route", "Apron IV", "30", "A", "Left on A. Contact Tower 118.1 east of J. Hold short of the runway.", "IV"},
    {"TXKF", "Standard Route", "Apron IV", "12", "A B", "Right on A, left on B. Contact Tower 118.1 west of F. Hold short of the runway.", "IV"},
    {"TXKF", "Standard Route", "Landing runway 30, to Apron IV", "ramp", "A H", "Exit right on E, F or B, right on A, left on H. Contact Ground 124.5 after vacating.", "IV"},
    {"TXKF", "Standard Route", "Landing runway 12, to Apron IV", "ramp", "C A H", "Exit left on C, left on A, right on H. Contact Ground 124.5 after vacating.", "IV"},
    {"TXKF", "Standard Route", "Apron VII", "30", "B A", "Cross the runway on B, right on A. Contact Tower 118.1 on A. Hold short of the runway.", ""},
    {"TXKF", "Standard Route", "Apron VII", "12", "B G", "Left on G. Contact Tower 118.1 east of G. Hold short of the runway.", ""},
    {"TXKF", "Standard Route", "Landing runway 30, to Apron VII", "ramp", "B", "Exit left on B. Contact Ground 124.5 on B.", ""},
    {"TXKF", "Standard Route", "Landing runway 12, to Apron VII", "ramp", "A B", "Exit left on A, left on B, cross the runway. Contact Ground 124.5 after exiting onto A.", ""},
    {"TXKF", "Standard Route", "Apron I", "30", "T B A", "Right on B, cross the runway, right on A. Contact Tower 118.1 on A. Hold short of the runway.", ""},
    {"TXKF", "Standard Route", "Apron I", "12", "T B G", "Right on B, left on G. Contact Tower 118.1 east of G. Hold short of the runway.", ""},
    {"TXKF", "Standard Route", "Landing runway 30, to Apron I", "ramp", "B T", "Exit left on B, left on T. Contact Ground 124.5 after exiting onto B.", ""},
    {"TXKF", "Standard Route", "Landing runway 12, to Apron I", "ramp", "A B T", "Exit left on A, left on B, cross the runway, left on T. Contact Ground 124.5 after exiting onto A.", ""},
};
} // namespace

std::vector<TaxiProc> taxiProcedures(const std::string& icao) {
    std::vector<TaxiProc> out;
    for (const ProcRow& r : kProcRows) {
        if (icao != r.apt) continue;
        TaxiProc p; p.name = r.name; p.from = r.from; p.to = r.to; p.note = r.note; p.stands = r.stands ? r.stands : "";
        std::string cur;
        for (const char* c = r.vias;; ++c) { if (*c == ' ' || !*c) { if (!cur.empty()) p.vias.push_back(cur); cur.clear(); if (!*c) break; } else cur += *c; }
        out.push_back(p);
    }
    return out;
}

// a stand among a route's ("S08-S12,S70-S73,W"): by its name's first word, "Gate", "Stand" or "Apron" aside ("S09 (Gate) (E)": S09)
bool standInList(const std::string& stand, const std::string& list) {
    if (list.empty()) return false;
    std::string k = upper(stand);
    for (const char* pre : {"GATE ", "STAND ", "APRON ", "PARKING "}) { const size_t L = std::strlen(pre); if (k.compare(0, L, pre) == 0) { k = k.substr(L); break; } }
    k = k.substr(0, k.find(' '));
    auto split = [](const std::string& v, std::string& pre, long& num) {   // "S08": ("S", 8); "W": ("W", -1)
        size_t i = 0; while (i < v.size() && !std::isdigit((unsigned char)v[i])) ++i;
        pre = v.substr(0, i); num = -1;
        if (i < v.size()) { size_t j = i; while (j < v.size() && std::isdigit((unsigned char)v[j])) ++j; num = std::stol(v.substr(i, j - i)); if (j < v.size()) pre += "#" + v.substr(j); }
    };
    std::string kp; long kn; split(k, kp, kn);
    size_t s = 0;
    while (s <= list.size()) {
        size_t e = list.find(',', s); if (e == std::string::npos) e = list.size();
        const std::string item = upper(list.substr(s, e - s));
        const size_t dash = item.find('-');
        std::string ap, bp; long an, bn;
        split(item.substr(0, dash), ap, an);
        if (dash == std::string::npos) { if (ap == kp && an == kn) return true; }
        else { split(item.substr(dash + 1), bp, bn); if (ap == kp && kn >= an && kn <= bn) return true; }
        s = e + 1;
    }
    return false;
}

std::string runwayKey(const std::string& id) { const std::string k = runwayForm(upper(id)); return k.empty() ? upper(id) : k; }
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
    std::set<std::string> rwys;   // (by their key: "8" and "08" alike)
    std::map<std::string, std::string> rwyName;   // key, the name as the scenery writes it ("08": "8")
    for (const auto& r : g.runways) if (!r.water) for (const std::string& id : {r.idA, r.idB}) { const std::string k = runwayForm(upper(id)); if (!k.empty()) { rwys.insert(k); rwyName[k] = id; } }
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
    static const char* kWords[] = {"HOLD", "SHORT", "CROSS", "VIA", "TAXI", "TO", "RUNWAY", "TAXIWAY", "GATE", "STAND", "PARKING", "AND", "THEN", "ROUTE", "RTE", "BACKTRACK", "BACKTAXI",
                                   "ON", "AT", "LEFT", "RIGHT", "CONTINUE", "EXPECT", "FULL", "LENGTH", "INTERSECTION", "THE", "OF", "VIA", "STRAIGHT",
                                   "TURN", "RAMP", "APRON", "SPOT", "HOLDING", "POINT", "FOLLOW", "MONITOR", "CONTACT", "GROUND", "TOWER", "WHEN", "READY",
                                   "LINE", "UP", "WAIT", "BACK"};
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
            if (t == "BACK" && (n == "TAXI" || n == "TRACK")) {   // ("back taxi", "back track": a backtrack)
                toks.push_back("BACKTRACK"); typedToks.push_back(typedRaw[i] + " " + typedRaw[i + 1]); ++i; continue;
            }
        }
        toks.push_back(t); typedToks.push_back(typedRaw[i]);
    }
    // each word: a clearance word, a taxiway, a runway, a stand's name, or a typo of one of them
    enum { M_NONE, M_HOLD, M_CROSS, M_RWY, M_STAND, M_TO, M_AT, M_BACK } mode = M_NONE;
    bool afterVia = false;   // "via" said (and no "to" since): a runway named now is one to taxi along, not to
    bool backSaid = false;   // "backtrack" said with no runway after it: on the runway taxied to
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
    const std::vector<TaxiProc> procs = taxiProcedures(g.icao);
    for (size_t i = 0; i < toks.size(); ++i) {
        std::string t = toks[i];
        const std::string& typed = typedToks[i];
        // a standard taxi route by its name ("via South Route", "sout rte"): the word before "route"
        auto isRoute = [&](size_t j) { return j < toks.size() && (toks[j] == "ROUTE" || toks[j] == "RTE" || editDist(toks[j], "ROUTE") <= 1); };
        const size_t rIdx = isRoute(i + 1) ? i + 1 : (i + 2 < toks.size() && toks[i + 1] == "TAXI" && isRoute(i + 2)) ? i + 2 : 0;   // ("standard taxi route")
        if (!procs.empty() && rIdx && !twy.count(t)) {
            std::string match;
            for (const TaxiProc& p : procs) {
                const std::string first = upper(p.name.substr(0, p.name.find(' ')));
                if (t == first || (t.size() >= 4 && editDist(t, first) <= 1)) { match = p.name; break; }
            }
            if (!match.empty()) {
                std::string said = typed; for (size_t j = i + 1; j <= rIdx; ++j) said += " " + typedToks[j];
                if (upper(match.substr(0, match.find(' '))) != t) { std::string w = match; for (char& c : w) c = (char)std::tolower((unsigned char)c); fix(said, w); }
                AtcItem it; it.kind = AtcItem::PROCEDURE; it.id = match; it.typed = said;
                out.items.push_back(it);
                i = rIdx; mode = M_NONE;
                continue;
            }
        }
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
            else if (word == "BACKTRACK" || word == "BACKTAXI") { mode = M_BACK; backSaid = true; }
            else if (word == "RUNWAY") { if (mode != M_HOLD && mode != M_CROSS && mode != M_BACK) mode = M_RWY; }
            else if (word == "GATE" || word == "STAND" || word == "PARKING" || word == "RAMP" || word == "SPOT") mode = M_STAND;
            else if (word == "TO") { mode = M_TO; afterVia = false; }
            else if (word == "INTERSECTION" || (word == "AT" && !out.runway.empty() && out.stand.empty())) mode = M_AT;   // ("10L at A2", "intersection A2")
            else if (word == "VIA" || word == "TAXI" || word == "THEN" || word == "AND") {
                if (mode == M_RWY || mode == M_TO || mode == M_STAND) mode = M_NONE;
                if (word == "VIA") afterVia = true;
            }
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
            AtcItem it; it.typed = typed; it.missing = !rwys.count(id);
            it.id = rwyName.count(id) ? rwyName[id] : id;   // (as the scenery names it)
            id = it.id;
            if (mode == M_BACK || (mode == M_RWY && (!out.runway.empty() || afterVia))) {   // along the runway, as a taxiway ("via B runway 4
                // A", "via runway 27", "backtrack runway 27"): one of its ends names it
                it.kind = AtcItem::TAXIWAY; it.runway = true; it.backtrack = mode == M_BACK;
                if (it.backtrack) backSaid = false;
                out.items.push_back(it); mode = M_NONE; continue;
            }
            if (mode == M_HOLD) it.kind = AtcItem::HOLD_SHORT;
            else if (mode == M_CROSS) it.kind = AtcItem::CROSS;
            else if (out.runway.empty()) { it.kind = AtcItem::RUNWAY; out.runway = id; }   // ("10L via B A", "runway 10L", "to 10L")
            else it.kind = AtcItem::HOLD_SHORT;   // (another runway, said with no word: held short of, to be safe)
            out.items.push_back(it);
            continue;   // (the mode holds: "hold short 10L and 10R", "cross 10R 10L")
        }
        const bool atWord = mode == M_AT;
        mode = mode == M_HOLD || mode == M_CROSS || mode == M_AT || mode == M_BACK ? M_NONE : mode;
        // a taxiway: as the scenery names it, else the nearest name (a letter doubled, dropped or swapped), else not in the scenery
        AtcItem it; it.kind = AtcItem::TAXIWAY; it.typed = typed;
        if (atWord) {   // the intersection to go onto the runway at: the last taxiway of the way there too
            std::string id = twy.count(t) ? twy[t] : std::string();
            if (id.empty()) { int bd = 99, nb = 0; for (const auto& kv : twy) { const int d = editDist(t, kv.first); if (d < bd) { bd = d; id = kv.second; nb = 1; } else if (d == bd) ++nb; } if (bd > 1 || nb != 1) id.clear(); else fix(typed, id); }
            if (!id.empty()) { out.at = id; continue; }   // (put last among the taxiways, below)
        }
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
    // a runway along the way said last, with nowhere else to go ("via A, runway 27", "via A, backtrack runway 27"): the runway to go to
    if (out.runway.empty() && out.stand.empty()) {
        for (auto it = out.items.rbegin(); it != out.items.rend(); ++it) {
            if (it->kind == AtcItem::HOLD_SHORT || it->kind == AtcItem::CROSS) continue;
            if (it->kind == AtcItem::TAXIWAY && it->runway && !it->missing) { it->kind = AtcItem::RUNWAY; out.runway = it->id; out.backtrack = it->backtrack; it->runway = it->backtrack = false; }
            break;
        }
    }
    // the runway taxied to, said along the way too ("runway 27 via A, backtrack 27", "backtrack runway 9" for 27): its backtrack
    for (const AtcItem& it : out.items)
        if (it.kind == AtcItem::TAXIWAY && it.runway && !out.runway.empty()) {
            for (const auto& r : g.runways) {
                const std::string a = runwayKey(r.idA), b = runwayKey(r.idB), d = runwayKey(out.runway), v = runwayKey(it.id);
                if ((a == d || b == d) && (a == v || b == v)) out.backtrack = true;
            }
        }
    if (backSaid) out.backtrack = true;   // ("backtrack" alone: on the runway taxied to)
    if (!out.at.empty()) {   // the intersection: the last taxiway of the way, onto the runway
        const std::vector<std::string> v = out.vias();
        if (v.empty() || v.back() != out.at) { AtcItem it; it.kind = AtcItem::TAXIWAY; it.id = out.at; it.typed = out.at; out.items.push_back(it); }
    }
    // "hold short 10L" with no runway named: the runway to taxi to, its hold short the end
    if (out.runway.empty() && out.stand.empty())
        for (auto it = out.items.rbegin(); it != out.items.rend(); ++it) if (it->kind == AtcItem::HOLD_SHORT && !it->missing) { out.runway = it->id; break; }
    return out;
}

// ---- the route ------------------------------------------------------------------------------------------------------------------
// one leg: from a place to one destination (planTaxi chains them through the points on the way)
static TaxiRoute planOne(const AptGeo& g, double lat, double lon, float hdgTrue, const TaxiDest& dest, const AtcRead* atc) {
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
            if (runwayKey(rw[i].idA) == runwayKey(dest.id)) { dRwy = (int)i; dFromB = false; }
            else if (runwayKey(rw[i].idB) == runwayKey(dest.id)) { dRwy = (int)i; dFromB = true; }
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
    else if (dest.kind == 4) {   // a runway intersection: onto the runway there (its hold short before it)
        target = xyOf(dest.lat, dest.lon);
        double bestC = 1e18;
        for (size_t i = 0; i < rw.size(); ++i) { double al, cr; if (inRwy(rw[i], target, rw[i].half + 6, al, cr) && std::fabs(cr) < bestC) { bestC = std::fabs(cr); dRwy = (int)i; } }
        R.to = "Runway " + (dest.id.empty() && dRwy >= 0 ? rw[(size_t)dRwy].idA + "/" + rw[(size_t)dRwy].idB : dest.id) + (dest.at.empty() ? "" : " at " + dest.at);
    }
    else return R;
    const std::string destEnd = dest.kind == 1 && dRwy >= 0 ? (dFromB ? rw[(size_t)dRwy].idB : rw[(size_t)dRwy].idA) : std::string();
    // the point to line up at, at a runway's end (a little in from it: room to turn round)
    auto lineUpPt = [&](int r, bool fromB) {
        const RwyL& x = rw[(size_t)r];
        const double inset = std::min(25.0, x.len * 0.05), al = fromB ? x.len - inset : inset;
        return V2{x.a.x + x.ux * al, x.a.y + x.uy * al};
    };
    // ATC's runways to taxi along ("via runway 27", "backtrack 27"): by their index; and the runway the aircraft is on
    int myRunway = -1;
    for (size_t i = 0; i < rw.size() && myRunway < 0; ++i) { double al, cr; if (inRwy(rw[i], me, rw[i].half + 10, al, cr)) myRunway = (int)i; }
    auto runwayIdx = [&](const std::string& id) { for (size_t i = 0; i < rw.size(); ++i) if (runwayKey(rw[i].idA) == runwayKey(id) || runwayKey(rw[i].idB) == runwayKey(id)) return (int)i; return -1; };
    std::set<int> alongRwys;
    if (atc) {
        for (const AtcItem& it : atc->items) if (it.kind == AtcItem::TAXIWAY && it.runway && !it.missing) { const int r = runwayIdx(it.id); if (r >= 0 && !(r == dRwy && dest.kind == 1)) alongRwys.insert(r); }
        if (atc->backtrack && dest.kind != 1 && myRunway >= 0) alongRwys.insert(myRunway);   // (after landing: back along the runway it is on)
    }

    // the network, in metres (the scenery's edges, and links along a runway ATC said to taxi along where the scenery has none)
    const size_t nN = g.taxiNodes.size();
    std::vector<V2> np(nN);
    for (size_t i = 0; i < nN; ++i) np[i] = xyOf(g.taxiNodes[i].lat, g.taxiNodes[i].lon);
    std::vector<AptGeo::TaxiEdge> edges = g.taxiEdges;
    // an edge along a runway: both its ends on it, lying along it
    auto alongOf = [&](const AptGeo::TaxiEdge& e) {
        const V2 a = np[(size_t)e.a], b = np[(size_t)e.b];
        const double L = dist(a, b);
        for (size_t r = 0; r < rw.size(); ++r) {
            double al, cr, al2, cr2;
            if (!inRwy(rw[r], a, rw[r].half + 3, al, cr) || !inRwy(rw[r], b, rw[r].half + 3, al2, cr2)) continue;
            if (L < 3 || std::fabs(((b.x - a.x) * rw[r].uy - (b.y - a.y) * rw[r].ux) / L) < 0.35) return (int)r;
        }
        return -1;
    };
    for (int r : alongRwys) {
        bool has = false;
        for (const auto& e : g.taxiEdges) if (alongOf(e) == r) { has = true; break; }
        if (has) continue;
        std::vector<std::pair<double, int>> on;   // (the network's nodes on it, by how far along: joined one to the next)
        for (size_t i = 0; i < nN; ++i) { double al, cr; if (inRwy(rw[(size_t)r], np[i], rw[(size_t)r].half + 3, al, cr)) on.push_back({al, (int)i}); }
        std::sort(on.begin(), on.end());
        for (size_t i = 1; i < on.size(); ++i) {
            if (on[i].first - on[i - 1].first < 1) continue;
            AptGeo::TaxiEdge e; e.a = on[i - 1].second; e.b = on[i].second; e.runway = true; e.name = rw[(size_t)r].idA + "/" + rw[(size_t)r].idB;
            edges.push_back(e);
        }
    }
    const size_t nE = edges.size();
    std::vector<double> elen(nE);
    std::vector<int> erwy(nE, -1);   // the runway an edge is on or reaches into
    std::vector<int> ealong(nE, -1);   // the runway an edge runs along
    for (size_t e = 0; e < nE; ++e) {
        const V2 a = np[(size_t)edges[e].a], b = np[(size_t)edges[e].b];
        elen[e] = std::max(0.5, dist(a, b));
        for (size_t r = 0; r < rw.size() && erwy[e] < 0; ++r)
            for (double f : {0.0, 0.25, 0.5, 0.75, 1.0}) { double al, cr; if (inRwy(rw[r], V2{a.x + (b.x - a.x) * f, a.y + (b.y - a.y) * f}, rw[r].half + 2, al, cr)) { erwy[e] = (int)r; break; } }
        ealong[e] = alongOf(edges[e]);
    }
    // the nearest point on the network to a place (not on a runway, unless there is nothing else near)
    auto nearestEdge = [&](V2 p, double& t, double& d, bool allowRunway) {
        int best = -1; d = 1e18; t = 0;
        for (size_t e = 0; e < nE; ++e) {
            if (!allowRunway && (edges[e].runway)) continue;
            double tt; const double dd = project(p, np[(size_t)edges[e].a], np[(size_t)edges[e].b], tt);
            if (dd < d) { d = dd; best = (int)e; t = tt; }
        }
        return best;
    };

    // where from: a stand (the aircraft on it), else the aircraft
    {   // (the nearest within 35 m: stands side by side are closer than that)
        double bd = 35;
        for (const auto& st : g.stands) { double la, lo; latLonOf(st.p, la, lo); const double d = dist(xyOf(la, lo), me); if (d < bd) { bd = d; R.from = st.name; R.atStand = true; } }
    }
    if (R.from.empty()) R.from = "Here";

    // the destination runway's way in: the entry nearest its threshold (a full-length departure)
    auto runwayEntry = [&](int r, bool fromB, int& node, bool& onRunway, const std::string& at) {
        const RwyL& x = rw[(size_t)r];
        node = -1; onRunway = false;
        double best = 1e18;
        for (size_t e = 0; e < nE; ++e) {
            if (edges[e].runway) continue;
            if (!at.empty() && taxiKey(edges[e].name) != taxiKey(at)) continue;   // (an intersection departure: onto it by that taxiway only)
            for (int end = 0; end < 2; ++end) {
                const int in = end ? edges[e].b : edges[e].a, out = end ? edges[e].a : edges[e].b;
                if (edges[e].oneway && end == 0) continue;   // (one way, off the runway: an exit, not a way on)
                double al, cr, al2, cr2;
                if (!inRwy(x, np[(size_t)in], x.half + 3, al, cr) || inRwy(x, np[(size_t)out], x.half + 3, al2, cr2)) continue;   // (a way in: from outside onto it)
                const double fromThr = fromB ? x.len - al : al;
                if (fromThr < -40) continue;
                if (fromThr < best) { best = fromThr; node = in; onRunway = true; }
            }
        }
        if (node >= 0 || !at.empty()) return;   // (an intersection asked for and not there: said by the caller, not guessed here)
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
    // already on the runway to depart from: along it to its end (a back taxi, as ATC clears it), the way a runway is taxied
    bool onDestRunway = false;
    if (dest.kind == 1 && dRwy >= 0) { double al, cr; onDestRunway = inRwy(rw[(size_t)dRwy], me, rw[(size_t)dRwy].half + 5, al, cr); }
    if (onDestRunway) {
        const RwyL& x = rw[(size_t)dRwy];
        double al, cr; inRwy(x, me, 1e9, al, cr);
        const V2 end = lineUpPt(dRwy, dFromB);
        P.push_back(me);
        TaxiSeg sg; sg.name = "Runway " + destEnd; sg.runway = true;
        if (std::fabs(cr) > 3) addPt(V2{x.a.x + x.ux * al, x.a.y + x.uy * al}, sg);
        addPt(end, sg);
        if (dist(me, end) > 30) { R.backTaxi = destEnd; R.chips.push_back({"Back Taxi " + destEnd, false}); }
    } else if (noNet || dStart > 400) {   // no taxi network here (or none near): a straight line, and the runway's hold short
        R.noNetwork = true;
        R.notes.push_back("This scenery has no taxi network here: only a straight line is drawn. Plan from the airport's chart.");
        P.push_back(me);
        V2 end = target;
        if (dest.kind == 1 && dRwy >= 0) {   // to the hold short beside the threshold, on the aircraft's side
            const RwyL& x = rw[(size_t)dRwy];
            double al, cr; inRwy(x, me, 1e9, al, cr);
            const double hd = holdDistOf(x), s = cr >= 0 ? 1.0 : -1.0;
            const double thrAl = dFromB ? x.len - 30 : 30;
            end = V2{x.a.x + x.ux * thrAl + x.uy * hd * s, x.a.y + x.uy * thrAl - x.ux * hd * s};
        }
        TaxiSeg sg; sg.q = 2; addPt(end, sg);
    } else {
        // the start: on the network at the nearest point (a lead-out from a stand, or a straight line from off the layout)
        const auto& E0 = edges[(size_t)eStart];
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
        std::string atUsed;   // (the intersection departure taken, if any)
        if (dest.kind == 4) {   // a runway intersection: the network's node there (on the runway), else the nearest point
            double bd = 15;
            for (size_t i = 0; i < nN; ++i) { const double d = dist(np[i], target); double al, cr; if (d < bd && dRwy >= 0 && inRwy(rw[(size_t)dRwy], np[i], rw[(size_t)dRwy].half + 3, al, cr)) { bd = d; goalNode = (int)i; } }
            if (goalNode >= 0) { entryOnRunway = true; goalPt = np[(size_t)goalNode]; }
            else {
                eGoal = nearestEdge(target, tGoal, dGoal, true);
                const V2 ga = np[(size_t)edges[(size_t)eGoal].a], gb = np[(size_t)edges[(size_t)eGoal].b];
                goalPt = V2{ga.x + (gb.x - ga.x) * tGoal, ga.y + (gb.y - ga.y) * tGoal};
            }
        } else if (dRwy >= 0) {
            std::string at = dest.at;
            if (at.empty() && atc && !atc->at.empty()) at = atc->at;
            if (!at.empty()) {
                runwayEntry(dRwy, dFromB, goalNode, entryOnRunway, at);
                if (goalNode < 0) { R.notes.push_back("No taxiway " + at + " onto runway " + dest.id + " in this scenery: the route goes to the full length instead (amber). Check it against the chart."); at.clear(); }
                else { R.to += " at " + at; atUsed = at; }
            }
            if (goalNode < 0) runwayEntry(dRwy, dFromB, goalNode, entryOnRunway, std::string());
            if (goalNode < 0) { R.notes.push_back("Runway " + dest.id + " is not joined to the scenery's taxiways."); }
            else goalPt = np[(size_t)goalNode];
        } else {
            eGoal = nearestEdge(target, tGoal, dGoal, false);
            if (eGoal < 0) eGoal = nearestEdge(target, tGoal, dGoal, true);
            const V2 ga = np[(size_t)edges[(size_t)eGoal].a], gb = np[(size_t)edges[(size_t)eGoal].b];
            goalPt = V2{ga.x + (gb.x - ga.x) * tGoal, ga.y + (gb.y - ga.y) * tGoal};
        }
        // ATC's taxiways, in order (those not in the scenery left out of the search; said below); a runway to taxi along, by its index
        std::vector<std::string> vias;
        std::vector<int> viaRwy;   // (each via: the runway it is, or -1 a taxiway)
        std::set<int> viaRwySet;
        bool backtrackDest = atc && atc->backtrack;   // (a backtrack on the runway taxied to: to its end)
        std::set<std::string> viaSet, holdRwys, crossRwys;
        std::map<std::string, bool> viaUnsure;
        if (atc) {
            std::set<std::string> have;
            for (const auto& e : edges) if (!e.name.empty()) have.insert(e.name);
            // a standard taxi route: the one of its name that goes where this one does (the runway, or the ramp), from nearest
            // here (its first taxiway nearest the aircraft), its taxiways in its place
            std::vector<AtcItem> items;
            for (const AtcItem& it : atc->items) {
                if (it.kind != AtcItem::PROCEDURE) { items.push_back(it); continue; }
                const std::vector<TaxiProc> procs = taxiProcedures(g.icao);
                // which of its variants: the one for this stand (the one the aircraft is on, or going to) when the routes list their
                // stands; the one from the runway the aircraft is on, when they say; else the one whose first taxiway is nearest the
                // aircraft and whose last is nearest where it goes
                std::string myRwy, myOther;   // the runway the aircraft is on (the end it is heading away from), and its other end
                for (const RwyL& x : rw) { double al, cr; if (inRwy(x, me, x.half + 10, al, cr)) { const double h = bearingOf(x.a, x.b); const bool fwd = std::fabs(std::remainder(hdgTrue - h, 360.0)) < 90; myRwy = fwd ? x.idA : x.idB; myOther = fwd ? x.idB : x.idA; break; } }
                const std::string myStand = dest.kind == 2 ? standName : R.atStand ? R.from : std::string();
                auto nearestOf = [&](const std::string& name, V2 p) {
                    double d = 1e17;
                    for (size_t e = 0; e < nE; ++e) if (edges[e].name == name) { double t; d = std::min(d, project(p, np[(size_t)edges[e].a], np[(size_t)edges[e].b], t)); }
                    return d;
                };
                const TaxiProc* best = nullptr; double bestD = 1e18;
                for (const TaxiProc& p : procs) {
                    if (p.name != it.id) continue;
                    if (p.to != "any") {
                        if (dest.kind == 1 && runwayKey(p.to) != runwayKey(dest.id)) continue;
                        if (dest.kind == 2 && p.to != "ramp") continue;
                    }
                    double d = 0;
                    if (!p.vias.empty()) {
                        d += nearestOf(p.vias[0], me);
                        double last = 1e17;   // (its last taxiway in the scenery)
                        for (size_t v = p.vias.size(); v-- > 0 && last >= 1e17;) last = nearestOf(p.vias[v], target);
                        if (last < 1e17) d += last;
                    }
                    if (!p.stands.empty() && !myStand.empty()) d += standInList(myStand, p.stands) ? -1e6 : 1e6;
                    const size_t rp = upper(p.from).find("RUNWAY ");
                    if (rp != std::string::npos && !myRwy.empty()) {   // ("Landing runway 17"; "crossing runway 7L/25R": either way along it)
                        std::string ids = p.from.substr(rp + 7); ids = ids.substr(0, ids.find(','));
                        const bool both = ids.find('/') != std::string::npos;
                        bool same = false;
                        for (size_t q = 0; q <= ids.size();) {
                            size_t e = ids.find_first_of("/ ", q); if (e == std::string::npos) e = ids.size();
                            const std::string k = runwayKey(ids.substr(q, e - q));
                            if (e > q && (k == runwayKey(myRwy) || (both && k == runwayKey(myOther)))) same = true;
                            q = e + 1;
                        }
                        d += same ? -1e5 : 1e5;
                    }
                    if (d < bestD) { bestD = d; best = &p; }
                }
                if (!best) { R.notes.push_back("No " + it.id + " to " + (dest.kind == 1 ? "runway " + dest.id : std::string("there")) + " at this airport: say its taxiways instead."); continue; }
                R.notes.push_back(best->name + ", from " + best->from + (best->note.empty() ? "." : ": " + best->note));
                for (const std::string& v : best->vias) { AtcItem t; t.kind = AtcItem::TAXIWAY; t.id = v; t.typed = v; t.missing = !have.count(v); items.push_back(t); }
            }
            if (atc->backtrack && dest.kind != 1 && myRunway >= 0) {   // after landing, "backtrack": back along the runway it is on, first
                AtcItem t; t.kind = AtcItem::TAXIWAY; t.runway = t.backtrack = true; t.id = rw[(size_t)myRunway].idA; t.typed = "backtrack";
                bool said = false; for (const AtcItem& it : items) said |= it.kind == AtcItem::TAXIWAY && it.runway && runwayIdx(it.id) == myRunway;
                if (!said) items.insert(items.begin(), t);
            }
            for (const AtcItem& it : items) {
                if (it.kind == AtcItem::TAXIWAY && it.runway) {   // a runway to taxi along
                    const int r = runwayIdx(it.id);
                    const std::string nm = (it.backtrack ? "Backtrack " : "Runway ") + (r >= 0 && it.id == rw[(size_t)r].idA && it.typed == "backtrack" ? rw[(size_t)r].idA + "/" + rw[(size_t)r].idB : it.id);
                    if (r < 0 || it.missing) {
                        R.notes.push_back("Runway " + it.id + " is not in this scenery: the route goes the nearest way instead (amber). Check it against the chart.");
                        R.chips.push_back({nm + "?", true});
                        continue;
                    }
                    if (r == dRwy && dest.kind == 1) { backtrackDest = true; continue; }   // (the runway taxied to: its backtrack, at the end)
                    const std::string key = "#RWY" + std::to_string(r);
                    if (!vias.empty() && vias.back() == key) continue;
                    vias.push_back(key); viaRwy.push_back(r); viaRwySet.insert(r);
                    R.chips.push_back({nm, false});
                    continue;
                }
                if (it.kind == AtcItem::TAXIWAY) {
                    if (it.missing || !have.count(it.id)) {
                        R.notes.push_back(it.id + " is not in this scenery: the route goes the nearest way instead (amber). Check it against the chart.");
                        R.chips.push_back({it.id + "?", true});
                        continue;
                    }
                    if (!vias.empty() && vias.back() == it.id) continue;
                    vias.push_back(it.id); viaRwy.push_back(-1); viaSet.insert(it.id);
                    R.chips.push_back({it.id + (it.unsure ? "?" : ""), it.unsure});
                    if (it.unsure) R.notes.push_back("\"" + it.typed + "\" read as " + it.id + ": check it against the clearance.");
                } else if (it.kind == AtcItem::HOLD_SHORT) holdRwys.insert(runwayKey(it.id));
                else if (it.kind == AtcItem::CROSS) crossRwys.insert(runwayKey(it.id));
            }
        }
        const int k = (int)vias.size();
        // the search: over (directed edge, how many of ATC's taxiways reached), so it keeps their order and never turns back
        const int nDE = (int)nE * 2;
        auto headOf = [&](int de) { const auto& e = edges[(size_t)(de / 2)]; return de % 2 ? e.a : e.b; };
        auto tailOf = [&](int de) { const auto& e = edges[(size_t)(de / 2)]; return de % 2 ? e.b : e.a; };
        std::vector<std::vector<int>> out(nN);
        for (size_t e = 0; e < nE; ++e) {
            out[(size_t)edges[e].a].push_back((int)e * 2);
            if (!edges[e].oneway) out[(size_t)edges[e].b].push_back((int)e * 2 + 1);
        }
        auto dirOf = [&](int de) { return bearingOf(np[(size_t)tailOf(de)], np[(size_t)headOf(de)]); };
        struct Step { int j2; double mult, add; };
        // an edge that is ATC's via j: by name, or along the runway they said
        auto isVia = [&](int j, int ei) { return viaRwy[(size_t)j] >= 0 ? ealong[(size_t)ei] == viaRwy[(size_t)j] : edges[(size_t)ei].name == vias[(size_t)j]; };
        auto edgeIsVia = [&](int ei) { return viaSet.count(edges[(size_t)ei].name) || (ealong[(size_t)ei] >= 0 && viaRwySet.count(ealong[(size_t)ei])); };
        auto stepFor = [&](int j, int de) {
            const auto& e = edges[(size_t)(de / 2)];
            const bool isRwy = e.runway;
            if (k > 0) {
                if (j < k && isVia(j, de / 2)) return Step{j + 1, 1.0, 0.0};
                if (j > 0 && isVia(j - 1, de / 2)) return Step{j, 1.0, 0.0};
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
            // a runway intersection tapped: by its taxiway onto the runway, not along the runway from another way on (across others,
            // on a runway not cleared for that): that only when there is no other way
            if (goalNode >= 0) { extra = dest.kind == 4 && dRwy >= 0 && edges[(size_t)(de / 2)].runway && ealong[(size_t)(de / 2)] == dRwy ? 5000.0 : 0.0; return h == goalNode; }
            if (eGoal < 0) return false;
            const auto& eg = edges[(size_t)eGoal];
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
            const auto& e = edges[(size_t)(de / 2)];
            TaxiSeg sg; sg.name = e.name; sg.runway = e.runway;
            if (k > 0 && !edgeIsVia(de / 2)) sg.q = 1;   // (not ATC's: settled below for short links)
            addPt(np[(size_t)headOf(de)], sg);
        }
        if (reached && goalNode < 0 && eGoal >= 0) {   // along the goal's edge to the point
            const auto& eg = edges[(size_t)eGoal];
            TaxiSeg sg; sg.name = eg.name; sg.runway = eg.runway; sg.q = (k > 0 && !edgeIsVia(eGoal)) ? 1 : 0;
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
            if (dest.kind == 1) {   // the last short stretch onto the runway by a taxiway ATC did not name: they seldom do ("runway 7L via E",
                                    // and E3 from E to the runway's end), so not a guess
                size_t j = S.size();
                while (j > 0 && (S[j - 1].runway || S[j - 1].q == 3)) --j;
                size_t i = j; double len = 0; std::string nm;
                while (i > 0 && S[i - 1].q == 1 && !S[i - 1].name.empty() && !S[i - 1].runway && (nm.empty() || S[i - 1].name == nm)) { nm = S[i - 1].name; len += dist(P[i - 1], P[i]); --i; }
                if (!nm.empty() && len < 250 && i > 0 && S[i - 1].q == 0) for (size_t m = i; m < j; ++m) S[m].q = 0;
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
        if (dest.kind == 1 && dRwy >= 0 && goalNode >= 0 && !entryOnRunway) {
            const RwyL& x = rw[(size_t)dRwy];
            double al, cr; inRwy(x, P.back(), 1e9, al, cr);
            TaxiSeg sg; sg.q = 2; addPt(V2{x.a.x + x.ux * al, x.a.y + x.uy * al}, sg);
        }
        // a full-length departure where no taxiway reaches the runway's end (the way on is far down it), or a backtrack ATC said: along the
        // runway to its end, to turn round and line up there. Its hold short stays at the way on (cleared onto it by ATC, then along)
        bool backAuto = false; double backM = 0;
        if (dest.kind == 1 && dRwy >= 0 && goalNode >= 0 && reached) {
            const RwyL& x = rw[(size_t)dRwy];
            double al, cr; inRwy(x, P.back(), 1e9, al, cr);
            backM = dFromB ? x.len - al : al;
            if (backM > 25 && ((atUsed.empty() && backM > 150) || backtrackDest)) {
                backAuto = !backtrackDest;
                TaxiSeg sg; sg.name = "Runway " + destEnd; sg.runway = true;
                if (std::fabs(cr) > 3) addPt(V2{x.a.x + x.ux * al, x.a.y + x.uy * al}, sg);
                addPt(lineUpPt(dRwy, dFromB), sg);
                R.backTaxi = destEnd;
                backM = std::max(0.0, backM - std::min(25.0, x.len * 0.05));   // (as taxied: to the point to line up at)
            }
        }
        if (k == 0) {   // the taxiways in order, as the route uses them
            for (const TaxiSeg& sg : S) if (!sg.name.empty() && !sg.runway && sg.q != 3 && (R.chips.empty() || R.chips.back().name != sg.name)) R.chips.push_back({sg.name, false});
        }
        if (!R.backTaxi.empty()) {
            R.chips.push_back({"Back Taxi " + R.backTaxi, false});
            if (backAuto) { char b[200]; std::snprintf(b, sizeof b, "No taxiway reaches runway %s's end: back taxi along it (%.0f m) to line up, when ATC clears you onto it.", R.backTaxi.c_str(), backM); R.notes.push_back(b); }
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
                        if (h.dest && dest.kind == 1) h.runway = dFromB ? rw[r].idB : rw[r].idA;
                        h.onto = !h.dest && viaRwySet.count((int)r) > 0;   // (ATC's "via runway 27": cleared onto it)
                        h.cross = !h.dest && (h.onto || crossRwys.count(runwayKey(rw[r].idA)) || crossRwys.count(runwayKey(rw[r].idB)));
                        pending[r] = (int)found.size(); found.push_back(h);
                    }
                    inside[r] = in;
                }
            }
            for (size_t r = 0; r < rw.size(); ++r)   // (the route's end on its runway's edge, not past it: the runway taxied to)
                if (pending[r] >= 0 && found[(size_t)pending[r]].dest) R.holds.push_back(found[(size_t)pending[r]]);
            std::sort(R.holds.begin(), R.holds.end(), [](const TaxiHold& a, const TaxiHold& b) { return a.atM < b.atM; });
            if (!R.backTaxi.empty()) for (TaxiHold& h : R.holds) h.dest = false;   // (held short at the way on, then along the runway to its end)
        }
    }
    // the result: points in lat/lon, the distance along, the length
    for (const V2& p : P) { TaxiPt t; L.ll(p.x, p.y, t.lat, t.lon); R.pts.push_back(t); }
    R.segs = S;
    R.cum.assign(P.size(), 0);
    for (size_t i = 1; i < P.size(); ++i) R.cum[i] = R.cum[i - 1] + dist(P[i - 1], P[i]);
    R.lengthM = R.cum.empty() ? 0 : R.cum.back();
    if (R.noNetwork && dest.kind == 1 && dRwy >= 0 && !R.pts.empty()) {
        TaxiHold h; h.lat = R.pts.back().lat; h.lon = R.pts.back().lon; h.atM = R.lengthM; h.dest = true;
        h.runway = dFromB ? rw[(size_t)dRwy].idB : rw[(size_t)dRwy].idA;
        R.holds.push_back(h);
    }
    R.ok = R.pts.size() >= 2;
    return R;
}

std::vector<std::pair<std::string, double>> runwayEntries(const AptGeo& g, const std::string& end) {
    std::vector<std::pair<std::string, double>> out;
    Local L; L.at(g.lat, g.lon);
    auto xyOf = [&](double la, double lo) { V2 v; L.xy(la, lo, v.x, v.y); return v; };
    for (const auto& r : g.runways) {
        const bool fromA = runwayKey(r.idA) == runwayKey(end), fromB = runwayKey(r.idB) == runwayKey(end);
        if (r.water || (!fromA && !fromB)) continue;
        double la1, lo1, la2, lo2; latLonOf(r.a, la1, lo1); latLonOf(r.b, la2, lo2);
        RwyL x; x.a = xyOf(la1, lo1); x.b = xyOf(la2, lo2); x.len = dist(x.a, x.b);
        if (x.len < 50) return out;
        x.ux = (x.b.x - x.a.x) / x.len; x.uy = (x.b.y - x.a.y) / x.len; x.half = std::max(5.0, r.widthM * 0.5);
        std::map<std::string, double> best;
        for (const auto& e : g.taxiEdges) {
            if (e.runway || e.name.empty()) continue;
            for (int k = 0; k < 2; ++k) {
                if (e.oneway && k == 0) continue;   // (an exit only)
                const auto& in = g.taxiNodes[(size_t)(k ? e.b : e.a)], &outN = g.taxiNodes[(size_t)(k ? e.a : e.b)];
                double al, cr, al2, cr2;
                if (!inRwy(x, xyOf(in.lat, in.lon), x.half + 3, al, cr) || inRwy(x, xyOf(outN.lat, outN.lon), x.half + 3, al2, cr2)) continue;
                const double d = std::max(0.0, fromB ? x.len - al : al);
                auto it = best.find(e.name);
                if (it == best.end() || d < it->second) best[e.name] = d;
            }
        }
        for (const auto& kv : best) out.push_back(kv);
        std::sort(out.begin(), out.end(), [](const std::pair<std::string, double>& a, const std::pair<std::string, double>& b) { return a.second < b.second; });
        break;
    }
    return out;
}

// the route: one leg, or one after another through the points on the way (a tapped runway intersection, then the runway's end: a
// back taxi). Each leg starts where the one before ended, facing the way it came; a hold short on the way is one to stop at
TaxiRoute planTaxi(const AptGeo& g, double lat, double lon, float hdgTrue, const TaxiDest& dest, const AtcRead* atc, const std::vector<TaxiDest>* via) {
    if (!via || via->empty()) return planOne(g, lat, lon, hdgTrue, dest, atc);
    std::vector<TaxiDest> legs(*via);
    legs.push_back(dest);
    TaxiRoute R;
    double la = lat, lo = lon; float hd = hdgTrue;
    for (size_t i = 0; i < legs.size(); ++i) {
        const bool last = i + 1 == legs.size();
        TaxiRoute L = planOne(g, la, lo, hd, legs[i], last ? atc : nullptr);
        if (i == 0) { R.from = L.from; R.atStand = L.atStand; R.offLayout = L.offLayout; }
        R.noNetwork |= L.noNetwork;
        for (const std::string& n : L.notes) if (std::find(R.notes.begin(), R.notes.end(), n) == R.notes.end()) R.notes.push_back(n);
        if (!L.ok) {   // a leg with no way: that leg's end said, nothing drawn
            if (L.pts.size() < 2 && L.notes.empty()) R.notes.push_back("No way to " + (L.to.empty() ? std::string("the point chosen") : L.to) + " from the point before it.");
            R.to = legs.back().kind == 1 ? "Runway " + legs.back().id : L.to;
            R.ok = false; R.pts.clear(); R.segs.clear(); R.holds.clear(); R.chips.clear();
            return R;
        }
        const double off = R.pts.empty() ? 0 : R.cum.back();
        const size_t skip = R.pts.empty() ? 0 : 1;   // (this leg's start is the last one's end)
        for (size_t p = skip; p < L.pts.size(); ++p) {
            R.pts.push_back(L.pts[p]);
            R.cum.push_back(off + L.cum[p]);
        }
        for (const TaxiSeg& sg : L.segs) R.segs.push_back(sg);
        for (TaxiHold h : L.holds) { h.atM += off; if (!last) h.dest = false; R.holds.push_back(h); }
        for (const TaxiChip& c : L.chips) if (R.chips.empty() || R.chips.back().name != c.name) R.chips.push_back(c);
        if (last) { R.to = L.to; R.backTaxi = L.backTaxi; }
        // the next leg: from here, facing along the last stretch
        la = L.pts.back().lat; lo = L.pts.back().lon;
        float trk = hd; taxiPointAt(L, L.lengthM, &trk); hd = trk;
    }
    R.lengthM = R.cum.empty() ? 0 : R.cum.back();
    R.ok = R.pts.size() >= 2 && R.segs.size() + 1 == R.pts.size();
    return R;
}

std::vector<RunwayCross> runwayIntersections(const AptGeo& g) {
    std::vector<RunwayCross> out;
    Local L; L.at(g.lat, g.lon);
    auto xyOf = [&](double la, double lo) { V2 v; L.xy(la, lo, v.x, v.y); return v; };
    std::vector<RwyL> rw;
    for (const auto& r : g.runways) {
        if (r.water) continue;
        double la1, lo1, la2, lo2; latLonOf(r.a, la1, lo1); latLonOf(r.b, la2, lo2);
        RwyL x; x.a = xyOf(la1, lo1); x.b = xyOf(la2, lo2); x.len = dist(x.a, x.b);
        if (x.len < 50) continue;
        x.ux = (x.b.x - x.a.x) / x.len; x.uy = (x.b.y - x.a.y) / x.len; x.half = std::max(5.0, r.widthM * 0.5); x.idA = r.idA; x.idB = r.idB;
        rw.push_back(x);
    }
    std::map<int, size_t> at;   // (a node: its entry in out; a taxiway's name kept over none)
    for (const auto& e : g.taxiEdges) {
        if (e.runway) continue;
        for (int k = 0; k < 2; ++k) {
            if (e.oneway && k == 0) continue;   // (one way off the runway: an exit, not a way on)
            const int in = k ? e.b : e.a, outN = k ? e.a : e.b;
            const auto& A = g.taxiNodes[(size_t)in]; const auto& B = g.taxiNodes[(size_t)outN];
            const V2 pa = xyOf(A.lat, A.lon), pb = xyOf(B.lat, B.lon);
            for (const RwyL& x : rw) {
                double al, cr, al2, cr2;
                if (!inRwy(x, pa, x.half + 3, al, cr) || inRwy(x, pb, x.half + 3, al2, cr2)) continue;
                auto it = at.find(in);
                if (it == at.end()) { at[in] = out.size(); out.push_back({A.lat, A.lon, e.name, x.idA + "/" + x.idB}); }
                else if (out[it->second].taxiway.empty() && !e.name.empty()) out[it->second].taxiway = e.name;
                break;
            }
        }
    }
    return out;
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
        for (size_t w = v; w < r.segs.size() && r.cum[w] < at + 80; ++w) {
            if (r.segs[w].name.empty()) continue;
            if (!r.segs[w].runway) { onto = r.segs[w].name; break; }
            double run = 0; size_t q = w;   // (a runway: onto it when the route goes along it; across it, not)
            while (q < r.segs.size() && r.segs[q].runway) { run += r.cum[q + 1] - r.cum[q]; ++q; }
            if (run >= 150) { onto = r.segs[w].name.compare(0, 7, "Runway ") == 0 ? r.segs[w].name : "Runway " + r.segs[w].name; break; }
            w = q - 1;
        }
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
