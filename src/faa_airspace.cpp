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
        fs::create_directories(p.parent_path(), ec);   // (gone, after Clear Cache)
        std::ofstream f(p, std::ios::binary);
        if (f) f.write(body.data(), (std::streamsize)body.size());
        out.swap(body);
        return true;
    }
    return cached && readAll(path, out);
}
// one layer's areas, the whole country's (0 classes, 1 special use): a page of up to 2,000 at a time, each kept 28 days
bool layer(int layer, std::vector<FaaArea>& out) {
    const char* svc = layer == 0 ? "Class_Airspace" : "Special_Use_Airspace";
    const char* where = layer == 0 ? "CLASS%20IN%20(%27B%27,%27C%27,%27D%27)%20OR%20LOCAL_TYPE%20IN%20(%27CLASS_E2%27,%27CLASS_E3%27,%27CLASS_E4%27,%27CLASS_E5%27,%27CLASS_E6%27)" : "1%3D1";
    const char* fields = layer == 0 ? "GLOBAL_ID,IDENT,NAME,CLASS,LOCAL_TYPE,UPPER_DESC,UPPER_VAL,UPPER_UOM,UPPER_CODE,LOWER_VAL,LOWER_UOM,LOWER_CODE,WKHR_RMK"
                                    : "GLOBAL_ID,NAME,TYPE_CODE,UPPER_VAL,UPPER_UOM,UPPER_CODE,LOWER_VAL,LOWER_UOM,LOWER_CODE,TIMESOFUSE,CONT_AGENT,REMARKS";
    bool any = false;
    for (int page = 0; page < 12 && !g_quit; ++page) {
        char url[1400];
        std::snprintf(url, sizeof url, "%s%s/FeatureServer/0/query?where=%s&outFields=%s&outSR=4326&geometryPrecision=4&maxAllowableOffset=0.0015"
                      "&orderByFields=OBJECTID&resultOffset=%d&resultRecordCount=2000&f=geojson", kBase, svc, where, fields, page * 2000);
        char path[64];
        std::snprintf(path, sizeof path, "/%s_all_%d.json", layer == 0 ? "class" : "sua", page);
        std::string body;
        if (!fetch(url, g_dir + path, std::chrono::hours(24 * 28), body)) return false;   // (a page missing: all of it again later, the rest from the cache)
        bool more = false;
        const size_t before = out.size();
        if (!parse(body, layer, out, &more)) return false;
        any = true;
        if (!more && out.size() - before < 2000) break;
    }
    return any;
}
void publish(const std::vector<FaaArea>& cls, const std::vector<FaaArea>& sua, const std::vector<FaaArea>& tfrs) {
    auto set = std::make_shared<FaaAirspaceSet>();
    set->areas.reserve(cls.size() + sua.size() + tfrs.size());
    set->areas.insert(set->areas.end(), cls.begin(), cls.end());
    set->areas.insert(set->areas.end(), sua.begin(), sua.end());
    set->areas.insert(set->areas.end(), tfrs.begin(), tfrs.end());
    std::lock_guard<std::mutex> lk(g_mx);
    g_set = set;
}
void run() {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(g_dir), ec);
    std::vector<FaaArea> cls, sua, tfrs;
    bool haveCls = false, haveSua = false;
    auto lastTfr = std::chrono::steady_clock::now() - std::chrono::hours(1);
    auto lastFail = std::chrono::steady_clock::now() - std::chrono::hours(1);   // (a failed read: tried again 2 minutes on)
    while (!g_quit) {
        bool wc, ws, wt;
        {
            std::unique_lock<std::mutex> lk(g_mx);
            g_cv.wait_for(lk, std::chrono::seconds(5), [] { return g_quit.load() || g_wNew; });
            if (g_quit) break;
            g_wNew = false;
            wc = g_wClass; ws = g_wSpecial; wt = g_wTfr;
        }
        // the TFRs in force, every 15 minutes (first: they're small); then the country's special use airspace and classes, once
        if (wt && std::chrono::steady_clock::now() - lastTfr > std::chrono::minutes(15)) {
            lastTfr = std::chrono::steady_clock::now();
            status("Reading the FAA's TFRs...");
            std::string body;
            if (fetch(kTfr, g_dir + "/tfrs.json", std::chrono::minutes(15), body)) {
                std::vector<FaaArea> got;
                if (parse(body, 2, got)) { tfrs.swap(got); publish(cls, sua, tfrs); }
            }
        }
        const bool mayTry = std::chrono::steady_clock::now() - lastFail > std::chrono::minutes(2);
        if (ws && !haveSua && !g_quit && mayTry) {
            status("Reading the FAA's special use airspace...");
            std::vector<FaaArea> got;
            if (layer(1, got)) { sua.swap(got); haveSua = true; publish(cls, sua, tfrs); } else lastFail = std::chrono::steady_clock::now();
        }
        if (wc && !haveCls && !g_quit && mayTry) {
            status("Reading the FAA's airspace classes...");
            std::vector<FaaArea> got;
            if (layer(0, got)) { cls.swap(got); haveCls = true; publish(cls, sua, tfrs); } else lastFail = std::chrono::steady_clock::now();
        }
        status((wc && !haveCls) || (ws && !haveSua) ? "The FAA's airspace couldn't be read: trying again" : "");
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
    const bool moved = classes != g_wClass || special != g_wSpecial || tfr != g_wTfr;   // (the whole country's: where the Map looks doesn't matter)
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
