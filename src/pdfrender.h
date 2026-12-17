// PDF pages drawn into pictures with PDFium (pdfium.googlesource.com, BSD-3-Clause / Apache-2.0; the builds of
// github.com/bblanchon/pdfium-binaries), loaded at run time from the plugin's platform folder: without it, PDFs still open in the
// browser's viewer, only the tablet's own chart view (the aircraft on the chart, the chart on the map) is missing.
// Not thread-safe: one thread only (ChartFox's worker). No X-Plane or OpenGL calls here.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace xpt {
namespace pdf {

bool load(const std::string& libPath, std::string& error);   // once; true if PDFium is there and has every function used
bool loaded();

struct Raster {
    int w = 0, h = 0;              // pixels
    std::vector<uint8_t> rgba;     // w * h * 4, top row first
    int pages = 0;                 // the document's page count
    int pageTurns = 0;             // the page's own rotation (its /Rotate), in quarter turns clockwise
    double ptW = 0, ptH = 0;       // the page as drawn (turned): in points
};
// page: 1 = the first; turns: quarter turns clockwise on top of the page's own; maxPx: the longer side
bool render(const std::string& data, int page, int turns, int maxPx, Raster& out, std::string& error);

// Documents kept open (the last few, by a key of the caller's): their pages listed once, then drawn one at a time, as wanted
struct PageInfo { double ptW = 0, ptH = 0; int ownTurns = 0; };   // as the page shows (its own rotation counted)
bool open(const std::string& key, const std::string& data, std::vector<PageInfo>& pages, std::string& error);
bool isOpen(const std::string& key);
bool renderOpen(const std::string& key, int page, int turns, int maxPx, Raster& out, std::string& error);
void close(const std::string& key);
// A page's words (an open document's), where they are on it as it shows (its own turn counted): fractions of its width (u, across)
// and height (v, down), and their characters' height in points. For placing a chart by what is written on it.
struct Word { std::string text; double u0 = 0, v0 = 0, u1 = 0, v1 = 0, size = 0; };
bool textAvailable();   // PDFium has its text functions (an old one might not)
bool pageWords(const std::string& key, int page, std::vector<Word>& out, std::string& error);
// A page's small drawn shapes (fix and navaid symbols, say: 2 to 25 points across, not words), their middles as fractions of the page as
// it shows, and their size in points. For snapping a fix's name to its symbol.
struct Mark { double u = 0, v = 0, size = 0; };
bool pageMarks(const std::string& key, int page, std::vector<Mark>& out, std::string& error);
// A page's long drawn shapes (a diagram's runways, say: filled or thick, at least `minLen` of the page's height long), each as its
// points (the path's corners and ends, on the page as it shows: fractions of its width and height), filled or not, and its line's
// width as a fraction of the page's height (0: not stroked).
struct Shape { std::vector<std::pair<double, double>> pts; bool filled = false; double stroke = 0; };
bool pageShapes(const std::string& key, int page, double minLen, std::vector<Shape>& out, std::string& error);
// Night colours: the page's brightness turned over (paper dark, ink light), its colours kept (a magenta line stays magenta)
void nightColors(Raster& r);

}   // namespace pdf
}   // namespace xpt
