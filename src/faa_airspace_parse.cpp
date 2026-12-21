#include "faa_airspace_parse.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "json_mini.h"

namespace xpt {
namespace faasp {
namespace {

std::string str(const wx::Json* p, const char* k) {
    const wx::Json* v = p ? p->get(k) : nullptr;
    if (!v || v->type == wx::Json::Null) return "";
    std::string s = v->asString();
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    return s;
}
double num(const wx::Json* p, const char* k, double d = 0) {
    const wx::Json* v = p ? p->get(k) : nullptr;
    return v ? v->asNum(d) : d;
}
std::string thousands(long v) {
    char b[32];
    if (v >= 1000) std::snprintf(b, sizeof b, "%ld,%03ld", v / 1000, v % 1000);
    else std::snprintf(b, sizeof b, "%ld", v);
    return b;
}
// a ring's points (GeoJSON: [lon, lat]; lonFirst false: [lat, lon], as some WFS answers give EPSG:4326)
bool ringOf(const wx::Json& r, bool lonFirst, std::vector<std::pair<float, float>>& out) {
    if (r.type != wx::Json::Arr) return false;
    for (const wx::Json& pt : r.arr) {
        if (pt.type != wx::Json::Arr || pt.arr.size() < 2) continue;
        const double a = pt.arr[0].asNum(), b = pt.arr[1].asNum();
        const double lat = lonFirst ? b : a, lon = lonFirst ? a : b;
        if (std::fabs(lat) > 90 || std::fabs(lon) > 180) continue;
        out.push_back({(float)lat, (float)lon});
    }
    return out.size() >= 3;
}
// which way round a TFR's coordinates are: [lon, lat] unless the first number can't be a longitude's (in the US, |lon| > 60)
bool lonFirstOf(const wx::Json& geom) {
    const wx::Json* c = geom.get("coordinates");
    while (c && c->type == wx::Json::Arr && !c->arr.empty() && c->arr[0].type == wx::Json::Arr) {
        const wx::Json& first = c->arr[0];
        if (!first.arr.empty() && first.arr[0].type == wx::Json::Num && first.arr.size() >= 2) {
            const double a = first.arr[0].num, b = first.arr[1].num;
            if (std::fabs(a) > 90) return true;
            if (std::fabs(b) > 90) return false;
            return std::fabs(a) >= std::fabs(b);   // (the US: a longitude's the bigger number)
        }
        c = &first;
    }
    return true;
}

} // namespace

std::string altitudeText(double val, const std::string& uom, const std::string& code, int* ft) {
    double v = val;
    if (uom == "FL") v = val * 100;
    else if (uom == "M") v = val / 0.3048;
    const long f = std::lround(v);
    if (code == "UNLTD") { if (ft) *ft = -2; return "Unlimited"; }
    if (code == "STD" || uom == "FL") { if (ft) *ft = (int)f; char b[16]; std::snprintf(b, sizeof b, "FL%03ld", f / 100); return b; }
    if ((code == "SFC" || code == "GND") && f <= 0) { if (ft) *ft = -1; return "Surface"; }
    if (ft) *ft = (int)f;
    if (code == "SFC" || code == "AGL" || code == "GND") return thousands(f) + " ft AGL";
    if (code == "MSL") return thousands(f) + " ft MSL";
    if (f <= 0 && code.empty()) { if (ft) *ft = -1; return "Surface"; }
    return thousands(f) + " ft";
}

bool parse(const std::string& text, int layer, std::vector<FaaArea>& out, bool* more) {
    if (more) *more = false;
    wx::Json j;
    if (!wx::parseJson(text, j) || j.type != wx::Json::Obj) return false;
    const wx::Json* feats = j.get("features");
    if (!feats || feats->type != wx::Json::Arr) return false;
    if (more) {
        const wx::Json* e = j.get("exceededTransferLimit");
        if (!e) if (const wx::Json* pr = j.get("properties")) e = pr->get("exceededTransferLimit");
        *more = e && e->type == wx::Json::Bool && e->b;
    }
    for (const wx::Json& ft : feats->arr) {
        const wx::Json* pr = ft.get("properties");
        const wx::Json* geom = ft.get("geometry");
        if (!geom || geom->type != wx::Json::Obj) continue;
        FaaArea a;
        if (layer == 0) {
            const std::string cls = str(pr, "CLASS"), lt = str(pr, "LOCAL_TYPE");
            if (cls == "B") a.kind = FAA_B;
            else if (cls == "C") a.kind = FAA_C;
            else if (cls == "D") a.kind = FAA_D;
            else if (lt == "CLASS_E2" || lt == "CLASS_E3" || lt == "CLASS_E4") a.kind = FAA_E;   // (to the surface, and its extensions)
            else if (lt == "CLASS_E5") a.kind = FAA_E700;                                         // (from 700 ft, or 1,200 ft, above the ground)
            else if (lt == "CLASS_E6") a.kind = FAA_E6;                                           // (from 1,200 ft AGL or higher: Class G up to 14,500 outside)
            else continue;
            a.ident = str(pr, "IDENT");
            a.times = str(pr, "WKHR_RMK");
        } else if (layer == 1) {
            const std::string t = str(pr, "TYPE_CODE");
            if (t == "R") a.kind = FAA_R;
            else if (t == "P") a.kind = FAA_P;
            else if (t == "MOA") a.kind = FAA_MOA;
            else if (t == "W") a.kind = FAA_W;
            else if (t == "A") a.kind = FAA_A;
            else if (t == "D") a.kind = FAA_DANGER;
            else continue;
            a.times = str(pr, "TIMESOFUSE");
            a.agency = str(pr, "CONT_AGENT");
            a.remarks = str(pr, "REMARKS");
        } else {
            a.kind = FAA_TFR;
            a.notam = str(pr, "NOTAM_KEY");
            const size_t dash = a.notam.find('-');
            if (dash != std::string::npos) a.notam.resize(dash);   // ("5/6914-1-FDC-F": NOTAM 5/6914)
            a.remarks = str(pr, "LEGAL");
            a.agency = str(pr, "CNS_LOCATION_ID");
        }
        a.id = str(pr, "GLOBAL_ID");
        if (a.id.empty()) a.id = layer == 2 ? "TFR " + str(pr, "NOTAM_KEY") : str(pr, "OBJECTID");
        if (layer == 2) a.id = "TFR " + str(pr, "NOTAM_KEY") + " " + str(pr, "GID");
        a.name = str(pr, layer == 2 ? "TITLE" : "NAME");
        if (layer != 2) {
            // (up to, not including: "TNI", as Class D under a Class B shelf: the ceiling as the last foot in it, 2,999 for 3,000)
            const bool tni = str(pr, "UPPER_DESC") == "TNI" && str(pr, "UPPER_UOM") != "FL" && str(pr, "UPPER_CODE") != "STD" && num(pr, "UPPER_VAL") > 1;
            a.upper = altitudeText(num(pr, "UPPER_VAL") - (tni ? 1 : 0), str(pr, "UPPER_UOM"), str(pr, "UPPER_CODE"), &a.upperFt);
            a.lower = altitudeText(num(pr, "LOWER_VAL"), str(pr, "LOWER_UOM"), str(pr, "LOWER_CODE"), &a.lowerFt);
            // (E5s from 1,200 ft: most of a state each, "MICHIGAN CLASS E5", round its 700 ft areas: the same thing as an E6, Class G
            // up to 14,500 beyond it; not a transition area)
            if (a.kind == FAA_E700 && a.lowerFt >= 1200) a.kind = FAA_E6;
        }
        const std::string gt = str(geom, "type");
        const wx::Json* c = geom->get("coordinates");
        if (!c || c->type != wx::Json::Arr) continue;
        const bool lonFirst = layer == 2 ? lonFirstOf(*geom) : true;
        auto addPoly = [&](const wx::Json& poly) {
            if (poly.type != wx::Json::Arr) return;
            bool first = true;
            for (const wx::Json& r : poly.arr) {   // (the outer ring, then any holes: even-odd inside them)
                std::vector<std::pair<float, float>> ring;
                if (ringOf(r, lonFirst, ring)) { a.rings.push_back(std::move(ring)); a.holes.push_back(first ? 0 : 1); }
                first = false;
            }
        };
        if (gt == "Polygon") addPoly(*c);
        else if (gt == "MultiPolygon") for (const wx::Json& poly : c->arr) addPoly(poly);
        if (a.rings.empty()) continue;
        a.la0 = 90; a.la1 = -90; a.lo0 = 180; a.lo1 = -180;
        for (const auto& r : a.rings) for (const auto& q : r) {
            a.la0 = std::min(a.la0, (double)q.first); a.la1 = std::max(a.la1, (double)q.first);
            a.lo0 = std::min(a.lo0, (double)q.second); a.lo1 = std::max(a.lo1, (double)q.second);
        }
        out.push_back(std::move(a));
    }
    return true;
}

const char* kindName(int kind) {
    switch (kind) {
    case FAA_B: return "Class B";
    case FAA_C: return "Class C";
    case FAA_D: return "Class D";
    case FAA_E: return "Class E To The Surface";
    case FAA_R: return "Restricted Area";
    case FAA_P: return "Prohibited Area";
    case FAA_MOA: return "Military Operations Area";
    case FAA_W: return "Warning Area";
    case FAA_A: return "Alert Area";
    case FAA_DANGER: return "Danger Area";
    case FAA_TFR: return "Temporary Flight Restriction";
    case FAA_E700: return "Class E Transition Area";
    case FAA_E6: return "Class E";
    }
    return "Airspace";
}

std::vector<std::pair<std::string, std::string>> rules(int kind) {
    switch (kind) {
    case FAA_B: return {
        {"Entry", "An ATC clearance: \"Cleared into the Class Bravo.\" Student pilots need an endorsement, and some Class B airports don't allow them."},
        {"Equipment", "Two-way radio, and a Mode C transponder with ADS-B Out within 30 nm of the primary airport (the Mode C veil)."},
        {"Speed", "250 KIAS below 10,000 ft MSL. 200 KIAS under its shelves, or in a VFR corridor through it."},
        {"VFR Minimums", "3 SM visibility, clear of clouds."}};
    case FAA_C: return {
        {"Entry", "Two-way radio contact with ATC before you enter: they answer with your callsign."},
        {"Equipment", "Two-way radio, and a Mode C transponder with ADS-B Out in it and above it, up to 10,000 ft MSL."},
        {"Speed", "200 KIAS at or below 2,500 ft AGL within 4 nm of the primary airport; 250 KIAS below 10,000 ft MSL."},
        {"VFR Minimums", "3 SM visibility; 500 ft below, 1,000 ft above and 2,000 ft beside clouds."}};
    case FAA_D: return {
        {"Entry", "Two-way radio contact with the tower before you enter. With the tower closed, it's usually Class E or G: see its hours."},
        {"Speed", "200 KIAS at or below 2,500 ft AGL within 4 nm of the primary airport; 250 KIAS below 10,000 ft MSL."},
        {"VFR Minimums", "3 SM visibility; 500 ft below, 1,000 ft above and 2,000 ft beside clouds."}};
    case FAA_E: return {
        {"Entry", "No clearance needed VFR; IFR needs one."},
        {"Speed", "250 KIAS below 10,000 ft MSL."},
        {"VFR Minimums", "3 SM visibility; 500 ft below, 1,000 ft above and 2,000 ft beside clouds."}};
    case FAA_R: return {
        {"Entry", "Not while it's active without the controlling agency's permission: ask ATC. Hazards like artillery, missiles and aerial gunnery."},
        {"IFR", "ATC keeps IFR flights clear of it while it's active, or clears them through it when it isn't."}};
    case FAA_P: return {{"Entry", "No flight in it without the using agency's permission, for national security or welfare."}};
    case FAA_MOA: return {
        {"Entry", "VFR flight is allowed, but take care: military aircraft may be flying fast and doing aerobatics. Ask Flight Service or ATC whether it's active."},
        {"IFR", "ATC keeps IFR flights clear of it while it's active, or clears them through it."}};
    case FAA_W: return {{"Entry", "Hazards like a Restricted Area's, but from 3 nm offshore over international waters: there's no right to keep you out. Take care."}};
    case FAA_A: return {{"Entry", "A high volume of pilot training or unusual flying. No permission needed, but take extra care: every pilot in it is responsible for avoiding the others."}};
    case FAA_DANGER: return {{"Entry", "Activities dangerous to flight at times: take care, and ask ATC."}};
    case FAA_E700: return {
        {"Where", "Class E from its floor (usually 700 ft AGL, around an airport with an instrument approach) up to 18,000 ft MSL; Class G below it."},
        {"Entry", "No clearance needed VFR; IFR needs one."},
        {"Speed", "250 KIAS below 10,000 ft MSL."},
        {"VFR Minimums", "In it, below 10,000 ft MSL: 3 SM visibility; 500 ft below, 1,000 ft above and 2,000 ft beside clouds. Below it (Class G, under 1,200 ft AGL, by day): 1 SM, clear of clouds."}};
    case FAA_E6: return {
        {"Where", "Class E from its floor up to 18,000 ft MSL. Outside its shaded edge, Class G goes up to 14,500 ft MSL (much of Alaska, parts of the West)."},
        {"Entry", "No clearance needed VFR; IFR needs one."},
        {"VFR Minimums", "Below 10,000 ft MSL: 3 SM visibility; 500 ft below, 1,000 ft above and 2,000 ft beside clouds. At or above 10,000 ft MSL: 5 SM; 1,000 ft below and above, 1 SM beside."}};
    case FAA_TFR: return {
        {"Entry", "No flight in it without authorization unless the NOTAM allows it. Read the NOTAM for its altitudes, times and who may fly in it."},
        {"Penalty", "Breaking a TFR can mean an intercept, a certificate action and a fine."}};
    }
    return {};
}

std::string shelfLabel(const FaaArea& a) {
    // (hundreds of feet, as a sectional; a ceiling up to, not including, a thousand as its last foot in full: 2,999, not 30)
    auto h = [](int ft) { char b[16]; if (ft == -1) return std::string("SFC"); if (ft < 0) return std::string(""); if (ft % 100 == 99) return thousands(ft);
                          std::snprintf(b, sizeof b, "%d", (int)std::lround(ft / 100.0)); return std::string(b); };
    const std::string up = h(a.upperFt), lo = h(a.lowerFt);
    if (up.empty() || lo.empty()) return "";
    return up + "/" + lo;
}

} // namespace faasp
} // namespace xpt
