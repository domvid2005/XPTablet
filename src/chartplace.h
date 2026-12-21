// Charts without ChartFox's geo-references placed by what is written on them (XPTablet's own, approximate): an approach chart by its
// fixes' and navaids' names (and its runway fix, "RW24R") found in X-Plane's nav data; an airport diagram by its latitude and
// longitude labels along its edges ("41°25'N", "81°52'W") and its runways' numbers at their ends (the thresholds, from the CIFP).
// A fix's name stands beside its symbol: once roughly placed, each name is moved to the symbol nearest where its fix falls (and near the
// name), and the fit made again. The words' places and the points' give a chart-to-map fit of the same form as ChartFox's (a stretch, a turn and a shift): the
// largest set of them that agree (others, as a fix's name in an approach's profile or coordinates in a table, left out), checked
// (enough of them, spread over the chart, a sane scale, the airport on the chart). An approach's plan view is taken as north up (within
// 20 degrees) and its points must not lie in a line (as its profile's fixes do). An airport diagram is placed by its runways as drawn,
// matched to X-Plane's (their ends): from its labels' fit, or found from the runways alone (a diagram whose words are drawn as shapes).
// No X-Plane calls here.
#pragma once

#include <string>
#include <vector>

#include "chartfox.h"
#include "pdfrender.h"

namespace xpt {
namespace chartplace {

struct Point { std::string ident; double lat = 0, lon = 0; int kind = 0; };   // kind: 0 a fix, else the navaid's earth_nav.dat code
struct Input {
    int chartType = 0;              // ChartFox's: 3 ground (an airport diagram), 6 approach, 7 transition
    double aptLat = 0, aptLon = 0;  // its airport
    double aspect = 1;              // the page's width / height, as it shows
    std::vector<pdf::Word> words;   // its words, where they are on it
    std::vector<pdf::Mark> marks;   // its small drawn shapes (symbols): a fix's name snapped to its symbol (approaches)
    std::vector<Point> points;      // the fixes and navaids around the airport
    std::vector<Point> runways;     // the airport's thresholds ("RW06L")
    // a diagram's runways: as drawn (its long filled or thick shapes) and as X-Plane has them (their ends, from apt.dat)
    std::vector<pdf::Shape> shapes;
    struct Runway { double latA = 0, lonA = 0, latB = 0, lonB = 0; std::string id; };
    std::vector<Runway> rwyEnds;
};
struct Result {
    bool ok = false;
    chartfox::GeoRef geo;           // (autoPlaced; its angle in degrees, page 1, drawn as the page shows)
    int matches = 0;                // the names and labels that agreed
    double rms = 0;                 // their spread about the fit, in the chart's heights
    std::string how;                // what placed it, or why it could not be
};
bool placeable(int chartType);      // an airport diagram or an approach
Result place(const Input& in);
// a diagram's runways where a geo-reference (ChartFox's, say: its angle in degrees, the page as it shows) puts them: how many of X-Plane's
// lie along a runway drawn there (its line, within 3% of the chart's height, the same way, overlapping it); drawn: the long shapes found.
// -1: not a diagram, or nothing to go by (no runways, no long shapes)
int runwaysAt(const Input& in, const chartfox::GeoRef& g, int* drawn = nullptr);

// "41°25'N", "081°52.5'W", "N41°25'", "41° 25' 30\" N": a latitude or longitude label, in degrees (minus: south or west)
bool parseLatLonLabel(const std::string& text, bool& isLat, double& deg, bool& seconds);
// the ways a runway end's number is written on a chart: "RW06L" -> "6L", "06L", "RW06L", "RWY6L", "RWY06L"
std::vector<std::string> runwayLabels(const std::string& rwId);

}   // namespace chartplace
}   // namespace xpt
