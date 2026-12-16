#include "pdfrender.h"

#include <algorithm>
#include <cmath>
#include <cstring>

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

}   // namespace pdf
}   // namespace xpt
