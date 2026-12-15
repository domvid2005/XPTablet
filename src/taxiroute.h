// The taxi guide: ATC's taxi clearance read from what was typed (typos, capitals, punctuation and all), a route along the airport's
// taxi network from the aircraft to a runway, a stand or a point, and where the aircraft is along it. Plain code, no ImGui, no
// X-Plane: the Map page draws it (src/tabletui.cpp) and the tests run it (tests/ui_shot.cpp).
//
// Sceneries are often out of date: a taxiway renamed, a new one missing, a terminal built where the layout has grass, or no taxi
// network at all. The route never gives up on that: it stands in the nearest way for what is not there, says what it guessed, and
// marks those parts (quality 1 or 2) so the Map can draw them apart from what the scenery does have.
#pragma once

#include "aptgeo.h"

#include <string>
#include <vector>

namespace xpt {

// ---- ATC's clearance, read
struct AtcItem {
    enum Kind { TAXIWAY, HOLD_SHORT, CROSS, RUNWAY, STAND, PROCEDURE } kind = TAXIWAY;   // PROCEDURE: a standard taxi route by name ("South Route")
    std::string id;        // as the scenery has it ("A2", "10L", a stand's name); for a missing taxiway, as read ("C")
    std::string typed;     // as typed ("aa1")
    bool fixed = false;    // a typo put right (more than capitals or punctuation)
    bool unsure = false;   // a guess, to check (shown amber, with a ?)
    bool missing = false;  // no such taxiway in this scenery
    bool runway = false;   // TAXIWAY: a runway used as a taxiway ("via runway 27", "backtrack runway 27"); id: one of its ends
    bool backtrack = false;   // (said as a backtrack, a back taxi)
};
struct AtcRead {
    std::vector<AtcItem> items;
    std::vector<std::pair<std::string, std::string>> fixes;   // what was read as something else: typed, read ("hld", "hold"); read "" = skipped
    std::string runway;    // the runway to taxi to ("10L"; empty: none said)
    std::string at;        // and where onto it: an intersection departure ("10L at A2": "A2"; empty: full length)
    std::string stand;     // or the stand
    bool backtrack = false;   // a backtrack on the runway taxied to, to its end ("runway 27 via A, backtrack")
    std::vector<std::string> vias() const;   // the taxiways in order (as read)
};
AtcRead readAtcRoute(const std::string& text, const AptGeo& g);

// ---- an airport's standard taxi routes (published: "taxi via South Route" in place of the taxiways). to: the runway end it goes
// to ("07L"), or "ramp" for the way in after landing; from: where it starts, as published.
struct TaxiProc { std::string name, from, to, note, stands; std::vector<std::string> vias; };   // to: a runway, "ramp" (after landing) or "any"
std::vector<TaxiProc> taxiProcedures(const std::string& icao);
bool standInList(const std::string& stand, const std::string& list);   // a stand among a route's ("S08-S12,W")
// two names alike, as typed: capitals, spaces and punctuation aside ("a-2" and "A2")
std::string taxiKey(const std::string& s);
// a runway's name, as compared: "8", "08" and "08 " alike ("08"); "10l" as "10L"
std::string runwayKey(const std::string& id);

// ---- the route
struct TaxiDest { int kind = 0; std::string id; double lat = 0, lon = 0; std::string at; };   // kind: 0 none, 1 a runway (id: the end to depart from; at: the taxiway onto it, an intersection departure), 2 a stand (id: its name), 3 a point, 4 a runway intersection (lat, lon: where the taxiway meets the runway; at: the taxiway; id: the runway, "10L/28R")
// where taxiways meet a runway (a node on it, with a taxiway off it): the ones a tap on the Map can pick
struct RunwayCross { double lat = 0, lon = 0; std::string taxiway, runway; };   // runway: "10L/28R"
std::vector<RunwayCross> runwayIntersections(const AptGeo& g);
// the taxiways onto a runway end, nearest its threshold first (its intersections), and how far down it each is (m)
std::vector<std::pair<std::string, double>> runwayEntries(const AptGeo& g, const std::string& end);
struct TaxiPt { double lat = 0, lon = 0; };
// one per stretch (from point i to i + 1). q: 0 the scenery's taxiway; 1 a stand-in, guessed (not the taxiway ATC said, or one not
// in the scenery); 2 no taxiway at all (a straight line across a gap); 3 a lead-in or lead-out (a stand, a start off the layout)
struct TaxiSeg { std::string name; int q = 0; bool runway = false; };
struct TaxiHold { double lat = 0, lon = 0, atM = 0; std::string runway; bool cross = false, dest = false, onto = false; };   // cross: cleared across it; dest: the runway taxied to; onto: cleared onto it, to taxi along it (ATC's "via runway 27", "backtrack 27": with cross)
struct TaxiChip { std::string name; bool amber = false; };
struct TaxiRoute {
    bool ok = false;
    std::vector<TaxiPt> pts;
    std::vector<TaxiSeg> segs;      // segs[i]: pts[i] to pts[i + 1]
    std::vector<double> cum;        // the distance along at each point (m)
    std::vector<TaxiHold> holds;    // in order along
    std::vector<TaxiChip> chips;    // the taxiways in order
    std::vector<std::string> notes; // what was guessed and why (the Map shows them amber)
    double lengthM = 0;
    std::string from, to;           // "Gate F4", "Runway 10L"
    bool noNetwork = false, offLayout = false, atStand = false;
    std::string backTaxi;           // the runway end it back taxis to, along the runway at the end ("28R"; empty: none)
};
// via: points to pass on the way, in order (runway intersections, points: kind 3 or 4), as legs one after another
TaxiRoute planTaxi(const AptGeo& g, double lat, double lon, float hdgTrue, const TaxiDest& dest, const AtcRead* atc, const std::vector<TaxiDest>* via = nullptr);

// ---- along it
struct TaxiProgress { double alongM = 0, offM = 0; int seg = 0; };
TaxiProgress taxiProgress(const TaxiRoute& r, double lat, double lon, double prevAlongM);   // prevAlongM < 0: anywhere on it
// the next thing to do from a point along it: a turn, or a new taxiway straight on
struct TaxiTurn { bool have = false; double atM = 0; int dir = 0; float angle = 0; std::string name; };   // dir -1 left, 0 straight on, 1 right
TaxiTurn nextTurn(const TaxiRoute& r, double alongM);
// the point at a distance along, and the track there (degrees true)
TaxiPt taxiPointAt(const TaxiRoute& r, double alongM, float* trackDeg = nullptr);

} // namespace xpt
