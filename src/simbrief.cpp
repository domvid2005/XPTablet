#include "simbrief.h"
#include <vector>
#include <functional>
#include <set>
#include <map>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <ctime>

#include "json_mini.h"

namespace xpt {
namespace {
std::string hmOf(double sec) {   // 4500 -> "1h 15m"
    if (sec <= 0) return std::string();
    const int m = (int)std::lround(sec / 60.0);
    char b[24];
    if (m >= 60) std::snprintf(b, sizeof b, "%dh %02dm", m / 60, m % 60); else std::snprintf(b, sizeof b, "%d min", m);
    return b;
}
std::string clockOfSec(double sec) {   // 2520 -> "0:42"
    const int m = (int)std::lround(sec / 60.0);
    char b[16];
    std::snprintf(b, sizeof b, "%d:%02d", m / 60, m % 60);
    return b;
}
} // namespace

std::string simbriefUrl(const std::string& user) {
    std::string q;
    for (unsigned char c : user) { if (std::isalnum(c) || c == '-' || c == '_' || c == '.') q += (char)c; else { char b[4]; std::snprintf(b, sizeof b, "%%%02X", c); q += b; } }
    const bool id = !user.empty() && std::all_of(user.begin(), user.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
    return std::string("https://www.simbrief.com/api/xml.fetcher.php?") + (id ? "userid=" : "username=") + q + "&json=1";
}

FlightPlan parseSimbrief(const std::string& body) {
    FlightPlan p;
    wx::Json j;
    if (!wx::parseJson(body, j)) p.status = "SimBrief's answer could not be read";
    else {
        auto str = [](const wx::Json* o, const char* k) { const wx::Json* v = o ? o->get(k) : nullptr; return v ? v->asString() : std::string(); };
        auto num = [](const wx::Json* o, const char* k) { const wx::Json* v = o ? o->get(k) : nullptr; return v ? v->asNum(0) : 0.0; };
        const wx::Json* gen = j.get("general");
        const wx::Json* org = j.get("origin");
        const wx::Json* dst = j.get("destination");
        const wx::Json* alt = j.get("alternate");
        if (alt && alt->type == wx::Json::Arr && !alt->arr.empty()) alt = &alt->arr[0];
        const wx::Json* fuel = j.get("fuel");
        const wx::Json* wts = j.get("weights");
        const wx::Json* times = j.get("times");
        const wx::Json* acf = j.get("aircraft");
        const wx::Json* atc = j.get("atc");
        const wx::Json* prm = j.get("params");
        const wx::Json* files = j.get("files");
        const wx::Json* nav = j.get("navlog");
        const wx::Json* fix = nav ? nav->get("fix") : nullptr;
        p.origin = str(org, "icao_code"); p.originName = str(org, "name"); p.originRunway = str(org, "plan_rwy");
        p.dest = str(dst, "icao_code"); p.destName = str(dst, "name"); p.destRunway = str(dst, "plan_rwy");
        p.alternate = str(alt, "icao_code"); p.alternateName = str(alt, "name"); p.alternateRunway = str(alt, "plan_rwy");
        p.alternateLat = num(alt, "pos_lat"); p.alternateLon = num(alt, "pos_long");
        p.callsign = str(atc, "callsign");
        if (p.callsign.empty()) p.callsign = str(gen, "icao_airline") + str(gen, "flight_number");
        p.aircraft = str(acf, "icaocode"); if (p.aircraft.empty()) p.aircraft = str(acf, "icao_code");
        p.registration = str(acf, "reg");
        p.units = str(prm, "units");
        p.route = str(gen, "route");
        const double fl = num(gen, "initial_altitude");
        if (fl > 0) { char b[16]; std::snprintf(b, sizeof b, fl >= 18000 ? "FL%03.0f" : "%.0f ft", fl >= 18000 ? fl / 100 : fl); p.cruise = b; }
        p.distanceNm = str(gen, "route_distance");
        p.ete = hmOf(num(times, "est_time_enroute"));
        p.costIndex = str(gen, "costindex");
        const double wind = num(gen, "avg_wind_comp");
        if (wind != 0) { char b[24]; std::snprintf(b, sizeof b, "%s%.0f kt", wind > 0 ? "tail " : "head ", std::fabs(wind)); p.avgWind = b; }
        p.blockFuel = str(fuel, "plan_ramp"); p.tripFuel = str(fuel, "enroute_burn"); p.reserveFuel = str(fuel, "reserve");
        p.altnFuel = str(fuel, "alternate_burn"); p.taxiFuel = str(fuel, "taxi"); p.extraFuel = str(fuel, "extra");
        p.ofpId = str(prm, "request_id") + "/" + str(prm, "time_generated");
        p.zfw = str(wts, "est_zfw"); p.tow = str(wts, "est_tow"); p.ldw = str(wts, "est_ldw");
        // the load: empty weight, passengers and their bags, freight, the payload of them all; and the limits
        p.oew = str(wts, "oew"); p.payload = str(wts, "payload"); p.freight = str(wts, "freight_added");
        p.paxCount = str(wts, "pax_count_actual"); if (p.paxCount.empty()) p.paxCount = str(wts, "pax_count");
        p.bags = str(wts, "bag_count_actual"); if (p.bags.empty()) p.bags = str(wts, "bag_count");
        {
            const double nPax = std::atof(p.paxCount.c_str()), per = num(wts, "pax_weight"), nBag = std::atof(p.bags.c_str()), perBag = num(wts, "bag_weight");
            if (nPax > 0 && per > 0) p.paxWeight = std::to_string((long long)std::llround(nPax * per));
            if (nBag > 0 && perBag > 0) p.bagWeight = std::to_string((long long)std::llround(nBag * perBag));
        }
        p.maxZfw = str(wts, "max_zfw"); p.maxTow = str(wts, "max_tow"); p.maxLdw = str(wts, "max_ldw");
        {   // the briefing: SimBrief's PDF of the OFP
            const wx::Json* pdf = files ? files->get("pdf") : nullptr;
            const std::string dir = str(files, "directory"), link = str(pdf, "link");
            if (!link.empty()) p.pdfUrl = link.compare(0, 4, "http") == 0 ? link : dir + link;
        }
        {   // the briefing's parts: weather (METAR and TAF of departure, destination, alternates), NOTAMs, the ATC plan, the OFP's text
            const wx::Json* wxj = j.get("weather");
            auto reports = [&](const char* key, const std::string& head) {   // a string, or a list of them (several alternates)
                const wx::Json* v = wxj ? wxj->get(key) : nullptr;
                if (!v) return;
                std::vector<std::string> texts;
                if (v->type == wx::Json::Arr) { for (const wx::Json& e : v->arr) texts.push_back(e.asString()); } else texts.push_back(v->asString());
                for (std::string& t : texts) { while (!t.empty() && (t.back() == ' ' || t.back() == '\n')) t.pop_back(); if (!t.empty()) p.weather.push_back({head, t}); }
            };
            const std::string o = p.origin, d = p.dest, a = p.alternate.empty() ? std::string("Alternate") : p.alternate;
            reports("orig_metar", o + " METAR"); reports("orig_taf", o + " TAF");
            reports("dest_metar", d + " METAR"); reports("dest_taf", d + " TAF");
            reports("altn_metar", a + " METAR"); reports("altn_taf", a + " TAF");
            reports("toaltn_metar", "Takeoff Alternate METAR"); reports("toaltn_taf", "Takeoff Alternate TAF");
            reports("eualtn_metar", "En Route Alternate METAR"); reports("eualtn_taf", "En Route Alternate TAF");
            auto notamsOf = [&](const wx::Json* apt, const std::string& icao) {
                const wx::Json* n = apt ? apt->get("notam") : nullptr;
                if (!n) return;
                auto one = [&](const wx::Json& e) {
                    std::string t = str(&e, "notam_text"); if (t.empty()) t = str(&e, "notam_raw"); if (t.empty()) t = str(&e, "text"); if (t.empty() && e.type == wx::Json::Str) t = e.str;
                    if (t.empty()) return;
                    const std::string id = str(&e, "notam_id");
                    p.notams.push_back({icao + (id.empty() ? std::string() : "  " + id), t});
                };
                if (n->type == wx::Json::Arr) { for (const wx::Json& e : n->arr) one(e); } else one(*n);
            };
            notamsOf(org, p.origin); notamsOf(dst, p.dest); notamsOf(alt, p.alternate);
            p.atcPlan = str(atc, "flightplan_text");
            const wx::Json* tx = j.get("text");
            const std::string html = str(tx, "plan_html");
            if (!html.empty()) {   // markup out: <br> and the end of a block as new lines, entities decoded, the rest as it is (it is a <pre>)
                std::string out;
                for (size_t i = 0; i < html.size();) {
                    if (html[i] == '<') {
                        const size_t e = html.find('>', i);
                        if (e == std::string::npos) break;
                        std::string tag = html.substr(i + 1, e - i - 1);
                        for (char& c : tag) c = (char)std::tolower((unsigned char)c);
                        if (tag.compare(0, 2, "br") == 0 || tag == "/div" || tag == "/p" || tag == "/h1" || tag == "/h2" || tag == "/h3" || tag == "/tr") out += '\n';
                        if (tag.compare(0, 2, "h2") == 0 && tag.find("page-break") != std::string::npos) out += "\n\f";   // (a new page)
                        i = e + 1;
                    } else if (html[i] == '&') {
                        const size_t e = html.find(';', i);
                        const std::string ent = e == std::string::npos || e - i > 8 ? std::string() : html.substr(i, e - i + 1);
                        if (ent == "&amp;") out += '&'; else if (ent == "&lt;") out += '<'; else if (ent == "&gt;") out += '>'; else if (ent == "&quot;") out += '"';
                        else if (ent == "&nbsp;" || ent == "&#160;") out += ' '; else if (ent == "&#39;" || ent == "&apos;") out += '\'';
                        else { out += '&'; ++i; continue; }
                        i = e + 1;
                    } else if (html[i] == '\r') ++i;
                    else out += html[i++];
                }
                p.ofpText = out;
            }
        }
        auto addLeg = [&](const wx::Json& f) {
            FlightPlan::Leg l;
            l.ident = str(&f, "ident"); l.airway = str(&f, "via_airway"); l.type = str(&f, "type");
            if (l.airway == "DCT") l.airway.clear();
            const double a = num(&f, "altitude_feet");
            if (a > 0) { char b[16]; std::snprintf(b, sizeof b, a >= 18000 ? "FL%03.0f" : "%.0f", a >= 18000 ? a / 100 : a); l.alt = b; }
            l.legNm = str(&f, "distance");
            l.totalTime = clockOfSec(num(&f, "time_total"));
            l.lat = num(&f, "pos_lat"); l.lon = num(&f, "pos_long");
            {   // the leg's track, heading and wind (SimBrief's "detailed navlog"): a field missing or empty stays -1
                auto given = [&](const char* k) { const wx::Json* v = f.get(k); return v && (v->type == wx::Json::Num || (v->type == wx::Json::Str && !v->str.empty())); };
                auto deg = [&](const char* k) { if (!given(k)) return -1; const int d = (int)std::lround(num(&f, k)); return d < 0 || d > 360 ? -1 : (d == 0 ? 360 : d); };
                auto kt = [&](const char* k) { if (!given(k)) return -1; const int v = (int)std::lround(num(&f, k)); return v < 0 || v > 999 ? -1 : v; };
                l.trkMag = deg("track_mag"); l.hdgMag = deg("heading_mag");
                l.windDir = deg("wind_dir"); l.windKt = kt("wind_spd"); l.tasKt = kt("true_airspeed"); l.gsKt = kt("groundspeed");
                // no heading given: from the track, the wind and the airspeed (the wind triangle; magnetic from the track's own variation)
                const int trkTrue = deg("track_true");
                if (l.hdgMag < 0 && l.trkMag > 0 && trkTrue > 0 && l.windDir > 0 && l.windKt >= 0 && l.tasKt > 50) {
                    const double r = 3.14159265358979 / 180.0;
                    const double s = l.windKt * std::sin((l.windDir - trkTrue) * r) / l.tasKt;
                    if (std::fabs(s) < 0.9) {
                        const double hdgTrue = trkTrue + std::asin(s) / r;
                        int hm = (int)std::lround(hdgTrue + (l.trkMag - trkTrue));
                        while (hm <= 0) hm += 360;
                        while (hm > 360) hm -= 360;
                        l.hdgMag = hm;
                    }
                }
            }
            // the SID's and the STAR's legs carry their names as the airway: the first one near the start is the SID, any other the
            // STAR (2026-11-27: with a SID, the STAR was never read, so it was missing on the map and in the crossing restrictions)
            if (str(&f, "is_sid_star") == "1" && !l.airway.empty()) {
                if (p.sid.empty() && p.star.empty() && p.legs.size() < 8) p.sid = l.airway;
                else if (l.airway != p.sid) p.star = l.airway;
                l.proc = l.airway == p.sid ? 1 : 2;
            }
            if (l.ident == "TOC" || l.ident == "TOD") return;
            p.legs.push_back(l);
        };
        if (fix && fix->type == wx::Json::Arr) for (const wx::Json& f : fix->arr) addLeg(f);
        else if (fix && fix->type == wx::Json::Obj) addLeg(*fix);
        // the two airports at the ends: SimBrief's navlog starts at the first fix after take-off (the departure airport is not in it) and
        // ends at the destination. The departure first, from its own position, so the route starts there (2026-12-04: a short direct
        // flight's navlog is only TOC, TOD and the destination; without TOC and TOD one point was left, and the map drew no route); the
        // destination last, if it is missing
        {
            const double oLat = num(org, "pos_lat"), oLon = num(org, "pos_long"), dLat = num(dst, "pos_lat"), dLon = num(dst, "pos_long");
            if (!p.origin.empty() && (oLat != 0 || oLon != 0) && (p.legs.size() < 2 || p.legs.front().ident != p.origin)) {
                FlightPlan::Leg l; l.ident = p.origin; l.type = "apt"; l.lat = oLat; l.lon = oLon;
                p.legs.insert(p.legs.begin(), l);
            }
            if (!p.dest.empty() && (dLat != 0 || dLon != 0) && (p.legs.size() < 2 || p.legs.back().ident != p.dest)) {
                FlightPlan::Leg l; l.ident = p.dest; l.type = "apt"; l.lat = dLat; l.lon = dLon;
                if (!p.legs.empty() && p.legs.back().ident == p.dest) p.legs.back() = l; else p.legs.push_back(l);   // (the lone one: given its place)
            }
        }
        if (p.origin.empty() || p.dest.empty()) {
            const wx::Json* fe = j.get("fetch");
            p.status = "SimBrief: " + (fe ? str(fe, "status") : std::string("no plan"));
        } else {
            p.loaded = true;
            p.ofpOriginRunway = p.originRunway; p.ofpSid = p.sid; p.ofpDestRunway = p.destRunway; p.ofpStar = p.star;   // (to go back to)
            const std::time_t now = std::time(nullptr);
            std::tm tm{};
#if defined(_WIN32)
            gmtime_s(&tm, &now);
#else
            gmtime_r(&now, &tm);
#endif
            char b[16];
            std::snprintf(b, sizeof b, "%02d:%02dZ", tm.tm_hour, tm.tm_min);
            p.importedAt = b;
            p.status = "Imported " + p.origin + " to " + p.dest + " at " + b;
        }
    }
    return p;
}

void planToRoute(const FlightPlan& p, MapState& m) {
    m.route.clear();
    if (!p.loaded) { m.routeStatus = "Import a plan on the Flight Plan page"; return; }
    for (const auto& l : p.legs) if (l.lat != 0 || l.lon != 0) m.route.push_back({l.lat, l.lon, l.ident});
    m.routeStatus = p.origin + " to " + p.dest + " (SimBrief)";
}

void planFetched(SimState& s, const FlightPlan& p, bool quiet) {
    if (quiet) {
        if (!p.loaded || p.ofpId.empty() || p.ofpId == s.plan.ofpId || p.ofpId == s.planDismissed || p.ofpId == s.planPreview.ofpId) return;
        s.planPreview = p; s.planPreviewOpen = true;
        ++s.newPlanSeq;
        s.newPlanText = p.origin + " to " + p.dest + (p.callsign.empty() ? std::string() : " (" + p.callsign + ")") + ". Tap to review it.";
        return;
    }
    s.plan.busy = false;
    if (p.loaded) { s.planPreview = p; s.planPreviewOpen = true; s.plan.status = s.plan.loaded ? s.plan.status : std::string(); }
    else s.plan.status = p.status;   // a failed fetch keeps the plan there was
}
void planDecide(SimState& s, const Actions& a) {
    if (a.planAccept && s.planPreview.loaded) {
        s.plan = s.planPreview;
        s.plan.busy = false;
        s.plan.status = "Imported " + s.planPreview.importedAt;
        s.planPreview = FlightPlan(); s.planPreviewOpen = false;
        planToRoute(s.plan, s.map);
    } else if (a.planDismiss && s.planPreview.loaded) {   // closed, not forgotten: Review on the page opens it again
        s.planDismissed = s.planPreview.ofpId;
        s.planPreviewOpen = false;
    } else if (a.planReview && s.planPreview.loaded) s.planPreviewOpen = true;
}


// ---- crossing restrictions, from X-Plane's CIFP (one file per airport: "SID:" and "STAR:" records, comma-separated, ARINC 424's
// fields: 2 the procedure, 3 its transition, 4 the fix, 22 the altitude restriction (blank: at, + at or above, - at or below, B
// between the two), 23 and 24 the altitudes ("12000", "FL230"), 27 the speed limit in knots)
static std::string crossText(const std::string& desc, const std::string& a1, const std::string& a2, const std::string& spd) {
    std::string t;
    if (!a1.empty()) {
        if (desc == "+") t = "at or above " + a1;
        else if (desc == "-") t = "at or below " + a1;
        else if (desc == "B" && !a2.empty()) t = "between " + a2 + " and " + a1;   // (the upper one first in the record)
        else t = "at " + a1;
    }
    if (!spd.empty()) t += (t.empty() ? "" : ", ") + spd + " kt";
    return t;
}
int addCrossings(FlightPlan& p, const std::function<std::string(const std::string&)>& cifpText) {
    auto trim = [](std::string s) { while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.pop_back(); size_t i = 0; while (i < s.size() && s[i] == ' ') ++i; return s.substr(i); };
    // each fix of a procedure that has a restriction: the one on the plan's own transition first (the runway's, or one the route
    // goes through), else the first one found
    auto collect = [&](const std::string& icao, const char* kind, const std::string& proc, const std::string& runway) {
        std::map<std::string, std::string> best, any;
        if (icao.empty() || proc.empty()) return best;
        const std::string text = cifpText(icao);
        std::set<std::string> onRoute;
        for (const FlightPlan::Leg& l : p.legs) onRoute.insert(l.ident);
        const std::string head = std::string(kind) + ":";
        size_t pos = 0;
        while (pos < text.size()) {
            size_t e = text.find('\n', pos);
            if (e == std::string::npos) e = text.size();
            const std::string line = text.substr(pos, e - pos);
            pos = e + 1;
            if (line.compare(0, head.size(), head) != 0) continue;
            std::vector<std::string> f;
            size_t a = head.size();
            while (a <= line.size()) { size_t c = line.find(',', a); if (c == std::string::npos) c = line.size(); f.push_back(trim(line.substr(a, c - a))); a = c + 1; }
            if (f.size() < 28 || f[2] != proc || f[4].empty()) continue;
            const std::string t = crossText(f[22], f[23], f[24], f[27]);
            if (t.empty()) continue;
            const bool ours = f[3] == "RW" + runway || (f[3].size() > 2 && f[3].compare(0, 2, "RW") == 0 && runway.empty()) || onRoute.count(f[3]) || f[3] == f[4];
            if (ours && !best.count(f[4])) best[f[4]] = t;
            if (!any.count(f[4])) any[f[4]] = t;
        }
        for (const auto& kv : any) if (!best.count(kv.first)) best[kv.first] = kv.second;
        return best;
    };
    const std::map<std::string, std::string> sid = collect(p.origin, "SID", p.sid, p.originRunway);
    const std::map<std::string, std::string> star = collect(p.dest, "STAR", p.star, p.destRunway);
    int n = 0;
    const size_t half = p.legs.size() / 2;
    for (size_t i = 0; i < p.legs.size(); ++i) {   // the SID's first on the first half of the route, the STAR's first on the second
        FlightPlan::Leg& l = p.legs[i];
        const auto& first = i < half ? sid : star;
        const auto& second = i < half ? star : sid;
        std::string c;
        const auto f1 = first.find(l.ident);
        if (f1 != first.end()) c = f1->second;
        else { const auto f2 = second.find(l.ident); if (f2 != second.end()) c = f2->second; }
        if (c.empty()) continue;
        l.cross = c; ++n;
    }
    return n;
}


// ---- the plan's procedures as lines (SID, STAR, approach), from X-Plane's CIFP --------------------------------------------------------
namespace {
struct ProcRec { std::string proc, trans, fix, rtype, leg; int courseTenths = -1, altFt = 0; };   // leg: its path terminator (VA, CF, TF...)
std::string trimS(std::string s) { while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) s.pop_back(); size_t i = 0; while (i < s.size() && s[i] == ' ') ++i; return s.substr(i); }
std::vector<std::string> procLines(const std::string& text, const char* head) {
    std::vector<std::string> out; const size_t hl = std::strlen(head);
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos); if (e == std::string::npos) e = text.size();
        if (text.compare(pos, hl, head) == 0) out.push_back(text.substr(pos + hl, e - pos - hl));
        pos = e + 1;
    }
    return out;
}
std::vector<ProcRec> procRecs(const std::string& text, const char* head) {
    std::vector<ProcRec> out;
    for (const std::string& line : procLines(text, head)) {
        std::vector<std::string> f; size_t a = 0;
        while (a <= line.size() && f.size() < 24) { size_t c = line.find(',', a); if (c == std::string::npos) c = line.size(); f.push_back(trimS(line.substr(a, c - a))); a = c + 1; }
        if (f.size() < 5) continue;
        ProcRec r{f[2], f[3], f[4], f[1], f.size() > 11 ? f[11] : std::string()};
        if (f.size() > 20 && !f[20].empty() && std::isdigit((unsigned char)f[20][0])) r.courseTenths = std::atoi(f[20].c_str());
        if (f.size() > 23 && !f[23].empty() && std::isdigit((unsigned char)f[23][0])) r.altFt = std::atoi(f[23].c_str());
        out.push_back(r);
    }
    return out;
}
// "N41422140" / "W086181618": degrees, minutes, seconds and hundredths
bool dmsTok(const std::string& t, double& v) {
    if (t.empty()) return false;
    const char h = t[0]; const bool lat = h == 'N' || h == 'S';
    if (!lat && h != 'E' && h != 'W') return false;
    const size_t dd = lat ? 2 : 3;
    if (t.size() < 1 + dd + 6) return false;
    for (size_t i = 1; i < 1 + dd + 6; ++i) if (t[i] < '0' || t[i] > '9') return false;
    const double d = std::atof(t.substr(1, dd).c_str()), m = std::atof(t.substr(1 + dd, 2).c_str()), sec = std::atof(t.substr(3 + dd, 4).c_str()) / 100.0;
    v = d + m / 60.0 + sec / 3600.0; if (h == 'S' || h == 'W') v = -v;
    return true;
}
std::map<std::string, std::pair<double, double>> runwayEnds(const std::string& text) {   // "RW27" -> its threshold
    std::map<std::string, std::pair<double, double>> out;
    for (const std::string& line : procLines(text, "RWY:")) {
        const size_t c = line.find(',');
        const std::string id = trimS(line.substr(0, c));
        double la = 0, lo = 0, v; bool gl = false, go = false;
        std::string tok;
        for (size_t i = 0; i <= line.size(); ++i) {
            const char ch = i < line.size() ? line[i] : ';';
            if (ch == ';' || ch == ',' || ch == ' ') {
                if (!gl && dmsTok(tok, v) && (tok[0] == 'N' || tok[0] == 'S')) { la = v; gl = true; }
                else if (!go && dmsTok(tok, v) && (tok[0] == 'E' || tok[0] == 'W')) { lo = v; go = true; }
                tok.clear();
            } else tok += ch;
        }
        if (gl && go && !id.empty()) out[id] = {la, lo};
    }
    return out;
}
// a transition for the runway: "RW27", "RW09B" (both of 09L and 09R), "ALL"
bool forRunway(const std::string& trans, const std::string& rwy) {
    if (trans.size() < 3 || trans.compare(0, 2, "RW") != 0) return trans == "ALL";
    if (rwy.empty() || trans == "RW" + rwy) return true;
    std::string digits = rwy; while (!digits.empty() && !(digits.back() >= '0' && digits.back() <= '9')) digits.pop_back();
    return trans == "RW" + digits + "B" || (trans == "RW" + digits && digits != rwy);
}
}   // namespace

