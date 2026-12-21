#include "guard.h"
#include "faa_airspace.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>

#include "faa_airspace_parse.h"
#include "http.h"

namespace xpt {
namespace faasp {
namespace {
std::thread g_thread;
std::atomic<bool> g_quit{false};
std::mutex g_mx;
std::condition_variable g_cv;
std::shared_ptr<const FaaAirspaceSet> g_set;
std::string g_status, g_dir;
bool g_started = false;
// what the Map wants (under g_mx)
double g_wLat = 0, g_wLon = 0, g_wSpan = 99;
bool g_wClass = false, g_wSpecial = false, g_wTfr = false, g_wNew = false;

const char* const kBase = "https://services6.arcgis.com/ssFJjBXIUyZDrSYZ/arcgis/rest/services/";
const char* const kTfr = "https://tfr.faa.gov/geoserver/TFR/ows?service=WFS&version=1.1.0&request=GetFeature&typeName=TFR:V_TFR_LOC&maxFeatures=1000&outputFormat=application/json&srsname=EPSG:4326";

bool readAll(const std::string& path, std::string& out) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    if (!f) return false;
    std::ostringstream ss; ss << f.rdbuf(); out = ss.str();
    return !out.empty();
}
void status(const std::string& s) { std::lock_guard<std::mutex> lk(g_mx); g_status = s; }
// the cached copy while it's younger than maxAge, else a fresh one (the old kept when the download fails)
bool fetch(const std::string& url, const std::string& path, std::chrono::seconds maxAge, std::string& out) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto p = fs::u8path(path);
    const bool cached = fs::exists(p, ec);
    if (cached) {
        const auto age = fs::file_time_type::clock::now() - fs::last_write_time(p, ec);
        if (!ec && age < maxAge && readAll(path, out)) return true;
    }
    std::string body, err;
    long code = 0;
    if (wx::httpGetCancellable(url, "", body, code, err, 45, 32u << 20, &g_quit) && code == 200 && !body.empty() && body[0] == '{') {
        std::ofstream f(p, std::ios::binary);
        if (f) f.write(body.data(), (std::streamsize)body.size());
        out.swap(body);
        return true;
    }
    return cached && readAll(path, out);
}
// a square's areas of one layer (0 classes, 1 special use), a page of features at a time
bool square(int layer, int la, int lo, std::vector<FaaArea>& out) {
    const char* svc = layer == 0 ? "Class_Airspace" : "Special_Use_Airspace";
    const char* where = layer == 0 ? "CLASS%20IN%20(%27B%27,%27C%27,%27D%27)%20OR%20LOCAL_TYPE%20IN%20(%27CLASS_E2%27,%27CLASS_E3%27,%27CLASS_E4%27,%27CLASS_E5%27)" : "1%3D1";
    const char* fields = layer == 0 ? "GLOBAL_ID,IDENT,NAME,CLASS,LOCAL_TYPE,UPPER_VAL,UPPER_UOM,UPPER_CODE,LOWER_VAL,LOWER_UOM,LOWER_CODE,WKHR_RMK"
                                    : "GLOBAL_ID,NAME,TYPE_CODE,UPPER_VAL,UPPER_UOM,UPPER_CODE,LOWER_VAL,LOWER_UOM,LOWER_CODE,TIMESOFUSE,CONT_AGENT,REMARKS";
    bool any = false;
    for (int page = 0; page < 6 && !g_quit; ++page) {
        char url[1400];
        std::snprintf(url, sizeof url, "%s%s/FeatureServer/0/query?where=%s&geometry=%d,%d,%d,%d&geometryType=esriGeometryEnvelope&inSR=4326"
                      "&spatialRel=esriSpatialRelIntersects&outFields=%s&outSR=4326&geometryPrecision=4&maxAllowableOffset=0.0008&resultOffset=%d&resultRecordCount=1000&f=geojson",
                      kBase, svc, where, lo, la, lo + 2, la + 2, fields, page * 1000);
        char path[64];
        std::snprintf(path, sizeof path, "/%s_%d_%d_%d.json", layer == 0 ? "class2" : "sua", la, lo, page);   // (class2: with Class E's transition areas)
        std::string body;
        if (!fetch(url, g_dir + path, std::chrono::hours(24 * 28), body)) return any;
        bool more = false;
        if (!parse(body, layer, out, &more)) return any;
        any = true;
        if (!more) break;
    }
    return any;
}
// the United States and its territories, roughly (no asking the FAA for the rest of the world)
bool usSquare(int la, int lo) {
    const double cla = la + 1, clo = lo + 1;
    if (cla >= 24 && cla <= 50 && clo >= -126 && clo <= -66) return true;    // (the lower 48)
    if (cla >= 50 && cla <= 72 && (clo <= -128 || clo >= 170)) return true;  // (Alaska)
    if (cla >= 17 && cla <= 24 && clo >= -162 && clo <= -153) return true;   // (Hawaii)
    if (cla >= 16 && cla <= 20 && clo >= -68 && clo <= -63) return true;     // (Puerto Rico, the Virgin Islands)
    if (cla >= 12 && cla <= 22 && clo >= 143 && clo <= 147) return true;     // (Guam, the Marianas)
    return false;
}
void run() {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(g_dir), ec);
    std::map<std::pair<int, int>, std::vector<FaaArea>> squares[2];   // (layer: classes, special use) by their south-west corner
    std::vector<FaaArea> tfrs;
    auto lastTfr = std::chrono::steady_clock::now() - std::chrono::hours(1);
    bool haveTfr = false;
    while (!g_quit) {
        double lat, lon, span; bool wc, ws, wt;
        {
            std::unique_lock<std::mutex> lk(g_mx);
            g_cv.wait_for(lk, std::chrono::seconds(5), [] { return g_quit.load() || g_wNew; });
            if (g_quit) break;
            g_wNew = false;
            lat = g_wLat; lon = g_wLon; span = g_wSpan; wc = g_wClass; ws = g_wSpecial; wt = g_wTfr;
        }
        bool changed = false;
        // the squares around the view (3 by 3 at most), nearest first
        const int la0 = (int)std::floor(lat / 2) * 2, lo0 = (int)std::floor(lon / 2) * 2;
        const int reach = 1;   // (the square it is in, and the 8 round it)
        bool anyUs = false;
        if (span <= 6)
            for (int ring = 0; ring <= reach && !g_quit; ++ring)
                for (int dla = -ring; dla <= ring; ++dla)
                    for (int dlo = -ring; dlo <= ring; ++dlo) {
                        if (std::max(std::abs(dla), std::abs(dlo)) != ring) continue;
                        const int la = la0 + dla * 2, lo = lo0 + dlo * 2;
                        if (la < -90 || la >= 90) continue;
                        const int lw = ((lo + 180) % 360 + 360) % 360 - 180;
                        if (!usSquare(la, lw)) continue;
                        anyUs = true;
                        for (int layer = 0; layer < 2 && !g_quit; ++layer) {
                            if ((layer == 0 && !wc) || (layer == 1 && !ws)) continue;
                            const auto key = std::make_pair(la, lw);
                            if (squares[layer].count(key)) continue;
                            status("Reading the FAA's airspace...");
                            std::vector<FaaArea> got;
                            square(layer, la, lw, got);
                            squares[layer][key] = std::move(got);   // (none: an empty square, not asked again this session)
                            changed = true;
                        }
                    }
        // the TFRs in force: the whole country's at once, every 15 minutes
        if (wt && (anyUs || haveTfr) && std::chrono::steady_clock::now() - lastTfr > std::chrono::minutes(15) && !g_quit) {
            lastTfr = std::chrono::steady_clock::now();
            std::string body;
            if (fetch(kTfr, g_dir + "/tfrs.json", std::chrono::minutes(15), body)) {
                std::vector<FaaArea> got;
                if (parse(body, 2, got)) { tfrs.swap(got); haveTfr = true; changed = true; }
            }
        }
        // (far from the view: let go, so a long flight doesn't gather the whole country)
        for (auto& sq : squares)
            for (auto it = sq.begin(); it != sq.end();)
                if (std::abs(it->first.first - la0) > 8 || std::abs(it->first.second - lo0) > 8) { it = sq.erase(it); changed = true; } else ++it;
        if (changed) {
            auto set = std::make_shared<FaaAirspaceSet>();
            std::set<std::string> seen;   // (an area across squares: once)
            for (const auto& sq : squares)
                for (const auto& kv : sq)
                    for (const FaaArea& a : kv.second)
                        if (seen.insert(a.id).second) set->areas.push_back(a);
            for (const FaaArea& a : tfrs) set->areas.push_back(a);
            std::lock_guard<std::mutex> lk(g_mx);
            g_set = set;
            g_status.clear();
        } else status("");
    }
}
} // namespace

