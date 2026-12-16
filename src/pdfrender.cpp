#include "pdfrender.h"

#include <algorithm>
#include <cmath>
#include <cstring>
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
