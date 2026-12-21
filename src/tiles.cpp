#include "guard.h"
#include "tiles.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <ctime>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include <sys/stat.h>
#if defined(_WIN32)
#include <direct.h>
#endif

#include "http.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"

namespace xpt {
namespace tiles {
namespace {

std::string g_dir;
std::mutex g_mx;
std::condition_variable g_cv;
std::vector<std::thread> g_threads;
std::atomic<bool> g_quit{false};
std::vector<Key> g_waiting;          // most wanted first
std::set<Key> g_busy;                // being fetched
std::set<Key> g_wanted;              // the map's latest list (a shrunk tile no longer in it is given up part way)
std::deque<Tile> g_done;
std::map<Key, std::time_t> g_failedAt;   // not asked again for a minute
std::map<Key, std::time_t> g_absentAt;   // not there (the FAA's charts outside the United States: 404): not asked again for 6 hours
std::deque<std::string> g_notes;          // for X-Plane's log (takeNote)
int g_faaNoted = 0;                       // (failures logged so far: the first 6)
bool g_faaFirstOk[SOURCES] = {};
// a tile with nothing on it (all see-through, or all one colour): where the FAA has no chart, its services answer with one
bool blankTile(const Tile& t) {
    if (t.rgba.size() < 4) return true;
    const uint8_t* p = t.rgba.data();
    bool clear = true, same = true;
    for (size_t i = 0; i < t.rgba.size(); i += 4) {
        if (p[i + 3] != 0) clear = false;
        if (p[i] != p[0] || p[i + 1] != p[1] || p[i + 2] != p[2] || p[i + 3] != p[3]) same = false;
        if (!clear && !same) return false;
    }
    return true;
}



// OpenStreetMap's standard tiles (its tile usage policy: a real user agent, tiles kept, few connections; attribution shown) and
// Esri's World Imagery (attribution shown).
std::string urlOf(const Key& k) {
    char b[256];
    if (k.src == SATELLITE) std::snprintf(b, sizeof b, "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/%d/%d/%d", k.z, k.y, k.x);
    else if (isFaa(k.src))
        std::snprintf(b, sizeof b, "https://tiles.arcgis.com/tiles/ssFJjBXIUyZDrSYZ/arcgis/rest/services/%s/MapServer/tile/%d/%d/%d", faaService(k.src).name, k.z, k.y, k.x);
    else std::snprintf(b, sizeof b, "https://tile.openstreetmap.org/%d/%d/%d.png", k.z, k.x, k.y);
    return b;
}
std::string fileOf(const Key& k) {
    char b[128];
    std::snprintf(b, sizeof b, "/%s/%d/%d/%d.%s", isFaa(k.src) ? faaService(k.src).dir : k.src == SATELLITE ? "satellite" : "osm",   // the dark map shares OSM's files
                  k.z, k.x, k.y, isFaa(k.src) ? "img" : k.src == SATELLITE ? "jpg" : "png");   // (the FAA's: PNG or JPEG, as each tile came)
    return g_dir + b;
}
void makeDirs(const std::string& path) {
    for (size_t i = 1; i < path.size(); ++i) {
        if (path[i] != '/' && path[i] != '\\') continue;
        const std::string d = path.substr(0, i);
#if defined(_WIN32)
        _mkdir(d.c_str());
#else
        mkdir(d.c_str(), 0755);
#endif
    }
}
bool readFile(const std::string& p, std::string& out, std::time_t& mtime) {
    struct stat st;
    if (stat(p.c_str(), &st) != 0) return false;
    mtime = st.st_mtime;
    FILE* f = std::fopen(p.c_str(), "rb");
    if (!f) return false;
    out.resize((size_t)st.st_size);
    const size_t got = out.empty() ? 0 : std::fread(&out[0], 1, out.size(), f);
    std::fclose(f);
    out.resize(got);
    return !out.empty();
}

bool decode(const std::string& bytes, Tile& t) {
    int w = 0, h = 0, n = 0;
    unsigned char* px = stbi_load_from_memory((const unsigned char*)bytes.data(), (int)bytes.size(), &w, &h, &n, 4);
    if (!px) return false;
    t.w = w; t.h = h;
    t.rgba.assign(px, px + (size_t)w * h * 4);
    stbi_image_free(px);
    if (t.key.src == DARK) darken(t.rgba.data(), (size_t)w * h);
    return true;
}

bool absentNow(const Key& k) {
    std::lock_guard<std::mutex> lk(g_mx);
    const auto a = g_absentAt.find(k);
    return a != g_absentAt.end() && std::difftime(std::time(nullptr), a->second) < 6 * 3600;
}
void markAbsent(const Key& k) { std::lock_guard<std::mutex> lk(g_mx); g_absentAt[k] = std::time(nullptr); }
bool fetchTile(const Key& k, Tile& t);
// an FAA chart's tile further out than its service goes: its four of the next level in, each shrunk to a quarter (those made the same
// way, down to the service's own), kept on disk as PNG. None of the four there: none there either. One not had (off line): drawn, not kept
bool shrunkTile(const Key& k, Tile& t, bool& whole, const Key& top) {
    auto gone = [&] { std::lock_guard<std::mutex> lk(g_mx); return g_quit.load() || !g_wanted.count(top); };
    const std::string file = fileOf(k);
    std::string bytes; std::time_t mt = 0;
    if (readFile(file, bytes, mt) && std::difftime(std::time(nullptr), mt) < 14 * 86400.0 && decode(bytes, t)) return true;
    const int N = 256;
    std::vector<uint8_t> out((size_t)N * N * 4, 0);
    bool any = false;
    for (int q = 0; q < 4; ++q) {
        if (gone()) { whole = false; return false; }   // (up to 64 downloads each: zoomed in or moved on, the map's new tiles come first)
        const Key c{k.src, k.z + 1, k.x * 2 + (q & 1), k.y * 2 + (q >> 1)};
        if (absentNow(c)) continue;
        Tile ct; ct.key = c;
        bool cw = true;
        const bool got = c.z < minZoom(c.src) ? shrunkTile(c, ct, cw, top) : fetchTile(c, ct);
        if (!cw) whole = false;
        if (!got) { if (!absentNow(c)) whole = false; continue; }
        if (ct.w <= 0 || ct.h <= 0 || ct.rgba.size() < (size_t)ct.w * ct.h * 4) continue;
        any = true;
        const int ox = (q & 1) * N / 2, oy = (q >> 1) * N / 2;
        for (int y = 0; y < N / 2; ++y)
            for (int x = 0; x < N / 2; ++x) {
                int s[4] = {0, 0, 0, 0};
                for (int j = 0; j < 4; ++j) {   // (the four pixels it stands for, wherever the child's size puts them)
                    const int sx = std::min(ct.w - 1, (2 * x + (j & 1)) * ct.w / N), sy = std::min(ct.h - 1, (2 * y + (j >> 1)) * ct.h / N);
                    const uint8_t* p = &ct.rgba[((size_t)sy * ct.w + sx) * 4];
                    for (int ch = 0; ch < 4; ++ch) s[ch] += p[ch];
                }
                uint8_t* o = &out[((size_t)(oy + y) * N + ox + x) * 4];
                for (int ch = 0; ch < 4; ++ch) o[ch] = (uint8_t)((s[ch] + 2) / 4);
            }
    }
    if (g_quit) { whole = false; return false; }
    if (!any) { if (whole) markAbsent(k); return false; }
    t.w = N; t.h = N; t.rgba = std::move(out);
    if (whole) {
        std::string png;
        stbi_write_png_to_func([](void* ctx, void* data, int size) { static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), (size_t)size); },
                               &png, N, N, 4, t.rgba.data(), N * 4);
        if (!png.empty()) {
            makeDirs(file);
            FILE* f = std::fopen(file.c_str(), "wb");
            if (f) { std::fwrite(png.data(), 1, png.size(), f); std::fclose(f); }
        }
    }
    return true;
}

void worker() {
    while (!g_quit) {
        Key k;
        {
            std::unique_lock<std::mutex> lk(g_mx);
            g_cv.wait(lk, [] { return g_quit.load() || !g_waiting.empty(); });
            if (g_quit) return;
            k = g_waiting.front();
            g_waiting.erase(g_waiting.begin());
            g_busy.insert(k);
        }
        Tile t;
        t.key = k;
        bool whole = true;
        const bool ok = isFaa(k.src) && k.z < minZoom(k.src) ? (k.z >= farZoom(k.src) && shrunkTile(k, t, whole, k)) : fetchTile(k, t);
        t.failed = !ok;
        std::lock_guard<std::mutex> lk(g_mx);
        g_busy.erase(k);
        const bool gaveUp = isFaa(k.src) && k.z < minZoom(k.src) && !g_wanted.count(k);   // (not a failure: asked again as soon as it's wanted)
        if (!ok && !gaveUp && !(g_absentAt.count(k) && std::difftime(std::time(nullptr), g_absentAt[k]) < 6 * 3600)) g_failedAt[k] = std::time(nullptr);
        g_done.push_back(std::move(t));
        while (g_done.size() > 64) g_done.pop_front();
    }
}

// a tile of a service's own: from disk while fresh, else downloaded (and kept)
bool fetchTile(const Key& k, Tile& t) {
        const std::string file = fileOf(k);
        std::string bytes;
        std::time_t mt = 0;
        const bool cached = readFile(file, bytes, mt);
        // kept a month, then asked for again (the FAA's charts two weeks: they change every 28 or 56 days)
        const bool fresh = cached && std::difftime(std::time(nullptr), mt) < (isFaa(k.src) ? 14 : 30) * 86400.0;
        bool ok = false;
        if (fresh) ok = decode(bytes, t);
        if (!ok) {
            std::string body, err;
            long status = 0;
            const bool got = wx::httpGetCancellable(urlOf(k), "", body, status, err, 20, 4u << 20, &g_quit);
            const bool pic = got && decode(body, t);
            if (isFaa(k.src) && !g_quit) {   // (the FAA's charts: say how the first went, and the first failures, in the log)
                char nb[320] = "";
                if (pic && !g_faaFirstOk[k.src]) {
                    g_faaFirstOk[k.src] = true;
                    std::snprintf(nb, sizeof nb, "map: %s: the first tile came (%d/%d/%d, %dx%d%s)", faaService(k.src).name, k.z, k.y, k.x, t.w, t.h, blankTile(t) ? ", blank: no chart there" : "");
                } else if (!pic && g_faaNoted < 6) {
                    ++g_faaNoted;
                    std::string start = body.substr(0, 120);
                    for (char& c : start) if ((unsigned char)c < 32 || (unsigned char)c > 126) c = '.';
                    std::snprintf(nb, sizeof nb, "map: %s tile %d/%d/%d not had: HTTP %ld%s%s (%s)", faaService(k.src).name, k.z, k.y, k.x, status,
                                  err.empty() ? "" : ", ", err.c_str(), start.c_str());
                }
                if (nb[0]) { std::lock_guard<std::mutex> lk(g_mx); if (g_notes.size() < 32) g_notes.push_back(nb); }
            }
            if (pic && isFaa(k.src) && blankTile(t)) {   // (nothing on it: no chart there; not drawn, not asked again for hours)
                std::lock_guard<std::mutex> lk(g_mx);
                g_absentAt[k] = std::time(nullptr);
            } else if (pic) {
                ok = true;
                makeDirs(file);
                FILE* f = std::fopen(file.c_str(), "wb");
                if (f) { std::fwrite(body.data(), 1, body.size(), f); std::fclose(f); }
            } else if (cached) {
                ok = decode(bytes, t);   // offline: the old copy is better than nothing
            } else if (status == 404 || status == 400) {
                std::lock_guard<std::mutex> lk(g_mx);
                g_absentAt[k] = std::time(nullptr);   // (none there: outside the FAA's charts)
            }
        }
        return ok;
}

} // namespace