// the runway's other end: "10R" -> "28L", "36" -> "18", "09C" -> "27C"
std::string oppositeRunway(const std::string& id) {
    if (id.empty() || !std::isdigit((unsigned char)id[0])) return std::string();
    int n = std::atoi(id.c_str());
    n = (n + 18) % 36; if (n == 0) n = 36;
    char b[8]; std::snprintf(b, sizeof b, "%02d", n);
    std::string o = b;
    const char s = id.back();
    if (s == 'L') o += 'R'; else if (s == 'R') o += 'L'; else if (s == 'C') o += 'C';
    return o;
}
std::vector<MapState::Procedure> buildProcedures(const FlightPlan& p, const std::function<std::string(const std::string&)>& cifpText,
    const std::function<bool(const std::string&, double, double, double&, double&)>& resolveFix) {
    std::vector<MapState::Procedure> out;
    if (!p.loaded) return out;
    std::set<std::string> onRoute; for (const FlightPlan::Leg& l : p.legs) onRoute.insert(l.ident);
    auto anchor = [&](const std::string& icao, double& la, double& lo) {
        for (const FlightPlan::Leg& l : p.legs) if (l.ident == icao && (l.lat != 0 || l.lon != 0)) { la = l.lat; lo = l.lon; return true; }
        return resolveFix(icao, 0, 0, la, lo);
    };
    // fixes in order, each found near the one before; a runway's own fix at its threshold; repeats and far-off finds left out
    auto line = [&](const std::vector<const ProcRec*>& recs, const std::map<std::string, std::pair<double, double>>& rw, double la, double lo, double aLa, double aLo) {
        std::vector<MapState::RoutePoint> pts;
        for (const ProcRec* r : recs) {
            if (r->fix.empty() || (!pts.empty() && pts.back().ident == r->fix)) continue;
            MapState::RoutePoint rp; rp.ident = r->fix;
            const auto it = rw.find(r->fix);
            if (it != rw.end()) { rp.lat = it->second.first; rp.lon = it->second.second; }
            else if (!resolveFix(r->fix, la, lo, rp.lat, rp.lon)) continue;
            const double dLat = (rp.lat - aLa) * 60, dLon = (rp.lon - aLo) * 60 * std::cos(aLa * 3.14159265 / 180);
            if (dLat * dLat + dLon * dLon > 250.0 * 250.0) continue;
            pts.push_back(rp); la = rp.lat; lo = rp.lon;
        }
        return pts;
    };
    // split a SID or STAR into its runway part, its common part and the route's transition
    // (the route's transition: the one chosen on the Flight Plan page, else one named on the route)
    auto parts = [&](const std::vector<ProcRec>& recs, const std::string& proc, const std::string& rwyId, const std::string& chosen,
                     std::vector<const ProcRec*>& rwy, std::vector<const ProcRec*>& common, std::vector<const ProcRec*>& enr) {
        std::string rwTrans, enTrans;
        for (const ProcRec& r : recs) {
            if (r.proc != proc) continue;
            if (r.trans.compare(0, 2, "RW") == 0) { if (forRunway(r.trans, rwyId) && (rwTrans.empty() || rwTrans == r.trans)) { rwTrans = r.trans; rwy.push_back(&r); } }
            else if (r.trans.empty() || r.trans == "ALL") common.push_back(&r);
            else if ((chosen.empty() ? onRoute.count(r.trans) > 0 : r.trans == chosen) && (enTrans.empty() || enTrans == r.trans)) { enTrans = r.trans; enr.push_back(&r); }
        }
    };
    // the departure
    if (!p.sid.empty() && !p.origin.empty()) {
        const std::string text = cifpText(p.origin);
        const auto rw = runwayEnds(text);
        const std::vector<ProcRec> recs = procRecs(text, "SID:");
        std::vector<const ProcRec*> rwy, common, enr;
        parts(recs, p.sid, p.originRunway, p.sidTrans, rwy, common, enr);
        double la = 0, lo = 0;
        if (!(rwy.empty() && common.empty() && enr.empty()) && anchor(p.origin, la, lo)) {
            std::vector<const ProcRec*> all = rwy; all.insert(all.end(), common.begin(), common.end()); all.insert(all.end(), enr.begin(), enr.end());
            MapState::Procedure pr; pr.kind = 0; pr.name = p.sid + (p.originRunway.empty() ? "" : " RW" + p.originRunway);
            double sLa = la, sLo = lo;
            const auto th = rw.find("RW" + p.originRunway);
            if (th != rw.end()) { MapState::RoutePoint rp; rp.ident = th->first; rp.lat = th->second.first; rp.lon = th->second.second; pr.pts.push_back(rp); sLa = rp.lat; sLo = rp.lon; }
            // the take-off: along the runway to its far end, then on the first leg's heading or course (a leg to an altitude, an
            // intercept or vectors, which has no fix) a little way, before the turn for the first fix, not straight across the field
            const auto opp = th == rw.end() ? rw.end() : rw.find("RW" + oppositeRunway(p.originRunway));
            if (opp != rw.end()) {
                const double la0 = th->second.first, lo0 = th->second.second, la1 = opp->second.first, lo1 = opp->second.second;
                const double cosL = std::cos(la0 * 3.14159265 / 180);
                const double rwyTrue = std::atan2((lo1 - lo0) * cosL, la1 - la0) * 180.0 / 3.14159265;
                MapState::RoutePoint end; end.ident = std::string(); end.lat = la1; end.lon = lo1;
                pr.pts.push_back(end); sLa = la1; sLo = lo1;
                const ProcRec* first = all.empty() ? nullptr : all.front();
                static const char* const kNoFix[] = {"VA", "VI", "VM", "VD", "VR", "CA", "CI", "CD", "CR"};
                bool headingLeg = false;
                if (first && first->fix.empty()) for (const char* k : kNoFix) if (first->leg == k) headingLeg = true;
                if (headingLeg) {
                    // its course (magnetic) against the runway's own: the runway's heading when they agree (within 15 degrees)
                    const int rwyNum = std::atoi(p.originRunway.c_str());
                    double off = first->courseTenths >= 0 ? std::remainder(first->courseTenths / 10.0 - rwyNum * 10.0, 360.0) : 0.0;
                    if (std::fabs(off) <= 15.0 || std::fabs(off) > 90.0) off = 0.0;
                    const double brg = (rwyTrue + off) * 3.14159265 / 180;
                    double nm = first->leg == "VM" ? 3.0 : first->altFt > 0 ? first->altFt / 300.0 : 1.5;   // (a 300 ft per mile climb)
                    nm = std::max(0.8, std::min(nm, 4.0));
                    // not past the first fix: at most half the way to it
                    for (const ProcRec* r : all) {
                        if (r->fix.empty()) continue;
                        double fla = 0, flo = 0;
                        const auto it = rw.find(r->fix);
                        if (it != rw.end() || resolveFix(r->fix, la1, lo1, fla, flo)) {
                            if (it != rw.end()) { fla = it->second.first; flo = it->second.second; }
                            const double dy = (fla - la1) * 60, dx = (flo - lo1) * 60 * cosL;
                            nm = std::min(nm, 0.5 * std::sqrt(dx * dx + dy * dy));
                        }
                        break;
                    }
                    MapState::RoutePoint ex; ex.ident = std::string();
                    ex.lat = la1 + nm * std::cos(brg) / 60.0; ex.lon = lo1 + nm * std::sin(brg) / (60.0 * cosL);
                    pr.pts.push_back(ex); sLa = ex.lat; sLo = ex.lon;
                }
            }
            for (const MapState::RoutePoint& q : line(all, rw, sLa, sLo, la, lo)) if (pr.pts.empty() || pr.pts.back().ident != q.ident) pr.pts.push_back(q);
            if (pr.pts.size() >= 2) out.push_back(pr);
        }
    }
    // the arrival, then the approach
    if (!p.dest.empty()) {
        const std::string text = cifpText(p.dest);
        const auto rw = runwayEnds(text);
        double la = 0, lo = 0;
        const bool haveApt = anchor(p.dest, la, lo);
        double lLa = la, lLo = lo;
        if (!p.star.empty() && haveApt) {
            const std::vector<ProcRec> recs = procRecs(text, "STAR:");
            std::vector<const ProcRec*> rwy, common, enr;
            parts(recs, p.star, p.destRunway, p.starTrans, rwy, common, enr);
            std::vector<const ProcRec*> all = enr; all.insert(all.end(), common.begin(), common.end()); all.insert(all.end(), rwy.begin(), rwy.end());
            double sLa = la, sLo = lo;
            if (!all.empty()) for (const FlightPlan::Leg& l : p.legs) if (l.ident == all.front()->fix && (l.lat != 0 || l.lon != 0)) { sLa = l.lat; sLo = l.lon; }
            MapState::Procedure pr; pr.kind = 1; pr.name = p.star; pr.pts = line(all, rw, sLa, sLo, la, lo);
            if (pr.pts.size() >= 2) { lLa = pr.pts.back().lat; lLo = pr.pts.back().lon; out.push_back(pr); }
        }
        if (!p.destRunway.empty() && haveApt) {
            const std::vector<ProcRec> recs = procRecs(text, "APPCH:");
            const std::string& rwyId = p.destRunway;
            const bool lettered = !(rwyId.back() >= '0' && rwyId.back() <= '9');
            auto fits = [&](const std::string& proc) {   // "I28C", "R28CY", "R28C-Z" for 28C; "I27" but not "I27L" for 27
                if (proc.size() < 1 + rwyId.size() || proc.compare(1, rwyId.size(), rwyId) != 0) return false;
                if (proc.size() == 1 + rwyId.size()) return true;
                const char n = proc[1 + rwyId.size()];
                if (n >= '0' && n <= '9') return false;
                return lettered || !(n == 'L' || n == 'R' || n == 'C');
            };
            std::string pick;
            if (!p.approach.empty()) for (const ProcRec& r : recs) if (r.proc == p.approach && fits(r.proc)) { pick = r.proc; break; }   // (the one chosen)
            for (const char pref : {'I', 'R', 'L', '\0'}) {
                if (!pick.empty()) break;
                for (const ProcRec& r : recs) if (fits(r.proc) && (pref == 0 || r.proc[0] == pref)) { pick = r.proc; break; }
                if (!pick.empty()) break;
            }
            if (!pick.empty()) {
                std::vector<const ProcRec*> fin;
                for (const ProcRec& r : recs) {
                    if (r.proc != pick || r.rtype == "A") continue;   // (its transitions left out: the final part only)
                    fin.push_back(&r);
                    if (r.fix.compare(0, 2, "RW") == 0) break;      // to the runway (the missed approach after it, left out)
                }
                MapState::Procedure pr; pr.kind = 2;
                pr.name = approachName(pick);
                pr.pts = line(fin, rw, lLa, lLo, la, lo);
                if (pr.pts.size() >= 2) out.push_back(pr);
            }
        }
    }
    return out;
}

