// The FAA's airspace around the Map's view (the United States): Class B, C, D and E to the surface, and special use airspace, from
// the FAA's ArcGIS feature services by 2-degree squares (each kept 28 days in a cache folder), and the TFRs in force from tfr.faa.gov
// (asked again every 15 minutes). A thread of its own; the set swapped whole when something new comes. No X-Plane calls here.
#pragma once

#include <memory>
#include <string>

#include "tabletui.h"

namespace xpt {
namespace faasp {

void start(const std::string& cacheDir);   // (again: nothing more)
void stop();
// where the Map looks: its centre and how many degrees of latitude it shows (wider than 6: nothing more fetched); tfr: the TFRs too
void want(double lat, double lon, double spanDeg, bool classes, bool special, bool tfr);
std::shared_ptr<const FaaAirspaceSet> get(std::string& status);   // null until something is read

} // namespace faasp
} // namespace xpt
