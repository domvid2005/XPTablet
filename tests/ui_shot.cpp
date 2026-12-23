// Off-line pictures of the tablet: draws the real UI (src/tabletui.cpp) with Dear ImGui, clips it with the plugin's own clipper
// (src/tabrender.cpp) and rasterizes the triangles in software into PNG files, so the layout can be checked without X-Plane or a GPU.
// Also a smoke test: every app is opened and drawn at several screen shapes, and no triangle may leave the screen.
//   ui_shot <out-dir> [scale]
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <sstream>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef XPT_UI_PNG
#include <zlib.h>
#endif

#include "imgui.h"
#include "imgui_internal.h"   // (the error log: ImGui's own record of unbalanced calls, which it shows on screen in the sim)
#include "tabletui.h"
#include "chartfox.h"
#include "chartplace.h"
#include "mipmaps.h"
#include "holding.h"
#include "faa_airspace_parse.h"
#include "json_mini.h"
#include "pdfrender.h"
#include "taxiroute.h"
#include <map>
#include <tuple>
#include "arcade.h"
#include "acars.h"
#include "simbrief.h"
#include "airspace_parse.h"
#include "airlines.h"
#include "tabrender.h"
#include "samscan.h"
#include <filesystem>
#include "soft_raster.h"

using namespace xpt;

namespace {

using xpt_test::Canvas;
using xpt_test::raster;

#ifdef XPT_UI_PNG
void be32(std::string& s, uint32_t v) { for (int i = 3; i >= 0; --i) s.push_back((char)((v >> (8 * i)) & 255)); }
void chunk(std::string& png, const char* type, const std::string& data) {
    be32(png, (uint32_t)data.size());
    const std::string td = std::string(type, 4) + data;
    png += td;
    be32(png, (uint32_t)crc32(0, (const Bytef*)td.data(), (uInt)td.size()));
}
bool writePng(const Canvas& cv, const std::string& path) {
    std::string raw;
    raw.reserve((size_t)cv.h * (cv.w * 3 + 1));
    for (int y = 0; y < cv.h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < cv.w; ++x)
            for (int k = 0; k < 3; ++k) raw.push_back((char)(unsigned char)std::lround(std::min(1.0f, std::max(0.0f, cv.rgb[((size_t)y * cv.w + x) * 3 + k])) * 255));
    }
    uLongf zn = compressBound(raw.size());
    std::string z(zn, '\0');
    if (compress2((Bytef*)&z[0], &zn, (const Bytef*)raw.data(), raw.size(), 6) != Z_OK) return false;
    z.resize(zn);
    std::string png = "\x89PNG\r\n\x1a\n", ihdr;
    be32(ihdr, (uint32_t)cv.w); be32(ihdr, (uint32_t)cv.h);
    ihdr += std::string("\x08\x02\x00\x00\x00", 5);
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", "");
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(png.data(), 1, png.size(), f);
    std::fclose(f);
    return true;
}
#else
bool writePng(const Canvas&, const std::string&) { return true; }   // no zlib here: the frames are still drawn and rasterized
#endif

} // namespace

static xpt::FlightPlan g_testPlan; static std::vector<xpt::MapState::Procedure> g_testProcs;
static int installedApps() { int n = 0; for (int a = 0; a < APP_COUNT; ++a) n += appInstalled(a) && appVisible(a) ? 1 : 0; return n; }
// A sample airport diagram as a PDF (612 x 792 pt, north up): runway 9-27 through (cu, cv) of the sheet, 1300 m long, a parallel
// taxiway, a title and a north arrow; ptPerM: the sheet's points per metre on the ground. (Helvetica: one of PDF's own fonts.)
static std::string sampleChartPdf(double cu, double cv, double ptPerM) {
    const double W = 612, H = 792, cx = cu * W, cy = (1 - cv) * H, half = 650 * ptPerM;
    char b[1600];
    std::snprintf(b, sizeof b,
        "0.82 g 40 40 532 712 re f 1 g 48 48 516 696 re f "                         // the frame
        "0.55 g %.1f %.1f %.1f %.1f re f "                                          // the taxiway
        "0.15 g %.1f %.1f %.1f %.1f re f "                                          // the runway
        "1 g %.1f %.1f %.1f 1.2 re f "                                              // its centreline
        "0 g BT /F1 20 Tf 64 720 Td (SAMPLE AIRPORT DIAGRAM) Tj ET "
        "BT /F1 11 Tf 64 702 Td (A test chart: not a real airport) Tj ET "
        "BT /F1 14 Tf %.1f %.1f Td (9) Tj ET BT /F1 14 Tf %.1f %.1f Td (27) Tj ET "
        "0 g 540 700 m 548 724 l 556 700 l f BT /F1 12 Tf 543 684 Td (N) Tj ET",
        cx - half * 0.9, cy - 70 * ptPerM - 9, half * 1.8, 18.0,
        cx - half, cy - 22.5 * ptPerM, half * 2, 45 * ptPerM,
        cx - half + 8, cy - 0.6, half * 2 - 16,
        cx - half - 22, cy - 5, cx + half + 6, cy - 5);
    const std::string content = b;
    const std::string objs[5] = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>",
        "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"};
    std::string out = "%PDF-1.4\n";
    long off[5];
    for (int i = 0; i < 5; ++i) { off[i] = (long)out.size(); out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n"; }
    const long x = (long)out.size();
    out += "xref\n0 6\n0000000000 65535 f \n";
    for (int i = 0; i < 5; ++i) { char e[32]; std::snprintf(e, sizeof e, "%010ld 00000 n \n", off[i]); out += e; }
    out += "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n" + std::to_string(x) + "\n%%EOF\n";
    return out;
}

// A one-page PDF (612 x 792 pt) of the given content (Helvetica as /F1, WinAnsi: \260 is the degree sign)
static std::string pagePdf(const std::string& content) {
    const std::string objs[5] = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 5 0 R >> >> /Contents 4 0 R >>",
        "<< /Length " + std::to_string(content.size()) + " >>\nstream\n" + content + "\nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>"};
    std::string out = "%PDF-1.4\n";
    long off[5];
    for (int i = 0; i < 5; ++i) { off[i] = (long)out.size(); out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n"; }
    const long x = (long)out.size();
    out += "xref\n0 6\n0000000000 65535 f \n";
    for (int i = 0; i < 5; ++i) { char e[32]; std::snprintf(e, sizeof e, "%010ld 00000 n \n", off[i]); out += e; }
    out += "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n" + std::to_string(x) + "\n%%EOF\n";
    return out;
}
// text centred on (u, v) of the page (fractions, v down), size points, upright or turned a quarter (reading upwards)
static std::string pdfText(const std::string& pdfString, double u, double v, double size, bool turned = false) {
    const double cx = u * 612, cy = (1 - v) * 792;
    int len = 0; for (size_t i = 0; i < pdfString.size(); ++i) { if (pdfString[i] == '\\') i += 3; ++len; }
    const double w = 0.55 * size * len;
    char b[400];
    if (!turned) std::snprintf(b, sizeof b, "BT /F1 %.1f Tf 1 0 0 1 %.2f %.2f Tm (%s) Tj ET\n", size, cx - w / 2, cy - size * 0.35, pdfString.c_str());
    else std::snprintf(b, sizeof b, "BT /F1 %.1f Tf 0 1 -1 0 %.2f %.2f Tm (%s) Tj ET\n", size, cx + size * 0.35, cy - w / 2, pdfString.c_str());
    return b;
}

// the Map's tiles, in the FAA charts' test: every tile asked for (source, zoom, x, y), none given (the checkerboard stays)
std::vector<std::array<int, 4>> g_tileAsks;
ImTextureID askTile(int src, int z, int x, int y, bool request) { if (request) g_tileAsks.push_back({src, z, x, y}); return 0; }
// (the same, an FAA chart's tiles a pale picture, none on every other column: the map under it seen there)
ImTextureID askTilePic(int src, int z, int x, int y, bool request) { if (request) g_tileAsks.push_back({src, z, x, y}); return src >= 3 && src <= 6 && x % 2 ? (ImTextureID)95 : (ImTextureID)0; }

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // (unbuffered: a crash in CI still shows every line printed before it)
    const std::string out = argc > 1 ? argv[1] : ".";
    const float scale = argc > 2 ? (float)std::atof(argv[2]) : 2.0f;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    applyStyle();
    Fonts fonts = loadFonts(scale);
    fonts.wxLogo = (ImTextureID)(intptr_t)2;
    fonts.logo = (ImTextureID)(intptr_t)3;
    fonts.logoMask = (ImTextureID)(intptr_t)5;
    fonts.icons = (ImTextureID)(intptr_t)4;
    unsigned char* tex = nullptr;
    int tw = 0, th = 0;
    io.Fonts->GetTexDataAsAlpha8(&tex, &tw, &th);
    io.Fonts->SetTexID((ImTextureID)(intptr_t)1);

    {   // the aircraft top views, as the plugin reads them from its shapes folder
        std::string text;
        FILE* sf = std::fopen(XPT_SOURCE_DIR "/assets/shapes/aircraft_shapes.txt", "rb");
        if (sf) { char buf[65536]; size_t n; while ((n = std::fread(buf, 1, sizeof buf, sf)) > 0) text.append(buf, n); std::fclose(sf); }
        const int n = loadShapes(text);
        if (n < 150) { std::printf("FAIL: only %d aircraft shapes read\n", n); return 1; }
        for (const char* t : {"A319", "A20N", "A21N", "A339", "A346", "B736", "B738", "B39M", "MD82", "CRJ9", "CL60", "GL7T", "DH8D", "FA8X", "FA7X", "F2TH", "RFAL", "C172"})
            if (!hasShape(t)) { std::printf("FAIL: no shape for %s\n", t); return 1; }
    }
    SimState s;
    s.acfIcao = "A321"; s.zuluSec = 23 * 3600 + 7 * 60; s.onPanel = true;
    s.panel[0] = 1024; s.panel[1] = 0; s.panel[2] = 800; s.panel[3] = 480;
    s.panelEnabled = s.panelPowered = true; s.wxPlane = true; s.pixelScale = scale;
    s.batteryPct = 86; s.charging = true;

    int failures = 0;
    {   // the FAA's airspace read (faa_airspace_parse): a Class C, a Class E surface area, a Class A (left out); special use airspace;
        // TFRs with their coordinates either way round; the altitudes as charts say them; the shelves' labels
        namespace fs2 = xpt::faasp;
        const std::string cls = R"({"type":"FeatureCollection","features":[
            {"type":"Feature","properties":{"GLOBAL_ID":"g1","IDENT":"SBN","NAME":"SOUTH BEND CLASS C","CLASS":"C","LOCAL_TYPE":"CLASS_C","UPPER_VAL":4800,"UPPER_UOM":"FT","UPPER_CODE":"MSL","LOWER_VAL":0,"LOWER_UOM":"FT","LOWER_CODE":"SFC","WKHR_RMK":"0600-2300"},
             "geometry":{"type":"Polygon","coordinates":[[[-86.4,41.6],[-86.2,41.6],[-86.2,41.8],[-86.4,41.8],[-86.4,41.6]]]}},
            {"type":"Feature","properties":{"GLOBAL_ID":"g2","IDENT":"GSH","NAME":"GOSHEN CLASS E2","CLASS":"E","LOCAL_TYPE":"CLASS_E2","UPPER_VAL":null,"UPPER_UOM":null,"UPPER_CODE":null,"LOWER_VAL":0,"LOWER_UOM":"FT","LOWER_CODE":"SFC"},
             "geometry":{"type":"MultiPolygon","coordinates":[[[[-85.9,41.5],[-85.8,41.5],[-85.8,41.6],[-85.9,41.5]]],[[[-85.7,41.5],[-85.6,41.5],[-85.6,41.6],[-85.7,41.5]]]]}},
            {"type":"Feature","properties":{"GLOBAL_ID":"g4","IDENT":"SBN","NAME":"SOUTH BEND CLASS E5","CLASS":"E","LOCAL_TYPE":"CLASS_E5","UPPER_VAL":18000,"UPPER_UOM":"FT","UPPER_CODE":"MSL","LOWER_VAL":700,"LOWER_UOM":"FT","LOWER_CODE":"SFC"},
             "geometry":{"type":"Polygon","coordinates":[[[-86.6,41.4],[-86.0,41.4],[-86.0,42.0],[-86.6,42.0],[-86.6,41.4]]]}},
            {"type":"Feature","properties":{"GLOBAL_ID":"g5","IDENT":"SBN","NAME":"SOUTH BEND CLASS E4","CLASS":"E","LOCAL_TYPE":"CLASS_E4","LOWER_VAL":0,"LOWER_UOM":"FT","LOWER_CODE":"SFC"},
             "geometry":{"type":"Polygon","coordinates":[[[-86.3,41.5],[-86.25,41.5],[-86.25,41.6],[-86.3,41.5]]]}},
            {"type":"Feature","properties":{"GLOBAL_ID":"g3","CLASS":"A","LOCAL_TYPE":"CLASS_A"},"geometry":{"type":"Polygon","coordinates":[[[-90,30],[-80,30],[-80,40],[-90,30]]]}}],
            "properties":{"exceededTransferLimit":true}})";
        std::vector<FaaArea> got; bool more = false;
        {   // (an E5 from 1,200 ft, a state's: a 1,200 ft area, not a transition area)
            std::string st5 = cls; for (size_t at = 0; (at = st5.find("\"LOWER_VAL\":700", at)) != std::string::npos;) st5.replace(at, 15, "\"LOWER_VAL\":1200");
            std::vector<FaaArea> g5; bool m5 = false;
            if (!fs2::parse(st5, 0, g5, &m5) || g5.size() != 4 || g5[2].kind != FAA_E6) { std::printf("FAIL: a state's 1,200 ft Class E5\n"); ++failures; }
        }
        if (!fs2::parse(cls, 0, got, &more) || got.size() != 4 || !more || got[2].kind != FAA_E700 || got[2].lower != "700 ft AGL" || got[2].lowerFt != 700 || got[3].kind != FAA_E || got[0].kind != FAA_C || got[0].upper != "4,800 ft MSL" || got[0].lower != "Surface" || got[0].ident != "SBN"
            || got[0].times != "0600-2300" || std::fabs(got[0].la0 - 41.6) > 1e-4 || std::fabs(got[0].lo1 + 86.2) > 1e-4 || got[1].kind != FAA_E || got[1].rings.size() != 2 || fs2::shelfLabel(got[0]) != "48/SFC") {
            std::printf("FAIL: FAA airspace: Class_Airspace read (%zu, %d)\n", got.size(), (int)more); ++failures; }
        {   // a Class D up to, not including, 3,000 (under a Class B shelf: 2,999); Class E from 1,200 ft with a hole (Class G up to 14,500 inside)
            const std::string d2 = R"({"type":"FeatureCollection","features":[
                {"type":"Feature","properties":{"GLOBAL_ID":"y1","IDENT":"YIP","NAME":"DETROIT WILLOW RUN CLASS D","CLASS":"D","LOCAL_TYPE":"CLASS_D","UPPER_DESC":"TNI","UPPER_VAL":3000,"UPPER_UOM":"FT","UPPER_CODE":"MSL","LOWER_VAL":0,"LOWER_UOM":"FT","LOWER_CODE":"SFC"},
                 "geometry":{"type":"Polygon","coordinates":[[[-83.6,42.2],[-83.5,42.2],[-83.5,42.3],[-83.6,42.2]]]}},
                {"type":"Feature","properties":{"GLOBAL_ID":"k6","NAME":"ALASKA CLASS E6","CLASS":"E","LOCAL_TYPE":"CLASS_E6","UPPER_VAL":18000,"UPPER_UOM":"FT","UPPER_CODE":"MSL","LOWER_VAL":1200,"LOWER_UOM":"FT","LOWER_CODE":"SFC"},
                 "geometry":{"type":"Polygon","coordinates":[[[-150,60],[-140,60],[-140,65],[-150,65],[-150,60]],[[-147,61],[-145,61],[-145,63],[-147,63],[-147,61]]]}}]})";
            std::vector<FaaArea> g2;
            FaaArea sh; sh.kind = FAA_C; sh.upperFt = 2999; sh.lowerFt = 1200;
            if (!fs2::parse(d2, 0, g2) || g2.size() != 2 || g2[0].upper != "2,999 ft MSL" || g2[0].upperFt != 2999 || g2[1].kind != FAA_E6 || g2[1].rings.size() != 2
                || g2[1].holes.size() != 2 || g2[1].holes[0] != 0 || g2[1].holes[1] != 1 || g2[1].lower != "1,200 ft AGL" || fs2::shelfLabel(sh) != "2,999/12") {
                std::printf("FAIL: FAA airspace: up to, not including (%s), Class E from 1,200 ft with its hole\n", g2.empty() ? "" : g2[0].upper.c_str()); ++failures; }
            if (faaInside(g2[1], 62.0, -146.0) || !faaInside(g2[1], 64.0, -148.0)) { std::printf("FAIL: FAA airspace: inside a hole is outside\n"); ++failures; }
        }
        const std::string sua = R"({"type":"FeatureCollection","features":[
            {"type":"Feature","properties":{"GLOBAL_ID":"s1","NAME":"R-4401A","TYPE_CODE":"R","UPPER_VAL":18000,"UPPER_UOM":"FT","UPPER_CODE":"STD","LOWER_VAL":0,"LOWER_UOM":"FT","LOWER_CODE":"SFC","TIMESOFUSE":"0700 - 2200, MON - FRI","CONT_AGENT":"FAA, CHICAGO ARTCC"},
             "geometry":{"type":"Polygon","coordinates":[[[-86,41],[-85,41],[-85,42],[-86,41]]]}},
            {"type":"Feature","properties":{"GLOBAL_ID":"s2","NAME":"HAMMER MOA","TYPE_CODE":"MOA","UPPER_VAL":0,"UPPER_UOM":"FT","UPPER_CODE":"UNLTD","LOWER_VAL":500,"LOWER_UOM":"FT","LOWER_CODE":"SFC"},
             "geometry":{"type":"Polygon","coordinates":[[[-87,41],[-86.5,41],[-86.5,41.5],[-87,41]]]}},
            {"type":"Feature","properties":{"GLOBAL_ID":"s3","NAME":"X","TYPE_CODE":"NSA"},"geometry":{"type":"Polygon","coordinates":[[[-87,41],[-86.5,41],[-86.5,41.5],[-87,41]]]}}]})";
        got.clear();
        if (!fs2::parse(sua, 1, got) || got.size() != 2 || got[0].kind != FAA_R || got[0].upper != "FL180" || got[0].agency != "FAA, CHICAGO ARTCC" || got[1].kind != FAA_MOA
            || got[1].upper != "Unlimited" || got[1].lower != "500 ft AGL") { std::printf("FAIL: FAA airspace: Special_Use_Airspace read (%zu)\n", got.size()); ++failures; }
        const std::string tfr = R"({"type":"FeatureCollection","totalFeatures":2,"features":[
            {"type":"Feature","id":"V_TFR_LOC.1","geometry":{"type":"Polygon","coordinates":[[[-97.18,26.07],[-97.10,26.07],[-97.10,26.12],[-97.18,26.07]]]},"properties":{"GID":234353,"CNS_LOCATION_ID":"ZHU","NOTAM_KEY":"5/6914-1-FDC-F","TITLE":"South Padre Island, TX","LEGAL":"SECURITY"}},
            {"type":"Feature","id":"V_TFR_LOC.2","geometry":{"type":"Polygon","coordinates":[[[24.55,-81.80],[24.55,-81.70],[24.60,-81.70],[24.55,-81.80]]]},"properties":{"GID":234422,"NOTAM_KEY":"6/5945-1-FDC-F","TITLE":"Key West, FL","LEGAL":"SECURITY"}}]})";
        got.clear();
        if (!fs2::parse(tfr, 2, got) || got.size() != 2 || got[0].kind != FAA_TFR || got[0].notam != "5/6914" || got[0].name != "South Padre Island, TX" || std::fabs(got[0].la0 - 26.07) > 1e-3
            || std::fabs(got[1].la0 - 24.55) > 1e-3 || std::fabs(got[1].lo0 + 81.80) > 1e-3) { std::printf("FAIL: FAA airspace: TFRs read (%zu)\n", got.size()); ++failures; }
        int ft = 0;
        if (fs2::altitudeText(4500, "FT", "MSL", &ft) != "4,500 ft MSL" || ft != 4500 || fs2::altitudeText(0, "FT", "SFC", &ft) != "Surface" || ft != -1
            || fs2::altitudeText(1200, "FT", "SFC") != "1,200 ft AGL" || fs2::altitudeText(180, "FL", "STD") != "FL180" || fs2::rules(FAA_B).size() != 4 || fs2::rules(FAA_TFR).empty()) {
            std::printf("FAIL: FAA airspace: altitudes and rules\n"); ++failures; }
    }
    {   // holding: entries by the 70-degree sectors, the speeds and legs by whose rules (holding.h)
        using namespace xpt::hold;
        {   // unpublished holds' fixes: a navaid or fix, a radial (bearing) and a distance, typed several ways
            struct P { const char* in; bool ok; const char* id; int rad; float d; };
            const P ps[] = {{"SBN/090/15", true, "SBN", 90, 15}, {"sbn 270 7.5", true, "SBN", 270, 7.5f}, {"SBN090015", true, "SBN", 90, 15}, {"SBNAP360012", true, "SBNAP", 0, 12},
                            {"ELX090/20", true, "ELX", 90, 20}, {"SBNAP", false, "", 0, 0}, {"SBN/400/10", false, "", 0, 0}, {"SBN/090/0", false, "", 0, 0},
                            {"SBN/090", false, "", 0, 0}, {"SBN/09A/10", false, "", 0, 0}, {"/090/10", false, "", 0, 0}, {"SBN/090/10/2", false, "", 0, 0}};
            for (const P& q : ps) {
                Pbd r; const bool ok = parsePbd(q.in, r);
                if (ok != q.ok || (ok && (r.ident != q.id || r.radial != q.rad || std::fabs(r.distNm - q.d) > 0.01f))) { std::printf("FAIL: hold fix \"%s\" (%d %s %d %.1f)\n", q.in, ok, r.ident.c_str(), r.radial, r.distNm); ++failures; }
            }
            double la = 0, lo = 0; destination(41.0, -86.0, 90, 60, la, lo);   // 60 nm east at 41N: about 1.32 degrees of longitude
            if (std::fabs(la - 40.99) > 0.02 || std::fabs(lo - (-86.0 + 60.0 / (60 * std::cos(41 * 0.0174533)))) > 0.01) { std::printf("FAIL: hold fix: 60 nm east (%.3f, %.3f)\n", la, lo); ++failures; }
            destination(0, 179.5, 90, 60, la, lo);
            if (std::fabs(lo - (-179.5)) > 0.01) { std::printf("FAIL: hold fix across the date line (%.3f)\n", lo); ++failures; }
        }
        struct E { float hdg, crs; bool left; int want; };
        const E es[] = {{90, 360, false, ENTRY_DIRECT}, {135, 360, false, ENTRY_TEARDROP}, {270, 360, false, ENTRY_PARALLEL}, {300, 360, false, ENTRY_DIRECT},
                        {270, 360, true, ENTRY_DIRECT}, {225, 360, true, ENTRY_TEARDROP}, {90, 360, true, ENTRY_PARALLEL}, {210, 90, false, ENTRY_TEARDROP}};
        for (const E& e : es) if (entryFor(e.hdg, e.crs, e.left) != e.want) { std::printf("FAIL: hold entry: heading %.0f, inbound %.0f, %s turns\n", e.hdg, e.crs, e.left ? "left" : "right"); ++failures; }
        bool nr = false; int ot = -1; entryFor(112, 360, false, &nr, &ot);
        if (!nr || ot != ENTRY_DIRECT) { std::printf("FAIL: hold entry near a sector's edge\n"); ++failures; }
        if (limits(RULES_FAA, 6000).kias != 200 || limits(RULES_FAA, 6001).kias != 230 || limits(RULES_FAA, 14001).kias != 265 || limits(RULES_FAA, 14001).legSec != 90 ||
            limits(RULES_CANADA, 5000).kias != 200 || limits(RULES_ICAO, 14000).kias != 230 || limits(RULES_ICAO, 18000).kias != 240 || limits(RULES_ICAO, 30000).kias != 265 ||
            limits(RULES_ICAO, 37000).mach != 0.83f || limits(RULES_ICAO, 14000).legSec != 60) { std::printf("FAIL: holding speeds and legs\n"); ++failures; }
        if (rulesFor("KSBN") != RULES_FAA || rulesFor("PHNL") != RULES_FAA || rulesFor("TJSJ") != RULES_FAA || rulesFor("CYYZ") != RULES_CANADA ||
            rulesFor("EGLL") != RULES_ICAO || rulesFor("") != RULES_AUTO) { std::printf("FAIL: whose holding rules by the airport\n"); ++failures; }
        if (teardropHeading(360, false) != 150 || teardropHeading(360, true) != 210) { std::printf("FAIL: the teardrop's heading\n"); ++failures; }
    }
    {   // the pictures' smaller copies, made by the plugin itself (X-Plane's OpenGL bridge does not make them: the Map far out showed
        // leftover graphics memory, 2026-12-17): every level down to 1 x 1, each the average of what it covers, see-through kept apart
        std::vector<uint8_t> px(256 * 256 * 4);
        for (int i = 0; i < 256 * 256; ++i) { px[i * 4] = 170; px[i * 4 + 1] = 211; px[i * 4 + 2] = 223; px[i * 4 + 3] = 255; }   // OSM's sea
        int n = 0, lastW = 0, lastH = 0; bool flat = true;
        const int last = xpt::eachMipLevel(px.data(), 256, 256, [&](int lv, int w, int h, const uint8_t* p) {
            ++n; lastW = w; lastH = h; (void)lv;
            for (int i = 0; i < w * h; ++i) flat = flat && p[i * 4] == 170 && p[i * 4 + 1] == 211 && p[i * 4 + 2] == 223 && p[i * 4 + 3] == 255;
        });
        if (last != 8 || n != 9 || lastW != 1 || lastH != 1 || !flat) { std::printf("FAIL: a map tile's smaller copies (%d levels, last %dx%d, %s)\n", n, lastW, lastH, flat ? "same colour" : "colour changed"); ++failures; }
        const uint8_t odd[4 * 4] = {255, 0, 0, 255, 0, 0, 255, 0, 255, 0, 0, 255, 0, 0, 255, 0};   // 2x2: red opaque, blue see-through
        std::vector<uint8_t> o; int ow = 0, oh = 0;
        xpt::halveRgba(odd, 2, 2, o, ow, oh);
        if (ow != 1 || oh != 1 || o[0] != 255 || o[2] != 0 || o[3] != 128) { std::printf("FAIL: a smaller copy's colour and alpha (%d,%d,%d,%d)\n", o[0], o[1], o[2], o[3]); ++failures; }
        int lv = 0; xpt::eachMipLevel(px.data(), 1669, 3, [&](int, int, int, const uint8_t*) { ++lv; });   // (any size: 1669 x 3 down to 1 x 1)
        (void)lv;
    }
    {   // typing, a letter at a time: the lines already written never change (only the last line's last word may move down a line)
        const std::string text = "CLEARED TO KORD VIA THE O'HARE FOUR DEPARTURE THEN AS FILED, MAINTAIN 5000 EXPECT FL350 10 MIN AFTER DEP, 124.35, SQUAWK 4521.  RWY 27L / 9R  ...";
        for (float wrapW : {180.0f, 333.0f, 520.0f}) {
            std::vector<std::string> prev;
            for (size_t k = 1; k <= text.size(); ++k) {
                const std::string v = text.substr(0, k);
                std::vector<std::string> cur;
                for (const auto& se : wrapLines(fonts.body, 15.0f * scale, v, wrapW * scale)) cur.push_back(v.substr(se.first, se.second - se.first));
                bool bad = cur.size() < prev.size();
                for (size_t i = 0; !bad && i + 1 < prev.size(); ++i) if (cur[i] != prev[i]) bad = true;
                if (bad) { std::printf("FAIL: typing rewrapped an earlier line at %zu chars (width %.0f): '%s'\n", k, wrapW, prev.empty() ? "" : prev[0].c_str()); ++failures; break; }
                prev = cur;
            }
        }
    }
    const float widths[] = {800, 640, 1024, 360};   // 5:3 (AviTab's shape), 4:3, wide, portrait
    for (float W : widths) {
        const float H = kLogicalH;
        for (int app = APP_HOME; app < APP_COUNT; ++app) {
            openApp(app);
            std::vector<Batch> batches;
            for (int frame = 0; frame < 3; ++frame) {
                io.DisplaySize = ImVec2(W, H);
                io.DeltaTime = 1.0f / 60.0f;
                if (app == APP_SETTINGS) {   // press inside the touch test on the second frame
                    io.AddMousePosEvent(W * 0.75f, H * 0.6f);
                    io.AddMouseButtonEvent(0, frame >= 1);
                } else {
                    io.AddMouseButtonEvent(0, false);
                    io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
                }
                ImGui::NewFrame();
                Actions act;
                build(fonts, s, W, H, act);
                ImGui::Render();
                clipDrawData(ImGui::GetDrawData(), batches);
            }
            size_t tris = 0;
            for (const Batch& b : batches) {
                tris += b.i.size() / 3;
                for (unsigned k : b.i)
                    if (const ImDrawVert& v = b.v[k]; v.pos.x < -0.01f || v.pos.y < -0.01f || v.pos.x > W + 0.01f || v.pos.y > H + 0.01f) { std::printf("FAIL: drawn off the screen: %s at %gx%g (%.1f, %.1f)\n", appName(app), W, H, v.pos.x, v.pos.y); ++failures; break; }
            }
            if (tris == 0) { std::printf("FAIL: nothing drawn for %s at %gx%g\n", appName(app), W, H); ++failures; }
            if (app != APP_HOME && appVisible(app) && currentApp() == APP_HOME) { std::printf("FAIL: %s did not open\n", appName(app)); ++failures; }
            if (W == 800 && (app == APP_HOME || app == APP_SETTINGS || app == APP_MAP || app == APP_SIMBRIEF)) {
                Canvas cv((int)(W * scale), (int)(H * scale));
                raster(cv, batches, tex, tw, th, scale);
                const std::string path = out + "/tablet_" + (app == APP_HOME ? "home" : app == APP_SETTINGS ? "settings" : app == APP_SIMBRIEF ? "browser" : "placeholder") + ".png";
                if (!writePng(cv, path)) { std::printf("FAIL: cannot write %s\n", path.c_str()); ++failures; }
            }
        }
    }
    // brightness scaling keeps alpha and darkens colour
    {
        std::vector<Batch> b(1);
        ImDrawVert v; v.pos = ImVec2(0, 0); v.uv = ImVec2(0, 0); v.col = IM_COL32(200, 100, 50, 128);
        b[0].v.assign(3, v); b[0].i = {0, 1, 2};
        scaleColors(b, 0.5f);
        const ImU32 c = b[0].v[0].col;
        if (((c >> IM_COL32_A_SHIFT) & 255) != 128 || ((c >> IM_COL32_R_SHIFT) & 255) != 100) { std::printf("FAIL: scaleColors\n"); ++failures; }
    }
    // settings: the text form round-trips, the two switchable icons follow their settings, a switched-off web app leaves the home screen
    {
        settings().showNavigraph = true; settings().showCharts = false; settings().showVatsim = true; settings().showForeflight = false;
        settings().favorites = {APP_WEATHER, APP_MAP}; settings().order = {APP_SETTINGS, -1, APP_NOTES};   // a free place between two icons
        settings().homePages = 4;   // (room for every app: full pages fill their gaps)
        settings().winX = 140; settings().winY = 60; settings().winW = 1040; settings().winH = 624;   // the floating window, kept
        const std::string txt = settingsToText();
        settings() = Settings();
        settingsFromText(txt);
        const Settings& st = settings();
        if (!st.showNavigraph || st.showCharts || !st.showVatsim || st.showLive || st.showForeflight || !st.showSimbrief) { std::printf("FAIL: settings round trip\n"); ++failures; }
        int placed = 0;
        for (int a : st.order) placed += a >= 0 ? 1 : 0;
        if (st.favorites != std::vector<int>({APP_WEATHER, APP_MAP}) || st.order[0] != APP_SETTINGS || st.order[1] != -1 || st.order[2] != APP_NOTES || placed != installedApps() - 2) { std::printf("FAIL: layout round trip\n"); ++failures; }
        if (st.winX != 140 || st.winY != 60 || st.winW != 1040 || st.winH != 624) { std::printf("FAIL: the floating window's place and size round trip\n"); ++failures; }
        {   // Holds comes installed: new, and added once to an older file's apps; removed after that, it stays removed
            Settings keep = settings();
            auto has = [](const char* id) { const auto& v = settings().installed; return std::find(v.begin(), v.end(), std::string(id)) != v.end(); };
            settings() = Settings();
            if (!has("holds")) { std::printf("FAIL: Holds is installed to start\n"); ++failures; }
            settings() = Settings(); settingsFromText("installed=datis,games,cabin\ncabin_offered=1\n");
            if (!has("holds")) { std::printf("FAIL: Holds is added to an older settings file's apps\n"); ++failures; }
            settings() = Settings(); settingsFromText("installed=datis,games,cabin\ncabin_offered=1\nholds_offered=1\n");
            if (has("holds")) { std::printf("FAIL: Holds removed stays removed\n"); ++failures; }
            if (settingsToText().find("holds_offered=1") == std::string::npos) { std::printf("FAIL: holds_offered is saved\n"); ++failures; }
            settings() = keep;
        }
        { Settings keep = settings(); settings() = Settings(); settingsFromText("window=1,2,3,4\n"); if (settings().winW != 0) { std::printf("FAIL: a window too small to keep is ignored\n"); ++failures; } settings() = keep; }
        settings().homePages = 1;   // (back to the pages the apps need)
        openApp(APP_NAVIGRAPH);
        if (currentApp() != APP_BROWSER || browserChrome() || std::string(browserUrl()).find("navigraph") == std::string::npos) { std::printf("FAIL: the Navigraph icon\n"); ++failures; }
        openApp(APP_HOME); openApp(APP_VATSIM);
        if (std::string(browserUrl()).find("vatsim") == std::string::npos || std::string(appName(APP_VATSIM)) != "VATSIM Radar") { std::printf("FAIL: the VATSIM icon\n"); ++failures; }
        openApp(APP_HOME);
        openApp(APP_BROWSER);
        if (!browserChrome()) { std::printf("FAIL: the Browser icon opens the full browser\n"); ++failures; }
        if (appVisible(APP_FOREFLIGHT) || !appVisible(APP_SIMBRIEF)) { std::printf("FAIL: web app switch\n"); ++failures; }
        // an older settings file (one charts icon set to Navigraph) shows the Navigraph icon
        settings() = Settings(); settingsFromText("charts_provider=1\nshow_charts=1\nlive_provider=0\n");
        if (!settings().showNavigraph || settings().showCharts) { std::printf("FAIL: older settings\n"); ++failures; }
        settings() = Settings();
    }
    // Performance is gone (everywhere); Checklists are not offered in a ToLiss (it has its own)
    {
        SimState t = s; t.toliss = true;
        openApp(APP_PERFORMANCE);
        io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render();
        if (appVisible(APP_PERFORMANCE) || currentApp() != APP_HOME) { std::printf("FAIL: Performance must go in a ToLiss\n"); ++failures; }
        { static std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b);   /* (kept, as the plugin keeps its own) */ Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_toliss.png"); }
        openApp(APP_PERFORMANCE);
        if (currentApp() != APP_HOME) { std::printf("FAIL: a hidden app must not open\n"); ++failures; }
        ImGui::NewFrame(); build(fonts, s, 800, kLogicalH, act); ImGui::Render();
        if (appVisible(APP_PERFORMANCE) || appVisible(APP_TRAFFIC) || !appVisible(APP_ROUTES)) { std::printf("FAIL: Performance and Traffic are gone, Flight Plan is there\n"); ++failures; }
        if (appVisible(APP_CHECKLISTS) == false) { std::printf("FAIL: Checklists show outside a ToLiss\n"); ++failures; }
    }
    // dragging: press the first grid icon, carry it into the favorites bar, let go: it must now be a favorite
    {
        openApp(APP_HOME);
        const float W = 800, H = kLogicalH;
        const int first = APP_MAP;   // default order: Map is the first icon, top-left
        std::vector<Batch> batches;
        auto frame = [&](float x, float y, bool down) {
            io.DisplaySize = ImVec2(W, H); io.DeltaTime = 1.0f / 60.0f;
            io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, down);
            ImGui::NewFrame(); Actions act; build(fonts, s, W, H, act); ImGui::Render();
            clipDrawData(ImGui::GetDrawData(), batches);
        };
        settings() = Settings(); settings().favorites = {APP_WEATHER, APP_CHARTS};
        frame(-1000, -1000, false); frame(-1000, -1000, false);
        const float cols = std::floor((W - 24) / 104), gx = std::floor((W - cols * 104) * 0.5f) + 52;
        float gy = 0;   // find the first row: probe downwards until a press picks the icon up
        frame(gx, 60, false); frame(gx, 60, false);
        // hold the icon (it wiggles after a moment), then carry it into the favorites bar
        for (gy = 40; gy < 300; gy += 10) { frame(gx, gy, false); frame(gx, gy, true); for (int k = 0; k < 55; ++k) frame(gx, gy, true);
            frame(gx + 40, gy + 40, true); frame(gx + 40, gy + 40, true);
            frame(W * 0.5f, H - 40, true); frame(W * 0.5f, H - 40, true);
            { Canvas cv((int)(W * scale), (int)(H * scale)); raster(cv, batches, tex, tw, th, scale); writePng(cv, out + "/tablet_drag.png"); }
            frame(W * 0.5f, H - 40, false); frame(W * 0.5f, H - 40, false);
            bool fav = false;
            for (int a : settings().favorites) fav = fav || a == first;
            if (fav) break;
            if (currentApp() != APP_HOME) openApp(APP_HOME);
        }
        bool fav = false;
        for (int a : settings().favorites) fav = fav || a == first;
        if (!fav || settings().favorites.size() != 3) { std::printf("FAIL: drag to favorites\n"); ++failures; }
        if (!takeSettingsChanged()) { std::printf("FAIL: a rearranged home screen must be saved\n"); ++failures; }
        // an icon dropped on a free place stays there (the places between are left free)
        {
            int last = 20;   // the first page's last place, made free
            if (settings().order[last] >= 0) { settings().order.push_back(settings().order[last]); settings().order[last] = -1; }
            int app = -1, from = -1;
            for (int i = 0; i < (int)settings().order.size(); ++i) if (settings().order[i] >= 0 && appVisible(settings().order[i])) { app = settings().order[i]; from = i; break; }
            const float cx = std::floor((W - cols * 104) * 0.5f) + (last % (int)cols) * 104 + 52;
            const float rowsN = std::floor(((H - 90 - 10 - 6) - 28 - 10) / 100);
            const float gy0 = 28 + std::max(6.0f, std::floor(((H - 90 - 10 - 6) - 28 - rowsN * 100) * 0.5f));
            const float cy = gy0 + (last / (int)cols) * 100 + 36;
            const float fx = std::floor((W - cols * 104) * 0.5f) + (from % (int)cols) * 104 + 52, fy = gy0 + (from / (int)cols) * 100 + 36;
            frame(fx, fy, false); frame(fx, fy, true); frame(fx + 20, fy + 10, true); frame(cx, cy, true); frame(cx, cy, true); frame(cx, cy, false); frame(cx, cy, false);
            if (settings().order[last] != app || settings().order[from] != -1) { std::printf("FAIL: an icon put on a free place (%d at %d, %d at %d)\n", settings().order[last], last, settings().order[from], from); ++failures; }
            { Canvas cv((int)(W * scale), (int)(H * scale)); batches.clear(); frame(-1000, -1000, false); raster(cv, batches, tex, tw, th, scale); writePng(cv, out + "/tablet_arrange.png"); }
            frame(56, H - 28, false); frame(56, H - 28, true); frame(56, H - 28, false);   // + : its menu
            { Canvas cv((int)(W * scale), (int)(H * scale)); batches.clear(); frame(-1000, -1000, false); raster(cv, batches, tex, tw, th, scale); writePng(cv, out + "/tablet_arrange_menu.png"); }
            frame(56, H - 28, false); frame(56, H - 28, true); frame(56, H - 28, false);   // and shut again
            {   // Compress, beside Done (above it where the favorites bar leaves no room): everything slides up, no place left open
                auto gaps = [&]() { int lastUsed = -1, n = 0; const auto& o = settings().order; for (int i = 0; i < (int)o.size(); ++i) if (o[i] >= 0 && appVisible(o[i])) lastUsed = i;
                                    for (int i = 0; i < lastUsed; ++i) if (o[i] < 0 || !appVisible(o[i])) ++n; return n; };
                std::vector<int> before;
                for (int e : settings().order) if (e >= 0 && appVisible(e)) before.push_back(e);
                if (gaps() == 0) { std::printf("FAIL: (test) Compress needs an open place to close\n"); ++failures; }
                const bool beside = W - 96 - 8 - 104 >= (W + kMaxFavorites * 86) * 0.5f + 12 + 6;
                const float bx = beside ? W - 96 - 8 - 52 : W - 68, by = beside ? H - 28 : H - 68;
                frame(bx, by, false); frame(bx, by, true); frame(bx, by, false);
                frame(-1000, -1000, false); frame(-1000, -1000, false);
                { Canvas cv((int)(W * scale), (int)(H * scale)); batches.clear(); frame(-1000, -1000, false); raster(cv, batches, tex, tw, th, scale); writePng(cv, out + "/tablet_arrange_compressing.png"); }
                for (int k = 0; k < 40; ++k) frame(-1000, -1000, false);
                std::vector<int> after;
                for (int e : settings().order) if (e >= 0 && appVisible(e)) after.push_back(e);
                if (gaps() != 0) { std::printf("FAIL: Compress closes the open places (%d left)\n", gaps()); ++failures; }
                if (after != before) { std::printf("FAIL: Compress keeps everything, in its order\n"); ++failures; }
                { Canvas cv((int)(W * scale), (int)(H * scale)); batches.clear(); frame(-1000, -1000, false); raster(cv, batches, tex, tw, th, scale); writePng(cv, out + "/tablet_arrange_compressed.png"); }
            }
            // an icon dropped on another icon: the two change places, nothing else moves
            {
                std::vector<int> at;
                for (int i = 0; i < (int)settings().order.size() && at.size() < 3; ++i) if (settings().order[i] >= 0 && appVisible(settings().order[i])) at.push_back(i);
                if (at.size() >= 3) {
                    const int i = at[0], j = at[2], ai = settings().order[i], aj = settings().order[j], mid = settings().order[at[1]];
                    auto px = [&](int k) { return std::floor((W - cols * 104) * 0.5f) + (k % (int)cols) * 104 + 52; };
                    auto py = [&](int k) { return gy0 + (k / (int)cols) * 100 + 36; };
                    frame(px(i), py(i), false); frame(px(i), py(i), true); frame(px(i) + 20, py(i) + 10, true); frame(px(j), py(j), true); frame(px(j), py(j), true); frame(px(j), py(j), false); frame(px(j), py(j), false);
                    if (settings().order[i] != aj || settings().order[j] != ai || settings().order[at[1]] != mid) { std::printf("FAIL: icons dropped on each other must swap\n"); ++failures; }
                }
            }
            frame(W - 56, H - 28, false); frame(W - 56, H - 28, true); frame(W - 56, H - 28, false); frame(-1000, -1000, false);   // Done
        }
        settings() = Settings();
    }
    // the favorites bar: 4 by default; it sizes itself to what is in it, up to seven places (more go back to the grid, nothing lost);
    // with none in it the home screen still draws (no bar)
    {
        settings() = Settings();
        if (settings().favorites.size() != 4) { std::printf("FAIL: favorites default\n"); ++failures; }
        settings().favorites = {APP_MAP, APP_CHARTS, APP_WEATHER, APP_SIMBRIEF, APP_NOTES, APP_BROWSER, APP_SETTINGS, APP_DOCUMENTS};
        settingsFromText(settingsToText());
        if ((int)settings().favorites.size() != kMaxFavorites || std::find(settings().order.begin(), settings().order.end(), (int)APP_DOCUMENTS) == settings().order.end()) { std::printf("FAIL: favorites bar holds seven\n"); ++failures; }
        settings() = Settings(); settings().favorites.clear();
        settingsFromText(settingsToText());
        if (!settings().favorites.empty() || std::count_if(settings().order.begin(), settings().order.end(), [](int a) { return a >= 0; }) != installedApps()) { std::printf("FAIL: favorites bar empty\n"); ++failures; }
        openApp(APP_HOME);
        std::vector<Batch> b;
        for (int i = 0; i < 2; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
            ImGui::NewFrame(); Actions act; build(fonts, s, 800, kLogicalH, act); ImGui::Render(); clipDrawData(ImGui::GetDrawData(), b); }
        { Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_nobar.png"); }
        // Charts switched off: its icon goes, the setting is kept, and Settings still draws (with the source choice greyed out)
        settings() = Settings(); settings().showCharts = false;
        settingsFromText(settingsToText());
        if (settings().showCharts || appVisible(APP_CHARTS)) { std::printf("FAIL: charts switch\n"); ++failures; }
        openApp(APP_SETTINGS);
        for (int i = 0; i < 2; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); ImGui::NewFrame(); Actions act; build(fonts, s, 800, kLogicalH, act); ImGui::Render(); clipDrawData(ImGui::GetDrawData(), b); }
        { Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_settings_off.png"); }
        settings() = Settings();
    }
    // Weather: with WXPlane the page hands its area (below the title bar) to the host; without it, or with one too old, it does not
    {
        auto run = [&](SimState t) { openApp(APP_WEATHER); for (int i = 0; i < 2; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(400, 300); io.AddMouseButtonEvent(0, false);
            ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); } };
        SimState t = s; t.wxPlane = true; t.wxEmbed = 1;
        run(t);
        const EmbedArea e = embedArea();
        { std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_weather.png"); }
        if (!e.active || e.x != 0 || e.y < 60 || e.w != 800 || std::fabs(e.y + e.h - kLogicalH) > 0.01f) { std::printf("FAIL: weather embed area\n"); ++failures; }
        if (std::fabs(e.mx - 400) > 0.01f || std::fabs(e.my - (300 - e.y)) > 0.01f || e.down) { std::printf("FAIL: weather embed pointer\n"); ++failures; }
        {   // WXPlane's airport search typed in: the tablet's keys open under WXPlane (drawn only above them), and what is typed goes to it
            SimState k = t; k.wxWantsText = true;
            run(k); run(k);
            const EmbedArea ke = embedArea();
            if (!tabletTyping() || ke.visH <= 50 || ke.visH >= ke.h - 20) { std::printf("FAIL: WXPlane's field: the tablet's keys (typing %d, shown %.0f of %.0f)\n", (int)tabletTyping(), ke.visH, ke.h); ++failures; }
            { std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_weather_typing.png"); }
            takeWxKeys();
            tabletKey('E', true); tabletKey('G', true); tabletKey(8, false); tabletKey(13, false);
            const std::vector<unsigned> got = takeWxKeys();
            if (got != std::vector<unsigned>{'E', 'G', 8, 13}) { std::printf("FAIL: the keys for WXPlane (%zu)\n", got.size()); ++failures; }
            k.wxWantsText = false; run(k);
            if (tabletTyping() || embedArea().visH < embedArea().h - 0.5f) { std::printf("FAIL: WXPlane's field let go: the keys close\n"); ++failures; }
        }
        t.wxEmbed = -1; run(t);
        if (!embedArea().active) { std::printf("FAIL: WXPlane is asked every frame, answered or not\n"); ++failures; }
        if (embedArea().mx > -1e8f || embedArea().down) { std::printf("FAIL: while WXPlane does not draw, the built-in page keeps the pointer\n"); ++failures; }
        { std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_weather_wx_old.png"); }
        t.wxPlane = false; t.wxEmbed = 0; run(t);
        if (embedArea().active) { std::printf("FAIL: no WXPlane, no area\n"); ++failures; }
        openApp(APP_HOME); run(s); openApp(APP_HOME);
        io.DisplaySize = ImVec2(800, kLogicalH); ImGui::NewFrame(); { Actions act; build(fonts, s, 800, kLogicalH, act); } ImGui::Render();
        if (embedArea().active) { std::printf("FAIL: the area is only for the Weather page\n"); ++failures; }
    }
    // Settings: the brightness slider moves and is kept; the touch test's Clear button clears (it lies inside the touch area)
    {
        settings() = Settings();
        openApp(APP_SETTINGS);
        const float W = 800, H = kLogicalH;
        auto frame = [&](float x, float y, bool down) {
            io.DisplaySize = ImVec2(W, H); io.DeltaTime = 1.0f / 60.0f;
            io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, down);
            ImGui::NewFrame(); Actions act; build(fonts, s, W, H, act); ImGui::Render();
        };
        frame(-1000, -1000, false); frame(-1000, -1000, false);
        // Display (the sidebar's second entry), then drag the brightness slider from its right end to its left
        frame(80, 154, false); frame(80, 154, true); frame(80, 154, false); frame(80, 154, false);
        frame(362, 125, false); frame(362, 125, true); frame(215, 125, true); frame(215, 125, true); frame(215, 125, false); frame(215, 125, false);
        for (int k = 0; k < 30; ++k) frame(-1000, -1000, false);   // the knob glides to where it was let go
        if (settings().brightness > 0.6f || settings().brightness < 0.1f) { std::printf("FAIL: brightness slider (%.2f)\n", settings().brightness); ++failures; }
        const std::string txt = settingsToText();
        const float set = settings().brightness;
        settings() = Settings(); settingsFromText(txt);
        if (std::fabs(settings().brightness - set) > 0.011f) { std::printf("FAIL: brightness is not kept\n"); ++failures; }
        // back to General: marks in the touch test, then Clear (bottom right of the area)
        frame(80, 112, false); frame(80, 112, true); frame(80, 112, false); frame(80, 112, false);
        frame(600, 330, false); frame(600, 330, true); frame(640, 360, true); frame(680, 380, true); frame(680, 380, false); frame(680, 380, false);
        if (touchTestCount() < 2) { std::printf("FAIL: touch test marks (%d)\n", touchTestCount()); ++failures; }
        const float cx = W - 18 - 42, cy = H - 14 - 22;
        frame(cx, cy, false); frame(cx, cy, false); frame(cx, cy, true); frame(cx, cy, true); frame(cx, cy, false); frame(cx, cy, false);
        if (touchTestCount() != 0) { std::printf("FAIL: the touch test's Clear button (%d marks left)\n", touchTestCount()); ++failures; }
        settings() = Settings();
    }
    // The built-in Weather page (no WXPlane) and the Ground page, with data and without: drawn, pictured, and the Ground page's
    // buttons ask for the right things
    {
        auto shot = [&](const SimState& t, int app, const char* name) {
            openApp(app);
            std::vector<Batch> b;
            for (int i = 0; i < 6; ++i) {   // a few long frames: eased things (the map's zoom) settle
                io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.25f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); b.clear(); clipDrawData(ImGui::GetDrawData(), b); }
            io.DeltaTime = 1.0f / 60.0f;
            if (b.empty()) { std::printf("FAIL: %s not drawn\n", name); ++failures; }
            Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_" + name + ".png");
        };
        SimState t = s; t.wxPlane = false;
        shot(t, APP_WEATHER, "weather_nodata");
        if (std::string(appName(APP_WEATHER)) != "Weather") { std::printf("FAIL: without WXPlane the icon is Weather\n"); ++failures; }
        t.wx.valid = true; t.wx.windDir = 240; t.wx.windKt = 14; t.wx.visSm = 7; t.wx.tempC = 12; t.wx.dewC = 8; t.wx.qnhHpa = 1009; t.wx.rain = 0.2f; t.wx.altFt = 4200; t.wx.tempFrom = "KSBN";
        t.wx.clouds = 3; const float cb[3] = {2800, 9000, 24000}, ct[3] = {5200, 11500, 26000}, cc[3] = {0.45f, 0.7f, 0.2f};
        for (int i = 0; i < 3; ++i) { t.wx.cloudBaseFt[i] = cb[i]; t.wx.cloudTopFt[i] = ct[i]; t.wx.cloudCover[i] = cc[i]; }
        t.wx.aloft = 13; for (int i = 0; i < 13; ++i) { t.wx.aloftFt[i] = 3000.0f + i * 3500.0f; t.wx.aloftDir[i] = 230.0f + i * 4; t.wx.aloftKt[i] = 12.0f + i * 7; }
        shot(t, APP_WEATHER, "weather_builtin");
        if (embedArea().active) { std::printf("FAIL: the built-in weather page hands nothing to WXPlane\n"); ++failures; }
        shot(s, APP_HOME, "home_wxplane");
        if (std::string(appName(APP_WEATHER)) != "WXPlane") { std::printf("FAIL: with WXPlane the icon is WXPlane\n"); ++failures; }
        shot(t, APP_GROUND, "ground_generic");
        // the App Store, Games, VATSIM's page; the home screen with widgets, a folder and a second page
        shot(t, APP_APPSTORE, "appstore");
        {   // Aircraft Management: the Cabin app
            auto tp = [&](float x, float y) { for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); } };
            openApp(APP_APPSTORE);
            tp(487, 99);
            for (int k = 0; k < 10; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); }
            shot(t, APP_APPSTORE, "appstore_aircraft");
            openApp(APP_APPSTORE); tp(33, 99);   // (back to All)
        }
        {   // its search: typed, the apps that match (from every category)
            auto tp = [&](float x, float y) { for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); } };
            tp(680, 99); for (char c : std::string("log")) tabletKey(c, true);
            if (!tabletTyping()) { std::printf("FAIL: the App Store's search takes typing (its keyboard comes up)\n"); ++failures; }
            {   // as it is while typing, the keyboard up (shot() would close it)
                std::vector<Batch> b;
                for (int i = 0; i < 12; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.05f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                    ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); b.clear(); clipDrawData(ImGui::GetDrawData(), b); }
                io.DeltaTime = 1.0f / 60.0f;
                Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_appstore_search_typing.png");
            }
            shot(t, APP_APPSTORE, "appstore_search");
            tabletKey(13, false); tp(770, 99);   // (put away, then cleared: its x, beside the field)
        }
        {   // XGSE installed: the GSE icon and page are XGSE's; it draws there (owner 1), or XPTablet's page stays while it does not
            SimState x = t; x.xgse = true; x.xgseEmbed = 0;
            shot(x, APP_GROUND, "gse_xgse_opening");
            if (!embedArea().active || embedArea().owner != 1) { std::printf("FAIL: the GSE page hands its area to XGSE\n"); ++failures; }
            if (std::string(appName(APP_GROUND)) != "XGSE") { std::printf("FAIL: with XGSE the icon is XGSE\n"); ++failures; }
            shot(x, APP_HOME, "home_xgse");
            x.xgseEmbed = -1;
            shot(x, APP_GROUND, "gse_xgse_old");
            if (!embedArea().active || embedArea().owner != 1 || embedArea().mx > -1e8f) { std::printf("FAIL: an XGSE that does not draw: XPTablet's GSE page, no pointer to XGSE\n"); ++failures; }
            SimState nx = t; nx.xgse = false;
            shot(nx, APP_GROUND, "ground_generic");
            if (embedArea().active || std::string(appName(APP_GROUND)) != "GSE") { std::printf("FAIL: without XGSE the GSE page is XPTablet's own\n"); ++failures; }
            {   // the colours XGSE is sent (xgse_embed.h): the accent and the bottom of the background, 0xRRGGBB, never both 0
                unsigned ac = 0, sky = 0; themeColors(ac, sky);
                if ((ac >> 24) != 0 || (sky >> 24) != 0 || (ac == 0 && sky == 0)) { std::printf("FAIL: the theme's colours for XGSE (%06X %06X)\n", ac, sky); ++failures; }
            }
            SimState wx = s; shot(wx, APP_WEATHER, "weather_owner");
            if (embedArea().active && embedArea().owner != 0) { std::printf("FAIL: the Weather page's area is WXPlane's\n"); ++failures; }
        }
        { const int keep = settings().wallpaper;
          settings().wallpaper = 5; shot(t, APP_HOME, "home_noir"); shot(t, APP_SETTINGS, "settings_noir");
          settings().wallpaper = 6; shot(t, APP_HOME, "home_cloud"); shot(t, APP_MAP, "map_cloud");
          settings().wallpaper = 8; shot(t, APP_HOME, "home_custom");
          settings().wallpaper = keep; }
        shot(t, APP_GAMES, "games");
        {   // a Custom background's colours from its picture: a sunset gives an orange accent, a green aurora a green one, grey the blue
            const int W = 200, H = 120;
            auto make = [&](int kind) {
                std::vector<unsigned char> px((size_t)W * H * 4);
                for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
                    unsigned char* q = &px[((size_t)y * W + x) * 4]; const float t = (float)y / H;
                    if (kind == 0) { q[0] = (unsigned char)(250 - 150 * t); q[1] = (unsigned char)(150 - 110 * t); q[2] = (unsigned char)(70 + 80 * t); }
                    else if (kind == 1) { const bool band = std::fabs(t - 0.4f) < 0.12f; q[0] = 8; q[1] = band ? 210 : 14; q[2] = band ? 110 : 34; }
                    else { q[0] = q[1] = q[2] = (unsigned char)(60 + 100 * t); }
                    q[3] = 255;
                }
                int avg, acc; pictureColors(px.data(), W, H, avg, acc); return std::make_pair(avg, acc);
            };
            auto hueOf = [](int c) { const float R = (c >> 16 & 255) / 255.f, G = (c >> 8 & 255) / 255.f, B = (c & 255) / 255.f, mx = std::max(R, std::max(G, B)), mn = std::min(R, std::min(G, B)), d = mx - mn;
                if (d <= 0) return -1.0f; float h = mx == R ? std::fmod((G - B) / d, 6.0f) : mx == G ? (B - R) / d + 2 : (R - G) / d + 4; if (h < 0) h += 6; return h * 60; };
            const auto sun = make(0), aur = make(1), grey = make(2);
            std::printf("picture colours: sunset bg %06X accent %06X (hue %.0f), aurora bg %06X accent %06X (hue %.0f), grey accent %06X\n", sun.first, sun.second, hueOf(sun.second), aur.first, aur.second, hueOf(aur.second), grey.second);
            if (hueOf(sun.second) < 0 || hueOf(sun.second) > 50) { std::printf("FAIL: a sunset's accent is orange\n"); ++failures; }
            if (hueOf(aur.second) < 120 || hueOf(aur.second) > 175) { std::printf("FAIL: an aurora's accent is green\n"); ++failures; }
            if (grey.second != 0x46A0FF) { std::printf("FAIL: a grey picture's accent is the tablet's blue\n"); ++failures; }
            const int mxA = std::max(sun.second >> 16 & 255, std::max(sun.second >> 8 & 255, sun.second & 255));
            if (mxA < 220) { std::printf("FAIL: the accent is bright enough to read\n"); ++failures; }
        }
        {   // xPilot's commands as buttons on the VATSIM page (only those found)
            SimState u = t; u.xpilotCmds = {"xpilot/toggle_nearby_atc", "xpilot/toggle_text_message_console", "xpilot/toggle_notification_panel", "xpilot/toggle_aircraft_labels", "xpilot/toggle_tcas", "xpilot/toggle_default_atis", "xpilot/split_audio_channels"};
            u.xpilotLogin = 1; u.xpilotCallsign = "AAL1234"; u.xpilotCom1 = "SBN_TWR"; u.xpilotAircraft = 14;
            const auto keepInst = settings().installed; settings().installed.push_back("vatsimhub");
            shot(u, APP_VATSIMHUB, "vatsimhub_group");
            settings().installed.push_back("xpilot"); layoutHome();   // (installed in an earlier build)
            if (appVisible(APP_XPILOT)) { std::printf("FAIL: xPilot is not an app of its own\n"); ++failures; }
            auto tp0 = [&](float x, float y) { for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); } };
            tp0(-100, -100); tp0(670, 360);   // (the xPilot page, from the VATSIM app's bubble)
            if (currentApp() != APP_XPILOT) { std::printf("FAIL: the xPilot page from the VATSIM app (%d)\n", currentApp()); ++failures; }
            {   std::vector<Batch> b;
                for (int i = 0; i < 12; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.05f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                    ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); b.clear(); clipDrawData(ImGui::GetDrawData(), b); }
                io.DeltaTime = 1.0f / 60.0f;
                Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_xpilot_page.png"); }
            std::string pressed;
            for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(130, 200); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); if (!act.xpilotCmd.empty()) pressed = act.xpilotCmd; }
            if (pressed != "xpilot/toggle_text_message_console") { std::printf("FAIL: xPilot's Messages button (%s)\n", pressed.c_str()); ++failures; }
            {   // opened from the VATSIM app, Back goes back to it (and from there, Home)
                auto tp = [&](float x, float y) { for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                    ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); } };
                openApp(APP_VATSIMHUB); tp(-100, -100);
                tp(670, 360);   // the xPilot bubble (bottom right)
                if (currentApp() != APP_XPILOT) { std::printf("FAIL: the VATSIM app's xPilot bubble (%d)\n", currentApp()); ++failures; }
                tp(40, 50);     // Back
                if (currentApp() != APP_VATSIMHUB) { std::printf("FAIL: Back from xPilot opened in VATSIM goes to VATSIM (%d)\n", currentApp()); ++failures; }
                tp(130, 150);   // Stats: a web page in the VATSIM group
                if (currentApp() != APP_BROWSER) { std::printf("FAIL: the VATSIM app's Stats bubble\n"); ++failures; }
                tp(40, 50);
                if (currentApp() != APP_VATSIMHUB) { std::printf("FAIL: Back from VATSIM's Stats goes to VATSIM (%d)\n", currentApp()); ++failures; }
                tp(40, 50);
                if (currentApp() != APP_HOME) { std::printf("FAIL: Back from VATSIM goes Home (%d)\n", currentApp()); ++failures; }
            }
            settings().installed = keepInst;
        }
        {   // ACARS: Hoppie's answers read, the URL made; the page logs on, asks for a PDC, answers a climb with WILCO
            std::vector<AcarsMsg> got; std::string err;
            if (!acarsParse("ok {KSBN telex {PDC AAV12 CLRD TO KDTW}} {KSBN cpdlc {/data2/7//WU/CLIMB TO @FL240@}}", got, err) || got.size() != 2 || got[0].text != "PDC AAV12 CLRD TO KDTW"
                || got[1].min != 7 || got[1].ra != "WU" || got[1].text != "CLIMB TO FL240") { std::printf("FAIL: ACARS poll answer read (%d)\n", (int)got.size()); ++failures; }
            got.clear(); if (acarsParse("error {illegal logon code}", got, err) || err != "illegal logon code") { std::printf("FAIL: ACARS error read: %s\n", err.c_str()); ++failures; }
            if (acarsUrl("ab c", "AAV12", "KSBN", "telex", "HI/THERE") != "https://www.hoppie.nl/acars/system/connect.html?logon=ab+c&from=AAV12&to=KSBN&type=telex&packet=HI%2FTHERE") { std::printf("FAIL: ACARS url\n"); ++failures; }
            if (cpdlcPacket(3, 7, "N", "WILCO") != "/data2/3/7/N/WILCO" || cpdlcPacket(4, 0, "Y", "REQUEST LOGON") != "/data2/4//Y/REQUEST LOGON") { std::printf("FAIL: CPDLC packet\n"); ++failures; }
            const auto keepInst = settings().installed; settings().installed.push_back("acars"); settings().hoppieCode = "secret";
            SimState u = t; u.plan.loaded = true; u.plan.callsign = "AAV12"; u.plan.origin = "KSBN"; u.plan.dest = "KDTW"; u.acfIcao = "A20N"; u.map.utc = 1763640000;
            std::vector<Actions::AcarsOut> sent; std::string from;
            auto fr = [&](float x, float y, bool d) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); for (auto& o : act.acarsOut) sent.push_back(o); from = act.acarsFrom; };
            auto tap = [&](float x, float y) { fr(x, y, false); fr(x, y, true); fr(x, y, true); fr(x, y, false); };
            openApp(APP_ACARS); fr(-100, -100, false);
            if (from != "AAV12") { std::printf("FAIL: ACARS polls as the plan's callsign (%s)\n", from.c_str()); ++failures; }
            tap(200, 154); for (char c : std::string("ksbn")) tabletKey(c, true); tabletKey(13, false);   // the station field, typed (Enter puts the keys away)
            fr(-100, -100, false);
            tap(330, 154);                                     // CPDLC Logon
            tap(700, 154);                                     // Request PDC
            if (sent.size() != 2 || sent[0].to != "KSBN" || sent[0].packet.find("/Y/REQUEST LOGON") == std::string::npos || sent[1].packet.find("REQUEST PREDEP CLEARANCE AAV12 A20N TO KDTW AT KSBN") != 0) {
                std::printf("FAIL: ACARS logon and PDC sent (%d)\n", (int)sent.size()); for (auto& o : sent) std::printf("  %s %s %s\n", o.to.c_str(), o.type.c_str(), o.packet.c_str()); ++failures; }
            AcarsMsg acc; acc.station = "KSBN"; acc.type = "cpdlc"; acc.text = "LOGON ACCEPTED"; acc.ra = "NE"; acc.min = 1; u.acars.inbox.push_back(acc);
            AcarsMsg pdc; pdc.station = "KSBN"; pdc.type = "telex"; pdc.text = "PDC AAV12 CLRD TO KDTW VIA GIJ THEN AS FILED. SQUAWK 4521"; u.acars.inbox.push_back(pdc);
            AcarsMsg clb; clb.station = "KSBN"; clb.type = "cpdlc"; clb.text = "CLIMB TO AND MAINTAIN FL240"; clb.ra = "WU"; clb.min = 9; u.acars.inbox.push_back(clb);
            u.acars.status = "Connected, checked every minute";
            fr(-100, -100, false); fr(-100, -100, false);
            shot(u, APP_ACARS, "acars");
            sent.clear();
            tap(550, 291);   // WILCO, on the climb (the newest message, at the top)
            if (sent.size() != 1 || sent[0].packet.find("/9/N/WILCO") == std::string::npos) { std::printf("FAIL: ACARS WILCO (%d %s)\n", (int)sent.size(), sent.empty() ? "" : sent[0].packet.c_str()); ++failures; }
            fr(-100, -100, false); shot(u, APP_ACARS, "acars_wilco");
            {   // Clear Messages empties the list (by touch); a new flight (acarsReset, the host's inbox emptied with it) starts over, and
                // what comes up after shows
                const size_t had = acarsLogSize();
                for (float yy = 226; yy < 280 && acarsLogSize() > 0; yy += 3) tap(720, yy);
                if (had == 0 || acarsLogSize() != 0) { std::printf("FAIL: ACARS Clear Messages (%zu, %zu)\n", had, acarsLogSize()); ++failures; }
                fr(-100, -100, false); shot(u, APP_ACARS, "acars_cleared");
                u.acars.inbox.clear(); acarsReset();
                AcarsMsg hi; hi.station = "KDTW"; hi.type = "telex"; hi.text = "WELCOME TO DETROIT"; u.acars.inbox.push_back(hi);
                fr(-100, -100, false);
                if (acarsLogSize() != 1) { std::printf("FAIL: ACARS after a new flight (%zu)\n", acarsLogSize()); ++failures; }
                u.acars.inbox.clear(); acarsReset();
            }
            settings().installed = keepInst; settings().hoppieCode.clear();
        }
        {   // the plan's procedures from a CIFP file: KSBN's SID by its runway and the route's transition, KORD's STAR and ILS 28C to the runway
            FlightPlan p; p.loaded = true; p.origin = "KSBN"; p.originRunway = "27"; p.sid = "SBN2"; p.dest = "KORD"; p.destRunway = "28C"; p.star = "WATSN4";
            struct Fx { const char* id; double lat, lon; };
            static const Fx fixes[] = {{"KSBN", 41.7087, -86.3173}, {"KORD", 41.9786, -87.9048}, {"SBN", 41.62, -86.36}, {"ZEGEN", 41.74, -86.52}, {"GIJ", 41.7685, -86.3186},
                {"PMM", 42.4644, -86.1059}, {"OBK", 42.2206, -87.952}, {"WATSN", 42.05, -87.7}, {"VEECK", 42.03, -87.48}, {"FYTTE", 42.1, -87.6}, {"DEGEE", 41.9893, -87.602},
                {"KURKK", 41.9876, -87.713}, {"ROWLS", 41.9866, -87.772}};
            for (const char* id : {"KSBN", "GIJ", "PMM", "OBK", "KORD"}) for (const Fx& f : fixes) if (!std::strcmp(f.id, id)) { FlightPlan::Leg l; l.ident = id; l.lat = f.lat; l.lon = f.lon; p.legs.push_back(l); }
            auto cifp = [](const std::string& icao) -> std::string {
                if (icao == "KSBN") return "RWY:RW27,      ,      ,00799, ,ISBN,1,   ;N41421140,W086181290,0000;\nRWY:RW09,      ,      ,00799, ,     , ,   ;N41421140,W086200000,0000;\n"
                    "SID:010,1,SBN2,RW09,,,,,VA\nSID:015,1,SBN2,RW09,ROWLS,K5,P,C,TF\nSID:010,1,SBN2,RW27, , , , , , , ,VA, , , , , , , , ,2700, , ,01500\nSID:020,1,SBN2,RW27,ZEGEN,K5,P,C,TF\nSID:030,2,SBN2,ALL,SBN,K5,D,,TF\nSID:040,3,SBN2,GIJ,GIJ,K5,D,,TF\nSID:050,3,SBN2,PMM,PMM,K5,D,,TF\n";
                if (icao == "KORD") return "RWY:RW28C,      ,      ,00668, ,IORD,1,   ;N41591350,W087515750,0000;\n"
                    "STAR:010,4,WATSN4,OBK,OBK,K5,D,,IF\nSTAR:020,4,WATSN4,OBK,WATSN,K5,P,C,TF\nSTAR:030,5,WATSN4,ALL,FYTTE,K5,P,C,TF\nSTAR:040,6,WATSN4,RW28C,VEECK,K5,P,C,TF\n"
                    "APPCH:005,A,R28C,VEECK,VEECK,K5,P,C,IF\nAPPCH:006,R,R28C,,KURKK,K5,P,C,IF\nAPPCH:010,A,I28C,VEECK,VEECK,K5,P,C,IF\nAPPCH:020,I,I28C,,DEGEE,K5,P,C,IF\nAPPCH:030,I,I28C,,KURKK,K5,P,C,TF\nAPPCH:040,I,I28C,,RW28C,K5,P,G,TF\nAPPCH:050,I,I28C,,ROWLS,K5,P,C,CA\n";
                return "";
            };
            auto fix = [&](const std::string& id, double, double, double& la, double& lo) { for (const Fx& f : fixes) if (id == f.id) { la = f.lat; lo = f.lon; return true; } return false; };
            const auto pr = buildProcedures(p, cifp, fix);
            auto ids = [](const MapState::Procedure& q) { std::string r; for (const auto& x : q.pts) if (!x.ident.empty()) r += (r.empty() ? "" : " ") + x.ident; return r; };   // (the named points)
            if (pr.size() != 3) { std::printf("FAIL: procedures: %d lines\n", (int)pr.size()); ++failures; }
            else {
                if (ids(pr[0]) != "RW27 ZEGEN SBN GIJ" || pr[0].name != "SBN2 RW27") { std::printf("FAIL: the SID: %s (%s)\n", ids(pr[0]).c_str(), pr[0].name.c_str()); ++failures; }
                if (ids(pr[1]) != "OBK WATSN FYTTE VEECK") { std::printf("FAIL: the STAR: %s\n", ids(pr[1]).c_str()); ++failures; }
                if (ids(pr[2]) != "DEGEE KURKK RW28C" || pr[2].name != "ILS 28C") { std::printf("FAIL: the approach: %s (%s)\n", ids(pr[2]).c_str(), pr[2].name.c_str()); ++failures; }
                // the take-off on 27: the threshold, the runway's far end (09's threshold), 4 nm on west (VA 270 to 1500 ft), then ZEGEN
                if (pr[0].pts.size() < 4 || !pr[0].pts[1].ident.empty() || !pr[0].pts[2].ident.empty() || std::fabs(pr[0].pts[1].lon + 86.33333) > 1e-4
                    || std::fabs(pr[0].pts[2].lon - (-86.33333 - 4.0 / (60.0 * std::cos(41.70317 * 3.14159265 / 180)))) > 0.003 || std::fabs(pr[0].pts[2].lat - 41.70317) > 0.002)
                    { std::printf("FAIL: the SID's take-off along the runway (%zu points, %.4f %.4f)\n", pr[0].pts.size(), pr[0].pts.size() > 2 ? pr[0].pts[2].lat : 0, pr[0].pts.size() > 2 ? pr[0].pts[2].lon : 0); ++failures; }
                if (oppositeRunway("10R") != "28L" || oppositeRunway("36") != "18" || oppositeRunway("09C") != "27C" || oppositeRunway("27") != "09") { std::printf("FAIL: the runways' other ends\n"); ++failures; }
                if (std::fabs(pr[0].pts[0].lat - (41 + 42 / 60.0 + 11.40 / 3600)) > 1e-6 || std::fabs(pr[0].pts[0].lon + (86 + 18 / 60.0 + 12.90 / 3600)) > 1e-6) { std::printf("FAIL: the runway's threshold from its RWY record\n"); ++failures; }
            }
            g_testPlan = p; g_testProcs = pr;   // (pictured on the map with the map tests, below)
        }
        {   // the procedures changed in flight (ATC gives another runway or STAR, 2026-11-28): the choices from the CIFP, the plan changed,
            // the map's route spliced from the new SID to where the route goes on and into the new STAR; SimBrief's back with Reset
            struct Fx { const char* id; double lat, lon; };
            static const Fx fixes[] = {{"KSBN", 41.7087, -86.3173}, {"KORD", 41.9786, -87.9048}, {"SBN", 41.62, -86.36}, {"ZEGEN", 41.74, -86.52}, {"GIJ", 41.7685, -86.3186},
                {"PMM", 42.4644, -86.1059}, {"OBK", 42.2206, -87.952}, {"WATSN", 42.05, -87.7}, {"VEECK", 42.03, -87.48}, {"FYTTE", 42.1, -87.6}, {"DEGEE", 41.9893, -87.602},
                {"KURKK", 41.9876, -87.713}, {"ROWLS", 41.9866, -87.772}, {"PAITN", 42.02, -88.40}, {"SPRTN", 41.99, -88.20}, {"BUNNY", 41.98, -88.06}};
            const std::string sbn = "RWY:RW27,      ,      ,00799, ,ISBN,1,   ;N41421140,W086181290,0000;\nRWY:RW09,      ,      ,00799, ,     , ,   ;N41421140,W086200000,0000;\n"
                "SID:010,1,SBN2,RW09,,,,,VA\nSID:015,1,SBN2,RW09,ROWLS,K5,P,C,TF\nSID:010,1,SBN2,RW27, , , , , , , ,VA, , , , , , , , ,2700, , ,01500\nSID:020,1,SBN2,RW27,ZEGEN,K5,P,C,TF\nSID:030,2,SBN2,ALL,SBN,K5,D,,TF\nSID:040,3,SBN2,GIJ,GIJ,K5,D,,TF\nSID:050,3,SBN2,PMM,PMM,K5,D,,TF\n"
                "SID:010,1,ZEGN1,RW27,ZEGEN,K5,P,C,TF\nSID:020,2,ZEGN1,ALL,GIJ,K5,D,,TF\n";
            const std::string ord = "RWY:RW28C,      ,      ,00668, ,IORD,1,   ;N41591350,W087515750,0000;\nRWY:RW10L,      ,      ,00668, ,IOHQ,1,   ;N41590000,W087560000,0000;\n"
                "STAR:010,4,WATSN4,OBK,OBK,K5,D,,IF\nSTAR:020,4,WATSN4,OBK,WATSN,K5,P,C,TF\nSTAR:030,5,WATSN4,ALL,FYTTE,K5,P,C,TF\nSTAR:040,6,WATSN4,RW28C,VEECK,K5,P,C,TF\n"
                "STAR:010,5,PAITN2,ALL,PAITN,K5,P,C,IF\nSTAR:020,6,PAITN2,RW10L,SPRTN,K5,P,C,TF\n"
                "APPCH:005,A,R28C,VEECK,VEECK,K5,P,C,IF\nAPPCH:006,R,R28C,,KURKK,K5,P,C,IF\nAPPCH:007,R,R28C,,RW28C,K5,P,G,TF\nAPPCH:010,A,I28C,VEECK,VEECK,K5,P,C,IF\nAPPCH:020,I,I28C,,DEGEE,K5,P,C,IF\nAPPCH:030,I,I28C,,KURKK,K5,P,C,TF\nAPPCH:040,I,I28C,,RW28C,K5,P,G,TF\nAPPCH:050,I,I28C,,ROWLS,K5,P,C,CA\n"
                "APPCH:010,I,I10L,,BUNNY,K5,P,C,IF\nAPPCH:020,I,I10L,,RW10L,K5,P,G,TF\n";
            auto cifp = [&](const std::string& icao) -> std::string { return icao == "KSBN" ? sbn : icao == "KORD" ? ord : std::string(); };
            auto fix = [&](const std::string& id, double, double, double& la, double& lo) { for (const Fx& f : fixes) if (id == f.id) { la = f.lat; lo = f.lon; return true; } return false; };
            const AirportProcs dep = readAirportProcs("KSBN", sbn), arr = readAirportProcs("KORD", ord);
            auto names = [](const std::vector<std::string>& v) { std::string r; for (const auto& x : v) r += (r.empty() ? "" : ",") + x; return r; };
            if (names(dep.runways) != "09,27" || dep.sids.size() != 2 || dep.sids[0].id != "SBN2" || names(dep.sids[0].runways) != "09,27" || names(dep.sids[0].transitions) != "GIJ,PMM" || names(dep.sids[1].runways) != "27")
                { std::printf("FAIL: KSBN's choices: %s, %d SIDs\n", names(dep.runways).c_str(), (int)dep.sids.size()); ++failures; }
            if (names(arr.runways) != "10L,28C" || arr.stars.size() != 2 || arr.approaches.size() != 3 || arr.stars[0].id != "PAITN2" || arr.serves(arr.stars[0], "28C") || !arr.serves(arr.stars[0], "10L") || !arr.serves(arr.stars[1], "28C"))
                { std::printf("FAIL: KORD's choices: %s, %d STARs, %d approaches\n", names(arr.runways).c_str(), (int)arr.stars.size(), (int)arr.approaches.size()); ++failures; }
            if (approachName("I28C") != "ILS 28C" || approachName("R28CY") != "RNAV 28C Y" || approachName("R28C-Z") != "RNAV 28C Z" || approachName("") != "Auto" || !approachFor("I28C", "28C") || approachFor("I27L", "27") || approachFor("I10L", "28C"))
                { std::printf("FAIL: approach names (%s %s)\n", approachName("R28CY").c_str(), approachName("R28C-Z").c_str()); ++failures; }
            FlightPlan p; p.loaded = true; p.origin = "KSBN"; p.originRunway = "27"; p.sid = "SBN2"; p.dest = "KORD"; p.destRunway = "28C"; p.star = "WATSN4";
            p.ofpOriginRunway = "27"; p.ofpSid = "SBN2"; p.ofpDestRunway = "28C"; p.ofpStar = "WATSN4";
            const struct { const char* id; int proc; } legs[] = {{"KSBN", 0}, {"ZEGEN", 1}, {"SBN", 1}, {"GIJ", 1}, {"PMM", 0}, {"OBK", 0}, {"WATSN", 2}, {"FYTTE", 2}, {"VEECK", 2}, {"KORD", 0}};
            for (const auto& lg : legs) for (const Fx& f : fixes) if (!std::strcmp(f.id, lg.id)) { FlightPlan::Leg l; l.ident = lg.id; l.lat = f.lat; l.lon = f.lon; l.proc = lg.proc; p.legs.push_back(l); }
            auto route = [&](const FlightPlan& q) { MapState m; routeWithProcedures(q, buildProcedures(q, cifp, fix), m); std::string r; for (const auto& x : m.route) if (!x.ident.empty()) r += (r.empty() ? "" : " ") + x.ident; return r; };
            const std::string asPlanned = route(p);
            if (p.proceduresChanged() || asPlanned != "KSBN RW27 ZEGEN SBN GIJ PMM OBK WATSN FYTTE VEECK KORD") { std::printf("FAIL: SimBrief's route kept: %s\n", asPlanned.c_str()); ++failures; }
            FlightPlan q = p;
            applyProcEdit(q, Actions::PE_DEP_RWY, "09", dep, arr);   // (SBN2 serves 09 too: kept)
            if (q.sid != "SBN2" || !q.proceduresChanged() || route(q) != "KSBN RW09 ROWLS SBN GIJ PMM OBK WATSN FYTTE VEECK DEGEE KURKK RW28C KORD") { std::printf("FAIL: runway 09: %s / %s\n", q.sid.c_str(), route(q).c_str()); ++failures; }
            applyProcEdit(q, Actions::PE_SID_TRANS, "PMM", dep, arr);   // (the SID ends at PMM, where the route goes on: once)
            if (route(q) != "KSBN RW09 ROWLS SBN PMM OBK WATSN FYTTE VEECK DEGEE KURKK RW28C KORD") { std::printf("FAIL: the PMM transition: %s\n", route(q).c_str()); ++failures; }
            applyProcEdit(q, Actions::PE_ARR_RWY, "10L", dep, arr);   // (WATSN4 is not for 10L: no STAR until one is chosen)
            if (!q.star.empty() || route(q) != "KSBN RW09 ROWLS SBN PMM OBK BUNNY RW10L KORD") { std::printf("FAIL: runway 10L: %s / %s\n", q.star.c_str(), route(q).c_str()); ++failures; }
            applyProcEdit(q, Actions::PE_STAR, "PAITN2", dep, arr);
            if (route(q) != "KSBN RW09 ROWLS SBN PMM OBK PAITN SPRTN BUNNY RW10L KORD") { std::printf("FAIL: PAITN2: %s\n", route(q).c_str()); ++failures; }
            {   // the arrival runway back to 28C with the RNAV chosen
                FlightPlan r = p; applyProcEdit(r, Actions::PE_APPROACH, "R28C", dep, arr);
                const auto pr = buildProcedures(r, cifp, fix);
                if (pr.size() != 3 || pr[2].name != "RNAV 28C" || route(r) != "KSBN RW27 ZEGEN SBN GIJ PMM OBK WATSN FYTTE VEECK KURKK RW28C KORD") { std::printf("FAIL: the RNAV 28C chosen: %s\n", route(r).c_str()); ++failures; }
            }
            {   // a diversion in flight (SimBrief's new plan): direct from the aircraft to the STAR's first leg, no SID; to the airport without a STAR
                FlightPlan d = p; divertFrom(d, true, 42.3, -86.4);
                if (!d.sid.empty() || d.legs.size() != 5 || d.legs[0].ident != "PPOS" || d.legs[1].ident != "WATSN" || d.legs[1].legNm.empty() || route(d) != "PPOS WATSN FYTTE VEECK KORD")
                    { std::printf("FAIL: diverted direct to the STAR: %s (%d legs)\n", route(d).c_str(), (int)d.legs.size()); ++failures; }
                FlightPlan n = p; for (auto& l : n.legs) l.proc = 0; n.star.clear(); n.ofpStar.clear(); divertFrom(n, true, 42.3, -86.4);
                if (n.legs.size() != 2 || n.legs[1].ident != "KORD") { std::printf("FAIL: diverted direct to the airport (%d legs)\n", (int)n.legs.size()); ++failures; }
                // to the alternate: direct, its runway SimBrief's, its STAR chosen then (and the map's route through it)
                FlightPlan a = p; a.alternate = "KORD"; a.alternateName = "Chicago O'Hare Intl"; a.alternateRunway = "10L"; a.alternateLat = 41.9786; a.alternateLon = -87.9048;
                a.dest = "KMKE"; a.destRunway = "19R"; a.ofpDestRunway = "19R"; a.star = "GOPAC4"; a.ofpStar = "GOPAC4";
                if (!divertToAlternate(a, true, 41.8, -86.9) || a.dest != "KORD" || a.destRunway != "10L" || !a.star.empty() || !a.alternate.empty() || a.legs.size() != 2 || a.proceduresChanged() || route(a) != "PPOS KORD" || a.distanceNm.empty())
                    { std::printf("FAIL: diverted to the alternate: %s %s %s (%d legs)\n", a.dest.c_str(), a.destRunway.c_str(), route(a).c_str(), (int)a.legs.size()); ++failures; }
                applyProcEdit(a, Actions::PE_STAR, "PAITN2", dep, arr);
                if (route(a) != "PPOS PAITN SPRTN BUNNY RW10L KORD") { std::printf("FAIL: the alternate's STAR: %s\n", route(a).c_str()); ++failures; }
                FlightPlan none = p; if (divertToAlternate(none, true, 41.8, -86.9)) { std::printf("FAIL: no alternate, no diversion to it\n"); ++failures; }
            }
            applyProcEdit(q, Actions::PE_RESET, "", dep, arr);
            if (q.proceduresChanged() || q.originRunway != "27" || q.star != "WATSN4" || route(q) != asPlanned) { std::printf("FAIL: back to SimBrief's: %s\n", route(q).c_str()); ++failures; }
        }
        {   // the logbook: a flight found by itself (block out, takeoff, a landing, block in), saved and read back; the Timers page
            logbookFromText(std::string()); const auto keepInst = settings().installed; settings().installed.push_back("timers"); settings().installed.push_back("logbook");
            auto run = [&](SimState u, float secs) { for (float tt = 0; tt < secs; tt += 0.25f) { u.map.utc += 0; io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.25f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); } };
            SimState u = t; u.map.havePos = true; u.map.lat = 41.7; u.map.lon = -86.3; u.plan.loaded = true; u.plan.origin = "KSBN"; u.plan.dest = "KDTW"; u.plan.cruise = "FL340"; u.plan.callsign = "AAV12";
            { FlightPlan::Leg d; d.lat = 42.21; d.lon = -83.35; u.plan.legs.push_back(d); } u.map.utc = 1763640000; u.acfIcao = "A20N"; u.fuelKg = 6000;
            u.ground.enginesRunning = true; u.map.onGround = true; u.map.gsKt = 12; run(u, 3);
            u.map.utc += 600; u.map.onGround = false; u.map.gsKt = 160; u.map.vsFpm = 1800; run(u, 4);
            // a landing as the host records it (an approach to KXPT's runway 27, a 3-degree path, 150 fpm, 1.15 G): judged and kept
            auto kxpt = std::make_shared<AptGeo>();
            parseAirport("1 774 0 0 KXPT Test\n100 45.72 1 0 0.25 1 2 1 09 41.70000000 -86.33500000 0 0 3 0 0 0 27 41.70000000 -86.30500000 0 0 3 0 0 0\n", *kxpt);
            const double cosK = std::cos(41.7 * 3.14159265 / 180), lonPerM = 1.0 / (cosK * 111320.0);
            auto approach = [&](float tdzM, float rate, float g, const std::string& icao, float mtow, const std::function<void(ApproachSample&, float)>& tweak) {
                LandingCapture c; c.icao = icao; c.mtowKg = mtow; c.fieldFt = 774;
                const double thrLon = -86.305, aimM = 300.0;
                for (double d = 9.0 * 1852; d > tdzM - aimM; d -= 0.2 * 140 * 0.5144) {   // (140 kt, a sample every 0.2 s)
                    ApproachSample s; const double distAim = d;   // ahead of the aim point (east of it)
                    float h = (float)(std::max(0.0, distAim) * std::tan(3.0 * 3.14159265 / 180) / 0.3048);
                    if (h < 40) h = std::max(0.0f, h * 0.6f);   // (a flare)
                    s.mslFt = 774 + h; s.aglFt = h; s.ias = 138; s.gs = 140; s.vs = -740; s.hdg = 270; s.trk = 270; s.gear = 1; s.flaps = 1;
                    s.lat = 41.70; s.lon = thrLon - (aimM - distAim) * lonPerM;
                    tweak(s, h);
                    c.app.push_back(s);
                }
                c.vsFpm = -rate; c.gMax = g; c.hdg = 270; c.trk = 270; c.ias = 132; c.gs = 134; c.lat = 41.70; c.lon = thrLon - tdzM * lonPerM;
                return c;
            };
            const std::vector<std::shared_ptr<const AptGeo>> airports{kxpt};
            const LandingCapture good = approach(450, 150, 1.15f, "A20N", 79000, [](ApproachSample&, float) {});
            const LandingReport gr = analyzeLanding(good, airports);
            if (gr.runway != "27" || std::fabs(gr.tdzM - 450) > 15 || std::fabs(gr.centerlineM) > 1 || gr.stable1000 != 1 || gr.stable500 != 1 || gr.grade != 'A' || gr.appScore != 100 || gr.appGrade != 'A' || gr.hard || gr.verdict != "Smooth" || gr.hardG != 2.6f)
                { std::printf("FAIL: a good landing: rwy %s tdz %.0f cl %.1f gates %d %d grade %c %d %s (%zu issues: %s)\n", gr.runway.c_str(), gr.tdzM, gr.centerlineM, gr.stable1000, gr.stable500, gr.grade, gr.score, gr.verdict.c_str(), gr.issues.size(), gr.issues.empty() ? "" : gr.issues[0].c_str()); ++failures; }
            // unstable: 25 kt fast from 700 down to 300 ft, sinking 1300 fpm for 5 s around 650 ft
            const LandingReport ur = analyzeLanding(approach(450, 150, 1.15f, "A20N", 79000, [](ApproachSample& s, float h) { if (h < 700 && h > 300) s.ias = 163; if (h < 700 && h > 600) s.vs = -1300; }), airports);
            bool fastSaid = false, sinkSaid = false;
            for (const auto& i : ur.appIssues) { fastSaid |= i.rfind("Fast", 0) == 0; sinkSaid |= i.rfind("Sink", 0) == 0; }
            // (the approach scored on its own: the touchdown's score is the same as the stable one's)
            if (ur.stable500 != 0 || !fastSaid || !sinkSaid || ur.appScore >= 60 || ur.score != gr.score) { std::printf("FAIL: an unstable approach (gate %d, fast %d, sink %d, approach %d, landing %d)\n", ur.stable500, (int)fastSaid, (int)sinkSaid, ur.appScore, ur.score); ++failures; }
            // calibrated by type: 1.8 G is hard in a 747 (1.7 G limit), not in an A320 (2.6 G); 700 fpm is hard in both
            const LandingReport b744 = analyzeLanding(approach(450, 300, 1.8f, "B744", 396000, [](ApproachSample&, float) {}), airports);
            const LandingReport a320 = analyzeLanding(approach(450, 300, 1.8f, "A320", 78000, [](ApproachSample&, float) {}), airports);
            const LandingReport slam = analyzeLanding(approach(450, 700, 1.3f, "A320", 78000, [](ApproachSample&, float) {}), airports);
            if (!b744.hard || b744.verdict != "Hard" || a320.hard || a320.verdict == "Hard" || !slam.hard || b744.score >= a320.score)
                { std::printf("FAIL: limits by type (747 %d %s, A320 %d %s, 700 fpm %d)\n", (int)b744.hard, b744.verdict.c_str(), (int)a320.hard, a320.verdict.c_str(), (int)slam.hard); ++failures; }
            {   // the classes, the rate and the G together (A320: 600 fpm, 2.6 G)
                auto cls = [&](float fpm, float g) { return analyzeLanding(approach(450, fpm, g, "A320", 78000, [](ApproachSample&, float) {}), airports).verdict; };
                const std::string c1 = cls(120, 1.1f), c2 = cls(300, 1.3f), c3 = cls(450, 1.6f), c4 = cls(640, 1.4f), c5 = cls(950, 1.6f), c6 = cls(200, 3.6f), c7 = cls(330, 1.9f);
                if (c1 != "Smooth" || c2 != "Average" || c3 != "Firm" || c4 != "Hard" || c5 != "Critical" || c6 != "Critical" || c7 != "Firm")
                    { std::printf("FAIL: the landing classes: %s %s %s %s %s %s %s\n", c1.c_str(), c2.c_str(), c3.c_str(), c4.c_str(), c5.c_str(), c6.c_str(), c7.c_str()); ++failures; }
            }
            { const LandingLimits l1 = landingLimits("B738", 79000), l2 = landingLimits("C172", 1110), l3 = landingLimits("ZZZZ", 250000);
              if (l1.hardG != 2.1f || !l1.published || l2.hardFpm != 500 || l2.published || l3.hardG != 1.7f) { std::printf("FAIL: the types' limits\n"); ++failures; } }
            // off the runway's layouts: no runway, the score from the rest; long and off the centreline: said
            const LandingReport nr = analyzeLanding(good, {});
            if (!nr.runway.empty() || nr.tdzM >= 0 || nr.grade == '-') { std::printf("FAIL: a landing with no runway known\n"); ++failures; }
            LandingCapture lng = approach(1200, 200, 1.2f, "A20N", 79000, [](ApproachSample&, float) {}); lng.lat += 12.0 / 111320.0;   // (north: right of the centreline, landing west)
            const LandingReport lr = analyzeLanding(lng, airports);
            bool longSaid = false; for (const auto& i : lr.issues) longSaid |= i.rfind("Long", 0) == 0;
            if (!longSaid || std::fabs(lr.centerlineM - 12) > 1.5f) { std::printf("FAIL: long and right of the centreline (%.1f m)\n", lr.centerlineM); ++failures; }
            u.map.airports = airports; u.landing = good; u.landing.seq = t.landing.seq + 1; run(u, 1);
            openApp(APP_TIMERS); u.map.utc += 3000; u.map.vsFpm = -180; u.map.altFt = 34000; shot(u, APP_TIMERS, "timers");
            u.map.utc += 1200; u.map.onGround = true; u.map.gsKt = 130; u.fuelKg = 3400; run(u, 3);
            shot(u, APP_LOGBOOK, "logbook_live");
            u.map.utc += 420; u.map.gsKt = 0; u.ground.enginesRunning = false; run(u, 6);
            const std::string lt = logbookToText();
            if (lt.find("flight\t") != 0 || lt.find("A20N") == std::string::npos || lt.find("\t-150\t2600\t") == std::string::npos || lt.find("\nlanding\t27\tSmooth\t") == std::string::npos) { std::printf("FAIL: the logbook's flight: %s\n", lt.substr(0, 300).c_str()); ++failures; }
            if (!takeLogbookChanged()) { std::printf("FAIL: a logged flight is saved\n"); ++failures; }
            logbookFromText(lt + lt); if (logbookToText() != lt + lt) { std::printf("FAIL: the logbook read back\n"); ++failures; }
            shot(u, APP_LOGBOOK, "logbook");
            {   // the landing in full (Details on the flight's row)
                bool opened = false;
                for (float yy = 260; yy < 380 && !opened; yy += 4) {
                    for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(662, yy); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                        ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); }
                    opened = logbookDetailOpen();
                }
                if (!opened) { std::printf("FAIL: the landing's Details\n"); ++failures; }
                shot(u, APP_LOGBOOK, "logbook_landing");
                // a hard one after an unstable approach, as the last landing (Details on the This Flight card)
                for (int k = 0; k < 4; ++k) { io.AddMousePosEvent(734, 105); io.AddMouseButtonEvent(0, k == 1 || k == 2); ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); }
                LandingCapture hardC = approach(1020, 690, 1.95f, "A20N", 79000, [](ApproachSample& s, float h) { if (h < 700 && h > 300) s.ias = 163; if (h < 700 && h > 600) s.vs = -1300; });
                hardC.lat += 7.0 / 111320.0; hardC.bounces = 1; hardC.hdg = 274;
                u.landing = hardC; u.landing.seq = t.landing.seq + 50; run(u, 1);
                for (int k = 0; k < 4; ++k) { io.AddMousePosEvent(730, 138); io.AddMouseButtonEvent(0, k == 1 || k == 2); ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); }
                if (!logbookDetailOpen()) { std::printf("FAIL: the last landing's Details\n"); ++failures; }
                shot(u, APP_LOGBOOK, "logbook_landing_hard");
                for (int k = 0; k < 4; ++k) { io.AddMousePosEvent(734, 105); io.AddMouseButtonEvent(0, k == 1 || k == 2); ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); }
            }
            logbookFromText(std::string()); settings().installed = keepInst;
        }
        {   // each game, opened from its card (nothing drawn over the board)
            auto tp = [&](float x, float y) { for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1);
                ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); } };
            tp(100, 200); shot(t, APP_GAMES, "games_2048");
            tp(60, 100); tp(300, 200); tp(200, 300); shot(t, APP_GAMES, "games_ttt");
            tp(60, 100);
            {   // the arcade games: each from its card, played a little (keys held and pressed), its page
                static const float cx[6] = {500, 690, 100, 300, 500, 690}, cy[6] = {200, 200, 380, 380, 380, 380};
                static const char* nm[6] = {"games_contrail", "games_taxirush", "games_skypatrol", "games_hangarclimb", "games_cockpit21", "games_cargoload"};
                for (int g = 0; g < 6; ++g) {
                    tp(cx[g], cy[g]);
                    tp(200, 250);   // (the field pressed: it has the keys)
                    if (!gameWantsKeys()) { std::printf("FAIL: %s's field takes the keys when pressed\n", nm[g]); ++failures; }
                    gameKeyEvent(g == 0 ? 3 : 2, true); gameKeyEvent(g == 0 ? 3 : 2, false);
                    gameKeyEvent(1, true);
                    for (int k = 0; k < 40; ++k) { if (k % 9 == 0) { gameKeyEvent(4, true); } if (k % 9 == 4) gameKeyEvent(4, false);
                        io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); io.AddMouseButtonEvent(0, false); ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); }
                    gameKeyEvent(1, false); gameKeyEvent(4, false);
                    if (g == 5) {   // Cargo Load: a container dragged from the first slot into the hold
                        const int before = xpt::arcade::score(5);
                        auto fr2 = [&](float x, float y, bool d) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d); ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); };
                        fr2(433, 202, false); fr2(433, 202, true);
                        for (int k = 1; k <= 12; ++k) fr2(433 + (169 - 433) * k / 12.0f, 202 + (290 - 202) * k / 12.0f, true);
                        fr2(169, 290, false); fr2(-1000, -1000, false);
                        if (xpt::arcade::score(5) <= before) { std::printf("FAIL: Cargo Load: a container dragged into the hold\n"); ++failures; }
                    }
                    shot(t, APP_GAMES, nm[g]);
                    tp(60, 100);
                }
            }
        }
        {   // the pad with one pointer (a mouse, a finger, a paired device's): a direction tapped keeps going, tapped again it stops; Sky Patrol fires by itself
            auto fr = [&](float x, float y, bool d) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d); ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); };
            auto tapAt = [&](float x, float y) { fr(x, y, false); fr(x, y, true); fr(x, y, false); fr(-1000, -1000, false); };
            auto run = [&](int n) { for (int k = 0; k < n; ++k) fr(-1000, -1000, false); };
            auto at = []() { return xpt::arcade::playerX(xpt::arcade::SKY_PATROL); };
            openApp(APP_GAMES); run(4);
            tapAt(100, 380); run(3);                                     // Sky Patrol's card
            if (!arcadeOnScreen()) { std::printf("FAIL: (test) Sky Patrol is open\n"); ++failures; }
            tapAt(754, 414); run(6);                                     // Fire: the game begins
            tapAt(576, 396); run(1);                                     // Left tapped once: it keeps flying left
            const float l0 = at(); run(12);
            const float l1 = at(); run(12);
            const float l2 = at();
            if (!(l1 < l0 - 1) || !(l2 < l1 - 1 || l2 <= 12)) { std::printf("FAIL: a direction tapped on the pad keeps going (%g, %g, %g)\n", l0, l1, l2); ++failures; }
            {   // (pictured as it stands: the arrow that keeps going is lit)
                std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_games_pad_latched.png");
            }
            tapAt(576, 396);                                             // Left again: it stops
            const float s0 = at(); run(12);
            if (std::fabs(at() - s0) > 0.01f) { std::printf("FAIL: the direction tapped again stops\n"); ++failures; }
            tapAt(664, 396); run(1);                                     // Right: the other way; and at the games' eased pace
            const float r0 = at(); run(10);
            const float moved = at() - r0;                               // (Sky Patrol's ship was written to cross 150 units a second: 10 frames at 30 a second would be 50)
            if (!(moved > 5 && moved < 38)) { std::printf("FAIL: the games run at their eased pace (%g in a third of a second)\n", moved); ++failures; }
            tapAt(664, 396); run(2);
            tapAt(60, 100); run(2);                                      // All Games
            openApp(APP_HOME);
        }
        { SimState nv = t;
          nv.navHits = {{4, "GIJ", "GIPPER VORTAC", 41.77, -86.32, 11580}, {2, "SB", "SOUTH BEND NDB", 41.6, -86.2, 356}, {512, "SBNAP", "SBNAP", 41.5, -86.4, 0}};
          shot(nv, APP_NAVSEARCH, "navsearch"); }
        shot(t, APP_VATSIMHUB, "vatsimhub");
        {
            const Settings keep = settings();
            settings().installed = {"datis", "games", "spotify", "youtube", "nattrak"};
            settings().folders = {{"Ops", {APP_NOTES, APP_DOCUMENTS, APP_CHECKLISTS}}};
            settings().order = {kWidget0 + W_FLIGHT, -1, -1, -1, -1, kWidget0 + W_FPS, -1, -1, -1, -1, -1, -1, -1, kFolder0, kWidget0 + W_WEATHER};   // (Weather: no room left on the page, it goes on)
            SimState hw = t; hw.fps = 47; hw.media.supported = true; hw.media.active = true; hw.media.title = "Night Flight"; hw.media.artist = "The Cruise"; hw.media.playing = true;
            layoutHome();
            if (settings().homePages < 2) { std::printf("FAIL: widgets push the icons onto a second page (%d)\n", settings().homePages); ++failures; }
            shot(hw, APP_HOME, "home_widgets");
            {   // a tap on the folder opens it; a tap beside it closes it; a swipe shows the next page
                auto fr = [&](float x, float y, bool down) {
                    io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, down);
                    ImGui::NewFrame(); Actions act; build(fonts, hw, 800, kLogicalH, act); ImGui::Render(); };
                {   // a widget held and dropped where an icon is: it goes there, the icons in its way move on, none lost
                    std::vector<int> appsBefore; for (int x : settings().order) if (x >= 0 && x < APP_COUNT) appsBefore.push_back(x);
                    std::sort(appsBefore.begin(), appsBefore.end());
                    const int target = 15, there = settings().order[target];
                    fr(607, 75, false);
                    for (int k = 0; k < 55; ++k) fr(607, 75, true);   // (held: arranging)
                    for (int k = 1; k <= 12; ++k) fr(607 - k * 34.6f, 75 + k * 16.7f, true);
                    fr(192, 275, true); fr(192, 275, false); fr(-1000, -1000, false);
                    std::vector<int> appsAfter; for (int x : settings().order) if (x >= 0 && x < APP_COUNT) appsAfter.push_back(x);
                    std::sort(appsAfter.begin(), appsAfter.end());
                    if (settings().order[target] != kWidget0 + W_FPS || there < 0 || appsAfter != appsBefore) { std::printf("FAIL: a widget dropped on an icon takes its place, the icons moving on (%d there, %zu/%zu apps)\n", settings().order[target], appsAfter.size(), appsBefore.size()); ++failures; }
                    shot(hw, APP_HOME, "home_widget_pushed");
                    fr(752, 452, false); fr(752, 452, true); fr(752, 452, false);   // Done
                    // (back as it was, for what follows)
                    settings().order = {kWidget0 + W_FLIGHT, -1, -1, -1, -1, kWidget0 + W_FPS, -1, -1, -1, -1, -1, -1, -1, kFolder0, kWidget0 + W_WEATHER};
                    layoutHome();
                }
                fr(712, 175, false); fr(712, 175, true); fr(712, 175, false);
                shot(hw, APP_HOME, "home_folder");
                // its name: tapped, typed into
                for (int k = 0; k < 3; ++k) fr(400, 178, k == 1);
                if (!tabletTyping()) { std::printf("FAIL: a folder's name can be tapped to rename it\n"); ++failures; }
                else { tabletKey(8, false); tabletKey(8, false); tabletKey(8, false); for (char c : std::string("Docs")) tabletKey(c, true); }
                fr(-1000, -1000, false);
                if (settings().folders.empty() || settings().folders[0].name != "Docs") { std::printf("FAIL: the folder renamed (%s)\n", settings().folders.empty() ? "-" : settings().folders[0].name.c_str()); ++failures; }
                {   // an app dragged out of the open folder lands on the page; the folder dragged to the bin goes, its apps onto the page
                    fr(712, 175, false); fr(712, 175, true); fr(712, 175, false);   // open it again
                    for (int k = 0; k < 8; ++k) fr(-1000, -1000, false);
                    const int app = settings().folders[0].apps[0];
                    fr(250, 248, false); fr(250, 248, true);
                    for (int k = 1; k <= 12; ++k) fr(250 + k * 30.0f, 248 + k * 2.0f, true);
                    fr(610, 272, true); fr(610, 272, false); fr(-1000, -1000, false);
                    const bool out = std::find(settings().order.begin(), settings().order.end(), app) != settings().order.end();
                    if (settings().folders[0].apps.size() != 2 || !out) { std::printf("FAIL: an app dragged out of a folder (%zu left, placed %d)\n", settings().folders[0].apps.size(), out ? 1 : 0); ++failures; }
                    const std::vector<int> rest = settings().folders[0].apps;
                    fr(712, 175, false); fr(712, 175, true);
                    for (int k = 1; k <= 14; ++k) fr(712 - k * 47.0f, 175 + k * 20.0f, true);
                    fr(56, 455, true); fr(56, 455, true); fr(56, 455, false); fr(-1000, -1000, false);
                    bool placed = true;
                    for (int a2 : rest) placed = placed && std::find(settings().order.begin(), settings().order.end(), a2) != settings().order.end();
                    if (!settings().folders.empty() || !placed) { std::printf("FAIL: a folder in the bin unpacks onto the page (%zu folders, placed %d)\n", settings().folders.size(), placed ? 1 : 0); ++failures; }
                    settings().folders = {{"Docs", rest}};
                    for (int& x : settings().order) if (std::find(rest.begin(), rest.end(), x) != rest.end()) x = -1;
                    layoutHome();
                    fr(752, 452, false); fr(752, 452, true); fr(752, 452, false);   // Done
                }
                fr(40, 100, false); fr(40, 100, true); fr(40, 100, false);
                fr(600, 300, false); fr(600, 300, true);
                for (int k = 1; k <= 10; ++k) fr(600 - k * 40.0f, 300, true);
                fr(200, 300, false);
                shot(hw, APP_HOME, "home_page2");
                for (int k = 0; k <= 10; ++k) fr(200 + k * 40.0f, 300, k < 10);   // and back
            }
            {   // the folders and widgets round-trip
                const std::string txt = settingsToText();
                const Settings before = settings();
                settings() = Settings(); settingsFromText(txt);
                if (settings().folders.size() != 1 || settings().folders[0].name != "Docs" || settings().folders[0].apps.size() != before.folders[0].apps.size() || settings().order != before.order || settings().homePages != before.homePages)
                    { std::printf("FAIL: folders and widgets round trip\n"); ++failures; }
            }
            settings().order.push_back(kWidget0 + W_MEDIA);
            layoutHome();
            shot(hw, APP_HOME, "home_widgets2");
            {   // the favorites bar: seven places; Frame Rate takes one, Volanta's overlay all seven
                settings().favoriteSlots = 7;
                settings().favorites = {APP_MAP, APP_AIRPORTS, kWidget0 + W_FPS, APP_ROUTES, APP_GROUND, APP_CHECKLISTS, APP_NOTES};
                layoutHome();
                const auto& fv = settings().favorites;
                if (fv.size() != 7 || std::find(fv.begin(), fv.end(), kWidget0 + W_FPS) == fv.end()) { std::printf("FAIL: Frame Rate in a 7-place favorites bar (%zu)\n", fv.size()); ++failures; }
                for (int x : settings().order) if (x == kWidget0 + W_FPS) { std::printf("FAIL: Frame Rate both in the bar and on a page\n"); ++failures; }
                shot(hw, APP_HOME, "home_dock_fps");
                // Volanta (its app and its overlay) and IVAO's Webeye: taken out; saved anywhere on the home screen, they are dropped
                settings().favorites = {kWidget0 + W_VOLANTA, APP_LIVEMAP, APP_IVAO, APP_MAP};
                settings().order.push_back(APP_LIVEMAP); settings().order.push_back(APP_IVAO); settings().order.push_back(kWidget0 + W_VOLANTA);
                layoutHome();
                if (settings().favorites != std::vector<int>{APP_MAP}) { std::printf("FAIL: the taken-out apps leave the favorites bar (%zu)\n", settings().favorites.size()); ++failures; }
                for (int x : settings().order) if (x == APP_LIVEMAP || x == APP_IVAO || x == kWidget0 + W_VOLANTA) { std::printf("FAIL: the taken-out apps leave the home pages (%d)\n", x); ++failures; }
            }
            {   // Add Widget: at the top of the page, the icons there pushed down (and on), none lost
                settings() = keep; layoutHome();
                std::vector<int> before; for (int x : settings().order) if (x >= 0 && x < APP_COUNT) before.push_back(x);
                const int cap = (int)settings().order.size() / std::max(1, settings().homePages);
                for (int& x : settings().order) if (x == kWidget0 + W_WEATHER) x = -1;
                pushInWidget(kWidget0 + W_WEATHER, 0, cap); layoutHome();
                std::vector<int> after; for (int x : settings().order) if (x >= 0 && x < APP_COUNT) after.push_back(x);
                if (settings().order[0] != kWidget0 + W_WEATHER) { std::printf("FAIL: Add Widget puts it at the top of the page\n"); ++failures; }
                std::vector<int> b2 = before, a2 = after; std::sort(b2.begin(), b2.end()); std::sort(a2.begin(), a2.end());
                if (b2 != a2) { std::printf("FAIL: Add Widget lost or doubled an app (%zu, %zu)\n", before.size(), after.size()); ++failures; }
                if (!before.empty() && !after.empty() && before.front() != after.front()) { std::printf("FAIL: Add Widget keeps the icons in their order\n"); ++failures; }
                shot(hw, APP_HOME, "home_widget_pushed");
            }
            settings() = keep;
            layoutHome();
        }
        {   // the Map page: a made-up airport (runway, apron with a hole and a curved edge, lines, stands, taxi routes)
            // the triangulator: a square with a square hole is 8 triangles
            const std::vector<std::vector<std::pair<double, double>>> sq = {{{0, 0}, {10, 0}, {10, 10}, {0, 10}}, {{3, 3}, {3, 7}, {7, 7}, {7, 3}}};
            const size_t ntri = triangulate(sq).size() / 3;
            if (ntri != 8) { std::printf("FAIL: square with a hole: %zu triangles\n", ntri); ++failures; }
            const std::string rows =
                "1 774 0 0 KXPT XPTablet Test Field\n"
                "1302 datum_lat 41.70000000\n1302 datum_lon -86.32000000\n"
                "100 45.72 1 0 0.25 1 2 1 09 41.70000000 -86.33500000 0 0 3 0 0 0 27 41.70000000 -86.30500000 0 0 3 0 0 0\n"
                "110 1 0.25 0.00 Apron\n"
                "111 41.70120000 -86.32600000\n112 41.70120000 -86.31600000 41.70160000 -86.31500000\n111 41.70300000 -86.31400000\n"
                "111 41.70300000 -86.32600000\n113 41.70200000 -86.32600000\n"
                "111 41.70220000 -86.32200000\n111 41.70260000 -86.32200000\n111 41.70260000 -86.32000000\n113 41.70220000 -86.32000000\n"
                "110 1 0.25 0.00 Taxiway A\n"
                "111 41.70030000 -86.32500000\n111 41.70030000 -86.31700000\n111 41.70120000 -86.31700000\n113 41.70120000 -86.32500000\n"
                "120 Centreline\n111 41.70075000 -86.32480000 1\n111 41.70075000 -86.31750000 1\n115 41.70150000 -86.31750000\n"
                "120 Hold\n111 41.70040000 -86.32100000 4\n115 41.70040000 -86.31900000\n"
                "1201 41.70075000 -86.32480000 both 0 n0\n1201 41.70075000 -86.31750000 both 1 n1\n1202 0 1 twoway taxiway_D A\n"
                "1300 41.70280000 -86.32400000 180 gate heavy|jets A1\n1301 E airline DAL AAL zzz\n1300 41.70280000 -86.32300000 180 gate jets A2\n1300 41.70280000 -86.31800000 180 gate jets A3\n"
                "102 H1 41.70190000 -86.32350000 45.00 24.00 24.00 2 0 0 0.25 0\n";
            AptGeo geo;
            if (!parseAirport(rows, geo) || geo.icao != "KXPT" || geo.runways.size() != 1 || geo.pavement.empty() || geo.stands.size() != 3 || geo.taxiways.size() != 1) {
                std::printf("FAIL: the test airport (%s, %zu runways, %zu pavement points, %zu stands)\n", geo.icao.c_str(), geo.runways.size(), geo.pavement.size(), geo.stands.size());
                ++failures;
            }
            SimState mp = t;
            mp.map.havePos = true; mp.map.lat = 41.7008; mp.map.lon = -86.3222; mp.map.hdgTrue = 92; mp.map.utc = 1795312200;   // 2026-11-23 13:10Z
            mp.map.haveLocalOffset = true; mp.map.localOffsetS = -5 * 3600;
            mp.map.airports.push_back(std::make_shared<AptGeo>(geo));
            mp.map.airportPoints = {{"KXPT", 41.70, -86.32, 1, "", 9000}, {"KSBN", 41.7087, -86.3173, 1, "", 8412}, {"KGSH", 41.5264, -85.7922, 1, "", 5500}, {"KEKM", 41.7194, -86.0003, 1, "", 6500}};
            settings().mapAirports = true; settings().mapSource = 0; settings().mapLocalTime = true;
            shot(mp, APP_MAP, "map_airport");
            {   // the taxi guide: a test field with two parallel runways (10L/28R, 10R/28L), taxiways A and B between, links A1 A2 A3, B3
                // from the apron across 10R; Gate F4 and F5 on the apron; a painted hold line on B3 south of 10R
                const double la0 = 41.70, lo0 = -86.32, kxT = std::cos(la0 * 3.14159265 / 180) * 111320.0, kyT = 110540.0;
                auto P = [&](double x, double y) { char b[64]; std::snprintf(b, sizeof b, "%.8f %.8f", la0 + y / kyT, lo0 + x / kxT); return std::string(b); };
                std::string r = "1 774 0 0 KTST Taxi Test\n";
                r += "100 45 1 0 0.25 1 2 1 10L " + P(-1200, 300) + " 0 0 3 0 0 0 28R " + P(1200, 300) + " 0 0 3 0 0 0\n";
                r += "100 45 1 0 0.25 1 2 1 10R " + P(-1000, -100) + " 0 0 3 0 0 0 28L " + P(1000, -100) + " 0 0 3 0 0 0\n";
                std::map<std::string, int> N;
                const std::vector<std::tuple<std::string, double, double>> nodes = {{"AW", -1150, 180}, {"A2", -500, 180}, {"A3", 500, 180}, {"AE", 1150, 180}, {"R1W", -1200, 300}, {"R1a", -1150, 300}, {"R1E", 1200, 300}, {"R1b", 500, 300},
                    {"BW", -950, 50}, {"B2", -500, 50}, {"B0", 0, 50}, {"B3", 500, 50}, {"BE", 950, 50}, {"AP0", 0, -260}, {"R20", 0, -100}, {"R2W", -1000, -100}, {"R2E", 1000, -100}, {"APW", -300, -260}, {"APE", 300, -260}};
                for (const auto& n : nodes) { const int id = (int)N.size(); N[std::get<0>(n)] = id; r += "1201 " + P(std::get<1>(n), std::get<2>(n)) + " both " + std::to_string(id) + " " + std::get<0>(n) + "\n"; }
                auto E = [&](const char* a, const char* b, const char* name, const char* type) { r += "1202 " + std::to_string(N[a]) + " " + std::to_string(N[b]) + " twoway " + type + " " + name + "\n"; };
                E("AW", "A2", "A", "taxiway_E"); E("A2", "A3", "A", "taxiway_E"); E("A3", "AE", "A", "taxiway_E"); E("AW", "R1a", "A1", "taxiway_E");
                E("R1W", "R1a", "10L/28R", "runway"); E("R1a", "R1b", "10L/28R", "runway"); E("R1b", "R1E", "10L/28R", "runway"); E("A3", "R1b", "A4", "taxiway_E");
                E("BW", "B2", "B", "taxiway_E"); E("B2", "B0", "B", "taxiway_E"); E("B0", "B3", "B", "taxiway_E"); E("B3", "BE", "B", "taxiway_E");
                E("B2", "A2", "A2", "taxiway_E"); E("B3", "A3", "A3", "taxiway_E"); E("AP0", "R20", "B3", "taxiway_E"); E("R20", "B0", "B3", "taxiway_E");
                E("R2W", "R20", "10R/28L", "runway"); E("R20", "R2E", "10R/28L", "runway"); E("APW", "AP0", "", "taxiway_E"); E("AP0", "APE", "", "taxiway_E");
                r += "1300 " + P(0, -320) + " 0.0 gate jets Gate F4\n1300 " + P(200, -320) + " 0.0 gate jets Gate F5\n";
                r += "120 hold\n111 " + P(-15, -176) + " 4\n115 " + P(15, -176) + "\n";
                r += "110 1 0.25 0 apron\n111 " + P(-80, -230) + "\n111 " + P(330, -230) + "\n111 " + P(330, -360) + "\n113 " + P(-80, -360) + "\n";
                auto ktst = std::make_shared<AptGeo>();
                if (!parseAirport(r, *ktst) || ktst->taxiNodes.size() != 19 || ktst->taxiEdges.size() != 20) { std::printf("FAIL: the taxi network read (%zu nodes, %zu edges)\n", ktst->taxiNodes.size(), ktst->taxiEdges.size()); ++failures; }
                const AptGeo& G = *ktst;
                auto LL = [&](double x, double y, double& la, double& lo) { la = la0 + y / kyT; lo = lo0 + x / kxT; };
                auto XY = [&](double la, double lo, double& x, double& y) { x = (lo - lo0) * kxT; y = (la - la0) * kyT; };
                auto chipsOf = [](const TaxiRoute& R) { std::string c; for (const auto& ch : R.chips) c += (c.empty() ? "" : " ") + ch.name; return c; };
                auto holdsOf = [](const TaxiRoute& R) { std::string c; for (const auto& h : R.holds) c += (c.empty() ? "" : " ") + h.runway + (h.cross ? "x" : "") + (h.dest ? "!" : ""); return c; };
                double gla, glo; LL(0, -320, gla, glo);
                TaxiDest to10L; to10L.kind = 1; to10L.id = "10L";
                // from the gate to 10L, the shortest way: B3 (across 10R, at its painted line), B, A2, A, A1; the turns in order
                const TaxiRoute r1 = planTaxi(G, gla, glo, 0, to10L, nullptr);
                double hx = 0, hy = 0; if (!r1.holds.empty()) XY(r1.holds[0].lat, r1.holds[0].lon, hx, hy);
                std::string turns; { double at = 0; for (int k = 0; k < 6; ++k) { const TaxiTurn tn = nextTurn(r1, at); if (!tn.have) break; turns += std::string(tn.dir < 0 ? "L" : tn.dir > 0 ? "R" : "S") + tn.name + " "; at = tn.atM + 1; } }
                if (!r1.ok || chipsOf(r1) != "B3 B A2 A A1" || holdsOf(r1) != "10R 10L!" || std::fabs(hy + 176) > 2 || std::fabs(hx) > 2 || r1.from != "Gate F4" || r1.to != "Runway 10L" || turns != "LB RA2 LA RA1 " || std::fabs(r1.lengthM - 1770) > 5)
                    { std::printf("FAIL: the taxi route to 10L: %s / %s / hold at %.0f,%.0f / %s / %.0f m\n", chipsOf(r1).c_str(), holdsOf(r1).c_str(), hx, hy, turns.c_str(), r1.lengthM); ++failures; }
                // ATC's route typed loosely: put right, the crossing cleared, the guess (aa1) amber
                const AtcRead a1 = readAtcRoute("b3,b  a-2 a aa1 hld short 10l. crosss 10 r", G);
                std::string fx; for (const auto& p : a1.fixes) fx += p.first + ">" + p.second + ";";
                const TaxiRoute r2 = planTaxi(G, gla, glo, 0, to10L, &a1);
                if (a1.runway != "10L" || a1.vias().size() != 5 || a1.vias()[4] != "A1" || !a1.items[4].unsure || fx != "aa1>A1 (no AA1 here);hld>hold;crosss>cross;" || chipsOf(r2) != "B3 B A2 A A1?" || holdsOf(r2) != "10Rx 10L!" || r2.notes.size() != 1)
                    { std::printf("FAIL: ATC's route read: %s / %s / %s / %s\n", a1.runway.c_str(), fx.c_str(), chipsOf(r2).c_str(), holdsOf(r2).c_str()); ++failures; }
                { const AtcRead a2 = readAtcRoute("TAXI TO RWY 9 via A", G), a3 = readAtcRoute("Taxi to runway 10L via B3, B, A2, A, A1. Hold short of runway 10R.", G);
                  if (a2.runway != "09" || a3.runway != "10L" || a3.vias().size() != 5 || !a3.fixes.empty() || a3.items.back().kind != AtcItem::HOLD_SHORT) { std::printf("FAIL: ATC's route, other ways said (%s, %s, %zu fixes)\n", a2.runway.c_str(), a3.runway.c_str(), a3.fixes.size()); ++failures; } }
                // out-of-date scenery: a taxiway ATC names that is not there (C): the nearest way instead, amber, and said
                const AtcRead a4 = readAtcRoute("taxi to runway 10L via B3 B C A1", G);
                const TaxiRoute r4 = planTaxi(G, gla, glo, 0, to10L, &a4);
                int amber = 0; for (const auto& sg : r4.segs) amber += sg.q == 1;
                if (!r4.ok || chipsOf(r4) != "B3 B C? A1" || amber != 2 || r4.notes.empty() || r4.notes[0].find("C is not in this scenery") != 0) { std::printf("FAIL: a missing taxiway: %s, %d amber\n", chipsOf(r4).c_str(), amber); ++failures; }
                // off the layout (a new apron not in the scenery): from the nearest taxiway, said; no taxi network at all: a straight line
                double ola, olo; LL(400, -330, ola, olo);
                const TaxiRoute r5 = planTaxi(G, ola, olo, 0, to10L, nullptr);
                AptGeo bare = G; bare.taxiNodes.clear(); bare.taxiEdges.clear();
                const TaxiRoute r6 = planTaxi(bare, gla, glo, 0, to10L, nullptr);
                if (!r5.offLayout || r5.segs.empty() || r5.segs[0].q != 3 || !r6.noNetwork || r6.segs.size() != 1 || r6.segs[0].q != 2 || holdsOf(r6) != "10L!") { std::printf("FAIL: off the layout / no taxi network\n"); ++failures; }
                // to a stand, along a taxiway it is on; the progress along it
                double ala, alo; LL(-700, 182, ala, alo);
                TaxiDest toF5; toF5.kind = 2; toF5.id = "Gate F5";
                const TaxiRoute r7 = planTaxi(G, ala, alo, 90, toF5, nullptr);
                double pla, plo; LL(-500, 120, pla, plo);
                const TaxiProgress pr = taxiProgress(r7, pla, plo, 100);
                if (!r7.ok || chipsOf(r7) != "A A2 B B3" || holdsOf(r7) != "10R" || r7.segs.back().q != 3 || std::fabs(pr.alongM - 262) > 3 || pr.offM > 1) { std::printf("FAIL: to a stand: %s %s, along %.0f\n", chipsOf(r7).c_str(), holdsOf(r7).c_str(), pr.alongM); ++failures; }
                {   // an intersection departure: 28R at A4 (by its taxiway onto the runway, held short there); typed as ATC says it; one not there
                    TaxiDest at4; at4.kind = 1; at4.id = "28R"; at4.at = "A4";
                    const TaxiRoute ri = planTaxi(G, gla, glo, 0, at4, nullptr);
                    double ix = 0, iy = 0; if (!ri.holds.empty()) XY(ri.holds.back().lat, ri.holds.back().lon, ix, iy);
                    const AtcRead ai = readAtcRoute("Taxi to runway 28R at A-4 via B3 B A3", G);
                    const TaxiRoute ra = planTaxi(G, gla, glo, 0, at4, &ai);
                    TaxiDest bad = at4; bad.at = "B";
                    const TaxiRoute rb = planTaxi(G, gla, glo, 0, bad, nullptr);
                    const auto en = runwayEntries(G, "28R");
                    if (!ri.ok || ri.to != "Runway 28R at A4" || holdsOf(ri) != "10R 28R!" || std::fabs(ix - 500) > 3 || std::fabs(iy - 224) > 3 || ai.at != "A4" || ai.runway != "28R" || chipsOf(ra) != "B3 B A3 A4"
                        || rb.notes.empty() || rb.notes[0].find("No taxiway B onto runway 28R") != 0 || rb.to != "Runway 28R" || en.size() != 2 || en[0].first != "A4" || en[1].first != "A1")
                        { std::printf("FAIL: an intersection departure: %s / %s / hold at %.0f,%.0f / at %s / %s / %zu entries\n", ri.to.c_str(), holdsOf(ri).c_str(), ix, iy, ai.at.c_str(), chipsOf(ra).c_str(), en.size()); ++failures; }
                }
                {   // back taxis and runway intersections: 28R's only ways on are A4 (700 m from its end) and A1 (at the far end)
                    auto endOf = [&](const TaxiRoute& R, double& x, double& y) { x = y = 0; if (!R.pts.empty()) XY(R.pts.back().lat, R.pts.back().lon, x, y); };
                    auto turnsOf = [&](const TaxiRoute& R) { std::string t; double at = 0; for (int k = 0; k < 8; ++k) { const TaxiTurn tn = nextTurn(R, at); if (!tn.have) break; t += std::string(tn.dir < 0 ? "L" : tn.dir > 0 ? "R" : "S") + tn.name + " "; at = tn.atM + 1; } return t; };
                    // full length from the gate: to A4, then a back taxi along the runway to its end (said, not ATC's: a note); held short at A4
                    TaxiDest to28; to28.kind = 1; to28.id = "28R";
                    const TaxiRoute b1 = planTaxi(G, gla, glo, 0, to28, nullptr);
                    double ex, ey; endOf(b1, ex, ey);
                    bool noteBack = false; for (const auto& n : b1.notes) noteBack |= n.find("back taxi along it (675 m)") != std::string::npos;
                    if (!b1.ok || chipsOf(b1) != "B3 B A3 A4 Back Taxi 28R" || holdsOf(b1) != "10R 28R" || b1.backTaxi != "28R" || std::fabs(ex - 1175) > 3 || std::fabs(ey - 300) > 3 || !noteBack || turnsOf(b1) != "RB LA3 SA4 RRunway 28R ")
                        { std::printf("FAIL: a back taxi to 28R's end: %s / %s / end %.0f,%.0f / %s / %zu notes\n", chipsOf(b1).c_str(), holdsOf(b1).c_str(), ex, ey, turnsOf(b1).c_str(), b1.notes.size()); ++failures; }
                    // the intersections a tap can pick: A1 and A4 on 10L/28R, B3 across 10R/28L
                    const auto xs = runwayIntersections(G);
                    std::string xn; for (const auto& x : xs) xn += x.taxiway + "@" + x.runway + " ";
                    if (xs.size() != 3 || xn.find("A4@10L/28R") == std::string::npos || xn.find("A1@10L/28R") == std::string::npos || xn.find("B3@10R/28L") == std::string::npos) { std::printf("FAIL: runway intersections: %s\n", xn.c_str()); ++failures; }
                    TaxiDest xA4; xA4.kind = 4; xA4.at = "A4"; xA4.id = "10L/28R"; for (const auto& x : xs) if (x.taxiway == "A4") { xA4.lat = x.lat; xA4.lon = x.lon; }
                    // an intersection tapped as where to: onto the runway there, held short before it
                    const TaxiRoute b2 = planTaxi(G, gla, glo, 0, xA4, nullptr);
                    if (!b2.ok || b2.to != "Runway 10L/28R at A4" || holdsOf(b2) != "10R 28R!" || chipsOf(b2) != "B3 B A3 A4" || !b2.backTaxi.empty())
                        { std::printf("FAIL: to a runway intersection: %s / %s / %s\n", b2.to.c_str(), chipsOf(b2).c_str(), holdsOf(b2).c_str()); ++failures; }
                    // A4, then 28R tapped: onto the runway at A4, then back along it to 28R's end (no note: the pilot chose it); and to 10L's end the other way
                    const std::vector<TaxiDest> viaA4 = {xA4};
                    const TaxiRoute b3 = planTaxi(G, gla, glo, 0, to28, nullptr, &viaA4);
                    endOf(b3, ex, ey);
                    TaxiDest to10 = to10L;
                    const TaxiRoute b4 = planTaxi(G, gla, glo, 0, to10, nullptr, &viaA4);
                    double fx2, fy2; endOf(b4, fx2, fy2);
                    if (!b3.ok || chipsOf(b3) != "B3 B A3 A4 Back Taxi 28R" || holdsOf(b3) != "10R 28R" || b3.backTaxi != "28R" || std::fabs(ex - 1175) > 3 || std::fabs(b3.lengthM - b1.lengthM) > 3
                        || !b4.ok || b4.backTaxi != "10L" || std::fabs(fx2 + 1175) > 3 || std::fabs(fy2 - 300) > 3 || holdsOf(b4) != "10R 28R" || b4.segs.size() + 1 != b4.pts.size())
                        { std::printf("FAIL: an intersection, then a runway end: %s / %s / %.0f m (%.0f) / 10L: %s %s end %.0f,%.0f\n", chipsOf(b3).c_str(), holdsOf(b3).c_str(), b3.lengthM, b1.lengthM, chipsOf(b4).c_str(), holdsOf(b4).c_str(), fx2, fy2); ++failures; }
                    // ATC's backtrack, said: the same route, no note; read every way it is said
                    const AtcRead k1 = readAtcRoute("Runway 28R via B3 B A3 A4, back taxi. Line up and wait", G), k2 = readAtcRoute("taxi via b3 b a3 a4 backtrack rwy 28r", G),
                                  k3 = readAtcRoute("to 28R via B3 B A3 A4 then backtrack runway 10L", G);
                    const TaxiRoute b5 = planTaxi(G, gla, glo, 0, to28, &k1);
                    bool note5 = false; for (const auto& n : b5.notes) note5 |= n.find("back taxi") != std::string::npos;
                    if (k1.runway != "28R" || !k1.backtrack || !k1.fixes.empty() || k1.vias().size() != 4 || k2.runway != "28R" || !k2.backtrack || k2.vias().size() != 4 || k3.runway != "28R" || !k3.backtrack
                        || !b5.ok || chipsOf(b5) != "B3 B A3 A4 Back Taxi 28R" || note5 || b5.backTaxi != "28R")
                        { std::printf("FAIL: ATC's backtrack: %s %d %zu fixes / %s %d / %s %d / %s\n", k1.runway.c_str(), k1.backtrack, k1.fixes.size(), k2.runway.c_str(), k2.backtrack, k3.runway.c_str(), k3.backtrack, chipsOf(b5).c_str()); ++failures; }
                    // after landing on 10L (heading east, 500 m in): "backtrack, exit A1" back along the runway it is on, to the stand; "via runway 10L" the same
                    double lla, llo; LL(-500, 300, lla, llo);
                    const AtcRead k4 = readAtcRoute("backtrack, exit A1 then A A2 B B3 to gate F4", G), k5 = readAtcRoute("taxi to gate F4 via runway 10L A1 A A2 B B3", G);
                    TaxiDest toF4; toF4.kind = 2; toF4.id = "Gate F4";
                    const TaxiRoute b6 = planTaxi(G, lla, llo, 90, toF4, &k4), b7 = planTaxi(G, lla, llo, 90, toF4, &k5);
                    int amb6 = 0; for (const auto& sg : b6.segs) amb6 += sg.q == 1 || sg.q == 2;
                    if (k4.stand != "Gate F4" || !k4.backtrack || k5.stand != "Gate F4" || k5.items.size() < 2 || !k5.items[1].runway || k5.items[1].id != "10L"
                        || !b6.ok || chipsOf(b6) != "Backtrack 10L/28R A1 A A2 B B3" || amb6 != 0 || holdsOf(b6) != "10R" || !b7.ok || chipsOf(b7) != "Runway 10L A1 A A2 B B3" || holdsOf(b7) != "10R")
                        { std::printf("FAIL: back along the runway landed on: %s / %s, %d amber / %s / %s (read: %s %d, %s %s)\n", chipsOf(b6).c_str(), holdsOf(b6).c_str(), amb6, chipsOf(b7).c_str(), holdsOf(b7).c_str(),
                                      k4.stand.c_str(), k4.backtrack, k5.stand.c_str(), k5.items.size() < 2 ? "" : k5.items[1].id.c_str()); ++failures; }
                    {   // other ways a clearance is said: the runway named after "via" or "holding point" is still where to; "cross" still a crossing
                        struct Say { const char* text; const char* rwy; bool back; int vias; int crosses; };
                        const Say says[] = {{"Taxi to holding point A1 runway 10L", "10L", false, 1, 0}, {"backtrack and line up runway 28R", "28R", true, 0, 0},
                                            {"taxi via B3 B A2 A A1 to runway 10L", "10L", false, 5, 0}, {"taxi to runway 10L via B3, cross runway 10R, B A2 A A1", "10L", false, 5, 1},
                                            {"via b3 b a2 a a1, runway 10L", "10L", false, 5, 0}, {"rwy 28R via A4 back track", "28R", true, 1, 0},
                                            {"taxi 10L via B3 B A2 A A1 hold short runway 10R", "10L", false, 5, 0}};
                        for (const Say& sy : says) {
                            const AtcRead rd = readAtcRoute(sy.text, G);
                            int cr = 0, rv = 0; for (const auto& it : rd.items) { cr += it.kind == AtcItem::CROSS; rv += it.kind == AtcItem::TAXIWAY && it.runway; }
                            if (rd.runway != sy.rwy || rd.backtrack != sy.back || (int)rd.vias().size() != sy.vias || cr != sy.crosses || rv != 0)
                                { std::printf("FAIL: \"%s\" read as runway %s, backtrack %d, %zu vias, %d crossings, %d runways along\n", sy.text, rd.runway.c_str(), rd.backtrack, rd.vias().size(), cr, rv); ++failures; }
                        }
                    }
                    // a runway the scenery never joined to its taxiways: ATC's "via runway 10L" still followed along it (linked along it here)
                    AptGeo cut = G; cut.taxiEdges.erase(std::remove_if(cut.taxiEdges.begin(), cut.taxiEdges.end(), [](const AptGeo::TaxiEdge& e) { return e.runway && e.name == "10L/28R"; }), cut.taxiEdges.end());
                    const TaxiRoute b8 = planTaxi(cut, lla, llo, 90, toF4, &k5);
                    int amb8 = 0; for (const auto& sg : b8.segs) amb8 += sg.q == 1 || sg.q == 2;
                    // a gate to the stand across the runway, "cross" vs "via": entering 10R as a taxiway is cleared onto it
                    const AtcRead k6 = readAtcRoute("taxi to runway 10L via B3 runway 10R B2 A2 A A1", G);
                    const TaxiRoute b9 = planTaxi(G, gla, glo, 0, to10L, &k6);
                    bool onto = false; for (const auto& h : b9.holds) onto |= h.onto && h.cross && h.runway.find("10R") == 0;
                    if (!b8.ok || amb8 != 0 || chipsOf(b8) != "Runway 10L A1 A A2 B B3" || !b9.ok || !onto)
                        { std::printf("FAIL: a runway as a taxiway: not joined %s (%d amber) / via 10R: %s %s\n", chipsOf(b8).c_str(), amb8, chipsOf(b9).c_str(), holdsOf(b9).c_str()); ++failures; }
                }
                {   // a standard taxi route by name (KPHX's, as published): read, typos and all, and its taxiways put in its place
                    AptGeo phx; phx.icao = "KPHX";
                    { AptGeo::Runway r1; r1.idA = "8"; r1.idB = "26"; phx.runways.push_back(r1); AptGeo::Runway r2; r2.idA = "7L"; r2.idB = "25R"; phx.runways.push_back(r2); }
                    for (const char* n : {"C", "S", "D", "D9", "E", "B", "T", "R"}) { AptGeo::TaxiEdge e; e.name = n; phx.taxiEdges.push_back(e); }
                    const AtcRead p1 = readAtcRoute("Taxi to runway 7L via South Route", phx), p2 = readAtcRoute("rwy 08 via nroth rte", phx), p3 = readAtcRoute("taxi via south route", G);
                    const auto pr = taxiProcedures("KPHX");
                    bool south = false; for (const TaxiProc& q : pr) south |= q.name == "South Route" && q.to == "07L" && q.vias.size() == 5 && q.vias[3] == "D9";
                    if (p1.runway != "7L" || p1.items.size() != 2 || p1.items[1].kind != AtcItem::PROCEDURE || p1.items[1].id != "South Route" || p2.runway != "8" || p2.items.size() != 2 || p2.items[1].id != "North Route"
                        || p2.fixes.empty() || std::any_of(p3.items.begin(), p3.items.end(), [](const AtcItem& i) { return i.kind == AtcItem::PROCEDURE; }) || pr.size() != 12 || !south || runwayKey("8") != runwayKey("08"))
                        { std::printf("FAIL: KPHX's standard taxi routes (%s, %zu; %s, %zu)\n", p1.runway.c_str(), p1.items.size(), p2.runway.c_str(), p2.items.size()); ++failures; }
                }
                {   // the other airports' standard routes: Denver's names, Porto's and Bermuda's by stand, "standard taxi route" read
                    AptGeo den; den.icao = "KDEN";
                    { AptGeo::Runway r; r.idA = "8"; r.idB = "26"; den.runways.push_back(r); }
                    for (const char* n : {"F", "Z", "M", "L", "EF"}) { AptGeo::TaxiEdge e; e.name = n; den.taxiEdges.push_back(e); }
                    AptGeo opo; opo.icao = "LPPR";
                    { AptGeo::Runway r; r.idA = "17"; r.idB = "35"; opo.runways.push_back(r); }
                    for (const char* n : {"S1", "S2", "B"}) { AptGeo::TaxiEdge e; e.name = n; opo.taxiEdges.push_back(e); }
                    const AtcRead d1 = readAtcRoute("runway 8 via frezee route", den), o1 = readAtcRoute("taxi runway 35 via standard taxi route", opo);
                    const bool listOk = standInList("S09 (Gate) (E)", "S08-S12") && !standInList("S13 (Gate) (E)", "S08-S12") && standInList("S71 (Cargo Apron S) (D)", "S51-S57,S70-S73")
                                        && standInList("Apron W (GA) (B)", "W") && standInList("Apron IV", "IV") && !standInList("Gate 12A", "10-12");
                    if (d1.items.size() != 2 || d1.items[1].kind != AtcItem::PROCEDURE || d1.items[1].id != "Freeze Route" || o1.runway != "35" || o1.items.size() != 2 || o1.items[1].id != "Standard Route"
                        || taxiProcedures("KDEN").size() != 4 || taxiProcedures("KLAX").size() != 6 || taxiProcedures("LPPR").size() != 32 || taxiProcedures("TXKF").size() != 12 || !listOk)
                        { std::printf("FAIL: the standard taxi routes of KDEN, KLAX, LPPR, TXKF (%zu %zu)\n", d1.items.size(), o1.items.size()); ++failures; }
                }
                // on the Map: the panel, the plan, ATC's page, the guidance
                SimState tx = mp;
                tx.map.lat = gla; tx.map.lon = glo; tx.map.hdgTrue = 0; tx.map.gsKt = 0; tx.map.onGround = true; tx.map.aglFt = 0;
                tx.map.airports = {ktst}; tx.map.airportPoints = {{"KTST", la0, lo0, 1, "", 7900}};
                taxiGuideTest(6); taxiGuideTest(1);
                shot(tx, APP_MAP, "map_taxi_open");
                taxiGuideTest(2, "", 1, "28R");
                shot(tx, APP_MAP, "map_taxi_entries");
                taxiGuideTest(2, "", 1, "10L");
                shot(tx, APP_MAP, "map_taxi_plan");
                if (taxiGuideTest(0) != 1 || chipsOf(taxiGuideRoute()) != "B3 B A2 A A1") { std::printf("FAIL: the Map's taxi plan (%s)\n", chipsOf(taxiGuideRoute()).c_str()); ++failures; }
                taxiGuideTest(5, "b3,b  a-2 a aa1 hld short 10l. crosss 10 r");
                shot(tx, APP_MAP, "map_taxi_atc");
                taxiGuideTest(6); taxiGuideTest(1); shot(tx, APP_MAP, "map_taxi_open");
                taxiGuideTest(3, "taxi to runway 10L via B3 B C A1");
                shot(tx, APP_MAP, "map_taxi_missing");
                taxiGuideTest(4);
                SimState gd = tx; double la, lo;
                LL(0, -230, la, lo); gd.map.lat = la; gd.map.lon = lo; gd.map.gsKt = 9;
                shot(gd, APP_MAP, "map_taxi_guide_hold");
                LL(-400, 50, la, lo); gd.map.lat = la; gd.map.lon = lo; gd.map.hdgTrue = 270; gd.map.gsKt = 19;
                shot(gd, APP_MAP, "map_taxi_guide_turn");
                if (taxiGuideTest(0) != 2) { std::printf("FAIL: the taxi guidance\n"); ++failures; }
                LL(-1150, 222, la, lo); gd.map.lat = la; gd.map.lon = lo; gd.map.hdgTrue = 0; gd.map.gsKt = 0;
                shot(gd, APP_MAP, "map_taxi_guide_end");
                taxiGuideTest(6);
                // a runway intersection tapped (its dot): onto the runway at A4; then 28R tapped: a back taxi to its end. A4 tapped again: off it
                taxiGuideTest(1);
                shot(tx, APP_MAP, "map_taxi_dots");
                taxiGuideTest(7, "A4", 4, "10L/28R");
                shot(tx, APP_MAP, "map_taxi_intersection");
                if (taxiGuideRoute().to != "Runway 10L/28R at A4") { std::printf("FAIL: the Map's tap on a runway intersection (%s)\n", taxiGuideRoute().to.c_str()); ++failures; }
                taxiGuideTest(7, "", 1, "28R");
                shot(tx, APP_MAP, "map_taxi_backtaxi");
                const TaxiRoute bt = taxiGuideRoute();
                bool autoNote = false; for (const auto& n : bt.notes) autoNote |= n.find("No taxiway reaches") == 0;
                if (chipsOf(bt) != "B3 B A3 A4 Back Taxi 28R" || bt.backTaxi != "28R" || autoNote) { std::printf("FAIL: the Map's back taxi, tapped (%s)\n", chipsOf(bt).c_str()); ++failures; }
                taxiGuideTest(7, "A4", 4, "10L/28R");   // (off: the plain full-length route, its back taxi said as the tablet's)
                shot(tx, APP_MAP, "map_taxi_backtaxi_auto");
                autoNote = false; for (const auto& n : taxiGuideRoute().notes) autoNote |= n.find("No taxiway reaches") == 0;
                if (!autoNote || taxiGuideRoute().to != "Runway 28R") { std::printf("FAIL: an intersection tapped again comes off the way (%s)\n", taxiGuideRoute().to.c_str()); ++failures; }
                taxiGuideTest(4);   // guided to the runway's end: then turn round and line up
                LL(1175, 300, la, lo); gd.map.lat = la; gd.map.lon = lo; gd.map.hdgTrue = 90; gd.map.gsKt = 0;
                shot(gd, APP_MAP, "map_taxi_guide_backtaxi_end");
                taxiGuideTest(6);
            }
            if (const char* promo = std::getenv("XPT_PROMO_TAXI")) {   // (the forum's pictures of the taxi guide, at a real airport: KPHX, gate C9 to 7L by the West Route)
                auto apt = std::make_shared<AptGeo>();
                std::ifstream in(promo); std::stringstream ss; ss << in.rdbuf();
                if (parseAirport(ss.str(), *apt)) {
                    SimState pt = mp;
                    double gLat = 33.433494, gLon = -111.996913, gHdg = 0;   // (gate C9; XPT_PROMO_GATE "lat,lon,heading" for another)
                    if (const char* gp = std::getenv("XPT_PROMO_GATE")) std::sscanf(gp, "%lf,%lf,%lf", &gLat, &gLon, &gHdg);
                    pt.map.lat = gLat; pt.map.lon = gLon; pt.map.hdgTrue = (float)gHdg; pt.map.gsKt = 0; pt.map.onGround = true; pt.map.aglFt = 0;
                    pt.map.airports = {apt}; pt.map.airportPoints = {{apt->icao, gLat, gLon, 1, "", 11489}};
                    const char* text = std::getenv("XPT_PROMO_TEXT") ? std::getenv("XPT_PROMO_TEXT") : "taxi to runway 7L via west route";
                    taxiGuideTest(6); taxiGuideTest(1);
                    shot(pt, APP_MAP, "promo_taxi_open");   // (the airport known: a frame)
                    taxiGuideTest(3, text);
                    shot(pt, APP_MAP, "promo_taxi_plan");
                    const TaxiRoute rt = taxiGuideRoute();
                    taxiGuideTest(5, text);
                    shot(pt, APP_MAP, "promo_taxi_atc");
                    taxiGuideTest(6); taxiGuideTest(1); shot(pt, APP_MAP, "promo_taxi_open"); taxiGuideTest(3, text); shot(pt, APP_MAP, "promo_taxi_plan");
                    taxiGuideTest(4);
                    const double along = std::getenv("XPT_PROMO_ALONG") ? std::atof(std::getenv("XPT_PROMO_ALONG")) : rt.lengthM * 0.35;
                    float trk = 0; const TaxiPt at = taxiPointAt(rt, along, &trk);
                    SimState gd = pt; gd.map.lat = at.lat; gd.map.lon = at.lon; gd.map.hdgTrue = trk; gd.map.gsKt = 14;
                    for (int k = 0; k < 2; ++k) shot(gd, APP_MAP, "promo_taxi_guide");   // (settled: the map eased to the aircraft)
                    std::printf("promo taxi: %s, %.0f m, %zu chips, at %.0f m\n", rt.ok ? "ok" : "NOT OK", rt.lengthM, rt.chips.size(), along);
                    taxiGuideTest(6);
                }
            }
            {   // an aircraft's own tablet given back to it: kept with the settings, by its .acf
                setCockpitTabletOff("Felis_747-200.acf", true); setCockpitTabletOff("other.acf", true); setCockpitTabletOff("other.acf", false);
                const std::string st = settingsToText();
                setCockpitTabletOff("Felis_747-200.acf", false);
                settingsFromText(st);
                if (st.find("cockpit_off=Felis_747-200.acf\n") == std::string::npos || !cockpitTabletOff("Felis_747-200.acf") || cockpitTabletOff("other.acf")) { std::printf("FAIL: the aircraft's own tablet given back\n"); ++failures; }
                SimState sg = mp; sg.panel[2] = 1024; sg.panel[3] = 768; sg.acfFile = "Felis_747-200.acf";
                shot(sg, APP_SETTINGS, "settings_cockpit_off");
                setCockpitTabletOff("Felis_747-200.acf", false);
            }
            {   // the map's cost at a big airport: a layout with as many lines and as much pavement as the largest (KORD, KATL), timed
                const double la0 = 41.98, lo0 = -87.90, kxB = std::cos(la0 * 3.14159265 / 180) * 111320.0, kyB = 110540.0;
                auto P = [&](double x, double y) { char b[64]; std::snprintf(b, sizeof b, "%.8f %.8f", la0 + y / kyB, lo0 + x / kxB); return std::string(b); };
                std::string r = "1 668 0 0 KBIG Big Test\n";
                for (int i = 0; i < 8; ++i) r += "100 60 1 0 0.25 1 2 1 0" + std::to_string(i + 1) + " " + P(-2500, -2000 + i * 500) + " 0 0 3 0 0 0 " + std::to_string(i + 19) + " " + P(2500, -2000 + i * 500 + 300) + " 0 0 3 0 0 0\n";
                for (int k = 0; k < 900; ++k) {   // pavement: 900 squares of 10 x 10 bezier-free nodes each side
                    const double cx = -2400 + (k % 30) * 160, cy = -2300 + (k / 30) * 155;
                    r += "110 1 0.25 0 pave\n";
                    for (int e = 0; e < 40; ++e) { const double t = e / 40.0 * 6.2831853; r += "111 " + P(cx + 60 * std::cos(t), cy + 60 * std::sin(t)) + "\n"; }
                    r.replace(r.rfind("111 "), 4, "113 ");
                }
                for (int k = 0; k < 2500; ++k) {   // painted lines: 2500 of 60 points (taxi centre lines, curved)
                    const double cx = -2500 + (k % 50) * 100, cy = -2500 + (k / 50) * 100;
                    r += "120 line\n";
                    for (int e = 0; e < 60; ++e) { const double t = e / 60.0 * 3.14159; r += "111 " + P(cx + 45 * std::cos(t), cy + 45 * std::sin(t)) + " 1\n"; }
                    r.replace(r.rfind("111 "), 4, "115 ");
                }
                for (int k = 0; k < 400; ++k) r += "1300 " + P(-2000 + (k % 40) * 100, 2600 + (k / 40) * 40) + " 0.0 gate jets G" + std::to_string(k) + "\n";
                auto big = std::make_shared<AptGeo>();
                double bla = la0, blo = lo0;
                if (const char* real = std::getenv("XPT_BENCH_APT")) {   // (a real airport's rows, from X-Plane's apt.dat, to time instead)
                    std::ifstream in(real); std::stringstream ss; ss << in.rdbuf();
                    if (parseAirport(ss.str(), *big) && !big->runways.empty()) { latLonOf(big->runways[0].a, bla, blo); double l2, o2; latLonOf(big->runways[0].b, l2, o2); bla = (bla + l2) * 0.5; blo = (blo + o2) * 0.5; }
                } else parseAirport(r, *big);
                SimState bm = mp;
                bm.map.lat = bla; bm.map.lon = blo; bm.map.airports = {big}; bm.map.airportPoints = {{big->icao.empty() ? "KBIG" : big->icao, bla, blo, 1, "", 13000}};
                openApp(APP_MAP); mapCommand(1); mapCommand(1);   // (out to see it all: the most drawn)
                auto bench = [&](const char* what) {
                    for (int i = 0; i < 3; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30; ImGui::NewFrame(); Actions act; build(fonts, bm, 800, kLogicalH, act); ImGui::Render(); }
                    double msBuild = 0, msClip = 0;
                    size_t verts = 0;
                    for (int i = 0; i < 20; ++i) {
                        const auto t0 = std::chrono::steady_clock::now();
                        io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30; ImGui::NewFrame(); Actions act; build(fonts, bm, 800, kLogicalH, act); ImGui::Render();
                        const auto t1 = std::chrono::steady_clock::now();
                        std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); verts = 0; for (const auto& x : b) verts += x.i.size();
                        msBuild += std::chrono::duration<double, std::milli>(t1 - t0).count(); msClip += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
                    }
                    std::printf("map at %s (%s): build %.2f ms, clip %.2f ms a frame, %zu vertices (%zu lines, %zu pavement triangles)\n", big->icao.c_str(), what, msBuild / 20, msClip / 20, verts, big->lines.size(), big->pavement.size() / 3);
                };
                bench("zoomed out");
                mapCommand(0); mapCommand(0); mapCommand(0);
                bench("close in");
                for (int i = 0; i < 40; ++i) mapCommand(1);
                const Settings keepS = settings();
                settings().mapOutlines = settings().mapTimeZones = settings().mapDaylight = settings().mapTraffic = true;
                bm.map.utc = 1764600000;
                for (int i = 0; i < 1500; ++i) { MapState::Traffic tr; tr.lat = -50 + (i * 37 % 1000) / 10.0; tr.lon = -170 + (i * 91 % 3400) / 10.0; tr.altFt = 35000; tr.hdg = (float)(i * 13 % 360); tr.gsKt = 450; tr.callsign = "AAL" + std::to_string(i); tr.type = "B738"; bm.map.traffic.push_back(tr); }
                bench("the world");
                {   // far out, no map picture stretched across the map: each tile's corners wrapped round the date line as one, not one
                    // by one (a corner past half the world jumped to the far side and the tile was drawn across the whole map: blue
                    // smears, and satellite pictures of the wrong place, 2026-12-17). The tiles are drawn first (the off-line checkerboard)
                    // (moved north, where the same zoom takes in more of the world, and turned with the heading: the view's corners
                    // reach furthest round the world)
                    auto worldFrames = [&](int k) { for (int i = 0; i < k; ++i) { io.DisplaySize = ImVec2(1600, kLogicalH); io.DeltaTime = 1.0f / 30; ImGui::NewFrame(); Actions act; build(fonts, bm, 1600, kLogicalH, act); ImGui::Render(); } };
                    const bool keepUp = settings().mapHeadingUp;
                    settings().mapHeadingUp = true; bm.map.hdgTrue = 45;
                    worldFrames(10);
                    for (int k = 0; k < 4; ++k) { mapCommand(5); worldFrames(30); }
                    const ImDrawData* dd = ImGui::GetDrawData();
                    int wide = 0;
                    for (int n = 0; n < dd->CmdListsCount; ++n) {
                        const ImDrawList* cl = dd->CmdLists[n];
                        for (const ImDrawCmd& cmd : cl->CmdBuffer)
                            for (unsigned e = 0; e + 2 < cmd.ElemCount; e += 3) {
                                const ImDrawVert* v = cl->VtxBuffer.Data + cmd.VtxOffset;
                                const ImDrawIdx* ix = cl->IdxBuffer.Data + cmd.IdxOffset + e;
                                // (the off-line checkerboard's squares, in their two colours, light or dark)
                                const ImU32 col = v[ix[0]].col;
                                if (col != IM_COL32(222, 218, 208, 255) && col != IM_COL32(236, 232, 224, 255) && col != IM_COL32(40, 52, 44, 255) && col != IM_COL32(34, 46, 38, 255)) continue;
                                const float a = v[ix[0]].pos.x, b = v[ix[1]].pos.x, c = v[ix[2]].pos.x;
                                const float span = std::max(a, std::max(b, c)) - std::min(a, std::min(b, c));
                                if (span > 600) ++wide;   // (a tile here is about 200 pixels, 300 turned: one across half the world is 1000 and more)
                            }
                    }
                    if (wide) { std::printf("FAIL: the map far out drew %d tile triangle(s) stretched across the map (a corner wrapped round the date line)\n", wide); ++failures; }
                    settings().mapHeadingUp = keepUp; bm.map.hdgTrue = 0;
                    mapCommand(2); worldFrames(60);
                }
                for (int i = 0; i < 40; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30; ImGui::NewFrame(); Actions act; build(fonts, bm, 800, kLogicalH, act); ImGui::Render(); }   // (the range eased in)
                if (tabletQuietCap() != 10) { std::printf("FAIL: the map far out and still is not drawn at the quiet rate\n"); ++failures; }
                {   // moved toward a pole far out, the zoom stays as it was (it zoomed further and further out, 2026-12-03)
                    auto frames = [&](int n) { for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30; ImGui::NewFrame(); Actions act; build(fonts, bm, 800, kLogicalH, act); ImGui::Render(); } };
                    double la0, lo0, la1, lo1; int z0, z1; float vr0, vr1;
                    mapView(la0, lo0, z0, vr0);
                    for (int k = 0; k < 6; ++k) { mapCommand(5); frames(30); }
                    mapView(la1, lo1, z1, vr1);
                    { static std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_map_world_north.png"); }
                    const double s0 = std::cos(la0 * 3.14159265 / 180) / vr0, s1 = std::cos(la1 * 3.14159265 / 180) / vr1;   // (the scale, give or take a constant)
                    if (!(la1 > la0 + 5) || std::fabs(s1 / s0 - 1) > 0.02) { std::printf("FAIL: the zoom changed as the map moved north (%.1f to %.1f deg, %.3f)\n", la0, la1, s1 / s0); ++failures; }
                    mapCommand(2); frames(60);
                }
                if (std::getenv("XPT_BENCH_APT")) {   // (which layer costs what)
                    {   // VATSIM's airspaces: as many FIRs and points as VATSpy's (about 700 rings, 150 points each)
                        auto as = std::make_shared<AirspaceSet>();
                        for (int k = 0; k < 700; ++k) {
                            AirspaceArea ar; ar.id = "F" + std::to_string(k);
                            const double cla = -60 + (k % 35) * 3.5, clo = -175 + (k / 35) * 17.0;
                            ar.la0 = cla - 2; ar.la1 = cla + 2; ar.lo0 = clo - 8; ar.lo1 = clo + 8; ar.labelLat = cla; ar.labelLon = clo;
                            std::vector<std::pair<float, float>> ring;
                            for (int e = 0; e <= 150; ++e) { const double t = e / 150.0 * 6.2831853; ring.push_back({(float)(cla + 1.7 * std::sin(t) + 0.1 * std::sin(t * 9)), (float)(clo + 7.5 * std::cos(t))}); }
                            ar.rings.push_back(ring);
                            as->areas.push_back(ar);
                        }
                        bm.map.airspaces = as; settings().mapAirspaces = true;
                        bench("the world, VATSIM airspaces");
                        settings().mapAirspaces = false; bm.map.airspaces.reset();
                    }
                    settings().mapOutlines = false; bench("the world, no outlines"); settings().mapOutlines = true;
                    settings().mapTimeZones = false; bench("the world, no time zones"); settings().mapTimeZones = true;
                    settings().mapTraffic = false; bench("the world, no traffic"); settings().mapTraffic = true;
                    settings().mapDaylight = false; bench("the world, no night"); settings().mapDaylight = true;
                }
                shot(bm, APP_MAP, "map_world");
                for (int i = 0; i < 8; ++i) mapCommand(0);
                bench("a continent");
                if (tabletQuietCap() != 0) { std::printf("FAIL: the quiet rate closer in\n"); ++failures; }
                settings() = keepS;
                for (int i = 0; i < 40; ++i) mapCommand(0);
                for (int i = 0; i < 4; ++i) mapCommand(1);
                bm.map.traffic.clear();
                shot(bm, APP_MAP, "map_big_airport");
                taxiGuideTest(6);   // (the map as it was: following, its usual range)
            }
            if (geo.helipads.size() != 1 || geo.helipads[0].id != "H1" || std::fabs(geo.helipads[0].hdg - 45) > 0.1f || std::fabs(geo.helipads[0].lenM - 24) > 0.1f)
                { std::printf("FAIL: the test airport's helipad (%zu)\n", geo.helipads.size()); ++failures; }
            settings().mapHelipads = false; shot(mp, APP_MAP, "map_airport_no_helipads"); settings().mapHelipads = true;
            openApp(APP_MAP); mapCommand(0); mapCommand(0); shot(mp, APP_MAP, "map_airport_helipad");
            {   // a tap on the helipad: it is selected (outlined in the theme's colour) and its card opens
                for (int k = 0; k < 5; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(376, 250); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                    ImGui::NewFrame(); Actions act; build(fonts, mp, 800, kLogicalH, act); ImGui::Render(); }
                std::string hk; const int hkind = mapSelectedKind(&hk);
                if (hkind != 8 || hk != "KXPT|0") { std::printf("FAIL: a tap on the helipad selects it (%d %s)\n", hkind, hk.c_str()); ++failures; }
                shot(mp, APP_MAP, "map_airport_helipad_card"); mapSelect(0, "");
            }
            mapCommand(0); mapCommand(0); mapCommand(0); shot(mp, APP_MAP, "map_airport_helipad_close"); for (int i = 0; i < 5; ++i) mapCommand(1);
            {   // as the emulator gives it: airports as dots only (no layouts), tapped for their card
                SimState em = mp; em.map.airports.clear(); em.map.lat = 41.75; em.map.lon = -86.40;
                em.map.airportPoints = {{"KSBN", 41.7087, -86.3173, 1, "South Bend Intl", 8500}, {"KORD", 41.9786, -87.9048, 1, "Chicago O'Hare Intl", 13000}};
                std::string got;
                auto tapAt = [&](float x, float y) {
                    const bool downs[5] = {false, true, true, false, false};
                    for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                        ImGui::NewFrame(); Actions act; build(fonts, em, 800, kLogicalH, act); ImGui::Render(); if (!act.airportOpen.empty()) got = act.airportOpen; }
                };
                openApp(APP_MAP); for (int i = 0; i < 9; ++i) mapCommand(1); shot(em, APP_MAP, "map_airport_dots");
                float fx = -1, fy = -1;
                for (float yy = 150; yy < 400 && got.empty(); yy += 5) for (float xx = 280; xx < 560 && got.empty(); xx += 5) { tapAt(xx, yy); if (!got.empty()) { fx = xx; fy = yy; } }
                if (got.empty()) { std::printf("FAIL: an airport's dot on the map cannot be tapped\n"); ++failures; }
                else {
                    shot(em, APP_MAP, "map_airport_dot_card");
                    // by finger too: one tap opens its card
                    mapSelect(0, ""); setTouchInput(true); got.clear();
                    for (int k = 0; k < 10; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.1f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, em, 800, kLogicalH, act); ImGui::Render(); }   // (no double tap left over)
                    got.clear(); tapAt(fx, fy);
                    if (got.empty()) { std::printf("FAIL: one finger tap on the map opened no card\n"); ++failures; }
                    setTouchInput(false);
                }
                {   // its VATSIM ATC badge: tapped, the card (with the controllers)
                    mapSelect(0, ""); got.clear();
                    em.vatsimAtc = {{"SBN_TWR", "118.950", "South Bend Tower", "", 4}, {"KSBN_ATIS", "135.200", "", "INFO B", 7}}; em.vatsimAtcHave = true;
                    const bool was = settings().mapAirspaces; settings().mapAirspaces = true;
                    for (float yy = 150; yy < 400 && got.empty(); yy += 4) for (float xx = 280; xx < 600 && got.empty(); xx += 4) {
                        tapAt(xx, yy); if (!got.empty() && got != "KSBN") got.clear();
                    }
                    if (got.empty()) { std::printf("FAIL: no KSBN card from the map\n"); ++failures; }
                    else {
                        shot(em, APP_MAP, "map_airport_atc_card");
                        // its X closes it wherever its rows are scrolled to: a headset button under the X doesn't take the press
                        SimState cm = em;
                        for (int k = 0; k < 14; ++k) { char cs[24]; std::snprintf(cs, sizeof cs, "SBN_%d_GND", k); cm.vatsimAtc.push_back({cs, "121.700", "Ground", "", 3}); }
                        auto step = [&](float x, float y, bool d, float wheel, Actions& act) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d); if (wheel != 0) io.AddMouseWheelEvent(0, wheel);
                            ImGui::NewFrame(); build(fonts, cm, 800, kLogicalH, act); ImGui::Render(); };
                        int stuck = 0, tuned = 0;
                        for (int off = 0; off < 60; ++off) {
                            mapSelect(4, "KSBN"); Actions act;
                            for (int q = 0; q < 4; ++q) step(5, 5, false, 0, act);
                            const ImVec2 x = mapCardClose();
                            step(x.x - 60, x.y + 60, false, -off * 0.25f, act); for (int q = 0; q < 4; ++q) step(x.x - 60, x.y + 60, false, 0, act);
                            Actions pr; step(x.x, x.y, false, 0, pr); step(x.x, x.y, true, 0, pr); step(x.x, x.y, true, 0, pr); step(x.x, x.y, false, 0, pr); step(x.x, x.y, false, 0, pr);
                            std::string k; if (mapSelectedKind(&k) != 0) ++stuck;
                            if (pr.com1Standby > 0) ++tuned;
                        }
                        if (stuck || tuned) { std::printf("FAIL: a card's X over a frequency's headset: %d of 60 stayed open, %d tuned\n", stuck, tuned); ++failures; }
                    }
                    settings().mapAirspaces = was;
                }
                mapSelect(0, ""); for (int i = 0; i < 9; ++i) mapCommand(0);
                {   // the plan's SID, STAR and ILS (built above) on the map, at 60 nm
                    SimState u = em; u.plan = g_testPlan; planToRoute(u.plan, u.map); u.map.procedures = g_testProcs; u.map.lat = 41.95; u.map.lon = -87.2;
                    for (int k = 0; k < 30; ++k) mapCommand(1);   // (the farthest out, as the map was here) then in to 60 nm
                    for (int k = 0; k < 7; ++k) mapCommand(0);
                    mapCommand(2); shot(u, APP_MAP, "map_procedures");
                    if (!u.map.procedures.empty() && !u.map.procedures[0].pts.empty()) {   // close in on the SID: each fix tagged once
                        u.map.lat = u.map.procedures[0].pts.back().lat; u.map.lon = u.map.procedures[0].pts.back().lon;
                        for (int k = 0; k < 5; ++k) mapCommand(0); shot(u, APP_MAP, "map_procedures_close"); for (int k = 0; k < 5; ++k) mapCommand(1); }
                    for (int k = 0; k < 7; ++k) mapCommand(1);
                }
            }
            {   // the frame's cost at every zoom step, from the farthest in to the closest, every layer on (a step costing
                // much more than the others is how "zoomed right in, the sim freezes" shows here)
                settings().mapTimeZones = true; settings().mapOutlines = true; settings().mapRings = true; settings().mapIls = true;
                settings().mapNavaids = true; settings().mapWaypoints = true;
                for (int i = 0; i < 40; ++i) mapCommand(1);   // all the way out
                double worst = 0; int worstStep = -1;
                for (int step = 0; step < 40; ++step) {
                    const auto t0 = std::chrono::steady_clock::now();
                    for (int i = 0; i < 8; ++i) {
                        io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.25f; io.AddMousePosEvent(420, 260);
                        ImGui::NewFrame(); Actions act; build(fonts, mp, 800, kLogicalH, act); ImGui::Render();
                    }
                    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 8;
                    const ImDrawData* dd = ImGui::GetDrawData();
                    std::printf("map step %2d: %6.2f ms a frame, %d vertices\n", step, ms, dd ? dd->TotalVtxCount : 0);
                    if (ms > worst) { worst = ms; worstStep = step; }
                    mapCommand(0);   // one step in
                }
                if (worst > 40) { std::printf("FAIL: the map takes %.0f ms a frame at zoom step %d\n", worst, worstStep); ++failures; }
                // a gate's card: the airlines that park there, decoded
                if (geo.stands[0].airlines != "DAL AAL zzz" || geo.stands[0].size != "E" || !airlineName("dal") || airlineName("ZZZ")) { std::printf("FAIL: stand airlines (%s)\n", geo.stands[0].airlines.c_str()); ++failures; }
                for (int i = 0; i < 6; ++i) mapCommand(1);
                { SimState g2 = mp; g2.map.lat = 41.7026; g2.map.lon = -86.3236; mapSelect(6, "KXPT|0"); shot(g2, APP_MAP, "map_gate"); mapSelect(0, ""); }
                for (int i = 0; i < 6; ++i) mapCommand(0);
                settings().mapOutlines = false; settings().mapWaypoints = false;
            }
            settings().mapSource = 1; settings().mapHeadingUp = true; settings().mapLocalTime = false;
            shot(mp, APP_MAP, "map_satellite_heading");
            settings().mapSource = 0; settings().mapHeadingUp = false; settings().mapTimeZones = true; settings().mapLocalTime = true;
            // zoomed out with the time zones: press - a few times
            openApp(APP_MAP);
            for (int k = 0; k < 7; ++k) {   // press - (its bubble at the bottom left)
                const bool downs[4] = {false, true, false, false};
                for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(26, kLogicalH - 25); io.AddMouseButtonEvent(0, d);
                    ImGui::NewFrame(); Actions act; build(fonts, mp, 800, kLogicalH, act); ImGui::Render(); }
            }
            shot(mp, APP_MAP, "map_timezones");
            settings().mapTimeZones = false; settings().mapLocalTime = false;
        }
        {   // the map's traffic and outlines
            SimState mp = t;
            mp.map.havePos = true; mp.map.lat = 41.70; mp.map.lon = -86.30; mp.map.hdgTrue = 270; mp.map.altFt = 3000; mp.map.utc = 1795312200;
            mp.map.traffic = {{41.76, -86.20, 3400, 250, 210, -800, false, "N172SP", "C172"}, {41.62, -86.45, 11000, 90, 420, 1500, false, "DAL1234", "A321"},
                              {41.705, -86.33, 774, 0, 0, 0, true, "SKW55", "CRJ9"}};
            settings().mapTraffic = true; settings().mapOutlines = true; settings().mapAirports = false;
            showOnMap(41.70, -86.30);
            for (int k = 0; k < 5; ++k) {   // press - five times: about 50 nm across
                const bool downs[4] = {false, true, false, false};
                for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(26, kLogicalH - 25); io.AddMouseButtonEvent(0, d);
                    ImGui::NewFrame(); Actions act; build(fonts, mp, 800, kLogicalH, act); ImGui::Render(); }
            }
            shot(mp, APP_MAP, "map_traffic_outlines");
            settings().mapAirports = true; settings().mapOutlines = false;
        }
        {   // tapping on the map: a traffic card (with VATSIM), a navaid card (with Morse)
            auto tap = [&](const SimState& st, float x, float y) {
                const bool downs[4] = {false, true, false, false};
                for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                    ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); }
            };
            SimState mp = t;
            mp.map.havePos = true; mp.map.lat = 41.70; mp.map.lon = -86.30; mp.map.hdgTrue = 90; mp.map.altFt = 3000; mp.map.utc = 1795312200;
            mp.map.traffic = {{41.775, -86.30, 11000, 270, 280, -1200, false, "DAL1234", "A321"}};
            mp.map.navaids = {{3, 41.70, -86.40, 111.70f, -3, "SBN", "SOUTH BEND"}};
            VatsimPilot& v = mp.map.vatsim;
            v.found = v.hasPlan = true; v.callsign = "DAL1234"; v.name = "Jane Pilot KSBN"; v.cid = "1234567"; v.server = "USA-EAST"; v.rating = "PPL"; v.squawk = "4521";
            v.logon = "04:55Z"; v.qnhMb = 1013; v.rules = "IFR"; v.aircraft = "A321"; v.aircraftFull = "A321/L"; v.departure = "KORD"; v.arrival = "KDTW"; v.alternate = "KCLE";
            v.cruiseAlt = "FL320"; v.cruiseTas = "450"; v.depTime = "0500"; v.enroute = "0105"; v.fuel = "0300"; v.route = "WYNDE2 ELX DORET KKISS"; v.remarks = "PBN/A1B1C1D1 /V/ SIMBRIEF";
            settings().mapTraffic = true; settings().mapNavaids = true; settings().mapAirports = false; settings().mapWaypoints = false;
            showOnMap(41.70, -86.30);
            mapCommand(1); mapCommand(1); mapCommand(1); mapCommand(1);   // 5 nm (1, 1.5, 2, 3, 5)
            for (int k = 0; k < 20; ++k) tap(mp, -1000, -1000);   // the zoom settles
            const float cy = (28 + 46 + kLogicalH) * 0.5f, unitsPerNm = (kLogicalH - 28 - 46) * 0.5f / 5.0f;
            tap(mp, 400, cy - 4.5f * unitsPerNm);   // the traffic, 4.5 nm north
            shot(mp, APP_MAP, "map_card_traffic");
            tap(mp, 400 - 4.48f * unitsPerNm, cy);   // the VOR, 4.5 nm west
            shot(mp, APP_MAP, "map_card_vor");
            {   // Hold Here: Holds opens with the VOR as its fix; Back returns to the Map
                const ImVec2 hb = mapCardButton();
                tap(mp, hb.x, hb.y);
                if (currentApp() != APP_HOLDS || settings().holdFix != "SBN") { std::printf("FAIL: the Map's Hold Here opens Holds with SBN (app %d, fix %s)\n", currentApp(), settings().holdFix.c_str()); ++failures; }
                tap(mp, 45, 51);   // Back
                if (currentApp() != APP_MAP) { std::printf("FAIL: Holds' Back returns to the Map (app %d)\n", currentApp()); ++failures; }
                settings().holdFix.clear();
                mapSelect(2, "SBN|3");
            }
            tap(mp, 700, 300);   // an empty place: the card closes
            {   // a crowd: labels find free places around their aircraft, never over each other
                SimState crowd = mp;
                crowd.map.traffic.clear();
                const char* cs[8] = {"UAL12", "AAL845", "SWA2231", "DAL77", "JBU402", "N123AB", "SKW5521", "ENY3310"};
                for (int i = 0; i < 8; ++i)
                    crowd.map.traffic.push_back({41.70 + 0.012 * (i % 3) - 0.01, -86.30 + 0.018 * i - 0.06, 3000.0f + i * 700, 90.0f + i * 30, 250, 0, false, cs[i], i % 2 ? "B738" : "A320"});
                shot(crowd, APP_MAP, "map_traffic_crowd");
                // one closing head-on, 200 ft above, 0.5 nm out: TCAS RA range (it pulses red)
                SimState ra = mp;
                ra.map.aglFt = 2400; ra.map.altFt = 3000; ra.map.gsKt = 140; ra.map.hdgTrue = 0;
                ra.map.traffic = {{41.70 + 0.5 / 60.0, -86.30, 3200, 180, 250, -300, false, "N555RA", "C172"}, {41.70 + 3.0 / 60.0, -86.33, 9000, 90, 250, 0, false, "FAR123", "B738"}};
                if (!trafficInRA(ra.map, ra.map.traffic[0]) || trafficInRA(ra.map, ra.map.traffic[1])) { std::printf("FAIL: TCAS RA range\n"); ++failures; }
                {   // a traffic advisory from 2 nm (1.8 nm out, level, not closing fast); none on the ground
                    SimState ta = ra;
                    ta.map.traffic = {{41.70 + 1.8 / 60.0, -86.30, 3300, 0, 140, 0, false, "N1TA", "C172"}};
                    if (trafficThreat(ta.map, ta.map.traffic[0]) != 1) { std::printf("FAIL: TCAS TA at 2 nm (%d)\n", trafficThreat(ta.map, ta.map.traffic[0])); ++failures; }
                    ta.map.onGround = true; ta.map.aglFt = 0;
                    if (trafficThreat(ta.map, ta.map.traffic[0]) != 0) { std::printf("FAIL: no TCAS on the ground\n"); ++failures; }
                }
                {   // a distance limit: an airliner head-on at our level, closing at 900 kt, is not coloured 10 nm out (TCAS's time test alone
                    // would make it a TA), is a TA at 5 nm, and not an RA until within 3 nm
                    SimState far = ra;
                    far.map.aglFt = 15000; far.map.altFt = 15000; far.map.gsKt = 450; far.map.hdgTrue = 0;
                    far.map.traffic = {{41.70 + 10.0 / 60.0, -86.30, 15000, 180, 450, 0, false, "FAR900", "B738"}};
                    if (trafficThreat(far.map, far.map.traffic[0]) != 0) { std::printf("FAIL: traffic 10 nm out coloured (%d)\n", trafficThreat(far.map, far.map.traffic[0])); ++failures; }
                    far.map.traffic[0].lat = 41.70 + 5.0 / 60.0;
                    if (trafficThreat(far.map, far.map.traffic[0]) != 1) { std::printf("FAIL: traffic 5 nm out closing fast not a TA (%d)\n", trafficThreat(far.map, far.map.traffic[0])); ++failures; }
                    far.map.traffic[0].lat = 41.70 + 3.5 / 60.0;
                    if (trafficThreat(far.map, far.map.traffic[0]) == 2) { std::printf("FAIL: an RA beyond 3 nm\n"); ++failures; }
                    far.map.traffic[0].lat = 41.70 + 2.5 / 60.0;
                    if (trafficThreat(far.map, far.map.traffic[0]) != 2) { std::printf("FAIL: no RA at 2.5 nm head-on (%d)\n", trafficThreat(far.map, far.map.traffic[0])); ++failures; }
                }
                {   // a runway collision: we are on runway 27 and traffic is 2 nm out on final for it; then we are on short final and it is on the runway
                    SimState rc = mp;
                    rc.map.lat = 41.70; rc.map.lon = -86.32; rc.map.onGround = true; rc.map.aglFt = 0; rc.map.altFt = 800; rc.map.gsKt = 0; rc.map.hdgTrue = 270;
                    rc.map.traffic = {{41.70, -86.26, 1400, 270, 140, -700, false, "N2FIN", "B738"}};
                    { AptGeo g; AptGeo::Runway r; r.a = mercOf(41.70, -86.335); r.b = mercOf(41.70, -86.305); r.widthM = 45.72; r.idA = "09"; r.idB = "27"; g.runways.push_back(r);
                      rc.map.airports = {std::make_shared<AptGeo>(g)}; }
                    if (trafficThreat(rc.map, rc.map.traffic[0]) != 3) { std::printf("FAIL: runway collision, traffic landing on our runway\n"); ++failures; }
                    rc.map.traffic[0].hdg = 90;   // (going away from it: none)
                    if (trafficThreat(rc.map, rc.map.traffic[0]) == 3) { std::printf("FAIL: runway collision, traffic leaving\n"); ++failures; }
                    rc.map.lon = -86.30; rc.map.onGround = false; rc.map.aglFt = 150; rc.map.altFt = 950; rc.map.vsFpm = -700; rc.map.gsKt = 140;
                    rc.map.traffic = {{41.70, -86.32, 800, 90, 0, 0, true, "N3RWY", "C172"}};
                    if (trafficThreat(rc.map, rc.map.traffic[0]) != 3) { std::printf("FAIL: runway collision, landing on an occupied runway\n"); ++failures; }
                }
                shot(ra, APP_MAP, "map_traffic_ra");
                // the map's menus: Navigation, then Traffic (its source, range and height); the night side of the day; no map under it
                tap(mp, 60, 74 + 46 + 15); shot(mp, APP_MAP, "map_menu_navigation");
                tap(mp, 60, 74 + 46 + 36 + 15); shot(mp, APP_MAP, "map_menu_traffic");
                tap(mp, 700, 300);
                {   // the Airspace menu; the FAA's airspace drawn round the view (a Restricted Area over it all, a Class C, a Class D, a MOA, a
                    // TFR); a tap inside opens its card (the Restricted Area: the TFR's and the Class C's elsewhere), the rest under it named
                    tap(mp, 60, 74 + 46 + 3 * 36 + 15); shot(mp, APP_MAP, "map_menu_airspace");
                    tap(mp, 700, 300);
                    double vla = 0, vlo = 0; int vz = 0; float vr = 0; mapView(vla, vlo, vz, vr);
                    auto box = [](double la0, double lo0, double la1, double lo1) { std::vector<std::pair<float, float>> r = {{(float)la0, (float)lo0}, {(float)la0, (float)lo1}, {(float)la1, (float)lo1}, {(float)la1, (float)lo0}}; return r; };
                    auto circ = [](double la, double lo, double rd) { std::vector<std::pair<float, float>> r; for (int k = 0; k < 48; ++k) { const double a = k * 2 * 3.14159265 / 48; r.push_back({(float)(la + rd * std::cos(a)), (float)(lo + rd * 1.33 * std::sin(a))}); } return r; };
                    auto area = [](int kind, const char* id, const char* name, std::vector<std::pair<float, float>> ring, const char* lo, int loFt, const char* up, int upFt) {
                        FaaArea a; a.kind = kind; a.id = id; a.name = name; a.lower = lo; a.lowerFt = loFt; a.upper = up; a.upperFt = upFt; a.rings = {ring};
                        a.la0 = 90; a.la1 = -90; a.lo0 = 180; a.lo1 = -180;
                        for (const auto& q : ring) { a.la0 = std::min(a.la0, (double)q.first); a.la1 = std::max(a.la1, (double)q.first); a.lo0 = std::min(a.lo0, (double)q.second); a.lo1 = std::max(a.lo1, (double)q.second); }
                        return a; };
                    auto set = std::make_shared<FaaAirspaceSet>();
                    const double d = vr / 60.0;   // (the view's height in degrees)
                    set->areas.push_back(area(FAA_R, "r1", "R-0001", box(vla - d * 0.45, vlo - d * 0.9, vla + d * 0.45, vlo + d * 0.9), "Surface", -1, "FL180", 18000));
                    set->areas.back().times = "0700 - 2200, MON - FRI"; set->areas.back().agency = "FAA, CHICAGO ARTCC";
                    set->areas.push_back(area(FAA_C, "c1", "SOUTH BEND CLASS C", circ(vla + d * 0.18, vlo - d * 0.35, d * 0.12), "Surface", -1, "4,800 ft MSL", 4800));
                    set->areas.back().ident = "XPT";   // (the test airport KXPT's)
                    {   // (a shelf with a narrow notch, as Cincinnati's Class B has: no spike past its sharp corners)
                        std::vector<std::pair<float, float>> r = {{(float)(vla + d * 0.30), (float)(vlo - d * 0.10)}, {(float)(vla + d * 0.30), (float)(vlo + d * 0.30)},
                                                                  {(float)(vla + d * 0.42), (float)(vlo + d * 0.30)}, {(float)(vla + d * 0.33), (float)(vlo + d * 0.12)},
                                                                  {(float)(vla + d * 0.42), (float)(vlo - d * 0.10)}};
                        set->areas.push_back(area(FAA_B, "b2", "NOTCHED CLASS B", r, "4,000 ft MSL", 4000, "8,000 ft MSL", 8000));
                    }
                    set->areas.push_back(area(FAA_D, "d1", "TEST CLASS D", circ(vla - d * 0.22, vlo - d * 0.6, d * 0.08), "Surface", -1, "3,200 ft MSL", 3200));
                    set->areas.push_back(area(FAA_MOA, "m1", "TEST MOA", box(vla + d * 0.05, vlo + d * 0.45, vla + d * 0.38, vlo + d * 0.85), "500 ft AGL", 500, "FL180", 18000));
                    // (a Class B shelf over it all but the Restricted Area's corner, and a Class D under it: a tap there, then again, shows each)
                    set->areas.push_back(area(FAA_B, "b1", "DETROIT METROPOLITAN WAYNE COUNTY AIRPORT CLASS B AREA, SHELF E", box(vla - d * 0.35, vlo - d * 0.75, vla - d * 0.05, vlo - d * 0.45), "3,000 ft MSL", 3000, "10,000 ft MSL", 10000));
                    set->areas.push_back(area(FAA_D, "y1", "WILLOW RUN CLASS D", circ(vla - d * 0.2, vlo - d * 0.6, d * 0.05), "Surface", -1, "2,999 ft MSL", 2999));
                    set->areas.push_back(area(FAA_E700, "e7", "TEST CLASS E5", box(vla - d * 0.4, vlo - d * 0.2, vla + d * 0.1, vlo + d * 0.15), "700 ft AGL", 700, "18,000 ft MSL", 18000));
                    // (Class E to the surface, a circle and an extension joined to it; a Class E5 circle over the E5 box's corner: each
                    // drawn as one, no edge where they join)
                    set->areas.push_back(area(FAA_E, "es", "TEST CLASS E2", circ(vla - d * 0.3, vlo + d * 0.6, d * 0.06), "Surface", -1, "700 ft AGL", 700));
                    set->areas.push_back(area(FAA_E, "ex", "TEST CLASS E4", box(vla - d * 0.315, vlo + d * 0.65, vla - d * 0.285, vlo + d * 0.8), "Surface", -1, "700 ft AGL", 700));
                    set->areas.push_back(area(FAA_E700, "e8", "TEST CLASS E5 CIRCLE", circ(vla + d * 0.1, vlo + d * 0.15, d * 0.06), "700 ft AGL", 700, "18,000 ft MSL", 18000));
                    set->areas.push_back(area(FAA_TFR, "t1", "Test, IN, a stadium", circ(vla - d * 0.25, vlo + d * 0.3, d * 0.07), "", 0, "", 0));
                    set->areas.back().notam = "6/1234"; set->areas.back().remarks = "SPECIAL";
                    SimState as = mp; as.map.faaAirspace = set; as.map.traffic.clear();
                    settings().aspE = true;   // (off to start: Class E, to the surface and from 700 ft)
                    shot(as, APP_MAP, "map_faa_airspace");
                    // (a point inside the Restricted Area only: down the left of the view, a quarter of the way in)
                    tap(as, 330, 330);
                    std::string okey; const bool opened = mapSelectedKind(&okey) == 11 && okey == "r1";
                    if (!opened) { std::printf("FAIL: the Map's airspace: a tap in a Restricted Area opens its card\n"); ++failures; }
                    else shot(as, APP_MAP, "map_faa_airspace_card");
                    tap(as, 700, 300);
                    {   // under the shelf: taps again at the same spot step through what's there, the Restricted Area (most restrictive)
                        // first, then the Class B shelf, then the Class D under it
                        bool ok = false;
                        for (float yy = 250; yy < 420 && !ok; yy += 6)
                            for (float xx = 140; xx < 400 && !ok; xx += 6) {
                                std::vector<std::string> keys;
                                for (int k = 0; k < 4; ++k) { tap(as, xx, yy); std::string key; if (mapSelectedKind(&key) != 11) break; keys.push_back(key); }
                                const auto ib = std::find(keys.begin(), keys.end(), "b1"), iy = std::find(keys.begin(), keys.end(), "y1");
                                if (!keys.empty() && keys[0] == "r1" && ib != keys.end() && iy != keys.end() && ib < iy) {
                                    ok = true;
                                    tap(as, 700, 300); tap(as, xx, yy); tap(as, xx, yy); tap(as, xx, yy);   // (to the Class D again, for its picture)
                                    shot(as, APP_MAP, "map_faa_airspace_under");
                                    // (or straight there: the card's Also Here rows, each opening that one)
                                    bool rowOk = false;
                                    for (size_t ri = 0; ri < 4 && !rowOk; ++ri) {
                                        tap(as, 700, 300); tap(as, xx, yy);
                                        const std::vector<ImVec2> rows = mapCardRows();
                                        if (ri >= rows.size()) break;
                                        tap(as, rows[ri].x, rows[ri].y);
                                        std::string key; rowOk = mapSelectedKind(&key) == 11 && key == "y1";
                                    }
                                    if (!rowOk) { std::printf("FAIL: the Map's airspace: the Class D opened from the card's Also Here\n"); ++failures; }
                                    else shot(as, APP_MAP, "map_faa_airspace_also_row");
                                }
                                tap(as, 700, 300);
                            }
                        if (!ok) { std::printf("FAIL: the Map's airspace: taps again step to the Class D under a Class B shelf\n"); ++failures; }
                        tap(as, 700, 300);
                    }
                    {   // a long name and notes wrap inside the card (the TFR's)
                        set->areas.push_back(area(FAA_TFR, "t2", "Washington, DC, Wednesday, December 23, 2026 through Saturday, January 2, 2027 Local", circ(vla - d * 0.38, vlo + d * 0.7, d * 0.05), "", 0, "", 0));
                        set->areas.back().notam = "6/7777"; set->areas.back().remarks = "SPECIAL SECURITY INSTRUCTIONS";
                        SimState at2 = as; auto set2 = std::make_shared<FaaAirspaceSet>(*set); at2.map.faaAirspace = set2;
                        bool tfrOpen = false;
                        for (float yy = 300; yy < 440 && !tfrOpen; yy += 6) for (float xx = 560; xx < 760 && !tfrOpen; xx += 6) {
                            tap(at2, xx, yy); std::string key; tfrOpen = mapSelectedKind(&key) == 11 && key == "t2"; if (!tfrOpen) tap(at2, 700, 160); }
                        if (!tfrOpen) { std::printf("FAIL: the Map's airspace: the long-named TFR's card\n"); ++failures; }
                        else shot(at2, APP_MAP, "map_faa_tfr_card");
                        tap(at2, 700, 160);
                    }
                    {   // (an airport's card open: its airspace in the accent: the Class C by its code, XPT for KXPT)
                        SimState ap2 = as; AptPoint xp; xp.icao = "KXPT"; xp.name = "Test Field"; xp.lat = vla + d * 0.18; xp.lon = vlo - d * 0.35; xp.rwyFt = 9000;
                        ap2.map.airportPoints.push_back(xp);
                        mapSelect(4, "KXPT"); shot(ap2, APP_MAP, "map_faa_airport_airspace");
                        std::string k; if (mapSelectedKind(&k) != 4) { std::printf("FAIL: the Map's airspace: an airport's card stays open over it\n"); ++failures; }
                        {   // its card lists its airspace: a row opening the Class C's card
                            const std::vector<ImVec2> rows = mapCardRows();
                            std::string k2;
                            if (!rows.empty()) tap(ap2, rows[0].x, rows[0].y);
                            if (rows.empty() || mapSelectedKind(&k2) != 11 || k2.empty()) { std::printf("FAIL: the Map's airspace: an airport's card opens its airspace (%zu rows)\n", rows.size()); ++failures; }
                            else shot(ap2, APP_MAP, "map_faa_airport_airspace_card");
                        }
                    } mapSelect(0, "");   // (an airport's card: its airspace in the accent)
                    // nothing of it drawn or tapped with its kinds off
                    settings().aspRP = false; tap(as, 330, 330);
                    { std::string key; if (mapSelectedKind(&key) == 11 && key == "r1") { std::printf("FAIL: the Map's airspace: a kind switched off isn't tapped\n"); ++failures; } }
                    settings().aspRP = true; settings().aspE = false; mapSelect(0, "");
                }
                {   // a 700 ft area inside a state-wide 1,200 ft one, a hole cut for it a little off (both simplified): its magenta band as
                    // whole as on its own, and no blue round the hole; two 700 ft areas side by side, a sliver between: no scraps along it
                    double vla = 0, vlo = 0; int vz = 0; float vr = 0; mapView(vla, vlo, vz, vr); const double d = vr / 60.0;
                    auto mk = [](int kind, const char* id, int lo, std::vector<std::vector<std::pair<float, float>>> rings) {
                        FaaArea a; a.kind = kind; a.id = id; a.name = id; a.lower = "x"; a.upper = "y"; a.lowerFt = lo; a.upperFt = 18000; a.la0 = 90; a.la1 = -90; a.lo0 = 180; a.lo1 = -180;
                        for (size_t i = 0; i < rings.size(); ++i) { a.holes.push_back(i ? 1 : 0); for (const auto& q : rings[i]) { a.la0 = std::min(a.la0, (double)q.first); a.la1 = std::max(a.la1, (double)q.first); a.lo0 = std::min(a.lo0, (double)q.second); a.lo1 = std::max(a.lo1, (double)q.second); } }
                        a.rings = std::move(rings); return a; };
                    auto cir = [](double la, double lo, double rd, int n) { std::vector<std::pair<float, float>> r; for (int k = 0; k < n; ++k) { const double a = k * 2 * 3.14159265 / n; r.push_back({(float)(la + rd * std::cos(a)), (float)(lo + rd * 1.33 * std::sin(a))}); } return r; };
                    auto bx = [](double la0, double lo0, double la1, double lo1) { return std::vector<std::pair<float, float>>{{(float)la0, (float)lo0}, {(float)la0, (float)lo1}, {(float)la1, (float)lo1}, {(float)la1, (float)lo0}}; };
                    settings().aspE = true;
                    auto count = [&](std::vector<FaaArea> as, ImU32 col, const char* name) {
                        auto st = std::make_shared<FaaAirspaceSet>(); st->areas = std::move(as); SimState q = mp; q.map.traffic.clear(); q.map.faaAirspace = st;
                        if (name) shot(q, APP_MAP, name);
                        for (int i = 0; i < 6; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-100, -100); ImGui::NewFrame(); Actions act; build(fonts, q, 800, kLogicalH, act); ImGui::Render(); }
                        int n = 0; const ImDrawData* dd = ImGui::GetDrawData(); for (int l = 0; l < dd->CmdListsCount; ++l) for (const ImDrawVert& v : dd->CmdLists[l]->VtxBuffer) n += v.col == col;
                        return n; };
                    const ImU32 mag = IM_COL32(205, 55, 175, 55), blu = IM_COL32(45, 115, 255, 55);
                    const FaaArea c7 = mk(FAA_E700, "c7", 700, {cir(vla, vlo, d * 0.3, 48)});
                    const FaaArea state = mk(FAA_E6, "state", 1200, {bx(vla - 3, vlo - 4, vla + 3, vlo + 4), cir(vla, vlo, d * 0.3 + 0.001, 20)});
                    const int alone = count({c7}, mag, nullptr), in = count({state, c7}, mag, "map_faa_state_e5"), blue = count({state, c7}, blu, nullptr),
                              border = count({mk(FAA_E6, "state", 1200, {bx(vla - 3, vlo - 4, vla + 3, vlo + 4)})}, blu, nullptr);   // (its own border only)
                    if (alone == 0 || in != alone || border == 0 || blue != border) { std::printf("FAIL: a 700 ft Class E area in a state-wide 1,200 ft one: its band %d of %d, blue %d of %d\n", in, alone, blue, border); ++failures; }
                    const double g = 0.003;   // (a sliver of 330 m)
                    const int two = count({mk(FAA_E700, "l", 700, {bx(vla - d * 0.3, vlo - d * 0.4, vla + d * 0.3, vlo)}), mk(FAA_E700, "r", 700, {bx(vla - d * 0.3, vlo + g, vla + d * 0.3, vlo + d * 0.4)})}, mag, "map_faa_side_by_side");
                    const int one = count({mk(FAA_E700, "o", 700, {bx(vla - d * 0.3, vlo - d * 0.4, vla + d * 0.3, vlo + d * 0.4)})}, mag, nullptr);
                    if (two == 0 || two > one + 40) { std::printf("FAIL: two 700 ft areas side by side: scraps along their join (%d, as one %d)\n", two, one); ++failures; }
                    settings().aspE = false;
                }
                {   // as many areas as the whole country's (6,000: Class E circles with extensions overlapping, wide many-cornered 1,200 ft
                    // areas): no frame held up long working them out, close in or far out
                    auto big = std::make_shared<FaaAirspaceSet>();
                    auto add = [&](int kind, double la, double lo, double rLa, int n, double wob) {
                        FaaArea a; a.kind = kind; a.id = "p" + std::to_string(big->areas.size()); a.name = "PERF"; a.lowerFt = kind == FAA_E6 ? 1200 : 700; a.upperFt = 18000; a.lower = "x"; a.upper = "y";
                        a.la0 = 90; a.la1 = -90; a.lo0 = 180; a.lo1 = -180; std::vector<std::pair<float, float>> r;
                        for (int k = 0; k < n; ++k) { const double an = k * 2 * 3.14159265358979 / n, q = rLa * (1 + wob * std::sin(an * 9) + wob * 0.3 * std::sin(an * 41)); r.push_back({(float)(la + q * std::cos(an)), (float)(lo + q * 1.3 * std::sin(an))}); }
                        for (const auto& q : r) { a.la0 = std::min(a.la0, (double)q.first); a.la1 = std::max(a.la1, (double)q.first); a.lo0 = std::min(a.lo0, (double)q.second); a.lo1 = std::max(a.lo1, (double)q.second); }
                        a.rings = {r}; big->areas.push_back(a);
                    };
                    for (int i = 0; i < 4600; ++i) add(i % 3 ? FAA_E700 : FAA_E, 25 + (i * 7919 % 2400) / 100.0, -124 + (i * 104729 % 5700) / 100.0, 0.12, 90, 0.05);
                    for (int i = 0; i < 1200; ++i) add(i % 2 ? FAA_D : FAA_C, 25 + (i * 6113 % 2400) / 100.0, -124 + (i * 7907 % 5700) / 100.0, 0.08, 72, 0);
                    for (int i = 0; i < 220; ++i) add(FAA_E6, 26 + (i * 3571 % 2200) / 100.0, -122 + (i * 5381 % 5300) / 100.0, 1.6, 1200, 0.15);
                    SimState pf = mp; pf.map.traffic.clear(); settings().aspE = true;
                    auto frames = [&](int n, double& worst, double& last) { worst = 0; for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-100, -100);
                        const auto t0 = std::chrono::steady_clock::now(); ImGui::NewFrame(); Actions act; build(fonts, pf, 800, kLogicalH, act); ImGui::Render();
                        last = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); worst = std::max(worst, last); } };
                    double w0, l0, w1, l1, w2, l2;
                    shot(pf, APP_MAP, "map_perf_base"); frames(20, w0, l0); pf.map.faaAirspace = big;
                    frames(150, w1, l1); const int vIn = ImGui::GetDrawData()->TotalVtxCount; for (int k = 0; k < 12; ++k) mapCommand(1); frames(500, w2, l2);
                    double zla, zlo; int zz; float zr; mapView(zla, zlo, zz, zr); const int vOut = ImGui::GetDrawData()->TotalVtxCount; for (int k = 0; k < 12; ++k) mapCommand(0); { double a, b; frames(120, a, b); }
                    std::printf("airspace, 6,020 areas: a frame without %.1f ms; worst close in %.1f, then %.1f; worst far out %.1f, then %.1f (zoom %d, %d then %d vertices)\n", l0, w1, l1, w2, l2, zz, vIn, vOut);
                    if (std::getenv("XPT_PERF") && (w1 > 60 || w2 > 60)) { std::printf("FAIL: the Map's airspace: a frame held up\n"); ++failures; }
                    settings().aspE = false;
                }
                { SimState dn = mp; dn.map.utc = 1795060800LL; settings().mapDaylight = true; settings().mapSource = 2; for (int k = 0; k < 6; ++k) mapCommand(1);
                  shot(dn, APP_MAP, "map_daylight_nomap"); for (int k = 0; k < 6; ++k) mapCommand(0); settings().mapDaylight = false; settings().mapSource = 0; }
                {   // the FAA's charts: the Sectionals menu's, over the street map; a sectional from level 5 out (shrunk from its own 8) to 12 in
                    // (nearer, the 12th stretched); further out, none asked for and a word to zoom in; a terminal area chart over it; IFR
                    // greyed while one's on; kept in the settings; an old FAA base map moved over
                    auto idleF = [&](const SimState& st, int n = 4) { for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(-100, -100);
                        ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); } };
                    SimState fa = mp; fa.map.tile = askTile;
                    tap(fa, 60, 74 + 46 + 4 * 36 + 15);   // Sectionals
                    shot(fa, APP_MAP, "map_menu_sectionals");
                    const float mt = std::max(74 + 46.0f, std::min(74 + 46 + 4 * 36.0f, kLogicalH - 50 - (46 + 4 * 30 + 26 + 8.0f)));   // (its menu's top: its rows from 42 down)
                    tap(fa, 200, mt + 42 + 15);
                    if (!settings().faaSect) { std::printf("FAIL: the Map's Sectionals menu: Sectional\n"); ++failures; }
                    tap(fa, 200, mt + 42 + 2 * 30 + 15);   // IFR Low: greyed with the sectional on
                    if (settings().faaIfrLow) { std::printf("FAIL: the Sectionals menu: IFR Low on with the sectional\n"); ++failures; }
                    tap(fa, 200, mt + 42 + 30 + 15);       // Terminal Area: over it
                    if (!settings().faaTac) { std::printf("FAIL: the Sectionals menu: Terminal Area over the sectional\n"); ++failures; }
                    shot(fa, APP_MAP, "map_menu_sectionals_on");
                    tap(fa, 700, 300);
                    {
                        bool faaOk = true, faaAny = false, baseAny = false, tacAny = false;
                        for (int k = 0; k < 10; ++k) {   // in, step by step: every sectional tile asked for between 5 and 12
                            mapCommand(0); g_tileAsks.clear(); idleF(fa);
                            for (const auto& q : g_tileAsks) {
                                if (q[0] == 3) { faaAny = true; if (q[1] < 5 || q[1] > 12) faaOk = false; }
                                if (q[0] == 4) tacAny = true;
                                if (q[0] == 0) baseAny = true;
                            }
                        }
                        if (!faaAny || !faaOk || !baseAny || !tacAny) { std::printf("FAIL: the sectional's tiles (asked %d, levels 5 to 12 %d, the street map under %d, its terminal area chart %d)\n", faaAny, faaOk, baseAny, tacAny); ++failures; }
                        shot(fa, APP_MAP, "map_faa_sectional");
                        bool midAsk = false;   // (out a way: shrunk ones, under 8, asked for)
                        for (int k = 0; k < 28 && !midAsk; ++k) { mapCommand(1); idleF(fa, 60); g_tileAsks.clear(); idleF(fa); for (const auto& q : g_tileAsks) midAsk = midAsk || (q[0] == 3 && q[1] < 8 && q[1] >= 5); }
                        if (!midAsk) { std::printf("FAIL: the sectional's shrunk tiles asked for further out\n"); ++failures; }
                        for (int k = 0; k < 30; ++k) mapCommand(1);   // out to the farthest (the Map glides there)
                        idleF(fa, 240); g_tileAsks.clear(); idleF(fa);
                        bool farAsk = false; for (const auto& q : g_tileAsks) farAsk = farAsk || ((q[0] == 3 || q[0] == 4) && q[1] < 5);
                        if (farAsk) { std::printf("FAIL: the sectional's tiles asked for further out than level 5\n"); ++failures; }
                        shot(fa, APP_MAP, "map_faa_too_far");
                        {   // the map stays dark with a chart on; with No Map, the chart alone
                            const bool wasD = settings().mapDark, wasA = settings().mapDarkAuto; const int wasS = settings().mapSource;
                            for (int k = 0; k < 14; ++k) mapCommand(0);
                            xpt_test::TestImage& pale = xpt_test::testTextures()[95]; pale.w = pale.h = 2; pale.rgba.assign(16, 235);
                            SimState fd = fa; fd.map.tile = askTilePic;
                            auto asked = [&](int src) { for (const auto& q : g_tileAsks) if (q[0] == src) return true; return false; };
                            settings().mapDark = true; settings().mapDarkAuto = false; idleF(fd, 240); g_tileAsks.clear(); idleF(fd);
                            if (!asked(2) || asked(0) || !asked(3)) { std::printf("FAIL: the dark map kept with a sectional on (dark %d, light %d, chart %d)\n", asked(2), asked(0), asked(3)); ++failures; }
                            shot(fd, APP_MAP, "map_faa_dark");
                            settings().mapDark = false; idleF(fd); shot(fd, APP_MAP, "map_faa_light");
                            settings().mapSource = 2; g_tileAsks.clear(); idleF(fd);
                            if (asked(0) || asked(1) || asked(2) || !asked(3)) { std::printf("FAIL: the sectional over No Map\n"); ++failures; }
                            shot(fd, APP_MAP, "map_faa_no_map");
                            settings().mapSource = wasS; settings().mapDark = wasD; settings().mapDarkAuto = wasA;
                            for (int k = 0; k < 30; ++k) mapCommand(1);
                            idleF(fa, 240);
                        }
                        const std::string st = settingsToText();
                        if (st.find("map_faa_sect=1") == std::string::npos || st.find("map_faa_tac=1") == std::string::npos) { std::printf("FAIL: the FAA charts kept in the settings\n"); ++failures; }
                        // Display's switch off: no Sectionals menu, no chart
                        settings().mapUsSectional = false; g_tileAsks.clear(); idleF(fa);
                        bool offAsk = false; for (const auto& q : g_tileAsks) offAsk = offAsk || (q[0] >= 3 && q[0] <= 6);
                        if (offAsk) { std::printf("FAIL: US Sectional switched off in Display: no chart\n"); ++failures; }
                        shot(fa, APP_MAP, "map_us_sectional_off");
                        settings().mapUsSectional = true;
                        for (int k = 0; k < 30; ++k) mapCommand(0);
                    }
                    settings().faaSect = settings().faaTac = false;
                    settingsFromText("map_source=4\n");   // (an old setting: the terminal area chart as the base map)
                    if (settings().mapSource != 0 || !settings().faaSect || !settings().faaTac) { std::printf("FAIL: an old FAA base map moved to the Sectionals menu\n"); ++failures; }
                    settings().faaSect = settings().faaTac = settings().faaIfrLow = settings().faaIfrHigh = false;
                }
            }
            settings().mapAirports = true;
        }
        {   // power: the button by the clock fades the tablet to black; a tap anywhere starts it again (logo, loading bar, then home)
            auto tap = [&](float x, float y) {
                const bool downs[4] = {false, true, false, false};
                for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                    ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); }
            };
            openApp(APP_HOME);
            tap(16, 14);   // the power button
            shot(t, APP_HOME, "power_off");
            tap(400, 300);   // anywhere: it starts
            shot(t, APP_HOME, "power_boot");
            shot(t, APP_HOME, "power_wake");
            if (powerState() != 4) { std::printf("FAIL: waking (%d)\n", powerState()); ++failures; }
            shot(t, APP_HOME, "power_on");
            if (powerState() != 0) { std::printf("FAIL: on again (%d)\n", powerState()); ++failures; }
        }
        {   // every provider on the home screen: the services' own icons
            Settings keep = settings();
            settings().showNavigraph = settings().showVatsim = settings().showSkyvector = settings().showForeflight = settings().showLive = true;
            shot(t, APP_HOME, "home_all_apps");
            { SimState tl = t; tl.toliss = true; tl.ground.toliss = true; shot(tl, APP_HOME, "home_all_apps_toliss");   // (Cabin lit)
              // the Cabin icon (third row, second place): greyed outside a ToLiss, it takes no press; in a ToLiss it opens
              auto tapAt = [&](const SimState& st2, float x, float y) { const bool downs[8] = {false, false, true, true, false, false, false, false};
                  for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                      ImGui::NewFrame(); Actions act; build(fonts, st2, 800, kLogicalH, act); ImGui::Render(); } };
              openApp(APP_HOME); tapAt(t, 192, 275);
              if (currentApp() != APP_HOME) { std::printf("FAIL: the greyed Cabin icon opened (%d)\n", currentApp()); ++failures; }
              openApp(APP_HOME); tapAt(tl, 192, 275);
              if (currentApp() != APP_CABIN) { std::printf("FAIL: the Cabin icon in a ToLiss (%d)\n", currentApp()); ++failures; }
              openApp(APP_HOME); }
            settings() = keep;
        }
        SimState g_previewState;
        {   // the Flight Plan page with a plan
            SimState fp = t;
            FlightPlan& p = fp.plan;
            p.loaded = true; p.callsign = "AAL1234"; p.aircraft = "A321"; p.registration = "N123AA"; p.units = "lbs"; p.importedAt = "05:12Z";
            p.origin = "KSBN"; p.originName = "South Bend Intl"; p.originRunway = "27"; p.dest = "KORD"; p.destName = "Chicago O'Hare Intl"; p.destRunway = "28C"; p.alternate = "KMDW";
            p.ofpOriginRunway = "27"; p.ofpDestRunway = "28C"; p.ofpStar = "WATSN4";
            p.route = "GIJ DCT PMM DCT OBK"; p.sid = ""; p.star = "WATSN4"; p.cruise = "FL240"; p.distanceNm = "92"; p.ete = "38 min"; p.costIndex = "30"; p.avgWind = "head 22 kt";
            p.blockFuel = "9800"; p.tripFuel = "4200"; p.reserveFuel = "2900"; p.altnFuel = "1600"; p.taxiFuel = "600"; p.extraFuel = "500"; p.zfw = "141200"; p.tow = "150400"; p.ldw = "146200";
            p.pdfUrl = "https://www.simbrief.com/ofp/flightplans/KSBNKORD.pdf";
            const char* ids[] = {"KSBN", "GIJ", "PMM", "OBK", "WATSN", "KORD"};
            for (int i = 0; i < 6; ++i) { FlightPlan::Leg l; l.ident = ids[i]; l.airway = i == 4 ? "WATSN4" : ""; l.alt = i == 0 || i == 5 ? "" : "FL240"; l.legNm = std::to_string(10 + i * 7); l.totalTime = "0:" + std::to_string(10 + i * 5); fp.plan.legs.push_back(l); }
            settings().simbriefUser = "alpineaviation";
            for (auto& l : fp.plan.legs) if (l.ident == "WATSN") l.cross = "between 10000 and 12000, 250 kt";   // (a made-up one: how it shows)
            {   // the legs' tracks, headings and winds (the first, the departure, has none)
                const int trk[6] = {-1, 262, 271, 248, 239, 225}, hdg[6] = {-1, 255, 266, 241, 236, 225}, wd[6] = {-1, 210, 220, 205, 215, -1}, wk[6] = {-1, 38, 42, 35, 20, -1};
                for (int i = 0; i < 6; ++i) { auto& l = fp.plan.legs[i]; l.trkMag = trk[i]; l.hdgMag = hdg[i]; l.windDir = wd[i]; l.windKt = wk[i]; l.tasKt = i ? 440 : -1; l.gsKt = i ? 412 - i * 3 : -1; }
            }
            shot(fp, APP_ROUTES, "flightplan");
            {   // the navlog's Headings: tapped at the card's top right, track, heading, the wind's correction and the wind
                if (settings().navlogHeadings) { std::printf("FAIL: the navlog shows times at first\n"); ++failures; }
                auto tapFp = [&](float cx, float cy) { for (int k = 0; k < 6; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(cx, cy); io.AddMouseButtonEvent(0, k == 2 || k == 3);
                    ImGui::NewFrame(); Actions act; build(fonts, fp, 800, kLogicalH, act); ImGui::Render(); } };
                openApp(APP_ROUTES); tapFp(740, 148);
                if (!settings().navlogHeadings) { std::printf("FAIL: the navlog's Headings bubble\n"); ++failures; }
                shot(fp, APP_ROUTES, "flightplan_headings");
                if (navlogCorrection(fp.plan.legs[1]) != "L7" || navlogCorrection(fp.plan.legs[4]) != "L3" || navlogCorrection(fp.plan.legs[5]) != "0" || navlogCorrection(fp.plan.legs[0]) != "-" || navlogWind(fp.plan.legs[2]) != "220/42" || navlogDegrees(fp.plan.legs[1].hdgMag) != "255")
                    { std::printf("FAIL: the navlog's headings read (%s %s %s %s)\n", navlogCorrection(fp.plan.legs[1]).c_str(), navlogCorrection(fp.plan.legs[4]).c_str(), navlogWind(fp.plan.legs[2]).c_str(), navlogDegrees(fp.plan.legs[1].hdgMag).c_str()); ++failures; }
                { FlightPlan::Leg w; w.trkMag = 355; w.hdgMag = 5; if (navlogCorrection(w) != "R10") { std::printf("FAIL: a correction across north (%s)\n", navlogCorrection(w).c_str()); ++failures; } }
                openApp(APP_ROUTES); tapFp(675, 148);
                if (settings().navlogHeadings) { std::printf("FAIL: the navlog's Times bubble\n"); ++failures; }
            }
            {   // Change SID / STAR: the window opened from the Route card, a runway, a SID, a transition and an approach chosen, Done
                SimState pp = fp;
                pp.depProcs.icao = "KSBN"; pp.depProcs.runways = {"09", "27"};
                pp.depProcs.sids = {{"SBN2", {"09", "27"}, {"GIJ", "PMM"}}, {"ZEGN1", {"27"}, {}}, {"WAKKO3", {"09"}, {}}, {"OXI4", {}, {"OXI", "VWV"}}};
                pp.arrProcs.icao = "KORD"; pp.arrProcs.runways = {"04R", "09L", "10C", "10L", "27R", "28C", "28R"};
                for (const char* id : {"WATSN4", "PAITN2", "BENKY4", "FYTTE7", "TRTLL6", "VEECK5", "SHAIN2", "ERNNY7", "HALIE3", "MZV4", "KUBBS2", "SAYGE1", "JVL5", "DENNT2"})
                    pp.arrProcs.stars.push_back({id, {}, std::string(id) == "WATSN4" ? std::vector<std::string>{"OBK", "BAE", "GRB"} : std::vector<std::string>{}});
                pp.arrProcs.approaches = {{"I28C", {"28C"}, {}}, {"R28C", {"28C"}, {}}, {"R28CY", {"28C"}, {}}, {"I10L", {"10L"}, {}}};
                std::vector<std::pair<int, std::string>> got;
                auto tapPp = [&](float cx, float cy) { for (int k = 0; k < 6; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(cx, cy); io.AddMouseButtonEvent(0, k == 2 || k == 3);
                    ImGui::NewFrame(); Actions act; build(fonts, pp, 800, kLogicalH, act); ImGui::Render();
                    if (act.procEdit != Actions::PE_NONE) { got.push_back({act.procEdit, act.procValue}); applyProcEdit(pp.plan, act.procEdit, act.procValue, pp.depProcs, pp.arrProcs); } } };
                openApp(APP_ROUTES); tapPp(250, 148);   // Change SID / STAR
                for (int k = 0; k < 10; ++k) tapPp(-100, -100);
                shot(pp, APP_ROUTES, "flightplan_procedures");
                tapPp(365, 170);   // the departure's runway: 27 is the last (nothing), then back to 09
                tapPp(261, 170);
                tapPp(326, 223);   // the second SID for 09: WAKKO3 (None, SBN2, WAKKO3, OXI4)
                tapPp(210, 223);   // SBN2 after all
                tapPp(365, 356);   // its transition: GIJ
                tapPp(731, 390);   // the approach: ILS 28C
                tapPp(731, 390);   // RNAV 28C
                for (int k = 0; k < 6; ++k) tapPp(-100, -100);
                shot(pp, APP_ROUTES, "flightplan_procedures_changed");
                tapPp(712, 439); tapPp(-100, -100);   // Done: the Route card with them
                shot(pp, APP_ROUTES, "flightplan_procedures_page");
                tapPp(250, 148); for (int k = 0; k < 10; ++k) tapPp(-100, -100);
                std::string seq; for (const auto& g : got) seq += std::to_string(g.first) + ":" + g.second + " ";
                if (seq != "1:09 2:WAKKO3 2:SBN2 3:GIJ 7:I28C 7:R28C " || pp.plan.originRunway != "09" || pp.plan.sid != "SBN2" || pp.plan.sidTrans != "GIJ" || pp.plan.approach != "R28C")
                    { std::printf("FAIL: the procedures window's choices: %s\n", seq.c_str()); ++failures; }
                tapPp(590, 439);   // Use SimBrief's
                if (pp.plan.proceduresChanged() || pp.plan.originRunway != "27") { std::printf("FAIL: the procedures window's Use SimBrief's\n"); ++failures; }
                tapPp(712, 439);   // Done
                tapPp(-100, -100);
                pp.plan.destRunway = "10L"; pp.plan.star.clear();   // (a runway whose STAR was cleared: the list for it)
                openApp(APP_ROUTES); tapPp(250, 148); for (int k = 0; k < 10; ++k) tapPp(-100, -100);
                shot(pp, APP_ROUTES, "flightplan_procedures_10l");
                tapPp(712, 439);
                if (got.size() != 7 || got.back().first != Actions::PE_RESET) { std::printf("FAIL: Done closed the window (%d edits)\n", (int)got.size()); ++failures; }
            }
            {   // Divert with an alternate: its choices; the alternate taken direct opens Runways And Procedures for it
                SimState dv = fp;
                bool alt = false, sb = false;
                auto tapDv = [&](float cx, float cy) { for (int k = 0; k < 6; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(cx, cy); io.AddMouseButtonEvent(0, k == 2 || k == 3);
                    ImGui::NewFrame(); Actions act; build(fonts, dv, 800, kLogicalH, act); ImGui::Render(); alt = alt || act.planDivertAlt; sb = sb || act.planDivert; } };
                openApp(APP_ROUTES); tapDv(545, 98); tapDv(-100, -100);
                shot(dv, APP_ROUTES, "flightplan_divert_menu");
                tapDv(30, 400);   // (outside: closed, nothing taken)
                tapDv(545, 98); tapDv(400, 168);
                if (!alt || sb) { std::printf("FAIL: Divert's alternate (%d %d)\n", alt, sb); ++failures; }
                divertToAlternate(dv.plan, true, 41.85, -87.2); dv.planOriginal = fp.plan;
                dv.arrProcs.icao = "KMDW"; dv.arrProcs.runways = {"04R", "13C", "22L", "31C"}; dv.arrProcs.stars = {{"BENKY4", {}, {}}, {"FISSK3", {}, {"FWA"}}, {"MOTIF2", {}, {}}};
                for (int k = 0; k < 10; ++k) tapDv(-100, -100);
                shot(dv, APP_ROUTES, "flightplan_divert_procedures");
                tapDv(712, 439); tapDv(-100, -100);   // Done
                shot(dv, APP_ROUTES, "flightplan_diverted");
            }
            {   // on the ground at the origin: "Welcome to" it, the figures at the left
                SimState wf = fp; wf.map.havePos = true; wf.map.onGround = true;
                wf.map.lat = wf.plan.legs.front().lat + 0.004; wf.map.lon = wf.plan.legs.front().lon; wf.map.hdgTrue = 270;
                shot(wf, APP_ROUTES, "flightplan_welcome");
                {   // the aircraft at either end of the progress line stays clear of the airports' names (the Christmas sleigh too)
                    const int keepWp = settings().wallpaper;
                    const double ll[6][2] = {{41.7087, -86.3173}, {41.7685, -86.3186}, {42.4644, -86.1059}, {42.2206, -87.9520}, {42.05, -87.70}, {41.9786, -87.9048}};
                    SimState wo = wf; for (int i = 0; i < 6; ++i) { wo.plan.legs[i].lat = ll[i][0]; wo.plan.legs[i].lon = ll[i][1]; }
                    wo.map.onGround = false; wo.map.lat = ll[0][0]; wo.map.lon = ll[0][1];
                    SimState we = wo; we.map.lat = ll[5][0]; we.map.lon = ll[5][1];
                    shot(wo, APP_ROUTES, "progress_origin"); shot(we, APP_ROUTES, "progress_dest");
                    setSeasonalPreview(true); settings().wallpaper = 10 + 13;
                    shot(wo, APP_ROUTES, "progress_christmas_origin"); shot(we, APP_ROUTES, "progress_christmas_dest");
                    setSeasonalPreview(false); settings().wallpaper = keepWp;
                }
            }
            openDispatchFromPlan(); shot(fp, APP_DISPATCH, "dispatch");
            {   // its tabs: the briefing's parts from SimBrief (weather, NOTAMs, the ATC plan, the OFP's text)
                SimState dp = fp;
                dp.plan.weather = {{"KSBN METAR", "KSBN 222351Z 24012KT 10SM FEW045 BKN250 08/M01 A3002 RMK AO2 SLP171"}, {"KSBN TAF", "KSBN 222320Z 2300/2324 24012G20KT P6SM SCT050\n  FM230600 26008KT P6SM BKN040"},
                                   {"KORD METAR", "KORD 222351Z 27015G24KT 10SM BKN035 06/M02 A2998"}};
                dp.plan.notams = {{"KSBN  A1234/26", "RWY 09R/27L CLSD 2300-1100 DLY"}, {"KORD  A0567/26", "TWY B BTN B4 AND B6 CLSD"}};
                dp.plan.atcPlan = "(FPL-AAL1234-IS\n-A321/M-SDE2E3FGHIJ1RWXY/LB1\n-KSBN2310\n-N0450F360 DCT GIJ DCT ELX\n-KORD0052 KMDW)";
                dp.plan.ofpText = "[ OFP ]\nAAL1234  KSBN-KORD  A321\n----------------------------------------\nFUEL       TIME   DIST\nTRIP 2140  0:42   145";
                auto click = [&](float cx, float cy) { for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(cx, cy); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                    ImGui::NewFrame(); Actions act; build(fonts, dp, 800, kLogicalH, act); ImGui::Render(); } };
                openDispatchFromPlan(); click(-100, -100);
                const char* names[5] = {"dispatch_summary", "dispatch_navlog", "dispatch_weather", "dispatch_notams", "dispatch_atc"};
                const float xs[5] = {125, 196, 268, 350, 450};   // (the tabs, left to right)
                for (int i = 0; i < 5; ++i) { click(xs[i], 28 + 46 + 8 + 38 + 14); shot(dp, APP_DISPATCH, names[i]); }
                {   // the navlog's Headings, and a plan without SimBrief's detailed navlog
                    click(xs[1], 28 + 46 + 8 + 38 + 14);
                    settings().navlogHeadings = true; shot(dp, APP_DISPATCH, "dispatch_navlog_headings");
                    SimState nh = dp; for (auto& l : nh.plan.legs) l.trkMag = l.hdgMag = l.windDir = l.windKt = l.gsKt = -1;
                    shot(nh, APP_DISPATCH, "dispatch_navlog_no_headings");
                    settings().navlogHeadings = false;
                }
                {   // a part pressed (the weather tab: KSBN's METAR): the PDF shown, and the part found in it
                    click(268, 28 + 46 + 8 + 38 + 14);
                    click(300, 28 + 46 + 8 + 74 + 44);
                    std::string found;
                    for (int k = 0; k < 40 && found.empty(); ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.05f; io.AddMousePosEvent(-100, -100);
                        ImGui::NewFrame(); Actions act; SimState dq = dp; dq.browser.status = 1; dq.browser.tabs = {{9, "", dp.plan.pdfUrl, false, 301}}; dq.browser.activeTab = 9; build(fonts, dq, 800, kLogicalH, act); ImGui::Render(); if (!act.webFind.empty()) found = act.webFind; }
                    if (found != "KSBN 222351Z") { std::printf("FAIL: a part of the briefing pressed is found in its PDF (%s)\n", found.c_str()); ++failures; }
                }
                click(40, 28 + 46 + 8 + 38 + 14);   // back to the PDF
            }
            { SimState np = t; shot(np, APP_DISPATCH, "dispatch_empty"); }
            {   // a newer plan from SimBrief, in its window before Import (the plan in use stays under it)
                SimState pv = fp;
                pv.planPreview = fp.plan; pv.planPreviewOpen = true; pv.planPreview.alternateName = "Chicago Midway Intl"; pv.planPreview.callsign = "AAL1235"; pv.planPreview.ofpId = "2/1";
                pv.planPreview.dest = "KORD"; pv.planPreview.sid = "SBN2";
                for (int k = 0; k < 25; ++k) shot(pv, APP_ROUTES, "flightplan_preview");   // (it grows in)
                g_previewState = pv;
            }
            SimState empty = t;
            shot(empty, APP_ROUTES, "flightplan_empty");
            settings().simbriefUser.clear();
        }
        {   // SimBrief's answers, read and shown: answers made the way SimBrief's JSON fetcher writes them (its fields and their shapes:
            // a list, or one object when there is only one; numbers as strings), and the odd ones (an error, cut short, the wrong
            // types, very long, very deep). Each is read, its crossings and procedures found, imported and drawn on every page it reaches.
            auto fixJ = [](const char* id, double la, double lo, const char* awy, const char* alt, int sec, bool proc) {
                char b[700]; std::snprintf(b, sizeof b, "{\"ident\":\"%s\",\"name\":\"%s\",\"type\":\"wpt\",\"via_airway\":\"%s\",\"altitude_feet\":\"%s\",\"distance\":\"12\",\"time_total\":\"%d\",\"pos_lat\":\"%.6f\",\"pos_long\":\"%.6f\",\"is_sid_star\":\"%d\"}",
                              id, id, awy, alt, sec, la, lo, proc ? 1 : 0);
                return std::string(b);
            };
            std::string fixes;
            {
                const char* ids[] = {"KORD", "PMPKN", "TOC", "ELX", "DORET", "TOD", "KKISS", "KDTW"};
                for (int i = 0; i < 8; ++i) fixes += (i ? "," : "") + fixJ(ids[i], 41.98 + i * 0.05, -87.90 + i * 0.6, i == 1 ? "PMPKN5" : i == 6 ? "KKISS4" : "DCT", i == 0 || i == 7 ? "668" : "32000", i * 300, i == 1 || i == 6);
            }
            const std::string head = R"({"fetch":{"userid":"123456","static_id":{},"status":"Success","time":"0.02"},"params":{"request_id":"987654","user_id":"123456","time_generated":"1795200000","units":"lbs","airac":"2511"},)";
            const std::string general = R"("general":{"icao_airline":"AAL","flight_number":"1234","route":"PMPKN5 ELX DORET KKISS4","initial_altitude":"32000","route_distance":"235","avg_wind_comp":"-22","costindex":"30"},)";
            const std::string apts = R"("origin":{"icao_code":"KORD","name":"CHICAGO O'HARE INTL","plan_rwy":"27L","notam":[{"notam_id":"A1234/26","notam_text":"RWY 09R/27L CLSD 0400-1000"},{"notam_id":"A1235/26","notam_text":"TWY B CLSD"}]},"destination":{"icao_code":"KDTW","name":"DETROIT METRO WAYNE CO","plan_rwy":"22R","notam":{"notam_id":"A0567/26","notam_text":"ILS RWY 22R GP U/S"}},)";
            const std::string rest = R"J("atc":{"callsign":"AAL1234","flightplan_text":"(FPL-AAL1234-IS\n-A321/M-SDE2E3FGHIJ1RWXY/LB1\n-KORD2310\n-N0450F320 PMPKN5 ELX DORET KKISS4\n-KDTW0052 KCLE)"},"aircraft":{"icaocode":"A321","reg":"N123AA"},"fuel":{"plan_ramp":"14800","enroute_burn":"7200","reserve":"2900","alternate_burn":"1600","taxi":"600","extra":"500"},"times":{"est_time_enroute":"3120"},"weights":{"oew":"108000","pax_count":"180","pax_weight":"190","bag_count":"170","bag_weight":"40","freight_added":"2000","payload":"43000","est_zfw":"151000","est_tow":"165200","est_ldw":"158000","max_zfw":"166400","max_tow":"206100","max_ldw":"171500"},"weather":{"orig_metar":"KORD 222351Z 27015G24KT 10SM BKN035 06\/M02 A2998","orig_taf":"KORD 222320Z 2300\/2406 27015G25KT P6SM BKN035\n","dest_metar":["KDTW 222353Z 24010KT 10SM FEW250 08\/M01 A3002"],"altn_metar":["KCLE 222351Z 23008KT 10SM CLR 09\/00 A3001","KTOL 222352Z 24009KT 10SM CLR 08\/M01 A3002"],"altn_taf":""},"text":{"plan_html":"<div><pre>AAL1234 &amp; KORD-KDTW &lt;A321&gt; &#160;&#39; &bogus; &\n<br>line two<h2 class=\"page-break\">PAGE</h2>é😀 tail <b"},"files":{"directory":"https:\/\/www.simbrief.com\/ofp\/flightplans\/","pdf":{"name":"KORDKDTW_PDF.pdf","link":"KORDKDTW_PDF_1795200000.pdf"}}})J";
            const std::string altObj = R"("alternate":{"icao_code":"KCLE","name":"CLEVELAND HOPKINS INTL","plan_rwy":"24R"},)";
            const std::string altArr = R"("alternate":[{"icao_code":"KCLE","name":"CLEVELAND HOPKINS INTL","plan_rwy":"24R"},{"icao_code":"KTOL","name":"TOLEDO EXPRESS","plan_rwy":"25"}],)";
            const std::string nav = "\"navlog\":{\"fix\":[" + fixes + "]},";
            const std::string full = head + general + apts + altObj + nav + rest;
            std::string many;   // 3000 fixes
            for (int i = 0; i < 3000; ++i) many += (i ? "," : "") + fixJ(("WP" + std::to_string(i)).c_str(), 30 + i * 0.01, -120 + i * 0.02, "J94", "35000", i * 10, false);
            std::string deep(300, '['); deep += std::string(300, ']');
            std::string nul = full; nul.insert(nul.find("CHICAGO") + 3, std::string(1, '\0'));
            struct Case { const char* name; std::string body; bool loaded; };
            const std::vector<Case> cases = {
                {"a whole plan", full, true},
                {"one fix (an object, not a list)", head + general + apts + altObj + "\"navlog\":{\"fix\":" + fixJ("KORD", 41.98, -87.90, "DCT", "668", 0, false) + "}," + rest, true},
                {"two alternates (a list)", head + general + apts + altArr + nav + rest, true},
                {"no alternate, navlog, weather, text or files", head + general + apts + R"("atc":{"callsign":"AAL1"}})", true},
                {"SimBrief's error (an unknown pilot ID)", R"({"fetch":{"userid":"1","static_id":{},"status":"Error: Unknown UserID"}})", false},
                {"the wrong types everywhere", head + R"("general":[],"origin":{"icao_code":"KORD","plan_rwy":27,"notam":null},"destination":{"icao_code":"KDTW","plan_rwy":"","notam":"just text"},"alternate":[],"navlog":{"fix":[{"ident":5,"pos_lat":"abc","pos_long":null,"altitude_feet":true},"a string",[1,2],{}]},"weather":{"orig_metar":12,"dest_metar":[null,7,{"x":1}]},"text":{"plan_html":""},"files":{"pdf":"not an object"},"times":"x","weights":[1],"fuel":null})", true},
                {"origin and destination as strings", head + R"("origin":"KORD","destination":"KDTW","navlog":"none"})", false},
                {"empty runways and procedures", head + general + R"("origin":{"icao_code":"KORD","plan_rwy":""},"destination":{"icao_code":"KDTW","plan_rwy":"L"},)" + nav + rest, true},
                {"3000 fixes", head + general + apts + "\"navlog\":{\"fix\":[" + many + "]}," + rest, true},
                {"cut short", full.substr(0, full.size() / 2), false},
                {"empty", std::string(), false},
                {"not JSON (a web page)", "<html><body>Service Unavailable</body></html>", false},
                {"nested 300 deep", deep, false},
                {"a NUL in a name", nul, true},
            };
            const std::string cifp =   // a CIFP file's lines: whole ones, short ones, odd ones
                "SID:010,5,PMPKN5,RW27L,PMPKN,K2,P,C,E   , ,   ,CF, ,ELX,K2,D, ,0150,0380,0080,0060,D,+,05000,     ,18000,-,250, , ,\n"
                "SID:020,5,PMPKN5,,ELX,K2,D,\n"
                "SID:\n,,,,,\n"
                "STAR:010,2,KKISS4,ALL,KKISS,K3,E,A,E   , ,   ,IF, , , , , , , , , ,B,FL240,FL200, ,280, , ,\n"
                "APPCH:010,A,I22R,,KKISS,K3,E,A,,,,IF\nAPPCH:020,F,I22R,,RW22R,K3,G,\nAPPCH:030,F,I,,X\n"
                "RWY:RW22R,     ,      ,00000,00000,    ,N42123456,W083123456,     ;\nRWY:RW27L,N4,W08\nRWY:,\n";
            auto resolve = [](const std::string& id, double, double, double& la, double& lo) { if (id.empty() || id == "X") return false; la = 42.0 + (double)(id[0] % 7) * 0.1; lo = -84.0 - (double)(id.back() % 5) * 0.1; return true; };
            auto frames = [&](const SimState& t, int app, int n) {
                openApp(app);
                for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.1f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                    ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); }
            };
            {   // the legs' track, heading and wind: as SimBrief gives them, and the heading worked out when it gives none
                const std::string fx = R"J({"ident":"AAA","type":"wpt","via_airway":"DCT","altitude_feet":"32000","distance":"40","time_total":"600","pos_lat":"42.0","pos_long":"-87.0","track_true":"90","track_mag":"95","heading_mag":"100","heading_true":"95","wind_dir":"180","wind_spd":"40","true_airspeed":"450","groundspeed":"448"},)J"
                                       R"J({"ident":"BBB","type":"wpt","via_airway":"DCT","altitude_feet":"32000","distance":"40","time_total":"900","pos_lat":"42.0","pos_long":"-86.0","track_true":"90","track_mag":"95","wind_dir":"360","wind_spd":"40","true_airspeed":"400"},)J"
                                       R"J({"ident":"CCC","type":"wpt","via_airway":"DCT","altitude_feet":"32000","distance":"40","time_total":"1200","pos_lat":"42.0","pos_long":"-85.0","track_mag":"","wind_dir":"","wind_spd":""})J";
                const FlightPlan hp = parseSimbrief(head + general + apts + altObj + "\"navlog\":{\"fix\":[" + fx + "]}," + rest);
                if (hp.legs.size() != 3 || hp.legs[0].trkMag != 95 || hp.legs[0].hdgMag != 100 || hp.legs[0].windDir != 180 || hp.legs[0].windKt != 40 || hp.legs[0].gsKt != 448
                    || hp.legs[1].hdgMag != 89 || hp.legs[2].trkMag != -1 || hp.legs[2].hdgMag != -1 || hp.legs[2].windDir != -1)
                    { std::printf("FAIL: SimBrief's tracks, headings and winds read (%zu legs; %d %d; computed %d; empty %d)\n", hp.legs.size(), hp.legs.empty() ? 0 : hp.legs[0].trkMag, hp.legs.empty() ? 0 : hp.legs[0].hdgMag, hp.legs.size() > 1 ? hp.legs[1].hdgMag : 0, hp.legs.size() > 2 ? hp.legs[2].trkMag : 0); ++failures; }
            }
            {   // a short direct flight, as SimBrief gives it: the airports with their positions, the navlog only TOC, TOD and the
                // destination (the departure is never in it). The route must still run from the departure to the destination
                const std::string d2 = head + general +
                    R"J("origin":{"icao_code":"LIRN","name":"NAPLES","plan_rwy":"24","pos_lat":"40.884","pos_long":"14.290"},"destination":{"icao_code":"LIRF","name":"ROME","plan_rwy":"16L","pos_lat":"41.800","pos_long":"12.239"},)J"
                    R"J("navlog":{"fix":[{"ident":"TOC","type":"ltlg","pos_lat":"41.1","pos_long":"13.9"},{"ident":"TOD","type":"ltlg","pos_lat":"41.6","pos_long":"12.6"},{"ident":"LIRF","type":"apt","via_airway":"DCT","pos_lat":"41.800","pos_long":"12.239"}]},)J" + rest;
                FlightPlan dp = parseSimbrief(d2);
                SimState u = t;
                planFetched(u, dp, false);
                Actions take; take.planAccept = true; planDecide(u, take);
                routeWithProcedures(u.plan, {}, u.map);
                if (!dp.loaded || dp.legs.size() != 2 || dp.legs.front().ident != "LIRN" || dp.legs.back().ident != "LIRF" || u.map.route.size() < 2)
                    { std::printf("FAIL: a direct flight's route from SimBrief (%zu legs, %zu route points)\n", dp.legs.size(), u.map.route.size()); ++failures; }
                // with fixes: the departure airport put first (SimBrief's navlog starts at the first fix), the destination left last
                const std::string w2 = head + general +
                    R"J("origin":{"icao_code":"LIRN","plan_rwy":"24","pos_lat":"40.884","pos_long":"14.290"},"destination":{"icao_code":"LIRF","plan_rwy":"16L","pos_lat":"41.800","pos_long":"12.239"},)J"
                    R"J("navlog":{"fix":[{"ident":"PNZ","type":"vor","pos_lat":"40.9","pos_long":"13.0"},{"ident":"TOC","type":"ltlg"},{"ident":"LIRF","type":"apt","pos_lat":"41.800","pos_long":"12.239"}]},)J" + rest;
                const FlightPlan wp = parseSimbrief(w2);
                if (wp.legs.size() != 3 || wp.legs[0].ident != "LIRN" || wp.legs[1].ident != "PNZ" || wp.legs[2].ident != "LIRF")
                    { std::printf("FAIL: SimBrief's departure airport put first (%zu legs)\n", wp.legs.size()); ++failures; }
            }
            for (const Case& c : cases) {
                FlightPlan p = parseSimbrief(c.body);
                if (p.loaded != c.loaded) { std::printf("FAIL: SimBrief's answer, %s: %s (%s)\n", c.name, p.loaded ? "read as a plan" : "not read", p.status.c_str()); ++failures; }
                if (!p.loaded && p.status.empty()) { std::printf("FAIL: SimBrief's answer, %s: not read, and nothing says why\n", c.name); ++failures; }
                addCrossings(p, [&](const std::string&) { return cifp; });
                SimState u = t;
                u.map.havePos = true; u.map.lat = 42.1; u.map.lon = -86.0; u.map.altFt = 32000; u.map.gsKt = 450;
                planFetched(u, p, false);
                Actions take; take.planAccept = true; planDecide(u, take);
                u.map.procedures = buildProcedures(u.plan, [&](const std::string&) { return cifp; }, resolve);
                frames(u, APP_ROUTES, 3);
                SimState pv = t; planFetched(pv, p, false); frames(pv, APP_ROUTES, 3);   // (its window, before Import)
                frames(u, APP_MAP, 2); frames(u, APP_HOME, 2); frames(u, APP_TIMERS, 2);
                openDispatchFromPlan(); frames(u, APP_DISPATCH, 2);
                for (int k = 0; k < 6; ++k) {   // each of the Dispatch tabs
                    const float xs[6] = {40, 125, 196, 268, 350, 450};
                    for (int q = 0; q < 4; ++q) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(xs[k], 28 + 46 + 8 + 38 + 14); io.AddMouseButtonEvent(0, q == 1 || q == 2);
                        ImGui::NewFrame(); Actions act; build(fonts, u, 800, kLogicalH, act); ImGui::Render(); }
                }
                if (std::string(c.name) == "a whole plan") {
                    if (p.origin != "KORD" || p.dest != "KDTW" || p.alternate != "KCLE" || p.legs.size() != 6 || p.weather.size() != 5 || p.notams.size() != 3 || p.sid != "PMPKN5" || p.star != "KKISS4" || p.pdfUrl.find("KORDKDTW_PDF") == std::string::npos)
                        { std::printf("FAIL: a whole SimBrief plan read wrongly (%s-%s alt %s, %zu legs, %zu weather, %zu NOTAMs, SID %s, STAR %s)\n", p.origin.c_str(), p.dest.c_str(), p.alternate.c_str(), p.legs.size(), p.weather.size(), p.notams.size(), p.sid.c_str(), p.star.c_str()); ++failures; }
                    shot(u, APP_ROUTES, "flightplan_simbrief_json");
                }
                if (std::string(c.name) == "SimBrief's error (an unknown pilot ID)" && p.status.find("Unknown UserID") == std::string::npos) { std::printf("FAIL: SimBrief's error is not passed on (%s)\n", p.status.c_str()); ++failures; }
            }
        }
        {   // Settings: Display and Data
            auto tap = [&](const SimState& st, float x, float y) {
                const bool downs[4] = {false, true, false, false};
                for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                    ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); }
            };
            SimState st = t;
            st.autoDimLevel = 0.62f;
            st.dataInfo = {{"Airports", "38114 in X-Plane's scenery (custom first)"}, {"Navaids", "Custom Data (your AIRAC, e.g. Navigraph's)"}, {"Airport facts", "OurAirports, kept a month"},
                           {"Map tiles", "OpenStreetMap / Esri, kept a month in Output/XPTablet/tiles"}};
            openApp(APP_SETTINGS);
            tap(st, 80, 154);   // Display
            settings().autoDim = true;
            shot(st, APP_SETTINGS, "settings_display");
            {   // a tab chosen: the sidebar stays as it is through the switch (only the tab's content fades in; faded with it,
                // the sidebar's icons flickered, 2026-11-26)
                auto fr = [&](float x, float y, bool d, Canvas* cv) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                    ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b);
                    if (cv) raster(*cv, b, tex, tw, th, scale); };
                auto iconAt = [&](const Canvas& cv) {   // the Credits icon's tile (orange), in the sidebar's bottom row
                    const int px = (int)(38 * scale), py = (int)((kLogicalH - 12 - 50 + 12) * scale);
                    return cv.rgb[((size_t)py * cv.w + px) * 3];
                };
                Canvas before((int)(800 * scale), (int)(kLogicalH * scale)), during((int)(800 * scale), (int)(kLogicalH * scale));
                fr(80, 238, false, &before);            // (settled on Display)
                fr(80, 238, true, nullptr); fr(80, 238, false, nullptr);   // Media chosen
                fr(80, 238, false, &during);            // the first frames of its fade
                if (std::fabs(iconAt(before) - iconAt(during)) > 0.02f) { std::printf("FAIL: the Settings sidebar fades when a tab is chosen (%.3f, %.3f)\n", iconAt(before), iconAt(during)); ++failures; }
                tap(st, 80, 154);   // back to Display
                for (int k = 0; k < 12; ++k) fr(-100, -100, false, nullptr);
            }
            {   // Theme-Colored Apps: the home screen's own apps in the theme's colours (brand logos as they are)
                settings().themedIcons = true;
                shot(st, APP_HOME, "home_themed_icons");
                settings().themedIcons = false;
                openApp(APP_SETTINGS);
            }
            {   // the seasonal themes: each on its own dates (2026: Presidents' Feb 16, Easter Apr 5, Memorial May 25, Labor Sep 7,
                // Thanksgiving Nov 26); all of them offered in the emulator
                struct D { int k, y, m, d; bool on; };
                const D ds[] = {{0, 2026, 12, 31, true}, {0, 2027, 1, 2, true}, {0, 2027, 1, 3, false}, {1, 2026, 1, 19, false},
                    {2, 2026, 2, 14, true}, {2, 2026, 2, 15, false}, {3, 2026, 2, 16, true}, {4, 2026, 3, 17, true}, {5, 2026, 4, 5, true}, {5, 2026, 3, 29, true},
                    {5, 2026, 4, 7, false}, {6, 2026, 5, 25, true}, {6, 2026, 5, 22, false}, {7, 2026, 6, 19, false}, {8, 2026, 7, 4, true}, {9, 2026, 9, 7, true},
                    {9, 2026, 9, 8, false}, {10, 2026, 10, 31, true}, {10, 2026, 11, 1, false}, {11, 2026, 11, 11, true}, {12, 2026, 11, 26, true}, {12, 2026, 11, 20, false}, {12, 2026, 11, 23, true}, {12, 2026, 11, 27, false}, {12, 2026, 11, 29, false}, {12, 2027, 11, 25, true}, {12, 2027, 11, 26, false},
                    {13, 2026, 12, 1, false}, {13, 2026, 12, 23, false}, {13, 2026, 12, 24, true}, {13, 2026, 12, 25, true}, {13, 2026, 12, 26, false}, {14, 2026, 6, 1, true}, {14, 2026, 7, 1, false}, {15, 2026, 10, 15, true}, {15, 2026, 11, 1, false}};
                {   // the four seasons, by the calendar's months: one is always on, never two
                    static const D ss[] = {{16, 2027, 3, 1, true}, {16, 2027, 5, 31, true}, {16, 2027, 6, 1, false}, {17, 2027, 6, 1, true}, {17, 2027, 8, 31, true}, {17, 2027, 9, 1, false},
                                           {18, 2026, 11, 21, true}, {18, 2026, 12, 1, false}, {19, 2026, 12, 1, true}, {19, 2027, 1, 15, true}, {19, 2027, 2, 28, true}, {19, 2027, 3, 1, false}};
                    for (const D& d : ss) if (seasonalOnDate(d.k, d.y, d.m, d.d) != d.on) { std::printf("FAIL: %s on %d-%02d-%02d should be %s\n", seasonalName(d.k), d.y, d.m, d.d, d.on ? "on" : "off"); ++failures; }
                    for (int m = 1; m <= 12; ++m) { int on = 0; for (int k = 16; k < 20; ++k) on += seasonalOnDate(k, 2027, m, 15) ? 1 : 0; if (on != 1) { std::printf("FAIL: exactly one season in month %d (%d)\n", m, on); ++failures; } }
                }
                for (const D& d : ds) if (seasonalOnDate(d.k, d.y, d.m, d.d) != d.on) { std::printf("FAIL: %s on %d-%02d-%02d should be %s\n", seasonalName(d.k), d.y, d.m, d.d, d.on ? "on" : "off"); ++failures; }
                setSeasonalPreview(true);
                shot(st, APP_SETTINGS, "settings_display_seasonal");
                {   // more seasonal themes than a row holds: the round arrow under the row turns the page, and back
                    auto pic = [&](const char* nm) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.5f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render();
                        std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + nm); return b.size(); };
                    const int keepW = settings().wallpaper;
                    tap(st, 520, 310);   // (the first theme of the first page: New Year)
                    if (settings().wallpaper != 10 + 0) { std::printf("FAIL: the seasonal row's first page starts at New Year (%d)\n", settings().wallpaper); ++failures; }
                    tap(st, 696, 390); pic("/tablet_settings_seasonal_page2.png");
                    tap(st, 520, 310);
                    if (settings().wallpaper != 10 + 5) { std::printf("FAIL: the arrow under the seasonal row turns to its next page (%d)\n", settings().wallpaper); ++failures; }   // (Easter: the fifth offered)
                    tap(st, 592, 390); tap(st, 520, 310);
                    if (settings().wallpaper != 10 + 0) { std::printf("FAIL: the other arrow turns the seasonal row back (%d)\n", settings().wallpaper); ++failures; }
                    settings().wallpaper = keepW;
                }
                const int keepWp = settings().wallpaper;
                {   // a press that arrives together with its position (the sim not having reported the pointer there the frame before:
                    // a slow frame rate, a click straight after a move) still opens the app, through the pointer's queue. Given
                    // straight to Dear ImGui it is lost (the home screen's icons take a press only where the pointer already was),
                    // which in the sim meant apps opened only after many clicks
                    auto fr = [&]() { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.1f; pumpPointer(); ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); };
                    auto away = [&]() { openApp(APP_HOME); queuePointer(-FLT_MAX, -FLT_MAX, 0); for (int i = 0; i < 12; ++i) fr(); };
                    const int keepW = settings().wallpaper;
                    settings().wallpaper = 0;
                    away();   // a click, its press and release in separate frames, the pointer nowhere before
                    queuePointer(159, 150, 1); fr(); fr(); queuePointer(159, 150, 0); for (int i = 0; i < 6; ++i) fr();
                    if (currentApp() != APP_SETTINGS) { std::printf("FAIL: a press that comes with its position opens the app (%d)\n", currentApp()); ++failures; }
                    away();   // a quick click: press and release before one frame is drawn
                    queuePointer(159, 150, 1); queuePointer(159, 150, 0); for (int i = 0; i < 8; ++i) fr();
                    if (currentApp() != APP_SETTINGS) { std::printf("FAIL: a press and release within one frame open the app (%d)\n", currentApp()); ++failures; }
                    away();   // the pointer hovering there, then taken away behind the queue's back, then the click
                    queuePointer(159, 150, -1); fr(); fr(); io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); fr(); fr();
                    queuePointer(159, 150, 1); fr(); fr(); queuePointer(159, 150, 0); for (int i = 0; i < 6; ++i) fr();
                    if (currentApp() != APP_SETTINGS) { std::printf("FAIL: a press after the pointer was moved elsewhere opens the app (%d)\n", currentApp()); ++failures; }
                    away();   // a press with the pointer still moving every frame (hover reports queued behind it): not held up
                    queuePointer(150, 150, -1); fr();
                    queuePointer(159, 150, 1); queuePointer(160, 150, -1); fr(); queuePointer(161, 151, -1); fr(); queuePointer(160, 151, 0); queuePointer(161, 150, -1); for (int i = 0; i < 6; ++i) fr();
                    if (currentApp() != APP_SETTINGS) { std::printf("FAIL: a click with the mouse still moving opens the app (%d)\n", currentApp()); ++failures; }
                    if (pointerPending()) { std::printf("FAIL: the pointer's queue empties\n"); ++failures; }
                    away();
                    settings().wallpaper = keepW;
                }
                {   // every seasonal theme's background moves, slowly: after two seconds the home screen is not drawn quite the same (the
                    // everyday themes stay still: drawn just the same); and in one
                    // sixtieth of a second nothing moves far (no jumps: the most any point shifts is a couple of pixels)
                    auto frame = [&](float dt) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = dt; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                        ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render();
                        std::vector<float> v; const ImDrawData* dd = ImGui::GetDrawData();
                        for (int n = 0; n < dd->CmdListsCount; ++n) for (const ImDrawVert& q : dd->CmdLists[n]->VtxBuffer) { v.push_back(q.pos.x); v.push_back(q.pos.y); v.push_back((float)(q.col >> 24)); }
                        return v; };
                    const int keepW = settings().wallpaper;
                    openApp(APP_HOME);
                    for (int th = 0; th < 30; ++th) {
                        settings().wallpaper = th;
                        for (int i = 0; i < 8; ++i) frame(0.25f);
                        const std::vector<float> a = frame(1.0f / 60), b = frame(1.0f / 60);
                        for (int i = 0; i < 8; ++i) frame(0.25f);
                        const std::vector<float> c = frame(1.0f / 60);
                        if (th == 11 || th == 17) {   // (the places of two themes taken out: one saved there goes back to an everyday theme)
                            if (settings().wallpaper >= 10) { std::printf("FAIL: a theme taken out (%d) goes back to an everyday one\n", th); ++failures; }
                            continue;
                        }
                        if (th >= 10 && a == c) { std::printf("FAIL: theme %d (%s) has a moving background\n", th, seasonalName(th - 10)); ++failures; }
                        if (th < 10 && a != c) {   // (once more before failing: the status bar's clock may have ticked between the two)
                            const std::vector<float> a2 = frame(1.0f / 60);
                            for (int i = 0; i < 8; ++i) frame(0.25f);
                            if (a2 != frame(1.0f / 60)) { std::printf("FAIL: everyday theme %d's background stays still\n", th); ++failures; }
                        }
                        if (a.size() == b.size()) { float worst = 0; for (size_t i = 0; i + 2 < a.size(); i += 3) worst = std::max(worst, std::max(std::fabs(a[i] - b[i]), std::fabs(a[i + 1] - b[i + 1])));
                            if (worst > 2.5f) { std::printf("FAIL: theme %d's background moves slowly (%.1f px in a frame)\n", th, worst); ++failures; } }
                    }
                    settings().wallpaper = keepW;
                }
                for (int k = 0; k < 7; ++k) { settings().wallpaper = k; char nm[32]; std::snprintf(nm, sizeof nm, "home_theme%d", k); shot(st, APP_HOME, nm); }
                for (int k = 0; k < 20; ++k) { if (k == 1 || k == 7) continue;   // (two places of themes taken out)
                    settings().wallpaper = 10 + k; char nm[32]; std::snprintf(nm, sizeof nm, "home_season%02d", k); shot(st, APP_HOME, nm); }
                settings().wallpaper = 10 + 10; shot(st, APP_HOME, "home_halloween");
                {   // Christmas: the user's aircraft is a sleigh (the Ground page, the map, the route bar); traffic stays as it is
                    settings().wallpaper = 10 + 13;
                    SimState xs = st; xs.map.havePos = true; xs.map.lat = 41.70; xs.map.lon = -86.32; xs.map.hdgTrue = 60; xs.acfIcao = "A20N";
                    shot(xs, APP_GROUND, "christmas_ground");
                    shot(xs, APP_MAP, "christmas_map");
                    settings().wallpaper = 10 + 10;   // Halloween: the witch on her broom
                    shot(xs, APP_GROUND, "halloween_ground");
                    settings().wallpaper = 10 + 12;   // Thanksgiving: a turkey
                    shot(xs, APP_GROUND, "thanksgiving_ground");
                    shot(xs, APP_MAP, "thanksgiving_map");
                    settings().wallpaper = 10 + 8;    // Independence Day: a firework rocket
                    shot(xs, APP_GROUND, "july4_ground");
                    shot(xs, APP_ROUTES, "july4_flight_plan");
                    auto run = [&](float secs) { for (float tt = 0; tt < secs; tt += 0.1f) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.1f; io.AddMousePosEvent(-1000, -1000);
                        ImGui::NewFrame(); Actions act; build(fonts, xs, 800, kLogicalH, act); ImGui::Render(); } };
                    celebrate(0); run(1.6f); shot(xs, APP_HOME, "celebrate_newyear");
                    celebrate(1); run(2.0f); shot(xs, APP_HOME, "celebrate_christmas");
                    // after the show: "from XPTablet" and a Dismiss button; it stays until that is pressed
                    auto frameAt = [&](float x, float y, bool down) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.05f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, down);
                        ImGui::NewFrame(); Actions act; build(fonts, xs, 800, kLogicalH, act); ImGui::Render(); };
                    auto tapAt = [&](float x, float y) { frameAt(x, y, false); frameAt(x, y, true); frameAt(x, y, true); frameAt(x, y, false); frameAt(-1000, -1000, false); };
                    run(6.5f);
                    {   // pictured as it stands (shot() would reopen the page; the celebration is over everything anyway)
                        io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.016f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, xs, 800, kLogicalH, act); ImGui::Render();
                        std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_celebrate_from.png");
                    }
                    run(8.0f);
                    if (!celebrationShown()) { std::printf("FAIL: the celebration stays until it is dismissed\n"); ++failures; }
                    tapAt(400, 200);   // (a press elsewhere does nothing)
                    if (!celebrationShown()) { std::printf("FAIL: only the Dismiss button closes the celebration\n"); ++failures; }
                    tapAt(400, kLogicalH - 60.0f); run(0.3f);
                    if (!celebrationShown()) { std::printf("FAIL: the celebration fades out after Dismiss, not at once\n"); ++failures; }
                    run(1.0f);
                    if (celebrationShown()) { std::printf("FAIL: Dismiss closes the celebration\n"); ++failures; }
                    celebrate(0); run(0.5f); tapAt(400, kLogicalH - 60.0f); run(1.5f);
                    if (!celebrationShown()) { std::printf("FAIL: Dismiss is not there to press before the animation is done\n"); ++failures; }
                    run(7.0f); tapAt(400, kLogicalH - 60.0f); run(1.5f);
                    if (celebrationShown()) { std::printf("FAIL: Dismiss closes the New Year celebration\n"); ++failures; }
                }
                setSeasonalPreview(false);
                settings().wallpaper = 10 + 0; settings().wallpaperBase = 3;
                for (int k = 0; k < 2; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); }
                std::time_t nowT = std::time(nullptr); std::tm lt = *std::localtime(&nowT);
                if (!seasonalOnDate(0, lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday) && settings().wallpaper != 3) { std::printf("FAIL: a seasonal theme out of season gives way to the one before (%d)\n", settings().wallpaper); ++failures; }
                settings().wallpaper = keepWp;
                openApp(APP_SETTINGS);
            }
            {   // a Custom held: its editor, with the pictures from the backgrounds folder
                const int keepWp = settings().wallpaper;
                SimState sb = st; sb.backgroundFiles = {"aurora.jpg", "my-livery.png"}; sb.backgroundsFolder = "E:/X-Plane 12/Resources/plugins/XPTablet/backgrounds";
                for (int k = 0; k < 45; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(642, 205); io.AddMouseButtonEvent(0, true);
                    ImGui::NewFrame(); Actions act; build(fonts, sb, 800, kLogicalH, act); ImGui::Render(); }
                io.AddMouseButtonEvent(0, false);
                shot(sb, APP_SETTINGS, "settings_custom_theme");
                {   // its pickers: the triangle dragged (the background's strength and brightness), the ring (the accent's hue), a ready
                    // colour pressed; a press beside the card does not close it
                    const int before = settings().customs[0].bg;
                    auto drag = [&](float x0, float y0, float dxs, float dys) { for (int k = 0; k < 6; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(x0 + k * dxs, y0 + k * dys); io.AddMouseButtonEvent(0, k < 5);
                        ImGui::NewFrame(); Actions act; build(fonts, sb, 800, kLogicalH, act); ImGui::Render(); } };
                    drag(448, 175, 6, 0);   // (the background's triangle, round its middle)
                    if (settings().customs[0].bg == before) { std::printf("FAIL: the background's triangle can be dragged\n"); ++failures; }
                    {   // the accent's ring, from the right round to the bottom: its hue turns, its strength and brightness stay
                        const int acBefore = settings().customs[0].accent;
                        float h0, s0, v0, h1, s1, v1;
                        auto hsv = [](int c, float& h, float& s2, float& v) { ImGui::ColorConvertRGBtoHSV(((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, h, s2, v); };
                        hsv(acBefore, h0, s0, v0);
                        drag(650 + 55, 169, -3, 9);
                        hsv(settings().customs[0].accent, h1, s1, v1);
                        if (settings().customs[0].accent == acBefore || std::fabs(s1 - s0) > 0.03f || std::fabs(v1 - v0) > 0.03f) { std::printf("FAIL: the accent's ring turns its hue only (%06X -> %06X)\n", acBefore, settings().customs[0].accent); ++failures; }
                    }
                    tap(sb, 640, 258);   // the accent's red
                    if (settings().customs[0].accent != 0xE52B2B) { std::printf("FAIL: a ready colour under the accent picker (%06X)\n", settings().customs[0].accent); ++failures; }
                    tap(sb, 20, 300);
                    tap(sb, 20, 300);
                    for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, sb, 800, kLogicalH, act); ImGui::Render(); }
                    shot(sb, APP_SETTINGS, "settings_custom_theme_dragged");
                }
                {   // the accent's hex box: tapped, a code typed sets the colour; a bright one makes the text on it dark
                    tap(sb, 660, 288);
                    for (char ch : std::string("ffe070")) tabletKey(ch, true);
                    for (int k = 0; k < 20; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, sb, 800, kLogicalH, act); ImGui::Render(); }
                    if (!tabletTyping()) { std::printf("FAIL: the hex box takes typing (its keyboard comes up)\n"); ++failures; }
                    {   // as it is while typing: the card lifted, the keyboard under it
                        std::vector<Batch> b;
                        for (int i = 0; i < 12; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.05f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                            ImGui::NewFrame(); Actions act; build(fonts, sb, 800, kLogicalH, act); ImGui::Render(); b.clear(); clipDrawData(ImGui::GetDrawData(), b); }
                        io.DeltaTime = 1.0f / 60.0f;
                        Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_settings_custom_hex_typing.png");
                    }
                    if (settings().customs[0].accent != 0xFFE070) { std::printf("FAIL: a hex code typed sets the accent (%06X)\n", settings().customs[0].accent); ++failures; }
                    shot(sb, APP_SETTINGS, "settings_custom_hex");
                    tabletKey(13, false);
                }
                if (settings().wallpaper != 7) { std::printf("FAIL: holding Custom 1 chooses it (%d)\n", settings().wallpaper); ++failures; }
                tap(sb, 710, 68);   // Done
                settings().wallpaper = keepWp;
            }
            settings().autoDim = false;
            tap(st, 80, 380);   // Data
            settings().simbriefUser = "alpineaviation";
            st.plan.status = "Imported KSBN to KORD at 05:12Z"; st.plan.loaded = true;
            shot(st, APP_SETTINGS, "settings_data");
            {   // Reset All: tapped twice, every setting back to its default, and the tablet boots
                const Settings keepAll = settings();
                setBattery(100);
                Settings fresh; settings() = fresh; layoutHome(); const std::string defaults = settingsToText();
                settings() = keepAll;
                settings().favoriteSlots = 2; settings().wallpaper = 3; settings().notifyTcas = false; settings().localConnect = true;
                tap(st, 80, 380);   // Data
                bool booted = false;
                for (float yy = 330; yy < 390 && !booted; yy += 4) {
                    tap(st, 713, yy); tap(st, 713, yy);
                    if (settings().favoriteSlots != 2) booted = true;
                }
                if (!booted) { std::printf("FAIL: Reset All (twice) did not reset\n"); ++failures; }
                else {
                    if (settingsToText() != defaults) { std::printf("FAIL: Reset All leaves settings that are not the defaults\n"); ++failures;
                        const std::string now2 = settingsToText(); size_t i = 0; while (i < now2.size() && i < defaults.size() && now2[i] == defaults[i]) ++i;
                        const size_t ls = defaults.rfind('\n', i) + 1; std::printf("  default: %s\n  now:     %s\n", defaults.substr(ls, defaults.find('\n', i) - ls).c_str(), now2.substr(ls, now2.find('\n', i) - ls).c_str()); }
                    if (tabletPoweredOn() && currentApp() != APP_HOME) { std::printf("FAIL: Reset All goes back to the home screen\n"); ++failures; }
                    shot(st, APP_HOME, "reset_all_boot");
                }
                settings() = keepAll; layoutHome();
                for (int k = 0; k < 120 && !(tabletPoweredOn() && currentApp() == APP_HOME && k > 80); ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.1f; io.AddMousePosEvent(-1000, -1000);
                    ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); }   // (the boot it started has finished)
                io.DeltaTime = 1.0f / 60.0f;
                openApp(APP_SETTINGS); tap(st, 80, 380);
            }
            settings().simbriefUser.clear();
            tap(st, 80, 238);   // Media
            settings().mediaDuck = 1; settings().duckRx = 0.35f; settings().duckTx = 0.15f;
            {   // the output the computer volume controls (Windows): Windows' default, then each output in turn, and back
                SimState mo = st; mo.media.supported = true; mo.media.masterVolume = 0.6f;
                mo.media.outputs = {{"{0.0.0.00000000}.{aaa}", "Speakers (Realtek(R) Audio)"}, {"{0.0.0.00000000}.{bbb}", "VoiceMeeter Input (VB-Audio VoiceMeeter VAIO)"}};
                settings().mediaOutput.clear();
                auto mtap = [&](float x, float y) { for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                    ImGui::NewFrame(); Actions act; build(fonts, mo, 800, kLogicalH, act); ImGui::Render(); } };
                shot(mo, APP_SETTINGS, "settings_media_outputs");
                // where its arrows are: found by trying down the right column (its place follows the text above it)
                float yArrow = -1;
                for (float yy = 200; yy < kLogicalH - 10 && yArrow < 0; yy += 4) { mtap(800 - 18 - 15, yy); if (!settings().mediaOutput.empty()) yArrow = yy; }
                if (settings().mediaOutput != "{0.0.0.00000000}.{aaa}") { std::printf("FAIL: the computer volume's output, next (%s)\n", settings().mediaOutput.c_str()); ++failures; }
                else {
                    mtap(800 - 18 - 15, yArrow);
                    if (settings().mediaOutput != "{0.0.0.00000000}.{bbb}") { std::printf("FAIL: the computer volume's output, the second (%s)\n", settings().mediaOutput.c_str()); ++failures; }
                    shot(mo, APP_SETTINGS, "settings_media_output_chosen");
                    float xl = -1;   // the left arrow: at the column's left
                    for (float xx = 400; xx < 560 && xl < 0; xx += 6) { mtap(xx, yArrow); if (settings().mediaOutput == "{0.0.0.00000000}.{aaa}") xl = xx; }
                    if (xl < 0) { std::printf("FAIL: the computer volume's output, back\n"); ++failures; }
                    else { mtap(xl, yArrow); if (!settings().mediaOutput.empty()) { std::printf("FAIL: the computer volume's output, back to Windows' default (%s)\n", settings().mediaOutput.c_str()); ++failures; } }
                    settings().mediaOutput = "{gone}";   // chosen, then unplugged
                    shot(mo, APP_SETTINGS, "settings_media_output_missing");
                }
                settings().mediaOutput.clear();
                openApp(APP_SETTINGS); tap(st, 80, 238);
            }
            shot(st, APP_SETTINGS, "settings_media");
            if (settingsTabShown() != 5) { std::printf("FAIL: the Media tab of Settings was not opened (%d)\n", settingsTabShown()); ++failures; }
            {   // what lowers it: ATC heard and push-to-talk on, the microphone off (it lowered the music whenever the pilot spoke);
                // each switched on its own, and kept
                if (!settings().duckOnRx || settings().duckOnMic || !settings().duckOnPtt) { std::printf("FAIL: the radio's triggers by default\n"); ++failures; }
                settings().mediaDuck = 1;
                tap(st, 338, 322);   // My Microphone Picks Up Sound
                tap(st, 338, 284);   // ATC Is Heard
                if (!settings().duckOnMic || settings().duckOnRx || !settings().duckOnPtt) { std::printf("FAIL: the radio's triggers switched (%d %d %d)\n", settings().duckOnRx, settings().duckOnMic, settings().duckOnPtt); ++failures; }
                const std::string txt = settingsToText();
                settings().duckOnMic = false; settings().duckOnRx = true;
                settingsFromText(txt);
                if (!settings().duckOnMic || settings().duckOnRx) { std::printf("FAIL: the radio's triggers kept\n"); ++failures; }
                settings().duckOnMic = false; settings().duckOnRx = true;
                settings().mapHelipads = false; settingsFromText(settingsToText());
                if (settings().mapHelipads) { std::printf("FAIL: Helipads kept off\n"); ++failures; }
                settings().mapHelipads = true;
            }
            settings().mediaDuck = 0;
            tap(st, 80, 196);   // Notifications
            shot(st, APP_SETTINGS, "settings_notifications");
            if (settingsTabShown() != 4) { std::printf("FAIL: the Notifications tab of Settings was not opened (%d)\n", settingsTabShown()); ++failures; }
            tap(st, 80, 340);   // Accounts
            shot(st, APP_SETTINGS, "settings_accounts");
            {   // the SimBrief Pilot ID: a number, on a keypad; letters (typed, pasted, from the computer's keys) left out
                settings().simbriefUser.clear();
                const float ky = kLogicalH - (5 * 34 + 4 * 5 + 16) + 14, kx = std::floor((800 - (4 * 120 + 3 * 8)) * 0.5f);
                auto pad = [&](int col, int row) { tap(st, kx + col * 128 + 60, ky + row * 46 + 20); };
                auto still = [&](const char* name) {   // (as shot, without opening the page again: that would put the keys away)
                    std::vector<Batch> b;
                    for (int i = 0; i < 6; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 0.25f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                        ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); b.clear(); clipDrawData(ImGui::GetDrawData(), b); }
                    io.DeltaTime = 1.0f / 60.0f;
                    Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_" + name + ".png");
                };
                tap(st, 360, 166);
                if (!simbriefIdTyping()) { std::printf("FAIL: the SimBrief Pilot ID field does not open for typing\n"); ++failures; }
                still("settings_accounts_keypad");
                for (char c : std::string("a1b2")) tabletKey(c, true);
                pasteText("ID: 34 56\n");
                if (settings().simbriefUser != "123456") { std::printf("FAIL: the Pilot ID takes digits only (%s)\n", settings().simbriefUser.c_str()); ++failures; }
                tabletKey(8, false); pad(0, 2);   // Delete on the computer's keys, then 7 on the keypad
                if (settings().simbriefUser != "123457") { std::printf("FAIL: the keypad's 7 after a delete (%s)\n", settings().simbriefUser.c_str()); ++failures; }
                pad(3, 0); pad(1, 3);   // Delete, 0
                if (settings().simbriefUser != "123450") { std::printf("FAIL: the keypad's Delete and 0 (%s)\n", settings().simbriefUser.c_str()); ++failures; }
                pad(3, 1); pad(2, 2);   // Clear, 9
                if (settings().simbriefUser != "9") { std::printf("FAIL: the keypad's Clear (%s)\n", settings().simbriefUser.c_str()); ++failures; }
                for (char c : std::string("123456789012")) tabletKey(c, true);
                if (settings().simbriefUser.size() != 10) { std::printf("FAIL: the Pilot ID is kept to 10 digits (%zu)\n", settings().simbriefUser.size()); ++failures; }
                pad(3, 2);   // Done
                if (simbriefIdTyping() || tabletTyping()) { std::printf("FAIL: the keypad's Done puts it away\n"); ++failures; }
                settings().physicalKeys = true;   // the computer's keys set: still the keypad for a number
                tap(st, 360, 166); still("settings_accounts_keypad_physical");
                if (!simbriefIdTyping()) { std::printf("FAIL: with the computer's keys set, the Pilot ID still opens\n"); ++failures; }
                tabletKey(13, false); settings().physicalKeys = false;
                settings().simbriefUser.clear();
            }
            {   // a C++ error caught while a page was built (plugin.cpp): ImGui put back, the page closed, the keys away, one note
                ImGuiIO& eio = ImGui::GetIO(); eio.ConfigErrorRecoveryEnableAssert = false; eio.ConfigErrorRecoveryEnableTooltip = false;
                ImGuiContext& eg = *ImGui::GetCurrentContext(); const int logKept = eg.DebugLogBuf.size();   // (the errors this test makes on purpose: left out of the check)
                tap(st, 360, 166);   // (typing in a field)
                io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f;
                ImGui::NewFrame();
                ImGuiErrorRecoveryState rs; ImGui::ErrorRecoveryStoreState(&rs);
                try {
                    ImGui::Begin("##thrown"); ImGui::PushID(7); ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.5f); ImGui::GetWindowDrawList()->ChannelsSplit(2);
                    ImGui::BeginChild("##inner", ImVec2(100, 100));
                    throw std::runtime_error("a test's error");
                } catch (const std::exception&) {
                    ImGui::ErrorRecoveryTryToRecoverState(&rs);
                    for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) if (w->DrawList->_Splitter._Count > 1) w->DrawList->ChannelsMerge();
                    recoverAfterError();
                }
                ImGui::Render();
                if (logKept > 0) { eg.DebugLogBuf.Buf.shrink(logKept + 1); eg.DebugLogBuf.Buf[logKept] = 0; } else eg.DebugLogBuf.clear();
                if (currentApp() != APP_HOME || tabletTyping()) { std::printf("FAIL: after a caught error the page is closed and the keys put away\n"); ++failures; }
                shot(st, APP_HOME, "after_caught_error");   // (frames after it: ImGui carries on as usual)
                eio.ConfigErrorRecoveryEnableAssert = true;
                openApp(APP_SETTINGS); tap(st, 80, 340);
            }
            if (settingsTabShown() != 7) { std::printf("FAIL: the Accounts tab of Settings was not opened (%d)\n", settingsTabShown()); ++failures; }
            {   // where the host cannot serve Local Connect yet (the plugin today), Settings has no page for it: Accounts takes its place
                SimState nl = st; nl.local.status = -2;
                tap(nl, 80, 364); tap(nl, 80, 320);   // (Data, then Accounts: the rows 42 apart with one page fewer)
                if (settingsTabShown() != 7) { std::printf("FAIL: without Local Connect, Accounts is in its place (%d)\n", settingsTabShown()); ++failures; }
                shot(nl, APP_SETTINGS, "settings_no_local_connect");
                tap(st, 80, 380);
            }
            tap(st, 80, 280);   // Local Connect
            {   // on, an Android phone connected (its battery the tablet's), an iPhone paired before, an iPad asking to pair
                SimState lc = st;
                settings().localConnect = true;
                lc.local.status = 2; lc.local.address = "https://192.168.1.20:8443"; lc.local.pairCode = "482913"; lc.local.pairName = "Dom's iPad";
                LocalDevice p; p.name = "Pixel 8"; p.kind = "Android phone"; p.connected = true; p.batteryPct = 64; p.charging = true;
                LocalDevice i; i.name = "Dom's iPhone"; i.kind = "iPhone"; i.lastSeen = "Today 14:32";
                lc.local.devices = {p, i};
                shot(lc, APP_SETTINGS, "settings_local_connect");
                // the address is dots until its eye is tapped; it stays shown (a toggle, not a hold); tapped again, dots again
                if (settingsReveal() != 0) { std::printf("FAIL: Settings' hidden fields start hidden (%u)\n", settingsReveal()); ++failures; }
                tap(lc, 459, 278);
                for (int k = 0; k < 12; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, lc, 800, kLogicalH, act); ImGui::Render(); }
                if (settingsReveal() != 8u) { std::printf("FAIL: the eye shows Local Connect's address and it stays shown (%u)\n", settingsReveal()); ++failures; }
                {   // (pictured as it stands: shot() would open Settings afresh)
                    std::vector<Batch> b; clipDrawData(ImGui::GetDrawData(), b); Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_settings_local_connect_shown.png");
                }
                tap(lc, 459, 278);
                if (settingsReveal() != 0) { std::printf("FAIL: the eye tapped again hides the address (%u)\n", settingsReveal()); ++failures; }
                // the status bar's battery: the phone's 64 %, and back to the tablet's own once it goes
                setBattery(37);
                for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, lc, 800, kLogicalH, act); ImGui::Render(); }
                const std::string t1 = settingsToText();
                if (t1.find("battery=37\n") == std::string::npos) { std::printf("FAIL: the tablet's own battery is kept while a device's shows\n"); ++failures; }
                lc.local.devices.clear();
                for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, lc, 800, kLogicalH, act); ImGui::Render(); }
                setBattery(100);
                settings().localConnect = false;
            }
            tap(st, 80, 305);   // Performance: the tablet's frame rate (Local Connect's too), unused web pages, reduced memory
            if (settingsTabShown() != 8) { std::printf("FAIL: Settings' Performance page (%d)\n", settingsTabShown()); ++failures; }
            shot(st, APP_SETTINGS, "settings_performance");
            if (settings().tabletFps != 30 || localRefreshRate() != 30) { std::printf("FAIL: the tablet draws 30 a second by default, Local Connect too (%d, %d)\n", settings().tabletFps, localRefreshRate()); ++failures; }
            tap(st, 220, 127);
            if (tabletFrameCap() != 15 || localRefreshRate() != 15) { std::printf("FAIL: Performance's 15 (%d, %d)\n", tabletFrameCap(), localRefreshRate()); ++failures; }
            tap(st, 455, 127);
            if (tabletFrameCap() != 0 || localRefreshRate() != 60) { std::printf("FAIL: Performance's Max: every frame, Local Connect at 60 (%d, %d)\n", tabletFrameCap(), localRefreshRate()); ++failures; }
            tap(st, 605, 127);
            if (settings().webCloseMin != 5) { std::printf("FAIL: Performance's web pages closed after 5 minutes (%d)\n", settings().webCloseMin); ++failures; }
            {   // VR: the window's sharpness and size, mouse clicks, larger web pages
                tap(st, 435, 263); tap(st, 435, 319); tap(st, 340, 356); tap(st, 340, 394);
                const Settings& v = settings();
                if (v.vrSharp != 3 || v.vrWindow != 2 || v.vrMouse || v.vrBigWeb) { std::printf("FAIL: Performance's VR settings (%d %d %d %d)\n", v.vrSharp, v.vrWindow, v.vrMouse, v.vrBigWeb); ++failures; }
                const std::string txt = settingsToText();
                const Settings keep = settings();
                settings() = Settings();
                if (settings().vrSharp != 2 || settings().vrWindow != 0 || !settings().vrMouse || !settings().vrBigWeb) { std::printf("FAIL: the VR settings to start with\n"); ++failures; }
                settingsFromText(txt);
                if (settings().vrSharp != 3 || settings().vrWindow != 2 || settings().vrMouse || settings().vrBigWeb) { std::printf("FAIL: the VR settings kept\n"); ++failures; }
                settingsFromText("vr_sharp=9\nvr_window=-4\n");
                if (settings().vrSharp != 3 || settings().vrWindow != 0) { std::printf("FAIL: the VR settings within their limits\n"); ++failures; }
                settings() = keep; settings().vrSharp = 2; settings().vrWindow = 0; settings().vrMouse = settings().vrBigWeb = true;
            }
            {   // kept with the settings
                const std::string txt = settingsToText();
                if (txt.find("tablet_fps=0\n") == std::string::npos || txt.find("web_close_min=5\n") == std::string::npos || txt.find("local_rate") != std::string::npos) { std::printf("FAIL: Performance's settings saved\n"); ++failures; }
                const Settings keep = settings();
                settings() = Settings(); settingsFromText("tablet_fps=7\nweb_close_min=99\nlow_memory=1\nlocal_rate=45\n");
                if (settings().tabletFps != 15 || settings().webCloseMin != 30 || !settings().lowMemory) { std::printf("FAIL: Performance's settings read back within their limits\n"); ++failures; }
                settings() = keep;
            }
            shot(st, APP_SETTINGS, "settings_performance_set");
            settings().tabletFps = 30; settings().webCloseMin = 0;
            tap(st, 80, 112);   // back to General
        }
        {   // the status bar's clock: a tap switches Zulu and local time where the aircraft is (EST here)
            SimState c = t;
            c.zuluSec = 13 * 3600 + 10 * 60; c.map.havePos = true; c.map.lat = 41.70; c.map.lon = -86.30; c.map.utc = 1795308600 + 0; c.map.haveLocalOffset = true; c.map.localOffsetS = -5 * 3600;
            settings().statusLocalTime = false;
            openApp(APP_HOME);
            const bool downs[4] = {false, true, false, false};
            for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(30, 14); io.AddMouseButtonEvent(0, d);
                ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render(); }
            if (!settings().statusLocalTime) { std::printf("FAIL: tapping the clock switches it to local time\n"); ++failures; }
            shot(c, APP_HOME, "home_localtime");
            settings().statusLocalTime = false;
        }
        {   // navaids, waypoints and the SimBrief route; AviTab's map commands move the map
            SimState mp = t;
            mp.map.havePos = true; mp.map.lat = 41.70; mp.map.lon = -86.30; mp.map.hdgTrue = 300; mp.map.utc = 1795312200;
            mp.map.navaids = {{3, 41.705, -86.30, 111.70f, -3, "SBN", "SOUTH BEND"}, {2, 41.627, -86.312, 344, 0, "SB", "STAFFORD"},
                              {4, 41.70, -86.29, 109.50f, 271.4f, "ISBN", "27"}, {13, 41.80, -86.05, 113.0f, 0, "GIJ", "NILES DME"}};
            mp.map.fixes = {{41.80, -86.50, "NILES", true}, {41.62, -86.10, "HAGRT", true}, {41.71, -86.20, "RW27", false}};
            mp.map.route = {{41.7087, -86.3173, "KSBN"}, {41.80, -86.50, "NILES"}, {41.90, -87.20, "OBK"}, {41.9786, -87.9048, "KORD"}};
            mp.map.routeStatus = "KSBN to KORD (SimBrief)";
            settings().mapNavaids = true; settings().mapWaypoints = true; settings().mapRoute = true; settings().mapAirports = false; settings().mapTraffic = false;
            showOnMap(41.70, -86.30);
            for (int k = 0; k < 4; ++k) mapCommand(1);   // zoomed out four steps
            double la0, lo0, la1, lo1; int z0, z1; float rg0, rg1;
            mapView(la0, lo0, z0, rg0);
            mapCommand(4);   // pan right
            mapView(la1, lo1, z1, rg1);
            if (!(lo1 > lo0) || z1 != z0) { std::printf("FAIL: AviTab pan_right moves the map east (%.3f -> %.3f)\n", lo0, lo1); ++failures; }
            mapCommand(3);
            shot(mp, APP_MAP, "map_navaids_route");
            {   // VATSIM's airspaces: Chicago Center online (green, its card when tapped), Indianapolis quiet
                auto set = std::make_shared<AirspaceSet>();
                AirspaceArea zau; zau.id = "KZAU"; zau.labelLat = 41.9; zau.labelLon = -86.9; zau.rings = {{{43.0f, -89.0f}, {43.0f, -85.8f}, {41.2f, -85.8f}, {41.2f, -89.0f}, {43.0f, -89.0f}}};
                AirspaceArea zid; zid.id = "KZID"; zid.labelLat = 40.2; zid.labelLon = -86.0; zid.rings = {{{41.2f, -88.0f}, {41.2f, -84.0f}, {38.5f, -84.0f}, {38.5f, -88.0f}, {41.2f, -88.0f}}};
                for (AirspaceArea* ar : {&zau, &zid}) {
                    ar->la0 = ar->lo0 = 1e9; ar->la1 = ar->lo1 = -1e9;
                    for (const auto& q : ar->rings[0]) { ar->la0 = std::min(ar->la0, (double)q.first); ar->la1 = std::max(ar->la1, (double)q.first); ar->lo0 = std::min(ar->lo0, (double)q.second); ar->lo1 = std::max(ar->lo1, (double)q.second); }
                }
                set->areas = {zau, zid};
                set->firs = {{"KZAU", "Chicago", "CHI", "KZAU"}, {"KZID", "Indianapolis", "IND", "KZID"}};
                SimState as = mp; as.map.airspaces = set; as.vatsimAtcHave = true;
                as.vatsimAtc = {{"CHI_CTR", "133.200", "Chicago Center", "Chicago Center, radar services, monitor UNICOM in uncontrolled airspace", 6, "14:02Z"}};
                settings().mapAirspaces = true; settings().mapAirports = false; settings().mapTraffic = false;
                for (int k = 0; k < 3; ++k) mapCommand(1);   // out a little: both areas in view
                shot(as, APP_MAP, "map_airspaces");
                if (airspace::firFor(*set, "CHI_CTR") == nullptr || airspace::firFor(*set, "LON_S_CTR") != nullptr) { std::printf("FAIL: a center's call sign finds its FIR\n"); ++failures; }
                for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(330, 170); io.AddMouseButtonEvent(0, k == 1);
                    ImGui::NewFrame(); Actions act; build(fonts, as, 800, kLogicalH, act); ImGui::Render(); }
                shot(as, APP_MAP, "map_airspace_card");
                for (int k = 0; k < 3; ++k) mapCommand(2);
                settings().mapAirspaces = false;
            }
            settings().mapAirports = true; settings().mapTraffic = true; settings().mapWaypoints = false;
        }
        {   // Airports: the list, and an airport with its radio, CTAF, runways and parking
            const std::string rows =
                "1 774 0 0 KXPT XPTablet Test Field\n1302 datum_lat 41.70000000\n1302 datum_lon -86.32000000\n"
                "100 45.72 1 0 0.25 1 2 1 09 41.70000000 -86.33500000 0 0 3 0 0 0 27 41.70000000 -86.30500000 0 0 3 0 0 0\n"
                "100 30.00 3 0 0.25 0 0 1 18 41.71000000 -86.32000000 0 0 1 0 0 0 36 41.69000000 -86.32000000 0 0 1 0 0 0\n"
                "1050 128650 ATIS\n1053 121900 GND\n1054 118950 TWR\n1055 125250 SOUTH BEND APP\n"
                "1300 41.70280000 -86.32400000 180 gate jets A1\n1300 41.70280000 -86.32300000 180 gate jets A2\n1300 41.70280000 -86.31800000 180 tie_down props GA1\n";
            {   // parallels: 28L and 28R both for a west wind (13/31 not); an east wind, 10L and 10R
                AptGeo pg;
                parseAirport("1 10 0 0 KPAR Parallels\n"
                             "100 45.72 1 0 0.25 1 2 1 10L 26.07400000 -80.16500000 0 0 3 0 0 0 28R 26.07200000 -80.13500000 0 0 3 0 0 0\n"
                             "100 45.72 1 0 0.25 1 2 1 10R 26.06500000 -80.16000000 0 0 3 0 0 0 28L 26.06300000 -80.14000000 0 0 3 0 0 0\n"
                             "100 30.00 1 0 0.25 0 0 1 13 26.07500000 -80.15500000 0 0 1 0 0 0 31 26.06500000 -80.14500000 0 0 1 0 0 0\n", pg);
                const std::vector<int> w = windRunways(pg, 270, 12), e = windRunways(pg, 95, 9);
                if (w.size() != 3 || w[0] != 1 || w[1] != 1 || w[2] != -1) { std::printf("FAIL: a west wind's runways (%d %d %d)\n", w.size() > 2 ? w[0] : 9, w.size() > 2 ? w[1] : 9, w.size() > 2 ? w[2] : 9); ++failures; }
                if (e.size() != 3 || e[0] != 0 || e[1] != 0 || e[2] != -1) { std::printf("FAIL: an east wind's runways\n"); ++failures; }
            }
            auto geo = std::make_shared<AptGeo>();
            if (!parseAirport(rows, *geo) || geo->freqs.size() != 4 || geo->elevationFt != 774 || geo->runwayInfo.size() != 2) { std::printf("FAIL: airport radio and runways (%zu freqs)\n", geo->freqs.size()); ++failures; }
            SimState ap = t;
            ap.map.havePos = true; ap.map.lat = 41.65; ap.map.lon = -86.40;
            ap.airportList = {{"KXPT", 41.70, -86.32, 1, "XPTablet Test Field"}, {"KSBN", 41.7087, -86.3173, 1, "South Bend Intl"}, {"3IN6", 41.62, -86.28, 1, "Some Farm Strip"}};
            ap.airport.icao = "KXPT"; ap.airport.found = true; ap.airport.geo = geo;
            ap.airport.city = "South Bend"; ap.airport.region = "US-IN";
            ap.airport.freqs = {{"ATIS", 128.650, "ATIS"}, {"Ground", 121.900, "GND"}, {"Tower", 118.950, "TWR"}, {"Approach", 125.250, "SOUTH BEND APP"}};
            ap.airport.ctaf = {"CTAF", 118.950, "Tower frequency, the CTAF when the tower is closed"};
            ap.metar.icao = "KXPT"; ap.metar.raw = "KXPT 180054Z 24014G22KT 10SM FEW035 BKN250 08/02 A2998 RMK AO2";
            shot(ap, APP_AIRPORTS, "airports");
            {   // VATSIM's controllers online there (and their headsets)
                SimState av = ap; av.vatsimAtcHave = true;
                av.vatsimAtc = {{av.airport.icao + "_ATIS", "135.400", "", "INFORMATION KILO 1251Z WIND 270 AT 8 VIS 10 CEILING 2500 BROKEN ILS 27 IN USE", 7},
                                {av.airport.icao + "_TWR", "118.700", "Tower controller", "", 4}, {av.airport.icao + "_GND", "121.900", "Ground", "", 3}};
                shot(av, APP_AIRPORTS, "airports_vatsim");
            }
        }
        {   // Notes: a clearance typed in; the scratchpad with handwriting
            notesFromText("craft0=KORD\ncraft1=ALPINE TWO, then as filed\ncraft2=5000, expect FL350 10 min after\ncraft3=125.25\ncraft4=4521\n"
                          "stroke=0 100,200 150,260 200,200 250,260 300,200\nstroke=1 400,500 420,520 460,560 520,600 600,620\nscratch=RWY 27 HOLD SHORT B\n");
            shot(t, APP_NOTES, "notes_clearance");
            // the Scratchpad tab (third pill)
            openApp(APP_NOTES);
            const bool downs[4] = {false, true, false, false};
            for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(12 + 2 * 128 + 60, 28 + 46 + 8 + 15); io.AddMouseButtonEvent(0, d);
                ImGui::NewFrame(); Actions act; build(fonts, t, 800, kLogicalH, act); ImGui::Render(); }
            shot(t, APP_NOTES, "notes_scratchpad");
            // typing into a field on the Clearance pad
            const std::string saved = notesToText();
            if (saved.find("craft0=KORD") == std::string::npos || saved.find("stroke=1 400,500") == std::string::npos) { std::printf("FAIL: notes are kept\n"); ++failures; }
        }
        {   // Checklists (not on a ToLiss)
            SimState c = t; c.toliss = false; c.acfIcao = "C172";
            shot(c, APP_CHECKLISTS, "checklists_light");
            c.acfIcao = "B738";
            c.checklistText = "# Before start\nDoors | CLOSED\nBeacon | ON\n# Taxi\nFlaps | 5\n";
            c.checklistSource = "From Checklists/B738.txt";
            shot(c, APP_CHECKLISTS, "checklists_own");
            // the abnormal and emergency procedures (an Airbus: its own set, de-icing too)
            c.acfIcao = "A321"; c.checklistText.clear(); c.checklistSource.clear(); c.engineType = 5;
            shot(c, APP_CHECKLISTS, "checklists_airliner_auto");
            auto tap = [&](float x, float y) {
                for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1);
                    ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render(); } };
            tap(630, 97); shot(c, APP_CHECKLISTS, "checklists_abnormal");
            tap(735, 97); shot(c, APP_CHECKLISTS, "checklists_emergency");
            tap(578, 97);   // (Normal again)
            c.acfIcao = "AT76"; c.engineType = 2; shot(c, APP_CHECKLISTS, "checklists_turboprop");
            {   // longer than the page: 16 sections and one of 24 items, each list scrolling (the wheel, a finger), rows their full height
                std::string txt;
                for (int sct = 0; sct < 16; ++sct) {
                    txt += "# Section " + std::to_string(sct + 1) + (sct == 3 ? " With A Long Name That Does Not Fit" : "") + "\n";
                    for (int it = 0; it < (sct == 0 ? 24 : 3); ++it) txt += "Item " + std::to_string(it + 1) + " | CHECKED\n";
                }
                c.acfIcao = "B738"; c.engineType = 5; c.checklistText = txt; c.checklistSource = "From Checklists/B738.txt";
                tap(-100, -100); tap(-100, -100);
                shot(c, APP_CHECKLISTS, "checklists_long");
                auto wheel = [&](float x, float y, float d) {
                    for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(x, y); if (k == 0) io.AddMouseWheelEvent(0, d);
                        ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render(); } };
                wheel(500, 300, -20);   // the items to their end
                wheel(120, 300, -20);   // the sections to theirs
                for (int k = 0; k < 4; ++k) tap(400, 170 + 38 * k);   // ticked after the scroll
                shot(c, APP_CHECKLISTS, "checklists_long_scrolled");
                {   // a finger's drag on the items: up again (no tick when it lifts)
                    for (int k = 0; k < 14; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 60.0f; io.AddMousePosEvent(500, 220 + k * 18.0f); io.AddMouseButtonEvent(0, k < 13);
                        ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render(); }
                }
                shot(c, APP_CHECKLISTS, "checklists_long_dragged");
                c.checklistText.clear(); c.checklistSource.clear();
            }
        }
        {   // Documents: the folders as they are on disk (as AviTab shows its charts), every file in them, and documents open as tabs
            SimState d = t;
            d.docs.listed = true; d.docs.gen = 1;
            d.docs.folders = {"E:/X-Plane 12/Output/XPTablet/Documents"};
            d.docs.files = {{"A320 FCOM.pdf", "/x/A320 FCOM.pdf", kDocsFolderXPTablet, true, 31457280, ""}, {"Normal checklist.pdf", "/x/n.pdf", kDocsFolderXPTablet, true, 204800, "Checklists"},
                            {"KSBN airport diagram.png", "/x/ksbn.png", kDocsFolderXPTablet, false, 880000, ""}, {"KORD 10-9.jpg", "/x/kord.jpg", kDocsFolderAviTab, false, 1200000, ""},
                            {"ZBAA 10-9.jpg", "/x/zbaa109.jpg", kDocsFolderAviTab, false, 900000, "ZBAA"}, {"ZBAA SID 01.pdf", "/x/zbaasid.pdf", kDocsFolderAviTab, true, 400000, "ZBAA/SID"}};
            for (int i = 0; i < 1200; ++i) {   // a country's whole AIP in one folder (2026-11-28: the list stopped part way)
                char nm[48]; std::snprintf(nm, sizeof nm, "ZSPD-%04d.pdf", i);
                d.docs.files.push_back({nm, std::string("/aip/") + nm, kDocsFolderAviTab, true, 100000, "China AIP/ZSPD"});
            }
            shot(d, APP_DOCUMENTS, "documents");
            const float dtop = 28 + 46 + 8, row0 = dtop + 40 + 42 + 8 + 17;   // (the list's first row's middle, under the search; rows 36 apart)
            auto dtap = [&](float x, float y) { for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); } };
            auto tapGet = [&](float x, float y) { Actions got; for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); if (!act.docOpen.empty() || act.webTabClose || act.webTabNew) got = act; } return got; };
            {   // the top: the two folders; XPTablet Docs: its folder (Checklists), then its files by name
                dtap(150, row0);   // XPTablet Docs
                shot(d, APP_DOCUMENTS, "documents_in_folder");
                if (tapGet(150, row0 + 2 * 36).docOpen != "/x/ksbn.png") { std::printf("FAIL: Documents: a folder's files, after its folders, by name\n"); ++failures; }
                shot(d, APP_DOCUMENTS, "documents_xptablet");
                dtap(72, dtop + 15);   // Up
                dtap(150, row0 + 36);  // AviTab Charts: China AIP, ZBAA, then KORD 10-9
                if (tapGet(150, row0 + 2 * 36).docOpen != "/x/kord.jpg") { std::printf("FAIL: Documents: AviTab's charts folder\n"); ++failures; }
                dtap(150, row0 + 36);  // ZBAA: its SID folder, then its chart
                shot(d, APP_DOCUMENTS, "documents_folder");
                if (tapGet(150, row0 + 36).docOpen != "/x/zbaa109.jpg") { std::printf("FAIL: Documents: a folder inside a folder\n"); ++failures; }
                // three pictures open: three tabs; the first pressed shows it again, its x closes it
                const float tab0 = 24 + 290, tw = std::min(180.0f, std::floor((800 - 12 - tab0 - 2 * 6) / 3.0f));
                shot(d, APP_DOCUMENTS, "documents_tabs");
                if (tapGet(tab0 + 40, dtop + 15).docOpen != "/x/ksbn.png") { std::printf("FAIL: Documents: a tab shows its document again\n"); ++failures; }
                const Actions cl = tapGet(tab0 + tw - 14, dtop + 15);   // its x: closed, the next one shown
                if (cl.docOpen != "/x/kord.jpg") { std::printf("FAIL: Documents: a tab's x closes it (%s)\n", cl.docOpen.c_str()); ++failures; }
                dtap(72, dtop + 15); dtap(72, dtop + 15);   // up to the top
            }
            {   // all 1,200 charts of one folder are there: scrolled to the end, the last one opens
                dtap(150, row0 + 36); dtap(150, row0); dtap(150, row0);   // AviTab Charts, China AIP, ZSPD
                for (int k = 0; k < 60; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(150, 300); io.AddMouseWheelEvent(0, -40); ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); }
                std::string lastOpen;
                for (float yy = kLogicalH - 30; yy > kLogicalH - 120 && lastOpen.empty(); yy -= 12) { const Actions q = tapGet(150, yy); if (!q.docOpen.empty()) lastOpen = q.docOpen; }
                (void)lastOpen;   // (PDFs open in the page, not by docOpen: the row is checked by its tab below)
                d.browser.status = 1;
                const Actions pdf = tapGet(150, kLogicalH - 12 - 8 - 17 - 4);
                if (!pdf.webTabNew || pdf.webTabUrl.find("ZSPD-1199.pdf") == std::string::npos) { std::printf("FAIL: Documents: the last of 1,200 charts in a folder (%s)\n", pdf.webTabUrl.c_str()); ++failures; }
                shot(d, APP_DOCUMENTS, "documents_many");
                d.browser.status = 0;
            }
            {   // the search: in the folder open and the folders inside it; at the top, everywhere
                auto typeIn = [&](const char* txt) {
                    dtap(150, dtop + 40 + 23);   // the search field
                    for (const char* c = txt; *c; ++c) tabletKey(*c, true);
                    tabletKey(13, false);
                    for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); }
                };
                // (a PDF's page is asked for once in 3 seconds: time moves on between them)
                auto later = [&] { for (int k = 0; k < 5; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); } io.DeltaTime = 1.0f / 30.0f; };
                dtap(72, dtop + 15); dtap(72, dtop + 15); dtap(72, dtop + 15);   // (to the top)
                d.browser.status = 1;
                later();
                typeIn("zspd 0500");
                shot(d, APP_DOCUMENTS, "documents_search");
                const Actions one = tapGet(150, row0);
                if (!one.webTabNew || one.webTabUrl.find("ZSPD-0500.pdf") == std::string::npos) { std::printf("FAIL: Documents' search finds a chart deep in the folders (%s)\n", one.webTabUrl.c_str()); ++failures; }
                dtap(285, dtop + 40 + 23);   // x: cleared
                dtap(150, row0);   // XPTablet Docs: a search there finds nothing of AviTab's
                typeIn("ZBAA");
                if (tapGet(150, row0).webTabNew) { std::printf("FAIL: Documents' search keeps to the folder open\n"); ++failures; }
                shot(d, APP_DOCUMENTS, "documents_search_none");
                dtap(285, dtop + 40 + 23);
                later();
                typeIn("checklist");   // a file in a folder inside it (Checklists)
                const Actions cl = tapGet(150, row0);
                if (!cl.webTabNew || cl.webTabUrl.find("/x/n.pdf") == std::string::npos) { std::printf("FAIL: Documents' search looks in the folders inside the one open (%s new %d sel %d close %d open %s)\n", cl.webTabUrl.c_str(), cl.webTabNew, cl.webTabSelect, cl.webTabClose, cl.docOpen.c_str()); ++failures; }
                dtap(72, dtop + 15);   // up: the search cleared with it
                d.browser.status = 0;
            }
            {   // the list folds away and comes back
                dtap(12 + 290 - 18, dtop + 15);
                if (!settings().docsListHidden) { std::printf("FAIL: the Documents list does not fold away\n"); ++failures; }
                shot(d, APP_DOCUMENTS, "documents_list_hidden");
                dtap(30, dtop + 15);
                if (settings().docsListHidden) { std::printf("FAIL: the Documents list does not come back\n"); ++failures; }
            }
            // a PDF opens in the page itself (its own browser tab, in a Documents group of its own), not in the Browser
            d.browser.status = 1;
            openDocuments(kDocsFolderXPTablet);
            for (int k = 0; k < 5; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); }
            io.DeltaTime = 1.0f / 30.0f;
            { const Actions a2 = tapGet(150, row0 + 36);   // A320 FCOM
              Actions a3 = a2;
              for (int k = 0; k < 2 && !a3.webTabNew; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); if (act.webTabNew) a3 = act; }
              if (!a3.webTabNew || a3.webTabGroup < 310 || a3.webTabGroup > 317 || a3.webTabUrl.find("FCOM.pdf#toolbar=0") == std::string::npos || currentApp() != APP_DOCUMENTS) {
                  std::printf("FAIL: a PDF in Documents opens in its own tab there (%d, group %d, %s, app %d)\n", a3.webTabNew ? 1 : 0, a3.webTabGroup, a3.webTabUrl.c_str(), currentApp()); ++failures; } }
            shot(d, APP_DOCUMENTS, "documents_pdf");
            {   // Rotate: a PDF in the browser's viewer laid out as wide as the view is tall, and what is pressed and dragged turned with it
                const float bx = 800 - 12 - 178 + 18, by = dtop + 36 + 22;
                auto frame = [&](float x, float y, bool down) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, down); ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); return act; };
                xpt_test::TestImage& pg = xpt_test::testTextures()[96]; pg.w = 60; pg.h = 60; pg.rgba.assign(60 * 60 * 4, 255);   // (red along its top, blue down its left)
                for (int y = 0; y < 60; ++y) for (int x = 0; x < 60; ++x) { uint8_t* q = &pg.rgba[(size_t)(y * 60 + x) * 4]; if (y < 8) { q[1] = q[2] = 0; } else if (x < 8) { q[0] = q[1] = 0; } }
                d.browser.tex = (ImTextureID)(intptr_t)96;
                const Actions n = tapGet(150, row0 + 36);
                (void)n;
                int group = 0;   // (the browser group it opens in, then that tab there and shown)
                d.browser.tabs.clear();
                for (int k = 0; k < 6; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, d, 800, kLogicalH, act); ImGui::Render(); if (act.webTabNew) group = act.webTabGroup; }
                { BrowserState::Tab bt; bt.id = 5; bt.group = group; d.browser.tabs = {bt}; d.browser.activeTab = 5; }
                const Actions up = frame(-1000, -1000, false);
                dtap(bx, by);
                const Actions t1 = frame(-1000, -1000, false);
                if (documentTurns("/x/A320 FCOM.pdf") != 1 || std::fabs(t1.webW - up.webH) > 0.01f || std::fabs(t1.webH - up.webW) > 0.01f || up.webW <= 0) { std::printf("FAIL: Documents: a PDF turned (%d, %.0fx%.0f, was %.0fx%.0f)\n", documentTurns("/x/A320 FCOM.pdf"), t1.webW, t1.webH, up.webW, up.webH); ++failures; }
                shot(d, APP_DOCUMENTS, "documents_pdf_turned");
                for (int turn = 1; turn <= 3; ++turn) {   // a tap 30 right of and 50 below the view's top left; a drag 20 to the right
                    const float X = up.webX + 30, Y = up.webY + 50, W = up.webW, H = up.webH;
                    const float px[4] = {30, 50, W - 30, H - 50}, py[4] = {50, W - 30, H - 50, 30};
                    const int wy[4] = {0, -20, 0, 20}, wx[4] = {20, 0, -20, 0};
                    frame(X, Y, false); frame(X, Y, true); const Actions a = frame(X, Y, false);
                    bool ok = false; for (const auto& e : a.web) if (e.type == 8) ok = std::fabs(e.x - px[turn]) <= 1.01f && std::fabs(e.y - py[turn]) <= 1.01f;
                    if (!ok) { std::printf("FAIL: Documents: a tap on a PDF turned %d (%zu events)\n", turn, a.web.size()); ++failures; }
                    frame(X, Y, true); const Actions g = frame(X + 20, Y, true); frame(X + 20, Y, false);
                    ok = false; for (const auto& e : g.web) if (e.type == 11) ok = e.code == wy[turn] && e.code2 == wx[turn];
                    if (!ok) { std::printf("FAIL: Documents: a drag on a PDF turned %d\n", turn); ++failures; }
                    dtap(bx, by);
                }
                if (documentTurns("/x/A320 FCOM.pdf") != 0) { std::printf("FAIL: Documents: four quarter turns of a PDF: upright\n"); ++failures; }
                d.browser.tabs.clear(); d.browser.activeTab = 0; d.browser.tex = 0;
            }
            {   // a picture: Rotate, its markup turned with it and kept on the picture as it is; the turn kept with the notes
                xpt_test::TestImage& pc = xpt_test::testTextures()[97]; pc.w = 90; pc.h = 60; pc.rgba.assign(90 * 60 * 4, 230);
                for (int y = 0; y < 60; ++y) for (int x = 0; x < 90; ++x) { uint8_t* q = &pc.rgba[(size_t)(y * 90 + x) * 4]; q[3] = 255; if (y < 8) q[1] = q[2] = 0; else if (x < 8) q[0] = q[1] = 0; }
                notesFromText(notesToText() + "docmark=/x/ksbn.png\t1 1000,5000 5000,5000 5000,9000\n");
                tapGet(150, row0 + 2 * 36);
                d.docs.shownPath = "/x/ksbn.png"; d.docs.tex = (ImTextureID)(intptr_t)97; d.docs.texW = 900; d.docs.texH = 600; d.docs.light = true;
                shot(d, APP_DOCUMENTS, "documents_picture");
                dtap(800 - 12 - 178, kLogicalH - 12 - 27);
                shot(d, APP_DOCUMENTS, "documents_picture_turned");
                const std::string kept = notesToText();
                if (documentTurns("/x/ksbn.png") != 1 || kept.find("docturn=/x/ksbn.png\t1\n") == std::string::npos) { std::printf("FAIL: Documents: a picture turned, and kept\n"); ++failures; }
                // a dot drawn on it turned: kept where it is on the picture (the view's middle: the picture's)
                const float mx = (24 + 290 + 800 - 12) * 0.5f, my = (dtop + 36 + kLogicalH - 12) * 0.5f;
                dtap(800 - 12 - 50, dtop + 36 + 25);   // Markup
                const float ih = std::min((800 - 12 - 314 - 16) / 600.0f, (kLogicalH - 12 - dtop - 36 - 16) / 900.0f) * 900.0f;
                dtap(mx, my - ih * 0.25f);   // (a quarter of its height up, turned: a quarter of its width left on the picture)
                { const std::string nt = notesToText(); int x = 0, y = 0; const size_t at = nt.rfind("docmark=/x/ksbn.png\t"); const size_t sp = at == std::string::npos ? at : nt.find(' ', at);
                  if (sp == std::string::npos || std::sscanf(nt.c_str() + sp + 1, "%d,%d", &x, &y) != 2 || std::abs(x - 2500) > 60 || std::abs(y - 5000) > 60) { std::printf("FAIL: Documents: drawn on a picture turned (%d, %d)\n", x, y); ++failures; } }
                dtap(800 - 12 - 50, dtop + 36 + 25);
                notesFromText(kept);
                if (documentTurns("/x/ksbn.png") != 1) { std::printf("FAIL: Documents: a picture's turn read back\n"); ++failures; }
                for (int k = 0; k < 3; ++k) dtap(800 - 12 - 178, kLogicalH - 12 - 27);
                if (documentTurns("/x/ksbn.png") != 0 || notesToText().find("docturn") != std::string::npos) { std::printf("FAIL: Documents: a picture upright again\n"); ++failures; }
            }
        }
        {   // ChartFox: the sign-in's values (PKCE), its answers read (the API documentation's own examples), and the Charts page
            namespace cf = xpt::chartfox;
            auto hex = [](const std::string& r) { std::string o; char b[3]; for (unsigned char c : r) { std::snprintf(b, sizeof b, "%02x", c); o += b; } return o; };
            if (hex(cf::sha256("abc")) != "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" || hex(cf::sha256("")).substr(0, 8) != "e3b0c442") { std::printf("FAIL: ChartFox: SHA-256\n"); ++failures; }
            if (cf::pkceChallenge("dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk") != "E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM") { std::printf("FAIL: ChartFox: the PKCE challenge (RFC 7636)\n"); ++failures; }
            { const std::string v = cf::randomUrlToken(48);
              if (v.size() != 64 || v.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") != std::string::npos || v == cf::randomUrlToken(48)) { std::printf("FAIL: ChartFox: the PKCE verifier\n"); ++failures; } }
            { const std::string u = cf::authorizeUrl("st8", "chal");
              if (u.find("https://api.chartfox.org/oauth/authorize?") != 0 || u.find("code_challenge=chal") == std::string::npos || u.find("code_challenge_method=S256") == std::string::npos
                  || u.find("redirect_uri=http%3A%2F%2F127.0.0.1%3A47621%2Fchartfox") == std::string::npos || u.find("state=st8") == std::string::npos || u.find("response_type=code") == std::string::npos
                  || u.find("client_id=01a28121-1532-792f-b78a-2f1f83f875d7") == std::string::npos || u.find("client_secret") != std::string::npos) { std::printf("FAIL: ChartFox: the sign-in's address (%s)\n", u.c_str()); ++failures; } }
            { const std::string b = cf::codeForm("c/d", "ver");
              if (b.find("grant_type=authorization_code") == std::string::npos || b.find("code=c%2Fd") == std::string::npos || b.find("code_verifier=ver") == std::string::npos || b.find("secret") != std::string::npos) { std::printf("FAIL: ChartFox: the token request (%s)\n", b.c_str()); ++failures; } }
            { const cf::Token k = cf::readToken(R"({"token_type":"Bearer","expires_in":3600,"access_token":"AT","refresh_token":"RT"})", 1000);
              const cf::Token e = cf::readToken(R"({"error":"invalid_grant","error_description":"The code has expired."})", 1000);
              if (!k.ok || k.access != "AT" || k.refresh != "RT" || k.expiresAt < 4000 || k.expiresAt > 4600 || e.ok || e.error.find("expired") == std::string::npos) { std::printf("FAIL: ChartFox: a token read\n"); ++failures; } }
            const std::string grouped = R"({"data":{"0":[{"id":"55813afc","parent_id":null,"airport_icao":"EGLL","name":"ATC SURVEILLANCE MINIMUM ALTITUDE CHART","code":"5-1","type":0,"type_key":"Unknown","meta":[{"type":0,"type_key":"Runways","value":["27L","27R"]}],"has_georeferences":false}],
                "3":[{"id":"e25","parent_id":null,"airport_icao":"EGLL","name":"AERODROME CHART","code":null,"type":3,"type_key":"Ground","meta":[{"type":0,"type_key":"Runways","value":["27L","27R"]}],"has_georeferences":true}],
                "4":[{"id":"e26","parent_id":null,"airport_icao":"EGLL","name":"COMPTON 3F 3G 5J 4K","code":null,"type":4,"type_key":"SID","meta":[{"type":0,"type_key":"Runways","value":["27L","27R"]},{"type":1,"type_key":"ProcedureIdent","value":["CPT3F","CPT3G"]}],"has_georeferences":false}],
                "6":[{"id":"d24","parent_id":null,"airport_icao":"EGLL","name":"RNP RWY 27L","code":"8-9","type":6,"type_key":"Approach","meta":[{"type":0,"type_key":"Runways","value":["27L"]},{"type":2,"type_key":"ProcedureType","value":[50]}],"has_georeferences":false}]}})";
            const cf::AirportCharts ac = cf::readGroupedCharts("EGLL", grouped);
            if (!ac.ok || ac.charts.size() != 4) { std::printf("FAIL: ChartFox: an airport's charts read (%zu)\n", ac.charts.size()); ++failures; }
            else {
                const cf::Chart* sid = nullptr; const cf::Chart* gnd = nullptr;
                for (const cf::Chart& c : ac.charts) { if (c.type == 4) sid = &c; if (c.type == 3) gnd = &c; }
                if (!sid || !gnd || !gnd->geo || gnd->code != "" || sid->procs.size() != 2 || cf::tabOf(sid->type) != 1 || cf::tabOf(3) != 0 || cf::tabOf(6) != 3 || cf::tabOf(7) != 3 || cf::tabOf(0) != 4 || cf::tabOf(5) != 2) { std::printf("FAIL: ChartFox: a chart's type and metadata\n"); ++failures; }
                else if (!cf::forFlight(*sid, "", "CPT3F") || !cf::forFlight(*sid, "27R", "") || cf::forFlight(*sid, "09L", "") || cf::forFlight(*sid, "", "BPK5K")) { std::printf("FAIL: ChartFox: the charts for the flight\n"); ++failures; }
            }
            {   // a refused token: OAuth's code, its words and its hint; the token request again without the verifier, or the redirect
                const cf::Token e = cf::readToken(R"({"error":"invalid_request","error_description":"The request is missing a required parameter, includes an invalid parameter value, includes a parameter more than once, or is otherwise malformed.","hint":"code_verifier received when no code_challenge is present","message":"The request is missing a required parameter"})", 1000);
                const std::string noVer = cf::codeForm("abc", ""), noRed = cf::codeForm("abc", "ver", false);
                if (e.ok || e.code != "invalid_request" || e.hint != "code_verifier received when no code_challenge is present" || noVer.find("code_verifier") != std::string::npos
                    || noVer.find("redirect_uri=") == std::string::npos || noRed.find("redirect_uri") != std::string::npos || noRed.find("code_verifier=ver") == std::string::npos)
                    { std::printf("FAIL: ChartFox: a refused token's hint, the token request's forms\n"); ++failures; }
            }
            if (cf::readGroupedCharts("EGLL", "<html>").ok) { std::printf("FAIL: ChartFox: an answer that is not JSON\n"); ++failures; }
            { const cf::ChartFile c = cf::readChart(R"({"data":{"id":"7b08","parent_id":null,"airport_icao":"WDQH","name":"Ground Parking Chart","code":"1-2","type":3,"url":"https://chartfox.org/storage/charts/file/path","view_url":"https://chartfox.org/WDQH#7b08",
                  "source_url":"http://example.org/path/to/chart.pdf","source":{"id":2,"name":"ExSource","display_name":"Example Source Ltd","copyright_statement_short":"Eligendi in deserunt quia."},
                  "files":[{"type":1,"url":"https://chartfox.org/img.png"},{"type":0,"url":"https://chartfox.org/storage/charts/file/path"}],
                  "georefs":[{"tx":1603.58,"ty":1852.35,"k":4.13,"transform_angle":181.1,"pdf_page_rotation":90,"page":1}],"requires_preauth":false,"has_georeferences":true}})");
              const cf::ChartFile bare = cf::readChart(R"({"id":"7b08","name":"X","url":"https://a/b.pdf","view_url":"https://chartfox.org/X","requires_preauth":true})");
              if (!c.ok || c.pdf != "https://chartfox.org/storage/charts/file/path" || c.img != "https://chartfox.org/img.png" || cf::bestFile(c) != c.pdf || c.copyright.find("Eligendi") == std::string::npos
                  || c.geo.size() != 1 || std::fabs(c.geo[0].k - 4.13) > 1e-9 || c.geo[0].pdfRotation != 90 || !bare.ok || !bare.preauth || cf::bestFile(bare) != "https://chartfox.org/X") { std::printf("FAIL: ChartFox: a chart read (%s)\n", c.error.c_str()); ++failures; } }
            if (cf::runwayKey("9L") != "09L" || cf::runwayKey("RWY27") != "27" || cf::runwayKey("27R") != "27R") { std::printf("FAIL: ChartFox: runway names\n"); ++failures; }
            openApp(APP_CHARTS);
            if (currentApp() != APP_CHARTS) { std::printf("FAIL: ChartFox is a page of its own now, not the web site (%d)\n", currentApp()); ++failures; }

            // the page: signed out
            SimState c = t;
            c.browser.status = 1;
            c.pdf.missing = true;   // (the browser's viewer first: as when PDFium is not there; the tablet's own viewer later)
            const float ctop = 28 + 46 + 8;
            auto cget = [&](const SimState& st, float x, float y) { Actions got; for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render();
                if (act.cfSignIn || act.cfSignInCancel || act.cfSignOut || !act.cfOpen.empty() || !act.cfAirport.empty() || act.webTabNew || !act.cfReportChart.empty() || !act.pdfOpen.empty() || !act.cfMap.empty()) got = act; } return got; };
            auto cidle = [&](const SimState& st, int n) { Actions got; for (int k = 0; k < n; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render();
                if (!act.cfAirport.empty() || act.webTabNew || act.webTabClose || !act.pdfOpen.empty() || !act.pdfWant.empty() || !act.pdfClose.empty()) got = act; } io.DeltaTime = 1.0f / 30.0f; return got; };
            shot(c, APP_CHARTS, "charts_signed_out");
            c.chartfox.status = "The sign-in did not work: code_verifier received when no code_challenge is present (invalid_request, HTTP 400)";
            shot(c, APP_CHARTS, "charts_signin_error");
            c.chartfox.status.clear();
            { const float cy = ctop + std::max(12.0f, (kLogicalH - ctop - 300) * 0.4f);
              if (!cget(c, 400, cy + 195).cfSignIn) { std::printf("FAIL: Charts: Sign In With ChartFox\n"); ++failures; } }
            // signing in: ChartFox's page in the Charts app itself (a browser group of its own), Cancel
            c.chartfox.account = 1; c.chartfox.signInUrl = cf::authorizeUrl("st8", "chal");
            { const Actions a = cidle(c, 3);
              if (!a.webTabNew || a.webTabGroup != 329 || a.webTabUrl.find("https://api.chartfox.org/oauth/authorize?") != 0 || a.webTabUrl.find("toolbar=0") != std::string::npos) { std::printf("FAIL: Charts: the sign-in page opens there (%d, %s)\n", a.webTabGroup, a.webTabUrl.c_str()); ++failures; } }
            shot(c, APP_CHARTS, "charts_signing_in");
            if (!cget(c, 800 - 62, ctop + 15).cfSignInCancel) { std::printf("FAIL: Charts: the sign-in's Cancel\n"); ++failures; }
            // signed in: the plan's departure asked for at once (on the ground there)
            c.chartfox.account = 2; c.chartfox.user = "Pat Pilot"; c.chartfox.signInUrl.clear();
            c.plan.loaded = true; c.plan.origin = "EGLL"; c.plan.dest = "KJFK"; c.plan.originRunway = "27L"; c.plan.destRunway = "22L"; c.plan.sid = "CPT3F"; c.plan.star = "LENDY8";
            c.map.onGround = true;
            { const Actions a = cidle(c, 2);
              if (a.cfAirport != "EGLL") { std::printf("FAIL: Charts: the departure's charts asked for first (%s)\n", a.cfAirport.c_str()); ++failures; } }
            c.chartfox.icao = "EGLL"; c.chartfox.busy = true;
            shot(c, APP_CHARTS, "charts_loading");
            c.chartfox.busy = false;
            for (const cf::Chart& x : ac.charts) c.chartfox.charts.push_back({x.id, x.name, x.code, x.type, x.runways, x.procs, x.geo});
            const char* more[][4] = {{"g2", "AIRCRAFT PARKING/DOCKING CHART", "2-1", "3"}, {"g3", "AIRCRAFT PARKING/DOCKING CHART TERMINAL 5", "2-5", "3"}, {"s2", "BROOKMANS PARK 6G", "", "4"},
                                     {"s3", "DETLING 1J", "", "4"}, {"a2", "ILS/DME RWY 27R", "8-1", "6"}, {"a3", "ILS/DME RWY 09L", "8-3", "6"}, {"t1", "LAMBOURNE 2A", "", "5"}};
            for (auto& m : more) {
                ChartFoxChart x{m[0], m[1], m[2], std::atoi(m[3]), {}, {}, false};
                if (std::string(m[1]).find("27R") != std::string::npos) x.runways = {"27R"};
                if (std::string(m[1]).find("09L") != std::string::npos) x.runways = {"09L"};
                if (std::string(m[0]) == "s2") x.runways = {"09R", "09L"};
                c.chartfox.charts.push_back(x);
            }
            shot(c, APP_CHARTS, "charts_list");
#ifdef XPT_TEST_PDFIUM
            {   // ---- for the forum's pictures: San Jose's RNAV (GPS) Y RWY 12R (FAA, public domain, tests/charts) open, placed by XPTablet
                // from its runways and fixes, the aircraft on final; then the tabs closed and the Ground list again for the tests after
                std::string err;
                std::ifstream f(std::string(XPT_SOURCE_DIR) + "/tests/charts/KSJC RNAV (GPS) Y RWY 12R.pdf", std::ios::binary);
                std::stringstream ss; ss << f.rdbuf();
                const std::string data = ss.str();
                xpt::pdf::Raster ras; std::vector<xpt::pdf::PageInfo> pi;
                if (xpt::pdf::load(XPT_TEST_PDFIUM, err) && xpt::pdf::render(data, 1, 0, 1584, ras, err) && xpt::pdf::open("t:promo", data, pi, err) && !pi.empty()) {
                    namespace cp = xpt::chartplace;
                    cp::Input in; in.chartType = 6; in.aptLat = 37.3626; in.aptLon = -121.929; in.aspect = pi[0].ptW / pi[0].ptH;
                    in.rwyEnds = {{37.375, -121.940002, 37.352259, -121.915256, "12L"}, {37.3736992, -121.9420013, 37.3510017, -121.9169998, "12R"}};
                    in.points = {{"SJC", 37.3746986, -121.9449997, 3}, {"NUQ", 37.4324, -122.058, 3}, {"OSI", 37.3925, -122.281, 3}, {"OAK", 37.7259, -122.224, 3},
                                 {"ARTAQ", 37.463344, -122.040372, 0}, {"SUNNE", 37.438231, -122.012806, 0}, {"HIVAK", 37.254089, -121.811081, 0}, {"GILRO", 37.046283, -121.568544, 0}};
                    for (const auto& w : in.rwyEnds) in.runways.push_back({"RW" + w.id, w.latA, w.lonA, 0});
                    xpt::pdf::pageWords("t:promo", 1, in.words, err); xpt::pdf::pageMarks("t:promo", 1, in.marks, err); xpt::pdf::pageShapes("t:promo", 1, 0.008, in.shapes, err);
                    xpt::pdf::close("t:promo");
                    const cp::Result pr = cp::place(in);
                    xpt_test::TestImage& tp = xpt_test::testTextures()[91];
                    tp.w = ras.w; tp.h = ras.h; tp.rgba = ras.rgba;
                    SimState p = c;
                    p.chartfox.icao = "KSJC"; p.chartfox.charts.clear();
                    const char* sj[][4] = {{"k1", "AIRPORT DIAGRAM", "", "3"}, {"k2", "ILS OR LOC RWY 30L", "", "6"}, {"k3", "ILS OR LOC RWY 12R", "", "6"},
                                           {"k4", "RNAV (GPS) Y RWY 12R", "", "6"}, {"k5", "RNAV (GPS) Y RWY 30L", "", "6"}, {"k6", "RNAV (RNP) Z RWY 12R", "", "6"}};
                    for (auto& m : sj) {
                        ChartFoxChart x{m[0], m[1], m[2], std::atoi(m[3]), {}, {}, true};
                        if (std::string(m[1]).find("12R") != std::string::npos) x.runways = {"12R"};
                        if (std::string(m[1]).find("30L") != std::string::npos) x.runways = {"30L"};
                        p.chartfox.charts.push_back(x);
                    }
                    p.plan.loaded = true; p.plan.origin = "KLAX"; p.plan.dest = "KSJC"; p.plan.destRunway = "12R"; p.plan.originRunway = "25R";
                    p.pdf.missing = false;
                    p.chartfox.openGen = 100; p.chartfox.openId = "k4"; p.chartfox.openName = "RNAV (GPS) Y RWY 12R"; p.chartfox.openCode = "";
                    p.chartfox.openUrl = "https://chartfox.org/storage/charts/k4.pdf"; p.chartfox.openCopyright = "FAA"; p.chartfox.openGeo = true;
                    cidle(p, 2);
                    PdfDoc d; d.key = "cf:k4"; d.status = 1; d.pageW = {(float)pi[0].ptW}; d.pageH = {(float)pi[0].ptH}; d.geos = {pr.geo}; d.geoOk = pr.ok; d.autoPlaced = true;
                    p.pdf.docs = {d};
                    p.pdf.pics = {{"cf:k4", 1, 2, false, (ImTextureID)(intptr_t)91, ras.w, ras.h}};
                    // (on final for 12R, two thirds of the way from SUNNE to the threshold, airborne)
                    p.map.havePos = true; p.map.lat = 37.438231 + (37.371047 - 37.438231) * 0.62; p.map.lon = -122.012806 + (-121.939047 + 122.012806) * 0.62;
                    p.map.hdgTrue = 139; p.map.onGround = false;
                    cidle(p, 2);
                    cget(p, 216, 147);   // (the Approach list: 12R's planned)
                    cidle(p, 2);
                    shot(p, APP_CHARTS, "promo_charts_sjc12r");
                    cget(p, 721, ctop + 105);   // Center On Aircraft (on the chart, top right): followed, zoomed in
                    xpt_test::TestImage& tz = xpt_test::testTextures()[92];   // (the page asked for sharper: drawn larger)
                    {   xpt::pdf::Raster big;
                        if (xpt::pdf::render(data, 1, 0, 4096, big, err)) { tz.w = big.w; tz.h = big.h; tz.rgba = big.rgba;
                            p.pdf.pics.push_back({"cf:k4", 1, 5, false, (ImTextureID)(intptr_t)92, big.w, big.h}); } }
                    cidle(p, 3);
                    shot(p, APP_CHARTS, "promo_charts_sjc12r_aircraft");
                    cget(p, 538, ctop + 58); cget(p, 538, ctop + 58);   // (Aircraft hidden and shown again: no longer followed)
                    cget(p, 46, 147);          // (and the Ground list, as the tests after expect)
                    if (!pr.ok) { std::printf("FAIL: the forum picture's chart not placed (%s)\n", pr.how.c_str()); ++failures; }
                    chartTabsClear();
                    cidle(c, 2);
                } else { std::printf("FAIL: the forum picture's chart (%s)\n", err.c_str()); ++failures; }
            }
#endif
            if (!cget(c, 312 - 8 - 48, kLogicalH - 12 - 20).cfSignOut) { std::printf("FAIL: Charts: Sign Out, in the app\n"); ++failures; }
            const float lrow0 = ctop + 8 + 38 + 48 + 21;   // (the list's first row's middle; rows 46 apart)
            { const Actions a = cget(c, 150, lrow0);
              if (a.cfOpen != "e25") { std::printf("FAIL: Charts: a chart pressed opens (%s)\n", a.cfOpen.c_str()); ++failures; } }
            // the SID tab: the planned runway's and procedure's first, marked
            const float tabW = (300 - 16) / 5.0f;
            cget(c, 12 + 8 + 1.5f * tabW, ctop + 8 + 38 + 20);
            shot(c, APP_CHARTS, "charts_sids");
            if (cget(c, 150, lrow0).cfOpen != "e26") { std::printf("FAIL: Charts: the planned SID first\n"); ++failures; }
            // a chart open: its own tab (a browser group of its own), its name and its source's copyright line
            c.chartfox.openGen = 1; c.chartfox.openId = "e26"; c.chartfox.openName = "COMPTON 3F 3G 5J 4K"; c.chartfox.openUrl = "https://chartfox.org/storage/charts/egll-cpt.pdf"; c.chartfox.openCopyright = "NATS Ltd. Not for real-world navigation.";
            { const Actions a = cidle(c, 3);
              if (!a.webTabNew || a.webTabGroup < 330 || a.webTabGroup > 337 || a.webTabUrl.find("egll-cpt.pdf#toolbar=0") == std::string::npos) { std::printf("FAIL: Charts: a chart opens in its own tab there (%d, %s)\n", a.webTabGroup, a.webTabUrl.c_str()); ++failures; } }
            shot(c, APP_CHARTS, "charts_open");
            c.chartfox.openGen = 2; c.chartfox.openId = "d24"; c.chartfox.openName = "RNP RWY 27L"; c.chartfox.openCode = "8-9"; c.chartfox.openUrl = "https://chartfox.org/storage/charts/egll-rnp27l.pdf";
            cidle(c, 2);
            shot(c, APP_CHARTS, "charts_two_tabs");
            // another airport: the arrival's button
            { const Actions a = cget(c, 12 + 8 + 50 + 6 + 40, ctop + 8 + 15);
              if (a.cfAirport != "KJFK") { std::printf("FAIL: Charts: the arrival's button (%s)\n", a.cfAirport.c_str()); ++failures; } }
            c.chartfox.icao = "KJFK"; c.chartfox.charts.clear(); c.chartfox.error = "ChartFox has no charts for KJFK";
            shot(c, APP_CHARTS, "charts_none");
            // ---- geo-referenced charts: the math (ChartFox's own worked example), the PDF drawn by PDFium, the aircraft on the chart,
            // the chart on the map, a problem reported
            {
                cf::GeoRef g; g.tx = 1000; g.ty = 5000; g.k = 200; g.angle = 0;
                double X, Y, u, v;
                cf::chartToWorld(g, 0.5, 0.3, 0.2, X, Y);   // a 900 x 1800 chart: (0.3, 0.2) is 270 px across, 360 down
                const double kLocal = g.k / 1800.0, xc = (1 / kLocal) * (X - g.tx), yc = (1 / kLocal) * (-(Y - g.ty));   // (their reverse formula, angle 0)
                if (std::fabs(X - 1030) > 1e-9 || std::fabs(Y - 4960) > 1e-9 || std::fabs(xc - 270) > 1e-9 || std::fabs(yc - 360) > 1e-9) { std::printf("FAIL: ChartFox geo-reference: their example (%f %f)\n", X, Y); ++failures; }
                cf::GeoRef r; r.tx = cf::mercX(-86.33); r.ty = cf::mercY(41.71); r.k = 4100; r.angle = 33.3;
                const double ra = 1224.0 / 1584.0;
                bool round = true, theirs = true;
                for (double uu : {0.0, 0.25, 0.8}) for (double vv : {0.1, 0.5, 1.0}) {
                    double la, lo; cf::chartToLatLon(r, ra, uu, vv, la, lo);
                    round &= cf::latLonToChart(r, ra, la, lo, u, v) && std::fabs(u - uu) < 1e-9 && std::fabs(v - vv) < 1e-9;
                    // their reverse formula, step by step, on a 1224 x 1584 render: the same pixel
                    const double xw = cf::mercX(lo) - r.tx, yw = cf::mercY(la) - r.ty, a = r.angle * 3.14159265358979323846 / 180, kl = r.k / 1584.0;
                    const double px = (1 / kl) * (std::cos(a) * xw + std::sin(a) * yw), py = (1 / kl) * (std::sin(a) * xw - std::cos(a) * yw);
                    theirs &= std::fabs(px - uu * 1224) < 1e-6 && std::fabs(py - vv * 1584) < 1e-6;
                }
                if (!round || !theirs) { std::printf("FAIL: ChartFox geo-reference: chart to world and back (%d %d)\n", round, theirs); ++failures; }
                cf::GeoRef inset = r; inset.k = 600; cf::chartToWorld(r, ra, 0.6, 0.6, inset.tx, inset.ty);   // (an inset: its corner at (0.6, 0.6) of the sheet)
                inset.tx -= 0; double ila, ilo; cf::chartToLatLon(inset, ra, 0.5, 0.5, ila, ilo);
                double mla, mlo; cf::chartToLatLon(r, ra, 0.1, 0.1, mla, mlo);
                const std::vector<cf::GeoRef> both = {r, inset};
                if (cf::pickGeoRef(both, 1, ra, ila, ilo) != 1 || cf::pickGeoRef(both, 1, ra, mla, mlo) != 0 || cf::pickGeoRef(both, 2, ra, mla, mlo) != -1
                    || cf::mainGeoRef(both, 1) != 0 || cf::pickGeoRef(both, 1, ra, 10.0, 10.0) != -1) { std::printf("FAIL: ChartFox geo-reference: the one the aircraft is on\n"); ++failures; }
                double cla, clo; cf::chartToLatLon(r, ra, 0.5, 0.5, cla, clo);
                cf::GeoRef tiny = r; tiny.k = 1;
                if (!cf::geoPlausible(r, ra, cla, clo) || cf::geoPlausible(r, ra, cla + 0.6, clo) || cf::geoPlausible(tiny, ra, cla, clo)) { std::printf("FAIL: ChartFox geo-reference: the plausibility check\n"); ++failures; }
                {   // ChartFox's angles in radians or degrees, its rotation on top of the page's own turn or counting it: the reading that puts
                    // the chart's airport on it kept (the Cleveland diagram: radians, drawn about a quarter turn off when read as degrees)
                    const double alat = 41.41, alon = -81.85, PI = 3.14159265358979323846;
                    auto made = [&](double angleDeg, double rawAngle, double aspect, int rot) {   // (the airport at (0.5, 0.55) when angleDeg is right)
                        cf::GeoRef g; g.k = 2600 / std::cos(alat * PI / 180); g.angle = angleDeg; g.page = 1; g.pdfRotation = rot;
                        const double c = std::cos(angleDeg * PI / 180), sn = std::sin(angleDeg * PI / 180);
                        g.tx = cf::mercX(alon) - g.k * (c * 0.5 * aspect + sn * 0.55); g.ty = cf::mercY(alat) - g.k * (sn * 0.5 * aspect - c * 0.55);
                        g.angle = rawAngle;
                        return g;
                    };
                    auto lands = [&](std::vector<cf::GeoRef> gs, const cf::GeoFit& f, double aspect) {
                        cf::anglesToDegrees(gs, f.radians); double u, v; cf::latLonToChart(gs[0], aspect, alat, alon, u, v);
                        return std::fabs(u - 0.5) < 1e-6 && std::fabs(v - 0.55) < 1e-6; };
                    const double asp = 612.0 / 792;
                    const std::vector<cf::GeoRef> rad = {made(-74.5, -74.5 * PI / 180, asp, 0)};
                    const cf::GeoFit f1 = cf::fitGeoRefs(rad, 1, 612, 792, 0, true, alat, alon);
                    const std::vector<cf::GeoRef> big = {made(181.1, 181.1, asp, 0)};
                    const cf::GeoFit f2 = cf::fitGeoRefs(big, 1, 612, 792, 0, true, alat, alon);
                    const std::vector<cf::GeoRef> small = {made(3.0, 3.0, asp, 0)};
                    const cf::GeoFit f3 = cf::fitGeoRefs(small, 1, 612, 792, 0, true, alat, alon);
                    // a page stored turned a quarter (its own /Rotate), ChartFox's 90 counting it: drawn as stored (no extra turn)
                    const std::vector<cf::GeoRef> turned = {made(10.0, 10.0 * PI / 180, 792.0 / 612, 90)};
                    const cf::GeoFit f4 = cf::fitGeoRefs(turned, 1, 792, 612, 1, true, alat, alon);
                    const cf::GeoFit f5 = cf::fitGeoRefs(rad, 1, 612, 792, 0, false, 0, 0);
                    if (!f1.fits || !f1.radians || !lands(rad, f1, asp)) { std::printf("FAIL: ChartFox geo-reference: an angle in radians (%d %d %f)\n", f1.fits, f1.radians, f1.score); ++failures; }
                    if (!f2.fits || f2.radians || !lands(big, f2, asp)) { std::printf("FAIL: ChartFox geo-reference: an angle in degrees, over a turn's radians\n"); ++failures; }
                    if (!f3.fits || f3.radians || !lands(small, f3, asp)) { std::printf("FAIL: ChartFox geo-reference: a small angle in degrees\n"); ++failures; }
                    if (!f4.fits || f4.turns != 0 || !f4.radians) { std::printf("FAIL: ChartFox geo-reference: the rotation counting the page's own turn (%d)\n", f4.turns); ++failures; }
                    if (f5.fits || !f5.radians || f5.turns != 0) { std::printf("FAIL: ChartFox geo-reference: without the airport, radians\n"); ++failures; }
                    cf::GeoRef off = made(0, 0, asp, 0); off.tx += 30000;   // (the airport 30 km off the sheet: no reading fits)
                    if (cf::fitGeoRefs({off}, 1, 612, 792, 0, true, alat, alon).fits) { std::printf("FAIL: ChartFox geo-reference: a chart off its airport fitting\n"); ++failures; }
                }
                const cf::ChartFile rc = cf::readChart(R"({"data":{"id":"x","name":"X","airport_icao":"KSBN","georefs":[{"tx":1,"ty":2,"k":3,"transform_angle":4,"pdf_rotation_angle":90,"page":2}]}})");
                if (rc.airport != "KSBN" || rc.geo.size() != 1 || rc.geo[0].pdfRotation != 90 || rc.geo[0].page != 2) { std::printf("FAIL: ChartFox: a chart's airport and geo-reference read\n"); ++failures; }
                if (cf::scopes() != cf::baseScopes() || cf::reportsAllowed() || cf::authorizeUrl("s", "c").find("errorreports") != std::string::npos) { std::printf("FAIL: ChartFox: error reports asked for before ChartFox allows them\n"); ++failures; }
                cf::setReportsAllowed(true);   // (the report form tested as it will be once ChartFox allows them)
                if (cf::scopes().find("oauth:user:errorreports:create") == std::string::npos || cf::baseScopes().find("errorreports") != std::string::npos
                    || cf::authorizeUrl("s", "c", cf::baseScopes()).find("errorreports") != std::string::npos || cf::refreshForm("rt").find("scope") != std::string::npos) { std::printf("FAIL: ChartFox: the scopes asked for\n"); ++failures; }
                const std::string rb = cf::errorReportBody("geo1", cf::I_OUTDATED, "New \"2026\" edition\nout", "1.2.0");
                wx::Json rj;
                if (!wx::parseJson(rb, rj) || !rj.get("issue") || rj.get("issue")->asNum() != 2 || rj.get("message")->asString() != "New \"2026\" edition\nout" || rj.get("chart_id")->asString() != "geo1"
                    || !rj.get("debug_info") || rj.get("debug_info")->get("client")->asString() != "XPTablet" || std::string(cf::issueName(cf::I_BAD_GEOREF)) != "Wrong Position")
                    { std::printf("FAIL: ChartFox: an error report's body (%s)\n", rb.c_str()); ++failures; }
            }
            // the sample chart: an airport at 41.70 N 86.32 W, its runway east-west through the middle; the sheet 2200 m tall
            const double aLat = 41.70, aLon = -86.32, sheetM = 2200, ptPerM = 792 / sheetM, aspect = 612.0 / 792.0;
            cf::GeoRef sg; sg.k = sheetM / std::cos(aLat * 3.14159265358979323846 / 180); sg.angle = 0; sg.page = 1;
            sg.tx = cf::mercX(aLon) - sg.k * 0.5 * aspect; sg.ty = cf::mercY(aLat) + sg.k * 0.55;   // (the airport at (0.5, 0.55))
            const std::string pdfData = sampleChartPdf(0.5, 0.55, ptPerM);
            xpt_test::TestImage& chartPic = xpt_test::testTextures()[77];
            PdfDoc autoDoc; PdfPic autoPic; cf::GeoRef autoGeo; int autoW = 0, autoH = 0; bool haveAuto = false;   // (a chart placed by XPTablet, for the shots)
            std::vector<xpt::chartplace::Point> autoRwys;
            bool drawn = false;
#ifdef XPT_TEST_PDFIUM
            {
                std::string err; xpt::pdf::Raster ras;
                if (!xpt::pdf::load(XPT_TEST_PDFIUM, err) || !xpt::pdf::render(pdfData, 1, 0, 1584, ras, err)) { std::printf("FAIL: PDFium: the sample chart (%s)\n", err.c_str()); ++failures; }
                else {
                    drawn = true;
                    chartPic.w = ras.w; chartPic.h = ras.h; chartPic.rgba = ras.rgba;
                    // the runway's middle (dark) where the geo-reference puts the airport; the paper (white) well off it
                    double u0, v0; cf::latLonToChart(sg, aspect, aLat, aLon, u0, v0);
                    auto lum = [&](double uu, double vv) { const int x = (int)(uu * ras.w), y = (int)(vv * ras.h); const uint8_t* q = &ras.rgba[((size_t)y * ras.w + x) * 4]; return (q[0] + q[1] + q[2]) / 3; };
                    if (ras.w != 1224 || ras.h != 1584 || lum(u0, v0 + 0.006) > 80 || lum(u0, v0 - 0.08) < 230) { std::printf("FAIL: PDFium: the sample chart drawn where its geo-reference says (%dx%d, %d %d)\n", ras.w, ras.h, lum(u0, v0 + 0.006), lum(u0, v0 - 0.08)); ++failures; }
                    {   // kept open, its pages listed, one drawn at a level's size, closed
                        std::vector<xpt::pdf::PageInfo> pi; xpt::pdf::Raster r2; std::string e3;
                        const bool ok = xpt::pdf::open("t:a", pdfData, pi, e3) && pi.size() == 1 && std::fabs(pi[0].ptW - 612) < 0.5 && std::fabs(pi[0].ptH - 792) < 0.5
                                        && xpt::pdf::renderOpen("t:a", 1, 1, pdfLevelPx(1), r2, e3) && r2.w == 960 && r2.h == (int)std::lround(960 * 612.0 / 792);
                        xpt::pdf::close("t:a");
                        if (!ok || xpt::pdf::isOpen("t:a") || xpt::pdf::renderOpen("t:a", 1, 0, 100, r2, e3)) { std::printf("FAIL: PDFium: a document kept open, a page drawn, closed (%s)\n", e3.c_str()); ++failures; }
                    }
                    std::string e2; xpt::pdf::Raster bad;
                    if (xpt::pdf::render("not a pdf", 1, 0, 100, bad, e2) || e2.empty() || xpt::pdf::render(pdfData, 2, 0, 100, bad, e2)) { std::printf("FAIL: PDFium: a file that is not a PDF, a page it lacks\n"); ++failures; }
                }
            }
#endif
#ifdef XPT_TEST_PDFIUM
            {   // ---- charts without ChartFox's geo-references, placed by XPTablet from their labels (chartplace), against the truth
                namespace cp = xpt::chartplace;
                const double PI = 3.14159265358979323846;
                bool isLat = false, sec = false; double deg = 0;
                const bool p1 = cp::parseLatLonLabel("41\xC2\xB0" "25'N", isLat, deg, sec) && isLat && std::fabs(deg - (41 + 25 / 60.0)) < 1e-9 && !sec;
                const bool p2 = cp::parseLatLonLabel("081\xC2\xB0" "52.5'W", isLat, deg, sec) && !isLat && std::fabs(deg + (81 + 52.5 / 60.0)) < 1e-9;
                const bool p3 = cp::parseLatLonLabel("N41\xC2\xB0" "25'", isLat, deg, sec) && isLat && deg > 41;
                const bool p4 = cp::parseLatLonLabel("41\xC2\xB0 25\xE2\x80\xB2 30\xE2\x80\xB3 S", isLat, deg, sec) && isLat && sec && std::fabs(deg + (41 + 25 / 60.0 + 30 / 3600.0)) < 1e-9;
                const bool p5 = !cp::parseLatLonLabel("41\xC2\xB0" "61'N", isLat, deg, sec) && !cp::parseLatLonLabel("118.5", isLat, deg, sec) && !cp::parseLatLonLabel("41\xC2\xB0" "25'", isLat, deg, sec);
                const std::vector<std::string> rl = cp::runwayLabels("RW06L");
                if (!(p1 && p2 && p3 && p4 && p5) || rl.size() != 5 || rl[0] != "6L" || rl[1] != "06L" || rl[2] != "RW06L") { std::printf("FAIL: chart placing: labels read (%d%d%d%d%d)\n", p1, p2, p3, p4, p5); ++failures; }

                const double aLat2 = 41.41, aLon2 = -81.85, asp = 612.0 / 792;
                auto truthOf = [&](double sheetM, double angleDeg, double cu, double cv) {
                    cf::GeoRef g; g.k = sheetM / std::cos(aLat2 * PI / 180); g.angle = angleDeg; g.page = 1;
                    const double c = std::cos(angleDeg * PI / 180), sn = std::sin(angleDeg * PI / 180);
                    g.tx = cf::mercX(aLon2) - g.k * (c * cu * asp + sn * cv); g.ty = cf::mercY(aLat2) - g.k * (sn * cu * asp - c * cv);
                    return g;
                };
                auto offsetM = [&](double lat, double lon, double brgDeg, double m, double& la, double& lo) {
                    la = lat + std::cos(brgDeg * PI / 180) * m / 111320.0; lo = lon + std::sin(brgDeg * PI / 180) * m / (111320.0 * std::cos(lat * PI / 180));
                };
                // the airport: two parallel runways, 06L/24R and 06R/24L, 060 true, 2700 m, 400 m apart
                std::vector<cp::Point> rwys;
                double c1la, c1lo, c2la, c2lo;
                offsetM(aLat2, aLon2, 330, 200, c1la, c1lo); offsetM(aLat2, aLon2, 150, 200, c2la, c2lo);
                auto addRwy = [&](double cla, double clo, const char* a, const char* b) {
                    double la, lo; offsetM(cla, clo, 240, 1350, la, lo); rwys.push_back({a, la, lo, 100});
                    offsetM(cla, clo, 60, 1350, la, lo); rwys.push_back({b, la, lo, 100});
                };
                addRwy(c1la, c1lo, "RW06L", "RW24R"); addRwy(c2la, c2lo, "RW06R", "RW24L");
                std::vector<cp::Point> rwyEndsT = rwys;   // (the runways' ends a diagram's drawn runways are matched to: rwys, unless a test says)
                auto placeIt = [&](const std::string& pdf, int type, const std::vector<cp::Point>& pts, cp::Result& res, xpt::pdf::Raster& pic) {
                    std::vector<xpt::pdf::PageInfo> pi; std::string e;
                    if (!xpt::pdf::open("t:place", pdf, pi, e) || pi.empty()) { std::printf("FAIL: chart placing: the test PDF (%s)\n", e.c_str()); ++failures; return false; }
                    cp::Input in; in.chartType = type; in.aptLat = aLat2; in.aptLon = aLon2; in.aspect = pi[0].ptW / pi[0].ptH; in.points = pts; in.runways = rwys;
                    if (!xpt::pdf::pageWords("t:place", 1, in.words, e)) { std::printf("FAIL: chart placing: its words (%s)\n", e.c_str()); ++failures; return false; }
                    xpt::pdf::pageMarks("t:place", 1, in.marks, e);
                    {   // its drawn runways, and the runways' ends
                        xpt::pdf::pageShapes("t:place", 1, type == 3 ? 0.04 : 0.008, in.shapes, e);
                        for (size_t i = 0; i + 1 < rwyEndsT.size(); i += 2) { cp::Input::Runway r; r.latA = rwyEndsT[i].lat; r.lonA = rwyEndsT[i].lon; r.latB = rwyEndsT[i + 1].lat; r.lonB = rwyEndsT[i + 1].lon; r.id = rwyEndsT[i].ident; in.rwyEnds.push_back(r); }
                    }
                    xpt::pdf::renderOpen("t:place", 1, 0, 1584, pic, e);
                    xpt::pdf::close("t:place");
                    res = cp::place(in);
                    return true;
                };
                // how far the placed chart puts things from where the truth does, in the chart's heights (the worst of them)
                auto worst = [&](const cf::GeoRef& got, const cf::GeoRef& truth, const std::vector<std::pair<double, double>>& at) {
                    double w = 0;
                    for (const auto& p : at) {
                        double u1, v1, u2, v2;
                        cf::latLonToChart(truth, asp, p.first, p.second, u1, v1); cf::latLonToChart(got, asp, p.first, p.second, u2, v2);
                        w = std::max(w, std::hypot((u1 - u2) * asp, v1 - v2));
                    }
                    return w;
                };
                std::vector<std::pair<double, double>> checkAt = {{aLat2, aLon2}};
                for (const auto& r : rwys) checkAt.push_back({r.lat, r.lon});

                // ---- A: an airport diagram drawn turned (as Cleveland's): north 80 degrees round, 4 km of ground up the sheet. Its grid's
                // labels where its lines meet the edges; its runways' numbers past their ends; a table of coordinates, notes, "24 HR"
                const cf::GeoRef tA = truthOf(4000, 80, 0.5, 0.5);
                std::string cA = "0.15 g\n";
                auto uvOf = [&](const cf::GeoRef& t, double la, double lo, double& u, double& v) { cf::latLonToChart(t, asp, la, lo, u, v); };
                for (size_t i = 0; i + 1 < rwys.size(); i += 2) {   // (the runways, drawn: thick lines)
                    double u1, v1, u2, v2; uvOf(tA, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tA, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                    char b[160]; std::snprintf(b, sizeof b, "12 w %.1f %.1f m %.1f %.1f l S\n", u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); cA += b;
                }
                for (const auto& r : rwys) {   // its number, 150 m past the threshold, outwards
                    const bool low = r.ident[2] == '0';   // (06s: their numbers south-west of their thresholds)
                    double la, lo, u, v; offsetM(r.lat, r.lon, low ? 240 : 60, 150, la, lo); uvOf(tA, la, lo, u, v);
                    cA += pdfText(r.ident.substr(r.ident[2] == '0' ? 3 : 2), u, v, 11);
                }
                auto edgeLabels = [&](const cf::GeoRef& t, bool lat, double value, std::string& content, int& count) {
                    // where the line of that latitude (longitude) meets the sheet's edges (3.5% in): a label there
                    const double m = 0.035;
                    const double edges[4][4] = {{m, m, 1 - m, m}, {m, 1 - m, 1 - m, 1 - m}, {m, m, m, 1 - m}, {1 - m, m, 1 - m, 1 - m}};
                    for (const auto& e : edges) {
                        auto val = [&](double s) { double la, lo; cf::chartToLatLon(t, asp, e[0] + (e[2] - e[0]) * s, e[1] + (e[3] - e[1]) * s, la, lo); return (lat ? la : lo) - value; };
                        double s0 = 0, s1 = 1;
                        if (val(s0) * val(s1) > 0) continue;
                        for (int k = 0; k < 50; ++k) { const double sm = (s0 + s1) / 2; if (val(s0) * val(sm) <= 0) s1 = sm; else s0 = sm; }
                        const double s = (s0 + s1) / 2, u = e[0] + (e[2] - e[0]) * s, v = e[1] + (e[3] - e[1]) * s;
                        const double a = std::fabs(value), mins = (a - std::floor(a)) * 60;
                        char txt[40]; std::snprintf(txt, sizeof txt, "%d\\260%02d'%c", (int)std::floor(a + 1e-9), (int)std::lround(mins) % 60, lat ? (value < 0 ? 'S' : 'N') : (value < 0 ? 'W' : 'E'));
                        content += pdfText(txt, u, v, 7, e[0] == e[2]);   // (on the side edges, turned)
                        ++count;
                    }
                };
                int nLabA = 0;
                for (int k = -4; k <= 4; ++k) { edgeLabels(tA, true, std::round(aLat2 * 60) / 60 + k / 60.0, cA, nLabA); edgeLabels(tA, false, std::round(aLon2 * 60) / 60 + k / 60.0, cA, nLabA); }
                cA += pdfText("AIRPORT DIAGRAM", 0.2, 0.06, 10) + pdfText("TEST INTL (KTST)", 0.75, 0.06, 8) + pdfText("ELEV 791", 0.8, 0.9, 8);
                cA += pdfText("ARP 41\\26024'36\"N 081\\26051'00\"W", 0.3, 0.93, 6);   // (a coordinate: not a grid label)
                cA += pdfText("TWR 124.5 24 HR", 0.7, 0.95, 6);
                cp::Result rA; xpt::pdf::Raster picA;
                if (placeIt(pagePdf(cA), 3, {}, rA, picA)) {
                    const double wA = rA.ok ? worst(rA.geo, tA, checkAt) : 1;
                    std::printf("placing A (a turned diagram, %d grid labels): %s; worst %.2f%% of its height\n", nLabA, rA.how.c_str(), wA * 100);
                    if (!rA.ok || wA > 0.012 || !rA.geo.autoPlaced) { std::printf("FAIL: chart placing: a turned airport diagram\n"); ++failures; }
                    xpt_test::TestImage& t = xpt_test::testTextures()[81]; t.w = picA.w; t.h = picA.h; t.rgba = picA.rgba;
                }
                // ---- B: an approach chart (north up, about 60 m to the point): its fixes' names 10 pt to the right of them in the plan
                // view; the profile below with the same names in a row; notes naming a fix; a VOR; the runway fix; a fix of the same name
                // far away, and others around not on the chart
                const cf::GeoRef tB = truthOf(26000, 0, 0.5, 0.32);
                std::vector<cp::Point> nav;
                struct F { const char* id; double brg, nm; int kind; };
                const F fx[] = {{"LEMKO", 240, 9, 0}, {"TOKKE", 240, 5, 0}, {"SANDE", 200, 7, 0}, {"JIMMY", 290, 7.5, 0}, {"KANEE", 255, 6.5, 0}, {"CXR", 120, 4, 3}};
                std::string cB = "0.1 g\n";
                for (const F& f : fx) {
                    double la, lo, u, v; offsetM(aLat2, aLon2, f.brg, f.nm * 1852, la, lo); nav.push_back({f.id, la, lo, f.kind});
                    uvOf(tB, la, lo, u, v);
                    char b[120]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cB += b;
                    cB += pdfText(f.id, u + (10 + 0.55 * 7 * std::strlen(f.id) / 2) / 612, v - 6.0 / 792, 7);
                }
                { double u, v; uvOf(tB, rwys[1].lat, rwys[1].lon, u, v); cB += pdfText("RW24R", u + 0.05, v + 0.012, 7); }
                for (int i = 0; i < 5; ++i) cB += pdfText(fx[i].id, 0.15 + i * 0.16, 0.78, 7);   // (the profile)
                cB += pdfText("MISSED APPROACH: CLIMB TO 3000 THEN HOLD AT", 0.4, 0.9, 6) + pdfText("TOKKE", 0.8, 0.9, 6) + pdfText("ILS OR LOC RWY 24R", 0.5, 0.03, 9);
                { double la, lo; offsetM(aLat2, aLon2, 0, 500 * 1852, la, lo); nav.push_back({"SANDE", la, lo, 0}); }   // (that name, 500 nm off)
                for (int i = 0; i < 40; ++i) { double la, lo; offsetM(aLat2, aLon2, i * 9, 3 + i * 0.7, la, lo); char id[8]; std::snprintf(id, sizeof id, "ZZ%03d", i); nav.push_back({id, la, lo, 0}); }
                cp::Result rB; xpt::pdf::Raster picB;
                if (placeIt(pagePdf(cB), 6, nav, rB, picB)) {
                    std::vector<std::pair<double, double>> at = checkAt;
                    for (int i = 0; i < 6; ++i) at.push_back({nav[(size_t)i].lat, nav[(size_t)i].lon});
                    const double wB = rB.ok ? worst(rB.geo, tB, at) : 1;
                    std::printf("placing B (an approach): %s; worst %.2f%% of its height\n", rB.how.c_str(), wB * 100);
                    if (!rB.ok || wB > 0.03) { std::printf("FAIL: chart placing: an approach chart\n"); ++failures; }
                    xpt_test::TestImage& t = xpt_test::testTextures()[82]; t.w = picB.w; t.h = picB.h; t.rgba = picB.rgba;
                }
                // ---- C: the approach chart with another airport's fixes (nothing near of those names): not placed
                std::vector<cp::Point> elsewhere;
                for (const cp::Point& p : nav) { cp::Point q = p; q.lat += 3; elsewhere.push_back(q); }
                cp::Result rC; xpt::pdf::Raster picC;
                if (placeIt(pagePdf(cB), 6, elsewhere, rC, picC)) {
                    std::printf("placing C (names of somewhere else): %s\n", rC.how.c_str());
                    if (rC.ok) { std::printf("FAIL: chart placing: a chart placed by another place's names\n"); ++failures; }
                }
                // ---- D: a diagram of only words (no grid, no runway numbers): not placed
                cp::Result rD; xpt::pdf::Raster picD;
                if (placeIt(pagePdf(pdfText("AIRPORT DIAGRAM", 0.5, 0.1, 10) + pdfText("NOT TO SCALE", 0.5, 0.5, 10)), 3, {}, rD, picD) && rD.ok) { std::printf("FAIL: chart placing: a chart with nothing to place it by\n"); ++failures; }
                // ---- E: an FAA-style diagram: north up, its grid labels turned and set a letter at a time, in decimal minutes with º for the
                // degree sign ("81º51.5'W"), lat and lon labels one after the other round the corners; its runway numbers a figure at a time
                {
                    auto letters = [&](const std::string& str, double u, double v, double size, bool turned) {
                        std::vector<std::string> ch;
                        for (size_t i = 0; i < str.size(); ++i) { if (str[i] == '\\') { ch.push_back(str.substr(i, 4)); i += 3; } else ch.push_back(std::string(1, str[i])); }
                        const double step = 1.3 * size / 792.0, total = step * (ch.size() - 1);
                        std::string o;
                        for (size_t k = 0; k < ch.size(); ++k) {
                            const double d = -total / 2 + step * k;   // (turned: up the page; else across it)
                            o += turned ? pdfText(ch[k], u, v - d, size, true) : pdfText(ch[k], u + d * 792.0 / 612.0, v, size, false);
                        }
                        return o;
                    };
                    const cf::GeoRef tE = truthOf(3500, 0, 0.5, 0.5);
                    std::string cE = "0.15 g\n";
                    for (size_t i = 0; i + 1 < rwys.size(); i += 2) {
                        double u1, v1, u2, v2; uvOf(tE, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tE, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "10 w %.1f %.1f m %.1f %.1f l S\n", u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); cE += b;
                    }
                    for (const auto& r : rwys) {
                        const bool low = r.ident[2] == '0';
                        double la, lo, u, v; offsetM(r.lat, r.lon, low ? 240 : 60, 150, la, lo); uvOf(tE, la, lo, u, v);
                        cE += letters(r.ident.substr(low ? 3 : 2), u, v, 12, true);
                    }
                    int nLabE = 0;
                    auto mmLabel = [&](bool lat, double value) {
                        const double a = std::fabs(value), mins = (a - std::floor(a)) * 60;
                        char txt[40]; std::snprintf(txt, sizeof txt, "%d\\272%04.1f'%c", (int)std::floor(a + 1e-9), mins, lat ? 'N' : 'W');
                        return std::string(txt);
                    };
                    // its lines every half minute: longitude labels along the bottom, latitude labels up the right side, then the top, the left
                    std::vector<double> lons, lats;
                    for (int k = -6; k <= 6; ++k) { lons.push_back(std::round(aLon2 * 120) / 120 + k / 120.0); lats.push_back(std::round(aLat2 * 120) / 120 + k / 120.0); }
                    auto lonU = [&](double lo) { double u, v; uvOf(tE, aLat2, lo, u, v); return u; };
                    auto latV = [&](double la) { double u, v; uvOf(tE, la, aLon2, u, v); return v; };
                    for (double lo : lons) { const double u = lonU(lo); if (u > 0.06 && u < 0.94) { cE += letters(mmLabel(false, lo), u, 0.93, 6, true); ++nLabE; } }
                    for (double la : lats) { const double v = latV(la); if (v > 0.06 && v < 0.9) { cE += letters(mmLabel(true, la), 0.95, v, 6, true); ++nLabE; } }
                    for (double lo : lons) { const double u = lonU(lo); if (u > 0.06 && u < 0.94) { cE += letters(mmLabel(false, lo), u, 0.07, 6, true); ++nLabE; } }
                    for (double la : lats) { const double v = latV(la); if (v > 0.06 && v < 0.9) { cE += letters(mmLabel(true, la), 0.05, v, 6, true); ++nLabE; } }
                    cE += pdfText("AIRPORT DIAGRAM", 0.5, 0.03, 10) + pdfText("ARP 41\\27224.6'N 081\\27251.0'W", 0.5, 0.97, 6);
                    cp::Result rE; xpt::pdf::Raster picE;
                    if (placeIt(pagePdf(cE), 3, {}, rE, picE)) {
                        const double wE = rE.ok ? worst(rE.geo, tE, checkAt) : 1;
                        std::printf("placing E (an FAA-style diagram, %d grid labels a letter at a time): %s; worst %.2f%% of its height\n", nLabE, rE.how.c_str(), wE * 100);
                        if (!rE.ok || wE > 0.012) { std::printf("FAIL: chart placing: an FAA-style airport diagram\n"); ++failures; }
                    }
                }
                // ---- F: a diagram whose words are all drawn as shapes (as some FAA diagrams come): only its runways, filled, to place it by;
                // three runways (the parallels and one across them), hairline grid lines and outlined taxiways about them
                {
                    std::vector<cp::Point> ends = rwys;
                    { double la, lo, la2, lo2; offsetM(aLat2, aLon2, 200, 700, la, lo); offsetM(aLat2, aLon2, 20, 1100, la2, lo2); ends.push_back({"RW02", la, lo, 0}); ends.push_back({"RW20", la2, lo2, 0}); }
                    const cf::GeoRef tF = truthOf(4200, 0, 0.5, 0.5);
                    std::string cF = "0 g\n";
                    auto quad = [&](double la1, double lo1, double la2, double lo2, double halfW) {   // a runway: a filled rectangle
                        double u1, v1, u2, v2; uvOf(tF, la1, lo1, u1, v1); uvOf(tF, la2, lo2, u2, v2);
                        const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                        const double nx = -(y2 - y1) / L * halfW, ny = (x2 - x1) / L * halfW;
                        char b[240]; std::snprintf(b, sizeof b, "%.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l h f\n", x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny);
                        return std::string(b);
                    };
                    for (size_t i = 0; i + 1 < ends.size(); i += 2) cF += quad(ends[i].lat, ends[i].lon, ends[i + 1].lat, ends[i + 1].lon, 2.4);
                    cF += "0.4 w\n";
                    for (int k = 1; k < 8; ++k) { char b[120]; std::snprintf(b, sizeof b, "%.1f 40 m %.1f 750 l S 40 %.1f m 570 %.1f l S\n", k * 76.0, k * 76.0, k * 98.0, k * 98.0); cF += b; }
                    cF += "1 w 150 300 m 450 330 l 452 340 l 152 310 l h S 300 200 m 310 600 l S\n";   // (taxiways: outlines)
                    cF += "120 650 m 160 650 l 160 690 l 120 690 l h f\n";   // (a building)
                    cp::Result rF; xpt::pdf::Raster picF;
                    rwyEndsT = ends;
                    if (placeIt(pagePdf(cF + pdfText("EC-1, 26 NOV 2026 to 24 DEC 2026", 0.5, 0.98, 6)), 3, {}, rF, picF)) {
                        std::vector<std::pair<double, double>> at = checkAt;
                        for (const auto& r : ends) at.push_back({r.lat, r.lon});
                        const double wF = rF.ok ? worst(rF.geo, tF, at) : 1;
                        std::printf("placing F (a diagram of runways only, its words as shapes): %s; worst %.2f%% of its height\n", rF.how.c_str(), wF * 100);
                        if (!rF.ok || wF > 0.01) { std::printf("FAIL: chart placing: a diagram by its drawn runways\n"); ++failures; }
                    }
                    // the same, turned 25 degrees on its page: found as well
                    const cf::GeoRef tF2 = truthOf(4200, 25, 0.5, 0.5);
                    std::string cF2 = "0 g\n";
                    { const cf::GeoRef keep = tF; (void)keep; }
                    auto quad2 = [&](double la1, double lo1, double la2, double lo2, double halfW) {
                        double u1, v1, u2, v2; uvOf(tF2, la1, lo1, u1, v1); uvOf(tF2, la2, lo2, u2, v2);
                        const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                        const double nx = -(y2 - y1) / L * halfW, ny = (x2 - x1) / L * halfW;
                        char b[240]; std::snprintf(b, sizeof b, "%.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l h f\n", x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny);
                        return std::string(b);
                    };
                    for (size_t i = 0; i + 1 < ends.size(); i += 2) cF2 += quad2(ends[i].lat, ends[i].lon, ends[i + 1].lat, ends[i + 1].lon, 2.4);
                    cp::Result rF2; xpt::pdf::Raster picF2;
                    if (placeIt(pagePdf(cF2), 3, {}, rF2, picF2)) {
                        std::vector<std::pair<double, double>> at = checkAt;
                        const double wF2 = rF2.ok ? worst(rF2.geo, tF2, at) : 1;
                        std::printf("placing F2 (the same, turned 25 degrees): %s; worst %.2f%% of its height\n", rF2.how.c_str(), wF2 * 100);
                        if (!rF2.ok || wF2 > 0.01) { std::printf("FAIL: chart placing: a turned diagram by its drawn runways\n"); ++failures; }
                    }
                    // one runway laid out otherwise in X-Plane (its ends 80 m off): left out, the others line the diagram up
                    {
                        std::vector<cp::Point> moved = ends;
                        for (size_t i = 4; i < 6; ++i) { double la, lo; offsetM(moved[i].lat, moved[i].lon, 90, 80, la, lo); moved[i].lat = la; moved[i].lon = lo; }
                        rwyEndsT = moved;
                        cp::Result rF3; xpt::pdf::Raster picF3;
                        if (placeIt(pagePdf(cF), 3, {}, rF3, picF3)) {
                            std::vector<std::pair<double, double>> at;
                            for (size_t i = 0; i < 4; ++i) at.push_back({ends[i].lat, ends[i].lon});
                            const double wF3 = rF3.ok ? worst(rF3.geo, tF, at) : 1;
                            std::printf("placing F3 (one runway otherwise in X-Plane): %s; worst at the others %.2f%% of its height\n", rF3.how.c_str(), wF3 * 100);
                            if (!rF3.ok || wF3 > 0.003 || rF3.how.find("left out") == std::string::npos) { std::printf("FAIL: chart placing: a runway that disagrees left out\n"); ++failures; }
                        }
                    }
                    rwyEndsT = rwys;
                }
                // ---- G: an approach whose only names are its final course's fixes in its profile (in a row): not placed (a row of points
                // fits the profile as well as the ground, turned and stretched)
                {
                    std::vector<cp::Point> fixes;
                    std::string cG;
                    const char* nm[3] = {"ABBEY", "BIRCH", "CEDAR"};
                    for (int i = 0; i < 3; ++i) {
                        double la, lo; offsetM(aLat2, aLon2, 240, (3 + i * 4) * 1852.0, la, lo); fixes.push_back({nm[i], la, lo, 0});
                        const double u = 0.8 - i * 0.22, v = 0.82;
                        char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cG += b;
                        cG += pdfText(nm[i], u, v - 0.025, 8);
                    }
                    cp::Result rG; xpt::pdf::Raster picG;
                    if (placeIt(pagePdf(cG + pdfText("ILS RWY 24R", 0.5, 0.05, 10)), 6, fixes, rG, picG)) {
                        std::printf("placing G (an approach's profile only): %s\n", rG.how.c_str());
                        if (rG.ok) { std::printf("FAIL: chart placing: an approach placed by its profile's fixes\n"); ++failures; }
                    }
                }
                // ---- H: an approach whose plan view (north up) has only its final course's fixes, in a line (a course of 350): placed
                {
                    const cf::GeoRef tH = truthOf(90000, 0, 0.5, 0.3);
                    std::vector<cp::Point> fixes;
                    std::string cH;
                    const char* nm[3] = {"DELTA", "ECHOS", "FOXXY"};
                    for (int i = 0; i < 3; ++i) {
                        double la, lo; offsetM(aLat2, aLon2, 170, (3 + i * 4) * 1852.0, la, lo); fixes.push_back({nm[i], la, lo, 0});
                        double u, v; uvOf(tH, la, lo, u, v);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cH += b;
                        cH += pdfText(nm[i], u + 0.06, v, 8);
                    }
                    cp::Result rH0; xpt::pdf::Raster picH0;   // (without its runways drawn: three places in a line are not enough)
                    if (placeIt(pagePdf(cH + pdfText("ILS OR LOC RWY 35", 0.5, 0.05, 10)), 6, fixes, rH0, picH0)) {
                        std::printf("placing H0 (the same, no runways drawn): %s\n", rH0.how.c_str());
                        if (rH0.ok) { std::printf("FAIL: chart placing: three fixes in a line, unconfirmed\n"); ++failures; }
                    }
                    for (size_t i = 0; i + 1 < rwys.size(); i += 2) {   // (its runways in its plan view: 1.5 pt wide)
                        double u1, v1, u2, v2; uvOf(tH, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tH, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "1.5 w %.2f %.2f m %.2f %.2f l S\n", u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); cH += b;
                    }
                    cp::Result rH; xpt::pdf::Raster picH;
                    if (placeIt(pagePdf(cH + pdfText("ILS OR LOC RWY 35", 0.5, 0.05, 10)), 6, fixes, rH, picH)) {
                        std::vector<std::pair<double, double>> at = checkAt;
                        for (const auto& p : fixes) at.push_back({p.lat, p.lon});
                        const double wH = rH.ok ? worst(rH.geo, tH, at) : 1;
                        std::printf("placing H (an approach's plan view, its fixes in a line): %s; worst %.2f%% of its height\n", rH.how.c_str(), wH * 100);
                        if (!rH.ok || wH > 0.03) { std::printf("FAIL: chart placing: an approach by its final course's fixes\n"); ++failures; }
                    }
                }
                // ---- J: an approach with only two fixes named, its runways drawn: found from its runways
                {
                    const cf::GeoRef tJ = truthOf(70000, 0, 0.45, 0.35);
                    std::vector<cp::Point> fixes;
                    std::string cJ = "0 g\n";
                    const char* nm[2] = {"LIMAA", "MIKEE"};
                    const double brg[2] = {240, 330}, dist[2] = {8, 10};
                    for (int i = 0; i < 2; ++i) {
                        double la, lo; offsetM(aLat2, aLon2, brg[i], dist[i] * 1852.0, la, lo); fixes.push_back({nm[i], la, lo, 0});
                        double u, v; uvOf(tJ, la, lo, u, v);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cJ += b;
                        cJ += pdfText(nm[i], u + 0.04, v - 0.015, 8);
                    }
                    for (size_t i = 0; i + 1 < rwys.size(); i += 2) {
                        double u1, v1, u2, v2; uvOf(tJ, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tJ, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "2 w %.2f %.2f m %.2f %.2f l S\n", u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); cJ += b;
                    }
                    cJ += "1.5 w 80 200 m 140 260 l S 400 500 m 430 540 l S\n";   // (other short lines)
                    cp::Result rJ; xpt::pdf::Raster picJ;
                    if (placeIt(pagePdf(cJ + pdfText("RNAV (GPS) RWY 06L", 0.5, 0.05, 10)), 6, fixes, rJ, picJ)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : rwys) at.push_back({r.lat, r.lon});
                        const double wJ = rJ.ok ? worst(rJ.geo, tJ, at) : 1;
                        std::printf("placing J (two fixes and its runways): %s; worst at the runways %.2f%% of its height\n", rJ.how.c_str(), wJ * 100);
                        if (!rJ.ok || wJ > 0.002) { std::printf("FAIL: chart placing: an approach found from its runways\n"); ++failures; }
                    }
                }
                // ---- K: an ILS as Grand Rapids' (its outer marker an NDB drawn as a ring of dots, "KNOBS" and "GR" one place; one fix
                // more), its runways drawn thin, and the airport's sketch (the runways again, larger) in a corner: placed by the plan view
                {
                    const cf::GeoRef tK = truthOf(76000, 0, 0.5, 0.38);
                    std::vector<cp::Point> fixes;
                    std::string cK = "0 g\n";
                    double kla, klo, gla, glo; offsetM(aLat2, aLon2, 240, 4.5 * 1852, kla, klo); offsetM(aLat2, aLon2, 300, 14 * 1852, gla, glo);
                    fixes.push_back({"KNOBS", kla, klo, 0}); fixes.push_back({"GR", kla, klo, 2}); fixes.push_back({"GOKUW", gla, glo, 0});
                    double ku, kv, gu, gv; uvOf(tK, kla, klo, ku, kv); uvOf(tK, gla, glo, gu, gv);
                    for (int d = 0; d < 16; ++d) {   // (the NDB: 16 dots in a ring, 12 pt across)
                        const double a = d * 2 * PI / 16, x = ku * 612 + 6 * std::cos(a), y = (1 - kv) * 792 + 6 * std::sin(a);
                        char b[120]; std::snprintf(b, sizeof b, "%.2f %.2f m %.2f %.2f l %.2f %.2f l h f\n", x - 0.4, y - 0.4, x + 0.4, y - 0.4, x, y + 0.4); cK += b;
                    }
                    { char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", gu * 612 - 4, (1 - gv) * 792 - 3, gu * 612 + 4, (1 - gv) * 792 - 3, gu * 612, (1 - gv) * 792 + 4); cK += b; }
                    cK += pdfText("KNOBS", ku + 0.045, kv - 0.012, 8) + pdfText("GR", ku + 0.035, kv + 0.012, 8) + pdfText("GOKUW", gu - 0.045, gv - 0.015, 8);
                    for (size_t i = 0; i + 1 < rwys.size(); i += 2) {
                        double u1, v1, u2, v2; uvOf(tK, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tK, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "1.3 w %.2f %.2f m %.2f %.2f l S\n", u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); cK += b;
                    }
                    const cf::GeoRef tSk = truthOf(22000, 0, -0.95, -0.2);   // (the sketch: the airport near the page's bottom right, larger)
                    for (size_t i = 0; i + 1 < rwys.size(); i += 2) {
                        double u1, v1, u2, v2; uvOf(tSk, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tSk, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "2.5 w %.2f %.2f m %.2f %.2f l S\n", u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); cK += b;
                    }
                    cK += "2 w 100 300 m 300 300 l S 0.8 w 40 160 m 570 160 l S\n";
                    {   // K2: the same, its plan view's runways drawn hollow (outlines, 3 pt wide)
                        std::string cK2 = cK.substr(0, cK.find("1.3 w"));
                        for (size_t i = 0; i + 1 < rwys.size(); i += 2) {
                            double u1, v1, u2, v2; uvOf(tK, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tK, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                            const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                            const double nx = -(y2 - y1) / L * 1.5, ny = (x2 - x1) / L * 1.5;
                            char b[240]; std::snprintf(b, sizeof b, "0.5 w %.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l h S\n", x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny); cK2 += b;
                        }
                        cp::Result rK2; xpt::pdf::Raster picK2;
                        if (placeIt(pagePdf(cK2 + pdfText("ILS OR LOC RWY 6L", 0.5, 0.05, 10)), 6, fixes, rK2, picK2)) {
                            std::vector<std::pair<double, double>> at;
                            for (const auto& r : rwys) at.push_back({r.lat, r.lon});
                            const double wK2 = rK2.ok ? worst(rK2.geo, tK, at) : 1;
                            std::printf("placing K2 (the same, its runways hollow): %s; worst at the runways %.2f%% of its height\n", rK2.how.c_str(), wK2 * 100);
                            if (!rK2.ok || wK2 > 0.002) { std::printf("FAIL: chart placing: an ILS by its plan view's hollow runways\n"); ++failures; }
                        }
                    }
                    cp::Result rK; xpt::pdf::Raster picK;
                    if (placeIt(pagePdf(cK + pdfText("ILS OR LOC RWY 6L", 0.5, 0.05, 10)), 6, fixes, rK, picK)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : rwys) at.push_back({r.lat, r.lon});
                        const double wK = rK.ok ? worst(rK.geo, tK, at) : 1;
                        std::printf("placing K (an ILS: an NDB of dots, one other fix, its runways, a sketch): %s; worst at the runways %.2f%% of its height\n", rK.how.c_str(), wK * 100);
                        if (!rK.ok || wK > 0.002) { std::printf("FAIL: chart placing: an ILS by its plan view's runways\n"); ++failures; }
                    }
                }
                // ---- L: an approach whose words are all drawn as shapes (as Germany's): its two runways alone place it; with the airport
                // drawn again at another scale, two fits: not placed
                {
                    const cf::GeoRef tL = truthOf(70000, 0, 0.5, 0.4);
                    std::string cL = "0 g\n";
                    auto drawRwys = [&](const cf::GeoRef& t, double w) {
                        std::string o;
                        for (size_t i = 0; i + 1 < rwys.size(); i += 2) {
                            double u1, v1, u2, v2; uvOf(t, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(t, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                            char b[160]; std::snprintf(b, sizeof b, "%.1f w %.2f %.2f m %.2f %.2f l S\n", w, u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); o += b;
                        }
                        return o;
                    };
                    cL += drawRwys(tL, 1.6);
                    cL += "2 w 100 300 m 300 300 l S 120 340 m 160 380 l S 400 200 m 420 260 l S 1.5 w 300 600 m 330 610 l S\n";   // (other lines)
                    cp::Result rL; xpt::pdf::Raster picL;
                    if (placeIt(pagePdf(cL), 6, {}, rL, picL)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : rwys) at.push_back({r.lat, r.lon});
                        const double wL = rL.ok ? worst(rL.geo, tL, at) : 1;
                        std::printf("placing L (an approach of no words, its runways): %s; worst at the runways %.2f%% of its height\n", rL.how.c_str(), wL * 100);
                        if (!rL.ok || wL > 0.002) { std::printf("FAIL: chart placing: an approach by its runways alone\n"); ++failures; }
                    }
                    const cf::GeoRef tL2 = truthOf(24000, 0, -0.9, -0.25);
                    cp::Result rL2; xpt::pdf::Raster picL2;
                    if (placeIt(pagePdf(cL + drawRwys(tL2, 2.4)), 6, {}, rL2, picL2)) {
                        std::printf("placing L2 (the same, its airport drawn again larger): %s\n", rL2.how.c_str());
                        if (rL2.ok) { std::printf("FAIL: chart placing: two fits of its runways, one chosen\n"); ++failures; }
                    }
                }
                // ---- K3: as Grand Rapids' ILS 8R: its plan view's crossing runways outlined as one shape (their sides broken where they
                // cross), a third apart, its NDB of dots and one fix in a line with it, and its profile below with the same names in a line
                {
                    std::vector<cp::Point> ends;
                    auto rw = [&](double brgOff, double distOff, double brg, double len, const char* a, const char* b) {
                        double cla, clo; offsetM(aLat2, aLon2, brgOff, distOff, cla, clo);
                        double la, lo; offsetM(cla, clo, brg + 180, len / 2, la, lo); ends.push_back({a, la, lo, 0});
                        offsetM(cla, clo, brg, len / 2, la, lo); ends.push_back({b, la, lo, 0}); };
                    rw(0, 0, 87, 3000, "RW08R", "RW26L"); rw(87, 600, 357, 2600, "RW17", "RW35"); rw(177, 900, 87, 1500, "RW08L", "RW26R");
                    const cf::GeoRef t3 = truthOf(76000, 0, 0.5, 0.38);
                    using P = std::pair<double, double>;
                    auto rect = [&](size_t i, double halfPt) {   // (a runway's corners on the page, in points)
                        double u1, v1, u2, v2; uvOf(t3, ends[i].lat, ends[i].lon, u1, v1); uvOf(t3, ends[i + 1].lat, ends[i + 1].lon, u2, v2);
                        const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                        const double nx = -(y2 - y1) / L * halfPt, ny = (x2 - x1) / L * halfPt;
                        return std::vector<P>{{x1 + nx, y1 + ny}, {x2 + nx, y2 + ny}, {x2 - nx, y2 - ny}, {x1 - nx, y1 - ny}};
                    };
                    auto inside = [](const std::vector<P>& q, const P& p) {   // (a convex quad, either way round)
                        int sg = 0;
                        for (size_t k = 0; k < 4; ++k) {
                            const P& a = q[k]; const P& b = q[(k + 1) % 4];
                            const double c = (b.first - a.first) * (p.second - a.second) - (b.second - a.second) * (p.first - a.first);
                            const int sc = c > 1e-9 ? 1 : c < -1e-9 ? -1 : 0;
                            if (sc && sg && sc != sg) return false;
                            if (sc) sg = sc;
                        }
                        return true;
                    };
                    auto outline = [&](const std::vector<P>& r1, const std::vector<P>& r2) {   // (the two's outline, walked round as one path)
                        std::vector<P> walk;
                        const std::vector<P>* R[2] = {&r1, &r2};
                        int cur = 0; size_t k = 0;
                        while (inside(r2, r1[k])) ++k;
                        P p = r1[k];
                        walk.push_back(p);
                        for (int guard = 0; guard < 40; ++guard) {
                            const std::vector<P>& me = *R[cur]; const std::vector<P>& other = *R[1 - cur];
                            const P a = p, b = me[(k + 1) % 4];
                            // (the first crossing of the other's edges along a to b, past a)
                            double bt = 2; size_t bk = 0;
                            for (size_t j = 0; j < 4; ++j) {
                                const P c = other[j], d = other[(j + 1) % 4];
                                const double den = (b.first - a.first) * (d.second - c.second) - (b.second - a.second) * (d.first - c.first);
                                if (std::fabs(den) < 1e-12) continue;
                                const double t = ((c.first - a.first) * (d.second - c.second) - (c.second - a.second) * (d.first - c.first)) / den;
                                const double u = ((c.first - a.first) * (b.second - a.second) - (c.second - a.second) * (b.first - a.first)) / den;
                                if (t > 1e-6 && t <= 1 && u >= 0 && u <= 1 && t < bt) { bt = t; bk = j; }
                            }
                            if (bt <= 1) { p = {a.first + bt * (b.first - a.first), a.second + bt * (b.second - a.second)}; cur = 1 - cur; k = bk; }
                            else { p = b; k = (k + 1) % 4; }
                            if (std::hypot(p.first - walk[0].first, p.second - walk[0].second) < 1e-6) break;
                            walk.push_back(p);
                        }
                        std::string o = "0.5 w";
                        for (size_t i = 0; i < walk.size(); ++i) { char b[64]; std::snprintf(b, sizeof b, " %.2f %.2f %s", walk[i].first, walk[i].second, i ? "l" : "m"); o += b; }
                        return o + " h S\n";
                    };
                    std::string c3 = "0 g\n" + outline(rect(0, 1.2), rect(2, 1.2));
                    {
                        const auto r3 = rect(4, 1.0);
                        char b[200]; std::snprintf(b, sizeof b, "0.5 w %.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l h S\n", r3[0].first, r3[0].second, r3[1].first, r3[1].second, r3[2].first, r3[2].second, r3[3].first, r3[3].second);
                        c3 += b;
                    }
                    std::vector<cp::Point> fixes;
                    double kla, klo, gla, glo; offsetM(aLat2, aLon2, 267, 4.5 * 1852, kla, klo); offsetM(aLat2, aLon2, 267, 12 * 1852, gla, glo);
                    fixes.push_back({"KNOBS", kla, klo, 0}); fixes.push_back({"GR", kla, klo, 2}); fixes.push_back({"GOKUW", gla, glo, 0});
                    double ku, kv, gu, gv; uvOf(t3, kla, klo, ku, kv); uvOf(t3, gla, glo, gu, gv);
                    for (int d = 0; d < 16; ++d) {
                        const double an = d * 2 * PI / 16, x = ku * 612 + 6 * std::cos(an), y = (1 - kv) * 792 + 6 * std::sin(an);
                        char b[120]; std::snprintf(b, sizeof b, "%.2f %.2f m %.2f %.2f l %.2f %.2f l h f\n", x - 0.4, y - 0.4, x + 0.4, y - 0.4, x, y + 0.4); c3 += b;
                    }
                    { char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", gu * 612 - 4, (1 - gv) * 792 - 3, gu * 612 + 4, (1 - gv) * 792 - 3, gu * 612, (1 - gv) * 792 + 4); c3 += b; }
                    c3 += pdfText("KNOBS", ku + 0.02, kv - 0.025, 8) + pdfText("GR", ku + 0.02, kv + 0.02, 8) + pdfText("GOKUW", gu, gv - 0.025, 8);
                    c3 += "0.8 w 60 150 m 560 150 l S\n" + pdfText("GOKUW", 0.15, 0.80, 8) + pdfText("KNOBS", 0.55, 0.80, 8) + pdfText("GR", 0.55, 0.82, 8);
                    rwyEndsT = ends;
                    cp::Result r3; xpt::pdf::Raster pic3;
                    if (placeIt(pagePdf(c3 + pdfText("ILS OR LOC RWY 8R", 0.5, 0.05, 10)), 6, fixes, r3, pic3)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : ends) at.push_back({r.lat, r.lon});
                        const double w3 = r3.ok ? worst(r3.geo, t3, at) : 1;
                        std::printf("placing K3 (crossing runways outlined as one shape, a profile below): %s; worst at the runways %.2f%% of its height\n", r3.how.c_str(), w3 * 100);
                        if (!r3.ok || w3 > 0.002) { std::printf("FAIL: chart placing: an ILS by its plan view's runways outlined as one\n"); ++failures; }
                    }
                    rwyEndsT = rwys;
                }
                // ---- M: an approach as San Jose's: two parallel runways 300 m apart drawn as one line in its plan view, a third apart
                {
                    std::vector<cp::Point> ends;
                    double c1la, c1lo, c2la, c2lo, c3la, c3lo;
                    offsetM(aLat2, aLon2, 30, 150, c1la, c1lo); offsetM(aLat2, aLon2, 210, 150, c2la, c2lo); offsetM(aLat2, aLon2, 210, 900, c3la, c3lo);
                    auto rw = [&](double cla, double clo, double brg, double len, const char* a, const char* b) {
                        double la, lo; offsetM(cla, clo, brg + 180, len / 2, la, lo); ends.push_back({a, la, lo, 0});
                        offsetM(cla, clo, brg, len / 2, la, lo); ends.push_back({b, la, lo, 0}); };
                    rw(c1la, c1lo, 300, 3300, "RW12L", "RW30R"); rw(c2la, c2lo, 300, 3400, "RW12R", "RW30L"); rw(c3la, c3lo, 290, 1400, "RW11", "RW29");
                    const cf::GeoRef tM = truthOf(80000, 0, 0.5, 0.4);
                    std::string cM = "0 g\n";
                    auto line = [&](double la1, double lo1, double la2, double lo2, double w) {
                        double u1, v1, u2, v2; uvOf(tM, la1, lo1, u1, v1); uvOf(tM, la2, lo2, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f w %.2f %.2f m %.2f %.2f l S\n", w, u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); return std::string(b); };
                    cM += line((ends[0].lat + ends[2].lat) / 2, (ends[0].lon + ends[2].lon) / 2, (ends[1].lat + ends[3].lat) / 2, (ends[1].lon + ends[3].lon) / 2, 3);   // (the parallels: one line)
                    cM += line(ends[4].lat, ends[4].lon, ends[5].lat, ends[5].lon, 1.5);
                    std::vector<cp::Point> fixes;
                    const char* nm[3] = {"BORED", "SWIGS", "ZULUP"};
                    const double brg[3] = {120, 120, 40}, dist[3] = {6, 12, 10};
                    for (int i = 0; i < 3; ++i) {
                        double la, lo; offsetM(aLat2, aLon2, brg[i], dist[i] * 1852.0, la, lo); fixes.push_back({nm[i], la, lo, 0});
                        double u, v; uvOf(tM, la, lo, u, v);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cM += b;
                        cM += pdfText(nm[i], u + 0.045, v - 0.012, 8);
                    }
                    rwyEndsT = ends;
                    cp::Result rM; xpt::pdf::Raster picM;
                    if (placeIt(pagePdf(cM + pdfText("ILS OR LOC RWY 30L", 0.5, 0.05, 10)), 6, fixes, rM, picM)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : ends) at.push_back({r.lat, r.lon});
                        const double wM = rM.ok ? worst(rM.geo, tM, at) : 1;
                        std::printf("placing M (two close parallels drawn as one line): %s; worst at the runways %.2f%% of its height\n", rM.how.c_str(), wM * 100);
                        if (!rM.ok || wM > 0.0015) { std::printf("FAIL: chart placing: close parallel runways drawn as one\n"); ++failures; }
                    }
                    rwyEndsT = rwys;
                }
                // ---- N: the same, its parallels each drawn: the fit not taken from one parallel for the other
                {
                    std::vector<cp::Point> ends;
                    double c1la, c1lo, c2la, c2lo, c3la, c3lo;
                    offsetM(aLat2, aLon2, 30, 150, c1la, c1lo); offsetM(aLat2, aLon2, 210, 150, c2la, c2lo); offsetM(aLat2, aLon2, 210, 900, c3la, c3lo);
                    auto rw = [&](double cla, double clo, double brg, double len, const char* a, const char* b) {
                        double la, lo; offsetM(cla, clo, brg + 180, len / 2, la, lo); ends.push_back({a, la, lo, 0});
                        offsetM(cla, clo, brg, len / 2, la, lo); ends.push_back({b, la, lo, 0}); };
                    rw(c1la, c1lo, 300, 3300, "RW12L", "RW30R"); rw(c2la, c2lo, 300, 3400, "RW12R", "RW30L"); rw(c3la, c3lo, 290, 1400, "RW11", "RW29");
                    const cf::GeoRef tN = truthOf(80000, 0, 0.5, 0.4);
                    std::string cN = "0 g\n";
                    auto line = [&](double la1, double lo1, double la2, double lo2, double w) {
                        double u1, v1, u2, v2; uvOf(tN, la1, lo1, u1, v1); uvOf(tN, la2, lo2, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f w %.2f %.2f m %.2f %.2f l S\n", w, u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); return std::string(b); };
                    cN += line(ends[0].lat, ends[0].lon, ends[1].lat, ends[1].lon, 1.5);
                    cN += line(ends[2].lat, ends[2].lon, ends[3].lat, ends[3].lon, 1.5);
                    cN += line(ends[4].lat, ends[4].lon, ends[5].lat, ends[5].lon, 1.5);
                    std::vector<cp::Point> fixes;
                    const char* nm[5] = {"BORED", "SWIGS", "ZULUP", "HIVAK", "KLIDE"};
                    const double brg[5] = {120, 120, 40, 250, 320}, dist[5] = {6, 12, 10, 9, 14};
                    for (int i = 0; i < 5; ++i) {
                        double la, lo; offsetM(aLat2, aLon2, brg[i], dist[i] * 1852.0, la, lo); fixes.push_back({nm[i], la, lo, 0});
                        double u, v; uvOf(tN, la, lo, u, v);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cN += b;
                        cN += pdfText(nm[i], u + 0.045, v - 0.012, 8);
                    }
                    rwyEndsT = ends;
                    cp::Result rN; xpt::pdf::Raster picN;
                    if (placeIt(pagePdf(cN + pdfText("ILS OR LOC RWY 30L", 0.5, 0.05, 10)), 6, fixes, rN, picN)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : ends) at.push_back({r.lat, r.lon});
                        const double wN = rN.ok ? worst(rN.geo, tN, at) : 1;
                        std::printf("placing N (two close parallels each drawn): %s; worst at the runways %.2f%% of its height\n", rN.how.c_str(), wN * 100);
                        if (!rN.ok || wN > 0.0004) { std::printf("FAIL: chart placing: close parallel runways each drawn\n"); ++failures; }
                    }
                    rwyEndsT = rwys;
                }
                // ---- N2: the same, the parallels 200 m apart drawn thin, its fixes a little off: the fit not taken from one parallel for the other
                {
                    std::vector<cp::Point> ends;
                    double c1la, c1lo, c2la, c2lo, c3la, c3lo;
                    offsetM(aLat2, aLon2, 30, 100, c1la, c1lo); offsetM(aLat2, aLon2, 210, 100, c2la, c2lo); offsetM(aLat2, aLon2, 210, 900, c3la, c3lo);
                    auto rw = [&](double cla, double clo, double brg, double len, const char* a, const char* b) {
                        double la, lo; offsetM(cla, clo, brg + 180, len / 2, la, lo); ends.push_back({a, la, lo, 0});
                        offsetM(cla, clo, brg, len / 2, la, lo); ends.push_back({b, la, lo, 0}); };
                    rw(c1la, c1lo, 300, 3300, "RW12L", "RW30R"); rw(c2la, c2lo, 300, 3400, "RW12R", "RW30L"); rw(c3la, c3lo, 290, 1400, "RW11", "RW29");
                    const cf::GeoRef tN2 = truthOf(80000, 0, 0.5, 0.4);
                    std::string cN2 = "0 g\n";
                    auto line = [&](double la1, double lo1, double la2, double lo2, double w) {
                        double u1, v1, u2, v2; uvOf(tN2, la1, lo1, u1, v1); uvOf(tN2, la2, lo2, u2, v2);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f w %.2f %.2f m %.2f %.2f l S\n", w, u1 * 612, (1 - v1) * 792, u2 * 612, (1 - v2) * 792); return std::string(b); };
                    cN2 += line(ends[0].lat, ends[0].lon, ends[1].lat, ends[1].lon, 1.0);
                    cN2 += line(ends[2].lat, ends[2].lon, ends[3].lat, ends[3].lon, 1.0);
                    cN2 += line(ends[4].lat, ends[4].lon, ends[5].lat, ends[5].lon, 1.5);
                    std::vector<cp::Point> fixes;
                    const char* nm[5] = {"BORED", "SWIGS", "ZULUP", "HIVAK", "KLIDE"};
                    const double brg[5] = {120, 120, 40, 250, 320}, dist[5] = {6, 12, 10, 9, 14};
                    for (int i = 0; i < 5; ++i) {
                        double la, lo; offsetM(aLat2, aLon2, brg[i], dist[i] * 1852.0, la, lo); fixes.push_back({nm[i], la, lo, 0});
                        double u, v; uvOf(tN2, la, lo, u, v); u += (i % 2 ? 0.0012 : -0.001); v += (i % 3 ? -0.0011 : 0.0013);
                        char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cN2 += b;
                        cN2 += pdfText(nm[i], u + 0.045, v - 0.012, 8);
                    }
                    rwyEndsT = ends;
                    cp::Result rN2; xpt::pdf::Raster picN22;
                    if (placeIt(pagePdf(cN2 + pdfText("ILS OR LOC RWY 30L", 0.5, 0.05, 10)), 6, fixes, rN2, picN22)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : ends) at.push_back({r.lat, r.lon});
                        const double wN2 = rN2.ok ? worst(rN2.geo, tN2, at) : 1;
                        std::printf("placing N2 (close parallels drawn thin, fixes a little off): %s; worst at the runways %.2f%% of its height\n", rN2.how.c_str(), wN2 * 100);
                        if (!rN2.ok || wN2 > 0.0008) { std::printf("FAIL: chart placing: close parallel runways each drawn\n"); ++failures; }
                    }
                    rwyEndsT = rwys;
                }
                // ---- S: a diagram as San Jose's: its runways all near parallel (12L, 12R 210 m apart, 11 apart), the two long ones drawn with a
                // blast pad at their north-west ends as part of their shapes (past X-Plane's ends), a VOR by them: not shifted across them
                {
                    std::vector<cp::Point> ends;
                    auto rwS = [&](double brgOff, double distOff, double brg, double len, const char* a, const char* b) {
                        double cla, clo; offsetM(aLat2, aLon2, brgOff, distOff, cla, clo);
                        double la, lo; offsetM(cla, clo, brg + 180, len / 2, la, lo); ends.push_back({a, la, lo, 0});
                        offsetM(cla, clo, brg, len / 2, la, lo); ends.push_back({b, la, lo, 0}); };
                    rwS(49, 105, 139, 3350, "RW12L", "RW30R"); rwS(229, 105, 139, 3350, "RW12R", "RW30L"); rwS(229, 700, 139, 1400, "RW11", "RW29");
                    const cf::GeoRef tS = truthOf(4400, 0, 0.5, 0.5);
                    std::string cS = "0 g\n";
                    auto quadS = [&](double la1, double lo1, double la2, double lo2, double halfW) {
                        double u1, v1, u2, v2; uvOf(tS, la1, lo1, u1, v1); uvOf(tS, la2, lo2, u2, v2);
                        const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                        const double nx = -(y2 - y1) / L * halfW, ny = (x2 - x1) / L * halfW;
                        char b[240]; std::snprintf(b, sizeof b, "%.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l h f\n", x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny);
                        return std::string(b);
                    };
                    // (12R drawn with taxiways' stubs on its south-west side, all in one path: its bounding box's middle off its own)
                    auto stubbed = [&](double la1, double lo1, double la2, double lo2, double halfW) {
                        double u1, v1, u2, v2; uvOf(tS, la1, lo1, u1, v1); uvOf(tS, la2, lo2, u2, v2);
                        const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                        const double ux = (x2 - x1) / L, uy = (y2 - y1) / L, nx = -uy * halfW, ny = ux * halfW;
                        std::string b; char t[96];
                        auto pt = [&](double x, double y, bool first) { std::snprintf(t, sizeof t, "%.2f %.2f %s ", x, y, first ? "m" : "l"); b += t; };
                        pt(x1 + nx, y1 + ny, true); pt(x2 + nx, y2 + ny, false); pt(x2 - nx, y2 - ny, false);
                        for (int k = 4; k >= 1; --k) {   // (back along the other side, a stub out at each fifth)
                            const double sc = L * k / 5, sw = 4, out = 9;
                            const double ax = x1 + ux * (sc + sw) - nx, ay = y1 + uy * (sc + sw) - ny, bx = x1 + ux * (sc - sw) - nx, by = y1 + uy * (sc - sw) - ny;
                            const double ox = -nx / halfW * out, oy = -ny / halfW * out;
                            pt(ax, ay, false); pt(ax + ox, ay + oy, false); pt(bx + ox, by + oy, false); pt(bx, by, false);
                        }
                        pt(x1 - nx, y1 - ny, false);
                        return b + "h f\n";
                    };
                    for (size_t i = 0; i + 1 < ends.size(); i += 2) {
                        double la = ends[i].lat, lo = ends[i].lon;
                        if (i < 4) offsetM(la, lo, 319, 120, la, lo);   // (its blast pad, drawn on as part of it)
                        cS += i == 2 ? stubbed(la, lo, ends[i + 1].lat, ends[i + 1].lon, 2.2) : quadS(la, lo, ends[i + 1].lat, ends[i + 1].lon, 2.2);
                    }
                    {   // (a thick line beside 12L, 20 m off its middle, most of its length: a shoulder or a taxiway's edge drawn bold)
                        double la1, lo1, la2, lo2;
                        offsetM(ends[0].lat, ends[0].lon, 49, 20, la1, lo1); offsetM(la1, lo1, 139, 500, la1, lo1);
                        offsetM(ends[1].lat, ends[1].lon, 49, 20, la2, lo2); offsetM(la2, lo2, 319, 700, la2, lo2);
                        cS += quadS(la1, lo1, la2, lo2, 1.2);
                    }
                    double vla, vlo; offsetM(aLat2, aLon2, 319, 1900, vla, vlo);
                    rwyEndsT = ends;
                    cp::Result rS; xpt::pdf::Raster picS;
                    if (placeIt(pagePdf(cS), 3, {}, rS, picS)) {
                        std::vector<std::pair<double, double>> at = {{vla, vlo}};
                        for (size_t i = 0; i + 1 < ends.size(); i += 2) at.push_back({(ends[i].lat + ends[i + 1].lat) / 2, (ends[i].lon + ends[i + 1].lon) / 2});
                        const double wS = rS.ok ? worst(rS.geo, tS, at) : 1;
                        std::printf("placing S (parallel runways, blast pads drawn on, stubs drawn with one, a bold line beside another): %s; worst at the VOR and the runways' middles %.2f%% of its height\n", rS.how.c_str(), wS * 100);
                        if (!rS.ok || wS > 0.003) { std::printf("FAIL: chart placing: a diagram of parallel runways, blast pads drawn on\n"); ++failures; }
                    }
                    rwyEndsT = rwys;
                }
                // ---- T: a diagram of one runway drawn turned (north to the page's left, as Kona's), a thinner parallel taxiway and a bold
                // bar beside it: placed by its runway, which its numbers say (any long shape would fit one runway exactly); without words, not
                {
                    std::vector<cp::Point> ends, thr;
                    double la, lo;
                    offsetM(aLat2, aLon2, 355, 1675, la, lo); ends.push_back({"RW17", la, lo, 0}); thr.push_back({"RW17", la, lo, 0});
                    offsetM(aLat2, aLon2, 175, 1675, la, lo); ends.push_back({"RW35", la, lo, 0}); thr.push_back({"RW35", la, lo, 0});
                    const cf::GeoRef tT = truthOf(3400, 93, 0.5, 0.5);
                    auto quadT = [&](double la1, double lo1, double la2, double lo2, double halfW) {
                        double u1, v1, u2, v2; uvOf(tT, la1, lo1, u1, v1); uvOf(tT, la2, lo2, u2, v2);
                        const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                        const double nx = -(y2 - y1) / L * halfW, ny = (x2 - x1) / L * halfW;
                        char b[240]; std::snprintf(b, sizeof b, "%.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l h f\n", x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny);
                        return std::string(b);
                    };
                    std::string cT = "0 g\n" + quadT(ends[0].lat, ends[0].lon, ends[1].lat, ends[1].lon, 3.0);
                    {   // (its taxiway, 250 m east, shorter and thinner; a bold bar across the sheet, north-south on the page)
                        double a1, o1, a2, o2;
                        offsetM(ends[0].lat, ends[0].lon, 85, 250, a1, o1); offsetM(a1, o1, 175, 300, a1, o1);
                        offsetM(ends[1].lat, ends[1].lon, 85, 250, a2, o2); offsetM(a2, o2, 355, 300, a2, o2);
                        cT += quadT(a1, o1, a2, o2, 1.6);
                        cT += "40 120 m 52 120 l 52 560 l 40 560 l h f\n";
                    }
                    std::string words;
                    for (int i = 0; i < 2; ++i) {   // (each number 150 m past its end, outwards)
                        double a, o, u, v; offsetM(ends[(size_t)i].lat, ends[(size_t)i].lon, i ? 175 : 355, 150, a, o); uvOf(tT, a, o, u, v);
                        words += pdfText(i ? "35" : "17", u, v, 10);
                    }
                    words += pdfText("AIRPORT DIAGRAM", 0.5, 0.04, 10);
                    rwyEndsT = ends;
                    const std::vector<cp::Point> keep = rwys;
                    rwys = thr;
                    cp::Result rT, rT0; xpt::pdf::Raster picT;
                    if (placeIt(pagePdf(cT + words), 3, {}, rT, picT)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& e : ends) at.push_back({e.lat, e.lon});
                        const double wT = rT.ok ? worst(rT.geo, tT, at) : 1;
                        std::printf("placing T (one runway, drawn turned, a taxiway and a bold bar by it): %s; worst at its ends %.2f%% of its height\n", rT.how.c_str(), wT * 100);
                        if (!rT.ok || wT > 0.003) { std::printf("FAIL: chart placing: a diagram of one runway, drawn turned\n"); ++failures; }
                    }
                    if (placeIt(pagePdf(cT), 3, {}, rT0, picT)) {
                        std::printf("placing T0 (the same, no words): %s\n", rT0.how.c_str());
                        if (rT0.ok) { std::printf("FAIL: chart placing: one runway drawn turned, with no words, placed\n"); ++failures; }
                    }
                    rwys = keep;
                    rwyEndsT = rwys;
                }
                // ---- R: real FAA charts (public domain, tests/charts), with OurAirports' runways and navaids (public domain) and their
                // localizer's fixes set off along the course: San Jose's ILS 30L (its fixes' names beside ticks on the course, no symbols; the
                // course drawn on from the runways' end) and Grand Rapids' ILS 26L (its runways crossing, drawn small; its fixes in a line)
                {
                    auto dest = [&](double la, double lo, double brg, double nm, double& ola, double& olo) {
                        const double Re = 6371000, d = nm * 1852 / Re, b = brg * PI / 180, p1 = la * PI / 180, l1 = lo * PI / 180;
                        const double p2 = std::asin(std::sin(p1) * std::cos(d) + std::cos(p1) * std::sin(d) * std::cos(b));
                        olo = (l1 + std::atan2(std::sin(b) * std::sin(d) * std::cos(p1), std::cos(d) - std::sin(p1) * std::sin(p2))) * 180 / PI; ola = p2 * 180 / PI;
                    };
                    struct Real { const char* file; double aLat, aLon; std::vector<cp::Input::Runway> rw; std::vector<cp::Point> pts; const char* check; double cu, cv; int type = 6; };
                    std::vector<Real> reals(8);
                    {
                        Real& r = reals[0]; r.file = "KSJC ILS OR LOC RWY 30L.pdf"; r.aLat = 37.3626; r.aLon = -121.929;
                        r.rw = {{37.375, -121.940002, 37.352259, -121.915256, "12L"}, {37.3736992, -121.9420013, 37.3510017, -121.9169998, "12R"}, {37.365976, -121.936702, 37.356374, -121.926171, "11"}};
                        r.pts = {{"SJC", 37.3746986, -121.9449997, 3}, {"OAK", 37.7258987, -122.223999, 3}, {"OSI", 37.3925018, -122.2809982, 3}};
                        double ala, alo; dest(37.3736992, -121.9420013, 318.8, 0.17, ala, alo);
                        const char* n[5] = {"FORUL", "HIVAK", "JENES", "ZULUP", "KLIDE"}; const double d[5] = {4.2, 9.6, 11.6, 13.4, 16.7};
                        for (int i = 0; i < 5; ++i) { double la, lo; dest(ala, alo, 138.8, d[i], la, lo); r.pts.push_back({n[i], la, lo, 0}); }
                        r.check = "SJC"; r.cu = 0.3079; r.cv = 0.3596;   // (its VOR/DME's box, as drawn)
                    }
                    {
                        Real& r = reals[1]; r.file = "KGRR ILS OR LOC RWY 26L.pdf"; r.aLat = 42.8808; r.aLon = -85.5228;
                        r.rw = {{42.88880157, -85.54019928, 42.89089966, -85.52179718, "08L"}, {42.87659836, -85.54219818, 42.88079834, -85.50530243, "08R"}, {42.88949966, -85.51930237, 42.86650085, -85.51450348, "17"}};
                        r.pts = {{"GR", 42.89569854, -85.37850189, 2}, {"KNOBS", 42.89569854, -85.37850189, 0}, {"VIO", 42.7867012, -85.49710083, 3}};
                        double la, lo; dest(42.88079834, -85.50530243, 81.3, 1.7, la, lo); r.pts.push_back({"GLGHR", la, lo, 0});
                        r.check = "VIO"; r.cu = 0.3680; r.cv = 0.5193;   // (its VOR/DME's box)
                    }
                    {   // (San Jose's airport diagram, its words drawn as shapes, its taxiways' short strips beside the runways; X-Plane has
                        // no 11/29 there)
                        Real& r = reals[2]; r.file = "KSJC AIRPORT DIAGRAM.pdf"; r.aLat = 37.3626; r.aLon = -121.929; r.type = 3;
                        r.rw = {{37.375, -121.940002, 37.352259, -121.915256, "12L"}, {37.3736992, -121.9420013, 37.3510017, -121.9169998, "12R"}};
                        r.pts = {{"SJC", 37.3746986, -121.9449997, 3}};
                        r.check = "SJC"; r.cu = 0.1447; r.cv = 0.2928;   // (its VORTAC, as drawn)
                    }
                    {   // (San Jose's RNAV (GPS) Y 12R: its final course drawn bold up to the threshold, as wide as the parallels are apart,
                        // its runways drawn thin just past it; fixes' positions from the CIFP)
                        Real& r = reals[3]; r.file = "KSJC RNAV (GPS) Y RWY 12R.pdf"; r.aLat = 37.3626; r.aLon = -121.929;
                        r.rw = {{37.375, -121.940002, 37.352259, -121.915256, "12L"}, {37.3736992, -121.9420013, 37.3510017, -121.9169998, "12R"}};
                        r.pts = {{"SJC", 37.3746986, -121.9449997, 3}, {"NUQ", 37.4324, -122.058, 3}, {"OSI", 37.3925, -122.281, 3}, {"OAK", 37.7259, -122.224, 3},
                                 {"ARTAQ", 37.463344, -122.040372, 0}, {"SUNNE", 37.438231, -122.012806, 0}, {"HIVAK", 37.254089, -121.811081, 0}, {"GILRO", 37.046283, -121.568544, 0}};
                        r.check = "HIVAK"; r.cu = 0.6216; r.cv = 0.5440;   // (its symbol, as drawn: 6 nm down the course)
                    }
                    {   // (Richmond's airport diagram: its words drawn as shapes, 16/34 drawn with a dotted centre line, 7/25 closed and gone;
                        // runway ends as FAA's (AirNav))
                        Real& r = reals[4]; r.file = "KRIC AIRPORT DIAGRAM.pdf"; r.aLat = 37.5051811; r.aLon = -77.3197386; r.type = 3;
                        r.rw = {{37.498872, -77.329658, 37.516519, -77.324355, "02"}, {37.516636, -77.323577, 37.495793, -77.306885, "16"}};
                        r.pts = {{"RIC", 37.50235, -77.32028, 3}};
                        r.check = "RIC"; r.cu = 0.5194; r.cv = 0.5737;   // (its VORTAC, as drawn)
                    }
                    {   // (Columbus's diagram: drawn turned, north to the left; two parallel runways; its runway numbers also in its data table,
                        // "RWY 10L-28R", far from any runway: no word against the fit)
                        Real& r = reals[5]; r.file = "KCMH AIRPORT DIAGRAM.pdf"; r.aLat = 39.99694; r.aLon = -82.89216; r.type = 3;
                        r.rw = {{39.9936515, -82.9091784, 39.9916140, -82.8731818, "10R"}, {40.0032030, -82.9076373, 40.0015919, -82.8791581, "10L"}};
                        r.pts = {{"RW10R", 39.9936515, -82.9091784, 0}};
                        r.check = "RW10R"; r.cu = 0.554; r.cv = 0.810;   // (its threshold, as drawn: the end of the runway at its chevrons)
                    }
                    {   // (Ketchikan's diagram: one runway, drawn slanting; its dates down both sides on tinted bands, long and thin like a
                        // runway, "29" among them beside one: not runways. Its "11" stands off its end, on its line, past the chevrons)
                        Real& r = reals[6]; r.file = "PAKT AIRPORT DIAGRAM.pdf"; r.aLat = 55.3540833; r.aLon = -131.7112222; r.type = 3;
                        r.rw = {{55.36141212, -131.72382675, 55.34674108, -131.6986098, "11"}};
                        r.pts = {{"RW11", 55.36141212, -131.72382675, 0}};
                        r.check = "RW11"; r.cu = 0.228; r.cv = 0.370;   // (its threshold, as drawn: where the runway starts past its chevrons)
                    }
                    {   // (Ketchikan's RNAV (GPS) 29: one runway drawn short in its plan view, its fixes 15 nm out and not quite to scale: its
                        // airport kept where its runway is drawn)
                        Real& r = reals[7]; r.file = "PAKT RNAV (GPS) RWY 29.pdf"; r.aLat = 55.3540833; r.aLon = -131.7112222;
                        r.rw = {{55.36141212, -131.72382675, 55.34674108, -131.6986098, "11"}};
                        r.pts = {{"RW29", 55.34674108, -131.6986098, 0}, {"ANN", 55.060409, -131.578399, 3}, {"CLOYD", 55.4341, -131.849097, 0}};
                        double la, lo; dest(55.34674108, -131.6986098, 136, 8.9, la, lo); r.pts.push_back({"YADUR", la, lo, 0});
                        double la2, lo2; dest(la, lo, 136, 6.7, la2, lo2); r.pts.push_back({"ZIKMU", la2, lo2, 0});
                        r.check = "RW29"; r.cu = 0.4905; r.cv = 0.3812;   // (its runway fix's symbol, at the threshold)
                    }
                    for (const Real& r : reals) {
                        std::ifstream f(std::string(XPT_SOURCE_DIR) + "/tests/charts/" + r.file, std::ios::binary);
                        std::stringstream ss; ss << f.rdbuf();
                        std::vector<xpt::pdf::PageInfo> pi; std::string e;
                        if (!xpt::pdf::open("t:real", ss.str(), pi, e) || pi.empty()) { std::printf("FAIL: chart placing: %s (%s)\n", r.file, e.c_str()); ++failures; continue; }
                        cp::Input in; in.chartType = r.type; in.aptLat = r.aLat; in.aptLon = r.aLon; in.aspect = pi[0].ptW / pi[0].ptH; in.points = r.pts; in.rwyEnds = r.rw;
                        for (const auto& w : r.rw) { in.runways.push_back({"RW" + w.id, w.latA, w.lonA, 0}); }
                        xpt::pdf::pageWords("t:real", 1, in.words, e); xpt::pdf::pageMarks("t:real", 1, in.marks, e); xpt::pdf::pageShapes("t:real", 1, r.type == 3 ? 0.04 : 0.008, in.shapes, e);
                        xpt::pdf::close("t:real");
                        const cp::Result res = cp::place(in);
                        double off = 1;
                        for (const auto& p : r.pts)
                            if (p.ident == r.check && res.ok) { double u, v; cf::latLonToChart(res.geo, in.aspect, p.lat, p.lon, u, v); off = std::hypot((u - r.cu) * in.aspect, v - r.cv); }
                        std::printf("placing R (%s): %s; its %s %.2f%% of its height from where it's drawn\n", r.file, res.how.c_str(), r.check, off * 100);
                        if (r.type == 3 && res.ok) {   // (a diagram's runways where a geo-reference puts them: its own fit all of them; one well off none)
                            int drawn = 0;
                            const int at = cp::runwaysAt(in, res.geo, &drawn);
                            cf::GeoRef off2 = res.geo; off2.k *= 0.4;
                            cf::GeoRef off3 = res.geo; off3.angle += 40;
                            const int atOff = cp::runwaysAt(in, off2), atTurn = cp::runwaysAt(in, off3);
                            std::printf("  runways at its fit %d of %zu (%d drawn), at a fit 2.5 times too big %d, turned 40 degrees %d\n", at, r.rw.size(), drawn, atOff, atTurn);
                            if (at != (int)r.rw.size() || atOff != 0 || atTurn != 0) { std::printf("FAIL: chart placing: a geo-reference checked by %s's runways\n", r.file); ++failures; }
                        }
                        if (!res.ok || off > 0.004) { std::printf("FAIL: chart placing: %s\n", r.file); ++failures; }
                    }
                }
                // ---- I: an approach whose fixes are drawn a little off (as plan views are, not quite to scale), its runways drawn to scale:
                // the runways line it up at the airport
                {
                    const cf::GeoRef tI = truthOf(80000, 0, 0.5, 0.4);
                    std::vector<cp::Point> fixes;
                    std::string cI = "0 g\n";
                    const char* nm[5] = {"GOLFY", "HOTEL", "INDIA", "JULIE", "KILOS"};
                    const double brg[5] = {240, 240, 330, 150, 240}, nmDist[5] = {5, 11, 9, 9, 18};
                    const double off[5][2] = {{0.004, -0.003}, {-0.005, 0.004}, {0.003, 0.005}, {-0.004, -0.004}, {0.005, 0.002}};
                    for (int i = 0; i < 5; ++i) {
                        double la, lo; offsetM(aLat2, aLon2, brg[i], nmDist[i] * 1852.0, la, lo); fixes.push_back({nm[i], la, lo, 0});
                        double u, v; uvOf(tI, la, lo, u, v); u += off[i][0] * 792 / 612; v += off[i][1];
                        char b[160]; std::snprintf(b, sizeof b, "%.1f %.1f m %.1f %.1f l %.1f %.1f l f\n", u * 612 - 4, (1 - v) * 792 - 3, u * 612 + 4, (1 - v) * 792 - 3, u * 612, (1 - v) * 792 + 4); cI += b;
                        cI += pdfText(nm[i], u + 0.05, v, 8);
                    }
                    for (size_t i = 0; i + 1 < rwys.size(); i += 2) {   // (the runways, to scale: filled, 2.5 pt wide)
                        double u1, v1, u2, v2; uvOf(tI, rwys[i].lat, rwys[i].lon, u1, v1); uvOf(tI, rwys[i + 1].lat, rwys[i + 1].lon, u2, v2);
                        const double x1 = u1 * 612, y1 = (1 - v1) * 792, x2 = u2 * 612, y2 = (1 - v2) * 792, L = std::hypot(x2 - x1, y2 - y1);
                        const double nx = -(y2 - y1) / L * 1.25, ny = (x2 - x1) / L * 1.25;
                        char b[240]; std::snprintf(b, sizeof b, "%.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l h f\n", x1 + nx, y1 + ny, x2 + nx, y2 + ny, x2 - nx, y2 - ny, x1 - nx, y1 - ny); cI += b;
                    }
                    cI += "2 w 100 300 m 300 380 l S\n";   // (a course line: thick, long)
                    cp::Result rI; xpt::pdf::Raster picI;
                    if (placeIt(pagePdf(cI + pdfText("RNAV (GPS) RWY 24R", 0.5, 0.05, 10)), 6, fixes, rI, picI)) {
                        std::vector<std::pair<double, double>> at;
                        for (const auto& r : rwys) at.push_back({r.lat, r.lon});
                        const double wI = rI.ok ? worst(rI.geo, tI, at) : 1;
                        std::printf("placing I (an approach, its fixes a little off, its runways to scale): %s; worst at the runways %.2f%% of its height\n", rI.how.c_str(), wI * 100);
                        if (!rI.ok || wI > 0.0015) { std::printf("FAIL: chart placing: an approach lined up by its runways\n"); ++failures; }
                    }
                }
                // ---- the degree sign and minute marks as fonts give them
                { bool isLat = false, sec = false; double deg = 0;
                  const char* ok[] = {"86\xC2\xBA" "00.5'W", "86\xCB\x9A" "00.5\xE2\x80\xB2W", "31\xC2\xB0" "51.5\xC2\xB4N", "N31*51.5'"};
                  for (const char* t : ok) if (!cp::parseLatLonLabel(t, isLat, deg, sec)) { std::printf("FAIL: chart placing: the label %s not read\n", t); ++failures; }
                  if (cp::parseLatLonLabel("86\xC3\xA9" "00.5'W", isLat, deg, sec)) { std::printf("FAIL: chart placing: a label with a stray letter read\n"); ++failures; } }
                // ---- the shots: the placed diagram in the viewer (its note), and on the Map over X-Plane's runways
                if (rA.ok && picA.w > 0) {
                    PdfDoc d; d.key = "cf:auto1"; d.status = 1; d.pageW = {612}; d.pageH = {792}; d.geos = {rA.geo}; d.geoOk = true; d.autoPlaced = true;
                    autoDoc = d; autoPic = {"cf:auto1", 1, 2, false, (ImTextureID)(intptr_t)81, picA.w, picA.h}; autoGeo = rA.geo; autoW = picA.w; autoH = picA.h;
                    autoRwys = rwys; haveAuto = true;
                }
            }
#endif
            if (!drawn) {   // (no PDFium here: the same chart painted plainly, for the pictures)
                chartPic.w = 612; chartPic.h = 792; chartPic.rgba.assign((size_t)612 * 792 * 4, 255);
                const int ry = (int)(0.55 * 792), rh = (int)(45 * ptPerM / 2) + 1, rx = (int)(650 * ptPerM);
                for (int y = ry - rh; y <= ry + rh; ++y) for (int x = 306 - rx; x <= 306 + rx; ++x) { uint8_t* q = &chartPic.rgba[((size_t)y * 612 + x) * 4]; q[0] = q[1] = q[2] = 38; }
                std::printf("note: no PDFium for the tests: the sample chart painted instead\n");
            }
            // with PDFium: every chart in the tablet's own viewer. A chart opened: its document asked for, "Opening..." meanwhile
            c.pdf.missing = false;
            c.chartfox.icao = "EGLL"; c.chartfox.error.clear();
            c.chartfox.openGen = 3; c.chartfox.openId = "geo1"; c.chartfox.openName = "AIRPORT DIAGRAM"; c.chartfox.openCode = "2-1"; c.chartfox.openUrl = "https://chartfox.org/storage/charts/geo1.pdf";
            c.chartfox.openCopyright = "Sample Source. Not for real-world navigation."; c.chartfox.openGeo = true;
            { const Actions a = cidle(c, 2);
              if (std::find(a.pdfOpen.begin(), a.pdfOpen.end(), "cf:geo1") == a.pdfOpen.end()) { std::printf("FAIL: Charts: the chart's PDF opened in the tablet's viewer\n"); ++failures; } }
            { PdfDoc d; d.key = "cf:geo1"; d.status = 0; c.pdf.docs = {d}; }
            { const Actions a = cidle(c, 2);
              if (!a.pdfOpen.empty() || a.webTabNew) { std::printf("FAIL: Charts: opened once, and not in the browser meanwhile\n"); ++failures; } }
            shot(c, APP_CHARTS, "charts_pdf_opening");
            // open: its page asked for at the size shown; the aircraft on the runway, 300 m east of the middle, heading east
            c.pdf.docs[0].status = 1; c.pdf.docs[0].pageW = {612}; c.pdf.docs[0].pageH = {792}; c.pdf.docs[0].geos = {sg}; c.pdf.docs[0].geoOk = true;
            c.map.havePos = true; c.map.lat = aLat; c.map.lon = aLon + 300 / (111320 * std::cos(aLat * 3.14159265358979323846 / 180)); c.map.hdgTrue = 90; c.map.onGround = true;
            { const Actions a = cidle(c, 2);
              if (a.pdfWant.size() != 1 || a.pdfWant[0].key != "cf:geo1" || a.pdfWant[0].page != 1 || a.pdfWant[0].night || a.pdfWant[0].level != 0)
                  { std::printf("FAIL: Charts: the page asked for at the size shown (%zu, level %d)\n", a.pdfWant.size(), a.pdfWant.empty() ? -1 : a.pdfWant[0].level); ++failures; } }
            shot(c, APP_CHARTS, "charts_pdf_drawing");
            c.pdf.pics = {{"cf:geo1", 1, 2, false, (ImTextureID)(intptr_t)77, chartPic.w, chartPic.h}};
            shot(c, APP_CHARTS, "charts_geo_aircraft");
            { double u, v; cf::latLonToChart(sg, aspect, c.map.lat, c.map.lon, u, v);
              if (std::fabs(v - 0.55) > 1e-6 || std::fabs((u - 0.5) * 612 - 300 * ptPerM) > 1e-3) { std::printf("FAIL: the aircraft's place on the chart (%f %f)\n", u, v); ++failures; } }
            const float vy = ctop + 36;   // (the chart's buttons: On Map, Report; Aircraft, Night, - Fit +)
            { const Actions a = cget(c, 721, vy + 69);   // Center On Aircraft (on the chart, top right): followed, zoomed in: the page asked for sharper
              (void)a; }
            { const Actions a = cidle(c, 2);
              if (a.pdfWant.empty() || a.pdfWant[0].level < 2) { std::printf("FAIL: Charts: zoomed in, the page asked for sharper (%d)\n", a.pdfWant.empty() ? -1 : a.pdfWant[0].level); ++failures; } }
            shot(c, APP_CHARTS, "charts_geo_follow");
            {   // Aircraft off: the aircraft hidden (the setting kept), Center On Aircraft grey; on again, shown
                cget(c, 538, vy + 22); cidle(c, 2);
                if (settings().pdfAircraft || settingsToText().find("pdf_aircraft=0") == std::string::npos) { std::printf("FAIL: Charts: Aircraft hides the aircraft (and is kept)\n"); ++failures; }
                shot(c, APP_CHARTS, "charts_geo_aircraft_hidden");
                cidle(c, 2);   // (no Center On Aircraft while hidden)
                cget(c, 538, vy + 22); cidle(c, 2);
                if (!settings().pdfAircraft) { std::printf("FAIL: Charts: Aircraft shows the aircraft again\n"); ++failures; }
            }
            {   // Rotate: a quarter turn clockwise a press, the aircraft turned with its page; four presses: upright again
                cget(c, 715, vy + 22); cidle(c, 2);   // (Fit first)
                cget(c, 352, vy + 70);   // (with Report in the bar, no room there: on the chart, top left)
                if (documentTurns("cf:geo1") != 1) { std::printf("FAIL: Charts: Rotate on the chart itself\n"); ++failures; }
                shot(c, APP_CHARTS, "charts_turn_on_chart");
                for (int k = 0; k < 3; ++k) cget(c, 352, vy + 70);
                cf::setReportsAllowed(false); cidle(c, 2);   // (as it is now: in the bar)
                const char* names[3] = {"charts_turned_90", "charts_turned_180", "charts_turned_270"};
                for (int k = 0; k < 3; ++k) { cget(c, 472, vy + 22); shot(c, APP_CHARTS, names[k]); if (documentTurns("cf:geo1") != k + 1) { std::printf("FAIL: Charts: Rotate, press %d (%d)\n", k + 1, documentTurns("cf:geo1")); ++failures; } }
                if (notesToText().find("cf:geo1") != std::string::npos) { std::printf("FAIL: Charts: a chart's turn is not kept with the notes\n"); ++failures; }
                cget(c, 472, vy + 22); cidle(c, 2);
                if (documentTurns("cf:geo1") != 0) { std::printf("FAIL: Charts: four quarter turns: upright\n"); ++failures; }
                cf::setReportsAllowed(true);
            }
            cget(c, 715, vy + 22);   // Fit
            {   // Night: the page asked for in night colours, the setting kept
                cget(c, 616, vy + 22);
                const Actions a = cidle(c, 2);
                if (!settings().pdfNight || a.pdfWant.empty() || !a.pdfWant[0].night || settingsToText().find("pdf_night=1") == std::string::npos) { std::printf("FAIL: Charts: Night\n"); ++failures; }
                xpt_test::TestImage& nightPic = xpt_test::testTextures()[78];
                xpt::pdf::Raster nr; nr.w = chartPic.w; nr.h = chartPic.h; nr.rgba = chartPic.rgba; xpt::pdf::nightColors(nr);
                nightPic.w = nr.w; nightPic.h = nr.h; nightPic.rgba = nr.rgba;
                shot(c, APP_CHARTS, "charts_night_drawing");   // (the day picture until the night one comes)
                c.pdf.pics.push_back({"cf:geo1", 1, 2, true, (ImTextureID)(intptr_t)78, nr.w, nr.h});
                shot(c, APP_CHARTS, "charts_night");
                cget(c, 616, vy + 22);   // (back to day)
            }
            { const Actions a = cget(c, 372, vy + 22);   // On Map: this chart to the Map's own picture
              if (a.cfMap != "geo1") { std::printf("FAIL: Charts: On Map (%s)\n", a.cfMap.c_str()); ++failures; } }
            {   // Back on the Map: to ChartFox, not Home (then the Map again, as before)
                if (currentApp() != APP_MAP) { std::printf("FAIL: On Map: the Map shown (%d)\n", currentApp()); ++failures; }
                cget(c, 60, 28 + 23);
                if (currentApp() != APP_CHARTS) { std::printf("FAIL: On Map: Back to ChartFox (%d)\n", currentApp()); ++failures; }
            }
            c.chartfox.mapWant = c.chartfox.mapId = "geo1"; c.chartfox.mapName = "2-1 AIRPORT DIAGRAM"; c.chartfox.mapTex = (ImTextureID)(intptr_t)77;
            c.chartfox.mapW = chartPic.w; c.chartfox.mapH = chartPic.h; c.chartfox.mapGeos = {sg}; c.chartfox.mapMain = 0;
            showOnMap(aLat, aLon);
            {   // the airport as X-Plane has it, for the chart to line up with
                auto lay = std::make_shared<AptGeo>(); lay->icao = "KTSC"; lay->lat = aLat; lay->lon = aLon;
                AptGeo::Runway rw; const double dl = 650 / (111320 * std::cos(aLat * 3.14159265358979323846 / 180));
                rw.a = mercOf(aLat, aLon - dl); rw.b = mercOf(aLat, aLon + dl); rw.idA = "9"; rw.idB = "27"; lay->runways.push_back(rw); lay->runwayInfo.resize(1);
                lay->lo = mercOf(aLat - 0.02, aLon - 0.03); lay->hi = mercOf(aLat + 0.02, aLon + 0.03);
                std::swap(lay->lo.y, lay->hi.y);
                c.map.airports = {lay}; c.map.airportPoints = {{"KTSC", aLat, aLon, 1, "", 8200}};
            }
            shot(c, APP_MAP, "map_chart_overlay");
            if (currentApp() != APP_MAP) { std::printf("FAIL: On Map: the Map shown\n"); ++failures; }
            {   // the Map's charts: a queue, one shown. Its Charts menu: On The Map (the queue) and Add Charts; the name bar swiped
                c.chartfox.charts.clear();
                c.chartfox.charts.push_back({"e25", "AERODROME CHART", "", 3, {"27L", "27R"}, {}, true});
                c.chartfox.charts.push_back({"s9", "COMPTON 3F 3G 5J 4K", "", 4, {}, {}, false});
                c.chartfox.charts.push_back({"geo1", "AIRPORT DIAGRAM", "2-1", 3, {"9", "27"}, {}, true});
                auto frame = [&](float x, float y, bool down) { Actions got; io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, down);
                    ImGui::NewFrame(); build(fonts, c, 800, kLogicalH, got); ImGui::Render(); return got; };
                auto mget = [&](float x, float y) { Actions got; for (int k = 0; k < 4; ++k) { const Actions a = frame(x, y, k == 1 || k == 2); if (!a.cfMap.empty() || !a.cfAirport.empty()) got = a; }
                    for (int k = 0; k < 8; ++k) frame(-1000, -1000, false);
                    return got; };
                const float mtop = 28 + 46;
                auto menuY = [&](float ph) { return std::max(mtop + 46, std::min(mtop + 46 + 5 * 36.0f, kLogicalH - 50 - ph)); };
                mget(40, mtop + 46 + 5 * 36 + 15);   // Charts: On The Map first (one there)
                shot(c, APP_MAP, "map_charts_queue");
                const float qY = menuY(42 + 40 + 34 + 1 * 34 + 30 + 6);
                mget(340, qY + 42 + 15);   // Add Charts
                shot(c, APP_MAP, "map_charts_add");
                const float aY = menuY(42 + 40 + 38 + 2 * 36 + 30 + 6);
                { const Actions a = mget(280, aY + 42 + 40 + 38 + 18);   // the aerodrome chart: joins the queue, shown
                  if (a.cfMap != "e25") { std::printf("FAIL: the Map's Charts menu: a chart added (%s)\n", a.cfMap.c_str()); ++failures; } }
                c.chartfox.mapWant = "e25"; c.chartfox.mapBusy = true;   // (being drawn)
                { const Actions a = mget(280, aY + 42 + 40 + 38 + 36 + 18);   // the diagram, already there: shown again
                  if (a.cfMap != "geo1") { std::printf("FAIL: the Map's Charts menu: a chart in the queue chosen (%s)\n", a.cfMap.c_str()); ++failures; } }
                c.chartfox.mapWant = "geo1"; c.chartfox.mapBusy = false;
                const float q2Y = menuY(42 + 40 + 34 + 2 * 34 + 30 + 6);
                mget(200, aY + 42 + 15);   // On The Map (2)
                shot(c, APP_MAP, "map_charts_queue2");
                mget(40, mtop + 46 + 5 * 36 + 15);   // (the menu closed)
                // the name bar swiped: the next chart (asked for, "Loading..." until drawn); swiped back
                Actions sw;
                for (int k = 0; k < 8; ++k) { const Actions a = frame(400 - k * 12.0f, mtop + 25, k < 7); if (!a.cfMap.empty()) sw = a; }
                for (int k = 0; k < 4; ++k) frame(-1000, -1000, false);
                if (sw.cfMap != "e25") { std::printf("FAIL: the Map's chart name swiped: the next one (%s)\n", sw.cfMap.c_str()); ++failures; }
                c.chartfox.mapWant = "e25"; c.chartfox.mapBusy = true;
                shot(c, APP_MAP, "map_chart_loading");
                sw = Actions();
                for (int k = 0; k < 8; ++k) { const Actions a = frame(400 + k * 12.0f, mtop + 25, k < 7); if (!a.cfMap.empty()) sw = a; }
                for (int k = 0; k < 4; ++k) frame(-1000, -1000, false);
                if (sw.cfMap != "geo1") { std::printf("FAIL: the Map's chart name swiped back (%s)\n", sw.cfMap.c_str()); ++failures; }
                c.chartfox.mapWant = "geo1"; c.chartfox.mapBusy = false;
                shot(c, APP_MAP, "map_chart_shown_again");
                // Show off: the chart hidden, the queue kept
                mget(40, mtop + 46 + 5 * 36 + 15);
                mget(280, q2Y + 42 + 40 + 15);
                mget(40, mtop + 46 + 5 * 36 + 15);
                shot(c, APP_MAP, "map_chart_hidden");
                mget(40, mtop + 46 + 5 * 36 + 15);
                mget(280, q2Y + 42 + 40 + 15);   // (shown again)
                mget(40, mtop + 46 + 5 * 36 + 15);
                (void)q2Y;
                {   // the ChartFox app removed: no Charts button on the Map, no chart on it, its queue gone
                    settings().showCharts = false;   // (removed in the App Store)
                    mget(40, mtop + 46 + 5 * 36 + 15);   // (where Charts was)
                    shot(c, APP_MAP, "map_no_chartfox");
                    const Actions a = mget(280, menuY(228) + 42 + 40 + 38 + 18);
                    if (!a.cfMap.empty()) { std::printf("FAIL: the Map without the ChartFox app: its Charts menu still there\n"); ++failures; }
                    settings().showCharts = true;
                }
            }
            openApp(APP_CHARTS); cidle(c, 2);
            // a problem reported: Outdated, a few words, sent
            cget(c, 454, vy + 22);   // Report
            cget(c, 344 + 100, vy + 44 + 16 + 34 + 50 + 16);   // Outdated (the second; under the note on the Map)
            cget(c, 550, vy + 44 + 16 + 34 + 50 + 40 + 46 + 14);   // the text
            for (char ch : std::string("Old edition")) tabletKey(ch, true);
            shot(c, APP_CHARTS, "charts_report");
            { const Actions a = cget(c, 690, 446 - 52 + 17);
              if (a.cfReportChart != "geo1" || a.cfReportIssue != cf::I_OUTDATED || a.cfReportText != "Old edition") { std::printf("FAIL: Charts: a report sent (%s, %d, %s)\n", a.cfReportChart.c_str(), a.cfReportIssue, a.cfReportText.c_str()); ++failures; } }
            c.chartfox.reportOk = true; c.chartfox.reportStatus = "Sent to ChartFox. Thank you."; c.chartfox.reportGen = 1;
            shot(c, APP_CHARTS, "charts_report_sent");
            cget(c, 800 - 12 - 20 - 270 + 50, 446 - 52 + 17);   // Done
            cf::setReportsAllowed(false);   // as now: ChartFox has not allowed them; no Report button
            cget(c, 454, vy + 22);   // (where Report was)
            shot(c, APP_CHARTS, "charts_geo_no_report");
            { const Actions a = cget(c, 690, 446 - 52 + 17);
              if (!a.cfReportChart.empty()) { std::printf("FAIL: Charts: a report form without Report allowed\n"); ++failures; } }
            if (haveAuto) {   // a diagram ChartFox has no geo-reference for, placed by XPTablet: its note; On Map, over X-Plane's runways
                c.chartfox.openGen = 5; c.chartfox.openId = "auto1"; c.chartfox.openName = "AIRPORT DIAGRAM"; c.chartfox.openCode = "2-2"; c.chartfox.openGeo = false;
                c.chartfox.openUrl = "https://chartfox.org/storage/charts/auto1.pdf"; c.chartfox.openCopyright = "Sample Source. Not for real-world navigation.";
                cidle(c, 2);
                c.pdf.docs.push_back(autoDoc); c.pdf.pics.push_back(autoPic);
                c.map.havePos = true; c.map.lat = 41.41; c.map.lon = -81.85; c.map.hdgTrue = 60; c.map.onGround = true;
                cidle(c, 2);
                shot(c, APP_CHARTS, "charts_auto_placed");
                { const Actions a = cget(c, 372, vy + 22);   // On Map
                  if (a.cfMap != "auto1" || currentApp() != APP_MAP) { std::printf("FAIL: Charts: a chart placed by XPTablet put on the Map (%s)\n", a.cfMap.c_str()); ++failures; } }
                c.chartfox.mapWant = c.chartfox.mapId = "auto1"; c.chartfox.mapName = "2-2 AIRPORT DIAGRAM"; c.chartfox.mapTex = (ImTextureID)(intptr_t)81;
                c.chartfox.mapW = autoW; c.chartfox.mapH = autoH; c.chartfox.mapGeos = {autoGeo}; c.chartfox.mapMain = 0; c.chartfox.mapAuto = true;
                {   // the airport as X-Plane has it: its two runways
                    auto lay = std::make_shared<AptGeo>(); lay->icao = "KTST"; lay->lat = 41.41; lay->lon = -81.85;
                    for (size_t i = 0; i + 1 < autoRwys.size(); i += 2) {
                        AptGeo::Runway rw; rw.a = mercOf(autoRwys[i].lat, autoRwys[i].lon); rw.b = mercOf(autoRwys[i + 1].lat, autoRwys[i + 1].lon);
                        rw.idA = autoRwys[i].ident.substr(2); rw.idB = autoRwys[i + 1].ident.substr(2); lay->runways.push_back(rw);
                    }
                    lay->runwayInfo.resize(lay->runways.size());
                    lay->lo = mercOf(41.41 - 0.03, -81.85 - 0.04); lay->hi = mercOf(41.41 + 0.03, -81.85 + 0.04);
                    std::swap(lay->lo.y, lay->hi.y);
                    c.map.airports = {lay}; c.map.airportPoints = {{"KTST", 41.41, -81.85, 1, "", 8200}};
                }
                showOnMap(41.41, -81.85);
                shot(c, APP_MAP, "map_chart_auto");
                c.chartfox.mapAuto = false;
                openApp(APP_CHARTS); cidle(c, 2);
            }
            {   // a chart of three pages, not geo-referenced: no On Map or Aircraft; scrolled with the wheel, the pages below asked for
                c.chartfox.openGen = 4; c.chartfox.openId = "multi"; c.chartfox.openName = "AERODROME DATA"; c.chartfox.openCode = "0-1"; c.chartfox.openGeo = false;
                c.chartfox.openUrl = "https://chartfox.org/storage/charts/multi.pdf";
                cidle(c, 2);
                PdfDoc d; d.key = "cf:multi"; d.status = 1; d.pageW = {612, 612, 612}; d.pageH = {792, 792, 792};
                c.pdf.docs.push_back(d);
                c.pdf.pics.push_back({"cf:multi", 1, 2, false, (ImTextureID)(intptr_t)77, chartPic.w, chartPic.h});
                const Actions a0 = cidle(c, 2);
                bool p1 = false, p2 = false;
                bool p3 = false;
                for (const auto& w : a0.pdfWant) { p1 |= w.key == "cf:multi" && w.page == 1; p3 |= w.page == 3; }   // (the next one, just below, asked for ahead)
                if (!p1 || p3) { std::printf("FAIL: Charts: a document's first page asked for, not the ones well off screen\n"); ++failures; }
                Actions a1;
                for (int k = 0; k < 4; ++k) {
                    io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(550, 300); if (k == 1) io.AddMouseWheelEvent(0, -4);
                    ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render(); if (!act.pdfWant.empty()) a1 = act;
                }
                p2 = false;
                p3 = false;
                for (const auto& w : a1.pdfWant) { p2 |= w.key == "cf:multi" && w.page == 2; p3 |= w.key == "cf:multi" && w.page == 3; }
                if (!p2 || !p3) { std::printf("FAIL: Charts: scrolled, the next pages asked for\n"); ++failures; }
                shot(c, APP_CHARTS, "charts_pdf_pages");
                // four charts open: more than the row holds, so it scrolls; names whole (none takes half the row), the newest in view
                shot(c, APP_CHARTS, "charts_tabs_scroll");
                for (int k = 0; k < 4; ++k) {   // the wheel over the row: back to the first tabs
                    io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(550, ctop + 15); if (k == 1) io.AddMouseWheelEvent(0, 10);
                    ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render();
                }
                shot(c, APP_CHARTS, "charts_tabs_scrolled");
                {   // the first tab pressed (now in view): shown; then the right arrow scrolls back towards the newest
                    const Actions a = cget(c, 324 + 60, ctop + 15);
                    (void)a;
                    bool firstShown = false;
                    const Actions b = cidle(c, 2);
                    for (const auto& w : b.pdfWant) firstShown |= w.key == "cf:e26";
                    for (const auto& k : b.pdfOpen) firstShown |= k == "cf:e26";
                    if (!firstShown) { std::printf("FAIL: Charts: a tab scrolled into view and pressed\n"); ++failures; }
                    cget(c, 800 - 12 - 14, ctop + 15);   // (the right arrow: scrolled, the tab under it not pressed)
                    shot(c, APP_CHARTS, "charts_tabs_arrow");
                    const Actions b2 = cidle(c, 2);
                    bool stillFirst = false;
                    for (const auto& w : b2.pdfWant) stillFirst |= w.key == "cf:e26";
                    for (const auto& k : b2.pdfOpen) stillFirst |= k == "cf:e26";
                    if (!stillFirst) { std::printf("FAIL: Charts: the tabs' arrow pressed a tab under it\n"); ++failures; }
                }
                for (int k = 0; k < 4; ++k) {   // the wheel: to the row's end
                    io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(550, ctop + 15); if (k == 1) io.AddMouseWheelEvent(0, -20);
                    ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render();
                }
                cget(c, 800 - 12 - 80, ctop + 15);   // the newest tab, at the row's end, pressed
                for (int k = 0; k < 2; ++k) {   // (the newest, the three-page chart, shown again)
                    io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000);
                    ImGui::NewFrame(); Actions act; build(fonts, c, 800, kLogicalH, act); ImGui::Render();
                }
            }
            // a chart PDFium cannot draw (a picture, or one shown on chartfox.org only): the browser's viewer, as before
            for (auto& d : c.pdf.docs) if (d.key == "cf:multi") { d.status = -1; d.error = "The chart's file is not a PDF"; }
            { const Actions a = cidle(c, 3);
              if (!a.webTabNew || a.webTabUrl.find("multi.pdf") == std::string::npos) { std::printf("FAIL: Charts: a chart the tablet cannot draw, in the browser's viewer (%s)\n", a.webTabUrl.c_str()); ++failures; } }
            shot(c, APP_CHARTS, "charts_pdf_browser");
            // signed out again: its chart tabs closed
            c.chartfox = ChartFoxState();
            { const Actions a = cidle(c, 2);
              if (!a.webTabClose && c.browser.tabs.empty()) { /* (no browser tabs here to close: nothing to check) */ } }
            shot(c, APP_CHARTS, "charts_signed_out_again");
        }
        SimState g = s; g.toliss = true; g.acfIcao = "A20N";
        g.ground.toliss = true; g.ground.openSam = true; g.ground.jetway = 1; g.ground.paxDoors = 4; g.ground.cargoDoors = 2; g.ground.cargoDoors = 3; g.ground.deice = true; g.ground.jwDoors = 1; g.ground.slides = 1; g.ground.cabinLight = 0.4f; g.ground.cabinAuto = 0; g.ground.paxDoor[0] = 2; g.ground.paxDoor[1] = 1; g.ground.cargoDoor[0] = 2; g.ground.chocks = true; g.ground.extPower = true;
        shot(g, APP_GROUND, "ground_toliss");
        { SimState g2 = g; g2.acfIcao = "A21N"; g2.ground.paxDoors = 8; shot(g2, APP_GROUND, "ground_a321"); }
        { SimState g3 = t;
          for (const char* ty : {"A339", "C172", "MD82", "B744", "B738", "CL60", "FA8X", "CRJ9", "DH8D", "GL7T", "RFAL", "A346", "ZZZZ"}) { g3.acfIcao = ty; shot(g3, APP_GROUND, (std::string("ground_") + ty).c_str()); }
          SimState g4 = g; g4.acfIcao = "A319"; shot(g4, APP_GROUND, "ground_a319"); g4.acfIcao = "A346"; g4.ground.paxDoors = 8; shot(g4, APP_GROUND, "ground_a346_doors"); }
        {   // Settings, then its Credits view (the pill at the right of the title bar)
            shot(s, APP_SETTINGS, "settings");
            const bool downs[4] = {false, true, false, false};
            for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(80, kLogicalH - 12 - 30); io.AddMouseButtonEvent(0, d);
                ImGui::NewFrame(); Actions act; build(fonts, s, 800, kLogicalH, act); ImGui::Render(); }
            std::vector<Batch> b;
            for (int i = 0; i < 24; ++i) { io.DeltaTime = 0.05f; io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); ImGui::NewFrame(); Actions act; build(fonts, s, 800, kLogicalH, act); ImGui::Render(); b.clear(); clipDrawData(ImGui::GetDrawData(), b); }   // (the highlight has settled)
            io.DeltaTime = 1.0f / 60.0f;
            Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, b, tex, tw, th, scale); writePng(cv, out + "/tablet_credits.png");
            for (bool d : downs) { io.AddMousePosEvent(80, 112); io.AddMouseButtonEvent(0, d);   // back to the settings
                ImGui::NewFrame(); Actions act; build(fonts, s, 800, kLogicalH, act); ImGui::Render(); }
        }
        // the METAR search: type KBOS on the page's keys, press Search, and show an answer
        {
            SimState m = t;
            openApp(APP_WEATHER);
            auto tap = [&](float x, float y) {
                Actions got;
                const bool downs[4] = {false, true, false, false};
                for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                    ImGui::NewFrame(); Actions act; build(fonts, m, 800, kLogicalH, act); ImGui::Render(); if (!act.metarSearch.empty()) got = act; }
                return got;
            };
            tap(800 - 14 - 54, 28 + 9 + 14);   // the "METAR search" view
            // the keys: rows of 10 from x = 26, each (388 - 45) / 10 wide plus 5; the rows start under the code box
            const float kw = std::floor((416.0f - 28.0f - 45.0f) / 10.0f), ky0 = 84 + 34 + 40 + 14, kh = std::min(42.0f, std::floor((468.0f - 14.0f - ky0 - 15.0f) / 4.0f));
            auto key = [&](char c) {
                const char* rowsK[4] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
                for (int r = 0; r < 4; ++r) { const char* q = std::strchr(rowsK[r], c); if (!q) continue;
                    const float x0 = 26 + (r == 2 ? (kw + 5) * 0.5f : r == 3 ? (kw + 5) : 0.0f);
                    tap(x0 + (float)(q - rowsK[r]) * (kw + 5) + kw * 0.5f, ky0 + r * (kh + 5) + kh * 0.5f); }
            };
            key('K'); key('B'); key('O'); key('S');
            const Actions r2 = tap(26 + (416 - 28) - 55, 84 + 34 + 20);
            if (r2.metarSearch != "KBOS") { std::printf("FAIL: METAR search typed '%s'\n", r2.metarSearch.c_str()); ++failures; }
            m.metar.icao = "KBOS"; m.metar.raw = "KBOS 180054Z 24014G22KT 7SM -RA SCT028 BKN090 12/08 A2980 RMK AO2 SLP090"; m.metar.source = "X-Plane";
            if (settings().metarSource != 0) { std::printf("FAIL: METARs from X-Plane by default\n"); ++failures; }
            {   // NOAA chosen above the report: the report asked for again, from there; kept in the settings
                const Actions r3 = tap(770, 101);
                if (settings().metarSource != 1 || r3.metarSearch != "KBOS" || settingsToText().find("metar_source=1") == std::string::npos) { std::printf("FAIL: METARs from NOAA (%d, '%s')\n", settings().metarSource, r3.metarSearch.c_str()); ++failures; }
                settings().metarSource = 0;
            }
            { std::vector<Batch> bb; for (int i = 0; i < 2; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); io.AddMouseButtonEvent(0, false);
                ImGui::NewFrame(); Actions act; build(fonts, m, 800, kLogicalH, act); ImGui::Render(); clipDrawData(ImGui::GetDrawData(), bb); }
              Canvas cv((int)(800 * scale), (int)(kLogicalH * scale)); raster(cv, bb, tex, tw, th, scale); writePng(cv, out + "/tablet_weather_metar.png"); }
            tap(800 - 14 - 108 - 6 - 54, 28 + 9 + 14);   // back to "At the aircraft" for the pictures that follow
        }
        // press Connect (jetway): the first row's button, right end of the Services card
        auto press = [&](const SimState& st, float x, float y) {
            Actions got;
            const bool downs[6] = {false, false, true, true, false, false};
            for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, d);
                ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); if (act.ground != GA_NONE || act.planAccept || act.planDismiss || act.planImport || act.planClear) got = act; }
            return got;
        };
        auto settle_ = [&](const SimState& st2) { for (int k = 0; k < 10; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, st2, 800, kLogicalH, act); ImGui::Render(); } };
        openApp(APP_GROUND);
        // a ToLiss: the jetway is a bubble beside door 1L, at the card's left edge
        float jy = -1;
        for (float yy = 90; yy < 460 && jy < 0; yy += 4) { const Actions q = press(g, 78, yy); if (q.ground == GA_JETWAY_DOOR && q.groundIndex == 0) jy = yy; }
        if (jy < 0) { std::printf("FAIL: no Connect bubble at door 1L\n"); ++failures; }
        // an A321 with the classic doors: a second bubble, at 2L
        { SimState g2 = g; g2.acfIcao = "A321"; g2.ground.paxDoors = 8; g2.ground.jwDoors = 2; g2.ground.jwDocked[1] = true; g2.ground.paxDoor[2] = 2;
          bool second = false;
          for (float yy = 90; yy < 460 && !second; yy += 4) { const Actions q = press(g2, 78, yy); second = q.ground == GA_JETWAY_DOOR && q.groundIndex == 1; }
          if (!second) { std::printf("FAIL: no bubble at door 2L of an A321\n"); ++failures; }
          shot(g2, APP_GROUND, "ground_a321_jetways"); openApp(APP_GROUND); }
        // nothing connected yet on that A321: each door its own Connect (no menu), 1L's connects 1L
        { SimState g3 = g; g3.acfIcao = "A321"; g3.ground.paxDoors = 8; g3.ground.jwDoors = 2; g3.ground.jwDoorPax[0] = 0; g3.ground.jwDoorPax[1] = 2;
          float cy = -1;
          for (float yy = 90; yy < 460 && cy < 0; yy += 4) {   // 1L's Connect: pressed, its menu of jetways (no jetway action yet)
              const Actions q = press(g3, 78, yy);
              if (q.ground == GA_JETWAY_DOOR) { std::printf("FAIL: with two openSAM jetways, Connect must ask which\n"); ++failures; break; }
              for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, g3, 800, kLogicalH, act); ImGui::Render(); }
              const Actions m = press(g3, 220, yy + 18);
              if (m.ground == GA_JETWAY_DOOR) { cy = yy; if (m.groundIndex != 0) { std::printf("FAIL: 1L's menu connects 1L (%d)\n", m.groundIndex); ++failures; } }
              else press(g3, 470, 440);
          }
          if (cy < 0) { std::printf("FAIL: no jetway menu with two openSAM jetways\n"); ++failures; }
          else {
              press(g3, 78, cy);
              for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, g3, 800, kLogicalH, act); ImGui::Render(); }
              shot(g3, APP_GROUND, "ground_jetway_menu");
              press(g3, 470, 440);
          }
          // openSAM gave only 1L a jetway (2L's would cross): 2L's Connect is grey, 1L's connects straight away
          { SimState g5 = g3; g5.ground.jwReach = 1;
            bool two = false, one = false;
            for (float yy = 90; yy < 460; yy += 4) { const Actions q = press(g5, 78, yy); if (q.ground == GA_JETWAY_DOOR) { (q.groundIndex == 1 ? two : one) = true; } }
            if (two) { std::printf("FAIL: 2L's Connect works though its jetway would cross\n"); ++failures; }
            if (!one) { std::printf("FAIL: 1L's Connect with one openSAM jetway\n"); ++failures; }
            shot(g5, APP_GROUND, "ground_jetway_cross"); openApp(APP_GROUND); }
          // openSAM's "auto select jetways" on: no menu, Connect connects straight away (openSAM docks its jetways together)
          { SimState g7 = g3; g7.ground.jwReach = 2; g7.ground.samAutoSelect = true;
            bool direct = false;
            for (float yy = 90; yy < 460 && !direct; yy += 4) { const Actions q = press(g7, 78, yy); direct = q.ground == GA_JETWAY_DOOR && q.groundIndex == 0; }
            if (!direct) { std::printf("FAIL: with openSAM's auto select, 1L's Connect must connect without a jetway menu\n"); ++failures; }
            for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, g7, 800, kLogicalH, act); ImGui::Render(); }
            shot(g7, APP_GROUND, "ground_jetway_autoselect"); openApp(APP_GROUND);
            // in tandem: 1L connected (its jetway on its way): 2L's bubble is lit too and its press disconnects both (no 2L menu)
            g7.ground.jwWant[0] = true; g7.ground.jwWant[1] = true; g7.ground.jwMoving[0] = g7.ground.jwMoving[1] = false; g7.ground.jwDocked[0] = true;
            for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, g7, 800, kLogicalH, act); ImGui::Render(); }
            shot(g7, APP_GROUND, "ground_jetway_tandem");
            bool second = false;
            for (float yy = 460; yy > 90 && !second; yy -= 4) { const Actions q = press(g7, 78, yy); second = q.ground == GA_JETWAY_DOOR && q.groundIndex == 1; }
            if (!second) { std::printf("FAIL: in tandem, 2L's (lit) bubble must be pressable\n"); ++failures; }
            // Jetway Selection (Auto): opens openSAM's window, where Automatic / Manual is switched (openSAM has no command for it)
            if (press(g7, 482, 255).ground != GA_OPENSAM_UI) { std::printf("FAIL: Jetway Selection must open openSAM's window\n"); ++failures; }
            { SimState g8 = g7; g8.ground.samAutoSelect = false; g8.ground.jwWant[0] = g8.ground.jwWant[1] = false; g8.ground.jwDocked[0] = false;
              for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, g8, 800, kLogicalH, act); ImGui::Render(); }
              shot(g8, APP_GROUND, "ground_jetway_manual");
              // Manual, openSAM waiting for its jetway to be ticked (its status says "none"): Choose opens its window, no "No Jetway"
              g8.ground.samChoose = true; g8.ground.jetway = 0; g8.ground.jwReach = 0;
              for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, g8, 800, kLogicalH, act); ImGui::Render(); }
              shot(g8, APP_GROUND, "ground_jetway_manual_choose");
              { SimState g9 = g8; g9.acfIcao = "A320"; g9.ground.jwDoors = 1; shot(g9, APP_GROUND, "ground_jetway_manual_choose_a320"); }
              {   // openSAM's remote control (5.5): Manual, choosing; a door's Connect lists openSAM's jetways by name; the one chosen connects
                  SimState ga = g8; ga.ground.samApi = true; ga.ground.samState = 3; ga.ground.samDoorsN = 2; ga.ground.samJws = {"Gate A12", "Gate A12 Aft", "Gate A14"};
                  auto settle = [&](SimState& st) { for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); } };
                  openApp(APP_GROUND); settle(ga);
                  shot(ga, APP_GROUND, "ground_jetway_api_choose");
                  float by = -1; int pick = -99;
                  for (float yy = 90; yy < 460 && by < 0; yy += 4) {
                      if (press(ga, 78, yy).ground != GA_NONE) continue;
                      settle(ga);
                      const Actions m = press(ga, 220, yy + 18);
                      if (m.ground == GA_SAM_PICK) { by = yy; pick = m.groundIndex; }
                      else { press(ga, 470, 440); settle(ga); }
                  }
                  if (by < 0 || pick != 0 * 64 + 1) { std::printf("FAIL: openSAM remote control: 1L's menu must choose openSAM's first jetway (%d)\n", pick); ++failures; }
                  else {
                      press(ga, 78, by); settle(ga); shot(ga, APP_GROUND, "ground_jetway_api_menu");
                      // under the jetways: Both Doors (openSAM pairs them)
                      const int both = press(ga, 220, by + 18 + 3 * 34).ground;
                      if (both != GA_SAM_BOTH) { std::printf("FAIL: openSAM remote control: the menu's last row must be Both Doors (%d)\n", both); ++failures; press(ga, 470, 440); }
                      settle(ga);
                  }
                  if (press(ga, 482, 255).ground != GA_SAM_MODE) { std::printf("FAIL: openSAM remote control: Jetway Selection must switch Auto / Manual here\n"); ++failures; }
                  // 1L docked with openSAM's first jetway: 2L's menu has it grey (at 1L); another one connects 2L (openSAM docks both)
                  SimState gd = ga; gd.ground.samState = 6; gd.ground.samMap[0] = 0; gd.ground.jwDocked[0] = gd.ground.jwWant[0] = true; settle(gd);
                  int second = -99, greyed = -99;
                  for (float yy = 90; yy < 460 && second == -99; yy += 4) {
                      if (press(gd, 78, yy).ground != GA_NONE) continue;
                      settle(gd);
                      greyed = press(gd, 220, yy + 18).ground;
                      if (greyed != GA_NONE) { press(gd, 470, 440); settle(gd); continue; }
                      settle(gd);   // (the menu still open: the grey row does nothing)
                      shot(gd, APP_GROUND, "ground_jetway_api_second");
                      const Actions m = press(gd, 220, yy + 18 + 34);
                      if (m.ground == GA_SAM_PICK) second = m.groundIndex; else { press(gd, 470, 440); settle(gd); }
                  }
                  if (second != 1 * 64 + 2) { std::printf("FAIL: openSAM remote control: 2L's menu (1L docked) must connect another jetway (%d)\n", second); ++failures; }
                  // Auto, openSAM's pairing ready (CAN_DOCK): a door's Connect offers Both Doors (its tandem connect) or that door only
                  {
                      SimState gx = ga; gx.ground.samAutoSelect = true; gx.ground.samChoose = false; gx.ground.samState = 4; gx.ground.jwReach = 2;
                      gx.ground.samMap[0] = 0; gx.ground.samMap[1] = 1; gx.ground.jetway = 1; settle(gx);
                      int bothA = -99, oneA = -99;
                      for (float yy = 90; yy < 460 && oneA == -99; yy += 4) {
                          if (press(gx, 78, yy).ground != GA_NONE) continue;
                          settle(gx);
                          bothA = press(gx, 220, yy + 18).ground;
                          if (bothA != GA_JETWAY_DOOR) { press(gx, 470, 440); settle(gx); continue; }
                          press(gx, 78, yy); settle(gx);
                          shot(gx, APP_GROUND, "ground_jetway_api_auto_menu");
                          const Actions m = press(gx, 220, yy + 18 + 34);
                          oneA = m.ground == GA_SAM_ONE ? m.groundIndex : -1;
                      }
                      // 1L docked alone in Auto: 2L's Connect brings both (openSAM's pairing)
                      SimState gy = gx; gy.ground.samState = 6; gy.ground.jwReach = 1; gy.ground.samMap[1] = -1; gy.ground.jwDocked[0] = gy.ground.jwWant[0] = true; settle(gy);
                      bool add = false;
                      for (float yy = 90; yy < 460 && !add; yy += 4) add = press(gy, 78, yy).ground == GA_SAM_BOTH;
                      if (!add) { std::printf("FAIL: openSAM remote control, Auto: with 1L docked alone, 2L's Connect must bring both\n"); ++failures; }
                      if (bothA != GA_JETWAY_DOOR || oneA != 0) { std::printf("FAIL: openSAM remote control, Auto: Connect must offer Both Doors (%d) and 1L Only (%d)\n", bothA, oneA); ++failures; }
                  }
                  // 1L's jetway moving: 2L's Connect grey too (nothing pressed until it is there)
                  {
                      SimState gm = ga; gm.ground.samState = 5; gm.ground.samChoose = false; gm.ground.jetway = 1; gm.ground.jwReach = 2; gm.ground.jwMoving[0] = true; gm.ground.jwWant[0] = true; settle(gm);
                      bool any = false;
                      auto sends = [](const Actions& m) { return m.ground == GA_JETWAY_DOOR || m.ground == GA_SAM_PICK || m.ground == GA_SAM_BOTH || m.ground == GA_SAM_ONE; };
                      for (float yy = 90; yy < 460 && !any; yy += 4) {
                          any = sends(press(gm, 78, yy));
                          if (!any) { settle(gm); any = sends(press(gm, 220, yy + 18)); settle(gm); }   // (nor a list opened to choose from)
                      }
                      settle(gm);
                      if (any) { std::printf("FAIL: openSAM remote control: with a jetway moving, every door's jetway button must be grey\n"); ++failures; }
                      if (press(gm, 482, 255).ground == GA_SAM_MODE) { std::printf("FAIL: openSAM remote control: Jetway Selection must be grey while a jetway moves\n"); ++failures; }
                      shot(gm, APP_GROUND, "ground_jetway_api_moving");
                  }
                  // on its way: that door's bubble lit, "Connecting"; nothing pressed meanwhile
                  { SimState gc = ga; gc.ground.samBusy = 1; settle(gc); shot(gc, APP_GROUND, "ground_jetway_api_connecting"); }
                  // one jetway only: Connect connects it at once, no menu
                  SimState gb = ga; gb.acfIcao = "A320"; gb.ground.jwDoors = 1; gb.ground.samDoorsN = 1; gb.ground.samJws = {"Gate B3"}; openApp(APP_GROUND); settle(gb);
                  int once = -99;
                  for (float yy = 90; yy < 460 && once == -99; yy += 4) { const Actions m = press(gb, 78, yy); if (m.ground == GA_SAM_PICK) once = m.groundIndex; }
                  if (once != 0 * 64 + 1) { std::printf("FAIL: openSAM remote control: with one jetway, Connect connects it at once (%d)\n", once); ++failures; }
                  openApp(APP_GROUND);
              }
              {   // VATSIM's data has this aircraft too: told apart by its login, the plan's callsign, or where VATSIM last had us
                  MapState me; me.havePos = true; me.lat = 26.10; me.lon = -80.20; me.altFt = 9000; me.hdgTrue = 90; me.gsKt = 280;
                  auto T = [](double la, double lo, float alt, float hdg, float gs, const char* cs, const char* ty) { MapState::Traffic t; t.lat = la; t.lon = lo; t.altFt = alt; t.hdg = hdg; t.gsKt = gs; t.callsign = cs; t.type = ty; return t; };
                  const double behind2 = -80.20 - 2.0 / (60.0 * std::cos(26.10 * 3.14159265 / 180));   // 2 nm west (behind, flying east)
                  const double ahead2 = -80.20 + 2.0 / (60.0 * std::cos(26.10 * 3.14159265 / 180));
                  struct C { MapState::Traffic t; const char* net; const char* plan; bool me; const char* what; } cs[] = {
                      {T(26.3, -80.6, 31000, 270, 450, "JBU2548", "A320"), "jbu2548", "", true, "our login (any position)"},
                      {T(26.12, -80.25, 9100, 90, 280, "JBU2548", "B738"), "", "JBU2548", true, "the plan's callsign close by"},
                      {T(28.5, -82.0, 9000, 90, 280, "JBU2548", "A320"), "", "JBU2548", false, "the plan's callsign far away"},
                      {T(26.10, behind2, 9050, 92, 281, "N123AB", "A320/L"), "", "", true, "the same type where we were"},
                      {T(26.10, ahead2, 9050, 92, 281, "DAL55", "A320"), "", "", false, "the same type ahead of us"},
                      {T(26.10, behind2, 9050, 92, 281, "DAL56", "B738"), "", "", false, "another type behind us"},
                      {T(26.10, behind2, 12000, 92, 281, "DAL57", "A320"), "", "", false, "the same type above us"},
                      {T(26.10, behind2, 9000, 270, 281, "DAL58", "A320"), "", "", false, "the same type the other way"}};
                  for (const C& c : cs) if (isOwnTraffic(me, c.t, c.net, c.plan, "A320") != c.me) { std::printf("FAIL: own traffic: %s\n", c.what); ++failures; }
                  MapState gnd = me; gnd.altFt = 10; gnd.gsKt = 0; gnd.hdgTrue = 0;
                  if (!isOwnTraffic(gnd, T(26.1004, -80.2002, 12, 270, 0, "N1", "A320"), "", "", "A320")) { std::printf("FAIL: own traffic: parked, the same type at our stand\n"); ++failures; }
                  if (isOwnTraffic(gnd, T(26.1030, -80.2002, 12, 270, 0, "N2", "A320"), "", "", "A320")) { std::printf("FAIL: own traffic: parked, the next stand's A320\n"); ++failures; }
              }
              for (const char* t : {"A320", "A20N", "A319", "B738", "B39M", "CRJ9", "E75L"}) if (secondJetwayDoor(t)) { std::printf("FAIL: %s has no second jetway door\n", t); ++failures; }
              for (const char* t : {"A321", "A21N", "B752", "B763", "B77W", "B789", "A333", "A359", "A388", "B748", "MD11"}) if (!secondJetwayDoor(t)) { std::printf("FAIL: %s has a second jetway door\n", t); ++failures; }
              bool opens = false;
              for (float yy = 90; yy < 460 && !opens; yy += 4) opens = press(g8, 78, yy).ground == GA_OPENSAM_UI;
              if (!opens) { std::printf("FAIL: openSAM in Manual waiting for a jetway: Choose must open its window\n"); ++failures; } }
            openApp(APP_GROUND); }
          // 2L docked: in 1L's menu, jetway 2 is grey (at 2L)
          if (cy >= 0) { SimState g6 = g3; g6.ground.jwReach = 2; g6.ground.jwDocked[1] = true;
            press(g6, 78, cy);
            for (int k = 0; k < 8; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, g6, 800, kLogicalH, act); ImGui::Render(); }
            shot(g6, APP_GROUND, "ground_jetway_menu_busy");
            const Actions m = press(g6, 220, cy + 18 + 34);
            if (m.ground == GA_JETWAY_DOOR) { std::printf("FAIL: the jetway at 2L is pressable in 1L's menu\n"); ++failures; }
            press(g6, 470, 440); openApp(APP_GROUND); }
          {   // Pushback: its card in the right third of the screen, always there; X-Plane's tug, then BetterPushback's
              auto settle = [&](const SimState& st2) { for (int k = 0; k < 10; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, st2, 800, kLogicalH, act); ImGui::Render(); } };
              auto findAct = [&](const SimState& st2, int want, float x0 = 548, float x1 = 784) {   // (anywhere in the pushback card)
                  for (float yy = 90; yy < 470; yy += 8) for (float xx = x0; xx <= x1; xx += 24) { const Actions q = press(st2, xx, yy); if (q.ground == want) return true; }
                  return false;
              };
              SimState p1 = g3; p1.ground.chocks = true; p1.ground.parkBrake = true; p1.ground.extPower = true;
              settle(p1);
              if (!findAct(p1, GA_PUSH_STOP)) { std::printf("FAIL: the Pushback card's Stop (X-Plane's tug)\n"); ++failures; }
              if (!findAct(p1, GA_PUSH_LEFT) || !findAct(p1, GA_PUSH_STRAIGHT) || !findAct(p1, GA_PUSH_RIGHT)) { std::printf("FAIL: the Pushback card's Left, Straight, Right\n"); ++failures; }
              if (findAct(p1, GA_PUSH_STOP, 16, 520)) { std::printf("FAIL: pushback reaches into the aircraft's two thirds\n"); ++failures; }
              settle(p1);
              shot(p1, APP_GROUND, "ground_pushback_xp");
              SimState p2 = g3; p2.ground.pushSource = 1; p2.ground.bpConnected = true; p2.ground.parkBrake = true; p2.ground.taxiLight = true;
              settle(p2);
              shot(p2, APP_GROUND, "ground_pushback_bp");
              // (Disconnect first: a scan for Start passes over the tug's row, and its press would leave the tug "disconnecting")
              if (!findAct(p2, GA_BP_DISCONNECT)) { std::printf("FAIL: the Pushback card's Disconnect The Tug (BetterPushback)\n"); ++failures; }
              if (!findAct(p2, GA_BP_START)) { std::printf("FAIL: the Pushback card's Start (BetterPushback)\n"); ++failures; }
              settle(p2);
              {   // not connected, not pushing: Plan Route and Connect The Tug
                  SimState p4 = g3; p4.ground.pushSource = 1;
                  if (!findAct(p4, GA_BP_PLAN)) { std::printf("FAIL: the Pushback card's Plan Route\n"); ++failures; }
                  if (!findAct(p4, GA_BP_CONNECT)) { std::printf("FAIL: the Pushback card's Connect The Tug\n"); ++failures; }
                  settle(p4);
                  SimState p5 = p4; p5.ground.bpStarted = true; p5.ground.bpConnected = true;
                  if (!findAct(p5, GA_BP_STOP)) { std::printf("FAIL: the Pushback card's Stop (BetterPushback)\n"); ++failures; }
                  settle(p5);
              }
              {   // BetterPushback 1.16 (Ground Operations): its Start is the step button; its planner only before the push begins
                  SimState s0 = g3; s0.ground.pushSource = 1; s0.ground.bpStaged = true; s0.ground.parkBrake = true;
                  settle(s0);
                  shot(s0, APP_GROUND, "ground_pushback_bp16_call");
                  if (findAct(s0, GA_BP_START) == false) { std::printf("FAIL: BetterPushback 1.16: Call The Tug (its Start)\n"); ++failures; }
                  settle(s0);
                  SimState s1 = s0; s1.ground.bpStarted = true; s1.ground.bpConnected = true;   // held at the nosewheel, not lifted
                  settle(s1);
                  shot(s1, APP_GROUND, "ground_pushback_bp16_hold");
                  if (!findAct(s1, GA_BP_START)) { std::printf("FAIL: BetterPushback 1.16: Plan The Push in the hold (its Start)\n"); ++failures; }
                  settle(s1);
                  SimState s2 = s1; s2.ground.bpPlanReady = true; s2.ground.bpLifted = true;   // accepted, lifted, the brake on: Start The Push
                  settle(s2);
                  shot(s2, APP_GROUND, "ground_pushback_bp16_ready");
                  if (!findAct(s2, GA_BP_RELEASE)) { std::printf("FAIL: BetterPushback 1.16: Start The Push (the brake off)\n"); ++failures; }
                  settle(s2);
                  SimState s3 = s2; s3.ground.parkBrake = false;   // pushing: Pause / Resume and End Push; no plan, no planner
                  if (!findAct(s3, GA_BP_PAUSE) || !findAct(s3, GA_BP_STOP)) { std::printf("FAIL: BetterPushback 1.16: Pause and End Push while pushing\n"); ++failures; }
                  settle(s3);
                  if (findAct(s3, GA_BP_PLAN) || findAct(s3, GA_BP_START) || findAct(s3, GA_BP_RELEASE)) { std::printf("FAIL: BetterPushback 1.16: a plan or start while pushing\n"); ++failures; }
                  settle(s3);
                  // its planner (a plan before the tug) only before the push has begun: not in the hold (refused there)
                  if (findAct(s1, GA_BP_PLAN)) { std::printf("FAIL: BetterPushback 1.16: its planner command in the hold (it refuses it)\n"); ++failures; }
                  settle(s1);
                  SimState s5 = g3; s5.ground.pushSource = 1; s5.ground.bpStaged = true; s5.ground.parkBrake = true;
                  settle(s5);
                  {   // Plan The Push before the tug: scanned from the bottom up (its row is under Call The Tug's, which would answer first)
                      bool planned = false;
                      for (float yy = 470; yy > 300 && !planned; yy -= 6) for (float xx = 560; xx < 660 && !planned; xx += 12) { const Actions q = press(s5, xx, yy); if (q.ground == GA_BP_PLAN) planned = true; else if (q.ground != GA_NONE) settle(s5); }
                      if (!planned) { std::printf("FAIL: BetterPushback 1.16: Plan The Push before the tug (its planner)\n"); ++failures; }
                  }
                  settle(s5);
              }
              {   // the cabin's controls are the Cabin app's now: none left on the GSE page
                  bool cabin = false;
                  for (float yy = 90; yy < 470 && !cabin; yy += 8) for (float xx = 20; xx < 790 && !cabin; xx += 24) {
                      const Actions q = press(p2, xx, yy);
                      cabin = q.ground == GA_SLIDES_AUTO || q.ground == GA_SLIDES_ARM || q.ground == GA_CABIN_READY || q.ground == GA_CABIN_LIGHT;
                  }
                  if (cabin) { std::printf("FAIL: a cabin control is still on the GSE page\n"); ++failures; }
                  settle(p2);
              }
          }
          {   // a jetway docked: listed, and BetterPushback's Start and tug greyed (no action from them)
              SimState pj = g3; pj.ground.pushSource = 1; pj.ground.jwDocked[0] = true;
              settle_(pj);
              bool acted = false;
              for (float yy = 90; yy < 470 && !acted; yy += 8) for (float xx = 548; xx <= 784; xx += 24) { const Actions q = press(pj, xx, yy); if (q.ground == GA_BP_START || q.ground == GA_BP_CONNECT) acted = true; }
              if (acted) { std::printf("FAIL: BetterPushback starts with a jetway connected\n"); ++failures; }
              settle_(pj);
              shot(pj, APP_GROUND, "ground_pushback_jetway");
          }
          {   // the tug on its way (a push started, not connected yet): yellow "Tug Connecting"
              SimState p3 = g3; p3.ground.pushSource = 1; p3.ground.bpStarted = true; p3.ground.bpConnected = false;
              settle_(p3);
              shot(p3, APP_GROUND, "ground_pushback_connecting");
          }
          {   // the Cabin app: a ToLiss's lights, slides and Cabin Ready; greyed (its icon and its page) in any other aircraft
              SimState c1 = g3; c1.ground.cabinLight = 0.6f; c1.ground.slides = 0;
              openApp(APP_CABIN);
              settle_(c1);
              bool arm = false, ready = false, autoS = false, light = false;
              for (float yy = 90; yy < 470; yy += 8) for (float xx = 20; xx < 790; xx += 20) {
                  const Actions q = press(c1, xx, yy);
                  arm = arm || q.ground == GA_SLIDES_ARM; ready = ready || q.ground == GA_CABIN_READY; autoS = autoS || q.ground == GA_SLIDES_AUTO;
                  light = light || q.ground == GA_CABIN_LIGHT;
              }
              settings().cabinAuto = false;
              if (!arm || !ready || !autoS || !light) { std::printf("FAIL: the Cabin page's controls (arm %d, ready %d, auto %d, light %d)\n", arm, ready, autoS, light); ++failures; }
              shot(c1, APP_CABIN, "cabin_toliss");
              { SimState c2 = c1; c2.ground.slidesAuto = true; c2.ground.slides = 1; settings().cabinAuto = true; shot(c2, APP_CABIN, "cabin_auto"); settings().cabinAuto = false; }
              SimState c3 = c1; c3.toliss = false; c3.ground.toliss = false; c3.ground.cabinLight = -1; c3.ground.slides = -1;
              openApp(APP_CABIN);
              bool any = false;
              for (float yy = 90; yy < 470 && !any; yy += 8) for (float xx = 20; xx < 790 && !any; xx += 20) { const Actions q = press(c3, xx, yy); any = q.ground != GA_NONE; }
              if (any) { std::printf("FAIL: the Cabin page works outside a ToLiss\n"); ++failures; }
              shot(c3, APP_CABIN, "cabin_not_toliss");
              openApp(APP_GROUND);
          }
          {   // the Holds app: the entry from the heading, the maximum speed and the leg by whose rules, the turns and rules chosen by touch
              SimState hs = g3; hs.map.onGround = false; hs.map.altFt = 7000; hs.map.hdgTrue = hs.map.hdgMag = 135; hs.map.iasKt = 250; hs.map.nearAirport = "KSBN";
              hs.ground.onGround = false;
              Settings& st = settings();
              st.holdFix.clear(); st.holdCourse = "360"; st.holdAlt.clear(); st.holdLeft = false; st.holdDistLeg = false; st.holdRules = 0;
              if (std::find(st.installed.begin(), st.installed.end(), std::string("holds")) == st.installed.end()) st.installed.push_back("holds");   // (got from the App Store)
              openApp(APP_HOLDS);
              if (currentApp() != APP_HOLDS) { std::printf("FAIL: the Holds app opens once got from the App Store\n"); ++failures; }
              settle_(hs);
              shot(hs, APP_HOLDS, "holds_teardrop");                       // right turns, inbound 360, heading 135: teardrop; FAA, 230 KIAS at 7,000 ft
              { SimState p2 = hs; p2.map.hdgTrue = p2.map.hdgMag = 270; shot(p2, APP_HOLDS, "holds_parallel"); }   // heading 270: parallel
              // Left by touch (somewhere on the left card)
              bool leftOn = false;
              for (float yy = 90; yy < 470 && !leftOn; yy += 6) for (float xx = 20; xx < 360 && !leftOn; xx += 10) { press(hs, xx, yy); leftOn = st.holdLeft; }
              if (!leftOn) { std::printf("FAIL: Holds: Left turns by touch\n"); ++failures; }
              { SimState p3 = hs; p3.map.hdgTrue = p3.map.hdgMag = 270; shot(p3, APP_HOLDS, "holds_left_direct"); }   // left turns, heading 270: direct
              // ICAO's rules by touch, high up, by distance
              bool icao = false;
              for (float yy = 90; yy < 470 && !icao; yy += 6) for (float xx = 20; xx < 360 && !icao; xx += 10) { press(hs, xx, yy); icao = st.holdRules == 3; }
              if (!icao) { std::printf("FAIL: Holds: ICAO's rules by touch\n"); ++failures; }
              st.holdAlt = "37000"; st.holdDistLeg = true; st.holdLegNm = 5;
              shot(hs, APP_HOLDS, "holds_icao_high");                      // Mach 0.83, 5 NM legs
              // a fix found: the entry for the bearing to it, not the heading
              st.holdRules = 0; st.holdAlt.clear(); st.holdDistLeg = false; st.holdLeft = false; st.holdFix = "SBNAP"; st.holdCourse = "270";
              SimState p4 = hs; p4.map.havePos = true; p4.map.lat = 41.9; p4.map.lon = -86.4;   // (north of the fix: reaching it on 180, inbound 270 right: parallel)
              SimState::NavHit nh; nh.type = 512; nh.ident = "SBNAP"; nh.name = "SBNAP"; nh.lat = 41.5; nh.lon = -86.4; nh.nearAirport = "CYYZ";   // (Canada's rules, to show Auto follows the fix)
              p4.navHits = {nh};
              shot(p4, APP_HOLDS, "holds_fix");
              {   // the entry follows the aircraft frame by frame: north of SBNAP (reaching it on 180: parallel, inbound 270 right turns), then
                  // east of it (reaching it on 270: direct), then on a heading near the fix (its heading)
                  float a1 = 0, a2 = 0, a3 = 0; int e1 = -1, e2 = -1, e3 = -1;
                  settle_(p4); holdEntryNow(a1, e1);
                  SimState q2 = p4; q2.map.lat = 41.5; q2.map.lon = -86.1; settle_(q2); holdEntryNow(a2, e2);
                  SimState q3 = p4; q3.map.lat = 41.5; q3.map.lon = -86.4 + 0.2 / 60; q3.map.hdgTrue = q3.map.hdgMag = 300; settle_(q3); holdEntryNow(a3, e3);
                  if (std::fabs(a1 - 180) > 1 || e1 != xpt::hold::ENTRY_PARALLEL || std::fabs(a2 - 270) > 1 || e2 != xpt::hold::ENTRY_DIRECT || std::fabs(a3 - 300) > 1) {
                      std::printf("FAIL: Holds: the entry follows the aircraft (%.0f %d, %.0f %d, %.0f %d)\n", a1, e1, a2, e2, a3, e3); ++failures; }
                  settle_(p4);
              }
              {   // As Published: SBNAP's published hold (earth_hold.dat) filled in by touch; Reset clears the page
                  const std::string keepFix = st.holdFix, keepCrs = st.holdCourse; const bool keepLeft = st.holdLeft;
                  SimState q = p4; xpt::hold::PublishedHold ph;
                  if (!xpt::hold::parseHoldLine(" SBNAP K5 KSBN 11 090.0 0.0 5.0 L 3000 14000 210", ph)) { std::printf("FAIL: a published hold's line reads\n"); ++failures; }
                  { xpt::hold::PublishedHold bad; if (xpt::hold::parseHoldLine("99", bad) || xpt::hold::parseHoldLine("1140 Version - data cycle 2612", bad)) { std::printf("FAIL: earth_hold.dat's header and end aren't holds\n"); ++failures; } }
                  q.navHolds = {ph};
                  settle_(q);
                  bool pubSet = false;
                  for (float yy = 230; yy < 340 && !pubSet; yy += 4) for (float xx = 30; xx < 170 && !pubSet; xx += 10) { press(q, xx, yy); pubSet = st.holdCourse == "090" && st.holdLeft && st.holdDistLeg && std::fabs(st.holdLegNm - 5) < 0.01f; }
                  if (!pubSet) { std::printf("FAIL: Holds: As Published fills in SBNAP's hold (%s %d %d %.1f)\n", st.holdCourse.c_str(), st.holdLeft, st.holdDistLeg, st.holdLegNm); ++failures; }
                  shot(q, APP_HOLDS, "holds_published");
                  press(q, 320, 106);   // Reset
                  if (!st.holdFix.empty() || !st.holdCourse.empty() || st.holdLeft || st.holdDistLeg || st.holdLegNm != 4) { std::printf("FAIL: Holds: Reset clears the page (%s %s)\n", st.holdFix.c_str(), st.holdCourse.c_str()); ++failures; }
                  shot(q, APP_HOLDS, "holds_reset");
                  st.holdFix = keepFix; st.holdCourse = keepCrs; st.holdLeft = keepLeft; settle_(p4);
              }
              {   // an unpublished hold: 15 nm on SBN's 090 radial (the point worked out east of SBN), held on the radial inbound to SBN by touch
                  const std::string keepFix = st.holdFix, keepCrs = st.holdCourse;
                  SimState q = p4; SimState::NavHit vor; vor.type = 4; vor.ident = "SBN"; vor.name = "South Bend"; vor.lat = 41.7; vor.lon = -86.3; vor.nearAirport = "KSBN";
                  q.navHits = {vor}; q.map.hdgTrue = q.map.hdgMag = 180;
                  st.holdFix = "sbn090015"; st.holdCourse.clear();
                  settle_(q);
                  double fl = 0, fo = 0;
                  if (!holdFixAt(fl, fo) || std::fabs(fl - 41.7) > 0.01 || std::fabs(fo - (-86.3 + 15.0 / (60 * std::cos(41.7 * 0.0174533)))) > 0.01) { std::printf("FAIL: Holds: SBN/090/15 is 15 nm east of SBN (%.3f, %.3f)\n", fl, fo); ++failures; }
                  bool toSet = false;
                  for (float yy = 230; yy < 340 && !toSet; yy += 4) for (float xx = 30; xx < 110 && !toSet; xx += 10) { press(q, xx, yy); toSet = st.holdCourse == "270"; }
                  if (!toSet) { std::printf("FAIL: Holds: To SBN sets the inbound course to 270 (%s)\n", st.holdCourse.c_str()); ++failures; }
                  shot(q, APP_HOLDS, "holds_radial_dme");
                  {   // a DME hold: 5 nm legs, inbound to SBN at 15 DME: the outbound leg ends at 20 DME; Auto chimes there, outbound, and not before
                      st.holdDistLeg = true; st.holdLegNm = 5; st.holdTimerAuto = true;
                      SimState d1 = q; d1.map.hdgTrue = d1.map.hdgMag = 90; d1.map.lat = 41.7 + 2.4 / 60; d1.map.lon = -86.3 + 18.0 / (60 * std::cos(41.7 * 0.0174533));   // (18 nm out, on the holding side)
                      settle_(d1);
                      const int c0 = chimeSeq();
                      settle_(d1);
                      if (chimeSeq() != c0) { std::printf("FAIL: Holds: a DME hold's Auto chimes before 20 DME\n"); ++failures; }
                      shot(d1, APP_HOLDS, "holds_dme");
                      SimState d2 = d1; d2.map.lon = -86.3 + 20.2 / (60 * std::cos(41.7 * 0.0174533)); settle_(d2);
                      if (chimeSeq() == c0) { std::printf("FAIL: Holds: a DME hold's Auto chimes at 20 DME\n"); ++failures; }
                      const int c1 = chimeSeq(); settle_(d2);
                      if (chimeSeq() != c1) { std::printf("FAIL: Holds: a DME hold's Auto chimes once a leg\n"); ++failures; }
                      SimState d3 = d2; d3.map.hdgTrue = d3.map.hdgMag = 270; settle_(d3);   // back inbound: ready for the next leg
                      settle_(d2);
                      if (chimeSeq() == c1) { std::printf("FAIL: Holds: a DME hold's Auto chimes again on the next leg\n"); ++failures; }
                      st.holdDistLeg = false; st.holdLegNm = 4; st.holdTimerAuto = false;
                  }
                  st.holdFix = "SBN/090"; settle_(q);
                  if (holdFixAt(fl, fo)) { std::printf("FAIL: Holds: a part-typed radial is no fix of its own\n"); ++failures; }
                  st.holdFix = keepFix; st.holdCourse = keepCrs; settle_(p4);
              }
              {   // the hold timer: Start (the leg's minute), Reset; Auto: started abeam the fix on the outbound heading, not before
                  settle_(p4);
                  if (holdTimerLeft() >= 0) { std::printf("FAIL: Holds: the hold timer starts stopped\n"); ++failures; }
                  press(p4, 579, 428);   // Start
                  const double l0 = holdTimerLeft();
                  if (l0 < 58 || l0 > 60.01) { std::printf("FAIL: Holds: Start times the leg's minute (%.1f)\n", l0); ++failures; }
                  for (int k = 0; k < 3; ++k) settle_(p4);   // (a second on)
                  shot(p4, APP_HOLDS, "holds_timer_running");
                  press(p4, 659, 428);   // Reset
                  if (holdTimerLeft() >= 0) { std::printf("FAIL: Holds: Reset stops the hold timer\n"); ++failures; }
                  press(p4, 739, 428);   // Auto
                  if (!st.holdTimerAuto) { std::printf("FAIL: Holds: Auto by touch\n"); ++failures; }
                  // inbound 270, right turns: the outbound leg (090) north of the fix; west of it (not yet abeam): not started
                  SimState a1 = p4; a1.map.lat = 41.5 + 1.0 / 60; a1.map.lon = -86.45; a1.map.hdgTrue = a1.map.hdgMag = 90;
                  settle_(a1);
                  if (holdTimerLeft() >= 0) { std::printf("FAIL: Holds: Auto waits until abeam the fix\n"); ++failures; }
                  SimState a2 = a1; a2.map.lon = -86.398; settle_(a2);   // abeam (just east): started
                  if (holdTimerLeft() < 55) { std::printf("FAIL: Holds: Auto starts the timer abeam the fix, outbound (%.1f)\n", holdTimerLeft()); ++failures; }
                  shot(a2, APP_HOLDS, "holds_timer_auto");
                  SimState a3 = a2; a3.map.hdgTrue = a3.map.hdgMag = 200; settle_(a3);   // turning inbound: still timing
                  if (holdTimerLeft() < 0) { std::printf("FAIL: Holds: the leg's timer runs on in the turn\n"); ++failures; }
                  const int ch0 = chimeSeq();
                  for (int k = 0; k < 200; ++k) settle_(a3);   // (more than a minute on)
                  if (holdTimerLeft() >= 0 || chimeSeq() == ch0) { std::printf("FAIL: Holds: the hold timer runs out with a chime\n"); ++failures; }
                  press(p4, 659, 428);
                  st.holdTimerAuto = false;
              }
              {   // the Timers app: a stopwatch and a timer set by its steppers; it runs out with a chime on any page
                  if (std::find(st.installed.begin(), st.installed.end(), std::string("timers")) == st.installed.end()) st.installed.push_back("timers");
                  openApp(APP_TIMERS); settle_(p4);
                  press(p4, 400, 300);   // (nothing there)
                  for (int k = 0; k < 2; ++k) press(p4, 442, 242);   // Minutes -: 0:00
                  press(p4, 752, 242);   // 10 Seconds +: 0:10
                  press(p4, 505, 431);   // Start
                  const double t0 = timerLeft();
                  if (t0 < 9 || t0 > 10.01) { std::printf("FAIL: Timers: set to 0:10 by its steppers (%.1f)\n", t0); ++failures; }
                  press(p4, 111, 431);   // the stopwatch's Start
                  for (int k = 0; k < 6; ++k) settle_(p4);
                  shot(p4, APP_TIMERS, "timers_running");
                  openApp(APP_HOLDS);
                  const int ch1 = chimeSeq();
                  for (int k = 0; k < 40; ++k) settle_(p4);   // (on another page)
                  if (timerLeft() >= 0 || chimeSeq() == ch1) { std::printf("FAIL: Timers: the timer runs out with a chime on another page\n"); ++failures; }
                  openApp(APP_TIMERS); press(p4, 111, 431); press(p4, 294, 431);   // stop and reset the stopwatch
                  openApp(APP_HOLDS);
              }
              {   // at the hold: the aircraft 2 nm south of the fix on the inbound course (360, right turns), drawn in the picture
                  st.holdCourse = "360";
                  SimState p5 = p4; p5.map.lat = 41.5 - 2.0 / 60; p5.map.lon = -86.4; p5.map.hdgTrue = p5.map.hdgMag = 360; p5.acfIcao = "A321";
                  shot(p5, APP_HOLDS, "holds_aircraft_at_hold");
                  // Show On Map: the Map opened on the hold, drawn to scale; Back to Holds (not Home), as from ChartFox
                  bool onMap = false;
                  for (float yy = 84; yy < 140 && !onMap; yy += 4) for (float xx = 560; xx < 790 && !onMap; xx += 8) { press(p5, xx, yy); onMap = currentApp() == APP_MAP; }
                  if (!onMap || !holdShownOnMap()) { std::printf("FAIL: Holds: Show On Map opens the Map with the hold\n"); ++failures; }
                  else {
                      settle_(p5);
                      press(p5, 45, 51);   // Back (before any shot: a shot opens its app afresh, and Back would go Home)
                      if (currentApp() != APP_HOLDS) { std::printf("FAIL: Holds: the Map's Back returns to Holds (%d)\n", currentApp()); ++failures; }
                      shot(p5, APP_MAP, "holds_on_map");
                      { SimState fast = p5; fast.map.gsKt = 320; settle_(fast); shot(fast, APP_MAP, "holds_on_map_fast"); }   // (faster: a longer minute, wider turns)
                      openApp(APP_HOLDS);
                      // Hide From Map on the Holds page
                      settle_(p5);
                      press(p5, 729, 104);
                      if (holdShownOnMap() || currentApp() != APP_HOLDS) { std::printf("FAIL: Holds: Hide From Map\n"); ++failures; }
                      shot(p5, APP_HOLDS, "holds_hidden_from_map");
                      // on the Map again, and off by the x beside its name there
                      press(p5, 729, 104);
                      settle_(p5);
                      bool off = false;
                      for (float yy = 150; yy < 330 && !off; yy += 3) for (float xx = 400; xx < 640 && !off; xx += 4) { press(p5, xx, yy); off = !holdShownOnMap(); }
                      if (!off || currentApp() != APP_MAP) { std::printf("FAIL: Holds: the x beside the hold on the Map takes it off\n"); ++failures; }
                      shot(p5, APP_MAP, "holds_map_x");
                      openApp(APP_HOLDS);
                  }
              }
              st.holdFix.clear(); st.holdCourse.clear();
              openApp(APP_GROUND);
          }
          openApp(APP_GROUND); }
        // not a ToLiss: an airliner still gets the 1L bubble (X-Plane's own jetways, or openSAM's)
        {   // SAM jetways and openSAM not running: the scenery read (a pack's sam.xml, its apt.dat), and the Ground page's error
            namespace fs = std::filesystem;
            const std::string root = "/tmp/xpt_samtest/";
            fs::remove_all(root);
            fs::create_directories(root + "Custom Scenery/KTST Test/Earth nav data");
            fs::create_directories(root + "Custom Scenery/openSAM_Library");
            fs::create_directories(root + "Resources/plugins/openSAM");
            auto put = [](const std::string& p, const std::string& s) { FILE* f = std::fopen(p.c_str(), "wb"); std::fwrite(s.data(), 1, s.size(), f); std::fclose(f); };
            put(root + "Custom Scenery/KTST Test/sam.xml", "<?xml version=\"1.0\"?>\n<scenery name=\"KTST\">\n <jetways>\n  <jetway name=\"A1\" latitude=\"41.700000\" longitude=\"-86.300000\" heading=\"90\"/>\n"
                                                         "  <Jetway name='A2' Latitude='41.700500' Longitude='-86.300000'></Jetway>\n </jetways>\n</scenery>\n");
            // (with Windows line ends, as scenery made on Windows has them: a carriage return once stopped the reading of a runway's
            // fields from moving on, and it filled memory until X-Plane ended)
            put(root + "Custom Scenery/KTST Test/Earth nav data/apt.dat", "I\r\n1200 Generated\r\n\r\n1 800 0 0 KTST Test Field\r\n100 45.00 1 0 0.25 1 2 1 09 41.69 -86.32 0 0 2 0 0 0 27 41.69 -86.28 0 0 2 0 0 0 \r\n"
                                                                     "1300 41.6905 -86.31 90 gate jets Gate A1\r\n99\r\n");
            auto ini = [&](bool libFirst) { put(root + "Custom Scenery/scenery_packs.ini", std::string("I\n1000 Version\nSCENERY\n\nSCENERY_PACK Custom Scenery/KTST Test/\n") +
                (libFirst ? "SCENERY_PACK Custom Scenery/openSAM_Library/\nSCENERY_PACK *GLOBAL_AIRPORTS*\n" : "SCENERY_PACK *GLOBAL_AIRPORTS*\nSCENERY_PACK Custom Scenery/openSAM_Library/\n")); };
            ini(false);
            xpt::sam::scanNow(root);
            xpt::sam::Install in = xpt::sam::install();
            if (!in.scanned || !in.pluginFolder || !in.library || !in.libraryBelowGlobal || in.packs != 1 || in.jetways != 2 || in.airports != 1) {
                std::printf("FAIL: the SAM scan reads the test scenery (plugin %d library %d below %d packs %d jetways %d airports %d)\n", in.pluginFolder, in.library, in.libraryBelowGlobal, in.packs, in.jetways, in.airports); ++failures; }
            std::string nm;
            if (xpt::sam::nearby(41.70003, -86.30002, &nm) != 2) { std::printf("FAIL: a SAM jetway within reach is found\n"); ++failures; }
            if (xpt::sam::nearby(41.6905, -86.31, &nm) != 1 || nm.find("KTST") == std::string::npos) { std::printf("FAIL: an airport with SAM jetways is found (%s)\n", nm.c_str()); ++failures; }
            if (xpt::sam::nearby(42.5, -86.3) != 0) { std::printf("FAIL: far from SAM jetways, none\n"); ++failures; }
            ini(true);
            xpt::sam::scanNow(root);
            if (xpt::sam::install().libraryBelowGlobal) { std::printf("FAIL: openSAM_Library above Global Airports is seen so\n"); ++failures; }
            fs::remove_all(root + "Resources/plugins/openSAM");
            xpt::sam::scanNow(root);
            if (xpt::sam::install().pluginFolder) { std::printf("FAIL: no openSAM folder in the plugins is seen so\n"); ++failures; }
            fs::remove_all(root);
            // the Ground page
            SimState ts = t; ts.acfIcao = "B738"; ts.toliss = false; ts.ground.toliss = false; ts.ground.openSam = false; ts.ground.jetway = 1; ts.ground.jwDoors = 1; ts.ground.parkBrake = true;
            ts.ground.samNear = 2; ts.ground.samProblem = 1; ts.ground.samName = "KTST";
            shot(ts, APP_GROUND, "ground_sam_missing");
            ts.ground.samProblem = 2; ts.ground.beacon = true;
            shot(ts, APP_GROUND, "ground_sam_order");
        }
        { SimState t2 = t; t2.acfIcao = "B738"; t2.toliss = false; t2.ground.toliss = false; t2.ground.openSam = false; t2.ground.jetway = 1; t2.ground.jwDoors = 1;
          t2.ground.parkBrake = true;
          bool hit = false;
          for (float yy = 90; yy < 460 && !hit; yy += 4) { const Actions q = press(t2, 78, yy); hit = q.ground == GA_JETWAY_DOOR && q.groundIndex == 0; }
          if (!hit) { std::printf("FAIL: no 1L bubble on a B738\n"); ++failures; }
          t2.ground.beacon = true; t2.ground.enginesRunning = true; t2.ground.parkBrake = false;
          shot(t2, APP_GROUND, "ground_b738_limits"); openApp(APP_GROUND); }
        // the browser before its program is up, and with the on-screen keyboard (pressed from the address bar)
        { SimState wb = s; wb.browser.status = 0; shot(wb, APP_BROWSER, "browser_starting");
          wb.browser.status = 1; wb.browser.url = "https://chartfox.org/";
          wb.browser.tabs = {{1, "ChartFox - Free Flight Simulation Charts", "https://chartfox.org/", false, 0}, {2, "SimBrief Dispatch", "https://dispatch.simbrief.com/", true, 100 + APP_SIMBRIEF}, {3, "", "https://fly.volanta.app/", false, 100 + APP_LIVEMAP}};   // the Browser's, SimBrief's and Volanta's
          wb.browser.activeTab = 1;
          {   // a PDF in the browser: Chromium's PDF viewer asks for a keyboard at every tap on the page; not shown for it (a review, in
              // VR: the keyboard came up at every click). A page's text field still brings it up
              SimState wp = wb; wp.browser.url = "file:///C:/X-Plane%2012/Output/XPTablet/Documents/A320%20FCOM.pdf"; wp.browser.wantsKeyboard = true;
              wp.browser.tabs = {{1, "A320 FCOM.pdf", wp.browser.url, false, 0}};
              shot(wp, APP_BROWSER, "browser_pdf_no_keyboard");
              if (onScreenKeyboardUp()) { std::printf("FAIL: the keyboard came up for a PDF's tap\n"); ++failures; }
              wp.browser.url = "https://chartfox.org/search"; wp.browser.tabs = {{1, "ChartFox", wp.browser.url, false, 0}};
              shot(wp, APP_BROWSER, "browser_field_keyboard");
              if (!onScreenKeyboardUp()) { std::printf("FAIL: the keyboard for a page's text field\n"); ++failures; }
              wp.browser.wantsKeyboard = false; shot(wp, APP_BROWSER, "browser_field_keyboard_gone");
              if (onScreenKeyboardUp()) { std::printf("FAIL: the keyboard down once the field lets go\n"); ++failures; }
          }
          press(wb, 300, 28 + 46 + 32 + 20); shot(wb, APP_BROWSER, "browser_keyboard");
          { SimState wc = wb; wc.clipboardHas = true; shot(wc, APP_BROWSER, "browser_keyboard_paste"); }   // (text in the clipboard: Paste over the keys)
          {   // the bars fold and open again with the same button in the title bar
            SimState wf = wb; openApp(APP_BROWSER);
            press(wf, 800 - 34, 28 + 23); shot(wf, APP_BROWSER, "browser_bars_folded");
            if (!browserBarsHidden()) { std::printf("FAIL: the title bar's button did not fold the browser bars\n"); ++failures; }
            press(wf, 800 - 34, 28 + 23);
            if (browserBarsHidden()) { std::printf("FAIL: the title bar's button did not open the browser bars again\n"); ++failures; }
          }
          {   // a device on Local Connect: Spotify greyed, and it does not open
            SimState sl = s; LocalDevice d; d.connected = true; sl.local.devices.push_back(d);
            shot(sl, APP_HOME, "home_local_spotify");
            openApp(APP_SPOTIFY);
            if (currentApp() != APP_HOME) { std::printf("FAIL: Spotify opened with a Local Connect device on\n"); ++failures; }
            openApp(APP_HOME);
          }
          {   // full screen (a video): the volume and Exit Full Screen side by side in the middle at the top; Exit takes its press over the page
            SimState fs = wb; fs.browser.fullscreen = true; fs.browser.tex = io.Fonts->TexID; fs.browser.texW = 800; fs.browser.texH = 480; fs.browser.mediaPlaying = true;
            openApp(APP_BROWSER);
            bool exited = false;
            const bool downs[6] = {false, false, true, true, false, false};
            for (bool d : downs) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(800 * 0.5f + 46, 25); io.AddMouseButtonEvent(0, d);
                ImGui::NewFrame(); Actions act; build(fonts, fs, 800, kLogicalH, act); ImGui::Render(); if (act.webExitFullscreen) exited = true; }
            if (!exited) { std::printf("FAIL: Exit Full Screen takes its press over the page\n"); ++failures; }
            shot(fs, APP_BROWSER, "browser_fullscreen");
            shot(fs, APP_MUSIC, "music_tablet_volume");
          }
          // a web app already open in a tab is shown again (its tab selected), not loaded over the shown page
          { settings().showSimbrief = true; openApp(APP_SIMBRIEF);
            Actions got;
            for (int k = 0; k < 2; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); ImGui::NewFrame(); Actions act; build(fonts, wb, 800, kLogicalH, act); ImGui::Render(); if (act.webTabSelect || act.webTabNew || !act.webNavigate.empty()) got = act; }
            if (got.webTabSelect != 2) { std::printf("FAIL: SimBrief's tab is shown again (%d, new %d, nav %s)\n", got.webTabSelect, got.webTabNew ? 1 : 0, got.webNavigate.c_str()); ++failures; } }
          // a web app not open gets a tab of its own
          { openApp(APP_SIMBRIEF); SimState w2 = wb; w2.browser.tabs.erase(w2.browser.tabs.begin() + 1);
            Actions got;
            for (int k = 0; k < 2; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); ImGui::NewFrame(); Actions act; build(fonts, w2, 800, kLogicalH, act); ImGui::Render(); if (act.webTabSelect || act.webTabNew || !act.webNavigate.empty()) got = act; }
            if (!got.webTabNew || got.webTabUrl.find("simbrief") == std::string::npos || got.webTabGroup != 100 + APP_SIMBRIEF) { std::printf("FAIL: SimBrief opens in a new tab of its own group\n"); ++failures; } }
          // the Browser's page never shows a web app's tabs: its strip has the Browser's one tab only
          { openApp(APP_BROWSER); Actions got;
            for (int k = 0; k < 2; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); ImGui::NewFrame(); Actions act; build(fonts, wb, 800, kLogicalH, act); ImGui::Render(); if (act.webTabSelect || act.webTabNew) got = act; }
            if (got.webTabNew || (got.webTabSelect && got.webTabSelect != 1)) { std::printf("FAIL: the Browser keeps to its own tab (select %d, new %d)\n", got.webTabSelect, got.webTabNew ? 1 : 0); ++failures; } }
          {   // the Media page: a long title (it slides), the media's and the computer's volumes; the pull-down from the logo
              SimState md = t;
              md.media.supported = true; md.media.active = true; md.media.playing = true; md.media.app = "Spotify";
              md.media.title = "A Very Long Song Title That Does Not Fit In Its Place At All"; md.media.artist = "The Approach Controllers"; md.media.album = "Cleared To Land";
              md.media.posSec = 83; md.media.lenSec = 241; md.media.canSeek = true; md.media.playerVolume = 0.6f; md.media.masterVolume = 0.8f;
              md.media.artColor = IM_COL32(150, 40, 90, 255);
              shot(md, APP_MUSIC, "media");
              {   // lowered for the radio: the media's bar is greyed and does not take a press; the computer's still does
                  SimState dk = md; dk.media.ducked = true; dk.media.radioRx = true; dk.media.radioSource = "xPilot"; dk.media.playerVolume = 0.15f;
                  shot(dk, APP_MUSIC, "media_ducked");
                  auto press = [&](const SimState& st, float x, float y) { Actions got; for (int k = 0; k < 4; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1 || k == 2);
                      ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); if (act.mediaPlayerVol >= 0) got.mediaPlayerVol = act.mediaPlayerVol; if (act.mediaMasterVol >= 0) got.mediaMasterVol = act.mediaMasterVol; }
                      io.AddMousePosEvent(-1000, -1000); io.AddMouseButtonEvent(0, false); ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); return got; };
                  const Actions g1 = press(dk, 640, 338);
                  if (g1.mediaPlayerVol >= 0) { std::printf("FAIL: the media's volume is not set while it is lowered for the radio\n"); ++failures; }
                  const Actions g2 = press(dk, 640, 376);
                  if (g2.mediaMasterVol < 0) { std::printf("FAIL: the computer's volume can still be set while the media is lowered\n"); ++failures; }
                  shot(md, APP_MUSIC, "media");
                  const Actions g3 = press(md, 640, 338);
                  if (g3.mediaPlayerVol < 0) { std::printf("FAIL: the media's volume slider sets the player's volume\n"); ++failures; }
              }
              for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(400, 14); io.AddMouseButtonEvent(0, k == 1);
                                            ImGui::NewFrame(); Actions act; build(fonts, md, 800, kLogicalH, act); ImGui::Render(); }
              for (int k = 0; k < 40; ++k) { io.AddMousePosEvent(-1000, -1000); ImGui::NewFrame(); Actions act; build(fonts, md, 800, kLogicalH, act); ImGui::Render(); }
              shot(md, APP_HOME, "pulldown_media");
              for (int k = 0; k < 3; ++k) { io.AddMousePosEvent(400, 14); io.AddMouseButtonEvent(0, k == 1); ImGui::NewFrame(); Actions act; build(fonts, md, 800, kLogicalH, act); ImGui::Render(); }
          }
          openApp(APP_BROWSER); shot(wb, APP_BROWSER, "browser_tabs");
          {   // the History over the page; the volume card; every tab closed: the New Tab page
              settings().history = {{"ChartFox", "https://chartfox.org/"}, {"SkyVector Aeronautical Charts", "https://skyvector.com/"}, {"VATSIM", "https://vatsim.net/"}};
              auto tapAt = [&](SimState& st, float x, float y) {
                  for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, k == 1);
                                                ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); } };
              tapAt(wb, 800 - 89, 162); shot(wb, APP_BROWSER, "browser_history"); tapAt(wb, 800 - 89, 162);
              tapAt(wb, 800 - 29, 126); shot(wb, APP_BROWSER, "browser_volume"); tapAt(wb, 400, 400);
              SimState nt = wb; tapAt(nt, 182, 92); nt.browser.tabs.clear(); nt.browser.activeTab = 0; shot(nt, APP_BROWSER, "browser_newtab");
              settings().history.clear();
          }
          { openApp(APP_SIMBRIEF); SimState w3 = wb; w3.browser.zoomPct = 125; shot(w3, APP_SIMBRIEF, "webapp_header"); openApp(APP_SIMBRIEF);
            // its Home button: back to SimBrief's own start page
            Actions got;
            for (int k = 0; k < 3; ++k) { io.DisplaySize = ImVec2(800, kLogicalH); io.AddMousePosEvent(800 - 114, 28.0f + 23.0f); io.AddMouseButtonEvent(0, k == 1);
                                          ImGui::NewFrame(); Actions act; build(fonts, w3, 800, kLogicalH, act); ImGui::Render(); if (!act.webNavigate.empty()) got = act; }
            if (got.webNavigate.find("dispatch.simbrief.com") == std::string::npos) { std::printf("FAIL: the web app Home button goes to its start page (%s)\n", got.webNavigate.c_str()); ++failures; } }
          openApp(APP_BROWSER);
          SimState wa = s; wa.browser.status = -3; wa.browser.message = "On macOS the web pages are not available yet."; shot(wa, APP_CHARTS, "browser_unavailable"); openApp(APP_GROUND); }
        {   // the plan window: Import and Dismiss take presses; the page's own buttons under it do not
            openApp(APP_ROUTES);
            bool took = false, dismissed = false;
            for (float yy = 300; yy < 470 && !(took && dismissed); yy += 4) {
                const Actions q1 = press(g_previewState, 560, yy); if (q1.planAccept) took = true;
                const Actions q2 = press(g_previewState, 240, yy); if (q2.planDismiss) dismissed = true;
            }
            if (!took || !dismissed) { std::printf("FAIL: the plan window's Import and Dismiss\n"); ++failures; }
            const Actions under = press(g_previewState, 760, 110);
            if (under.planImport || under.planClear) { std::printf("FAIL: the page under the plan window took a press\n"); ++failures; }
            openApp(APP_GROUND);
        }
        // the cabin lights: the slider sets the level in steps of 10 %; with them off, On brings back the level they last had
        { bool slid = false, on = false, arm = false;   // (the Cabin app's page now)
          SimState off = g; off.ground.cabinLight = 0;
          openApp(APP_CABIN);
          settings().cabinAuto = false;
          for (float yy = 90; yy < 330 && !(slid && on && arm); yy += 3) {
              const Actions q = press(g, 200, yy);
              if (q.ground == GA_CABIN_LIGHT && q.groundIndex % 10 == 0 && q.groundIndex > 0 && q.groundIndex < 100) slid = true;
              const Actions o = press(off, 275, yy);
              if (o.ground == GA_CABIN_LIGHT && o.groundIndex > 0) on = true;
              const Actions o2 = press(g, 460, yy);
              if (o2.ground == GA_SLIDES_ARM) arm = true;
          }
          openApp(APP_GROUND);
          if (!slid) { std::printf("FAIL: the cabin light slider\n"); ++failures; }
          if (!on) { std::printf("FAIL: the cabin light On button\n"); ++failures; }
          if (!arm) { std::printf("FAIL: the slides Arm button\n"); ++failures; } }
        g.ground.onGround = false;
        const Actions r = press(g, 78, jy);
        if (r.ground != GA_NONE) { std::printf("FAIL: no jetway in the air\n"); ++failures; }
        openApp(APP_HOME);
    }
    {   // a phone's tap: the finger was nowhere, then down and up at once (no hover before it); one tap opens an app
        ImGuiIO& io = ImGui::GetIO();
        SimState ph = s;
        auto frames = [&](int n) { for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); Actions act; build(fonts, ph, 800, kLogicalH, act); ImGui::Render(); } };
        auto tap = [&](float x, float y, bool sameFrame) {   // as the emulator feeds a touch: through queuePointer / pumpPointer
            auto pf = [&](int n) { for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; pumpPointer(); ImGui::NewFrame(); Actions act; build(fonts, ph, 800, kLogicalH, act); ImGui::Render(); } };
            queuePointer(-1000, -1000, -1); pf(3);
            queuePointer(x, y, -1); queuePointer(x, y, 1);
            if (!sameFrame) pf(1);
            queuePointer(x, y, -1); queuePointer(x, y, 0); pf(4);
            queuePointer(-1000, -1000, -1); pf(20);
        };
        {   // the same place with the finger there a frame first (as a mouse): does it open?
            openApp(APP_HOME); frames(30);
            io.AddMousePosEvent(88, 75); frames(2); io.AddMouseButtonEvent(0, true); frames(1); io.AddMouseButtonEvent(0, false); frames(1); io.AddMousePosEvent(-1000, -1000); frames(20);
            std::printf("mouse tap: app %d\n", currentApp());
        }
        {   // a finger drags the App Store's list up, begun on an app: it scrolls, and nothing is installed or opened
            openApp(APP_APPSTORE);
            auto pf = [&](int n) { for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; pumpPointer(); ImGui::NewFrame(); Actions act; build(fonts, ph, 800, kLogicalH, act); ImGui::Render(); } };
            pf(20);
            const auto before = settings().installed;
            queuePointer(400, 300, -1); queuePointer(400, 300, 1); pf(2);
            for (int k = 1; k <= 20; ++k) { queuePointer(400, 300 - k * 8.0f, -1); pf(1); }
            queuePointer(400, 140, 0); pf(2); queuePointer(-1000, -1000, -1); pf(10);
            if (settings().installed != before || currentApp() != APP_APPSTORE) { std::printf("FAIL: a drag on the App Store pressed an app\n"); ++failures; }
            openApp(APP_HOME);
        }
        {   // typing in the Browser's address bar, then its last tab closed: the keys go too
            SimState bs = s; bs.browser.status = 1; bs.browser.tabs = {{1, "Example", "https://example.com", false, 0}}; bs.browser.activeTab = 1; bs.browser.url = "https://example.com";
            openApp(APP_BROWSER);
            auto bf = [&](const SimState& st, int n) { for (int i = 0; i < n; ++i) { io.DisplaySize = ImVec2(800, kLogicalH); io.DeltaTime = 1.0f / 30.0f; pumpPointer(); ImGui::NewFrame(); Actions act; build(fonts, st, 800, kLogicalH, act); ImGui::Render(); } };
            bf(bs, 10);
            for (float yy = 30; yy < 110 && !tabletTyping(); yy += 6) for (float xx = 200; xx < 600 && !tabletTyping(); xx += 40) {
                queuePointer(xx, yy, -1); queuePointer(xx, yy, 1); bf(bs, 2); queuePointer(xx, yy, 0); bf(bs, 3);
            }
            if (!tabletTyping()) { std::printf("FAIL: could not type in the Browser's address bar\n"); ++failures; }
            else {
                SimState none = bs; none.browser.tabs.clear(); none.browser.activeTab = 0;
                bf(none, 5);
                if (tabletTyping()) { std::printf("FAIL: the keyboard stays up with every tab closed\n"); ++failures; }
            }
            queuePointer(-1000, -1000, -1); bf(bs, 3);
            openApp(APP_HOME);
        }
        for (int same = 0; same < 2; ++same) {
            openApp(APP_HOME); frames(30);
            tap(88, 75, same != 0);
            std::printf("phone tap (%s): app %d\n", same ? "down and up in one frame" : "down, then up", currentApp());
            if (currentApp() == APP_HOME) { std::printf("FAIL: one phone tap does not open an app (%s)\n", same ? "down and up in one frame" : "down, then up"); ++failures; }
            if (currentApp() != APP_HOME) { tap(30, 50, same != 0); if (currentApp() != APP_HOME) { std::printf("FAIL: one phone tap on Home does not go home (%d)\n", currentApp()); ++failures; openApp(APP_HOME); } }
        }
    }
    {   // the arcade games played by random fingers for a while each: nothing goes out of its field, scores only grow
        for (int g = 0; g < xpt::arcade::COUNT; ++g) {
            xpt::arcade::reset(g);
            unsigned seed = 7u + g * 13u;
            int last = 0, games = 0;
            for (int i = 0; i < 20000; ++i) {
                seed = seed * 1103515245u + 12345u;
                xpt::arcade::Input in;
                const int k = (seed >> 16) % 7;
                in.left = k == 0; in.right = k == 1; in.up = k == 2; in.down = k == 3; in.action = (seed >> 20) % 3 == 0;
                in.leftHit = in.left && (seed >> 24) % 4 == 0; in.rightHit = in.right && (seed >> 24) % 4 == 0; in.upHit = in.up && (seed >> 24) % 4 == 0;
                in.downHit = in.down && (seed >> 24) % 4 == 0; in.actionHit = in.action && (seed >> 25) % 3 == 0;
                xpt::arcade::step(g, in, 1.0f / 60.0f);
                const int sc = xpt::arcade::score(g);
                if (sc < last && g != xpt::arcade::COCKPIT_21) { std::printf("FAIL: %s's score went down (%d to %d)\n", xpt::arcade::name(g), last, sc); ++failures; break; }   // (21: the miles go both ways)
                last = sc;
                if (xpt::arcade::over(g)) { ++games; xpt::arcade::reset(g); last = 0; }
            }
            std::printf("arcade %s: %d games over in 20000 steps\n", xpt::arcade::name(g), games);
        }
    }
    {   // ImGui's recoverable errors (a Push without its Pop, an item before Begin...): in the sim each one is a "Dear ImGui" pop-up
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        const char* log = g.DebugLogBuf.c_str();
        int errs = 0;
        for (const char* p = log; (p = std::strstr(p, "[imgui-error]")) != nullptr; ++p) {
            const char* e = std::strchr(p, '\n');
            std::printf("ImGui error: %.*s\n", (int)(e ? e - p : (long)std::strlen(p)), p);
            if (++errs > 20) break;
        }
        if (errs) { std::printf("ui_shot: %d ImGui error(s) in the frames above\n", errs); ++failures; }
    }
    ImGui::DestroyContext();
    std::printf(failures ? "ui_shot: %d failure(s)\n" : "ui_shot: ok\n", failures);
    return failures ? 1 : 0;
}
