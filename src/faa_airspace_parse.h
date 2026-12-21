// The FAA's airspace, read: the ArcGIS feature services' GeoJSON (Class_Airspace, Special_Use_Airspace) and the TFR list's
// (tfr.faa.gov's WFS), into FaaAreas; and what each kind's card says of its rules. No X-Plane calls, no downloads here.
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "tabletui.h"

namespace xpt {
namespace faasp {

// layer: 0 Class_Airspace (B, C, D, E to the surface), 1 Special_Use_Airspace, 2 TFRs. Areas appended; false: not GeoJSON
bool parse(const std::string& geojson, int layer, std::vector<FaaArea>& out, bool* more = nullptr);
// an altitude as a chart says it: its value, unit and code (SFC, MSL, AGL, STD a flight level, UNLTD); ft: for the labels (-1 the
// surface, -2 unlimited)
std::string altitudeText(double val, const std::string& uom, const std::string& code, int* ft = nullptr);
// what a kind is called ("Class B", "Restricted Area"...)
const char* kindName(int kind);
// the rules a pilot needs inside it (14 CFR 91 and the AIM, as of 2026): label and text
std::vector<std::pair<std::string, std::string>> rules(int kind);
// the label a chart puts on a Class B or C shelf: ceiling over floor in hundreds of feet ("100/30", "SFC" for the surface)
std::string shelfLabel(const FaaArea& a);

} // namespace faasp
} // namespace xpt
