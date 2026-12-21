// Holding: the maximum holding speed and the leg's time for an altitude under the FAA's, Transport Canada's or ICAO's rules, and the
// entry (direct, parallel or teardrop) for the heading an aircraft reaches the fix on. No X-Plane or drawing here (the Holds app,
// and the tests).
//   FAA (AIM 5-3-8): up to 6,000 ft MSL 200 KIAS, 6,001 to 14,000 ft 230, 14,001 ft and above 265; 210 where charted (6,001 to
//     14,000 ft), USAF fields 310 and Navy fields 230 unless charted. Inbound leg 1 minute at or below 14,000 ft, 1.5 above.
//   Transport Canada (TC AIM RAC 10.6, 10.7): the same speeds (200 / 230 / 265) and legs; 310 KIAS for a climb in the hold.
//   ICAO (PANS-OPS, Doc 8168): up to 14,000 ft 230 KIAS (170 for holds limited to Cat A and B), above 14,000 to 20,000 ft 240, above
//     20,000 to 34,000 ft 265, above 34,000 ft Mach 0.83; in turbulence 280 KIAS (or Mach 0.80, the lesser, above 14,000 ft).
//     Leg 1 minute at or below 14,000 ft, 1.5 above.
// Entries (the 70-degree line through the fix): for right turns, with the aircraft's heading measured from the inbound course
// clockwise, 110 to 180 a teardrop, 180 to 290 a parallel, the rest direct; left turns mirrored. 5 degrees either side of a
// boundary, either entry will do.
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

