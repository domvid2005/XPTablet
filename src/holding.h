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
// near: within 5 degrees of a sector's edge; then other is the entry on the other side, which will do as well.
inline int entryFor(float hdg, float inbound, bool left, bool* near = nullptr, int* other = nullptr) {
    float rel = wrap360(left ? inbound - hdg : hdg - inbound);   // (left turns: the right-turn sectors, mirrored)
    auto sector = [](float r) { return r >= 110 && r < 180 ? ENTRY_TEARDROP : r >= 180 && r < 290 ? ENTRY_PARALLEL : ENTRY_DIRECT; };
    const int e = sector(rel);
    if (near) {
        *near = false;
        for (float edge : {110.0f, 180.0f, 290.0f}) {
            float d = std::fabs(rel - edge); d = std::min(d, 360.0f - d);
            if (d > 5.0f) continue;
            *near = true;   // (the entry across this edge)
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

} // namespace hold
} // namespace xpt
