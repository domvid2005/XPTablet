#include "pdfrender.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <memory>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace xpt {
namespace pdf {
namespace {

// PDFium's C functions used (fpdfview.h): its handles are pointers to its own structures
typedef void* Doc;
typedef void* Page;
typedef void* Bitmap;
struct Api {
    void (*InitLibrary)() = nullptr;
    Doc (*LoadMemDocument)(const void* data, int size, const char* password) = nullptr;
    void (*CloseDocument)(Doc) = nullptr;
    int (*GetPageCount)(Doc) = nullptr;
    Page (*LoadPage)(Doc, int index) = nullptr;
    void (*ClosePage)(Page) = nullptr;
    float (*GetPageWidthF)(Page) = nullptr;
    float (*GetPageHeightF)(Page) = nullptr;
    int (*PageGetRotation)(Page) = nullptr;
    Bitmap (*BitmapCreate)(int w, int h, int alpha) = nullptr;
    int (*BitmapFillRect)(Bitmap, int left, int top, int w, int h, unsigned long color) = nullptr;   // (FPDF_BOOL; void before 2023)
    void (*RenderPageBitmap)(Bitmap, Page, int x, int y, int w, int h, int rotate, int flags) = nullptr;
    void* (*BitmapGetBuffer)(Bitmap) = nullptr;
    int (*BitmapGetStride)(Bitmap) = nullptr;
    void (*BitmapDestroy)(Bitmap) = nullptr;
    unsigned long (*GetLastError)() = nullptr;
    // its text (optional: placing charts by their words)
    void* (*TextLoadPage)(Page) = nullptr;
    void (*TextClosePage)(void*) = nullptr;
    int (*TextCountChars)(void*) = nullptr;
    unsigned int (*TextGetUnicode)(void*, int) = nullptr;
    int (*TextGetCharBox)(void*, int, double* left, double* right, double* bottom, double* top) = nullptr;
    int (*PageToDevice)(Page, int x, int y, int w, int h, int rotate, double px, double py, int* dx, int* dy) = nullptr;
    // its drawn things (optional: a fix's symbol, for its name)
    int (*CountObjects)(Page) = nullptr;
    void* (*GetObject)(Page, int) = nullptr;
    int (*ObjGetType)(void*) = nullptr;
    int (*ObjGetBounds)(void*, float* left, float* bottom, float* right, float* top) = nullptr;
    int (*FormCountObjects)(void*) = nullptr;
    void* (*FormGetObject)(void*, unsigned long) = nullptr;
    int (*ObjGetMatrix)(void*, float* m) = nullptr;   // (FS_MATRIX: a, b, c, d, e, f)
    // a path's own points (optional: a diagram's runways)
    int (*PathCountSegments)(void*) = nullptr;
    void* (*PathGetSegment)(void*, int) = nullptr;
    int (*SegGetPoint)(void*, float* x, float* y) = nullptr;
    int (*SegGetType)(void*) = nullptr;   // (FPDF_SEGMENT_MOVETO: 2, a new piece of the path)
    int (*PathGetDrawMode)(void*, int* fillmode, int* stroke) = nullptr;
    int (*ObjGetStrokeWidth)(void*, float* w) = nullptr;
};
Api g_api;
bool g_loaded = false, g_tried = false, g_inited = false;
std::string g_loadError;

void* symbol(void* lib, const char* name) {
#ifdef _WIN32
    return (void*)GetProcAddress((HMODULE)lib, name);
#else
    return dlsym(lib, name);
#endif
}
template <class F> bool bind(void* lib, F& f, const char* name, std::string& missing) {
    f = reinterpret_cast<F>(symbol(lib, name));
    if (!f) missing += std::string(missing.empty() ? "" : ", ") + name;
    return f != nullptr;
}
const char* errorText(unsigned long e) {
    switch (e) {
    case 2: return "the file was not found or could not be opened";
    case 3: return "it is not a PDF, or it is damaged";
    case 4: return "it needs a password";
    case 5: return "its security is not supported";
    case 6: return "its page could not be read";
    default: return "it could not be read";
    }
}

}   // namespace

bool load(const std::string& libPath, std::string& error) {
    if (g_tried) { error = g_loadError; return g_loaded; }
    g_tried = true;
#ifdef _WIN32
    std::string native = libPath;
    for (char& c : native) if (c == '/') c = '\\';   // (LOAD_WITH_ALTERED_SEARCH_PATH wants a full path with backslashes)
    std::wstring w(native.size() + 1, L'\0');
    w.resize((size_t)MultiByteToWideChar(CP_UTF8, 0, native.c_str(), -1, &w[0], (int)w.size()) - 1);
    void* lib = (void*)LoadLibraryExW(w.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!lib) { g_loadError = "PDFium not found (" + libPath + ")"; error = g_loadError; return false; }
#else
    void* lib = dlopen(libPath.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!lib) { const char* e = dlerror(); g_loadError = std::string("PDFium not loaded: ") + (e ? e : libPath); error = g_loadError; return false; }
#endif
    std::string missing;
    bind(lib, g_api.InitLibrary, "FPDF_InitLibrary", missing);
    bind(lib, g_api.LoadMemDocument, "FPDF_LoadMemDocument", missing);
    bind(lib, g_api.CloseDocument, "FPDF_CloseDocument", missing);
    bind(lib, g_api.GetPageCount, "FPDF_GetPageCount", missing);
    bind(lib, g_api.LoadPage, "FPDF_LoadPage", missing);
    bind(lib, g_api.ClosePage, "FPDF_ClosePage", missing);
    bind(lib, g_api.GetPageWidthF, "FPDF_GetPageWidthF", missing);
    bind(lib, g_api.GetPageHeightF, "FPDF_GetPageHeightF", missing);
    bind(lib, g_api.PageGetRotation, "FPDFPage_GetRotation", missing);
    bind(lib, g_api.BitmapCreate, "FPDFBitmap_Create", missing);
    bind(lib, g_api.BitmapFillRect, "FPDFBitmap_FillRect", missing);
    bind(lib, g_api.RenderPageBitmap, "FPDF_RenderPageBitmap", missing);
    bind(lib, g_api.BitmapGetBuffer, "FPDFBitmap_GetBuffer", missing);
    bind(lib, g_api.BitmapGetStride, "FPDFBitmap_GetStride", missing);
    bind(lib, g_api.BitmapDestroy, "FPDFBitmap_Destroy", missing);
    bind(lib, g_api.GetLastError, "FPDF_GetLastError", missing);
    if (!missing.empty()) { g_loadError = "PDFium is too old (missing " + missing + ")"; error = g_loadError; return false; }
    {   // (optional)
        std::string textMissing;
        bind(lib, g_api.TextLoadPage, "FPDFText_LoadPage", textMissing);
        bind(lib, g_api.TextClosePage, "FPDFText_ClosePage", textMissing);
        bind(lib, g_api.TextCountChars, "FPDFText_CountChars", textMissing);
        bind(lib, g_api.TextGetUnicode, "FPDFText_GetUnicode", textMissing);
        bind(lib, g_api.TextGetCharBox, "FPDFText_GetCharBox", textMissing);
        bind(lib, g_api.PageToDevice, "FPDF_PageToDevice", textMissing);
        if (!textMissing.empty()) g_api.TextLoadPage = nullptr;
    }
    {   // (optional)
        std::string objMissing;
        bind(lib, g_api.CountObjects, "FPDFPage_CountObjects", objMissing);
        bind(lib, g_api.GetObject, "FPDFPage_GetObject", objMissing);
        bind(lib, g_api.ObjGetType, "FPDFPageObj_GetType", objMissing);
        bind(lib, g_api.ObjGetBounds, "FPDFPageObj_GetBounds", objMissing);
        bind(lib, g_api.FormCountObjects, "FPDFFormObj_CountObjects", objMissing);
        bind(lib, g_api.FormGetObject, "FPDFFormObj_GetObject", objMissing);
        bind(lib, g_api.ObjGetMatrix, "FPDFPageObj_GetMatrix", objMissing);
        if (!objMissing.empty()) g_api.CountObjects = nullptr;
    }
    {   // (optional)
        std::string pathMissing;
        bind(lib, g_api.PathCountSegments, "FPDFPath_CountSegments", pathMissing);
        bind(lib, g_api.PathGetSegment, "FPDFPath_GetPathSegment", pathMissing);
        bind(lib, g_api.SegGetPoint, "FPDFPathSegment_GetPoint", pathMissing);
        bind(lib, g_api.SegGetType, "FPDFPathSegment_GetType", pathMissing);
        bind(lib, g_api.PathGetDrawMode, "FPDFPath_GetDrawMode", pathMissing);
        bind(lib, g_api.ObjGetStrokeWidth, "FPDFPageObj_GetStrokeWidth", pathMissing);
        if (!pathMissing.empty() || !g_api.ObjGetMatrix) g_api.PathCountSegments = nullptr;
    }
    g_loaded = true;
    return true;
}
bool loaded() { return g_loaded; }

bool render(const std::string& data, int page, int turns, int maxPx, Raster& out, std::string& error) {
    out = Raster();
    if (!g_loaded) { error = g_loadError.empty() ? "PDFium is not loaded" : g_loadError; return false; }
    if (data.empty() || data.size() > 0x7fffffff) { error = "The chart's file is empty"; return false; }
    if (!g_inited) { g_api.InitLibrary(); g_inited = true; }
    Doc doc = g_api.LoadMemDocument(data.data(), (int)data.size(), nullptr);
    if (!doc) { error = std::string("The chart's PDF: ") + errorText(g_api.GetLastError()); return false; }
    out.pages = g_api.GetPageCount(doc);
    if (page < 1 || page > out.pages) { g_api.CloseDocument(doc); error = "The chart has no page " + std::to_string(page); return false; }
    Page pg = g_api.LoadPage(doc, page - 1);
    if (!pg) { g_api.CloseDocument(doc); error = "The chart's page could not be read"; return false; }
    out.pageTurns = ((g_api.PageGetRotation(pg) % 4) + 4) % 4;
    double pw = g_api.GetPageWidthF(pg), ph = g_api.GetPageHeightF(pg);   // (as the page shows: its own rotation counted)
    turns = ((turns % 4) + 4) % 4;
    if (turns % 2) std::swap(pw, ph);
    out.ptW = pw; out.ptH = ph;
    if (!(pw > 1 && ph > 1)) { g_api.ClosePage(pg); g_api.CloseDocument(doc); error = "The chart's page has no size"; return false; }
    const double scale = maxPx / std::max(pw, ph);
    const int w = std::max(1, (int)std::lround(pw * scale)), h = std::max(1, (int)std::lround(ph * scale));
    Bitmap bmp = g_api.BitmapCreate(w, h, 0);
    if (!bmp) { g_api.ClosePage(pg); g_api.CloseDocument(doc); error = "No memory for the chart's picture"; return false; }
    g_api.BitmapFillRect(bmp, 0, 0, w, h, 0xFFFFFFFFul);
    // flags: its annotations drawn (FPDF_ANNOT 0x01), red and blue swapped into RGBA (FPDF_REVERSE_BYTE_ORDER 0x10)
    g_api.RenderPageBitmap(bmp, pg, 0, 0, w, h, turns, 0x01 | 0x10);
    const uint8_t* src = (const uint8_t*)g_api.BitmapGetBuffer(bmp);
    const int stride = g_api.BitmapGetStride(bmp);
    out.w = w; out.h = h;
    out.rgba.resize((size_t)w * h * 4);
    for (int y = 0; y < h; ++y) {
        uint8_t* d = &out.rgba[(size_t)y * w * 4];
        std::memcpy(d, src + (size_t)y * stride, (size_t)w * 4);
        for (int x = 0; x < w; ++x) d[x * 4 + 3] = 255;
    }
    g_api.BitmapDestroy(bmp);
    g_api.ClosePage(pg);
    g_api.CloseDocument(doc);
    return true;
}

namespace {
struct OpenDoc { std::string key, data; Doc doc = nullptr; unsigned long long used = 0; };
std::vector<std::unique_ptr<OpenDoc>> g_open;   // (PDFium reads the bytes in place: kept with the document, never moved)
unsigned long long g_useClock = 0;
constexpr size_t kMaxOpen = 4;
OpenDoc* findOpen(const std::string& key) {
    for (auto& d : g_open) if (d->key == key) { d->used = ++g_useClock; return d.get(); }
    return nullptr;
}
bool drawPage(Doc doc, int page, int turns, int maxPx, Raster& out, std::string& error) {
    out = Raster();
    out.pages = g_api.GetPageCount(doc);
    if (page < 1 || page > out.pages) { error = "No page " + std::to_string(page); return false; }
    Page pg = g_api.LoadPage(doc, page - 1);
    if (!pg) { error = "The page could not be read"; return false; }
    out.pageTurns = ((g_api.PageGetRotation(pg) % 4) + 4) % 4;
    double pw = g_api.GetPageWidthF(pg), ph = g_api.GetPageHeightF(pg);
    turns = ((turns % 4) + 4) % 4;
    if (turns % 2) std::swap(pw, ph);
    out.ptW = pw; out.ptH = ph;
    if (!(pw > 1 && ph > 1)) { g_api.ClosePage(pg); error = "The page has no size"; return false; }
    const double scale = maxPx / std::max(pw, ph);
    const int w = std::max(1, (int)std::lround(pw * scale)), h = std::max(1, (int)std::lround(ph * scale));
    Bitmap bmp = g_api.BitmapCreate(w, h, 0);
    if (!bmp) { g_api.ClosePage(pg); error = "No memory for the page's picture"; return false; }
    g_api.BitmapFillRect(bmp, 0, 0, w, h, 0xFFFFFFFFul);
    g_api.RenderPageBitmap(bmp, pg, 0, 0, w, h, turns, 0x01 | 0x10);
    const uint8_t* src = (const uint8_t*)g_api.BitmapGetBuffer(bmp);
    const int stride = g_api.BitmapGetStride(bmp);
    out.w = w; out.h = h;
    out.rgba.resize((size_t)w * h * 4);
    for (int y = 0; y < h; ++y) {
        uint8_t* d = &out.rgba[(size_t)y * w * 4];
        std::memcpy(d, src + (size_t)y * stride, (size_t)w * 4);
        for (int x = 0; x < w; ++x) d[x * 4 + 3] = 255;
    }
    g_api.BitmapDestroy(bmp);
    g_api.ClosePage(pg);
    return true;
}
}   // namespace

bool open(const std::string& key, const std::string& data, std::vector<PageInfo>& pages, std::string& error) {
    pages.clear();
    if (!g_loaded) { error = g_loadError.empty() ? "PDFium is not loaded" : g_loadError; return false; }
    if (data.empty() || data.size() > 0x7fffffff) { error = "The file is empty"; return false; }
    if (!g_inited) { g_api.InitLibrary(); g_inited = true; }
    close(key);
    if (g_open.size() >= kMaxOpen) {   // the one used longest ago closed
        auto old = std::min_element(g_open.begin(), g_open.end(), [](const std::unique_ptr<OpenDoc>& a, const std::unique_ptr<OpenDoc>& b) { return a->used < b->used; });
        g_api.CloseDocument((*old)->doc);
        g_open.erase(old);
    }
    g_open.push_back(std::unique_ptr<OpenDoc>(new OpenDoc{key, data, nullptr, ++g_useClock}));
    OpenDoc& d = *g_open.back();
    d.doc = g_api.LoadMemDocument(d.data.data(), (int)d.data.size(), nullptr);
    if (!d.doc) { error = std::string("The PDF: ") + errorText(g_api.GetLastError()); g_open.pop_back(); return false; }
    const int n = g_api.GetPageCount(d.doc);
    for (int i = 0; i < n; ++i) {
        PageInfo pi;
        if (Page pg = g_api.LoadPage(d.doc, i)) {
            pi.ptW = g_api.GetPageWidthF(pg); pi.ptH = g_api.GetPageHeightF(pg);
            pi.ownTurns = ((g_api.PageGetRotation(pg) % 4) + 4) % 4;
            g_api.ClosePage(pg);
        }
        pages.push_back(pi);
    }
    if (pages.empty()) { error = "The PDF has no pages"; close(key); return false; }
    return true;
}
bool isOpen(const std::string& key) { for (const auto& d : g_open) if (d->key == key) return true; return false; }
bool renderOpen(const std::string& key, int page, int turns, int maxPx, Raster& out, std::string& error) {
    OpenDoc* d = findOpen(key);
    if (!d) { error = "The document is not open"; return false; }
    return drawPage(d->doc, page, turns, maxPx, out, error);
}
void close(const std::string& key) {
    for (auto it = g_open.begin(); it != g_open.end(); ++it)
        if ((*it)->key == key) { if ((*it)->doc) g_api.CloseDocument((*it)->doc); g_open.erase(it); return; }
}
bool textAvailable() { return g_loaded && g_api.TextLoadPage; }
namespace {
void appendUtf8(std::string& s, unsigned int c) {
    if (c < 0x80) s += (char)c;
    else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
    else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 0x3F)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
}
}   // namespace
bool pageWords(const std::string& key, int page, std::vector<Word>& out, std::string& error) {
    out.clear();
    if (!textAvailable()) { error = "PDFium has no text functions"; return false; }
    OpenDoc* d = findOpen(key);
    if (!d) { error = "The document is not open"; return false; }
    if (page < 1 || page > g_api.GetPageCount(d->doc)) { error = "No page " + std::to_string(page); return false; }
    Page pg = g_api.LoadPage(d->doc, page - 1);
    if (!pg) { error = "The page could not be read"; return false; }
    const double pw = g_api.GetPageWidthF(pg), ph = g_api.GetPageHeightF(pg);   // (as it shows)
    void* tp = g_api.TextLoadPage(pg);
    if (!tp || pw <= 1 || ph <= 1) { if (tp) g_api.TextClosePage(tp); g_api.ClosePage(pg); error = "The page's text could not be read"; return false; }
    const int S = 32, W = (int)(pw * S), H = (int)(ph * S);   // (device units fine enough: 1/32 point)
    auto toUv = [&](double x, double y, double& u, double& v) {
        int dx = 0, dy = 0;
        g_api.PageToDevice(pg, 0, 0, W, H, 0, x, y, &dx, &dy);
        u = (double)dx / W; v = (double)dy / H;
    };
    Word w; bool open = false;
    double lastX = 0, lastY = 0, lastSz = 0;
    auto flush = [&]() { if (open && !w.text.empty()) out.push_back(w); w = Word(); open = false; };
    const int n = g_api.TextCountChars(tp);
    for (int i = 0; i < n; ++i) {
        const unsigned int c = g_api.TextGetUnicode(tp, i);
        if (c <= 32 || c == 0xA0 || c == 0x3000 || c == 0xFFFE || c == 0xFFFF) { flush(); continue; }
        double l = 0, r = 0, b = 0, t = 0;
        if (!g_api.TextGetCharBox(tp, i, &l, &r, &b, &t)) continue;
        const double cx = (l + r) * 0.5, cy = (b + t) * 0.5, sz = std::max(r - l, t - b);
        if (open && std::hypot(cx - lastX, cy - lastY) > 1.6 * std::max(sz, lastSz) + 0.5) flush();   // (far from the one before: another word)
        double u0, v0, u1, v1;
        toUv(l, b, u0, v0); toUv(r, t, u1, v1);
        if (!open) { w.u0 = std::min(u0, u1); w.u1 = std::max(u0, u1); w.v0 = std::min(v0, v1); w.v1 = std::max(v0, v1); w.size = 0; open = true; }
        else { w.u0 = std::min({w.u0, u0, u1}); w.u1 = std::max({w.u1, u0, u1}); w.v0 = std::min({w.v0, v0, v1}); w.v1 = std::max({w.v1, v0, v1}); }
        w.size = std::max(w.size, std::min(r - l, t - b) > 0 ? std::max(r - l, t - b) : sz);
        appendUtf8(w.text, c);
        lastX = cx; lastY = cy; lastSz = sz;
    }
    flush();
    g_api.TextClosePage(tp);
    g_api.ClosePage(pg);
    return true;
}
bool pageMarks(const std::string& key, int page, std::vector<Mark>& out, std::string& error) {
    out.clear();
    if (!g_loaded || !g_api.CountObjects || !g_api.PageToDevice) { error = "PDFium has no object functions"; return false; }
    OpenDoc* d = findOpen(key);
    if (!d) { error = "The document is not open"; return false; }
    if (page < 1 || page > g_api.GetPageCount(d->doc)) { error = "No page " + std::to_string(page); return false; }
    Page pg = g_api.LoadPage(d->doc, page - 1);
    if (!pg) { error = "The page could not be read"; return false; }
    const double pw = g_api.GetPageWidthF(pg), ph = g_api.GetPageHeightF(pg);
    const int S = 32, W = (int)(pw * S), H = (int)(ph * S);
    // a path's bounds, in its form's space when inside one: taken to the page by the forms' matrices (m: a b c d e f)
    struct M { double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0; };
    auto mul = [](const M& x, const M& y) {   // x then y
        M r; r.a = x.a * y.a + x.b * y.c; r.b = x.a * y.b + x.b * y.d; r.c = x.c * y.a + x.d * y.c; r.d = x.c * y.b + x.d * y.d;
        r.e = x.e * y.a + x.f * y.c + y.e; r.f = x.e * y.b + x.f * y.d + y.f; return r; };
    int budget = 60000;   // (a page of very many things: enough looked at)
    std::vector<std::pair<double, double>> dots;   // (small dots, in page points: grouped into symbols after)
    std::function<void(void*, const M&, bool, int)> walk = [&](void* obj, const M& toPage, bool nested, int depth) {
        if (--budget < 0 || depth > 6) return;
        const int type = g_api.ObjGetType(obj);
        if (type == 5) {   // a form: its things, through its matrix
            M fm;
            float m6[6];
            if (g_api.ObjGetMatrix && g_api.ObjGetMatrix(obj, m6)) { fm.a = m6[0]; fm.b = m6[1]; fm.c = m6[2]; fm.d = m6[3]; fm.e = m6[4]; fm.f = m6[5]; }
            const M inner = nested ? mul(fm, toPage) : mul(fm, M());
            const int n = g_api.FormCountObjects(obj);
            for (int i = 0; i < n; ++i) if (void* c = g_api.FormGetObject(obj, (unsigned long)i)) walk(c, inner, true, depth + 1);
            return;
        }
        if (type != 2) return;   // (paths only: a symbol; text, pictures, shadings not)
        float l = 0, b = 0, r = 0, t = 0;
        if (!g_api.ObjGetBounds(obj, &l, &b, &r, &t)) return;
        double xs[4] = {l, r, l, r}, ys[4] = {b, b, t, t};
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        for (int k = 0; k < 4; ++k) {
            const double X = nested ? xs[k] * toPage.a + ys[k] * toPage.c + toPage.e : xs[k], Y = nested ? xs[k] * toPage.b + ys[k] * toPage.d + toPage.f : ys[k];
            x0 = std::min(x0, X); x1 = std::max(x1, X); y0 = std::min(y0, Y); y1 = std::max(y1, Y);
        }
        const double wv = x1 - x0, hv = y1 - y0;
        if (std::max(wv, hv) < 1.5 && std::max(wv, hv) >= 0.15) { dots.push_back({(x0 + x1) * 0.5, (y0 + y1) * 0.5}); return; }   // (a dot: an NDB's ring of them)
        if (std::max(wv, hv) < 2 || std::max(wv, hv) > 25 || std::min(wv, hv) < 1.5) return;   // (a symbol's size: not a line, not a shape)
        int dx = 0, dy = 0;
        g_api.PageToDevice(pg, 0, 0, W, H, 0, (x0 + x1) * 0.5, (y0 + y1) * 0.5, &dx, &dy);
        out.push_back({(double)dx / W, (double)dy / H, std::max(wv, hv)});
    };
    const int n = g_api.CountObjects(pg);
    for (int i = 0; i < n && budget > 0; ++i) if (void* o = g_api.GetObject(pg, i)) walk(o, M(), false, 0);
    // dots near one another (within 3 points) a group; six or more of them, 5 to 30 points across, a symbol (an NDB's dotted ring)
    if (!dots.empty() && dots.size() < 40000) {
        std::vector<int> parent(dots.size());
        for (size_t i = 0; i < dots.size(); ++i) parent[i] = (int)i;
        std::function<int(int)> root = [&](int a) { while (parent[(size_t)a] != a) { parent[(size_t)a] = parent[(size_t)parent[(size_t)a]]; a = parent[(size_t)a]; } return a; };
        std::map<std::pair<int, int>, std::vector<int>> grid;   // (3-point cells)
        for (size_t i = 0; i < dots.size(); ++i) grid[{(int)std::floor(dots[i].first / 3), (int)std::floor(dots[i].second / 3)}].push_back((int)i);
        for (size_t i = 0; i < dots.size(); ++i) {
            const int cx = (int)std::floor(dots[i].first / 3), cy = (int)std::floor(dots[i].second / 3);
            for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) {
                const auto it = grid.find({cx + a, cy + b});
                if (it == grid.end()) continue;
                for (int k : it->second) if (k > (int)i && std::hypot(dots[(size_t)k].first - dots[i].first, dots[(size_t)k].second - dots[i].second) <= 3) parent[(size_t)root(k)] = root((int)i);
            }
        }
        std::map<int, std::vector<int>> groups;
        for (size_t i = 0; i < dots.size(); ++i) groups[root((int)i)].push_back((int)i);
        for (const auto& g : groups) {
            if (g.second.size() < 6) continue;
            double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
            for (int k : g.second) { x0 = std::min(x0, dots[(size_t)k].first); x1 = std::max(x1, dots[(size_t)k].first); y0 = std::min(y0, dots[(size_t)k].second); y1 = std::max(y1, dots[(size_t)k].second); }
            const double sz = std::max(x1 - x0, y1 - y0);
            if (sz < 5 || sz > 30) continue;
            int dx = 0, dy = 0;
            g_api.PageToDevice(pg, 0, 0, W, H, 0, (x0 + x1) * 0.5, (y0 + y1) * 0.5, &dx, &dy);
            out.push_back({(double)dx / W, (double)dy / H, sz});
        }
    }
    g_api.ClosePage(pg);
    return true;
}
bool pageShapes(const std::string& key, int page, double minLen, std::vector<Shape>& out, std::string& error) {
    out.clear();
    if (!g_loaded || !g_api.CountObjects || !g_api.PathCountSegments || !g_api.PageToDevice) { error = "PDFium has no path functions"; return false; }
    OpenDoc* d = findOpen(key);
    if (!d) { error = "The document is not open"; return false; }
    if (page < 1 || page > g_api.GetPageCount(d->doc)) { error = "No page " + std::to_string(page); return false; }
    Page pg = g_api.LoadPage(d->doc, page - 1);
    if (!pg) { error = "The page could not be read"; return false; }
    const double pw = g_api.GetPageWidthF(pg), ph = g_api.GetPageHeightF(pg);
    const int S = 32, W = (int)(pw * S), H = (int)(ph * S);
    struct M { double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0; };
    auto mul = [](const M& x, const M& y) {   // x then y
        M r; r.a = x.a * y.a + x.b * y.c; r.b = x.a * y.b + x.b * y.d; r.c = x.c * y.a + x.d * y.c; r.d = x.c * y.b + x.d * y.d;
        r.e = x.e * y.a + x.f * y.c + y.e; r.f = x.e * y.b + x.f * y.d + y.f; return r; };
    auto matOf = [](void* obj) { M m; float m6[6]; if (g_api.ObjGetMatrix(obj, m6)) { m.a = m6[0]; m.b = m6[1]; m.c = m6[2]; m.d = m6[3]; m.e = m6[4]; m.f = m6[5]; } return m; };
    const double minPt = minLen * std::max(pw, ph) * 0.5;
    int budget = 60000;
    std::function<void(void*, const M&, int)> walk = [&](void* obj, const M& toPage, int depth) {
        if (--budget < 0 || depth > 6) return;
        const int type = g_api.ObjGetType(obj);
        if (type == 5) {
            const M inner = mul(matOf(obj), toPage);
            const int n = g_api.FormCountObjects(obj);
            for (int i = 0; i < n; ++i) if (void* c = g_api.FormGetObject(obj, (unsigned long)i)) walk(c, inner, depth + 1);
            return;
        }
        if (type != 2) return;
        float l = 0, b = 0, r = 0, t = 0;   // (its bounds, in its parent's space: a quick look at its size first)
        if (g_api.ObjGetBounds(obj, &l, &b, &r, &t)) {
            const double sx = std::hypot(toPage.a, toPage.b), sy = std::hypot(toPage.c, toPage.d);
            if (std::max((r - l) * sx, (t - b) * sy) < minPt) return;
        }
        const int ns = g_api.PathCountSegments(obj);
        if (ns < 2 || ns > 20000) return;
        int fill = 0, stroke = 0;
        g_api.PathGetDrawMode(obj, &fill, &stroke);
        const M m = mul(matOf(obj), toPage);
        Shape sh; sh.filled = fill != 0;
        if (stroke) { float sw = 0; if (g_api.ObjGetStrokeWidth(obj, &sw)) sh.stroke = sw * std::sqrt(std::fabs(m.a * m.d - m.b * m.c)) / ph; }
        // each piece of the path a shape of its own (one path may draw all the runways)
        Shape cur = sh;
        auto flushPiece = [&]() {   // (a piece long enough: a glyph drawn as a shape, say, left out)
            if (cur.pts.size() >= 2 && out.size() < 5000) {
                double u0 = 1e9, v0 = 1e9, u1 = -1e9, v1 = -1e9;
                for (const auto& p : cur.pts) { u0 = std::min(u0, p.first); u1 = std::max(u1, p.first); v0 = std::min(v0, p.second); v1 = std::max(v1, p.second); }
                if (std::hypot((u1 - u0) * pw / ph, v1 - v0) >= minLen) out.push_back(cur);
            }
            cur.pts.clear();
        };
        for (int i = 0; i < ns; ++i) {
            void* seg = g_api.PathGetSegment(obj, i);
            float x = 0, y = 0;
            if (!seg || !g_api.SegGetPoint(seg, &x, &y)) continue;
            if (g_api.SegGetType(seg) == 2) flushPiece();
            const double X = x * m.a + y * m.c + m.e, Y = x * m.b + y * m.d + m.f;
            int dx = 0, dy = 0;
            g_api.PageToDevice(pg, 0, 0, W, H, 0, X, Y, &dx, &dy);
            cur.pts.push_back({(double)dx / W, (double)dy / H});
        }
        flushPiece();
    };
    const int n = g_api.CountObjects(pg);
    for (int i = 0; i < n && budget > 0; ++i) if (void* o = g_api.GetObject(pg, i)) walk(o, M(), 0);
    g_api.ClosePage(pg);
    return true;
}
void nightColors(Raster& r) {
    // each pixel's brightness L (0-255) becomes 24 + 0.82 (255 - L): white paper a deep grey, black ink a soft white; its colour (each
    // channel's difference from L) kept
    for (size_t i = 0; i + 3 < r.rgba.size(); i += 4) {
        uint8_t* p = &r.rgba[i];
        const int L = (77 * p[0] + 150 * p[1] + 29 * p[2]) >> 8;
        const int nl = 24 + (209 * (255 - L)) / 255;
        for (int k = 0; k < 3; ++k) p[k] = (uint8_t)std::max(0, std::min(255, p[k] - L + nl));
    }
}

}   // namespace pdf
}   // namespace xpt