// ---- the procedures as flown: the Flight Plan page's choices, from the CIFP --------------------------------------------------------
AirportProcs readAirportProcs(const std::string& icao, const std::string& cifp) {
    AirportProcs a;
    a.icao = icao;
    for (const auto& kv : runwayEnds(cifp)) a.runways.push_back(kv.first.substr(2));
    auto add = [&](std::vector<AirportProcs::Proc>& list, const char* head) {
        std::map<std::string, size_t> at;
        for (const ProcRec& r : procRecs(cifp, head)) {
            if (r.proc.empty()) continue;
            auto it = at.find(r.proc);
            if (it == at.end()) { it = at.emplace(r.proc, list.size()).first; list.push_back({r.proc, {}, {}}); }
            AirportProcs::Proc& pr = list[it->second];
            if (r.trans.size() > 2 && r.trans.compare(0, 2, "RW") == 0) {   // its runways ("RW09B": both of 09L and 09R)
                std::string rw = r.trans.substr(2);
                std::vector<std::string> add;
                if (!rw.empty() && rw.back() == 'B') { rw.pop_back(); for (const std::string& x : a.runways) if (x.compare(0, rw.size(), rw) == 0 && x.size() == rw.size() + 1) add.push_back(x); }
                else add.push_back(rw);
                for (const std::string& x : add) if (std::find(pr.runways.begin(), pr.runways.end(), x) == pr.runways.end()) pr.runways.push_back(x);
            } else if (!r.trans.empty() && r.trans != "ALL" && std::find(pr.transitions.begin(), pr.transitions.end(), r.trans) == pr.transitions.end())
                pr.transitions.push_back(r.trans);
        }
        for (auto& pr : list) { std::sort(pr.runways.begin(), pr.runways.end()); std::sort(pr.transitions.begin(), pr.transitions.end()); }
        std::sort(list.begin(), list.end(), [](const AirportProcs::Proc& x, const AirportProcs::Proc& y) { return x.id < y.id; });
    };
    add(a.sids, "SID:");
    add(a.stars, "STAR:");
    {   // approaches: each for one runway (from its name: a letter, the runway, then a letter or dash for one of several)
        std::map<std::string, AirportProcs::Proc> seen;
        for (const ProcRec& r : procRecs(cifp, "APPCH:")) {
            if (r.proc.size() < 3 || seen.count(r.proc)) continue;
            AirportProcs::Proc pr; pr.id = r.proc;
            std::string rw; size_t i = 1;
            while (i < r.proc.size() && r.proc[i] >= '0' && r.proc[i] <= '9') rw += r.proc[i++];
            if (i < r.proc.size() && (r.proc[i] == 'L' || r.proc[i] == 'R' || r.proc[i] == 'C') && rw.size() == 2) {
                const std::string withSide = rw + r.proc[i];
                if (std::find(a.runways.begin(), a.runways.end(), withSide) != a.runways.end()) rw = withSide;
            }
            if (!rw.empty()) pr.runways.push_back(rw);
            seen[r.proc] = pr;
        }
        for (auto& kv : seen) a.approaches.push_back(kv.second);
    }
    return a;
}
void applyProcEdit(FlightPlan& p, int what, const std::string& value, const AirportProcs& dep, const AirportProcs& arr) {
    auto find = [](const std::vector<AirportProcs::Proc>& l, const std::string& id) -> const AirportProcs::Proc* { for (const auto& x : l) if (x.id == id) return &x; return nullptr; };
    switch (what) {
    case Actions::PE_DEP_RWY: {
        p.originRunway = value;
        const AirportProcs::Proc* s = find(dep.sids, p.sid);
        if (s && !dep.serves(*s, value)) { p.sid.clear(); p.sidTrans.clear(); }   // (that SID is not for this runway: choose again)
        break;
    }
    case Actions::PE_SID: p.sid = value; p.sidTrans.clear(); break;
    case Actions::PE_SID_TRANS: p.sidTrans = value; break;
    case Actions::PE_ARR_RWY: {
        p.destRunway = value;
        const AirportProcs::Proc* s = find(arr.stars, p.star);
        if (s && !arr.serves(*s, value)) { p.star.clear(); p.starTrans.clear(); }
        p.approach.clear();   // (the best approach for the new runway, until one is chosen)
        break;
    }
    case Actions::PE_STAR: p.star = value; p.starTrans.clear(); break;
    case Actions::PE_STAR_TRANS: p.starTrans = value; break;
    case Actions::PE_APPROACH: p.approach = value; break;
    case Actions::PE_RESET:
        p.originRunway = p.ofpOriginRunway; p.sid = p.ofpSid; p.destRunway = p.ofpDestRunway; p.star = p.ofpStar;
        p.sidTrans.clear(); p.starTrans.clear(); p.approach.clear();
        break;
    default: break;
    }
}
void divertFrom(FlightPlan& p, bool havePos, double lat, double lon) {
    if (!havePos || p.legs.empty()) return;
    FlightPlan::Leg here;
    here.ident = "PPOS"; here.lat = lat; here.lon = lon; here.type = "ppos";
    size_t from = p.legs.size() - 1;   // (the airport)
    for (size_t i = 1; i < p.legs.size(); ++i) if (p.legs[i].proc == 2) { from = i; break; }   // (the STAR's first leg)
    std::vector<FlightPlan::Leg> nl;
    nl.push_back(here);
    nl.insert(nl.end(), p.legs.begin() + (long)from, p.legs.end());
    auto nm = [](double a1, double o1, double a2, double o2) { const double dy = (a2 - a1) * 60.0, dx = (o2 - o1) * 60.0 * std::cos(a1 * 3.14159265 / 180.0); return std::sqrt(dx * dx + dy * dy); };
    if (nl.size() >= 2 && (nl[1].lat != 0 || nl[1].lon != 0)) nl[1].legNm = std::to_string((int)std::lround(nm(lat, lon, nl[1].lat, nl[1].lon)));   // (direct to it)
    p.legs.swap(nl);
    p.sid.clear(); p.ofpSid.clear(); p.sidTrans.clear();   // (flown already)
}
bool divertToAlternate(FlightPlan& p, bool havePos, double lat, double lon) {
    if (!p.loaded || p.alternate.empty()) return false;
    FlightPlan::Leg o = p.legs.empty() ? FlightPlan::Leg() : p.legs.front();
    FlightPlan::Leg a;
    a.ident = p.alternate; a.lat = p.alternateLat; a.lon = p.alternateLon; a.type = "apt";
    p.dest = p.alternate; p.destName = p.alternateName;
    p.destRunway = p.ofpDestRunway = p.alternateRunway;
    p.star.clear(); p.ofpStar.clear(); p.starTrans.clear(); p.approach.clear();
    p.alternate.clear(); p.alternateName.clear(); p.alternateRunway.clear(); p.alternateLat = p.alternateLon = 0;
    p.legs.clear();
    p.legs.push_back(o);
    p.legs.push_back(a);
    p.route = "DCT";
    p.ete.clear(); p.distanceNm.clear();
    if (havePos) divertFrom(p, true, lat, lon);
    else if (o.lat != 0 || a.lat != 0) {
        const double dy = (a.lat - o.lat) * 60.0, dx = (a.lon - o.lon) * 60.0 * std::cos(o.lat * 3.14159265 / 180.0);
        p.legs[1].legNm = std::to_string((int)std::lround(std::sqrt(dx * dx + dy * dy)));
    }
    if (p.legs.size() >= 2 && (p.legs[1].lat != 0 || p.legs[1].lon != 0)) p.distanceNm = p.legs[1].legNm;
    return true;
}
void routeWithProcedures(const FlightPlan& p, const std::vector<MapState::Procedure>& procs, MapState& m) {
    planToRoute(p, m);
    if (!p.loaded || p.legs.size() < 2) return;
    const MapState::Procedure* sid = nullptr; const MapState::Procedure* star = nullptr; const MapState::Procedure* app = nullptr;
    for (const auto& pr : procs) { if (pr.kind == 0 && !sid) sid = &pr; else if (pr.kind == 1 && !star) star = &pr; else if (pr.kind == 2 && !app) app = &pr; }
    if (!p.proceduresChanged()) {   // SimBrief's route, with its SID's take-off (the runway, and its heading out) in place of the line from the airport
        if (sid && m.route.size() >= 2) {
            std::vector<MapState::RoutePoint> head;
            for (const auto& q : sid->pts) { if (!q.ident.empty() && q.ident.compare(0, 2, "RW") != 0) break; head.push_back(q); }
            if (!head.empty()) m.route.insert(m.route.begin() + 1, head.begin(), head.end());
        }
        return;
    }
    // the route between: SimBrief's legs that are neither its SID's nor its STAR's (nor the two airports)
    std::vector<const FlightPlan::Leg*> mid;
    for (size_t i = 1; i + 1 < p.legs.size(); ++i) if (p.legs[i].proc == 0 && (p.legs[i].lat != 0 || p.legs[i].lon != 0)) mid.push_back(&p.legs[i]);
    size_t from = 0, to = mid.size();
    if (sid && !sid->pts.empty()) for (size_t i = 0; i < mid.size(); ++i) if (mid[i]->ident == sid->pts.back().ident) from = i + 1;   // (on from where the SID ends)
    if (star && !star->pts.empty()) for (size_t i = from; i < mid.size(); ++i) if (mid[i]->ident == star->pts.front().ident) { to = i; break; }   // (to where the STAR starts)
    std::vector<MapState::RoutePoint> r;
    auto add = [&](double la, double lo, const std::string& id) { if (r.empty() || id.empty() || r.back().ident != id) r.push_back({la, lo, id}); };   // (unnamed points: each kept)
    const FlightPlan::Leg& o = p.legs.front();
    if (o.lat != 0 || o.lon != 0) add(o.lat, o.lon, o.ident);
    if (sid) for (const auto& q : sid->pts) add(q.lat, q.lon, q.ident);
    for (size_t i = from; i < to; ++i) add(mid[i]->lat, mid[i]->lon, mid[i]->ident);
    if (star) for (const auto& q : star->pts) add(q.lat, q.lon, q.ident);
    if (app) for (const auto& q : app->pts) add(q.lat, q.lon, q.ident);
    const FlightPlan::Leg& d = p.legs.back();
    if (d.lat != 0 || d.lon != 0) add(d.lat, d.lon, d.ident);
    m.route = r;
    std::string what;
    if (p.originRunway != p.ofpOriginRunway || p.sid != p.ofpSid || !p.sidTrans.empty()) what += (p.sid.empty() ? std::string("no SID") : p.sid) + (p.originRunway.empty() ? "" : " RW" + p.originRunway);
    if (p.destRunway != p.ofpDestRunway || p.star != p.ofpStar || !p.starTrans.empty() || !p.approach.empty())
        what += (what.empty() ? "" : ", ") + (p.star.empty() ? std::string("no STAR") : p.star) + (p.destRunway.empty() ? "" : " RW" + p.destRunway);
    m.routeStatus = p.origin + " to " + p.dest + " (changed: " + what + ")";
}

std::map<std::string, std::pair<double, double>> cifpRunwayEnds(const std::string& text) { return runwayEnds(text); }

} // namespace xpt
