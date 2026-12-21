// The Map page's tiles: downloaded on threads of their own, kept on disk, decoded to RGBA. No X-Plane or OpenGL calls here.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace xpt {
namespace tiles {

// DARK: OpenStreetMap's tiles, recoloured for night (darken). FAA_*: the FAA's aeronautical charts (Aeronautical Information Services'
// tile services on ArcGIS, the United States only): VFR sectionals, VFR terminal area charts, IFR enroute low and high
enum Source { OSM = 0, SATELLITE = 1, DARK = 2, FAA_SECTIONAL = 3, FAA_TAC = 4, FAA_IFR_LOW = 5, FAA_IFR_HIGH = 6, SOURCES };
inline bool isFaa(int source) { return source >= FAA_SECTIONAL && source <= FAA_IFR_HIGH; }
// the FAA's chart services (tiles.arcgis.com, Aeronautical Information Services): their names, cache folders and the zoom levels each
// is drawn at (nearer in, the last stretched)
struct FaaService { const char* name; const char* dir; int minZ, maxZ; };
inline const FaaService& faaService(int source) {
    static const FaaService k[4] = {{"VFR_Sectional", "faa_sectional", 8, 12}, {"VFR_Terminal", "faa_tac", 10, 12},
                                    {"IFR_AreaLow", "faa_ifr_low", 7, 12}, {"IFR_High", "faa_ifr_high", 5, 9}};
    return k[std::max(0, std::min(3, source - FAA_SECTIONAL))];
}
inline int minZoom(int source) { return isFaa(source) ? faaService(source).minZ : 0; }
// how far out the FAA's charts are drawn: further out than their own first level, from their tiles shrunk (each made of four of the next
// level's, kept on disk): a sectional's and IFR low's from 5 (a sectional's 64 tiles each), a terminal area chart's from 8, IFR high's from 4
inline int farZoom(int source) {
    if (!isFaa(source)) return 0;
    static const int k[4] = {5, 8, 5, 4};
    return k[std::max(0, std::min(3, source - FAA_SECTIONAL))];
}
inline int maxZoom(int source) { return isFaa(source) ? faaService(source).maxZ : 19; }
const char* attribution(int source);
// what the downloads have to say for X-Plane's log (the FAA's charts: the first tile of each, and the first failures), one at a time
bool takeNote(std::string& note);

struct Key {
    int src = 0, z = 0, x = 0, y = 0;
    bool operator==(const Key& o) const { return src == o.src && z == o.z && x == o.x && y == o.y; }
    bool operator<(const Key& o) const { return src != o.src ? src < o.src : z != o.z ? z < o.z : x != o.x ? x < o.x : y < o.y; }
};
struct Tile { Key key; int w = 0, h = 0; std::vector<uint8_t> rgba; bool failed = false; };

// OpenStreetMap's colours turned to a night map: light land goes dark, dark ink goes light, hues kept (water stays blue, roads
// keep their colour), plain white roads a soft grey so they still stand out from the land. RGBA, in place.
inline void darken(uint8_t* px, size_t pixels) {
    for (size_t i = 0; i < pixels; ++i, px += 4) {
        const int r = px[0], g = px[1], b = px[2];
        const int m = (r + g + b) / 3;
        int o[3];
        if (m >= 249) { o[0] = 66; o[1] = 74; o[2] = 90; }   // white: roads
        else {
            const int d = 255 - 2 * m;
            const int c[3] = {r, g, b};
            for (int k = 0; k < 3; ++k) {
                int v = c[k] + d;
                v = v < 0 ? 0 : v > 255 ? 255 : v;
                o[k] = v * 82 / 100;
            }
            o[0] += 8; o[1] += 12; o[2] += 22;   // a little blue in the dark
        }
        for (int k = 0; k < 3; ++k) px[k] = (uint8_t)(o[k] > 255 ? 255 : o[k]);
    }
}

void start(const std::string& cacheDir);   // Output/XPTablet/tiles
void stop();
// The tiles the map needs now, most wanted first: the list replaces what was waiting (tiles no longer on screen are not fetched).
void want(const std::vector<Key>& keys);
// A finished tile (decoded, or failed); false when none is waiting.
bool take(Tile& t);

} // namespace tiles
} // namespace xpt