const char* attribution(int source) {
    return isFaa(source) ? "Charts: FAA Aeronautical Information Services" : source == SATELLITE ? "Imagery: Esri, Maxar, Earthstar Geographics" : "\xC2\xA9 OpenStreetMap contributors";
}


void start(const std::string& cacheDir) {
    if (!g_threads.empty()) return;
    g_dir = cacheDir;
    g_quit = false;
    for (int i = 0; i < 2; ++i) g_threads.emplace_back(guarded("map tiles", [] { worker(); }));   // two connections at most (OpenStreetMap's policy)
}

void stop() {
    g_quit = true;
    g_cv.notify_all();
    for (auto& t : g_threads) if (t.joinable()) t.join();
    g_threads.clear();
    std::lock_guard<std::mutex> lk(g_mx);
    g_waiting.clear(); g_busy.clear(); g_done.clear();
}

void want(const std::vector<Key>& keys) {
    std::lock_guard<std::mutex> lk(g_mx);
    g_waiting.clear();
    g_wanted.clear(); g_wanted.insert(keys.begin(), keys.end());
    const std::time_t now = std::time(nullptr);
    for (const Key& k : keys) {
        if (g_busy.count(k)) continue;
        const auto f = g_failedAt.find(k);
        if (f != g_failedAt.end() && std::difftime(now, f->second) < 60) continue;
        const auto a = g_absentAt.find(k);
        if (a != g_absentAt.end() && std::difftime(now, a->second) < 6 * 3600) continue;
        if (std::find(g_waiting.begin(), g_waiting.end(), k) == g_waiting.end()) g_waiting.push_back(k);
        if (g_waiting.size() >= 48) break;
    }
    if (!g_waiting.empty()) g_cv.notify_all();
}

bool takeNote(std::string& note) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_notes.empty()) return false;
    note = std::move(g_notes.front()); g_notes.pop_front();
    return true;
}

bool take(Tile& t) {
    std::lock_guard<std::mutex> lk(g_mx);
    if (g_done.empty()) return false;
    t = std::move(g_done.front());
    g_done.pop_front();
    return true;
}

} // namespace tiles
} // namespace xpt