namespace xpt {
namespace hold {

enum Rules { RULES_AUTO = 0, RULES_FAA, RULES_CANADA, RULES_ICAO };
enum Entry { ENTRY_DIRECT = 0, ENTRY_PARALLEL, ENTRY_TEARDROP };

inline const char* rulesName(int r) { return r == RULES_FAA ? "FAA" : r == RULES_CANADA ? "Canada" : r == RULES_ICAO ? "ICAO" : "Auto"; }
inline const char* entryName(int e) { return e == ENTRY_PARALLEL ? "Parallel" : e == ENTRY_TEARDROP ? "Teardrop" : "Direct"; }

// Whose rules apply by an ICAO code: an airport's (KSBN, CYYZ) or a navigation data region's (K6, CY, PA). The United States and its
// territories (K, PA Alaska, PH Hawaii, PG Guam and the Marianas, PF/PO/PP Alaska's others, TJ Puerto Rico, TI the US Virgin
// Islands) the FAA's; Canada (C) Transport Canada's; the rest ICAO's. RULES_AUTO when there is no code.
inline int rulesFor(const std::string& code) {
    if (code.empty()) return RULES_AUTO;
    const char a = (char)std::toupper((unsigned char)code[0]), b = code.size() > 1 ? (char)std::toupper((unsigned char)code[1]) : 0;
    if (a == 'K') return RULES_FAA;
    if (a == 'C') return RULES_CANADA;
    if (a == 'P' && (b == 'A' || b == 'H' || b == 'G' || b == 'F' || b == 'O' || b == 'P')) return RULES_FAA;
    if (a == 'T' && (b == 'J' || b == 'I')) return RULES_FAA;
    return RULES_ICAO;
}

struct Limits {
    int kias = 0;           // the maximum holding speed (0 when it is a Mach number: mach)
    float mach = 0;         // above 34,000 ft under ICAO: Mach 0.83
    int legSec = 60;        // the inbound leg (FAA) or outbound leg (ICAO), no wind: 60 or 90 seconds
    std::string band;       // the altitudes it applies to ("6,001 to 14,000 ft", "up to 6,000 ft")
    std::string note;       // what else applies (charted speeds, turbulence, Cat A and B)
};

inline Limits limits(int rules, float altFt) {
    Limits l;
    l.legSec = altFt <= 14000.5f ? 60 : 90;
    if (rules == RULES_ICAO) {
        if (altFt <= 14000.5f) {
            l.kias = 230; l.band = "up to 14,000 ft";
            l.note = "Holds for Cat A and B only: 170 KIAS. In turbulence up to 280 KIAS: tell ATC.";
        } else if (altFt <= 20000.5f) {
            l.kias = 240; l.band = "14,001 to 20,000 ft";
            l.note = "In turbulence up to 280 KIAS or Mach 0.80, the lesser: tell ATC.";
        } else if (altFt <= 34000.5f) {
            l.kias = 265; l.band = "20,001 to 34,000 ft";
            l.note = "In turbulence up to 280 KIAS or Mach 0.80, the lesser: tell ATC.";
        } else {
            l.mach = 0.83f; l.band = "above 34,000 ft";
            l.note = "Mach 0.83 in turbulence too.";
        }
        return l;
    }
    // the FAA's and Transport Canada's (the same speeds)
    if (altFt <= 6000.5f) { l.kias = 200; l.band = "up to 6,000 ft"; }
    else if (altFt <= 14000.5f) { l.kias = 230; l.band = "6,001 to 14,000 ft"; }
    else { l.kias = 265; l.band = "14,001 ft and above"; }
    if (rules == RULES_CANADA) l.note = "310 KIAS when cleared to climb in the hold.";
    else if (altFt > 6000.5f && altFt <= 14000.5f) l.note = "210 KIAS where charted. USAF fields 310, Navy fields 230, unless charted.";
    else l.note = "Lower where charted. USAF fields 310, Navy fields 230, unless charted.";
    return l;
}

inline float wrap360(float d) { d = std::fmod(d, 360.0f); return d < 0 ? d + 360.0f : d; }

// The entry for reaching the fix on heading hdg (magnetic), the hold's inbound course inbound (magnetic), turns left or right.
// nearEdge: within 5 degrees of a sector's edge; then other is the entry on the other side, which will do as well.
inline int entryFor(float hdg, float inbound, bool left, bool* nearEdge = nullptr, int* other = nullptr) {
    float rel = wrap360(left ? inbound - hdg : hdg - inbound);   // (left turns: the right-turn sectors, mirrored)
    auto sector = [](float r) { return r >= 110 && r < 180 ? ENTRY_TEARDROP : r >= 180 && r < 290 ? ENTRY_PARALLEL : ENTRY_DIRECT; };
    const int e = sector(rel);
    if (nearEdge) {
        *nearEdge = false;
        for (float edge : {110.0f, 180.0f, 290.0f}) {
            float d = std::fabs(rel - edge); d = std::min(d, 360.0f - d);
            if (d > 5.0f) continue;
            *nearEdge = true;   // (the entry across this edge)
            const int a = sector(wrap360(edge - 1.0f)), b = sector(wrap360(edge + 1.0f));
            if (other) *other = a == e ? b : a;
        }
    }
    return e;
}

inline float outboundCourse(float inbound) { return wrap360(inbound + 180.0f); }
// the teardrop's outbound heading: 30 degrees off the outbound course, toward the holding side
inline float teardropHeading(float inbound, bool left) { return wrap360(inbound + 180.0f + (left ? 30.0f : -30.0f)); }

// The hold's size, no wind: its turns at the standard rate (3 degrees a second: half a circle a minute, so the radius is the speed's
// distance a minute over pi) and its legs, the speed's distance for the leg's time, or the distance given. Nautical miles.
inline float turnRadiusNm(float kt) { return kt / (60.0f * 3.14159265f); }
inline float legNm(float kt, int legSec, float distNm) { return distNm > 0 ? distNm : kt * legSec / 3600.0f; }

// A point of the hold's racetrack, in nautical miles east and north of the fix (the inbound course inboundTrue, true): k from 0 to 1
// all the way round from the fix (the turn, outbound, the turn, inbound back to the fix).
inline void racetrackPoint(float k, float inboundTrue, bool left, float legNm_, float rNm, float& east, float& north) {
    const float th = inboundTrue * 0.0174533f, ux = std::sin(th), uy = std::cos(th);       // along the inbound course
    const float nx = left ? -uy : uy, ny = left ? ux : -ux;                                 // across, to the holding side
    const float turn = 3.14159265f * rNm, total = 2 * turn + 2 * legNm_;
    float d = std::max(0.0f, std::min(1.0f, k)) * total;
    if (d < turn) {   // the turn at the fix: round from the fix to the outbound leg's start
        const float t = d / rNm;
        east = nx * rNm - nx * rNm * std::cos(t) + ux * rNm * std::sin(t); north = ny * rNm - ny * rNm * std::cos(t) + uy * rNm * std::sin(t);
        return;
    }
    d -= turn;
    if (d < legNm_) { east = 2 * nx * rNm - ux * d; north = 2 * ny * rNm - uy * d; return; }   // outbound
    d -= legNm_;
    if (d < turn) {   // the far turn: round to the inbound leg's start
        const float t = d / rNm, cx = nx * rNm - ux * legNm_, cy = ny * rNm - uy * legNm_;
        east = cx + nx * rNm * std::cos(t) - ux * rNm * std::sin(t); north = cy + ny * rNm * std::cos(t) - uy * rNm * std::sin(t);
        return;
    }
    d -= turn;
    east = -ux * (legNm_ - d); north = -uy * (legNm_ - d);   // inbound, to the fix
}

// A published hold, as X-Plane's earth_hold.dat lists it (XP-HOLD1140): the fix's code, its ICAO region, the terminal area
// (an airport's code, or ENRT), its type (11 fix, 2 NDB, 3 VHF navaid), the inbound course (magnetic), the leg's time in minutes or
// its length in nm (the other 0), the turns, the minimum and maximum altitudes (0: none) and the speed limit (0: the rules').
//   LBU ED ENRT 3 178.0 1.0 0.0 L 5000 0 0
struct PublishedHold { std::string ident, region, area; int type = 0; float inbound = 0, legMin = 0, legNm = 0; bool left = false; int minAlt = 0, maxAlt = 0, speed = 0; };
inline bool parseHoldLine(const std::string& line, PublishedHold& h) {
    std::string w[11]; int n = 0; size_t i = 0;
    while (i < line.size() && n < 11) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r' || line[i] == '\n')) ++i;
        if (i >= line.size()) break;
        const size_t s = i; while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r' && line[i] != '\n') ++i;
        w[n++] = line.substr(s, i - s);
    }
    if (n < 11 || (w[7] != "L" && w[7] != "R")) return false;
    h.ident = w[0]; h.region = w[1]; h.area = w[2]; h.type = std::atoi(w[3].c_str());
    h.inbound = (float)std::atof(w[4].c_str()); h.legMin = (float)std::atof(w[5].c_str()); h.legNm = (float)std::atof(w[6].c_str());
    h.left = w[7] == "L"; h.minAlt = std::atoi(w[8].c_str()); h.maxAlt = std::atoi(w[9].c_str()); h.speed = std::atoi(w[10].c_str());
    return h.inbound >= 0 && h.inbound <= 360 && (h.legMin > 0 || h.legNm > 0);
}

// An unpublished hold's fix, defined from a navaid or fix by a radial (or bearing, magnetic) and a distance, typed as a
// place-bearing-distance: "SBN/090/15" (slashes or spaces), or packed the way FMSs take it, "SBN090015" (3 digits of bearing, 3 of
// distance; "SBN090/15" too). Distances up to 999 nm, a decimal allowed ("SBN/090/12.5"). False for a plain fix ("SBNAP").
struct Pbd { std::string ident; int radial = -1; float distNm = -1; };
inline bool parsePbd(const std::string& in, Pbd& out) {
    std::string t; for (char c : in) t += (c == ' ' || c == '-') ? '/' : (char)std::toupper((unsigned char)c);
    std::string parts[3]; int n = 0;
    for (char c : t) { if (c == '/') { if (n < 2 && !parts[n].empty()) ++n; else if (n >= 2) return false; } else parts[n] += c; }
    auto digits = [](const std::string& x, bool dot) { if (x.empty()) return false; int dots = 0;
        for (char c : x) { if (c == '.' && dot) ++dots; else if (c < '0' || c > '9') return false; } return dots <= 1 && x != "."; };
    std::string id, r, d;
    if (n == 2) { id = parts[0]; r = parts[1]; d = parts[2]; }
    else if (n == 1) {   // "SBN090/15": the bearing packed onto the ident
        if (parts[0].size() < 5) return false;
        id = parts[0].substr(0, parts[0].size() - 3); r = parts[0].substr(parts[0].size() - 3); d = parts[1];
    } else {   // "SBN090015"
        if (parts[0].size() < 8) return false;
        const size_t k = parts[0].size() - 6;
        id = parts[0].substr(0, k); r = parts[0].substr(k, 3); d = parts[0].substr(k + 3);
        if (!digits(d, false)) return false;
    }
    if (id.empty() || id.size() > 7 || !std::isalpha((unsigned char)id[0]) || !digits(r, false) || r.size() > 3 || !digits(d, true)) return false;
    for (char c : id) if (!std::isalnum((unsigned char)c)) return false;
    const int rad = std::atoi(r.c_str()); const float dist = (float)std::atof(d.c_str());
    if (rad < 0 || rad > 360 || dist <= 0 || dist > 999) return false;
    out.ident = id; out.radial = rad % 360; out.distNm = dist;
    return true;
}
// The point distNm along a true bearing from lat, lon (a sphere: a few metres' difference at these ranges).
inline void destination(double lat, double lon, double brgTrue, double distNm, double& lat2, double& lon2) {
    const double k = 3.14159265358979323846 / 180.0, d = distNm / 3440.065, b = brgTrue * k, p1 = lat * k, l1 = lon * k;
    const double p2 = std::asin(std::sin(p1) * std::cos(d) + std::cos(p1) * std::sin(d) * std::cos(b));
    const double l2 = l1 + std::atan2(std::sin(b) * std::sin(d) * std::cos(p1), std::cos(d) - std::sin(p1) * std::sin(p2));
    lat2 = p2 / k; lon2 = std::fmod(l2 / k + 540.0, 360.0) - 180.0;
}

} // namespace hold
} // namespace xpt