void start(const std::string& cacheDir) {
    if (g_started) return;
    g_started = true; g_quit = false; g_dir = cacheDir;
    g_thread = std::thread(guarded("FAA airspace", []() { run(); }));
}
void stop() {
    g_quit = true;
    g_cv.notify_all();
    if (g_thread.joinable()) g_thread.join();
    g_started = false;
    std::lock_guard<std::mutex> lk(g_mx);
    g_set.reset();
}
void want(double lat, double lon, double spanDeg, bool classes, bool special, bool tfr) {
    std::lock_guard<std::mutex> lk(g_mx);
    const bool moved = std::fabs(lat - g_wLat) > 0.25 || std::fabs(lon - g_wLon) > 0.25 || (spanDeg <= 6) != (g_wSpan <= 6) ||
                       classes != g_wClass || special != g_wSpecial || tfr != g_wTfr;
    g_wLat = lat; g_wLon = lon; g_wSpan = spanDeg; g_wClass = classes; g_wSpecial = special; g_wTfr = tfr;
    if (moved) { g_wNew = true; g_cv.notify_all(); }
}
std::shared_ptr<const FaaAirspaceSet> get(std::string& st) {
    std::lock_guard<std::mutex> lk(g_mx);
    st = g_status;
    return g_set;
}

} // namespace faasp
} // namespace xpt
