// XPTablet - the plugin. Puts the tablet (src/tabletui.cpp) in two places:
//   * on the aircraft's own cockpit tablet, in the area of the 3-D panel texture the aircraft reserved for AviTab. XPTablet speaks
//     the interface aircraft already use for that: the AviTab.json file in the aircraft folder, the avitab/panel_* datarefs and the
//     AviTab/* commands. So it appears where AviTab would, with no change to the aircraft.
//   * in a floating window (also a VR window), for aircraft without a tablet.
// If AviTab itself is installed and running, XPTablet leaves that interface to it and only offers the window.
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cfloat>
#include <cstdarg>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <ctime>
#include <fstream>
#include <filesystem>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <thread>
#include <string>
#include <vector>

#include <sstream>
#include <unordered_set>

#include "XPLMDataAccess.h"
#include "XPLMDisplay.h"
#include "XPLMGraphics.h"
#include "XPLMMenus.h"
#include "XPLMPlanes.h"
#include "XPLMPlugin.h"
#include "XPLMProcessing.h"
#include "XPLMUtilities.h"
#include "XPLMSound.h"
#include "XPLMNavigation.h"

#include "aptdat.h"
#include "samscan.h"
#include "crashlog.h"
#include "guard.h"
#include "clipboard.h"
#include "navdata.h"
#include "vatsim.h"
#include "airspace.h"
#include "faa_airspace.h"
#include "localnet.h"
#if defined(XPT_LOCAL_CONNECT)
#include "localmirror.h"
#include "localicons.h"
#include "localpage.h"
#include "localserver.h"
#endif
#include <condition_variable>
#include <deque>
#include "simbrief.h"
#include "chartfox.h"
#include "pdfrender.h"
#include "chartplace.h"
#include "loopback.h"
#include "acars.h"
#include "media.h"
#include "ourairports.h"
#include "stb_image.h"
#include "browser.h"
#include "tiles.h"
#include "mipmaps.h"

#include "imgui.h"
#include "imgui_internal.h"   // (ErrorRecoveryStoreState: the page put back after a caught error)
#include "json_mini.h"
#include "http.h"
#include "metarfetch.h"
#include "metar.h"

// X-Plane 12's METAR call (XPLMGetMETARForAirport), looked up rather than linked so an older X-Plane still loads the plugin
typedef void (*XpMetarFn)(const char*, XPLMFixedString150_t*);
static XpMetarFn xpMetarFn() {
    static int looked = 0;
    static XpMetarFn fn = nullptr;
    if (!looked) {
        looked = 1;
        int xp = 0, xplm = 0; XPLMHostApplicationID host;
        XPLMGetVersions(&xp, &xplm, &host);
        if (xplm >= 400) fn = (XpMetarFn)XPLMFindSymbol("XPLMGetMETARForAirport");
    }
    return fn;
}
static std::string g_xpMetarWant;   // an airport's METAR to ask X-Plane for, in the flight loop
// openSAM's "auto select jetways": as it started (its preferences.xml in Output/openSAM; prefs.prf before that), then as switched in
// its window (Automatic / Manual) since: openSAM saves that only when X-Plane closes, but says it in Log.txt ("Setting automatic jetway
// selection to ON"), which is followed from where it was last read. openSAM has no command or dataref for it.
// openSAM as it tells Log.txt (followed from where it was last read, every 2 s): the selection mode switched in its window, and the
// aircraft's jetway state ("SELECT_JWS": in Manual, waiting for the jetways to be ticked in its window)
struct SamLog { int autoSaid = -1; std::string state; };
static const SamLog& samLog() {
    static double at = -100;
    static long pos = 0;
    static SamLog sl;
    const double now = XPLMGetElapsedTime();
    if (now - at < 2.0) return sl;
    at = now;
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    FILE* fp = std::fopen((std::string(sys) + "Log.txt").c_str(), "rb");
    if (!fp) return sl;
    std::fseek(fp, 0, SEEK_END);
    const long size = std::ftell(fp);
    if (size < pos) { pos = 0; sl = SamLog(); }   // (a new Log.txt: X-Plane started again)
    if (size - pos > (8L << 20)) pos = size - (8L << 20);
    std::fseek(fp, pos, SEEK_SET);
    std::string t((size_t)(size - pos), '\0');
    const size_t n = t.empty() ? 0 : std::fread(&t[0], 1, t.size(), fp);
    std::fclose(fp);
    t.resize(n);
    const size_t lastNl = t.rfind('\n');
    if (lastNl == std::string::npos) return sl;   // (no whole line yet)
    pos += (long)lastNl + 1;
    static const char* kAuto = "Setting automatic jetway selection to ";
    static const char* kNew = "pid=000, new state: ";
    static const char* kTrans = "pid=000, jw state transition, ";
    for (size_t ls = 0; ls < lastNl;) {
        size_t le = t.find('\n', ls);
        if (le == std::string::npos) le = lastNl;
        const std::string line = t.substr(ls, le - ls);
        ls = le + 1;
        if (line.compare(0, 9, "opensam: ") != 0) continue;
        size_t k;
        if ((k = line.find(kAuto)) != std::string::npos) sl.autoSaid = line.compare(k + std::strlen(kAuto), 2, "ON") == 0 ? 1 : 0;
        else if ((k = line.find(kNew)) != std::string::npos) { k += std::strlen(kNew); sl.state = line.substr(k, line.find_first_of(" ,\r", k) - k); }
        else if ((k = line.find(kTrans)) != std::string::npos && (k = line.find("-> ", k)) != std::string::npos) { k += 3; sl.state = line.substr(k, line.find_first_of(" ,\r", k) - k); }
    }
    return sl;
}
static bool samAutoSelect() {
    static double at = -100;
    static bool on = false;
    const int live = samLog().autoSaid;
    if (live >= 0) return live == 1;
    const double now = XPLMGetElapsedTime();
    if (now - at < 5.0) return on;
    at = now;
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    const std::string dir = std::string(sys) + "Output/openSAM/";
    std::string t;
    if (FILE* fp = std::fopen((dir + "preferences.xml").c_str(), "rb")) {
        char buf[4096]; const size_t n = std::fread(buf, 1, sizeof buf - 1, fp); std::fclose(fp); t.assign(buf, n);
        const size_t k = t.find("auto_jetway_select=\"");
        if (k != std::string::npos) { const char c = t[k + 20]; on = c == 't' || c == '1'; }
        return on;
    }
    if (FILE* fp = std::fopen((dir + "prefs.prf").c_str(), "rb")) {   // (legacy: auto season, season, auto select, ...)
        int a = 0, b = 0, c = 0;
        if (std::fscanf(fp, "%i,%i,%i", &a, &b, &c) == 3) on = c != 0;
        std::fclose(fp);
    }
    return on;
}
#include "tabletui.h"
#include "tabrender.h"
#include "version.h"
#include "wxplane_embed.h"
#include "xgse_embed.h"
// (XGSE reads this message as laid out in its own copy of the file: the two must match, field for field)
static_assert(offsetof(XgseEmbedRequest, handled) == 44 && offsetof(XgseEmbedRequest, accentRgb) == 48 && offsetof(XgseEmbedRequest, planCallsign) == 64 && sizeof(XgseEmbedRequest) == 80,
              "xgse_embed.h must match XGSE's");

#if defined(_WIN32)
#include <windows.h>
#define XPT_GL __stdcall
#else
#include <dirent.h>
#include <dlfcn.h>
#include <sys/stat.h>
#define XPT_GL
#endif

namespace {

void logMsg(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    XPLMDebugString((std::string("[XPTablet] ") + buf + "\n").c_str());
}

// ---- C++ errors in X-Plane's callbacks: caught and logged, and the tablet carries on. Uncaught, one would end X-Plane on the spot
// (std::terminate; the crash recorder notes it, but the flight is gone). Each callback is registered as Safe<itself, fallback>::call,
// which returns the fallback when its callback threw (a flight loop: -1, called again next frame; a key: 1, X-Plane's own).
void callbackFailed(const char* what) {
    const char* where = xpt::crashlog::here("");
    xpt::crashlog::here(where);
    static int told = 0;
    if (told < 20) { ++told; logMsg("an error, caught: %s (in %s); the tablet carries on", what, where && *where ? where : "a callback"); }
}
template <auto F, auto Fallback> struct Safe;
template <typename R, typename... A, R (*F)(A...), auto Fallback> struct Safe<F, Fallback> {
    static R call(A... a) {
        try { return F(a...); }
        catch (const std::exception& e) { callbackFailed(e.what()); }
        catch (...) { callbackFailed("(not a std::exception)"); }
        if constexpr (!std::is_void_v<R>) return (R)Fallback;
    }
};

// ---- OpenGL 1.x, looked up at run time from the library X-Plane has loaded (no GL headers or libraries needed to build) --------------
typedef unsigned int GLenum;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLboolean;
const GLenum GL_TEXTURE_2D = 0x0DE1, GL_RGBA = 0x1908, GL_UNSIGNED_BYTE = 0x1401, GL_TEXTURE_MIN_FILTER = 0x2801, GL_TEXTURE_MAG_FILTER = 0x2800,
             GL_LINEAR = 0x2601, GL_VERTEX_ARRAY = 0x8074, GL_COLOR_ARRAY = 0x8076, GL_TEXTURE_COORD_ARRAY = 0x8078, GL_FLOAT = 0x1406,
             GL_TRIANGLES = 0x0004, GL_MODELVIEW = 0x1700, GL_ONE = 0x0001, GL_SRC_ALPHA = 0x0302, GL_ONE_MINUS_SRC_ALPHA = 0x0303, GL_UNPACK_ALIGNMENT = 0x0CF5,
             GL_UNPACK_ROW_LENGTH = 0x0CF2, GL_CULL_FACE = 0x0B44, GL_TEXTURE_WRAP_S = 0x2802, GL_TEXTURE_WRAP_T = 0x2803, GL_CLAMP_TO_EDGE = 0x812F;
const unsigned int GL_CLIENT_VERTEX_ARRAY_BIT = 0x00000002;

struct GL {
    void(XPT_GL* Enable)(GLenum) = nullptr;
    void(XPT_GL* Disable)(GLenum) = nullptr;
    GLboolean(XPT_GL* IsEnabled)(GLenum) = nullptr;
    void(XPT_GL* BlendFunc)(GLenum, GLenum) = nullptr;
    void(XPT_GL* TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) = nullptr;
    void(XPT_GL* TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    void(XPT_GL* TexSubImage2D)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*) = nullptr;   // the browser's pictures (optional)
    void(XPT_GL* DeleteTextures)(GLsizei, const unsigned int*) = nullptr;   // map tiles given back (Settings, Performance; optional)
    void(XPT_GL* PixelStorei)(GLenum, GLint) = nullptr;
    void(XPT_GL* EnableClientState)(GLenum) = nullptr;
    void(XPT_GL* VertexPointer)(GLint, GLenum, GLsizei, const void*) = nullptr;
    void(XPT_GL* TexCoordPointer)(GLint, GLenum, GLsizei, const void*) = nullptr;
    void(XPT_GL* ColorPointer)(GLint, GLenum, GLsizei, const void*) = nullptr;
    void(XPT_GL* DrawArrays)(GLenum, GLint, GLsizei) = nullptr;
    void(XPT_GL* DrawElements)(GLenum, GLsizei, GLenum, const void*) = nullptr;
    void(XPT_GL* MatrixMode)(GLenum) = nullptr;
    void(XPT_GL* PushMatrix)(void) = nullptr;
    void(XPT_GL* PopMatrix)(void) = nullptr;
    void(XPT_GL* Translatef)(float, float, float) = nullptr;
    void(XPT_GL* Scalef)(float, float, float) = nullptr;
    void(XPT_GL* PushClientAttrib)(unsigned int) = nullptr;
    void(XPT_GL* PopClientAttrib)(void) = nullptr;
    void(XPT_GL* Color4f)(float, float, float, float) = nullptr;
    int state = 0;
} gl;

void* glSym(const char* n) {
#if defined(_WIN32)
    HMODULE m = GetModuleHandleA("opengl32.dll");
    if (!m) m = LoadLibraryA("opengl32.dll");
    return m ? (void*)GetProcAddress(m, n) : nullptr;
#elif defined(__APPLE__)
    static void* h = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY);
    void* p = dlsym(RTLD_DEFAULT, n);
    return p ? p : (h ? dlsym(h, n) : nullptr);
#else
    void* p = dlsym(RTLD_DEFAULT, n);
    if (p) return p;
    static void* h = dlopen("libGL.so.1", RTLD_LAZY | RTLD_GLOBAL);
    return h ? dlsym(h, n) : nullptr;
#endif
}
template <class F> bool glGet(F& f, const char* n) { f = (F)glSym(n); return f != nullptr; }
void* glExt(const char* name, const char* older) {   // (newer functions: asked of the driver on Windows; by their older name where the newer is missing)
    for (const char* n : {name, older}) {
        if (!n) continue;
        void* p = nullptr;
#if defined(_WIN32)
        if (HMODULE m = GetModuleHandleA("opengl32.dll")) {
            typedef void*(__stdcall * WglGet)(const char*);
            if (WglGet get = (WglGet)GetProcAddress(m, "wglGetProcAddress")) p = get(n);
            const intptr_t v = (intptr_t)p;
            if (v == 1 || v == 2 || v == 3 || v == -1) p = nullptr;   // (what some drivers answer for "not found")
        }
#endif
        if (!p) p = glSym(n);
        if (p) return p;
    }
    return nullptr;
}

// A texture's picture with its smaller copies (bound already): level 0 as given, then the rest, and the copies' last level set. X-Plane
// 12's OpenGL bridge does not reliably honour the old automatic switch (GL_GENERATE_MIPMAP), so it is never used: a texture whose
// smaller copies were left unfilled shows leftover graphics memory when drawn smaller than it is (the Map zoomed far out: blue
// blotches like cloud cover, 2026-12-17). small: made here (cheap for a map tile or album art, and certain); otherwise the
// driver's glGenerateMipmap (a big chart or page: too slow to halve here on X-Plane's thread), made here only where it is missing.
void uploadMipmapped(int w, int h, const unsigned char* rgba, bool small) {
    static void(XPT_GL* genMips)(GLenum) = nullptr;
    static bool looked = false;
    if (!looked) { looked = true; genMips = (void(XPT_GL*)(GLenum))glExt("glGenerateMipmap", "glGenerateMipmapEXT"); }
    gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    int last = 0;
    if (small || !genMips) {
        last = xpt::eachMipLevel(rgba, w, h, [](int level, int lw, int lh, const unsigned char* px) {
            gl.TexImage2D(GL_TEXTURE_2D, level, (GLint)GL_RGBA, lw, lh, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        });
    } else {
        gl.TexImage2D(GL_TEXTURE_2D, 0, (GLint)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        genMips(GL_TEXTURE_2D);
        for (int ww = w, hh = h; ww > 1 || hh > 1; ww = std::max(1, ww / 2), hh = std::max(1, hh / 2)) ++last;
    }
    gl.TexParameteri(GL_TEXTURE_2D, 0x813C /* GL_TEXTURE_BASE_LEVEL */, 0);
    gl.TexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, last);
}

bool loadGl() {
    if (gl.state == 0) {
        bool ok = true;
        ok &= glGet(gl.Enable, "glEnable"); ok &= glGet(gl.Disable, "glDisable"); ok &= glGet(gl.IsEnabled, "glIsEnabled");
        ok &= glGet(gl.BlendFunc, "glBlendFunc"); ok &= glGet(gl.TexImage2D, "glTexImage2D"); ok &= glGet(gl.TexParameteri, "glTexParameteri");
        ok &= glGet(gl.PixelStorei, "glPixelStorei"); ok &= glGet(gl.EnableClientState, "glEnableClientState");
        ok &= glGet(gl.VertexPointer, "glVertexPointer"); ok &= glGet(gl.TexCoordPointer, "glTexCoordPointer"); ok &= glGet(gl.ColorPointer, "glColorPointer");
        ok &= glGet(gl.DrawArrays, "glDrawArrays"); ok &= glGet(gl.DrawElements, "glDrawElements"); ok &= glGet(gl.MatrixMode, "glMatrixMode"); ok &= glGet(gl.PushMatrix, "glPushMatrix");
        ok &= glGet(gl.PopMatrix, "glPopMatrix"); ok &= glGet(gl.Translatef, "glTranslatef"); ok &= glGet(gl.Scalef, "glScalef");
        ok &= glGet(gl.PushClientAttrib, "glPushClientAttrib"); ok &= glGet(gl.PopClientAttrib, "glPopClientAttrib"); ok &= glGet(gl.Color4f, "glColor4f");
        glGet(gl.TexSubImage2D, "glTexSubImage2D");
        glGet(gl.DeleteTextures, "glDeleteTextures");
        gl.state = ok ? 1 : -1;
        if (!ok) logMsg("OpenGL functions not found, the tablet cannot be drawn");
    }
    return gl.state == 1;
}

// ---- state ---------------------------------------------------------------------------------------------------------------------
const char* kAviTabSignature = "org.solhost.folko.avitab";
const char* kWxPlaneSignature = WXPLANE_SIGNATURE;
const char* kXgseSignature = XGSE_SIGNATURE;

// The cockpit tablet's area on the panel texture, and its switches. These are what the avitab/panel_* datarefs read and write.
int g_panelLeft = 0, g_panelBottom = 0, g_panelWidth = 0, g_panelHeight = 0;
int g_panelEnabled = 0, g_panelPowered = 0;
int g_panelWritesLogged = 0;      // how many of the aircraft's switchings of its tablet were put in the log (the first of each aircraft)
float g_brightness = 1.0f;
float g_mirrorScale = 0;              // Local Connect: the scale a connected device is shown the tablet at (0: none connected)
unsigned g_texChanges = 0;           // counts the pictures given to the graphics card (a web page's, a map tile, a document, a cover): the mirror looks again
double g_lastDeviceDown = -1, g_lastSimDown = -1;   // when a device, and the sim's own mouse, last pressed on the tablet
double g_remotePointerUntil = -1;    // a device's pointer has the tablet until then (the sim's own pointer waits)
bool g_captureClicks = true;   // AviTab.json's panel/disable_capture_window turns this off (the aircraft sends AviTab/click_left itself)
bool g_tookAviTabSig = false;   // XPTablet runs under AviTab's plugin signature (AviTab not installed)
bool g_ownsAviTab = false;     // we registered the avitab/* datarefs and AviTab/* commands (AviTab itself is not running)
bool g_aviTabRunning = false;

ImGuiContext* g_ctx = nullptr;
xpt::Fonts g_fonts;
int g_fontTex = 0;
float g_fontScale = 0;
std::vector<xpt::Batch> g_batches;   // the current frame, clipped, in layout units
int g_frameCycle = -1;
// what the tablet costs X-Plane, a minute at a time (written to Log.txt when it is more than a little: what Plugin Admin's one
// number cannot tell, which part it is): building pages, drawing the kept picture, and the passes that show it
struct PerfTally { double buildMs = 0, picMs = 0; int builds = 0, pics = 0, shows = 0, frames = 0; double since = -1; } g_perf;
unsigned g_batchGen = 0;   // a new picture of the tablet (g_batches) each time it draws itself
// The picture dimmed (the brightness below full): made once per picture and brightness, not every frame. Two: the cockpit's and the
// window's brightness differ.
const std::vector<xpt::Batch>& dimmed(int which, float bright);
float g_logW = 800.0f;               // the layout's width this frame (its height is always xpt::kLogicalH)
std::chrono::steady_clock::time_point g_lastFrame{};
xpt::SimState g_sim;

XPLMWindowID g_win = nullptr;        // the floating window
XPLMWindowID g_capture = nullptr;    // invisible, over the whole screen: catches clicks that land on the cockpit tablet
bool g_captureDown = false;          // a press on the cockpit tablet is being held
int g_winHoverCycle = -10;           // the last sim frame the mouse was over the floating window
float g_winScale = 1.0f;             // screen units per layout unit in the floating window, and where the layout starts in it
float g_winOx = 0, g_winOy = 0;

XPLMDataRef g_drClickX = nullptr, g_drClickY = nullptr, g_drZulu = nullptr, g_drIcao = nullptr, g_drVr = nullptr, g_drUiScale = nullptr, g_drBus = nullptr;
float g_battery = 100.0f;            // the tablet's own battery, percent
int g_wxLogoTex = 0;                 // the WXPlane icon's picture
int g_iconsTex = 0;
int g_logoTex = 0;                   // XPTablet's logo
int g_logoMaskTex = 0;               // the logo in white (drawn in the theme's colours)
xpt::Actions g_pendingGround;        // a press on the Ground page, waiting for the flight loop

// X-Plane's weather at the aircraft, the ground services and the ToLiss doors: looked up once, read in the flight loop
struct SimRefs {
    XPLMDataRef windDir = nullptr, windMs = nullptr, vis = nullptr, temp = nullptr, dew = nullptr, qnh = nullptr, rain = nullptr, alt = nullptr;
    XPLMDataRef cBase = nullptr, cTop = nullptr, cCover = nullptr, aAlt = nullptr, aDir = nullptr, aKt = nullptr, onGround = nullptr;
    XPLMDataRef jwStatus = nullptr, jwDoorStatus = nullptr;            // openSAM: the stand's jetway, and docked by door
    XPLMDataRef slides = nullptr, cabinPerc = nullptr, cabinLevel = nullptr, exitConfig = nullptr;   // ToLiss
    XPLMDataRef cabinAuto = nullptr;   // ToLiss's cabin light auto setting, when its plugin has one (found by name, probeToLiss)
    bool wasDocked[3] = {false, false, false};                         // for opening and closing the doors with the jetways
    bool xpJetway = false;                                             // without openSAM: X-Plane's own jetways, as last pressed
    bool wantDoor[3] = {false, false, false};                          // the doors the user connected (only those open and show docked)
    double xpJetwayT0 = -100;                                          // when X-Plane's own jetways were last sent for, or away (they take a while)
    double jwPressT[3] = {-100, -100, -100};                           // when each door's bubble was last pressed
    bool cabinReady = false, cabinReadyGround = true;                  // ToLiss: Cabin Ready given; on the ground when it was (cleared on takeoff, landing)
    XPLMDataRef jwNumber = nullptr;                                    // openSAM: how many jetways serve the plane
    // openSAM's remote control (5.5 on): mode (0 Manual, 1 Auto, writable), state, its doors, the jetways near them (count, names),
    // each door's jetway (writable: a whole valid map, in the choosing state, chooses them)
    XPLMDataRef samMode = nullptr, samState = nullptr, samNDoor = nullptr, samNJws = nullptr, samNames = nullptr, samMap = nullptr;
    XPLMDataRef samManageXp = nullptr;   // openSAM's "manage XP12 jetways" (0: it leaves X-Plane's own jetways to X-Plane)
    int samPick[3] = {-1, -1, -1};                                     // each door's jetway as chosen on the tablet, -1 none
    std::vector<std::string> samNamesWere;                             // (the jetways the picks are among: another set, the picks go)
    XPLMDataRef landingLights = nullptr, taxiLight = nullptr;          // (the ones BetterPushback watches)
    XPLMDataRef bpStarted = nullptr, bpConnected = nullptr;            // BetterPushback: bp/started, bp/connected
    XPLMDataRef bpPlannerOpen = nullptr, bpPlanComplete = nullptr;     // (1.16 and later) bp/planner_open, bp/plan_complete
    XPLMDataRef bpLift = nullptr;                                      // bp/anim/lift: the tug's cradle, 0 down to 1 up
    XPLMDataRef beacon = nullptr, engRun = nullptr, parkBrake = nullptr, isChocked = nullptr, gs = nullptr, tlParkBrake = nullptr;
    XPLMDataRef paxDoor = nullptr, cargoDoor = nullptr, chocks = nullptr, extPower = nullptr, hpAir = nullptr, lpAir = nullptr;   // ToLiss
    bool probed = false;                                               // what the ToLiss offers has been written to Log.txt
    bool found = false;
} g_refs;
std::vector<XPLMDataRef> g_ownedRefs;
struct Cmd { XPLMCommandRef ref; int id; };
std::vector<Cmd> g_cmds;
XPLMMenuID g_menu = nullptr;
int g_menuItem = -1;
XPLMFlightLoopID g_loop = nullptr;

bool g_cockpitOff = false;   // this aircraft's own tablet left to it (Settings, General; the Plugins menu): the window only
bool panelActive() { return g_ownsAviTab && !g_cockpitOff && g_panelEnabled != 0 && g_panelWidth > 0 && g_panelHeight > 0; }

// Where the tablet's picture goes inside the aircraft's rectangle. AviTab's picture is 800 x 480 and is centred in the rectangle at
// that shape, and aircraft are drawn around exactly that (the ToLiss A320 reserves 1024 x 640 and AviTab fills 1024 x 614 of it; its
// own menu strip meets that picture's top edge). Filling the whole rectangle put our top rows under the aircraft's own artwork.
constexpr float kPanelAspect = 800.0f / 480.0f;
// Its top edge stays where AviTab's is (under the aircraft's own strip); below and at the sides it runs on to the rectangle's edges:
// AviTab's centred picture left a band of the rectangle bare under it (the ToLiss: 13 pixels of whatever the texture held there, a
// grey edge that did not fit the screen, 2026-11-26). The layout takes the picture's shape, a little taller than AviTab's.
// Only a thin band, though: where the rectangle is much taller or wider than AviTab's picture, the aircraft has its own buttons
// there (the Felis 747-200's tablet, 2026-12-02: XPTablet covered its own pages, loading and failures could not be reached).
// So, exactly as AviTab: its picture, centred; only a band of 3 % or less (and 24 pixels at most) is filled to the edge.
void panelPicture(float& l, float& b, float& w, float& h) {
    const float rw = (float)g_panelWidth, rh = (float)g_panelHeight;
    float aw, ah;   // AviTab's picture, centred
    if (rw / rh > kPanelAspect) { ah = rh; aw = std::floor(rh * kPanelAspect); }
    else { aw = rw; ah = std::floor(rw / kPanelAspect); }
    const float bandX = std::floor((rw - aw) * 0.5f), bandY = std::floor((rh - ah) * 0.5f);
    const bool fillX = bandX <= std::min(24.0f, rw * 0.03f), fillY = bandY <= std::min(24.0f, rh * 0.03f);
    const float top = (float)g_panelBottom + bandY + ah;   // (the top: always AviTab's, under the aircraft's own strip)
    l = (float)g_panelLeft + (fillX ? 0.0f : bandX); w = fillX ? rw : aw;
    b = (float)g_panelBottom + (fillY ? 0.0f : bandY); h = top - b;
}

// ---- the cockpit tablet's place: AviTab.json in the aircraft folder ------------------------------------------------------------------
std::string aircraftDir() {
    char file[512] = "", path[2048] = "";
    XPLMGetNthAircraftModel(0, file, path);
    std::string p = path;
    const size_t cut = p.find_last_of("/\\");
    return cut == std::string::npos ? std::string() : p.substr(0, cut + 1);
}

bool readFile(const std::string& path, std::string& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[4096];
    size_t n;
    out.clear();
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    std::fclose(f);
    return true;
}

// A ToLiss aircraft is known by its systems plugin: one with "toliss" in its signature (XP11.ToLiss.A320.systems), loaded from the
// aircraft's own folder. (Plugins in Resources/plugins with ToLiss in their name are add-ons, loaded with every aircraft.)
bool isToLissAircraft() {
    auto lower = [](std::string s) { for (char& c : s) { if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a'); else if (c == '\\') c = '/'; } return s; };
    const std::string dir = lower(aircraftDir());
    if (dir.empty()) return false;
    const int n = XPLMCountPlugins();
    for (int i = 0; i < n; ++i) {
        char name[256] = "", path[1024] = "", sig[256] = "", desc[256] = "";
        const XPLMPluginID id = XPLMGetNthPlugin(i);
        XPLMGetPluginInfo(id, name, path, sig, desc);
        if (lower(sig).find("toliss") != std::string::npos && lower(path).compare(0, dir.size(), dir) == 0) return true;
    }
    return false;
}

// ---- settings, kept in Output/preferences/XPTablet.prf ---------------------------------------------------------------------------------
std::string settingsPath() {
    char p[2048] = "";
    XPLMGetPrefsPath(p);   // .../Output/preferences/Set X-Plane.prf
    std::string s = p;
    const size_t cut = s.find_last_of("/\\");
    return cut == std::string::npos ? std::string() : s.substr(0, cut + 1) + "XPTablet.prf";
}
std::string g_savedSettings;   // the settings as last read or written, so a change of any kind is seen and saved
void loadSettings() {
    std::string text;
    if (!settingsPath().empty() && readFile(settingsPath(), text)) xpt::settingsFromText(text);
    g_savedSettings = xpt::settingsToText();   // (what is in force now: a later difference is a change to save)
}
void saveSettings() {
    const std::string path = settingsPath();
    if (path.empty()) return;
    const std::string text = xpt::settingsToText();
    // written beside it, then put in its place: a crash or a full disk mid-write never leaves the settings empty
    const std::string tmp = path + ".tmp";
    FILE* f = std::fopen(tmp.c_str(), "wb");
    if (!f) { logMsg("cannot write %s", tmp.c_str()); return; }
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    if (std::fclose(f) != 0 || !ok) { std::remove(tmp.c_str()); logMsg("cannot write %s", tmp.c_str()); return; }
    std::remove(path.c_str());   // (Windows will not rename over a file)
    if (std::rename(tmp.c_str(), path.c_str()) != 0) { logMsg("cannot replace %s", path.c_str()); return; }
    g_savedSettings = text;
}
// ---- the update check: once a session, the version on the SkunkCrafts Updater's release (the cfg the updater app reads); newer
// than this one, a notification says so (once, after start-up), as WXPlane does
std::thread g_updTh;
std::atomic<bool> g_updCancel{false};
std::mutex g_updM;
std::string g_updVersion;   // the newer version, "" when none (guarded by g_updM)
bool g_updChecked = false, g_updShown = false;
bool versionNewer(const std::string& a, const std::string& b) {   // a > b, compared number by number ("0.10" > "0.9.2")
    auto parts = [](const std::string& v) {
        std::vector<long> p; long n = -1;
        for (char c : v) { if (std::isdigit((unsigned char)c)) n = (n < 0 ? 0 : n) * 10 + (c - '0'); else if (c == '.') { p.push_back(n < 0 ? 0 : n); n = -1; } else break; }
        if (n >= 0) p.push_back(n);
        return p;
    };
    const std::vector<long> pa = parts(a), pb = parts(b);
    for (size_t i = 0; i < std::max(pa.size(), pb.size()); ++i) {
        const long x = i < pa.size() ? pa[i] : 0, y = i < pb.size() ? pb[i] : 0;
        if (x != y) return x > y;
    }
    return false;
}
void updateCheckStart() {
    if (g_updChecked) return;
    g_updChecked = true;
    g_updCancel = false;
    g_updTh = std::thread(xpt::guarded("update check", []() {
        std::string body, err;
        long status = 0;
        const std::string url = "https://raw.githubusercontent.com/domvid2005/XPTablet/refs/heads/release/XPTablet/skunkcrafts_updater.cfg";
        if (!wx::httpGetCancellable(url, "", body, status, err, 15, 64 * 1024, &g_updCancel) || status != 200) {
            if (!g_updCancel) logMsg("update check: could not read the SkunkCrafts release (%s)", err.empty() ? ("HTTP " + std::to_string(status)).c_str() : err.c_str());
            return;
        }
        std::string ver;
        size_t at = body.find("version|");
        if (at != std::string::npos) {
            at += 8;
            const size_t e = body.find_first_of("\r\n", at);
            ver = body.substr(at, e == std::string::npos ? std::string::npos : e - at);
            while (!ver.empty() && std::isspace((unsigned char)ver.back())) ver.pop_back();
        }
        if (ver.empty()) { logMsg("update check: no version in the SkunkCrafts release"); return; }
        if (versionNewer(ver, XPT_VERSION)) {
            { std::lock_guard<std::mutex> lk(g_updM); g_updVersion = ver; }
            logMsg("update check: XPTablet %s is available on the SkunkCrafts Updater (this is %s)", ver.c_str(), XPT_VERSION);
        } else logMsg("update check: up to date (%s; the SkunkCrafts release is %s)", XPT_VERSION, ver.c_str());
    }));
}
void updateCheckStop() {
    g_updCancel = true;
    if (g_updTh.joinable()) g_updTh.join();
}
// (each frame) the notification, once: after the tablet has started up
void updateNotify() {
    if (g_updShown) return;
    std::string v;
    { std::lock_guard<std::mutex> lk(g_updM); v = g_updVersion; }
    if (v.empty()) return;
    g_updShown = true;
    xpt::notify("Update available", "XPTablet " + v + " is ready in the SkunkCrafts Updater (this is " XPT_VERSION ")", xpt::APP_SETTINGS);
}

extern "C" const unsigned char xpt_asset_notify[];   // the notification chime: 16-bit mono PCM at 48 kHz (assets/notify_48k_mono.pcm)
extern "C" const unsigned int xpt_asset_notify_size;
// The chime, through X-Plane's own sound (its interface bus), at Settings, Media's volume: once for each new notification (and Test)
void chimeStep() {
    static int last = -1;
    const int seq = xpt::chimeSeq();
    if (last < 0) { last = seq; return; }
    if (seq == last) return;
    last = seq;
    if (!xpt::tabletPoweredOn()) return;   // (off or flat: silent)
    const float vol = xpt::settings().notifyVolume;
    if (vol <= 0.001f) return;
    FMOD_CHANNEL* ch = XPLMPlayPCMOnBus((void*)xpt_asset_notify, xpt_asset_notify_size, FMOD_SOUND_FORMAT_PCM16, 48000, 1, 0, xplm_AudioUI, nullptr, nullptr);
    if (ch) XPLMSetAudioVolume(ch, vol);
}
// once a second: saved whenever the settings differ from the file, whether or not the change was flagged
void saveSettingsIfChanged(float dt) {
    static float since = 0;
    since += dt;
    if (since < 1.0f) return;
    since = 0;
    if (xpt::settingsToText() != g_savedSettings) saveSettings();
}

// The aircraft top views: shapes/aircraft_shapes.txt next to the platform folders (XPTablet/<platform>/XPTablet.xpl).
void loadShapesFile() {
    char path[2048] = "";
    XPLMGetPluginInfo(XPLMGetMyID(), nullptr, path, nullptr, nullptr);
    std::string p = path;
    for (int up = 0; up < 2; ++up) { const size_t cut = p.find_last_of("/\\"); if (cut != std::string::npos) p.resize(cut); }
    const std::string file = p + "/shapes/aircraft_shapes.txt";
    std::string text;
    if (!readFile(file, text)) { logMsg("%s not found: aircraft are drawn from their measurements", file.c_str()); return; }
    logMsg("%d aircraft top views (AircraftShapesSVG) read", xpt::loadShapes(text));
}

void loadAircraftConfig() {
    g_panelLeft = g_panelBottom = g_panelWidth = g_panelHeight = 0;
    g_panelEnabled = g_panelPowered = 0;
    g_panelWritesLogged = 0;
    g_captureClicks = true;
    const std::string dir = aircraftDir();
    if (dir.empty()) return;
    // XPTablet.json (same layout) wins, so an aircraft or a user can give XPTablet its own area; then AviTab's file
    for (const char* name : {"XPTablet.json", "AviTab.json", "avitab.json", "Avitab.json"}) {
        std::string text;
        if (!readFile(dir + name, text)) continue;
        wx::Json j;
        const wx::Json* p = wx::parseJson(text, j) ? j.get("panel") : nullptr;
        if (!p) { logMsg("%s%s: no \"panel\" section, ignored", dir.c_str(), name); continue; }
        auto num = [&](const char* k) { const wx::Json* v = p->get(k); return v ? (int)std::lround(v->asNum(0)) : 0; };
        auto flag = [&](const char* k) { const wx::Json* v = p->get(k); return v && ((v->type == wx::Json::Bool && v->b) || (v->type == wx::Json::Num && v->num != 0)); };
        g_panelLeft = num("left"); g_panelBottom = num("bottom"); g_panelWidth = num("width"); g_panelHeight = num("height");
        if (flag("enabled")) g_panelEnabled = g_panelPowered = 1;
        g_captureClicks = !flag("disable_capture_window");
        logMsg("%s: cockpit tablet at %d,%d size %dx%d%s%s", name, g_panelLeft, g_panelBottom, g_panelWidth, g_panelHeight,
             g_panelEnabled ? ", enabled" : ", waits for the aircraft to enable it", g_captureClicks ? "" : ", clicks come from the aircraft");
        return;
    }
    logMsg("no AviTab.json in %s: window only for this aircraft", dir.c_str());
}

// Where on the cockpit tablet the mouse points, in layout units. False when it is not on the tablet.
bool panelPointer(float& x, float& y) {
    if (!panelActive() || !g_panelPowered || !g_drClickX || !g_drClickY) return false;
    const float cx = XPLMGetDataf(g_drClickX), cy = XPLMGetDataf(g_drClickY);
    float l, b, w, h;
    panelPicture(l, b, w, h);
    if (cx < l || cx > l + w || cy < b || cy > b + h) return false;
    x = (cx - l) / w * g_logW;
    y = (b + h - cy) / h * xpt::kLogicalH;
    return true;
}

// ---- the frame --------------------------------------------------------------------------------------------------------------------
void buildFonts(float scale) {
    ImGuiIO& io = ImGui::GetIO();
    g_fonts = xpt::loadFonts(scale);
    unsigned char* px = nullptr;
    int w = 0, h = 0;
    io.Fonts->GetTexDataAsRGBA32(&px, &w, &h);
    if (!g_fontTex) XPLMGenerateTextureNumbers(&g_fontTex, 1);
    XPLMBindTexture2d(g_fontTex, 0);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
    gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.TexImage2D(GL_TEXTURE_2D, 0, (GLint)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    io.Fonts->SetTexID((ImTextureID)(intptr_t)g_fontTex);
    io.Fonts->ClearTexData();
    if (!g_wxLogoTex) {   // the WXPlane icon's picture, with its smaller copies (trilinear: clean at any icon size)
        unsigned int bytes = 0;
        const unsigned char* px = xpt::wxLogoPixels(bytes);
        XPLMGenerateTextureNumbers(&g_wxLogoTex, 1);
        XPLMBindTexture2d(g_wxLogoTex, 0);
        int level = 0, last = 0;
        size_t off = 0;
        for (int n = 256; n >= 1 && off + (size_t)n * n * 4 <= bytes; n /= 2, ++level) {
            gl.TexImage2D(GL_TEXTURE_2D, level, (GLint)GL_RGBA, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, px + off);
            off += (size_t)n * n * 4;
            last = level;
        }
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, last);
    }
    g_fonts.wxLogo = (ImTextureID)(intptr_t)g_wxLogoTex;
    if (!g_logoTex) {   // XPTablet's logo, with its smaller copies (each made from the original at full quality)
        int lw = 0, lh = 0, lv = 0;
        const unsigned char* px = xpt::logoPixels(lw, lh, lv);
        if (px && lw > 0 && lh > 0) {
            XPLMGenerateTextureNumbers(&g_logoTex, 1);
            XPLMBindTexture2d(g_logoTex, 0);
            gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
            size_t off = 0;
            int w = lw, h = lh;
            for (int level = 0; level < lv; ++level) {
                gl.TexImage2D(GL_TEXTURE_2D, level, (GLint)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px + off);
                off += (size_t)w * h * 4;
                w = std::max(1, w / 2); h = std::max(1, h / 2);
            }
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, lv - 1);
            XPLMBindTexture2d(0, 0);
        }
    }
    if (!g_logoMaskTex) {   // the logo in white, the same way
        int lw = 0, lh = 0, lv = 0; float from = 0;
        const unsigned char* px = xpt::logoMaskPixels(lw, lh, lv, from);
        if (px && lw > 0 && lh > 0) {
            XPLMGenerateTextureNumbers(&g_logoMaskTex, 1);
            XPLMBindTexture2d(g_logoMaskTex, 0);
            gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
            size_t off = 0;
            int w = lw, h = lh;
            for (int level = 0; level < lv; ++level) {
                gl.TexImage2D(GL_TEXTURE_2D, level, (GLint)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px + off);
                off += (size_t)w * h * 4;
                w = std::max(1, w / 2); h = std::max(1, h / 2);
            }
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, lv - 1);
            XPLMBindTexture2d(0, 0);
        }
    }
    if (!g_iconsTex) {   // the app icons' atlas, the same way
        int lw = 0, lh = 0, lv = 0;
        const unsigned char* px = xpt::iconsPixels(lw, lh, lv);
        if (px && lw > 0 && lh > 0) {
            XPLMGenerateTextureNumbers(&g_iconsTex, 1);
            XPLMBindTexture2d(g_iconsTex, 0);
            gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
            size_t off = 0;
            int w = lw, h = lh;
            for (int level = 0; level < lv; ++level) {
                gl.TexImage2D(GL_TEXTURE_2D, level, (GLint)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px + off);
                off += (size_t)w * h * 4;
                w = std::max(1, w / 2); h = std::max(1, h / 2);
            }
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, 0x813D /* GL_TEXTURE_MAX_LEVEL */, lv - 1);
            XPLMBindTexture2d(0, 0);
        }
    }
    g_fonts.icons = (ImTextureID)(intptr_t)g_iconsTex;
    g_fonts.logo = (ImTextureID)(intptr_t)g_logoTex;
    g_fonts.logoMask = (ImTextureID)(intptr_t)g_logoMaskTex;
    g_fontScale = scale;
}

// The floating window's geometry and how the layout sits in it. With a cockpit tablet active the window shows the same picture, so
// it keeps the tablet's shape (bars at the sides if the window is another shape); alone, the layout fills the window.
bool inVr() { return g_drVr && XPLMGetDatai(g_drVr) != 0; }

void windowLayout(float& ww, float& wh) {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(g_win, &l, &t, &r, &b);
    ww = (float)std::max(1, r - l); wh = (float)std::max(1, t - b);
}

// ---- the web browser ---------------------------------------------------------------------------------------------------------
// xptbrowser runs X-Plane's own Chromium (Resources/dlls/64/cef/<platform>) outside X-Plane, started the first time a web page
// is shown and kept running (logins and open pages stay) until the plugin is disabled. Its pictures become one texture.
int g_webTex = 0, g_webTexW = 0, g_webTexH = 0;
int g_webViewW = 0, g_webViewH = 0;
float g_webViewScale = 0;
bool g_webTried = false;
bool g_webShown = false;
int g_webVisSent = -1;          // what Chromium was last told (CMD_VISIBLE): 1 a web page on screen, 0 none, -1 nothing yet
double g_webSeenAt = -1;        // when a web page was last on screen (Settings, Performance: unseen pages are closed)
double g_lastBuildAt = -1;      // when the tablet last drew itself (not drawn: nothing of it is on screen)
std::vector<std::string> g_webReopen;   // the Browser's own tabs when the pages were closed unused: opened again with the browser
bool g_wantKeys = false;   // the floating window takes the keyboard (a web page or a text field is shown)

bool fileExists(const std::string& p) { FILE* f = std::fopen(p.c_str(), "rb"); if (f) std::fclose(f); return f != nullptr; }
void makeDirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); ++i) {
        if (i < path.size() && path[i] != '/' && path[i] != '\\') continue;
        const std::string d = path.substr(0, i);
#if defined(_WIN32)
        CreateDirectoryA(d.c_str(), nullptr);
#else
        mkdir(d.c_str(), 0755);
#endif
    }
}
std::string pluginFolder() {   // .../plugins/XPTablet (the platform folder's parent)
    char path[2048] = "";
    XPLMGetPluginInfo(XPLMGetMyID(), nullptr, path, nullptr, nullptr);
    std::string p = path;
    for (int up = 0; up < 2; ++up) { const size_t cut = p.find_last_of("/\\"); if (cut != std::string::npos) p.resize(cut); }
    return p;
}

void browserStart() {
    g_webTried = true;
    xpt::BrowserState& b = g_sim.browser;
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    const std::string root = sys;
  #if defined(__APPLE__)
    // X-Plane's CEF is a framework: in X-Plane.app (whatever the app is called), or with the other platforms' under Resources/dlls
    std::vector<std::string> fws;
    if (DIR* d = opendir(root.c_str())) {
        while (const dirent* e = readdir(d)) {
            const std::string n = e->d_name;
            if (n.size() > 4 && n.compare(n.size() - 4, 4, ".app") == 0) fws.push_back(n + "/Contents/Frameworks/Chromium Embedded Framework.framework");
        }
        closedir(d);
    }
    std::sort(fws.begin(), fws.end(), [](const std::string& x, const std::string& y) { return (x.compare(0, 11, "X-Plane.app") == 0) > (y.compare(0, 11, "X-Plane.app") == 0); });
    for (const char* c : {"Resources/dlls/64/cef/mac/Chromium Embedded Framework.framework", "Resources/dlls/64/cef/Chromium Embedded Framework.framework",
                          "Resources/dlls/64/Chromium Embedded Framework.framework"}) fws.push_back(c);
    std::vector<const char*> cands;
    for (const std::string& c : fws) cands.push_back(c.c_str());
    const char* lib = "/Chromium Embedded Framework";
    const std::string helper = pluginFolder() + "/mac_x64/xptbrowser.app/Contents/MacOS/xptbrowser";
  #elif defined(_WIN32)
    const char* cands[] = {"Resources/dlls/64/cef/win", "Resources/dlls/64/cef"};
    const char* lib = "/libcef.dll";
    const std::string helper = pluginFolder() + "/win_x64/xptbrowser.exe";
  #else
    const char* cands[] = {"Resources/dlls/64/cef/lin", "Resources/dlls/64/cef/linux", "Resources/dlls/64/cef", "Resources/dlls/64"};
    const char* lib = "/libcef.so";
    const std::string helper = pluginFolder() + "/lin_x64/xptbrowser";
  #endif
    std::string cef;
    for (const char* c : cands) if (fileExists(root + c + lib)) { cef = root + c; break; }
  #if defined(__APPLE__)
    if (cef.empty()) {
        b.status = -3; b.message = "X-Plane's Chromium (Chromium Embedded Framework) was not found in X-Plane.app.";
        logMsg("browser: %s Looked in:", b.message.c_str());
        for (const char* c : cands) logMsg("browser:   %s%s", root.c_str(), c);
        return;
    }
  #else
    if (cef.empty()) { b.status = -3; b.message = "X-Plane's Chromium (libcef) was not found under Resources/dlls/64/cef."; logMsg("browser: %s", b.message.c_str()); return; }
  #endif
    if (!fileExists(helper)) { b.status = -1; b.message = "xptbrowser is missing from the plugin folder; reinstall XPTablet."; logMsg("browser: %s not found", helper.c_str()); return; }
    const std::string out = root + "Output/XPTablet/browser";
    makeDirs(out);
    std::string err;
    if (!xpt::browser::start(helper, cef, out, err)) { b.status = -1; b.message = err; logMsg("browser: %s", err.c_str()); return; }
    b.status = 0; b.message.clear();
    g_webViewW = g_webViewH = 0; g_webViewScale = 0;
    logMsg("browser: started with CEF from %s, profile %s", cef.c_str(), out.c_str());
}

void browserStop() {
    if (xpt::browser::started()) xpt::browser::stop();
    g_sim.browser = xpt::BrowserState();
    g_webTexW = g_webTexH = 0;
    g_webTried = false;
    g_webVisSent = -1;
}
// Settings, Performance: the pages closed when none has been on screen for that long (nor plays a sound). The Browser's own tabs are
// noted, to open again when the browser starts next; the web apps open their own page as they always do.
void browserIdleStep() {
    namespace br = xpt::browser;
    if (!br::started()) return;
    const double now = XPLMGetElapsedTime();
    const bool onScreen = g_webShown && g_lastBuildAt >= 0 && now - g_lastBuildAt < 0.5;
    if (onScreen) g_webSeenAt = now;
    if (!onScreen && g_webVisSent == 1) { br::push(xptb::CMD_VISIBLE, 0); g_webVisSent = 0; }   // (the tablet put away, its window shut)
    const int mins = xpt::settings().webCloseMin;
    if (mins <= 0 || onScreen || br::mediaPlaying() || g_webSeenAt < 0 || now - g_webSeenAt < mins * 60.0) return;
    g_webReopen.clear();
    for (const xpt::BrowserState::Tab& t : g_sim.browser.tabs) if (t.group == 0 && !t.url.empty() && t.url.compare(0, 6, "about:") != 0) g_webReopen.push_back(t.url);
    logMsg("browser: no web page seen for %d minutes, closed (Settings, Performance)", mins);
    browserStop();
    g_webSeenAt = -1;
}

// After each UI build: start the browser when a page wants it, send it what happened, and take its newest picture.
void browserStep(const xpt::Actions& act) {
    namespace br = xpt::browser;
    xpt::BrowserState& b = g_sim.browser;
    if (act.webRetry) browserStop();
    if (act.webShown && !br::started() && !g_webTried) browserStart();
    if (br::started() && g_webVisSent != (act.webShown ? 1 : 0)) { br::push(xptb::CMD_VISIBLE, act.webShown ? 1 : 0); g_webVisSent = act.webShown ? 1 : 0; }
    if (br::started() && br::state() == 1 && !g_webReopen.empty()) {   // the Browser's tabs, as they were when the pages were closed unused
        for (const std::string& u : g_webReopen) br::push(xptb::CMD_TAB_NEW, 0, 0, 0, 0, 0, u);
        g_webReopen.clear();
    }
    if (!br::started()) return;
    br::heartbeat();
    const int st = br::state();
    if (st == -1) { if (b.status != -1) logMsg("browser: %s", br::error().c_str()); b.status = -1; b.message = br::error(); b.tex = 0; return; }
    b.status = st == 1 ? 1 : 0;
    if (act.webShown) {   // the view's size, in layout units; the picture is drawn at the tablet's pixels per unit
        const int w = (int)std::lround(act.webW), h = (int)std::lround(act.webH);
        const float sc = std::max(1.0f, std::min(inVr() ? 3.0f : 2.0f, g_fontScale));
        if (w > 0 && h > 0 && (w != g_webViewW || h != g_webViewH || std::fabs(sc - g_webViewScale) > 0.01f)) {
            g_webViewW = w; g_webViewH = h; g_webViewScale = sc;
            br::push(xptb::CMD_RESIZE, w, h, 0, 0, sc);
        }
    }
    for (const xpt::Actions::WebEvent& e : act.web) {
        if (e.type == xptb::CMD_KEY) br::push(e.type, 0, 0, e.code, (int)e.x);
        else if (e.type == xptb::CMD_CHAR) br::push(e.type, 0, 0, e.code);
        else br::push(e.type, (int)e.x, (int)e.y, e.code, e.code2, e.ctrl ? 1.0f : 0.0f);
    }
    if (!act.webNavigate.empty()) br::push(xptb::CMD_NAVIGATE, 0, 0, 0, 0, 0, act.webNavigate);
    if (!act.webFind.empty()) br::push(xptb::CMD_FIND, 0, 0, 0, 0, 0, act.webFind);
    switch (act.webNav) {
    case 1: br::push(xptb::CMD_BACK); break;
    case 2: br::push(xptb::CMD_FORWARD); break;
    case 3: br::push(xptb::CMD_RELOAD); break;
    case 4: br::push(xptb::CMD_STOP); break;
    default: break;
    }
    if (act.webTabNew) br::push(xptb::CMD_TAB_NEW, 0, act.webTabGroup, 0, 0, 0, act.webTabUrl);
    if (act.webZoom == 3) br::push(xptb::CMD_ZOOM, 3, act.webZoomPct);
    else if (act.webZoom) br::push(xptb::CMD_ZOOM, act.webZoom == 2 ? 0 : act.webZoom);
    {   // the Browser's media volume: as set (silent while the tablet is off or flat), sent when it changes and when the browser starts
        static int sent = -1;
        if (g_sim.browser.status != 1) sent = -1;
        else {
            const int want = xpt::tabletPoweredOn() ? (act.webVolume >= 0 ? act.webVolume : (int)std::lround(xpt::settings().browserVolume * 100)) : 0;
            if (want != sent) { sent = want; br::push(xptb::CMD_MEDIA_VOLUME, want); }
        }
    }
    {   // web pages start larger in VR (Settings, Performance): sent when it changes, and when the browser starts
        static int sent = -1;
        if (g_sim.browser.status != 1) sent = -1;
        else {
            const int want = inVr() && xpt::settings().vrBigWeb ? 145 : 100;
            if (want != sent) { sent = want; br::push(xptb::CMD_BASE_ZOOM, want); }
        }
    }
    if (act.webExitFullscreen) br::push(xptb::CMD_EXIT_FULLSCREEN);
    if (act.webEdit) br::push(xptb::CMD_EDIT, act.webEdit);
    if (act.paste) { std::string t; if (xpt::clipboard::get(t)) xpt::pasteText(t); }
    {   // the clipboard: whether it holds text, looked at while typing (the keyboard offers Paste)
        static float lookedAt = -100;
        const float now = XPLMGetElapsedTime();
#if defined(_WIN32)
        const float every = 0.5f;
#else
        const float every = 1.5f;   // (asked through a small program: less often)
#endif
        const bool typing = xpt::tabletTyping() || xpt::webTyping();
        if (!typing) g_sim.clipboardHas = false;
        else if (now - lookedAt > every) { lookedAt = now; g_sim.clipboardHas = xpt::clipboard::hasText(); }
    }
    if (act.webTabSelect) br::push(xptb::CMD_TAB_SELECT, act.webTabSelect);
    if (act.webTabClose) br::push(xptb::CMD_TAB_CLOSE, act.webTabClose);
    bool loading = false, back = false, fwd = false, kbd = false;
    std::vector<br::TabInfo> tabs;
    int active = 0, zoom = 100;
    bool full = false;
    bool zAuto = true;
    if (br::info(b.url, b.title, loading, back, fwd, kbd, tabs, active, zoom, full, &zAuto)) {
        b.zoomPct = zoom; b.fullscreen = full; b.zoomAuto = zAuto; b.mediaPlaying = br::mediaPlaying();
        b.loading = loading; b.canBack = back; b.canForward = fwd; b.wantsKeyboard = kbd;
        b.tabs.clear();
        for (const br::TabInfo& t : tabs) b.tabs.push_back({t.id, t.title, t.url, t.loading, t.group});
        b.activeTab = active;
    }
    const uint8_t* px = nullptr;
    int w = 0, h = 0;
    if (act.webShown && br::frame(px, w, h)) {   // (no page on screen: no picture taken, none copied to the graphics card)
        if (!g_webTex) XPLMGenerateTextureNumbers(&g_webTex, 1);
        XPLMBindTexture2d(g_webTex, 0); ++g_texChanges;
        gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
        if (w != g_webTexW || h != g_webTexH || !gl.TexSubImage2D) {
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexImage2D(GL_TEXTURE_2D, 0, (GLint)GL_RGBA, w, h, 0, 0x80E1 /* GL_BGRA */, GL_UNSIGNED_BYTE, px);
            g_webTexW = w; g_webTexH = h;
        } else {
            gl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, 0x80E1, GL_UNSIGNED_BYTE, px);
        }
        XPLMBindTexture2d(0, 0);
        br::done();
        b.tex = (ImTextureID)(intptr_t)g_webTex;
        b.texW = w; b.texH = h;
    }
}

// ---- the map: tiles as textures, and X-Plane's airports ---------------------------------------------------------------------
// Tiles are fetched and decoded on threads of their own (src/tiles.cpp); here they become textures, at most kMaxTileTex of them,
// the least recently drawn given to new tiles. The airport index is built the first time the Map page is shown.
constexpr size_t kMaxTileTex = 320;      // the map's tiles kept on the graphics card (about 85 MB with their smaller copies)
constexpr size_t kMaxTileTexLow = 96;    // with Reduced Memory Use (Settings, Performance)
size_t maxTileTex() { return xpt::settings().lowMemory ? kMaxTileTexLow : kMaxTileTex; }
struct TileTex { int tex = 0; int used = 0; };
std::map<xpt::tiles::Key, TileTex> g_tileTex;
std::vector<xpt::tiles::Key> g_tileWants;
bool g_mapStarted = false;
bool g_ourAirportsStarted = false;
std::thread g_docThread;   // reads a picture for the Documents page
std::thread g_sbThread;    // fetches the SimBrief plan

ImTextureID tileTexture(int src, int z, int x, int y, bool request) {
    const xpt::tiles::Key k{src, z, x, y};
    auto it = g_tileTex.find(k);
    if (it != g_tileTex.end()) { it->second.used = XPLMGetCycleNumber(); return (ImTextureID)(intptr_t)it->second.tex; }
    if (request && g_tileWants.size() < 64) g_tileWants.push_back(k);
    return 0;
}

void mapStart() {
    if (g_mapStarted) return;
    g_mapStarted = true;
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    const std::string root = sys;
    makeDirs(root + "Output/XPTablet/tiles/");
    xpt::tiles::start(root + "Output/XPTablet/tiles");
    xpt::aptdat::start(root);   // (the navaids, fixes and airways: once the Map is opened, navStart)
    logMsg("map: tiles cached in Output/XPTablet/tiles; reading X-Plane's airports");
}
// X-Plane's navaids, fixes and airways (tens of megabytes): read when the Map is first opened, not at the start; with Reduced Memory
// Use put away again (with the map's tile textures) once the Map has not been on screen for 5 minutes
bool g_navStarted = false;
double g_mapSeenAt = -1;
void navStart() {
    if (g_navStarted) return;
    g_navStarted = true;
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    xpt::navdata::start(sys);
}
void mapPutAway() {
    if (g_navStarted) { xpt::navdata::stop(); g_navStarted = false; }
    decltype(g_sim.map.navaids)().swap(g_sim.map.navaids); decltype(g_sim.map.fixes)().swap(g_sim.map.fixes);
    if (gl.DeleteTextures) for (auto& kv : g_tileTex) { const unsigned int id = (unsigned int)kv.second.tex; gl.DeleteTextures(1, &id); }
    if (gl.DeleteTextures) g_tileTex.clear();
    logMsg("map: unused 5 minutes, its navaids, fixes and tiles put away (Reduced Memory Use)");
}
void cacheStop();   // (below: the cache's counter)
void mapStop() {
    cacheStop();
    if (!g_mapStarted) return;
    xpt::tiles::stop();
    xpt::aptdat::stop();
    xpt::navdata::stop();
    g_navStarted = false;
    if (g_sbThread.joinable()) g_sbThread.join();
    g_mapStarted = false;
    xpt::ourairports::stop();
    g_ourAirportsStarted = false;
    xpt::vatsim::stop();
    xpt::airspace::stop();
    xpt::faasp::stop();
    if (g_docThread.joinable()) g_docThread.join();
    g_sim.map.airports.clear();
    g_sim.map.airportPoints.clear();
}

// After each UI build: what the map asked for, and the tiles that arrived (a few per frame, so no frame takes long)
// true once every secs (by the clock: the tablet is not drawn every frame, so a check on one frame number in N may never come)
bool every(float& last, float secs) { const float now = XPLMGetElapsedTime(); if (now - last < secs) return false; last = now; return true; }
void mapStep(const xpt::Actions& act) {
    // the airports' runways round the aircraft are wanted for the runway collision alert, map or no map: on the ground or
    // low (under 3000 ft above it), the airport index starts, and when the map is not on screen its view is the aircraft
    const xpt::MapState& ms = g_sim.map;
    const bool nearGround = ms.havePos && (ms.onGround || ms.aglFt < 3000) && xpt::settings().notifyTcas;
    if (act.mapShown || (nearGround && XPLMGetElapsedTime() > 20)) mapStart();
    if (!g_mapStarted) return;
    if (!act.mapShown && nearGround) {
        xpt::aptdat::setView(ms.lat, ms.lon, 4.0, 0.0, true);
        static float t1 = -100;
        if (every(t1, 0.5f)) {
            int n = 0;
            static std::vector<xpt::AptPoint> pts;
            static unsigned gen = 0;   // (copied only when they've changed)
            xpt::aptdat::get(g_sim.map.airports, pts, g_sim.map.aptIndexing, n, &gen);
        }
    }
    if (act.mapShown) { navStart(); g_mapSeenAt = XPLMGetElapsedTime(); }
    else if (xpt::settings().lowMemory && (g_navStarted || !g_tileTex.empty()) && g_mapSeenAt >= 0 && XPLMGetElapsedTime() - g_mapSeenAt > 300) { mapPutAway(); g_mapSeenAt = -1; }
    if (act.mapShown) {
        xpt::tiles::want(g_tileWants);
        xpt::aptdat::setView(act.mapLat, act.mapLon, act.mapLayoutNm, act.mapPointNm, act.mapLayouts, act.mapPointMinFt);
        xpt::navdata::setView(act.mapLat, act.mapLon, act.mapNavNm, act.mapFixNm);
        static float t2 = -100;
        if (every(t2, 0.12f)) {
            int n = 0;
            static unsigned aptGen = 0, navGen = 0;   // (copied only when they've changed)
            xpt::aptdat::get(g_sim.map.airports, g_sim.map.airportPoints, g_sim.map.aptIndexing, n, &aptGen);
            g_sim.map.aptCount = n;
            xpt::navdata::get(g_sim.map.navaids, g_sim.map.fixes, &navGen);
        }
    }
    g_tileWants.clear();
    { std::string note; while (xpt::tiles::takeNote(note)) logMsg("%s", note.c_str()); }   // (the FAA's charts: how their tiles came)
    xpt::tiles::Tile t;
    for (int k = 0; k < 6 && xpt::tiles::take(t); ++k) {
        if (t.failed || t.w <= 0 || t.h <= 0 || g_tileTex.count(t.key)) continue;
        int tex = 0;
        while (g_tileTex.size() > maxTileTex() && gl.DeleteTextures) {   // (Reduced Memory Use just switched on: down to its size)
            auto old = g_tileTex.begin();
            for (auto it = g_tileTex.begin(); it != g_tileTex.end(); ++it) if (it->second.used < old->second.used) old = it;
            const unsigned int id = (unsigned int)old->second.tex;
            gl.DeleteTextures(1, &id);
            g_tileTex.erase(old);
        }
        if (g_tileTex.size() < maxTileTex()) {
            XPLMGenerateTextureNumbers(&tex, 1);
        } else {   // the texture of the tile drawn longest ago
            auto old = g_tileTex.begin();
            for (auto it = g_tileTex.begin(); it != g_tileTex.end(); ++it) if (it->second.used < old->second.used) old = it;
            tex = old->second.tex;
            g_tileTex.erase(old);
        }
        XPLMBindTexture2d(tex, 0); ++g_texChanges;
        // shown smaller than they are (a zoom between levels, a big picture fitted): with their smaller copies (uploadMipmapped)
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
        uploadMipmapped(t.w, t.h, t.rgba.data(), true);
        XPLMBindTexture2d(0, 0);
        g_tileTex[t.key] = {tex, XPLMGetCycleNumber()};
    }
}

// ---- the SimBrief flight plan (the Flight Plan page, and the route on the map) ---------------------------------------------------
// The user's latest plan, from SimBrief's public fetcher with the saved pilot ID, on a thread, when Import is pressed (and every two
// minutes, quietly). X-Plane never waits on it: a fetch asked for while one is on its way waits its turn (g_sbPending) and starts when
// that one has finished, instead of the main thread joining a thread still downloading (up to 25 s of a frozen sim, 2026-11-27).
std::mutex g_sbMx;
bool g_sbDone = false;            // (under g_sbMx) a fetch has finished: its plan, the ID it asked with and whether it was quiet
xpt::FlightPlan g_sbPlan;
std::string g_sbPlanUser;
bool g_sbPlanQuiet = false;
std::atomic<bool> g_sbRunning{false};   // a fetch is on its way (cleared, under g_sbMx, as it finishes)
struct SbPending { bool want = false; std::string user; bool quiet = true; } g_sbPending;   // the next fetch, waiting its turn

// quiet: the 2-minute check (not Import): nothing is shown unless the plan is new
void simbriefFetch(const std::string& user, bool quiet = false) {
    if (!quiet) { g_sim.plan.busy = true; g_sim.plan.status = "Asking SimBrief..."; }
    if (g_sbRunning) {   // one is on its way: this one after it (an Import waiting is not turned into a quiet check)
        const bool importWaiting = g_sbPending.want && !g_sbPending.quiet;
        g_sbPending.want = true; g_sbPending.user = user; g_sbPending.quiet = quiet && !importWaiting;
        return;
    }
    if (g_sbThread.joinable()) g_sbThread.join();   // (finished: it cleared g_sbRunning as its last step, so this does not wait)
    g_sbRunning = true;
    g_sbThread = std::thread(xpt::guarded("SimBrief", [user, quiet] {
        xpt::FlightPlan p;
        try {
            const std::string url = xpt::simbriefUrl(user);
            std::string body, err;
            long code = 0;
            if (!wx::httpGet(url, body, code, err, 25, 32u << 20)) {
                p.status = code == 400 ? "SimBrief has no plan for that ID" : "SimBrief could not be reached";
            } else {
                p = xpt::parseSimbrief(body);
            }
        } catch (const std::exception& e) {   // (caught here, not only by guarded: the page must hear that the fetch has ended)
            p = xpt::FlightPlan(); p.status = "SimBrief's answer could not be read";
            xpt::crashlog::threadFailed("SimBrief", e.what());
        } catch (...) {
            p = xpt::FlightPlan(); p.status = "SimBrief's answer could not be read";
            xpt::crashlog::threadFailed("SimBrief", "(not a std::exception)");
        }
        std::lock_guard<std::mutex> lk(g_sbMx);
        g_sbPlan = std::move(p); g_sbPlanUser = user; g_sbPlanQuiet = quiet; g_sbDone = true;
        g_sbRunning = false;
    }));
}

// The plan's route for the map: the departure, its fixes, the destination
void planToRoute() {
    xpt::routeWithProcedures(g_sim.plan, g_sim.map.procedures, g_sim.map);   // (SimBrief's legs, or with the procedures changed)
}

// ---- ChartFox: the pilot's account (OAuth 2.0 with PKCE: no client secret here) and the Charts app's lists and files -------------
// One worker sends ChartFox's requests, in turn; X-Plane never waits on it. The token is kept in Output/XPTablet/chartfox.json
// (this computer only, like the browser's sign-ins) and renewed when it runs out; never written to the log.
// 1 the sign-in's code (a code, b PKCE verifier), 2 the pilot's name, 3 an airport's charts (a icao), 4 a chart (a id), 5 a report (a chart id,
// b its JSON), 6 a geo-referenced chart drawn (chart: its file and geo-references; lat, lon: its airport, to check them by; b "map":
// for the Map), 7 a chart's details for the Map (a id; then drawn), 8 a PDF opened for the tablet's viewer (a its key, chart: its
// file), 9 a page of it drawn (page, level, turns, night), 10 a PDF closed
static bool g_mapChartNight = false;   // the chart on the Map drawn in night colours
struct CfJob {
    int kind = 0; std::string a, b; xpt::chartfox::ChartFile chart; double lat = 0, lon = 0; bool havePos = false;
    int page = 0, level = 0, turns = 0; bool night = false;   // (9: the page, its size, its turn, night colours)
    CfJob() = default;
    CfJob(int k, std::string a1, std::string b1, xpt::chartfox::ChartFile c = xpt::chartfox::ChartFile()) : kind(k), a(std::move(a1)), b(std::move(b1)), chart(std::move(c)) {}
};
struct CfResult {
    int kind = 0;
    bool ok = false, signedOut = false;   // signedOut: the token is gone (refused, not renewable): signed out
    bool reportDenied = false;            // a report refused: the sign-in does not allow them
    xpt::pdf::Raster raster;              // 6: the chart's page drawn
    int page = 1;
    int slot = 0;                         // 6: for the Charts app (0) or the Map (1)
    std::vector<int> turns;               // 8: each page's turn, and its size as drawn
    std::vector<float> pageW, pageH;
    bool missing = false;                 // 8: PDFium is not there
    int level = 0; bool night = false;    // 9
    std::vector<xpt::chartfox::GeoRef> geos;   // 6: that page's geo-references
    int main = -1;
    bool geoOk = false;
    std::string id;
    std::string error, user;
    xpt::chartfox::AirportCharts list;
    xpt::chartfox::ChartFile chart;
};
struct CfToken { std::string access, refresh, user; long long expiresAt = 0; };
std::mutex g_cfMx;
std::condition_variable g_cfCv;
std::deque<CfJob> g_cfQ;
std::deque<CfResult> g_cfOut;
CfToken g_cfTok;                  // (under g_cfMx)
std::thread g_cfThread;
std::atomic<bool> g_cfStop{false};
std::string g_cfFile, g_cfVerifier, g_cfState;
std::string g_cfPdfium;           // PDFium's library, in the plugin's platform folder (set on the main thread before the worker starts)
std::string g_cfXpRoot;           // X-Plane's folder (its CIFP: the runways a chart is placed by)
struct CfPlaced { bool ok = false; xpt::chartfox::GeoRef geo; std::string how; int theirsRw = -1, rwCount = 0, drawn = 0; };   // (theirs: ChartFox's checked by its runways)
std::map<std::string, CfPlaced> g_cfPlaced;   // (worker) charts placed by XPTablet (chartplace), by chart id
std::map<std::string, xpt::chartfox::ChartFile> g_cfCharts;   // (main thread) the charts opened: their files and geo-references
std::deque<std::pair<std::string, std::string>> g_cfPdfs;    // (worker) the last few charts' PDFs, by chart id
double g_cfSignInAt = 0;

long long cfNow() { return (long long)std::time(nullptr); }
std::string cfJsonStr(const std::string& v) {
    std::string o = "\"";
    for (unsigned char c : v) { if (c == '"' || c == '\\') { o += '\\'; o += (char)c; } else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += (char)c; }
    return o + "\"";
}
void cfSave(const CfToken& t) {   // (the worker or the main thread; the file is small)
    if (g_cfFile.empty()) return;
    if (t.access.empty() && t.refresh.empty()) { std::remove(g_cfFile.c_str()); return; }
    std::ofstream out(g_cfFile, std::ios::binary | std::ios::trunc);
    out << "{\"access\":" << cfJsonStr(t.access) << ",\"refresh\":" << cfJsonStr(t.refresh) << ",\"expires\":" << t.expiresAt << ",\"user\":" << cfJsonStr(t.user) << "}\n";
}
CfToken cfLoad() {
    CfToken t;
    std::ifstream in(g_cfFile, std::ios::binary);
    if (!in) return t;
    std::stringstream ss; ss << in.rdbuf();
    wx::Json j;
    if (!wx::parseJson(ss.str(), j) || j.type != wx::Json::Obj) return t;
    if (const wx::Json* v = j.get("access")) t.access = v->asString();
    if (const wx::Json* v = j.get("refresh")) t.refresh = v->asString();
    if (const wx::Json* v = j.get("expires")) t.expiresAt = (long long)v->asNum(0);
    if (const wx::Json* v = j.get("user")) t.user = v->asString();
    return t;
}

// the worker's side: the token renewed (false: it could not be; signedOut when ChartFox refused it)
bool cfRefresh(bool& signedOut) {
    std::string refresh;
    { std::lock_guard<std::mutex> lk(g_cfMx); refresh = g_cfTok.refresh; }
    if (refresh.empty()) { signedOut = true; return false; }
    std::string body, err; long code = 0;
    wx::httpRequest("POST", xpt::chartfox::tokenUrl(), {"Accept: application/json", "Content-Type: application/x-www-form-urlencoded"},
                    xpt::chartfox::refreshForm(refresh), body, code, err, 20);
    const xpt::chartfox::Token t = xpt::chartfox::readToken(body, cfNow());
    if (!t.ok) {
        signedOut = code == 400 || code == 401;   // (refused: the pilot must sign in again; anything else: try again later)
        logMsg("ChartFox: the sign-in could not be renewed (HTTP %ld%s)", code, signedOut ? ": signed out" : "");
        return false;
    }
    std::lock_guard<std::mutex> lk(g_cfMx);
    if (g_cfTok.refresh != refresh) return false;   // (signed out, or signed in again, meanwhile: nothing kept)
    g_cfTok.access = t.access;
    if (!t.refresh.empty()) g_cfTok.refresh = t.refresh;
    g_cfTok.expiresAt = t.expiresAt;
    cfSave(g_cfTok);
    return true;
}
// a call of ChartFox's API with the pilot's token (GET, or POST with a JSON body): 0 answered, 1 failed (error says why), 2 signed out
int cfApi(const std::string& url, std::string& body, std::string& error, const char* method = "GET", const std::string& json = std::string(), long* status = nullptr) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        CfToken t;
        { std::lock_guard<std::mutex> lk(g_cfMx); t = g_cfTok; }
        if (t.access.empty()) return 2;
        if (attempt == 0 && t.expiresAt && cfNow() > t.expiresAt - 60) { bool out = false; if (!cfRefresh(out) && out) return 2; continue; }
        long code = 0; std::string err;
        std::vector<std::string> hdr = {"Accept: application/json", "Authorization: Bearer " + t.access};
        if (!json.empty()) hdr.push_back("Content-Type: application/json");
        const bool ok = wx::httpRequest(method, url, hdr, json, body, code, err, 25);
        if (status) *status = code;
        if (ok) return 0;
        if (code == 401 && attempt == 0) { bool out = false; if (!cfRefresh(out)) return out ? 2 : 1; continue; }   // (run out: renewed, once)
        if (code == 401) return 2;
        if (code == 422) { const std::string m = xpt::chartfox::readApiError(body); error = "ChartFox did not accept it" + (m.empty() ? std::string() : ": " + m); logMsg("ChartFox: %s", error.c_str()); return 1; }
        error = code == 403 ? "ChartFox has not allowed XPTablet this (its permission is missing)" : code == 404 ? "Not on ChartFox"
              : code == 429 ? "ChartFox is busy: try again in a minute" : code ? "ChartFox answered HTTP " + std::to_string(code) : "ChartFox could not be reached";
        if (code != 404) logMsg("ChartFox: %s for %s", error.c_str(), url.c_str());
        return 1;
    }
    return 1;
}
// (worker) PDFium loaded, once: false (error says why) when it is not there
bool cfPdfReady(std::string& error) {
    if (xpt::pdf::loaded()) return true;
    std::string err;
    if (xpt::pdf::load(g_cfPdfium, err)) return true;
    static bool told = false;
    if (!told) { told = true; logMsg("ChartFox: %s: charts open in the browser's PDF viewer", err.c_str()); }
    error = "PDFium missing";
    return false;
}
// (worker) a ChartFox chart's PDF: fetched once, then kept (the last few); false: error says why
bool cfChartPdf(const xpt::chartfox::ChartFile& chart, std::string& data, std::string& error) {
    data.clear();
    for (const auto& p : g_cfPdfs) if (p.first == chart.id) data = p.second;
    if (data.empty()) {
        if (chart.preauth) { error = "Shown on chartfox.org (its source asks for a disclaimer first)"; return false; }
        std::string body, e2; long code = 0;
        const std::string url = chart.pdf.empty() ? chart.url : chart.pdf;
        if (url.empty()) { error = "No PDF for this chart"; return false; }
        bool ok = wx::httpRequest("GET", url, {"Accept: application/pdf"}, "", body, code, e2, 40, 48u << 20);
        auto chartfoxHost = [](const std::string& u) {   // (the pilot's token goes to ChartFox only, never to a chart's source)
            if (u.compare(0, 8, "https://") != 0) return false;
            const size_t e = u.find_first_of("/?#", 8);
            const std::string host = u.substr(8, e == std::string::npos ? std::string::npos : e - 8);
            return host == "chartfox.org" || (host.size() > 13 && host.compare(host.size() - 13, 13, ".chartfox.org") == 0);
        };
        if (!ok && (code == 401 || code == 403) && chartfoxHost(url)) ok = cfApi(url, body, e2) == 0;   // (behind the pilot's sign-in)
        if (!ok) { error = code ? "The chart's file: HTTP " + std::to_string(code) : "The chart's file could not be fetched"; return false; }
        data.swap(body);
        if (data.compare(0, 5, "%PDF-") != 0) { error = "The chart's file is not a PDF"; data.clear(); return false; }
        g_cfPdfs.emplace_back(chart.id, data);
        if (g_cfPdfs.size() > 6) g_cfPdfs.pop_front();
    }
    return true;
}
// (worker) the quarter turns a page is drawn with, for its geo-references (as they were made): ChartFox's rotation on top of the
// page's own; if that does not put the airport on the chart and the page has a turn of its own, the rotation counted from the page
// as stored is tried. aspect: its width / height as drawn
// (worker) a chart without ChartFox's geo-references placed by XPTablet (chartplace: its words against X-Plane's nav data and the
// airport's runways), once per chart; key: its open document (pdfrender). False: how says why
// theirs: ChartFox's geo-reference (page 1 as it shows, its angle in degrees), checked by the diagram's runways (theirsRw: how many of X-Plane's
// runways it puts along a drawn one, of rwCount; -1 not checked)
bool cfPlaceChart(const xpt::chartfox::ChartFile& chart, const std::string& key, const xpt::pdf::PageInfo& page1, bool havePos, double lat, double lon,
                  xpt::chartfox::GeoRef& out, std::string& how, const std::string* data = nullptr, const xpt::chartfox::GeoRef* theirs = nullptr,
                  int* theirsRw = nullptr, int* rwCount = nullptr, int* drawnRw = nullptr) {
    const auto was = g_cfPlaced.find(chart.id);
    if (was != g_cfPlaced.end()) {
        out = was->second.geo; how = was->second.how;
        if (theirsRw) *theirsRw = was->second.theirsRw;
        if (rwCount) *rwCount = was->second.rwCount;
        if (drawnRw) *drawnRw = was->second.drawn;
        return was->second.ok;
    }
    CfPlaced pl;
    bool navMissing = false;
    if (!xpt::chartplace::placeable(chart.type)) pl.how = "not an airport diagram or an approach";
    else if (!havePos) pl.how = "its airport is not in X-Plane's airports";
    else if (!xpt::pdf::textAvailable()) pl.how = "PDFium has no text functions";
    else {
        for (int i = 0; i < 100 && !xpt::navdata::ready() && !g_cfStop; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(200));   // (the nav data being read)
        xpt::chartplace::Input in;
        in.chartType = chart.type; in.aptLat = lat; in.aptLon = lon;
        in.aspect = page1.ptH > 0 ? page1.ptW / page1.ptH : 1;   // (the page as it shows: words and chart alike)
        std::string err;
        std::vector<xpt::navdata::NamedPoint> nearPts;
        std::string merr;
        xpt::pdf::pageMarks(key, 1, in.marks, merr);   // (its symbols: optional)
        {   // its runways as drawn (a diagram's long; an approach's, in its plan view, short), and as X-Plane has them
            xpt::pdf::pageShapes(key, 1, chart.type == 3 ? 0.04 : 0.008, in.shapes, merr);
            if (!chart.airport.empty())
                if (const auto lay = xpt::aptdat::layoutNow(chart.airport))
                    for (const auto& r : lay->runways) {
                        if (r.water) continue;
                        auto ll = [](const xpt::MercPt& m, double& la, double& lo) {
                            lo = m.x * 360.0 - 180.0; la = std::atan(std::sinh(3.14159265358979323846 * (1 - 2 * m.y))) * 180.0 / 3.14159265358979323846; };
                        xpt::chartplace::Input::Runway e; ll(r.a, e.latA, e.lonA); ll(r.b, e.latB, e.lonB); e.id = r.idA + "/" + r.idB;
                        in.rwyEnds.push_back(e);
                    }
        }
        if (!xpt::pdf::pageWords(key, 1, in.words, err)) pl.how = "its words: " + err;
        else {
            navMissing = !xpt::navdata::pointsNear(lat, lon, 60, nearPts);   // (without them: by its grid and runways only, tried again later)
            for (const auto& p : nearPts) in.points.push_back({p.ident, p.lat, p.lon, p.kind});
            std::string cifp;
            if (!chart.airport.empty() && !readFile(g_cfXpRoot + "Custom Data/CIFP/" + chart.airport + ".dat", cifp)) readFile(g_cfXpRoot + "Resources/default data/CIFP/" + chart.airport + ".dat", cifp);
            for (const auto& kv : xpt::cifpRunwayEnds(cifp)) in.runways.push_back({kv.first, kv.second.first, kv.second.second, 100});
            const xpt::chartplace::Result r = xpt::chartplace::place(in);
            if (theirs) { pl.theirsRw = xpt::chartplace::runwaysAt(in, *theirs, &pl.drawn); pl.rwCount = (int)in.rwyEnds.size(); }
            pl.ok = r.ok; pl.geo = r.geo; pl.how = r.how + (navMissing ? " (X-Plane's nav data not read yet)" : "");
            if (!r.ok) {   // (for a look at why: what was read off it)
                std::string sample;
                for (size_t i = 0; i < in.words.size() && sample.size() < 900; ++i) { sample += in.words[i].text.substr(0, 16); sample += '|'; }
                logMsg("ChartFox: %s: %zu word(s) read, %zu symbol(s), %zu long shape(s), %zu runway end(s) in the CIFP and %zu runway(s) in apt.dat (%s), %zu nav point(s) near; its words: %s",
                       chart.name.c_str(), in.words.size(), in.marks.size(), in.shapes.size(), in.runways.size(), in.rwyEnds.size(),
                       chart.airport.empty() ? "no airport" : chart.airport.c_str(), in.points.size(), sample.c_str());
            }
        }
    }
    logMsg("ChartFox: %s %s by XPTablet: %s", chart.name.c_str(), pl.ok ? "placed" : "not placed", pl.how.c_str());
    // (an FAA chart, public domain, placed or not: kept in Output/XPTablet/Chart Checks, so one drawn off can be sent with the log; the same
    // file each time, and only the 5 newest kept, the older deleted, so it never takes up much room: a few megabytes)
    const bool faa = chart.copyright.find("FAA") != std::string::npos || chart.source.find("FAA") != std::string::npos;
    if (data && !data->empty() && faa && xpt::chartplace::placeable(chart.type)) {
        std::string nm = (chart.airport.empty() ? std::string() : chart.airport + " ") + chart.name;
        for (char& c : nm) if (!std::isalnum((unsigned char)c) && c != ' ' && c != '-' && c != '(' && c != ')') c = '_';
        const std::string dir = g_cfFile.substr(0, g_cfFile.find_last_of("/\\") + 1) + "Chart Checks/";
        makeDirs(dir);
        if (FILE* fp = std::fopen((dir + nm + ".pdf").c_str(), "wb")) {
            std::fwrite(data->data(), 1, data->size(), fp); std::fclose(fp);
            logMsg("ChartFox: %s kept as Output/XPTablet/Chart Checks/%s.pdf (send it with this log, to check its placing)", chart.name.c_str(), nm.c_str());
            namespace fs = std::filesystem;
            std::error_code ec;
            std::vector<std::pair<fs::file_time_type, fs::path>> kept;
            for (fs::directory_iterator it(fs::u8path(dir), ec), end; !ec && it != end; it.increment(ec))
                if (it->path().extension() == ".pdf") kept.push_back({it->last_write_time(ec), it->path()});
            if (kept.size() > 5) {
                std::sort(kept.begin(), kept.end());
                for (size_t i = 0; i + 5 < kept.size(); ++i) fs::remove(kept[i].second, ec);
            }
        }
    }
    if (!g_cfStop && (pl.ok || !navMissing)) g_cfPlaced[chart.id] = pl;
    out = pl.geo; how = pl.how;
    if (theirsRw) *theirsRw = pl.theirsRw;
    if (rwCount) *rwCount = pl.rwCount;
    if (drawnRw) *drawnRw = pl.drawn;
    return pl.ok;
}

// (worker) a chart's geo-references fitted to it (chartfox::fitGeoRefs: radians or degrees, the page's turn counted or not): each page's
// turn; the angles turned into degrees. fits: they put the chart's airport on its first geo-referenced page; how: what was read
std::vector<int> cfFitChart(std::vector<xpt::chartfox::GeoRef>& geos, const std::vector<xpt::pdf::PageInfo>& pages, bool havePos, double lat, double lon,
                            bool& fits, bool& anyGeo, std::string& how) {
    std::vector<int> turns(pages.size(), 0);
    fits = false; anyGeo = false;
    int units = -1;
    for (size_t i = 0; i < pages.size(); ++i) {
        const int page = (int)i + 1;
        if (xpt::chartfox::mainGeoRef(geos, page) < 0) continue;
        const xpt::chartfox::GeoFit f = xpt::chartfox::fitGeoRefs(geos, page, pages[i].ptW, pages[i].ptH, pages[i].ownTurns, havePos, lat, lon, units);
        turns[i] = f.turns;
        if (!anyGeo) {
            anyGeo = true; fits = f.fits; units = f.radians ? 1 : 0;
            char b[160];
            std::snprintf(b, sizeof b, "angle in %s, page %d turned %d deg%s", f.radians ? "radians" : "degrees", page, f.turns * 90,
                          !havePos ? ", its airport not found to check" : f.fits ? ", its airport on it" : ", its airport not on it in any reading: no aircraft shown");
            how = b;
        }
    }
    if (anyGeo) xpt::chartfox::anglesToDegrees(geos, units == 1);
    return turns;
}

// (worker) ChartFox's geo-references checked against XPTablet's own placing, where that is checked by the chart's runways as drawn (two or
// more of a diagram's matched to their shapes, an approach's in its plan view): theirs off from it by more than half a percent of the chart's
// height about the airport, XPTablet's used instead (Anchorage's diagram: ChartFox's some 180 m off). True: geos replaced; note: for the log
bool cfCheckGeos(const xpt::chartfox::ChartFile& chart, const std::string& key, const std::vector<xpt::pdf::PageInfo>& pages, bool havePos, double lat, double lon,
                 std::vector<xpt::chartfox::GeoRef>& geos, const std::string* data, std::string& note) {
    note.clear();
    if (geos.empty() || !havePos || pages.empty() || !xpt::chartplace::placeable(chart.type) || !(pages[0].ptW > 0 && pages[0].ptH > 0)) return false;
    const int m = xpt::chartfox::mainGeoRef(geos, 1);
    if (m < 0) return false;   // (XPTablet places page 1 only)
    const xpt::chartfox::GeoFit f = xpt::chartfox::fitGeoRefs(geos, 1, pages[0].ptW, pages[0].ptH, pages[0].ownTurns, havePos, lat, lon, -1);
    xpt::chartfox::GeoRef theirs = geos[(size_t)m];
    if (f.radians) theirs.angle = theirs.angle * 180.0 / 3.14159265358979323846;
    xpt::chartfox::GeoRef mine;
    std::string how;
    int theirsRw = -1, rwCount = 0, drawn = 0;
    const bool placed = cfPlaceChart(chart, key, pages[0], havePos, lat, lon, mine, how, data, f.turns == 0 ? &theirs : nullptr, &theirsRw, &rwCount, &drawn);
    int nRwy = 0;
    const bool checked = placed && (how.find("runway(s) as drawn") != std::string::npos ||
                         (how.find("matched to their drawn shapes") != std::string::npos && std::sscanf(how.c_str(), "%d of", &nRwy) == 1 && nRwy >= 2));
    if (!checked) {
        // (not placed by XPTablet to compare: ChartFox's still checked by the diagram's runways as drawn. None of X-Plane's runways along
        // any drawn there: it's off, and the diagram is left off the Map rather than shown in the wrong place (Richmond's, ChartFox's
        // well off))
        if (theirsRw == 0 && rwCount >= 1 && drawn >= 1) {
            char b[200];
            std::snprintf(b, sizeof b, "ChartFox's geo-references put none of its %d runway(s) on the %d drawn: it's not drawn on the Map (XPTablet couldn't place it: %s)",
                          rwCount, drawn, how.c_str());
            note = b;
            geos.clear();
            return true;
        }
        if (theirsRw > 0) note = "ChartFox's geo-references put " + std::to_string(theirsRw) + " of its " + std::to_string(rwCount) + " runway(s) on the drawn ones";
        return false;
    }
    const double aShown = pages[0].ptW / pages[0].ptH, aT = f.turns % 2 ? 1 / aShown : aShown;
    // (where each puts the ground about the airport: its middle and 1.5 km each way, in the page as ChartFox's turn shows it)
    double worst = 1e9;
    for (int dir = 0; dir < (f.turns % 2 ? 2 : 1); ++dir) {   // (a quarter turn either way round: the one that agrees better)
        double w = 0;
        for (int k = 0; k < 5; ++k) {
            const double dla = k == 1 ? 0.0135 : k == 2 ? -0.0135 : 0, dlo = (k == 3 ? 0.0135 : k == 4 ? -0.0135 : 0) / std::max(0.05, std::cos(lat * 3.14159265358979323846 / 180));
            double u, v, u2, v2;
            if (!xpt::chartfox::latLonToChart(mine, aShown, lat + dla, lon + dlo, u, v) || !xpt::chartfox::latLonToChart(theirs, aT, lat + dla, lon + dlo, u2, v2)) { w = 1e9; break; }
            for (int t = 0; t < f.turns; ++t) { const double nu = dir == 0 ? 1 - v : v, nv = dir == 0 ? u : 1 - u; u = nu; v = nv; }   // (turned clockwise: (u, v) to (1 - v, u))
            w = std::max(w, std::hypot((u - u2) * aT, v - v2));
        }
        worst = std::min(worst, w);
    }
    char b[200];
    std::snprintf(b, sizeof b, "ChartFox's geo-references %.1f%% of its height from where XPTablet places it by its runways", worst * 100);
    note = b;
    if (worst <= 0.005) return false;
    geos = {mine};
    note += ": XPTablet's used (" + how + ")";
    return true;
}

void cfWorker() {
    while (!g_cfStop) {
        CfJob job;
        {
            std::unique_lock<std::mutex> lk(g_cfMx);
            g_cfCv.wait(lk, [] { return g_cfStop || !g_cfQ.empty(); });
            if (g_cfStop) return;
            job = g_cfQ.front(); g_cfQ.pop_front();
        }
        CfResult r; r.kind = job.kind;
        try {
            if (job.kind == 1) {   // the sign-in's code, and the PKCE verifier, for a token
                std::string body, err; long code = 0;
                auto exchange = [&](const std::string& verifier, bool withRedirect) {
                    wx::httpRequest("POST", xpt::chartfox::tokenUrl(), {"Accept: application/json", "Content-Type: application/x-www-form-urlencoded"},
                                    xpt::chartfox::codeForm(job.a, verifier, withRedirect), body, code, err, 25);
                    const xpt::chartfox::Token t = xpt::chartfox::readToken(body, cfNow());
                    if (!t.ok) logMsg("ChartFox: the sign-in's token was refused (HTTP %ld): %s %s%s%s", code, t.code.c_str(), t.error.c_str(),
                                      t.hint.empty() ? "" : " Hint: ", t.hint.c_str());   // (OAuth's error answers carry no secrets)
                    return t;
                };
                xpt::chartfox::Token t = exchange(job.b, true);
                // OAuth's invalid_request, the parameter named: tried once more without it (the code is spent only by a sign-in that works).
                // ChartFox kept no PKCE challenge with the code: no verifier; it kept no redirect address: none sent
                if (!t.ok && t.code == "invalid_request") {
                    std::string h = t.hint;
                    for (char& ch : h) ch = (char)std::tolower((unsigned char)ch);
                    const bool noPkce = h.find("code_challenge") != std::string::npos || h.find("no code challenge") != std::string::npos;
                    const bool noRedirect = h.find("redirect") != std::string::npos;
                    if (noPkce || noRedirect) {
                        logMsg("ChartFox: trying the sign-in's token again %s", noPkce ? "without the PKCE verifier" : "without the redirect address");
                        t = exchange(noPkce ? std::string() : job.b, !noRedirect);
                    }
                }
                r.ok = t.ok;
                if (t.ok) { std::lock_guard<std::mutex> lk(g_cfMx); if (g_cfStop) break; g_cfTok.access = t.access; g_cfTok.refresh = t.refresh; g_cfTok.expiresAt = t.expiresAt; cfSave(g_cfTok); logMsg("ChartFox: the sign-in's token received"); }
                else r.error = code ? (t.hint.empty() ? t.error : t.hint) + " (" + (t.code.empty() ? std::string("HTTP ") + std::to_string(code) : t.code + ", HTTP " + std::to_string(code)) + ")"
                                    : "ChartFox could not be reached";   // (the hint names what is wrong; the whole answer is in the log)
                if (t.ok) job.kind = 2;   // (then the pilot's name, at once)
            }
            if (job.kind == 2) {
                std::string body, err;
                const int st = cfApi(xpt::chartfox::apiBase() + "/v2/user", body, err);
                r.signedOut = st == 2;
                if (st == 0) { r.user = xpt::chartfox::readUserName(body); std::lock_guard<std::mutex> lk(g_cfMx); g_cfTok.user = r.user; cfSave(g_cfTok); }
                if (r.kind == 2) r.ok = st == 0;
            } else if (job.kind == 3) {
                std::string body, err;
                const int st = cfApi(xpt::chartfox::airportChartsUrl(job.a), body, err);
                r.signedOut = st == 2;
                if (st == 0) r.list = xpt::chartfox::readGroupedCharts(job.a, body);
                else { r.list.icao = job.a; r.list.error = st == 2 ? "Signed out of ChartFox" : err == "Not on ChartFox" ? "ChartFox has no charts for " + job.a : err; }
                r.ok = r.list.ok;
            } else if (job.kind == 6) {   // a geo-referenced chart drawn for the Map: its PDF fetched (once), its page drawn as the geo-reference was made
                r.id = job.chart.id;
                r.slot = job.b == "map" ? 1 : 0;
                std::string err, data;
                if (!cfPdfReady(err)) r.error = err;
                else if (cfChartPdf(job.chart, data, err)) {
                    {   // its first geo-referenced page, drawn turned as its geo-references fit it (cfFitChart)
                        std::vector<xpt::pdf::PageInfo> pages;
                        const std::string key = "map:" + job.chart.id;
                        if (!xpt::pdf::open(key, data, pages, err)) r.error = err;
                        else {
                            std::vector<xpt::chartfox::GeoRef> geos = job.chart.geo;
                            bool anyGeo = false;
                            std::string how;
                            bool ours = geos.empty();
                            if (geos.empty()) {   // (no geo-references of ChartFox's: placed by XPTablet, if it can be)
                                xpt::chartfox::GeoRef g;
                                if (cfPlaceChart(job.chart, key, pages[0], job.havePos, job.lat, job.lon, g, how, &data)) geos.push_back(g);
                                else how = "it has no position data, and XPTablet couldn't place it from its labels";
                            } else {   // (ChartFox's: checked against XPTablet's placing by its runways)
                                std::string note;
                                if (cfCheckGeos(job.chart, key, pages, job.havePos, job.lat, job.lon, geos, &data, note)) { ours = true; how = note; }
                                if (!note.empty()) logMsg("ChartFox: %s: %s", job.chart.name.c_str(), note.c_str());
                            }
                            const std::string placedHow = how;
                            const std::vector<int> turns = cfFitChart(geos, pages, job.havePos, job.lat, job.lon, r.geoOk, anyGeo, how);
                            if (!anyGeo) how = placedHow;
                            int page = 0;
                            for (size_t i = 0; i < pages.size() && !page; ++i) if (xpt::chartfox::mainGeoRef(geos, (int)i + 1) >= 0) page = (int)i + 1;
                            if (!page) r.error = how.empty() ? "No geo-referenced page" : how;
                            else {
                                for (const auto& g : geos) if (g.page == page) r.geos.push_back(g);
                                r.page = page;
                                r.main = xpt::chartfox::mainGeoRef(r.geos, page);
                                if (xpt::pdf::renderOpen(key, page, turns[(size_t)page - 1], 2560, r.raster, err)) {
                                    r.ok = true; r.night = job.night;
                                    if (job.night) xpt::pdf::nightColors(r.raster);
                                    logMsg("ChartFox: %s drawn for the Map (%dx%d, page %d of %zu, %s: %s)", job.chart.name.c_str(), r.raster.w, r.raster.h, page, pages.size(),
                                           ours ? "placed by XPTablet" : "ChartFox's geo-references", how.c_str());
                                } else r.error = err;
                            }
                            xpt::pdf::close(key);
                        }
                    }
                } else r.error = err;
                if (!r.ok) logMsg("ChartFox: a chart not drawn for the Map: %s", r.error.c_str());
            } else if (job.kind == 8) {   // a PDF opened for the tablet's viewer: its pages and how each is turned
                r.id = job.a;
                std::string err, data;
                if (!cfPdfReady(err)) { r.error = err; r.missing = true; }
                else if (cfChartPdf(job.chart, data, err)) {
                    std::vector<xpt::pdf::PageInfo> pages;
                    if (!xpt::pdf::open(job.a, data, pages, err)) r.error = err;
                    else {
                        r.ok = true;
                        r.geos = job.chart.geo;
                        {   // (ChartFox's geo-references checked against XPTablet's placing by its runways)
                            std::string note;
                            cfCheckGeos(job.chart, job.a, pages, job.havePos, job.lat, job.lon, r.geos, &data, note);
                            if (!note.empty()) logMsg("ChartFox: %s: %s", job.chart.name.c_str(), note.c_str());
                        }
                        bool anyGeo = false;
                        std::string how;
                        r.turns = cfFitChart(r.geos, pages, job.havePos, job.lat, job.lon, r.geoOk, anyGeo, how);
                        for (size_t i = 0; i < pages.size(); ++i) {
                            const int t = r.turns[i];
                            r.pageW.push_back((float)(t % 2 ? pages[i].ptH : pages[i].ptW));
                            r.pageH.push_back((float)(t % 2 ? pages[i].ptW : pages[i].ptH));
                        }
                        logMsg("ChartFox: a chart opened in the tablet's viewer (%zu page(s)%s%s)", pages.size(), anyGeo ? ", geo-referenced: " : "", how.c_str());
                    }
                } else r.error = err;
                if (!r.ok) logMsg("ChartFox: a chart not opened in the tablet's viewer: %s (the browser's viewer instead)", r.error.c_str());
            } else if (job.kind == 9) {   // a page's picture, at a size, by day or night
                r.id = job.a; r.page = job.page; r.level = job.level; r.night = job.night;
                std::string err, data;
                if (!xpt::pdf::isOpen(job.a)) {   // (closed to make room for others: opened again)
                    std::vector<xpt::pdf::PageInfo> pages;
                    if (cfPdfReady(err) && cfChartPdf(job.chart, data, err)) xpt::pdf::open(job.a, data, pages, err);
                }
                if (xpt::pdf::renderOpen(job.a, job.page, job.turns, xpt::pdfLevelPx(job.level), r.raster, err)) {
                    if (job.night) xpt::pdf::nightColors(r.raster);
                    r.ok = true;
                } else { r.error = err; logMsg("ChartFox: a chart's page %d not drawn: %s", job.page, err.c_str()); }
            } else if (job.kind == 11) {   // a chart open in the tablet's viewer, without ChartFox's geo-references, placed by XPTablet
                r.id = job.a;
                std::string err, data;
                std::vector<xpt::pdf::PageInfo> pages;
                if (cfPdfReady(err) && cfChartPdf(job.chart, data, err) && xpt::pdf::open("place:" + job.chart.id, data, pages, err) && !pages.empty()) {
                    xpt::chartfox::GeoRef g;
                    r.ok = cfPlaceChart(job.chart, "place:" + job.chart.id, pages[0], job.havePos, job.lat, job.lon, g, r.error, &data);
                    if (r.ok) r.geos = {g};
                    xpt::pdf::close("place:" + job.chart.id);
                } else r.error = err;
            } else if (job.kind == 10) {   // a PDF closed
                xpt::pdf::close(job.a);
                continue;
            } else if (job.kind == 5) {
                std::string body, err; long code = 0;
                const int st = cfApi(xpt::chartfox::errorReportsUrl(), body, err, "POST", job.b, &code);
                r.signedOut = st == 2;
                r.ok = st == 0;
                r.reportDenied = code == 403;
                if (!r.ok) r.error = code == 403 ? "Your ChartFox sign-in does not allow reports. Sign out and in again in Settings, Accounts, to allow them." : err;
                else logMsg("ChartFox: a problem with a chart reported");
            } else if (job.kind == 4 || job.kind == 7) {   // (7: for the Map only, not opened in the Charts app)
                std::string body, err;
                const int st = cfApi(xpt::chartfox::chartUrl(job.a), body, err);
                r.signedOut = st == 2;
                if (st == 0) r.chart = xpt::chartfox::readChart(body);
                else { r.chart.id = job.a; r.chart.error = err; }
                r.ok = r.chart.ok;
            }
        } catch (const std::exception& e) { r.ok = false; r.error = "ChartFox's answer could not be read"; xpt::crashlog::threadFailed("ChartFox", e.what()); }
        if (r.signedOut) { std::lock_guard<std::mutex> lk(g_cfMx); g_cfTok = CfToken(); cfSave(g_cfTok); }
        std::lock_guard<std::mutex> lk(g_cfMx);
        g_cfOut.push_back(std::move(r));
    }
}
void cfPush(const CfJob& j) {
    if (!g_cfThread.joinable()) { g_cfStop = false; g_cfThread = std::thread(xpt::guarded("ChartFox", [] { cfWorker(); })); }
    std::lock_guard<std::mutex> lk(g_cfMx);
    if (j.kind == 3 || j.kind == 4 || j.kind == 6 || j.kind == 7)   // (only the latest asked: of each kind, and for each of the two pictures)
        for (auto it = g_cfQ.begin(); it != g_cfQ.end();) it = it->kind == j.kind && (j.kind != 6 || it->b == j.b) ? g_cfQ.erase(it) : it + 1;
    g_cfQ.push_back(j);
    g_cfCv.notify_one();
}
void chartfoxStop() {
    xpt::loopback::stop();
    { std::lock_guard<std::mutex> lk(g_cfMx); g_cfStop = true; g_cfQ.clear(); }
    g_cfCv.notify_all();
    if (g_cfThread.joinable()) g_cfThread.join();   // (a request on its way ends within its time limit)
}
// ---- The tablet's PDF viewer (main thread): documents opened and closed as the tablet asks, and the pages on screen drawn by the
// worker (PDFium) at the size they are shown, kept as textures while seen; when over budget, those not seen longest are dropped
struct PdfTex { std::string key; int page = 0, level = 0; bool night = false; int tex = 0, w = 0, h = 0; double used = 0; };
std::vector<PdfTex> g_pdfTex;
std::set<std::string> g_pdfAsked;   // the pages being drawn ("key|page|level|night")
std::map<std::string, std::vector<int>> g_pdfTurns;   // each open document's pages' turns
constexpr long long kPdfTexBudget = 26000000;   // pixels kept (about 100 MB of RGBA, mipmaps aside)
std::string pdfPicKey(const std::string& key, int page, int level, bool night) { return key + "|" + std::to_string(page) + "|" + std::to_string(level) + (night ? "|n" : "|d"); }
void pdfPublishPics() {
    auto& pics = g_sim.pdf.pics;
    pics.clear();
    for (const PdfTex& t : g_pdfTex) pics.push_back({t.key, t.page, t.level, t.night, (ImTextureID)(intptr_t)t.tex, t.w, t.h});
}
void pdfDropTex(size_t i) {
    if (gl.DeleteTextures) { const unsigned int id = (unsigned int)g_pdfTex[i].tex; gl.DeleteTextures(1, &id); }
    g_pdfTex.erase(g_pdfTex.begin() + (long)i);
}
void pdfViewerStep(const xpt::Actions& act) {
    xpt::PdfState& P = g_sim.pdf;
    const double now = XPLMGetElapsedTime();
    for (const std::string& key : act.pdfOpen) {
        bool have = false;
        for (const auto& d : P.docs) have = have || d.key == key;
        if (have || key.compare(0, 3, "cf:") != 0) continue;
        xpt::PdfDoc d; d.key = key;
        const auto it = g_cfCharts.find(key.substr(3));
        if (P.missing) { d.status = -1; d.error = "PDFium missing"; }
        else if (it == g_cfCharts.end()) { d.status = -1; d.error = "Not known"; }
        else {
            CfJob j{8, key, "", it->second};
            if (!it->second.airport.empty()) {
                const auto found = xpt::aptdat::search(it->second.airport, 1);
                if (!found.empty() && found[0].icao == it->second.airport) { j.lat = found[0].lat; j.lon = found[0].lon; j.havePos = true; }
            }
            cfPush(j);
        }
        P.docs.push_back(d);
    }
    for (const std::string& key : act.pdfClose) {
        P.docs.erase(std::remove_if(P.docs.begin(), P.docs.end(), [&](const xpt::PdfDoc& d) { return d.key == key; }), P.docs.end());
        for (size_t i = g_pdfTex.size(); i-- > 0;) if (g_pdfTex[i].key == key) pdfDropTex(i);
        g_pdfTurns.erase(key);
        cfPush({10, key, ""});
    }
    // the pages on screen: kept, and drawn where there is no picture at that size yet
    std::set<std::string> wanted;
    for (const auto& w : act.pdfWant) {
        const std::string pk = pdfPicKey(w.key, w.page, w.level, w.night);
        wanted.insert(pk);
        bool have = false;
        for (PdfTex& t : g_pdfTex) if (t.key == w.key && t.page == w.page) { t.used = now; have = have || (t.level == w.level && t.night == w.night); }
        const auto tt = g_pdfTurns.find(w.key);
        if (have || g_pdfAsked.count(pk) || tt == g_pdfTurns.end() || w.page < 1 || w.page > (int)tt->second.size()) continue;
        const auto ch = g_cfCharts.find(w.key.compare(0, 3, "cf:") == 0 ? w.key.substr(3) : std::string());
        CfJob j{9, w.key, "", ch == g_cfCharts.end() ? xpt::chartfox::ChartFile() : ch->second};
        j.page = w.page; j.level = std::max(0, std::min(xpt::kPdfLevels - 1, w.level)); j.night = w.night; j.turns = tt->second[(size_t)w.page - 1];
        g_pdfAsked.insert(pk);
        cfPush(j);
    }
    if (!act.pdfWant.empty() || !act.pdfOpen.empty()) {   // pages asked for but scrolled off before their turn: not drawn after all
        std::lock_guard<std::mutex> lk(g_cfMx);
        for (auto it = g_cfQ.begin(); it != g_cfQ.end();) {
            const std::string pk = it->kind == 9 ? pdfPicKey(it->a, it->page, it->level, it->night) : std::string();
            if (it->kind == 9 && !wanted.count(pk)) { g_pdfAsked.erase(pk); it = g_cfQ.erase(it); } else ++it;
        }
    }
    // over budget: the pictures not on screen, seen longest ago, dropped
    long long px = 0;
    for (const PdfTex& t : g_pdfTex) px += (long long)t.w * t.h;
    while (px > kPdfTexBudget) {
        size_t old = g_pdfTex.size();
        for (size_t i = 0; i < g_pdfTex.size(); ++i)
            if (g_pdfTex[i].used < now - 0.5 && (old == g_pdfTex.size() || g_pdfTex[i].used < g_pdfTex[old].used)) old = i;
        if (old == g_pdfTex.size()) break;   // (all on screen)
        px -= (long long)g_pdfTex[old].w * g_pdfTex[old].h;
        pdfDropTex(old);
    }
    pdfPublishPics();
}
void pdfViewerResult(CfResult& r) {
    xpt::PdfState& P = g_sim.pdf;
    if (r.kind == 8) {
        xpt::PdfDoc* d = nullptr;
        for (auto& x : P.docs) if (x.key == r.id) d = &x;
        if (!d) { cfPush({10, r.id, ""}); return; }   // (closed meanwhile)
        if (r.missing) P.missing = true;
        if (!r.ok) { d->status = -1; d->error = r.error; return; }
        d->status = 1; d->pageW = r.pageW; d->pageH = r.pageH; d->geos = r.geos; d->geoOk = r.geoOk;
        g_pdfTurns[r.id] = r.turns;
        const auto ch = g_cfCharts.find(r.id.compare(0, 3, "cf:") == 0 ? r.id.substr(3) : std::string());
        if (d->geos.empty() && ch != g_cfCharts.end() && xpt::chartplace::placeable(ch->second.type)) {   // (no geo-references: placed by XPTablet)
            CfJob j{11, r.id, "", ch->second};
            if (!ch->second.airport.empty()) {
                const auto found = xpt::aptdat::search(ch->second.airport, 1);
                if (!found.empty() && found[0].icao == ch->second.airport) { j.lat = found[0].lat; j.lon = found[0].lon; j.havePos = true; }
            }
            navStart();   // (its nav data)
            d->placing = true;
            cfPush(j);
        }
        return;
    }
    if (r.kind == 11) {
        for (auto& x : P.docs) if (x.key == r.id) {
            x.placing = false;
            if (r.ok && x.geos.empty()) { x.geos = r.geos; x.geoOk = true; x.autoPlaced = true; }
        }
        return;
    }
    const std::string pk = pdfPicKey(r.id, r.page, r.level, r.night);
    g_pdfAsked.erase(pk);
    bool open = false;
    for (const auto& x : P.docs) open = open || x.key == r.id;
    if (!r.ok || !open || r.raster.w <= 0) return;
    PdfTex t; t.key = r.id; t.page = r.page; t.level = r.level; t.night = r.night; t.w = r.raster.w; t.h = r.raster.h; t.used = XPLMGetElapsedTime();
    for (size_t i = g_pdfTex.size(); i-- > 0;)   // (the same page again at that size: replaced)
        if (g_pdfTex[i].key == t.key && g_pdfTex[i].page == t.page && g_pdfTex[i].level == t.level && g_pdfTex[i].night == t.night) pdfDropTex(i);
    XPLMGenerateTextureNumbers(&t.tex, 1);
    XPLMBindTexture2d(t.tex, 0); ++g_texChanges;
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
    uploadMipmapped(t.w, t.h, r.raster.rgba.data(), false);
    XPLMBindTexture2d(0, 0);
    g_pdfTex.push_back(t);
    pdfPublishPics();
}

// the main thread's side: the tablet's asks, the sign-in's return, and the worker's answers into g_sim.chartfox
void chartfoxStep(const xpt::Actions& act) {
    xpt::ChartFoxState& C = g_sim.chartfox;
    static bool loaded = false;
    if (!loaded) {   // the sign-in kept from before: signed in (its name checked once)
        loaded = true;
        char sys[2048] = ""; XPLMGetSystemPath(sys);
        makeDirs(std::string(sys) + "Output/XPTablet/");
        g_cfFile = std::string(sys) + "Output/XPTablet/chartfox.json";
        {   // PDFium: next to the plugin (its platform folder)
            char path[2048] = "";
            XPLMGetPluginInfo(XPLMGetMyID(), nullptr, path, nullptr, nullptr);
            std::string dir = path;
            const size_t cut = dir.find_last_of("/\\");
            dir = cut == std::string::npos ? std::string() : dir.substr(0, cut + 1);
#if IBM
            g_cfPdfium = dir + "pdfium.dll";
#elif APL
            g_cfPdfium = dir + "libpdfium.dylib";
#else
            g_cfPdfium = dir + "libpdfium.so";
#endif
        }
        g_cfXpRoot = sys;
        const CfToken t = cfLoad();
        if (!t.access.empty() || !t.refresh.empty()) {
            { std::lock_guard<std::mutex> lk(g_cfMx); g_cfTok = t; }
            C.account = 2; C.user = t.user;
            cfPush({2, "", ""});
        }
    }
    static bool baseOnly = false;   // ChartFox refused the error reports' permission: signed in without it
    auto startSignIn = [&C]() {
        g_cfVerifier = xpt::chartfox::randomUrlToken(48);   // (64 characters: RFC 7636 asks 43 to 128)
        g_cfState = xpt::chartfox::randomUrlToken(16);
        std::string err;
        const std::string page = "<!doctype html><html><head><meta charset='utf-8'><title>XPTablet</title></head>"
            "<body style='font-family:sans-serif;background:#0f1a2e;color:#e8eefc;text-align:center;padding-top:80px'>"
            "<h2>Signed in to ChartFox</h2><p>Your charts are on their way to the tablet.</p></body></html>";
        if (!xpt::loopback::start(xpt::chartfox::kRedirectPort, "/chartfox", page, err)) {
            C.status = "The sign-in could not start: " + err + ".";
            logMsg("ChartFox: the sign-in's listener could not start: %s", err.c_str());
        } else {
            C.account = 1; C.status.clear();
            C.signInUrl = xpt::chartfox::authorizeUrl(g_cfState, xpt::chartfox::pkceChallenge(g_cfVerifier), baseOnly ? xpt::chartfox::baseScopes() : xpt::chartfox::scopes());
            g_cfSignInAt = XPLMGetElapsedTime();
            logMsg("ChartFox: signing in (ChartFox's page shown; its return expected on 127.0.0.1:%d%s)", xpt::chartfox::kRedirectPort, baseOnly ? "; without error reports" : "");
        }
    };
    if (act.cfSignIn && C.account != 2) { baseOnly = false; startSignIn(); }
    if (act.cfSignInCancel && C.account == 1) { xpt::loopback::stop(); C.account = 0; C.signInUrl.clear(); C.status.clear(); }
    if (C.account == 1) {   // its return: the code (state checked), ChartFox's refusal, or none in 10 minutes
        std::string target;
        if (xpt::loopback::poll(target)) {
            const std::string code = xpt::loopback::queryValue(target, "code"), state = xpt::loopback::queryValue(target, "state");
            const std::string e = xpt::loopback::queryValue(target, "error"), ed = xpt::loopback::queryValue(target, "error_description");
            C.signInUrl.clear();
            if (e == "invalid_scope" && !baseOnly) {   // (the error reports' permission not given to XPTablet: again, without it)
                logMsg("ChartFox: the error reports' permission was refused; signing in without it");
                baseOnly = true; C.canReport = false; startSignIn();
            } else if (!e.empty()) { C.account = 0; C.status = e == "access_denied" ? "The sign-in was cancelled." : "ChartFox refused the sign-in: " + (ed.empty() ? e : ed); logMsg("ChartFox: sign-in refused: %s %s", e.c_str(), ed.c_str()); }
            else if (state != g_cfState || code.empty()) { C.account = 0; C.status = "The sign-in's answer was not this tablet's: try again."; logMsg("ChartFox: a sign-in answer with the wrong state, ignored"); }
            else { C.status = "Signing in..."; cfPush({1, code, g_cfVerifier}); }
        } else if (!xpt::loopback::listening() && C.status != "Signing in...") {
            C.account = 0; C.signInUrl.clear(); C.status = "The sign-in took too long: try again.";
        }
    }
    if (act.cfSignOut) {
        xpt::loopback::stop();
        { std::lock_guard<std::mutex> lk(g_cfMx); g_cfTok = CfToken(); g_cfQ.clear(); cfSave(g_cfTok); }
        C = xpt::ChartFoxState();
        logMsg("ChartFox: signed out");
    }
    if (!act.cfAirport.empty() && C.account == 2) { C.icao = act.cfAirport; C.busy = true; C.error.clear(); cfPush({3, act.cfAirport, ""}); }
    if (!act.cfOpen.empty() && C.account == 2) { C.opening = true; C.openId = act.cfOpen; cfPush({4, act.cfOpen, ""}); }
    // a geo-referenced chart drawn on the tablet (its PDF, by PDFium): for the Charts app (slot 0) or the Map (1); false: it cannot be
    auto drawChart = [](const std::string& id, int slot) {
        const auto it = g_cfCharts.find(id);
        if (it == g_cfCharts.end() || (it->second.geo.empty() && !xpt::chartplace::placeable(it->second.type)) || (it->second.pdf.empty() && it->second.url.empty())) return false;
        CfJob j{6, id, slot ? "map" : "", it->second};
        j.night = xpt::mapChartsDark(g_sim);   // (as the street map: Settings, Display, Map Display)
        if (!it->second.airport.empty()) {
            const auto found = xpt::aptdat::search(it->second.airport, 1);
            if (!found.empty() && found[0].icao == it->second.airport) { j.lat = found[0].lat; j.lon = found[0].lon; j.havePos = true; }
        }
        cfPush(j);
        return true;
    };
    pdfViewerStep(act);
    // (the chart on the Map drawn again in day or night colours when the street map turns light or dark)
    if (!C.mapId.empty() && !C.mapBusy && act.cfMap.empty() && C.account == 2 && xpt::mapChartsDark(g_sim) != g_mapChartNight) {
        g_mapChartNight = xpt::mapChartsDark(g_sim);   // (asked once; the answer sets it again)
        C.mapWant = C.mapId; C.mapBusy = true;
        if (!drawChart(C.mapId, 1)) C.mapBusy = false;
    }
    if (!act.cfMap.empty() && C.account == 2 && act.cfMap != C.mapId) {
        C.mapWant = act.cfMap; C.mapError.clear(); C.mapBusy = true;
        navStart();   // (a chart without geo-references is placed by its names: X-Plane's nav data)
        if (!g_cfCharts.count(act.cfMap)) cfPush({7, act.cfMap, ""});   // (picked on the Map: its details first)
        else if (!drawChart(act.cfMap, 1)) { C.mapBusy = false; C.mapError = "Not a geo-referenced PDF"; }
    }
    if (!act.cfReportChart.empty() && C.account == 2 && !C.reportBusy) {
        C.reportBusy = true; C.reportStatus = "Sending..."; C.reportOk = false;
        cfPush({5, act.cfReportChart, xpt::chartfox::errorReportBody(act.cfReportChart, act.cfReportIssue, act.cfReportText, XPT_VERSION)});
    }
    // the worker's answers
    std::deque<CfResult> out;
    { std::lock_guard<std::mutex> lk(g_cfMx); out.swap(g_cfOut); }
    for (CfResult& r : out) {
        if (r.signedOut) {
            C.account = 0; C.user.clear(); C.busy = false; C.opening = false; C.charts.clear(); C.icao.clear();
            C.status = "Your ChartFox sign-in has ended: sign in again.";
            logMsg("ChartFox: signed out (the token was refused)");
            continue;
        }
        if (r.kind == 1) {
            if (r.ok) { C.account = 2; C.status.clear(); C.user = r.user; logMsg("ChartFox: signed in%s", r.user.empty() ? "" : " (its name read)"); }
            else { C.account = 0; C.status = "The sign-in did not work: " + r.error; }
        } else if (r.kind == 2) {
            if (r.ok && !r.user.empty()) C.user = r.user;
        } else if (r.kind == 3) {
            if (r.list.icao != C.icao) continue;   // (an airport asked for before another)
            C.busy = false; C.charts.clear(); C.error = r.list.ok ? std::string() : r.list.error;
            for (const auto& c : r.list.charts) { xpt::ChartFoxChart x; x.id = c.id; x.name = c.name; x.code = c.code; x.type = c.type; x.runways = c.runways; x.procs = c.procs; x.geo = c.geo; C.charts.push_back(x); }
            if (r.list.ok && C.charts.empty()) C.error = "ChartFox has no charts for " + C.icao;
            ++C.listGen;
        } else if (r.kind == 7) {
            if (r.chart.id != C.mapWant) continue;
            if (r.chart.ok) g_cfCharts[r.chart.id] = r.chart;
            if (!r.chart.ok || !drawChart(r.chart.id, 1)) { C.mapBusy = false; C.mapError = r.chart.ok ? "Not a geo-referenced PDF" : r.chart.error; }
        } else if (r.kind == 8 || r.kind == 9 || r.kind == 11) {
            pdfViewerResult(r);
        } else if (r.kind == 6) {
            if (r.id != C.mapWant) continue;   // (another asked for since)
            C.mapBusy = false;
            if (!r.ok) { C.mapError = r.error; continue; }
            static int tex = 0;   // the Map's chart
            if (!tex) XPLMGenerateTextureNumbers(&tex, 1);
            XPLMBindTexture2d(tex, 0); ++g_texChanges;
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
            uploadMipmapped(r.raster.w, r.raster.h, r.raster.rgba.data(), false);
            XPLMBindTexture2d(0, 0);
            const auto it = g_cfCharts.find(r.id);
            const std::string name = it == g_cfCharts.end() ? std::string() : (it->second.code.empty() ? it->second.name : it->second.code + " " + it->second.name);
            C.mapTex = (ImTextureID)(intptr_t)tex; C.mapW = r.raster.w; C.mapH = r.raster.h;
            C.mapId = r.id; C.mapGeos = r.geos; C.mapMain = r.main; C.mapName = name; ++C.mapGen;
            C.mapAuto = !r.geos.empty() && r.geos[0].autoPlaced;
            g_mapChartNight = r.night;
        } else if (r.kind == 5) {
            C.reportBusy = false; C.reportOk = r.ok; ++C.reportGen;
            C.reportStatus = r.ok ? "Sent to ChartFox. Thank you." : r.error.empty() ? "The report could not be sent." : r.error;
            if (r.reportDenied) C.canReport = false;
        } else if (r.kind == 4) {
            if (r.chart.id != C.openId) continue;
            C.opening = false;
            if (r.chart.ok) {
                C.openName = r.chart.name; C.openCode = r.chart.code; C.openUrl = xpt::chartfox::bestFile(r.chart);
                C.openCopyright = r.chart.copyright.empty() ? r.chart.source : r.chart.copyright;
                C.openGeo = !r.chart.geo.empty();
                g_cfCharts[r.chart.id] = r.chart;
                ++C.openGen;
            } else C.error = r.chart.error.empty() ? "That chart could not be opened" : r.chart.error;
        }
    }
}

// ---- Hoppie's ACARS: one worker sends what the tablet asks to and polls every minute while ACARS is on ------------------------
struct AcarsReq { std::string logon, from, to, type, packet; };
std::mutex g_acMx;
std::condition_variable g_acCv;
std::deque<AcarsReq> g_acQ;
std::vector<xpt::AcarsMsg> g_acIn;   // come up, not yet handed to the tablet
std::string g_acStatus;
std::thread g_acThread;
std::atomic<bool> g_acStop{false};
void acarsWorker() {
    for (;;) {
        AcarsReq r;
        {
            std::unique_lock<std::mutex> lk(g_acMx);
            g_acCv.wait(lk, [] { return g_acStop || !g_acQ.empty(); });
            if (g_acStop) return;
            r = g_acQ.front(); g_acQ.pop_front();
        }
        std::string body, err; long status = 0;
        const bool ok = wx::httpGet(xpt::acarsUrl(r.logon, r.from, r.to, r.type, r.packet), body, status, err, 20, 256 * 1024);
        std::vector<xpt::AcarsMsg> got; std::string perr;
        const bool parsed = ok && xpt::acarsParse(body, got, perr);
        std::lock_guard<std::mutex> lk(g_acMx);
        if (!ok) g_acStatus = "Hoppie unreachable" + (err.empty() ? std::string() : ": " + err);
        else if (!parsed) g_acStatus = "Hoppie: " + perr;
        else { if (r.type == "poll") g_acStatus = "Connected, checked every minute"; for (auto& m : got) g_acIn.push_back(m); }
    }
}
void acarsStep(const xpt::Actions& act) {
    static double lastPoll = -1e9;
    const double now = XPLMGetElapsedTime();
    const bool on = !act.acarsFrom.empty();
    if (on && !g_acThread.joinable()) { g_acStop = false; g_acThread = std::thread(xpt::guarded("ACARS", [] { acarsWorker(); })); }
    {
        std::lock_guard<std::mutex> lk(g_acMx);
        for (const auto& o : act.acarsOut) if (on) g_acQ.push_back({xpt::settings().hoppieCode, act.acarsFrom, o.to, o.type, o.packet});
        if (on && now - lastPoll > 60) { lastPoll = now; g_acQ.push_back({xpt::settings().hoppieCode, act.acarsFrom, "SERVER", "poll", ""}); }
        if (!on) { lastPoll = -1e9; g_acStatus.clear(); }
        for (auto& m : g_acIn) g_sim.acars.inbox.push_back(m);
        g_acIn.clear();
        g_sim.acars.status = g_acStatus;
    }
    g_acCv.notify_one();
}
// xPilot's own commands (its message window, nearby ATC...): looked for now and then (it may load after us), pressed for the tablet
void xpilotStep(const xpt::Actions& act) {
    // (its message window: xPilot 3 names it toggle_text_message_console; xPilot 4's name is not published, so the likely ones
    // are looked for too, and whichever is found is logged)
    static const char* const names[] = {"xpilot/toggle_text_message_console", "xpilot/toggle_messages", "xpilot/toggle_messages_window",
                                        "xpilot/toggle_message_window", "xpilot/toggle_text_messages", "xpilot/toggle_message_console",
                                        "xpilot/toggle_chat", "xpilot/toggle_nearby_atc", "xpilot/toggle_notification_panel", "xpilot/toggle_aircraft_labels"};
    // (by the clock, not by an exact frame number: the tablet is not drawn every frame, and a check on one frame number in 256
    // could fall on frames it never draws, so xPilot was never found, 2026-11-22)
    static float lookedAt = -100, readAt = -100;
    const float now = XPLMGetElapsedTime();
    if (now - lookedAt > 3.0f) {
        lookedAt = now;
        std::vector<std::string> found;
        for (const char* n : names) if (XPLMFindCommand(n)) found.push_back(n);
        if (found != g_sim.xpilotCmds) {
            g_sim.xpilotCmds = found;
            std::string list; for (const std::string& n : found) list += (list.empty() ? "" : ", ") + n;
            logMsg("xPilot: %d command(s) for the tablet: %s", (int)found.size(), list.c_str());
        }
        // its plugin, by its signature: running whatever its version names its commands (xPilot 4 renamed them, 2026-11-22)
        const bool loaded = XPLMFindPluginBySignature("org.vatsim.xpilot") != XPLM_NO_PLUGIN_ID;
        if (loaded != g_sim.xpilotLoaded) {
            g_sim.xpilotLoaded = loaded;
            if (loaded) {   // what this xPilot offers (its datarefs), once, in the log: for matching the tablet to a new version
                const int n = XPLMCountDataRefs();
                std::vector<XPLMDataRef> all((size_t)std::max(0, n));
                if (n > 0) XPLMGetDataRefsByIndex(0, n, all.data());
                std::string names;
                int count = 0;
                for (XPLMDataRef d : all) {
                    XPLMDataRefInfo_t info;
                    info.structSize = sizeof info;
                    XPLMGetDataRefInfo(d, &info);
                    if (info.name && std::strncmp(info.name, "xpilot/", 7) == 0 && count < 60) { names += (count ? ", " : "") + std::string(info.name); ++count; }
                }
                logMsg("xPilot is running (%d of its command(s) known to the tablet); its datarefs: %s", (int)found.size(), names.empty() ? "none" : names.c_str());
            }
        }
    }
    if (!act.xpilotCmd.empty()) if (XPLMCommandRef c = XPLMFindCommand(act.xpilotCmd.c_str())) XPLMCommandOnce(c);
    {   // its aircraft labels on or off: as xPilot saves them (its Config.json, written when they are switched, from its menu too)
        static float cfgAt = -100;
        static std::string cfgPath;
        if (g_sim.xpilotLoaded && (now - cfgAt > 2.0f || !act.xpilotCmd.empty())) {
            cfgAt = !act.xpilotCmd.empty() ? now - 1.5f : now;   // (pressed here: read again in half a second, once xPilot has saved it)
            if (cfgPath.empty()) {
                char path[2048] = "";
                XPLMGetPluginInfo(XPLMFindPluginBySignature("org.vatsim.xpilot"), nullptr, path, nullptr, nullptr);
                std::string p = path;   // .../plugins/xPilot/win_x64/xPilot.xpl -> .../plugins/xPilot/Resources/Config.json
                for (int up = 0; up < 2; ++up) { const size_t s = p.find_last_of("/\\"); if (s != std::string::npos) p.resize(s); }
                cfgPath = p.empty() ? std::string("-") : p + "/Resources/Config.json";
            }
            int labels = -1;
            if (std::FILE* f = std::fopen(cfgPath.c_str(), "rb")) {
                std::string body; char buf[4096]; size_t n;
                while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && body.size() < (1u << 20)) body.append(buf, n);
                std::fclose(f);
                const size_t k = body.find("\"ShowAircraftLabels\"");
                if (k != std::string::npos) { size_t v = body.find(':', k); if (v != std::string::npos) { while (++v < body.size() && (body[v] == ' ' || body[v] == '\t')) {} labels = body.compare(v, 4, "true") == 0 ? 1 : body.compare(v, 5, "false") == 0 ? 0 : -1; } }
            }
            g_sim.xpilotLabels = labels;
        }
    }
    if (now - readAt > 0.5f) {   // its connection, callsign, tuned stations and aircraft count (xPilot's own datarefs)
        readAt = now;
        static XPLMDataRef st = nullptr, cs = nullptr, c1 = nullptr, c2 = nullptr, na = nullptr;
        if (!st && (g_sim.xpilotLoaded || !g_sim.xpilotCmds.empty())) {
            st = XPLMFindDataRef("xpilot/login/status"); cs = XPLMFindDataRef("xpilot/login/callsign");
            c1 = XPLMFindDataRef("xpilot/com1_station_callsign"); c2 = XPLMFindDataRef("xpilot/com2_station_callsign"); na = XPLMFindDataRef("xpilot/num_aircraft");
        }
        auto text = [](XPLMDataRef r) { char b[64] = ""; if (r) { const int n = XPLMGetDatab(r, b, 0, 63); b[std::max(0, std::min(63, n))] = 0; } return std::string(b); };
        g_sim.xpilotLogin = st && (g_sim.xpilotLoaded || !g_sim.xpilotCmds.empty()) ? XPLMGetDatai(st) : -1;
        g_sim.xpilotCallsign = text(cs); g_sim.xpilotCom1 = text(c1); g_sim.xpilotCom2 = text(c2);
        g_sim.xpilotAircraft = na ? XPLMGetDatai(na) : 0;
    }
}
void acarsStop() {
    { std::lock_guard<std::mutex> lk(g_acMx); g_acStop = true; g_acQ.clear(); }
    g_acCv.notify_all();
    if (g_acThread.joinable()) g_acThread.join();
}

// The plan's SID, STAR and approach for the map: built again when the plan (or its runways) changes, from the CIFP and the nav data
void proceduresStep() {
    const xpt::FlightPlan& p = g_sim.plan;
    static const std::string root = [] { char sys[2048] = ""; XPLMGetSystemPath(sys); return std::string(sys); }();
    auto cifp = [&](const std::string& icao) {
        std::string t;
        if (icao.empty()) return t;
        if (!readFile(root + "Custom Data/CIFP/" + icao + ".dat", t)) readFile(root + "Resources/default data/CIFP/" + icao + ".dat", t);
        return t;
    };
    {   // the two airports' runways and procedures (for the Flight Plan page's Procedures): read again when an airport changes
        const std::string o = p.loaded ? p.origin : std::string(), d = p.loaded ? p.dest : std::string();
        if (g_sim.depProcs.icao != o) g_sim.depProcs = o.empty() ? xpt::AirportProcs() : xpt::readAirportProcs(o, cifp(o));
        if (g_sim.arrProcs.icao != d) g_sim.arrProcs = d.empty() ? xpt::AirportProcs() : xpt::readAirportProcs(d, cifp(d));
    }
    const std::string key = p.loaded ? p.ofpId + "|" + p.origin + p.originRunway + p.sid + "." + p.sidTrans + "|" + p.dest + p.destRunway + p.star + "." + p.starTrans + "." + p.approach +
                                           "|" + std::to_string(p.legs.size()) + (p.legs.empty() ? "" : p.legs.front().ident) : std::string();
    static std::string built = "\x01";
    if (key == built) return;
    built = key;
    g_sim.map.procedures = xpt::buildProcedures(p, cifp, [](const std::string& id, double nLat, double nLon, double& la, double& lo) {
        const bool hinted = nLat != 0 || nLon != 0;   // (not "near": a macro in the Windows headers)
        float fla = (float)nLat, flo = (float)nLon;
        const XPLMNavType types = id.size() == 4 && !hinted ? xplm_Nav_Airport : (XPLMNavType)(xplm_Nav_Fix | xplm_Nav_VOR | xplm_Nav_NDB | xplm_Nav_DME | xplm_Nav_Airport);
        const XPLMNavRef r = XPLMFindNavAid(nullptr, id.c_str(), hinted ? &fla : nullptr, hinted ? &flo : nullptr, nullptr, types);
        if (r == XPLM_NAV_NOT_FOUND) return false;
        float rla = 0, rlo = 0; char outId[32] = {};
        XPLMGetNavAidInfo(r, nullptr, &rla, &rlo, nullptr, nullptr, nullptr, outId, nullptr, nullptr);
        if (id != outId) return false;
        la = rla; lo = rlo;
        return true;
    });
    if (p.loaded) logMsg("map: %d procedure line(s) for %s %s / %s %s", (int)g_sim.map.procedures.size(), p.sid.c_str(), p.originRunway.c_str(), p.star.c_str(), p.destRunway.c_str());
    planToRoute();   // (the route with them)
}

void planStep(const xpt::Actions& act) {
    static bool divertPending = false;   // the plan being fetched is a diversion
    if (act.planImport && !xpt::settings().simbriefUser.empty() && !g_sim.plan.busy) { divertPending = false; simbriefFetch(xpt::settings().simbriefUser); }
    if (act.planDivert && g_sim.plan.loaded && !xpt::settings().simbriefUser.empty() && !g_sim.plan.busy) { divertPending = true; simbriefFetch(xpt::settings().simbriefUser); }
    if (act.planDivertAlt && g_sim.plan.loaded && !g_sim.plan.alternate.empty()) {   // to the alternate, direct: the plan before kept for Undo
        xpt::FlightPlan before = g_sim.plan;
        xpt::FlightPlan& np = g_sim.plan;
        if (np.alternateLat == 0 && np.alternateLon == 0) {   // (a plan saved before the alternate's position was read: X-Plane's)
            float la = 0, lo = 0;
            const XPLMNavRef r = XPLMFindNavAid(nullptr, np.alternate.c_str(), nullptr, nullptr, nullptr, xplm_Nav_Airport);
            if (r != XPLM_NAV_NOT_FOUND) { XPLMGetNavAidInfo(r, nullptr, &la, &lo, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr); np.alternateLat = la; np.alternateLon = lo; }
        }
        const xpt::MapState& m = g_sim.map;
        if (xpt::divertToAlternate(np, m.havePos, m.lat, m.lon)) {
            if (!g_sim.planOriginal.loaded) g_sim.planOriginal = before;
            const xpt::FlightPlan& orig = g_sim.planOriginal;
            np.divertKey = !orig.divertKey.empty() ? orig.divertKey : !orig.ofpId.empty() ? orig.ofpId : orig.origin + ">" + orig.dest + "@" + orig.importedAt;
            np.status = "Diverted to " + np.dest;
            planToRoute();
            logMsg("plan: diverted to the alternate %s", np.dest.c_str());
        }
    }
    if (act.planUndoDivert && g_sim.planOriginal.loaded) {   // the plan before the diversion again (the breadcrumbs carry on)
        g_sim.plan = g_sim.planOriginal;
        g_sim.planOriginal = xpt::FlightPlan();
        g_sim.plan.status = "Diversion undone";
        planToRoute();
    }
    {   // every 2 minutes with the SimBrief ID: a new plan is loaded and announced. Never with an ID still being typed (on its first
        // digit it would ask SimBrief for pilot "1", 2026-11-27): the first check comes 5 s after the ID was last changed and finished.
        static double next = 30;
        static std::string lastId;
        const double now = XPLMGetElapsedTime();
        const xpt::Settings& st = xpt::settings();
        if (st.simbriefUser != lastId) { lastId = st.simbriefUser; next = std::max(now + 5.0, 30.0); }
        if (xpt::simbriefIdTyping()) next = std::max(next, now + 5.0);
        bool idle;
        { std::lock_guard<std::mutex> lk(g_sbMx); idle = !g_sbDone; }
        idle = idle && !g_sbRunning && !g_sbPending.want;
        if (st.notifySimbrief && !st.simbriefUser.empty() && !g_sim.plan.busy && idle && now >= next) {
            next = now + 120;
            simbriefFetch(st.simbriefUser, true);
        }
    }
    if (act.planAccept || act.planDismiss || act.planReview) {
        const bool took = act.planAccept && g_sim.planPreview.loaded;
        const xpt::FlightPlan before = g_sim.plan;
        xpt::planDecide(g_sim, act);
        if (took && divertPending && before.loaded) {   // a diversion: the old plan kept for Undo, the trail goes on, the route from here
            divertPending = false;
            if (!g_sim.planOriginal.loaded) g_sim.planOriginal = before;
            const xpt::FlightPlan& orig = g_sim.planOriginal;
            g_sim.plan.divertKey = !orig.divertKey.empty() ? orig.divertKey : !orig.ofpId.empty() ? orig.ofpId : orig.origin + ">" + orig.dest + "@" + orig.importedAt;
            const xpt::MapState& m = g_sim.map;
            // airborne: direct from where the aircraft is to the new destination's STAR (SimBrief's), or to the airport without one
            if (m.havePos && !m.onGround && g_sim.plan.legs.size() >= 2) xpt::divertFrom(g_sim.plan, true, m.lat, m.lon);
            g_sim.plan.status = "Diverted to " + g_sim.plan.dest;
        }
        if (took && !before.divertKey.empty() == false && !divertPending && g_sim.plan.divertKey.empty()) g_sim.planOriginal = xpt::FlightPlan();   // (a new flight: no diversion to undo)
        if (took) planToRoute();
    }
    if (act.procEdit != xpt::Actions::PE_NONE && g_sim.plan.loaded) {   // a runway, SID or STAR changed on the Flight Plan page (the map follows in proceduresStep)
        xpt::applyProcEdit(g_sim.plan, act.procEdit, act.procValue, g_sim.depProcs, g_sim.arrProcs);
        logMsg("plan: procedures now %s %s.%s / %s %s.%s %s", g_sim.plan.originRunway.c_str(), g_sim.plan.sid.c_str(), g_sim.plan.sidTrans.c_str(),
               g_sim.plan.destRunway.c_str(), g_sim.plan.star.c_str(), g_sim.plan.starTrans.c_str(), g_sim.plan.approach.c_str());
    }
    if (act.planClear) {   // (a fetch on its way is left to finish: X-Plane does not wait for it)
        g_sbPending = SbPending();
        g_sim.planOriginal = xpt::FlightPlan();
        g_sim.plan = xpt::FlightPlan();
        g_sim.plan.status = "Cleared";
        planToRoute();
    }
    xpt::FlightPlan fetched; std::string fetchedUser; bool fetchedQuiet = false, got = false;
    {
        std::lock_guard<std::mutex> lk(g_sbMx);
        if (g_sbDone) { g_sbDone = false; got = true; fetched = std::move(g_sbPlan); g_sbPlan = xpt::FlightPlan(); fetchedUser = g_sbPlanUser; fetchedQuiet = g_sbPlanQuiet; }
    }
    if (!g_sbRunning && g_sbThread.joinable() && got) g_sbThread.join();   // (it has finished: no wait)
    const bool importWaiting = g_sbPending.want && !g_sbPending.quiet;
    if (got && (fetchedUser != xpt::settings().simbriefUser || (fetchedQuiet && importWaiting))) {
        // asked with an ID since changed, or a quiet check overtaken by an Import waiting its turn: not shown
        if (!fetchedQuiet && !importWaiting) { g_sim.plan.busy = false; g_sim.plan.status = std::string(); }
        logMsg("SimBrief: an answer for an earlier %s set aside", fetchedUser != xpt::settings().simbriefUser ? "pilot ID" : "check");
        got = false;
    }
    if (got) {
        const int seq = g_sim.newPlanSeq;
        if (fetched.loaded) {   // the SID's and STAR's crossing restrictions, from X-Plane's procedure files (your AIRAC's first)
            char sys[2048] = "";
            XPLMGetSystemPath(sys);
            const std::string root = sys;
            const int n = xpt::addCrossings(fetched, [&](const std::string& icao) {
                std::string t;
                if (!readFile(root + "Custom Data/CIFP/" + icao + ".dat", t)) readFile(root + "Resources/default data/CIFP/" + icao + ".dat", t);
                return t;
            });
            logMsg("SimBrief: %d crossing restriction(s) from the %s and %s procedures", n, fetched.sid.empty() ? "-" : fetched.sid.c_str(), fetched.star.empty() ? "-" : fetched.star.c_str());
        }
        xpt::planFetched(g_sim, fetched, fetchedQuiet);   // into the preview: the flight plan stays until its Import
        if (g_sim.newPlanSeq != seq) logMsg("SimBrief: new plan %s offered", fetched.ofpId.c_str());
        else if (!fetchedQuiet) logMsg("SimBrief: %s", fetched.loaded ? "plan fetched for review" : fetched.status.c_str());
    }
    if (!g_sbRunning && g_sbPending.want) {   // the fetch that waited its turn
        const SbPending next = g_sbPending;
        g_sbPending = SbPending();
        if (!next.user.empty()) simbriefFetch(next.user, next.quiet);
        else if (!next.quiet) g_sim.plan.busy = false;
    }
}

// what XPTablet keeps on disk that it can download again: the map's tiles (street, satellite, the FAA's charts and those shrunk from
// them), the FAA's airspace and TFRs, VATSIM's airspace boundaries, OurAirports' facts, and the FAA charts kept for checking their
// placing. Not the user's own: settings, notes, documents, checklists, the logbook, ChartFox's sign-in
const char* const kCacheDirs[] = {"tiles", "faa_airspace", "vatspy", "ourairports", "Chart Checks"};
std::atomic<long long> g_cacheBytes{-1};   // their size on disk (-1: not counted yet), counted on a thread now and then
std::atomic<bool> g_cacheBusy{false}, g_cacheQuit{false};
std::thread g_cacheThread;   // (counts or clears them, off X-Plane's thread: there can be tens of thousands; joined when the plugin stops)
bool cacheWork(bool clear) {   // false: still at the last one
    if (g_cacheBusy.exchange(true)) return false;
    if (g_cacheThread.joinable()) g_cacheThread.join();   // (done already)
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    const std::string root = std::string(sys) + "Output/XPTablet/";
    if (clear) g_cacheBytes = -1;
    g_cacheThread = std::thread(xpt::guarded("cache", [root, clear] {
        namespace fs = std::filesystem;
        long long total = 0;
        for (const char* d : kCacheDirs) {
            std::error_code ec;
            std::vector<fs::path> files;
            for (auto it = fs::recursive_directory_iterator(fs::u8path(root + d), ec); !ec && it != fs::recursive_directory_iterator() && !g_cacheQuit; it.increment(ec)) {
                std::error_code e2;
                if (!it->is_regular_file(e2)) continue;
                if (clear) files.push_back(it->path()); else total += (long long)it->file_size(e2);
            }
            for (const auto& f : files) { if (g_cacheQuit) break; std::error_code e2; fs::remove(f, e2); }
            if (clear && !g_cacheQuit) fs::remove_all(fs::u8path(root + d), ec);   // (its empty folders)
        }
        if (!g_cacheQuit) g_cacheBytes = total;
        g_cacheBusy = false;
    }));
    return true;
}
bool g_cacheClearAsked = false;
void cacheStop() { g_cacheQuit = true; if (g_cacheThread.joinable()) g_cacheThread.join(); g_cacheQuit = false; g_cacheBusy = false; }
// Settings, Data: where the tablet's data comes from (a few times a second is plenty)
void dataInfoStep() {
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    const std::string root = sys;
    auto& d = g_sim.dataInfo;
    d.clear();
    bool indexing = false; int n = 0;
    if (g_mapStarted) xpt::aptdat::status(indexing, n);   // (the count only: not every airport copied)
    d.push_back({"Airports", !g_mapStarted ? "read when the Map or Airports page first opens" : indexing ? "reading X-Plane's scenery..." : std::to_string(n) + " in X-Plane's scenery (custom first)"});
    static bool cf = false; static float cfAt = -1000;   // (looked for once a minute, not every time)
    if (XPLMGetElapsedTime() - cfAt > 60) { cfAt = XPLMGetElapsedTime(); std::FILE* fp = std::fopen((root + "Custom Data/earth_nav.dat").c_str(), "rb"); cf = fp != nullptr; if (fp) std::fclose(fp); }
    d.push_back({"Navaids", cf ? "Custom Data (your AIRAC, e.g. Navigraph's)" : "X-Plane's own (Resources/default data)"});
    const std::string oa = xpt::ourairports::status();
    d.push_back({"Airport facts", xpt::ourairports::ready() ? "OurAirports, kept a month" : !g_ourAirportsStarted ? "OurAirports: when the Airports page opens" : oa});
    d.push_back({"Map tiles", "OpenStreetMap / Esri, kept a month; the FAA's charts two weeks"});
    {   // what Clear Cache frees (counted again every minute or so)
        static float counted = -1000;
        if (XPLMGetElapsedTime() - counted > 60 && cacheWork(false)) counted = XPLMGetElapsedTime();
        const long long b = g_cacheBytes;
        char cb[96];
        if (b < 0) std::snprintf(cb, sizeof cb, "Counting...");
        else std::snprintf(cb, sizeof cb, "%.1f MB in Output/XPTablet (tiles, airspace, airports)", b / 1048576.0);
        d.push_back({"Cache", cb});
    }
    d.push_back({"Weather", "X-Plane's own; METARs from X-Plane (or NOAA online, as chosen on the Weather page)"});
    d.push_back({"Documents", "Output/XPTablet/Documents, the aircraft's folder, AviTab's charts"});
}

void browserStop();
void resetBrowserData() {   // the helper quits first (it holds the files open); the next page shown starts it on an empty profile
    browserStop();
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    std::error_code ec;
    const auto n = std::filesystem::remove_all(std::filesystem::u8path(std::string(sys) + "Output/XPTablet/browser"), ec);
    logMsg("browser: profile erased (%d files)%s%s", (int)n, ec ? ", " : "", ec ? ec.message().c_str() : "");
}

void clearTileCache() {   // (Settings, Data: Clear Cache; Reset All)
    g_cacheClearAsked = true;
    for (auto& kv : g_tileTex) kv.second.used = 0;   // (the tiles on screen now: the first to go, fetched again as they're wanted)
}


std::vector<xpt::MapState::Traffic> g_vatsimTraffic;   // VATSIM's pilots as traffic (refreshed every few seconds while wanted)

// A VATSIM filed route's fixes, found in X-Plane's nav data one after another (each the nearest of its name to the one before):
// airways, speed and level groups, DCT and procedure names are left out (they are not fixes, or not on their own)
std::vector<xpt::MapState::RoutePoint> resolveRoute(const xpt::VatsimPilot& v) {
    std::vector<xpt::MapState::RoutePoint> out;
    auto find = [&](const std::string& id, XPLMNavType types, float nearLat, float nearLon, bool nearOk, xpt::MapState::RoutePoint& rp) {
        float la = nearLat, lo = nearLon;
        const XPLMNavRef r = XPLMFindNavAid(nullptr, id.c_str(), nearOk ? &la : nullptr, nearOk ? &lo : nullptr, nullptr, types);
        if (r == XPLM_NAV_NOT_FOUND) return false;
        float rla = 0, rlo = 0;
        char outId[32] = {};
        XPLMGetNavAidInfo(r, nullptr, &rla, &rlo, nullptr, nullptr, nullptr, outId, nullptr, nullptr);
        if (id != outId) return false;   // (a partial match)
        rp.lat = rla; rp.lon = rlo; rp.ident = id;
        return true;
    };
    xpt::MapState::RoutePoint rp;
    float la = (float)v.lat, lo = (float)v.lon;
    if (!v.departure.empty() && find(v.departure, xplm_Nav_Airport, la, lo, false, rp)) { out.push_back(rp); la = (float)rp.lat; lo = (float)rp.lon; }
    {   // from X-Plane's nav data as the map reads it: each name the one nearest the fix before it (X-Plane's own search takes the
        // nearest partial match, so a fix was dropped when another name holding it was closer), and the airways followed fix by fix
        std::vector<std::string> words;
        std::istringstream in(v.route);
        for (std::string w; in >> w;) { if (w == v.departure) continue; if (w == v.arrival) break; words.push_back(w); }
        std::vector<xpt::MapState::RoutePoint> mid;
        if (xpt::navdata::resolveRoute(la, lo, words, mid)) {
            out.insert(out.end(), mid.begin(), mid.end());
            if (!out.empty()) { la = (float)out.back().lat; lo = (float)out.back().lon; }
            if (!v.arrival.empty() && find(v.arrival, xplm_Nav_Airport, la, lo, false, rp)) out.push_back(rp);
            return out;
        }
    }
    std::string tok;
    std::istringstream in(v.route);
    while (in >> tok && out.size() < 200) {
        const size_t slash = tok.find('/');
        if (slash != std::string::npos) tok = tok.substr(0, slash);   // "KORD/09L", "WAYPT/N0450F350"
        if (tok.empty() || tok == "DCT" || tok == v.departure || tok == v.arrival) continue;
        // fixes and navaids are 2 to 5 letters; anything with a figure is an airway (J146), a procedure (FLMGO2) or a group
        bool allLetters = tok.size() >= 2 && tok.size() <= 5;
        for (char c : tok) if (c < 'A' || c > 'Z') allLetters = false;
        if (!allLetters) continue;
        if (find(tok, (XPLMNavType)(xplm_Nav_Fix | xplm_Nav_VOR | xplm_Nav_NDB), la, lo, true, rp)) {
            const double d = std::hypot((rp.lat - la) * 60.0, (rp.lon - lo) * 60.0 * std::cos(la * 3.14159265 / 180.0));
            if (d > 1500) continue;   // (the same name somewhere else in the world)
            out.push_back(rp); la = (float)rp.lat; lo = (float)rp.lon;
        }
    }
    if (!v.arrival.empty() && find(v.arrival, xplm_Nav_Airport, la, lo, false, rp)) out.push_back(rp);
    return out;
}

// The aircraft and the time, for the map (a few times a second)
void readMapState() {
    static XPLMDataRef lat = XPLMFindDataRef("sim/flightmodel/position/latitude"), lon = XPLMFindDataRef("sim/flightmodel/position/longitude");
    static XPLMDataRef psi = XPLMFindDataRef("sim/flightmodel/position/true_psi"), gs = XPLMFindDataRef("sim/flightmodel/position/groundspeed");
    static XPLMDataRef loc = XPLMFindDataRef("sim/time/local_time_sec"), zulu = XPLMFindDataRef("sim/time/zulu_time_sec");
    static XPLMDataRef days = XPLMFindDataRef("sim/time/local_date_days");
    xpt::MapState& m = g_sim.map;
    m.havePos = lat && lon;
    if (m.havePos) { m.lat = XPLMGetDatad(lat); m.lon = XPLMGetDatad(lon); }
    m.hdgTrue = psi ? XPLMGetDataf(psi) : 0.0f;
    static XPLMDataRef magPsi = XPLMFindDataRef("sim/flightmodel/position/mag_psi"), ias = XPLMFindDataRef("sim/flightmodel/position/indicated_airspeed");
    m.hdgMag = magPsi ? XPLMGetDataf(magPsi) : m.hdgTrue;
    m.iasKt = ias ? XPLMGetDataf(ias) : 0.0f;
    {   // the nearest airport's code, every 5 seconds (the Holds app: whose holding rules)
        static float nextNear = 0;
        const float now = XPLMGetElapsedTime();
        if (m.havePos && now >= nextNear) {
            nextNear = now + 5.0f;
            float la = (float)m.lat, lo = (float)m.lon;
            const XPLMNavRef r = XPLMFindNavAid(nullptr, nullptr, &la, &lo, nullptr, xplm_Nav_Airport);
            char id[32] = "";
            if (r != XPLM_NAV_NOT_FOUND) XPLMGetNavAidInfo(r, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, id, nullptr, nullptr);
            m.nearAirport = id;
        }
    }
    m.gsKt = gs ? XPLMGetDataf(gs) * 1.943844f : 0.0f;
    m.tile = tileTexture;
    static XPLMDataRef elev = XPLMFindDataRef("sim/flightmodel/position/elevation");
    m.altFt = elev ? (float)(XPLMGetDatad(elev) * 3.28084) : 0.0f;
    static XPLMDataRef vvi = XPLMFindDataRef("sim/flightmodel/position/vh_ind_fpm"), agl = XPLMFindDataRef("sim/flightmodel/position/y_agl");
    static XPLMDataRef gnd = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
    m.vsFpm = vvi ? XPLMGetDataf(vvi) : 0.0f;
    m.aglFt = agl ? XPLMGetDataf(agl) * 3.28084f : 0.0f;
    m.onGround = gnd && XPLMGetDatai(gnd) != 0;
    // other aircraft, as X-Plane's TCAS sees them (AI and multiplayer: plugins such as xPilot and LiveTraffic feed it); 0 is us
    static XPLMDataRef tNum = XPLMFindDataRef("sim/cockpit2/tcas/indicators/tcas_num_acf");
    static XPLMDataRef tLat = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/lat"), tLon = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/lon");
    static XPLMDataRef tEle = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/ele"), tPsi = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/psi");
    static XPLMDataRef tVs = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/vertical_speed"), tV = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/V_msc");
    static XPLMDataRef tWow = XPLMFindDataRef("sim/cockpit2/tcas/targets/position/weight_on_wheels");
    static XPLMDataRef tId = XPLMFindDataRef("sim/cockpit2/tcas/targets/flight_id"), tType = XPLMFindDataRef("sim/cockpit2/tcas/targets/icao_type");
    m.traffic.clear();
    if (tLat && tLon && tEle) {
        const int n = std::max(0, std::min(64, tNum ? XPLMGetDatai(tNum) : 64));
        float la[64] = {}, lo[64] = {}, el[64] = {}, ps[64] = {}, vs[64] = {}, v[64] = {};
        int wow[64] = {};
        char ids[512] = {}, types[512] = {};
        XPLMGetDatavf(tLat, la, 0, 64); XPLMGetDatavf(tLon, lo, 0, 64); XPLMGetDatavf(tEle, el, 0, 64);
        if (tPsi) XPLMGetDatavf(tPsi, ps, 0, 64);
        if (tVs) XPLMGetDatavf(tVs, vs, 0, 64);
        if (tV) XPLMGetDatavf(tV, v, 0, 64);
        if (tWow) XPLMGetDatavi(tWow, wow, 0, 64);
        if (tId) XPLMGetDatab(tId, ids, 0, 512);
        if (tType) XPLMGetDatab(tType, types, 0, 512);
        for (int i = 1; i < n; ++i) {
            if (la[i] == 0 && lo[i] == 0) continue;
            xpt::MapState::Traffic t;
            t.lat = la[i]; t.lon = lo[i]; t.altFt = el[i] * 3.28084f; t.hdg = ps[i]; t.vsFpm = vs[i]; t.gsKt = v[i] * 1.943844f; t.onGround = wow[i] != 0;
            t.callsign.assign(ids + i * 8, strnlen(ids + i * 8, 8));
            t.type.assign(types + i * 8, strnlen(types + i * 8, 8));
            // no call sign (X-Plane's AI): its type and its slot, so two of a type are not one aircraft (their trails were joined)
            if (t.callsign.empty()) t.callsign = (t.type.empty() ? std::string("TFC") : t.type) + " " + std::to_string(i);
            m.traffic.push_back(t);
        }
    }
    // and VATSIM's world (the Map's Traffic: Nearby + VATSIM World): every pilot not already in X-Plane's own list
    if (xpt::settings().mapTrafficSource == 1 && !g_vatsimTraffic.empty()) {
        std::unordered_set<std::string> have;
        for (const auto& t : m.traffic) have.insert(t.callsign);
        // and not this aircraft itself (VATSIM's data has us too, a few seconds behind): its callsign, the plan's, or where we were
        const std::string netCs = g_sim.xpilotLogin > 0 ? g_sim.xpilotCallsign : std::string();
        const std::string planCs = g_sim.plan.loaded ? g_sim.plan.callsign : std::string();
        for (const auto& t : g_vatsimTraffic)
            if (!have.count(t.callsign) && !xpt::isOwnTraffic(m, t, netCs, planCs, g_sim.acfIcao)) m.traffic.push_back(t);
    }
    // the sim's moment: this year (X-Plane keeps no year), its day of the year and its UTC time of day
    if (zulu) {
        const std::time_t now = std::time(nullptr);
        std::tm tm{};
#if defined(_WIN32)
        gmtime_s(&tm, &now);
#else
        gmtime_r(&now, &tm);
#endif
        const int year = tm.tm_year + 1900;
        long long jan1 = 0;   // days from 1970 to 1 January of the year
        for (int yy = 1970; yy < year; ++yy) jan1 += (yy % 4 == 0 && (yy % 100 != 0 || yy % 400 == 0)) ? 366 : 365;
        const double z = XPLMGetDataf(zulu);
        int d = days ? XPLMGetDatai(days) : tm.tm_yday;
        double off = loc ? (double)XPLMGetDataf(loc) - z : 0.0;
        while (off > 14 * 3600.0) off -= 86400.0;
        while (off <= -12 * 3600.0) off += 86400.0;
        // the day is the local one: UTC is a day on where local time is behind and has gone past midnight (or the other way)
        const double localTod = z + off;
        if (localTod < 0) d += 1; else if (localTod >= 86400) d -= 1;
        m.utc = (jan1 + d) * 86400LL + (long long)z;
        m.haveLocalOffset = loc != nullptr;
        m.localOffsetS = std::round(off / 900.0) * 900.0;
    }
}

// ---- the Airports page: X-Plane's airport and OurAirports' facts, with a CTAF always ---------------------------------------------
std::string g_aptSearchSent = "\x01";
std::chrono::steady_clock::time_point g_aptNearestAt;
std::string g_aptWanted;                       // the airport the page shows
std::shared_ptr<const xpt::AptGeo> g_aptGeo;   // its layout, once read
bool g_aptMergedWithOA = false;                // OurAirports' facts are in (they may come later than the layout)

const char* freqName(int kind) {
    static const char* n[7] = {"ATIS", "UNICOM", "Clearance", "Ground", "Tower", "Approach", "Departure"};
    return kind >= 0 && kind < 7 ? n[kind] : "Radio";
}
std::string oaName(const std::string& t) {
    if (t == "CTAF") return "CTAF";
    if (t == "UNIC" || t == "UNICOM") return "UNICOM";
    if (t == "TWR") return "Tower";
    if (t == "GND") return "Ground";
    if (t == "ATIS" || t == "AWOS" || t == "ASOS" || t == "AFIS") return t;
    if (t == "CLD" || t == "DEL" || t == "CD") return "Clearance";
    if (t == "APP" || t == "A/D") return "Approach";
    if (t == "DEP") return "Departure";
    if (t == "MULTICOM" || t == "MULT") return "MULTICOM";
    if (t == "RDO" || t == "FSS") return "Radio";
    return t;
}

// The airport's facts: its radio from the scenery and from OurAirports (merged, the same frequency once), and the CTAF by these rules:
// the published CTAF; else UNICOM (the CTAF at most uncontrolled US fields); else the tower's frequency, used as the CTAF when the
// tower is closed; else 122.900 (MULTICOM), the frequency for a field with none published.
// VATSIM's own CTAF for an airport (its AIP: the station marked as the CTAF when no ATC is online), asked once an airport. On VATSIM
// this is the frequency to use (it can differ from the real world's), and without one VATSIM's UNICOM, 122.800.
struct VatsimCtaf { bool done = false; double mhz = 0; std::string station; };
std::mutex g_vcMx;
std::map<std::string, VatsimCtaf> g_vatsimCtaf;
std::thread g_vcThread;
std::atomic<bool> g_vcBusy{false};   // one asked at a time (another airport waits its turn, never holding up the sim)
void vatsimCtafAsk(const std::string& icao) {
    if (g_vcBusy.load()) return;
    {
        std::lock_guard<std::mutex> lk(g_vcMx);
        if (g_vatsimCtaf.count(icao)) return;
        g_vatsimCtaf[icao] = VatsimCtaf();
    }
    if (g_vcThread.joinable()) g_vcThread.join();   // (finished: not busy)
    g_vcBusy.store(true);
    g_vcThread = std::thread(xpt::guarded("VATSIM AIP", [icao] {
        std::string body, err;
        long status = 0;
        VatsimCtaf r;
        r.done = true;
        if (wx::httpGet("https://my.vatsim.net/api/v2/aip/airports/" + icao + "/stations", body, status, err, 10, 1u << 20) && status == 200) {
            // each station: {"callsign":..,"name":..,"frequency":..,"ctaf":true|false}; the one with ctaf true
            for (size_t at = body.find("\"ctaf\""); at != std::string::npos; at = body.find("\"ctaf\"", at + 6)) {
                size_t v = body.find(':', at);
                if (v == std::string::npos) break;
                while (++v < body.size() && body[v] == ' ') {}
                if (body.compare(v, 4, "true") != 0) continue;
                const size_t open = body.rfind('{', at), close = body.find('}', at);
                if (open == std::string::npos || close == std::string::npos) break;
                const std::string obj = body.substr(open, close - open);
                auto field = [&](const char* name) {
                    const size_t k = obj.find(std::string("\"") + name + "\"");
                    if (k == std::string::npos) return std::string();
                    size_t c = obj.find(':', k);
                    if (c == std::string::npos) return std::string();
                    ++c;
                    while (c < obj.size() && (obj[c] == ' ' || obj[c] == '"')) ++c;
                    size_t e = c;
                    while (e < obj.size() && obj[e] != '"' && obj[e] != ',' && obj[e] != '}') ++e;
                    return obj.substr(c, e - c);
                };
                const double mhz = std::atof(field("frequency").c_str());
                if (mhz > 100 && mhz < 140) { r.mhz = mhz; r.station = field("callsign"); break; }
            }
        }
        { std::lock_guard<std::mutex> lk(g_vcMx); g_vatsimCtaf[icao] = r; }
        g_vcBusy.store(false);
    }));
}
// the airport's CTAF as VATSIM has it, over the real world's (once VATSIM has answered)
void vatsimCtafApply(xpt::AirportInfo& a) {
    if (a.icao.empty() || !a.found) return;
    VatsimCtaf v;
    { std::lock_guard<std::mutex> lk(g_vcMx); auto it = g_vatsimCtaf.find(a.icao); if (it == g_vatsimCtaf.end()) return; v = it->second; }
    if (!v.done) return;
    a.vatsimCtaf = v.mhz > 0 ? v.mhz : 122.800;
    a.vatsimCtafNote = v.mhz > 0 ? "VATSIM AIP" + (v.station.empty() ? std::string() : " (" + v.station + ")") : "VATSIM AIP: none set, UNICOM 122.800";
}

void buildAirportInfo() {
    xpt::AirportInfo& a = g_sim.airport;
    a.icao = g_aptWanted;
    a.busy = false;
    a.found = g_aptGeo != nullptr;
    a.geo = g_aptGeo;
    a.freqs.clear();
    a.name.clear(); a.city.clear(); a.country.clear(); a.region.clear(); a.iata.clear();
    if (!a.found) return;
    const xpt::ourairports::Info oa = xpt::ourairports::lookup(g_aptWanted);
    g_aptMergedWithOA = xpt::ourairports::ready();
    if (oa.found) { a.name = oa.name; a.city = oa.city; a.country = oa.country; a.region = oa.region; a.iata = oa.iata; }
    auto add = [&](const std::string& what, double mhz, const std::string& note) {
        for (const auto& f : a.freqs) if (std::fabs(f.mhz - mhz) < 0.003 && f.what == what) return;
        a.freqs.push_back({what, mhz, note});
    };
    for (const auto& f : g_aptGeo->freqs) add(freqName(f.kind), f.mhz, f.name);
    for (const auto& f : oa.freqs) add(oaName(f.type), f.mhz, f.desc);
    std::stable_sort(a.freqs.begin(), a.freqs.end(), [](const xpt::AirportInfo::Freq& x, const xpt::AirportInfo::Freq& y) {
        static const char* order[] = {"ATIS", "AWOS", "ASOS", "AFIS", "CTAF", "UNICOM", "MULTICOM", "Clearance", "Ground", "Tower", "Approach", "Departure"};
        auto rank = [&](const std::string& s) { for (int i = 0; i < 12; ++i) if (s == order[i]) return i; return 12; };
        return rank(x.what) < rank(y.what);
    });
    auto find = [&](const char* what) -> const xpt::AirportInfo::Freq* { for (const auto& f : a.freqs) if (f.what == what) return &f; return nullptr; };
    if (const auto* f = find("CTAF")) a.ctaf = {"CTAF", f->mhz, "Published CTAF"};
    else if (const auto* u = find("UNICOM")) a.ctaf = {"CTAF", u->mhz, "UNICOM, used as the CTAF"};
    else if (const auto* t = find("Tower")) a.ctaf = {"CTAF", t->mhz, "Tower frequency, the CTAF when the tower is closed"};
    else a.ctaf = {"CTAF", 122.900, "None published: MULTICOM 122.900"};
}

void airportsStep(const xpt::Actions& act) {
    if (!act.airportsShown && !(act.mapShown && !act.airportOpen.empty())) return;   // the Airports page, or an airport's card on the map
    if (!g_mapStarted) mapStart();   // the index lives with the map's
    if (!g_ourAirportsStarted) {
        g_ourAirportsStarted = true;
        char sys[2048] = "";
        XPLMGetSystemPath(sys);
        makeDirs(std::string(sys) + "Output/XPTablet/");
        xpt::ourairports::start(std::string(sys) + "Output/XPTablet/ourairports");
    }
    // the list: the search's results, or the nearest airports (every few seconds, as the aircraft moves)
    bool indexing = false;
    { std::vector<std::shared_ptr<const xpt::AptGeo>> l; std::vector<xpt::AptPoint> p; int n = 0; xpt::aptdat::get(l, p, indexing, n); }
    const auto now = std::chrono::steady_clock::now();
    if (indexing) { g_sim.airportStatus = "Finding X-Plane's airports..."; g_aptSearchSent = "\x01"; }
    else if (act.airportSearch != g_aptSearchSent || (act.airportSearch.empty() && now - g_aptNearestAt > std::chrono::seconds(5))) {
        g_aptSearchSent = act.airportSearch;
        g_aptNearestAt = now;
        g_sim.airportList = act.airportSearch.empty() ? (g_sim.map.havePos ? xpt::aptdat::nearest(g_sim.map.lat, g_sim.map.lon, 12) : std::vector<xpt::AptPoint>())
                                                      : xpt::aptdat::search(act.airportSearch, 12);
        g_sim.airportStatus.clear();
    }
    // the airport shown
    if (!act.airportOpen.empty() && act.airportOpen != g_aptWanted && !indexing) {
        g_aptWanted = act.airportOpen;
        g_aptGeo.reset();
        g_sim.airport = xpt::AirportInfo();
        g_sim.airport.icao = g_aptWanted;
        g_sim.airport.busy = true;
        xpt::aptdat::requestAirport(g_aptWanted);
    }
    std::shared_ptr<const xpt::AptGeo> g;
    std::string icao;
    if (xpt::aptdat::takeAirport(g, icao) && icao == g_aptWanted) { g_aptGeo = g; buildAirportInfo(); }
    if (!g_aptWanted.empty()) { vatsimCtafAsk(g_aptWanted); if (g_sim.airport.vatsimCtaf <= 0) vatsimCtafApply(g_sim.airport); }
    else if (!g_sim.airport.busy && g_sim.airport.found && !g_aptMergedWithOA && xpt::ourairports::ready()) buildAirportInfo();
}

// ---- the Documents page ------------------------------------------------------------------------------------------------------------
// PDFs and pictures from plugins/XPTablet/docs, Output/XPTablet/Documents and AviTab's charts folder. Pictures are read on a thread.
std::mutex g_docMx;
bool g_docReady = false;
std::string g_docPath, g_docError;
std::vector<uint8_t> g_docPixels;
int g_docW = 0, g_docH = 0;
// the pictures open as tabs, kept on the graphics card: going back to one shows it at once (the oldest given back past the limit)
struct DocPic { int tex = 0, w = 0, h = 0; bool light = false; double used = 0; };
std::map<std::string, DocPic> g_docPics;
size_t maxDocPics() { return xpt::settings().lowMemory ? 2 : 6; }

void listDocuments() {
    namespace fs = std::filesystem;
    xpt::DocsState& d = g_sim.docs;
    d.files.clear(); d.folders.clear(); d.listed = true; ++d.gen;
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    const std::string root = sys;
    const std::string mine = root + "Output/XPTablet/Documents";
    makeDirs(mine + "/");
    struct Where { std::string path, label; int depth; };
    // the docs folder in XPTablet's own folder first (made when missing), then the older Output one; the aircraft's folder is no
    // longer looked in (its manuals filled the list)
    const std::string docs = pluginFolder() + "/docs";
    makeDirs(docs + "/");
    std::vector<Where> where = {{docs, xpt::kDocsFolderXPTablet, 8}, {mine, xpt::kDocsFolderXPTablet, 8}};   // (the page's filters' own spelling: 2026-11-27, "docs" showed nothing)
    if (fs::exists(fs::u8path(root + "Resources/plugins/AviTab/charts"))) where.push_back({root + "Resources/plugins/AviTab/charts", xpt::kDocsFolderAviTab, 8});
    for (const Where& w : where) {
        d.folders.push_back(w.path);
        std::error_code ec;
        fs::recursive_directory_iterator it(fs::u8path(w.path), fs::directory_options::skip_permission_denied, ec), end;
        const fs::path base = fs::u8path(w.path);
        // every file, in folders up to 8 deep (it stopped at 500 files: 2026-11-28, a country's whole AIP was cut off part way)
        const size_t before = d.files.size();
        for (; !ec && it != end && d.files.size() < 50000; it.increment(ec)) {
            if (it.depth() > w.depth) { it.disable_recursion_pending(); continue; }
            if (!it->is_regular_file(ec)) continue;
            std::string ext = it->path().extension().u8string();
            for (char& c : ext) c = (char)std::tolower((unsigned char)c);
            const bool pdf = ext == ".pdf";
            if (!pdf && ext != ".png" && ext != ".jpg" && ext != ".jpeg") continue;
            xpt::DocEntry e;
            e.name = it->path().filename().u8string();
            e.path = it->path().u8string();
            e.folder = w.label;
            e.pdf = pdf;
            e.bytes = (long long)it->file_size(ec);
            {   // its folder under this top folder, kept for browsing ("/" between levels)
                const fs::path rel = it->path().parent_path().lexically_relative(base);
                std::string r = rel.empty() || rel == "." ? std::string() : rel.generic_u8string();
                if (r == ".") r.clear();
                e.dir = r;
            }
            d.files.push_back(e);
        }
        // (by folder, then name, as a file manager shows them)
        auto lower = [](std::string v) { for (char& c : v) c = (char)std::tolower((unsigned char)c); return v; };
        std::sort(d.files.begin() + (long)before, d.files.end(), [&](const xpt::DocEntry& a, const xpt::DocEntry& b) {
            const std::string da = lower(a.dir), db = lower(b.dir);
            return da != db ? da < db : lower(a.name) < lower(b.name); });
    }
    logMsg("documents: %d files", (int)d.files.size());
}

void docsStep(const xpt::Actions& act) {
    if (act.docsList) listDocuments();
    if (!act.docOpen.empty() && act.docOpen != g_sim.docs.shownPath) {
        auto kept = g_docPics.find(act.docOpen);
        if (kept != g_docPics.end()) {   // open in a tab before: shown again at once
            xpt::DocsState& d = g_sim.docs;
            kept->second.used = XPLMGetElapsedTime();
            d.shownPath = act.docOpen; d.busy = false; d.error.clear();
            d.tex = (ImTextureID)(intptr_t)kept->second.tex; d.texW = kept->second.w; d.texH = kept->second.h; d.light = kept->second.light;
            return;
        }
    }
    if (!act.docOpen.empty() && act.docOpen != g_sim.docs.shownPath) {
        if (g_docThread.joinable()) g_docThread.join();
        g_sim.docs.shownPath = act.docOpen;
        g_sim.docs.busy = true;
        g_sim.docs.error.clear();
        const std::string path = act.docOpen;
        g_docThread = std::thread(xpt::guarded("documents", [path] {
            std::string bytes, err;
            std::vector<uint8_t> px;
            int w = 0, h = 0;
            if (!readFile(path, bytes)) err = "The file could not be read";
            else {
                int n = 0;
                unsigned char* p = stbi_load_from_memory((const unsigned char*)bytes.data(), (int)bytes.size(), &w, &h, &n, 4);
                if (!p) err = "Not a picture XPTablet can show";
                else {
                    // at most 4096 across: halved until it fits
                    std::vector<uint8_t> img(p, p + (size_t)w * h * 4);
                    stbi_image_free(p);
                    while (w > 4096 || h > 4096) {
                        const int nw = w / 2, nh = h / 2;
                        std::vector<uint8_t> half((size_t)nw * nh * 4);
                        for (int y = 0; y < nh; ++y)
                            for (int x = 0; x < nw; ++x)
                                for (int c = 0; c < 4; ++c)
                                    half[((size_t)y * nw + x) * 4 + c] = (uint8_t)((img[((size_t)(2 * y) * w + 2 * x) * 4 + c] + img[((size_t)(2 * y) * w + 2 * x + 1) * 4 + c] +
                                                                                   img[((size_t)(2 * y + 1) * w + 2 * x) * 4 + c] + img[((size_t)(2 * y + 1) * w + 2 * x + 1) * 4 + c]) / 4);
                        img.swap(half); w = nw; h = nh;
                    }
                    px.swap(img);
                }
            }
            std::lock_guard<std::mutex> lk(g_docMx);
            g_docPath = path; g_docError = err; g_docPixels.swap(px); g_docW = w; g_docH = h; g_docReady = true;
        }));
    }
    std::lock_guard<std::mutex> lk(g_docMx);
    if (!g_docReady) return;
    g_docReady = false;
    xpt::DocsState& d = g_sim.docs;
    if (g_docPath != d.shownPath) return;
    d.busy = false;
    d.error = g_docError;
    d.tex = 0;
    if (!g_docError.empty() || g_docPixels.empty()) return;
    int docTex = 0;
    while (g_docPics.size() >= maxDocPics()) {   // the picture looked at longest ago gives its texture back (or its number is used again)
        auto old = g_docPics.begin();
        for (auto it = g_docPics.begin(); it != g_docPics.end(); ++it) if (it->second.used < old->second.used) old = it;
        if (!docTex) docTex = old->second.tex;
        else if (gl.DeleteTextures) { const unsigned int id = (unsigned int)old->second.tex; gl.DeleteTextures(1, &id); }
        g_docPics.erase(old);
    }
    if (!docTex) XPLMGenerateTextureNumbers(&docTex, 1);
    XPLMBindTexture2d(docTex, 0); ++g_texChanges;
    // shown smaller than they are (a zoom between levels, a big picture fitted): with their smaller copies (uploadMipmapped)
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
    uploadMipmapped(g_docW, g_docH, g_docPixels.data(), false);
    XPLMBindTexture2d(0, 0);
    d.tex = (ImTextureID)(intptr_t)docTex;
    d.texW = g_docW; d.texH = g_docH;
    {   // light or dark: the average brightness over a sample of its pixels
        double sum = 0; size_t n = 0;
        for (size_t i = 0; i + 3 < g_docPixels.size(); i += 4 * 97) { sum += 0.30 * g_docPixels[i] + 0.59 * g_docPixels[i + 1] + 0.11 * g_docPixels[i + 2]; ++n; }
        d.light = n > 0 && sum / n > 150;
    }
    g_docPics[d.shownPath] = {docTex, g_docW, g_docH, d.light, XPLMGetElapsedTime()};
    std::vector<uint8_t>().swap(g_docPixels);
}

// ---- a Custom theme's picture: from plugins/XPTablet/backgrounds (listed when asked), loaded when the theme wants it --------------
int g_bgTex = 0;
void backgroundStep(const xpt::Actions& act) {
    namespace fs = std::filesystem;
    const std::string dir = pluginFolder() + "/backgrounds";
    static bool listed = false;
    if (act.backgroundsList || !listed) {
        listed = true;
        makeDirs(dir + "/");
        g_sim.backgroundsFolder = dir;
        g_sim.backgroundFiles.clear();
        std::error_code ec;
        for (fs::directory_iterator it(fs::u8path(dir), ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            std::string ext = it->path().extension().u8string();
            for (char& c : ext) c = (char)std::tolower((unsigned char)c);
            if (ext == ".png" || ext == ".jpg" || ext == ".jpeg") g_sim.backgroundFiles.push_back(it->path().filename().u8string());
        }
        std::sort(g_sim.backgroundFiles.begin(), g_sim.backgroundFiles.end());
    }
    if (act.backgroundWanted == g_sim.bgPicture) return;
    g_sim.bgPicture = act.backgroundWanted;
    g_sim.bgTex = 0; g_sim.bgW = g_sim.bgH = 0; g_sim.bgAverage = -1; g_sim.bgAccent = -1;
    if (g_sim.bgPicture.empty() || g_sim.bgPicture.find_first_of("/\\") != std::string::npos) return;
    std::string bytes;
    if (!readFile(dir + "/" + g_sim.bgPicture, bytes)) { logMsg("background: could not read %s", g_sim.bgPicture.c_str()); return; }
    int w = 0, h = 0, n = 0;
    unsigned char* p = stbi_load_from_memory((const unsigned char*)bytes.data(), (int)bytes.size(), &w, &h, &n, 4);
    if (!p) { logMsg("background: not a picture: %s", g_sim.bgPicture.c_str()); return; }
    std::vector<uint8_t> img(p, p + (size_t)w * h * 4);
    stbi_image_free(p);
    while (w > 2048 && h > 2) {   // at most 2048 across: halved until it fits (the tablet is 800 across)
        const int nw = w / 2, nh = h / 2;
        std::vector<uint8_t> half((size_t)nw * nh * 4);
        for (int y = 0; y < nh; ++y) for (int x = 0; x < nw; ++x) for (int c = 0; c < 4; ++c)
            half[((size_t)y * nw + x) * 4 + c] = (uint8_t)((img[((size_t)(2 * y) * w + 2 * x) * 4 + c] + img[((size_t)(2 * y) * w + 2 * x + 1) * 4 + c] +
                                                           img[((size_t)(2 * y + 1) * w + 2 * x) * 4 + c] + img[((size_t)(2 * y + 1) * w + 2 * x + 1) * 4 + c]) / 4);
        img.swap(half); w = nw; h = nh;
    }
    xpt::pictureColors(img.data(), w, h, g_sim.bgAverage, g_sim.bgAccent);   // its background (average, deeper) and accent (its strongest colour)
    if (!g_bgTex) XPLMGenerateTextureNumbers(&g_bgTex, 1);
    XPLMBindTexture2d(g_bgTex, 0); ++g_texChanges;
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
    gl.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    gl.TexImage2D(GL_TEXTURE_2D, 0, (GLint)GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.data());
    XPLMBindTexture2d(0, 0);
    g_sim.bgTex = (ImTextureID)(intptr_t)g_bgTex; g_sim.bgW = w; g_sim.bgH = h;
}

// ---- the Checklists page: the aircraft's own checklist, if it has one ------------------------------------------------------------
// Output/XPTablet/Checklists/<ICAO>.txt, or xptablet_checklist.txt in the aircraft's folder ("# Section", then "Item | VALUE" lines).
void loadChecklist() {
    g_sim.checklistText.clear();
    g_sim.checklistSource.clear();
    char sys[2048] = "";
    XPLMGetSystemPath(sys);
    makeDirs(std::string(sys) + "Output/XPTablet/Checklists/");
    std::vector<std::pair<std::string, std::string>> cands;
    if (!g_sim.acfIcao.empty()) cands.push_back({std::string(sys) + "Output/XPTablet/Checklists/" + g_sim.acfIcao + ".txt", "Checklists/" + g_sim.acfIcao + ".txt"});
    const std::string acf = aircraftDir();
    if (!acf.empty()) cands.push_back({acf + "xptablet_checklist.txt", "the aircraft's xptablet_checklist.txt"});
    for (const auto& c : cands) if (readFile(c.first, g_sim.checklistText)) { g_sim.checklistSource = "From " + c.second; return; }
    // the Airbus types: the bundled checklists (FlightGear A320-family, GPL-2), the lines for this type and its engine
    static const char* const kAirbus[] = {"A319", "A320", "A20N", "A321", "A21N", "A339", "A333", "A346"};
    bool airbus = false;
    for (const char* t : kAirbus) airbus = airbus || g_sim.acfIcao == t;
    if (!airbus) return;
    char path[2048] = "";
    XPLMGetPluginInfo(XPLMGetMyID(), nullptr, path, nullptr, nullptr);
    std::string dir = path;
    for (int up = 0; up < 2; ++up) { const size_t cut = dir.find_last_of("/\\"); if (cut != std::string::npos) dir.resize(cut); }
    std::string text;
    if (!readFile(dir + "/checklists/airbus.txt", text)) return;
    // the engine: ToLiss's single-aisles say which (AirbusFBW/EngineTypeIndex: 0 IAE V2500, 3 LEAP-1A seen; 1 CFM56, 2 PW1100G taken
    // as the others); the A330-900 has Trent 7000s, the A340-600 Trent 500s
    std::string eng, engName;
    const std::string& ic = g_sim.acfIcao;
    if (ic == "A339") { eng = "TRENT7000"; engName = "Trent 7000"; }
    else if (ic == "A346") { eng = "TRENT500"; engName = "Trent 500"; }
    else if (XPLMDataRef r = XPLMFindDataRef("AirbusFBW/EngineTypeIndex")) {
        const int k = (XPLMGetDataRefTypes(r) & xplmType_Int) ? XPLMGetDatai(r) : (int)XPLMGetDataf(r);
        static const char* const ids[4] = {"V2500", "CFM56", "PW1100G", "LEAP"}, *names[4] = {"IAE V2500", "CFM56", "PW1100G", "LEAP-1A"};
        if (k >= 0 && k < 4) { eng = ids[k]; engName = names[k]; }
    }
    const std::string out = xpt::checklistFor(text, ic, eng);
    g_sim.checklistText = out;
    g_sim.checklistSource = "Airbus checklists (FlightGear A320-family, GPL-2)" + (engName.empty() ? std::string() : "  \xC2\xB7  " + engName);
}

// ---- Notes: kept in Output/preferences/XPTablet_notes.txt --------------------------------------------------------------------------
std::string notesPath() { const std::string s = settingsPath(); return s.empty() ? s : s.substr(0, s.size() - 4) + "_notes.txt"; }
void loadNotes() { std::string t; if (readFile(notesPath(), t)) xpt::notesFromText(t); }
void saveNotes() {
    FILE* f = std::fopen(notesPath().c_str(), "wb");
    if (!f) return;
    const std::string t = xpt::notesToText();
    std::fwrite(t.data(), 1, t.size(), f);
    std::fclose(f);
}

// ---- Logbook: kept in Output/XPTablet/logbook.txt -------------------------------------------------------------------------------
std::string logbookPath() { char sys[1024] = {0}; XPLMGetSystemPath(sys); return std::string(sys) + "Output" + XPLMGetDirectorySeparator() + "XPTablet" + XPLMGetDirectorySeparator() + "logbook.txt"; }
void loadLogbook() { std::string t; if (readFile(logbookPath(), t)) xpt::logbookFromText(t); }
void saveLogbook() {
    std::string sys = logbookPath(); const std::string dir = sys.substr(0, sys.find_last_of("/\\"));
#if defined(_WIN32)
    CreateDirectoryA(dir.c_str(), nullptr);
#else
    mkdir(dir.c_str(), 0755);
#endif
    FILE* f = std::fopen(sys.c_str(), "wb"); if (!f) return;
    const std::string t = xpt::logbookToText(); std::fwrite(t.data(), 1, t.size(), f); std::fclose(f);
}

// One UI frame per sim frame, built by whichever of the two surfaces is drawn first and shared by the other.
// ---- media: what plays on the computer, its cover, and the radio's effect on it (Windows, Linux; macOS: Spotify and Music) ------------
int g_artTex = 0;
bool g_pttCmd = false;   // xPilot's push-to-talk command is held (or toggled on)
void mediaStep(const xpt::Actions& act) {
#if defined(__APPLE__)
    g_sim.mac = true;   // (the tablet says what the Mac's media controls reach: Spotify and Music)
#endif
    const xpt::Settings& st = xpt::settings();
    if (!st.mediaEnabled) { xpt::media::stop(); g_sim.media = xpt::MediaState(); g_sim.media.supported = true; return; }
    xpt::media::start();
    if (act.media) xpt::media::command(act.media);
    if (act.mediaSeek >= 0) xpt::media::seek(act.mediaSeek);
    if (act.mediaPlayerVol >= 0) xpt::media::setPlayerVolume(act.mediaPlayerVol);
    if (act.mediaMasterVol >= 0) xpt::media::setMasterVolume(act.mediaMasterVol);
    if (act.mediaPlayerMute >= 0) xpt::media::setMuted(false, act.mediaPlayerMute != 0);
    if (act.mediaMasterMute >= 0) xpt::media::setMuted(true, act.mediaMasterMute != 0);
    // the radios: xPilot says when COM1 or COM2 is receiving (looked for now and then: it may load after us)
    static XPLMDataRef com1 = nullptr, com2 = nullptr, rxOld = nullptr, ptt = nullptr, vu = nullptr;
    static float radioLookedAt = -100;   // (by the clock: the tablet is not drawn every frame)
    const float radioNow = XPLMGetElapsedTime();
    // X-Plane's own radios too: its ATC, ATIS and plugins' voices received on COM1 / COM2, and the pilot's voice sent
    static XPLMDataRef xpRx1 = XPLMFindDataRef("sim/atc/com1_rx"), xpRx2 = XPLMFindDataRef("sim/atc/com2_rx");
    static XPLMDataRef xpTx1 = XPLMFindDataRef("sim/atc/com1_tx"), xpTx2 = XPLMFindDataRef("sim/atc/com2_tx");
    if (radioNow - radioLookedAt > 3.0f && ((!com1 && !rxOld) || !ptt || !vu)) {
        radioLookedAt = radioNow;
        vu = XPLMFindDataRef("xpilot/audio/vu");   // xPilot 4: the level of what is heard now
        com1 = XPLMFindDataRef("xpilot/audio/com1_rx");
        com2 = XPLMFindDataRef("xpilot/audio/com2_rx");
        rxOld = XPLMFindDataRef("xpilot/audio/rx");
        ptt = XPLMFindDataRef("xpilot/ptt");   // 1 while push-to-talk is held
    }
    auto on = [](XPLMDataRef r) {
        if (!r) return false;
        return (XPLMGetDataRefTypes(r) & xplmType_Int) ? XPLMGetDatai(r) != 0 : XPLMGetDataf(r) > 0.5f;
    };
    // xPilot's xpilot/audio/vu is the MICROPHONE's level (its client sets it from AFV's input peak, all the time, PTT or not), not
    // what is heard: read as "receiving" it lowered the music whenever the pilot spoke (2026-11-30). It is the "microphone" switch now.
    bool pilotMic = false;
    if (vu) {
        static float micUntil = -1;
        const float level = (XPLMGetDataRefTypes(vu) & xplmType_Float) ? XPLMGetDataf(vu) : (float)XPLMGetDatai(vu);
        if (level > 0.05f) micUntil = radioNow + 0.6f;   // (held a moment over the gaps between words)
        pilotMic = radioNow < micUntil;
    }
    // X-Plane's ATC: its com1_rx / com2_rx (and _tx) can stay on with nothing said (a radio set to receive), and the media was paused
    // for "X-Plane ATC" with no one talking (2026-11-22). So a flag counts only while it is fresh: one on for more than 20 seconds
    // without a break is a radio's setting, not a voice, until it goes off again. With xPilot connected, X-Plane's ATC is not used.
    auto fresh = [&](XPLMDataRef r, float& since) {
        const bool v = on(r);
        if (!v) { since = -1; return false; }
        if (since < 0) since = radioNow;
        return radioNow - since < 20.0f;
    };
    static float rx1Since = -1, rx2Since = -1, tx1Since = -1, tx2Since = -1, prx1Since = -1, prx2Since = -1, prxOldSince = -1;
    // heard: xPilot's com1_rx / com2_rx (AFV's receive lights: on while a voice comes in on that radio), counted while fresh like
    // X-Plane's (a flag stuck on is a radio's setting, not a voice); older xPilots: their one receive flag
    const bool pilotRx = fresh(com1, prx1Since) | fresh(com2, prx2Since) | fresh(rxOld, prxOldSince);
    const bool xpilotOnline = g_sim.xpilotLogin > 0;
    const bool xpRx = !xpilotOnline && (fresh(xpRx1, rx1Since) | fresh(xpRx2, rx2Since));
    const bool xpTx = !xpilotOnline && (fresh(xpTx1, tx1Since) | fresh(xpTx2, tx2Since));
    // xPilot's push-to-talk: its dataref, and also its command itself (a key or button bound to it: some versions of xPilot do not
    // set the dataref then)
    static bool pttWatched = false;
    if (!pttWatched && radioLookedAt == radioNow) {   // (when the datarefs were just looked for)
        for (const char* name : {"xpilot/ptt", "xpilot/toggle_ptt"}) {
            if (XPLMCommandRef c = XPLMFindCommand(name)) {
                XPLMRegisterCommandHandler(c, [](XPLMCommandRef, XPLMCommandPhase phase, void* toggle) -> int {
                    xpt::crashlog::In crashIn_("xPilot's push-to-talk (watched)");
                    if (toggle) { if (phase == xplm_CommandBegin) g_pttCmd = !g_pttCmd; }
                    else g_pttCmd = phase != xplm_CommandEnd;
                    return 1;   // (xPilot still gets it)
                }, 1, (void*)(intptr_t)(std::strcmp(name, "xpilot/toggle_ptt") == 0));
                pttWatched = true;
            }
        }
    }
    const bool pilotTx = on(ptt) || g_pttCmd;
    const bool rx = pilotRx || xpRx, tx = pilotTx || xpTx;
    // what lowers it, as switched on (Settings, Media): ATC heard, the microphone, push-to-talk
    const bool byRx = st.duckOnRx && rx, byMic = st.duckOnMic && pilotMic, byTx = st.duckOnPtt && tx;
    const char* who = byTx ? (pilotTx ? "PTT" : "X-Plane PTT") : byMic ? "microphone" : pilotRx ? "xPilot" : "X-Plane ATC";
    // (a tablet that is off or flat leaves the media alone)
    xpt::media::setOutput(st.mediaOutput);
    xpt::media::setDuck(xpt::tabletPoweredOn() ? st.mediaDuck : 0, byRx || byMic || byTx, byRx || byMic || byTx ? who : "", byTx || byMic ? st.duckTx : st.duckRx,
                        st.duckOnRx);   // (talking, by PTT or the microphone: the transmitting level)
    const xpt::media::Now n = xpt::media::now();
    xpt::MediaState& m = g_sim.media;
    m.supported = n.supported; m.active = n.active; m.app = n.app; m.title = n.title; m.artist = n.artist; m.album = n.album;
    m.playing = n.playing; m.canPrev = n.canPrev; m.canNext = n.canNext;
    m.posSec = n.posSec; m.lenSec = n.lenSec; m.canSeek = n.canSeek;
    m.radioRx = rx || n.radioApp;
    m.radioTx = tx;
    m.radioMic = pilotMic;
    m.radioSource = rx ? (pilotRx ? "xPilot" : "X-Plane ATC") : n.radioApp ? n.radioAppName : "";
    m.ducked = n.ducked;
    m.playerVolume = n.playerVolume; m.masterVolume = n.masterVolume; m.playerMuted = n.playerMuted; m.masterMuted = n.masterMuted;
    m.outputs.clear(); for (const auto& o : n.outputs) m.outputs.push_back({o.id, o.name});
    // the cover, into a texture of its own (mipmapped: it is shown small and large)
    static int version = 0;
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    if (xpt::media::takeArt(version, px, w, h)) {
        // the new cover goes into the other of two textures, so the old one can fade out under it (Media page and pull-down)
        static int artTex2 = 0;
        if (m.art && m.artW > 0) { m.artPrev = m.art; m.artPrevW = m.artW; m.artPrevH = m.artH; }
        else { m.artPrev = 0; m.artPrevW = m.artPrevH = 0; }
        m.artChangedAt = ImGui::GetTime();
        if (g_artTex && loadGl()) { if (!artTex2) XPLMGenerateTextureNumbers(&artTex2, 1); std::swap(g_artTex, artTex2); }
        m.artColor = 0;
        if (w > 0 && h > 0) {   // its colour: the average of its more colourful pixels, made deeper (white text stays clear on it)
            double r = 0, g = 0, b = 0, wsum = 0;
            for (size_t i = 0; i + 3 < px.size(); i += 4 * 7) {
                const double pr = px[i], pg = px[i + 1], pb = px[i + 2];
                const double mx = std::max(pr, std::max(pg, pb)), mn = std::min(pr, std::min(pg, pb));
                const double wgt = 0.15 + (mx - mn) / 255.0;   // (colourful pixels count more than greys)
                r += pr * wgt; g += pg * wgt; b += pb * wgt; wsum += wgt;
            }
            if (wsum > 0) {
                r /= wsum; g /= wsum; b /= wsum;
                const double mx = std::max(1.0, std::max(r, std::max(g, b))), k = std::min(1.0, 150.0 / mx);
                m.artColor = IM_COL32((int)(r * k), (int)(g * k), (int)(b * k), 255);
            }
        }
        if (w > 0 && h > 0 && loadGl()) {
            if (!g_artTex) XPLMGenerateTextureNumbers(&g_artTex, 1);
            XPLMBindTexture2d(g_artTex, 0); ++g_texChanges;
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, 0x2703 /* GL_LINEAR_MIPMAP_LINEAR */);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)GL_CLAMP_TO_EDGE);
            gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)GL_CLAMP_TO_EDGE);
            uploadMipmapped(w, h, px.data(), true);
            XPLMBindTexture2d(0, 0);
            m.artW = w; m.artH = h;
        } else {
            m.artW = m.artH = 0;
        }
    }
    m.art = (n.active && g_artTex && m.artW > 0) ? (ImTextureID)(intptr_t)g_artTex : 0;
}

void ensureFrame() {
    // OpenGL's functions are looked up before anything here uses them. Local Connect's picture came here first when the tablet had
    // never been drawn in the sim (no cockpit tablet in the aircraft, its window never opened) and a device connected: the fonts'
    // texture was then made through pointers still empty, a call to address 0 (X-Plane closed: 2026-11-22, the A330 at KMDW).
    if (!g_ctx || !loadGl()) return;
    const int cycle = XPLMGetCycleNumber();
    if (cycle == g_frameCycle) return;
    g_frameCycle = cycle;
    {
        ++g_perf.frames;
        const double t = XPLMGetElapsedTime();
        if (g_perf.since < 0) g_perf.since = t;
        if (t - g_perf.since >= 60) {
            const double perFrame = (g_perf.buildMs + g_perf.picMs) / std::max(1, g_perf.frames);
            if (perFrame > 1.0) {
                size_t verts = 0; for (const auto& b : g_batches) verts += b.i.size();
                logMsg("tablet's cost over the last minute: %.2f ms a frame (pages built %d times, %.2f ms each; picture drawn %d times, %.2f ms each; shown %.1f times a frame); app %d, %zu vertices, %zu traffic",
                       perFrame, g_perf.builds, g_perf.buildMs / std::max(1, g_perf.builds), g_perf.pics, g_perf.picMs / std::max(1, g_perf.pics),
                       g_perf.shows / (double)std::max(1, g_perf.frames), xpt::currentApp(), verts, g_sim.map.traffic.size());
            }
            g_perf = PerfTally(); g_perf.since = t;
        }
    }
    {   // Settings, Performance: the tablet draws itself at most so many times a second; between, its last picture is shown again
        // (and Local Connect's devices get no newer one). Kept to the rate on average, whatever X-Plane's own frame rate.
        static double nextAt = -1;
        static bool wasQuiet = false;
        int cap = xpt::tabletFrameCap();
        // the Map far out and still: fewer pictures (tabletQuietCap); a press, a held button or a device's finger ends that at once
        const int quietCap = xpt::tabletQuietCap();
        const bool quiet = quietCap > 0 && !g_captureDown && !xpt::pointerPending() && XPLMGetElapsedTime() > g_remotePointerUntil;
        if (quiet && (cap == 0 || quietCap < cap)) cap = quietCap;
        if (wasQuiet && !quiet) nextAt = -1;   // (answered this frame, not when the slow picture was due)
        wasQuiet = quiet;
        const double now = XPLMGetElapsedTime();
        if (cap > 0) {
            const double iv = 1.0 / cap;
            if (nextAt > 0 && now < nextAt - 0.002) return;   // (2 ms early is on time: X-Plane's frames do not come exactly)
            nextAt = (nextAt < 0 || now - nextAt > iv) ? now + iv : nextAt + iv;
        } else nextAt = -1;
        g_lastBuildAt = now;
    }
    ImGui::SetCurrentContext(g_ctx);
    const bool winShown = g_win && XPLMGetWindowIsVisible(g_win);
    float ww = 800, wh = 480;
    if (winShown) windowLayout(ww, wh);
    float aspect;
    if (panelActive()) { float pl, pb, pw, ph; panelPicture(pl, pb, pw, ph); aspect = pw / std::max(1.0f, ph); }   // the picture's shape (to the rectangle's edges)
    else aspect = ww / wh;
    g_logW = xpt::kLogicalH * std::max(0.6f, std::min(2.6f, aspect));
    if (winShown) {
        g_winScale = std::min(ww / g_logW, wh / xpt::kLogicalH);
        g_winOx = (ww - g_logW * g_winScale) * 0.5f;
        g_winOy = (wh - xpt::kLogicalH * g_winScale) * 0.5f;
    }
    // pixels per layout unit, for crisp text: the larger of the two surfaces
    float need = 1.0f;
    if (panelActive()) { float pl, pb, pw, ph; panelPicture(pl, pb, pw, ph); need = std::max(need, ph / xpt::kLogicalH); }
    // (in VR the window is small in X-Plane's units, 800 x 480, however near it hangs: drawn finer, as Settings, Performance has it)
    const float winFine = winShown && XPLMWindowIsInVR(g_win) ? (float)xpt::settings().vrSharp : 1.0f;
    if (winShown) need = std::max(need, g_winScale * std::max(winFine, g_drUiScale ? std::max(1.0f, XPLMGetDataf(g_drUiScale)) : 1.0f));
    if (g_mirrorScale > 0) need = std::max(need, g_mirrorScale);   // (a device is shown the tablet at this scale: the letters as fine)
    need = std::max(1.0f, std::min(3.0f, need));
    if (g_fontScale <= 0 || std::fabs(need - g_fontScale) > 0.08f * g_fontScale) buildFonts(need);

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(g_logW, xpt::kLogicalH);
    const auto now = std::chrono::steady_clock::now();
    const float dt = g_lastFrame.time_since_epoch().count() ? std::chrono::duration<float>(now - g_lastFrame).count() : 1.0f / 60.0f;
    io.DeltaTime = std::max(1e-4f, std::min(0.5f, dt));
    g_lastFrame = now;

    // the pointer: over the floating window (its cursor callback reports that), else on the cockpit tablet, else nowhere
    // (not while a paired device's finger is on it, nor while a press still waits its frame)
    if (!g_captureDown && cycle - g_winHoverCycle > 1 && XPLMGetElapsedTime() > g_remotePointerUntil && !xpt::pointerPending()) {
        float px = 0, py = 0;
        const bool onPanel = panelPointer(px, py);
        if (onPanel) xpt::queuePointer(px, py, -1);
        if (!onPanel && !ImGui::IsMouseDown(0)) xpt::queuePointer(-FLT_MAX, -FLT_MAX, -1);
    }

    g_sim.onPanel = panelActive();
    g_sim.panel[0] = g_panelLeft; g_sim.panel[1] = g_panelBottom; g_sim.panel[2] = g_panelWidth; g_sim.panel[3] = g_panelHeight;
    g_sim.panelEnabled = g_panelEnabled != 0; g_sim.panelPowered = g_panelPowered != 0;
    g_sim.brightness = g_brightness;
    g_sim.aviTabRunning = g_aviTabRunning;
    g_sim.pixelScale = g_fontScale;

    xpt::pumpPointer();   // (the pointer, whoever moved it: a step a frame, each press a frame after the pointer is on its spot)
    const auto perfT0 = std::chrono::steady_clock::now();
    ImGui::NewFrame();
    xpt::Actions act;
    xpt::crashlog::In crashIn_("the tablet's frame: building its page");
    {   // (which page, in the record if it crashes)
        static char where[96];
        std::snprintf(where, sizeof where, "the tablet's frame: building its page (app %d)", xpt::currentApp());
        xpt::crashlog::here(where);
    }
    {   // a C++ error while the page is built: ImGui's stacks put back as they were after NewFrame, the page closed, nothing acted on
        ImGuiErrorRecoveryState rs;
        ImGui::ErrorRecoveryStoreState(&rs);
        const char* failed = nullptr; std::string why;
        try { xpt::build(g_fonts, g_sim, g_logW, xpt::kLogicalH, act); }
        catch (const std::exception& e) { failed = "x"; why = e.what(); }
        catch (...) { failed = "x"; why = "(not a std::exception)"; }
        if (failed) {
            callbackFailed(why.c_str());
            ImGui::ErrorRecoveryTryToRecoverState(&rs);
            for (ImGuiWindow* w : ImGui::GetCurrentContext()->Windows) if (w->DrawList->_Splitter._Count > 1) w->DrawList->ChannelsMerge();
            act = xpt::Actions();
            xpt::recoverAfterError();
        }
    }
    xpt::crashlog::here("the tablet's frame: drawing it and acting on its presses");
    ImGui::Render();
    xpt::clipDrawData(ImGui::GetDrawData(), g_batches);
    ++g_batchGen;
    g_perf.buildMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - perfT0).count(); ++g_perf.builds;
#if defined(XPT_LOCAL_CONNECT)
    // Local Connect: a device forgotten, a pairing declined
    if (!act.localForget.empty()) xpt::localserver::forget(act.localForget);
    if (act.localPairDeny) xpt::localserver::denyPairing();
#endif
    {   // the Navigation page's search: X-Plane's navaids and fixes (airports: the Airports app) whose code starts with it, or whose name holds it
        static std::string last;
        if (act.navSearch != last) {
            last = act.navSearch;
            g_sim.navHits.clear();
            if (last.size() >= 2) {
                struct Hit { xpt::SimState::NavHit h; int rank; double d; };
                std::vector<Hit> hits;
                const int want = xplm_Nav_NDB | xplm_Nav_VOR | xplm_Nav_ILS | xplm_Nav_Localizer | xplm_Nav_Fix | xplm_Nav_DME;
                for (XPLMNavRef r = XPLMGetFirstNavAid(); r != XPLM_NAV_NOT_FOUND; r = XPLMGetNextNavAid(r)) {
                    XPLMNavType type = xplm_Nav_Unknown;
                    float la = 0, lo = 0, hgt = 0, hdg = 0;
                    int freq = 0;
                    char id[32] = "", name[256] = "", reg[16] = "";
                    XPLMGetNavAidInfo(r, &type, &la, &lo, &hgt, &freq, &hdg, id, name, reg);
                    if (!(type & want)) continue;
                    const std::string ids = id;
                    int rank = -1;
                    if (ids == last) rank = 0;
                    else if (ids.compare(0, last.size(), last) == 0) rank = 1;
                    else if (last.size() >= 3) {
                        std::string up = name;
                        for (char& c : up) c = (char)std::toupper((unsigned char)c);
                        if (up.find(last) != std::string::npos) rank = 2;
                    }
                    if (rank < 0) continue;
                    Hit h;
                    h.h.type = (int)type; h.h.ident = ids; h.h.name = name; h.h.lat = la; h.h.lon = lo; h.h.freq = (float)freq; h.h.region = reg;
                    h.rank = rank;
                    const double dl = (la - g_sim.map.lat), dlo = (lo - g_sim.map.lon) * std::cos(g_sim.map.lat * 0.0174533);
                    h.d = g_sim.map.havePos ? dl * dl + dlo * dlo : 0;
                    hits.push_back(std::move(h));
                    if (hits.size() > 4000) break;
                }
                std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.rank != b.rank ? a.rank < b.rank : a.d < b.d; });
                for (size_t i = 0; i < hits.size() && i < 60; ++i) {
                    if (hits[i].rank == 0 && i < 6) {   // (an exact match: the airport nearest it, whose country's holding rules apply)
                        float la = (float)hits[i].h.lat, lo = (float)hits[i].h.lon;
                        const XPLMNavRef a = XPLMFindNavAid(nullptr, nullptr, &la, &lo, nullptr, xplm_Nav_Airport);
                        char aid[32] = "";
                        if (a != XPLM_NAV_NOT_FOUND) XPLMGetNavAidInfo(a, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, aid, nullptr, nullptr);
                        hits[i].h.nearAirport = aid;
                    }
                    g_sim.navHits.push_back(hits[i].h);
                }
                // the published holds at the exact match nearest you (its code and region), from earth_hold.dat (your AIRAC's first)
                g_sim.navHolds.clear();
                if (!hits.empty() && hits[0].rank == 0) {
                    static std::vector<xpt::hold::PublishedHold> all;
                    static bool read = false;
                    if (!read) {
                        read = true;
                        std::string t;
                        if (!readFile(g_cfXpRoot + "Custom Data/earth_hold.dat", t)) readFile(g_cfXpRoot + "Resources/default data/earth_hold.dat", t);
                        size_t p0 = 0;
                        while (p0 < t.size()) {
                            size_t e = t.find('\n', p0); if (e == std::string::npos) e = t.size();
                            xpt::hold::PublishedHold ph;
                            if (xpt::hold::parseHoldLine(t.substr(p0, e - p0), ph)) all.push_back(std::move(ph));
                            p0 = e + 1;
                        }
                        logMsg("%d published holds read (earth_hold.dat)", (int)all.size());
                    }
                    const xpt::SimState::NavHit& top = hits[0].h;
                    for (const auto& ph : all)
                        if (ph.ident == top.ident && (top.region.empty() || ph.region == top.region)) g_sim.navHolds.push_back(ph);
                }
            }
        }
    }
    if (act.com1Standby > 0) {   // the headset on the Airports page: that frequency into COM1's standby (8.33 kHz steps, in kHz)
        static XPLMDataRef c = XPLMFindDataRef("sim/cockpit2/radios/actuators/com1_standby_frequency_hz_833");
        if (c) XPLMSetDatai(c, (int)std::lround(act.com1Standby * 1000.0));
    }
    if (!act.metarSearch.empty()) {   // X-Plane's (asked in the flight loop) or NOAA's (the worker), as set on the Weather page
        g_sim.metar = xpt::MetarLookup(); g_sim.metar.icao = act.metarSearch; g_sim.metar.busy = true;
        if (xpt::settings().metarSource == 0 && xpMetarFn()) { g_sim.metar.source = "X-Plane"; g_xpMetarWant = act.metarSearch; }
        else { g_sim.metar.source = "NOAA"; xpt::metarRequest(act.metarSearch); }   // (X-Plane before 12 has no METAR call: NOAA)
    }
    if (act.ground != xpt::GA_NONE) g_pendingGround = act;   // carried out from the flight loop, not from inside drawing
    browserStep(act);
    mapStep(act);
    planStep(act);
    chartfoxStep(act);
    proceduresStep();
    acarsStep(act);
    xpilotStep(act);
    mediaStep(act);
    backgroundStep(act);
    {   // the Map's traffic card: its aircraft on VATSIM (and its filed route); VATSIM's world as traffic when chosen
        const bool world = act.mapShown && xpt::settings().mapTraffic && xpt::settings().mapTrafficSource == 1;
        // VATSIM's controllers: for the Airports page, the Map's ATC layer, and the notifications for the flight's airports
        const bool atc = act.airportsShown || (act.mapShown && xpt::settings().mapAirspaces) || (xpt::settings().vatsimAtcNotes && g_sim.plan.loaded);
        if (act.mapShown && xpt::settings().mapAirspaces) {   // VATSIM's airspaces: read once (kept a week in Output/XPTablet/vatspy)
            char sys[2048] = "";
            XPLMGetSystemPath(sys);
            xpt::airspace::start(std::string(sys) + "Output/XPTablet/vatspy");
            g_sim.map.airspaces = xpt::airspace::get(g_sim.map.airspaceStatus);
        }
        {   // the FAA's airspace (the Map's Airspace menu): around the view, kept 28 days in Output/XPTablet/faa_airspace; TFRs every 15 minutes
            const xpt::Settings& st = xpt::settings();
            const bool cls = st.aspB || st.aspC || st.aspD || st.aspE, sua = st.aspRP || st.aspMoa || st.aspWA;
            if (act.mapShown && (cls || sua || st.aspTfr)) {
                char sys[2048] = "";
                XPLMGetSystemPath(sys);
                xpt::faasp::start(std::string(sys) + "Output/XPTablet/faa_airspace");
                double vla = 0, vlo = 0; int vz = 0; float vr = 0;
                xpt::mapView(vla, vlo, vz, vr);
                xpt::faasp::want(vla, vlo, vr / 60.0, cls, sua, st.aspTfr);
                g_sim.map.faaAirspace = xpt::faasp::get(g_sim.map.faaAirspaceStatus);
            }
        }
        xpt::vatsim::want((act.mapShown && !act.trafficSelected.empty()) || world || atc);
        if ((act.mapShown && !act.trafficSelected.empty()) || world || atc) xpt::vatsim::start();
        static double lastAtc = -100;
        if (XPLMGetElapsedTime() - lastAtc > 5.0) { lastAtc = XPLMGetElapsedTime(); g_sim.vatsimAtc = xpt::vatsim::controllers(&g_sim.vatsimAtcHave); }
        if (act.mapShown && !act.trafficSelected.empty()) {
            g_sim.map.vatsim = xpt::vatsim::lookup(act.trafficSelected, g_sim.map.vatsimStatus);
            static std::string routeKey;
            const xpt::VatsimPilot& v = g_sim.map.vatsim;
            const std::string key = v.found && v.hasPlan && xpt::settings().mapTrafficRoute ? v.callsign + "|" + v.departure + "|" + v.route + "|" + v.arrival : std::string();
            static bool routeFull = false;   // (resolved with the map's nav data: else asked again once it has been read)
            if (key != routeKey || (!key.empty() && !routeFull)) {
                routeKey = key;
                routeFull = key.empty() || xpt::navdata::ready();
                g_sim.map.trafficRoute = key.empty() ? std::vector<xpt::MapState::RoutePoint>() : resolveRoute(v);
            }
        } else g_sim.map.trafficRoute.clear();
        static double lastWorld = -100;
        if (!world) g_vatsimTraffic.clear();
        else if (XPLMGetElapsedTime() - lastWorld > 3.0) {
            lastWorld = XPLMGetElapsedTime();
            g_vatsimTraffic.clear();
            for (const xpt::VatsimPilot& p : xpt::vatsim::allPilots()) {
                if (p.lat == 0 && p.lon == 0) continue;
                xpt::MapState::Traffic t;
                t.lat = p.lat; t.lon = p.lon; t.altFt = (float)p.altitudeFt; t.hdg = (float)p.heading; t.gsKt = (float)p.groundspeedKt;
                t.onGround = p.groundspeedKt < 40 && p.altitudeFt < 15000;   // (VATSIM gives no ground flag: slow is taken as on the ground)
                t.callsign = p.callsign; t.type = p.aircraft;
                g_vatsimTraffic.push_back(t);
            }
        }
    }
    if (act.clearTileCache) clearTileCache();
    if (g_cacheClearAsked && cacheWork(true)) {   // (as soon as a count under way is done)
        g_cacheClearAsked = false;
        logMsg("cache: clearing (map tiles, FAA airspace, VATSIM boundaries, OurAirports, chart checks); downloaded again as needed");
    }
    if (act.resetBrowserData) resetBrowserData();
    { static float t = -100; if (act.dataShown && every(t, 0.25f)) dataInfoStep(); }
    airportsStep(act);
    docsStep(act);
    g_webShown = act.webShown;
    // the floating window keeps the keyboard only while a web page or a text field is on it
    g_wantKeys = g_webShown || xpt::tabletTyping();
    if (g_wantKeys && g_win && XPLMGetWindowIsVisible(g_win) && cycle - g_winHoverCycle < 2 && !XPLMHasKeyboardFocus(g_win)) XPLMTakeKeyboardFocus(g_win);
    if (!g_wantKeys && g_win && XPLMHasKeyboardFocus(g_win)) XPLMTakeKeyboardFocus(nullptr);
}

// the tablet's picture kept in a texture of its own (picturePrepare, below): drawn into it with alpha premultiplied
bool g_premul = false;
void(XPT_GL* g_blendSep)(GLenum, GLenum, GLenum, GLenum) = nullptr;
bool picturePrepare();
void drawPicture(float left, float top, float sx, float sy, float bright);

const std::vector<xpt::Batch>& dimmed(int which, float bright) {
    static std::vector<xpt::Batch> dim[2];
    static unsigned gen[2] = {~0u, ~0u};
    static float at[2] = {-1, -1};
    if (gen[which] != g_batchGen || std::fabs(at[which] - bright) > 1e-4f) {
        dim[which] = g_batches;   // (into the vectors it had: no new memory once they are big enough)
        xpt::scaleColors(dim[which], bright);
        gen[which] = g_batchGen; at[which] = bright;
    }
    return dim[which];
}

// Draws the frame with its top-left corner at (left, top) and sx/sy screen units per layout unit (y up on screen).
void drawBatches(const std::vector<xpt::Batch>& batches, float left, float top, float sx, float sy) {
    XPLMSetGraphicsState(0, 1, 0, 0, 1, 0, 0);
    if (g_premul && g_blendSep) g_blendSep(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   // (into the kept picture)
    else gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    const bool cull = gl.IsEnabled(GL_CULL_FACE) != 0;
    gl.Disable(GL_CULL_FACE);
    gl.PushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    gl.EnableClientState(GL_VERTEX_ARRAY);
    gl.EnableClientState(GL_TEXTURE_COORD_ARRAY);
    gl.EnableClientState(GL_COLOR_ARRAY);
    gl.MatrixMode(GL_MODELVIEW);
    gl.PushMatrix();
    gl.Translatef(left, top, 0.0f);
    gl.Scalef(sx, -sy, 1.0f);   // ImGui's y runs down
    gl.Color4f(1, 1, 1, 1);
    for (const xpt::Batch& b : batches) {
        if (b.v.empty() || b.i.empty()) continue;
        XPLMBindTexture2d((int)(intptr_t)b.tex, 0);
        const ImDrawVert* v = b.v.data();
        gl.VertexPointer(2, GL_FLOAT, sizeof(ImDrawVert), (const void*)((const char*)v + offsetof(ImDrawVert, pos)));
        gl.TexCoordPointer(2, GL_FLOAT, sizeof(ImDrawVert), (const void*)((const char*)v + offsetof(ImDrawVert, uv)));
        gl.ColorPointer(4, GL_UNSIGNED_BYTE, sizeof(ImDrawVert), (const void*)((const char*)v + offsetof(ImDrawVert, col)));
        gl.DrawElements(GL_TRIANGLES, (GLsizei)b.i.size(), 0x1405 /* GL_UNSIGNED_INT */, b.i.data());
    }
    gl.PopMatrix();
    gl.PopClientAttrib();
    gl.Color4f(1, 1, 1, 1);
    XPLMBindTexture2d(0, 0);
    if (cull) gl.Enable(GL_CULL_FACE);
}

// The GSE page with XGSE installed: XGSE draws its own screen there, as WXPlane does on Weather (xgse_embed.h, the same matrix).
void drawXgse(float left, float top, float sx, float sy, float pixelsPerUnit, float brightness) {
    const xpt::EmbedArea& e = xpt::embedArea();
    const XPLMPluginID xg = XPLMFindPluginBySignature(kXgseSignature);
    if (xg == XPLM_NO_PLUGIN_ID || !XPLMIsPluginEnabled(xg)) { g_sim.xgse = false; return; }
    XgseEmbedRequest rq;
    std::memset(&rq, 0, sizeof rq);
    rq.structSize = (int)sizeof rq;
    rq.version = 1;
    rq.widthPx = e.w * sx; rq.heightPx = e.h * sy;
    rq.pixelsPerUnit = pixelsPerUnit;
    rq.mouseX = e.mx < -1e8f ? -1e9f : e.mx * sx;
    rq.mouseY = e.my < -1e8f ? -1e9f : e.my * sy;
    rq.mouseDown = e.down ? 1 : 0;
    rq.wheel = e.wheel;
    rq.brightness = brightness;
    rq.frame = XPLMGetCycleNumber();
    xpt::themeColors(rq.accentRgb, rq.skyRgb);   // (the page in the tablet's colours)
    {   // the SimBrief flight, for the ground equipment's livery: its callsign, and the airline from it ("DAL1234": DAL)
        const std::string cs = g_sim.plan.loaded ? g_sim.plan.callsign : std::string();
        std::snprintf(rq.planCallsign, sizeof rq.planCallsign, "%s", cs.c_str());
        if (cs.size() >= 4 && std::isalpha((unsigned char)cs[0]) && std::isalpha((unsigned char)cs[1]) && std::isalpha((unsigned char)cs[2]) && std::isdigit((unsigned char)cs[3]))
            std::snprintf(rq.planAirline, sizeof rq.planAirline, "%s", cs.substr(0, 3).c_str());
    }
    gl.MatrixMode(GL_MODELVIEW);
    gl.PushMatrix();
    gl.Translatef(left + e.x * sx, top - e.y * sy, 0.0f);
    gl.Scalef(1.0f, -1.0f, 1.0f);
    XPLMSendMessageToPlugin(xg, XGSE_MSG_EMBED, &rq);
    gl.PopMatrix();
    g_sim.xgseEmbed = rq.handled ? 1 : -1;   // an XGSE that does not (yet) draw on the tablet: XPTablet's own GSE page stays
}

// The Weather page with WXPlane installed: WXPlane draws its own screen into the page's area. It is asked from inside our drawing,
// with the matrix set so the area's top-left corner is the origin, y runs down and one unit is one pixel of this surface
// (wxplane_embed.h). left/top: where the tablet's own top-left corner is; sx/sy: surface units per layout unit.
void drawEmbedded(float left, float top, float sx, float sy, float pixelsPerUnit, float brightness) {
    const xpt::EmbedArea& e = xpt::embedArea();
    if (!e.active) return;
    if (e.owner == 1) { drawXgse(left, top, sx, sy, pixelsPerUnit, brightness); return; }
    const XPLMPluginID wx = XPLMFindPluginBySignature(kWxPlaneSignature);
    if (wx == XPLM_NO_PLUGIN_ID || !XPLMIsPluginEnabled(wx)) { g_sim.wxPlane = false; return; }
    WxEmbedRequest rq;
    std::memset(&rq, 0, sizeof rq);
    rq.structSize = (int)sizeof rq;
    rq.version = 2;   // (keys and the part shown; a WXPlane before them reads the first part only)
    rq.widthPx = e.w * sx; rq.heightPx = e.h * sy;
    rq.visibleHeightPx = e.visH > 0 ? e.visH * sy : 0.0f;
    {   // the keys typed for it: taken once a sim frame, and sent with each request of that frame (WXPlane uses them once)
        static int keyCycle = -1; static std::vector<unsigned> keys;
        const int cyc = XPLMGetCycleNumber();
        if (cyc != keyCycle) { keyCycle = cyc; keys = xpt::takeWxKeys(); }
        rq.keyCount = (int)std::min<size_t>(keys.size(), 32);
        for (int i = 0; i < rq.keyCount; ++i) rq.keys[i] = keys[i];
    }
    rq.pixelsPerUnit = pixelsPerUnit;
    rq.mouseX = e.mx < -1e8f ? -1e9f : e.mx * sx;
    rq.mouseY = e.my < -1e8f ? -1e9f : e.my * sy;
    rq.mouseDown = e.down ? 1 : 0;
    rq.wheel = e.wheel;
    rq.brightness = brightness;
    rq.frame = XPLMGetCycleNumber();
    gl.MatrixMode(GL_MODELVIEW);
    gl.PushMatrix();
    gl.Translatef(left + e.x * sx, top - e.y * sy, 0.0f);
    gl.Scalef(1.0f, -1.0f, 1.0f);
    XPLMSendMessageToPlugin(wx, WXPLANE_MSG_EMBED, &rq);
    gl.PopMatrix();
    g_sim.wxEmbed = rq.handled ? 1 : -1;   // an older WXPlane does not know the message
    g_sim.wxWantsText = rq.handled && rq.wantsText != 0;
}

void fillRect(float l, float b, float r, float t, float red, float green, float blue) {
    XPLMSetGraphicsState(0, 0, 0, 0, 0, 0, 0);
    const float v[12] = {l, b, r, b, r, t, l, b, r, t, l, t};
    gl.PushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    gl.EnableClientState(GL_VERTEX_ARRAY);
    gl.Color4f(red, green, blue, 1);
    gl.VertexPointer(2, GL_FLOAT, 0, v);
    gl.DrawArrays(GL_TRIANGLES, 0, 6);
    gl.PopClientAttrib();
    gl.Color4f(1, 1, 1, 1);
}

// The Settings brightness, or with auto dim WXPlane's curve: full with the sun up, down to 45% once it is 8 degrees below the horizon
float autoDimLevel() {
    static XPLMDataRef sun = XPLMFindDataRef("sim/graphics/scenery/sun_pitch_degrees");
    if (!sun) return 1.0f;
    const float t = std::max(0.0f, std::min(1.0f, -XPLMGetDataf(sun) / 8.0f));
    return 1.0f - 0.55f * t;
}
float userBrightness() {
    g_sim.autoDimLevel = autoDimLevel();
    if (xpt::settings().autoDim) return g_sim.autoDimLevel;
    return std::max(0.1f, std::min(1.0f, xpt::settings().brightness));
}

// ---- the cockpit tablet ---------------------------------------------------------------------------------------------------------------
// Runs while X-Plane draws the 3-D cockpit's panel texture: the coordinates are that texture's pixels, origin bottom-left.
int drawPanel(XPLMDrawingPhase, int, void*) {
    xpt::crashlog::In crashIn_("drawing the cockpit tablet");
    if (!panelActive() || !g_ctx || !loadGl()) return 1;
    float l, b, w, h;
    panelPicture(l, b, w, h);
    if (!g_panelPowered) { fillRect(l, b, l + w, b + h, 0, 0, 0); return 1; }
    ensureFrame();
    const float bright = g_brightness * userBrightness();   // the aircraft's knob times the Settings slider
    if (picturePrepare()) drawPicture(l, b + h, w / g_logW, h / xpt::kLogicalH, bright);   // (the kept picture: one rectangle)
    else if (bright < 0.999f) {
        drawBatches(dimmed(0, bright), l, b + h, w / g_logW, h / xpt::kLogicalH);
    } else {
        drawBatches(g_batches, l, b + h, w / g_logW, h / xpt::kLogicalH);
    }
    drawEmbedded(l, b + h, w / g_logW, h / xpt::kLogicalH, 1.0f, bright);
    return 1;
}

// A press, drag or release on the cockpit tablet. Returns true when the tablet took it.
bool panelClick(XPLMMouseStatus status) {
    if (!g_ctx) return false;
    ImGui::SetCurrentContext(g_ctx);
    static float lastX = -FLT_MAX, lastY = -FLT_MAX;   // where the pointer last was on the tablet
    float x = 0, y = 0;
    const bool on = panelPointer(x, y);
    if (status == xplm_MouseDown) {
        if (!on) return false;
        lastX = x; lastY = y;
        g_lastSimDown = XPLMGetElapsedTime();
        xpt::queuePointer(x, y, 1);   // (queued: the press lands a frame after the pointer is there, see pumpPointer)
        g_captureDown = true;
        return true;
    }
    if (!g_captureDown) return false;
    if (on) { lastX = x; lastY = y; }   // dragged off the tablet: the pointer stays where it left
    if (status == xplm_MouseUp) { xpt::queuePointer(lastX, lastY, 0); g_captureDown = false; }
    else if (on) xpt::queuePointer(x, y, -1);
    return true;
}

// VR: the controllers' trigger, and the mouse's button, on the cockpit tablet. In VR the click-catching window gets nothing, not even
// the VR mouse cursor's clicks (X-Plane's own limit: AviTab has it too), and an aircraft's tablet hotspot may not send
// AviTab/click_left either (a customer's ToLiss and DA62, 2026-12-01: no button answered). So, in VR, two things are read each frame:
//  - the joystick buttons X-Plane has bound to its VR "select" (the controllers' triggers; looked up again every few seconds: a
//    binding changed, VR started);
//  - the mouse's left button, from the computer itself (Windows, and Linux under X11), while X-Plane is the program in front
//    (a customer, 2026-12-22: the VR mouse cursor lit the icons up, and only the controller's trigger pressed them).
// While one is held with X-Plane's click_3d pixels on the tablet (they follow the VR mouse cursor when it is on, else the
// controller's laser), it presses there, drags, and lets go when the button does.
std::vector<int> g_vrSelect;       // the indices in sim/joystick/joystick_button_values bound to sim/VR/reserved/select
float g_vrScannedAt = -1;
bool g_vrDown = false;             // a press on the tablet that a trigger or the mouse began (and lets go of)

// the mouse's left button now (the main one, for those who swap them); false where it cannot be read
bool mouseButtonHeld() {
#if defined(_WIN32)
    DWORD pid = 0;
    const HWND front = GetForegroundWindow();
    if (!front) return false;
    GetWindowThreadProcessId(front, &pid);
    if (pid != GetCurrentProcessId()) return false;
    return (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
#elif defined(__linux__)
    // (libX11 is X-Plane's own, already loaded: asked for by name, so XPTablet needs nothing more to start)
    using OpenFn = void* (*)(const char*);
    using RootFn = unsigned long (*)(void*);
    using QueryFn = int (*)(void*, unsigned long, unsigned long*, unsigned long*, int*, int*, int*, int*, unsigned int*);
    static bool tried = false;
    static void* dpy = nullptr; static RootFn root = nullptr; static QueryFn query = nullptr;
    if (!tried) {
        tried = true;
        if (void* lib = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL)) {
            const OpenFn open = (OpenFn)dlsym(lib, "XOpenDisplay");
            root = (RootFn)dlsym(lib, "XDefaultRootWindow"); query = (QueryFn)dlsym(lib, "XQueryPointer");
            if (open && root && query) dpy = open(nullptr);
        }
    }
    if (!dpy) return false;
    unsigned long r = 0, c = 0; int rx = 0, ry = 0, wx = 0, wy = 0; unsigned int mask = 0;
    query(dpy, root(dpy), &r, &c, &rx, &ry, &wx, &wy, &mask);
    return (mask & (1u << 8)) != 0;   // Button1Mask
#else
    return false;   // (X-Plane has no VR on the Mac)
#endif
}

// the floating window's size in VR (Settings, Performance), and what VR gives the tablet to draw on, in the log once each time
void vrWindowStep(bool vr) {
    static int applied = -1; static bool told = false;
    if (!vr) { applied = -1; told = false; return; }
    const bool win = g_win && XPLMGetWindowIsVisible(g_win) && XPLMWindowIsInVR(g_win);
    if (win) {
        const int want = xpt::settings().vrWindow;
        if (want != applied && (want > 0 || applied > 0)) {
            const int ww = want == 2 ? 1600 : want == 1 ? 1200 : 800;
            XPLMSetWindowGeometryVR(g_win, ww, ww * 3 / 5);
            told = false;
        }
        applied = want;
    }
    static float at = 0;
    if (!told && g_fontScale > 0 && (win || panelActive())) {
        if (at <= 0) at = XPLMGetElapsedTime() + 3;   // (after it has settled)
        else if (XPLMGetElapsedTime() >= at) {
            at = 0; told = true;
            int vw = 0, vh = 0; float lw = 0, lh = 0;
            if (win) { XPLMGetWindowGeometryVR(g_win, &vw, &vh); windowLayout(lw, lh); }
            logMsg("VR: window %d x %d (%.0f x %.0f), cockpit tablet %d x %d, drawn at %.2f pixels a unit, interface scale %.2f, window sharpness %d", vw, vh, lw, lh,
                   panelActive() ? g_panelWidth : 0, panelActive() ? g_panelHeight : 0, g_fontScale, g_drUiScale ? XPLMGetDataf(g_drUiScale) : 1.0f, xpt::settings().vrSharp);
        }
    }
}

void vrTriggerStep() {
    static bool mouseWas = false, mousePress = false;   // the button last frame; the press on the tablet is the mouse's
    const bool vr = inVr();
    vrWindowStep(vr);
    if (!vr || !panelActive() || !g_panelPowered) {
        if (g_vrDown) { panelClick(xplm_MouseUp); g_vrDown = false; }
        mouseWas = true; mousePress = false;   // (a button held as VR starts is no press)
        return;
    }
    // ---- the mouse: a press begins with the button going down on the tablet (held from elsewhere and moved onto it, it is not one)
    const bool mouse = xpt::settings().vrMouse && mouseButtonHeld();
    if (mouse && !mouseWas && !g_vrDown && !g_captureDown && XPLMGetCycleNumber() - g_winHoverCycle > 2 && panelClick(xplm_MouseDown)) {   // (not over our own window, in front of it)
        g_vrDown = mousePress = true;
        static bool told = false;
        if (!told) { told = true; logMsg("VR: the mouse's button presses the cockpit tablet"); }
    }
    mouseWas = mouse;
    // ---- the controllers' triggers
    static XPLMDataRef assigns = nullptr, values = nullptr;
    if (!assigns) assigns = XPLMFindDataRef("sim/joystick/joystick_button_assignments");
    if (!values) values = XPLMFindDataRef("sim/joystick/joystick_button_values");
    const float now = XPLMGetElapsedTime();
    if (assigns && values && (g_vrScannedAt < 0 || now - g_vrScannedAt > 5.0f)) {
        g_vrScannedAt = now;
        const size_t before = g_vrSelect.size();
        g_vrSelect.clear();
        if (XPLMCommandRef sel = XPLMFindCommand("sim/VR/reserved/select")) {
            const int n = XPLMGetDatavi(assigns, nullptr, 0, 0);
            if (n > 0 && n <= 65536) {
                std::vector<int> a((size_t)n, 0);
                XPLMGetDatavi(assigns, a.data(), 0, n);
                const int want = (int)(intptr_t)sel;   // (the assignments hold command ids, which are what a command ref is)
                for (int i = 0; i < n; ++i) if (a[(size_t)i] == want) g_vrSelect.push_back(i);
            }
        }
        if (g_vrSelect.size() != before) logMsg("VR: %zu controller button(s) bound to VR select press the cockpit tablet", g_vrSelect.size());
    }
    bool trigger = false;
    if (values) for (int i : g_vrSelect) { int v = 0; XPLMGetDatavi(values, &v, i, 1); if (v) { trigger = true; break; } }
    const bool held = mousePress ? mouse : trigger;
    if (held && !g_vrDown) {
        if (!g_captureDown && panelClick(xplm_MouseDown)) g_vrDown = true;   // (only pointing at the tablet; not while the aircraft's own press is on)
    } else if (held) {
        panelClick(xplm_MouseDrag);
    } else if (g_vrDown) {
        panelClick(xplm_MouseUp);
        g_vrDown = mousePress = false;
    }
}

void captureDraw(XPLMWindowID, void*) {}
int captureClick(XPLMWindowID, int, int, XPLMMouseStatus status, void*) {
    xpt::crashlog::In crashIn_("a click on the cockpit tablet");
    if (g_vrDown) return 1;   // (in VR, pressed already: vrTriggerStep)
    return (g_captureClicks && panelClick(status)) ? 1 : 0; }
int capturePass(XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 0; }
XPLMCursorStatus captureCursor(XPLMWindowID, int, int, void*) { return xplm_CursorDefault; }
int captureWheel(XPLMWindowID, int, int, int wheel, int clicks, void*) {
    xpt::crashlog::In crashIn_("the wheel on the cockpit tablet");
    float x, y;
    if (!g_captureClicks || wheel != 0 || !g_ctx || !panelPointer(x, y)) return 0;
    ImGui::SetCurrentContext(g_ctx);
    ImGui::GetIO().AddMousePosEvent(x, y);
    ImGui::GetIO().AddMouseWheelEvent(0, (float)clicks);
    return 1;
}
void noKey(XPLMWindowID, char, XPLMKeyFlags, char, void*, int) {}
// The floating window's keyboard, while a web page is shown: into the address bar while it is being typed in, else to the page.
// XPLM's virtual key codes for the editing keys are Windows' (back 8, tab 9, enter 13, escape 27, page/home/end/arrows 33-40,
// delete 46).
// Settings, Display, "Physical keyboard": while a text box takes typing, the computer's keys go to it wherever X-Plane's focus is
// (the cockpit tablet too); everything else (Escape, the arrows, X-Plane's own keys when nothing is typed in) goes on as usual
// Backspace held down on the computer's keyboard deletes on (as a text box does): after a moment, a character every 1/20 s, while X-Plane
// does not repeat it itself (if it does, its repeats are used)
double g_bsDownAt = -1, g_bsNext = -1;
bool g_bsOsRepeats = false;
void backspaceHeld(bool down, bool up) {
    const double now = XPLMGetElapsedTime();
    if (down) { if (g_bsDownAt >= 0) g_bsOsRepeats = true; else { g_bsDownAt = now; g_bsNext = now + 0.45; g_bsOsRepeats = false; } }
    if (up) g_bsDownAt = -1;
}
void backspaceStep() {
    if (g_bsDownAt < 0 || g_bsOsRepeats) return;
    const double now = XPLMGetElapsedTime();
    if (now < g_bsNext) return;
    g_bsNext = now + 0.05;
    if (xpt::tabletTyping()) xpt::tabletKey(8, false);
    else if (xpt::webTyping() && g_webShown && xpt::browser::started()) { xpt::browser::push(xptb::CMD_KEY, 0, 0, 8, 1); xpt::browser::push(xptb::CMD_KEY, 0, 0, 8, 0); }
    else g_bsDownAt = -1;
}
int keySniffer(char key, XPLMKeyFlags flags, char vkey, void*) {
    xpt::crashlog::In crashIn_("a key");
    if (xpt::gameWantsKeys() && !(flags & (xplm_ControlFlag | xplm_OptionAltFlag))) {   // 2048 pressed: W A S D and the arrows play it
        const unsigned char vk = (unsigned char)vkey;
        const char c = (char)std::tolower((unsigned char)key);
        const int dir = c == 'a' || vk == 37 ? 0 : c == 'd' || vk == 39 ? 1 : c == 'w' || vk == 38 ? 2 : c == 's' || vk == 40 ? 3 : c == ' ' || vk == 32 ? 4 : -1;
        if (dir >= 0) {   // pressed and let go (the arcade games hold them); X-Plane does not see them meanwhile
            if (flags & xplm_DownFlag) xpt::gameKeyEvent(dir, true);
            if (flags & xplm_UpFlag) xpt::gameKeyEvent(dir, false);
            return 0;
        }
    }
    if (!xpt::settings().physicalKeys) return 1;
    if ((flags & xplm_ControlFlag) && !(flags & xplm_OptionAltFlag) && (xpt::tabletTyping() || (xpt::webTyping() && g_webShown && xpt::browser::started()))) {
        // copy, cut, paste and select all, with the computer's clipboard: in the page's field, or the tablet's own box (its whole text)
        const unsigned char vk = (unsigned char)vkey;
        const int what = vk == 'C' ? 1 : vk == 'X' ? 2 : vk == 'V' ? 3 : vk == 'A' ? 4 : 0;
        if (what) {
            if (flags & xplm_DownFlag) {
                if (!xpt::tabletTyping()) xpt::browser::push(xptb::CMD_EDIT, what);
                else if (what == 3) { std::string t; if (xpt::clipboard::get(t)) xpt::pasteText(t); }
                else if (what == 1 || what == 2) { const std::string t = xpt::typedText(); if (!t.empty()) { xpt::clipboard::set(t); if (what == 2) xpt::clearTyped(); } }
            }
            return 0;
        }
    }
    if ((unsigned char)vkey == 8) backspaceHeld((flags & xplm_DownFlag) != 0, (flags & xplm_UpFlag) != 0);
    // a web page's text field (a site's search box) with the computer's keyboard: the keys go to the page, not to X-Plane
    if (xpt::webTyping() && g_webShown && xpt::browser::started() && !xpt::tabletTyping()) {
        namespace br = xpt::browser;
        const unsigned char vk = (unsigned char)vkey, ch = (unsigned char)key;
        const bool down = (flags & xplm_DownFlag) != 0, up = (flags & xplm_UpFlag) != 0;
        if (flags & (xplm_ControlFlag | xplm_OptionAltFlag)) return 1;   // (X-Plane's own shortcuts stay X-Plane's)
        const bool editKey = vk == 8 || vk == 9 || vk == 13 || vk == 27 || (vk >= 33 && vk <= 40) || vk == 46;
        if (editKey) {
            if (down || up) br::push(xptb::CMD_KEY, 0, 0, vk, down ? 1 : 0);
            if (down && vk == 13) br::push(xptb::CMD_CHAR, 0, 0, 13);
            return 0;
        }
        if (ch >= 32 && ch < 127) { if (down) br::push(xptb::CMD_CHAR, 0, 0, ch); return 0; }
        return 1;
    }
    if (!xpt::tabletTyping()) return 1;
    const unsigned char vk = (unsigned char)vkey, ch = (unsigned char)key;
    const bool down = (flags & xplm_DownFlag) != 0;
    if (vk == 8 || vk == 13) { if (down) xpt::tabletKey(vk, false); return 0; }
    if (ch >= 32 && ch < 127 && !(flags & (xplm_ControlFlag | xplm_OptionAltFlag))) { if (down) xpt::tabletKey(ch, true); return 0; }
    return 1;
}
void winKey(XPLMWindowID, char key, XPLMKeyFlags flags, char vkey, void*, int losingFocus) {
    xpt::crashlog::In crashIn_("a key in the window");
    if (losingFocus) return;
    const unsigned char vk = (unsigned char)vkey, ch = (unsigned char)key;
    const bool down = (flags & xplm_DownFlag) != 0, up = (flags & xplm_UpFlag) != 0;
    const bool editKey = vk == 8 || vk == 9 || vk == 13 || vk == 27 || (vk >= 33 && vk <= 40) || vk == 46;
    if ((flags & xplm_ControlFlag) && !(flags & xplm_OptionAltFlag)) {   // copy, cut, paste, select all (as in keySniffer)
        const int what = vk == 'C' ? 1 : vk == 'X' ? 2 : vk == 'V' ? 3 : vk == 'A' ? 4 : 0;
        if (what) {
            if (!down) return;
            if (xpt::tabletTyping()) {
                if (what == 3) { std::string t; if (xpt::clipboard::get(t)) xpt::pasteText(t); }
                else if (what == 1 || what == 2) { const std::string t = xpt::typedText(); if (!t.empty()) { xpt::clipboard::set(t); if (what == 2) xpt::clearTyped(); } }
            } else if (g_webShown && xpt::browser::started()) xpt::browser::push(xptb::CMD_EDIT, what);
            return;
        }
    }
    if (vk == 8) backspaceHeld(down, up);
    if (xpt::tabletTyping()) {   // the address bar, a note, a search
        if (!down) return;
        if (vk == 8 || vk == 13) xpt::tabletKey(vk, false);
        else if (ch >= 32 && ch < 127) xpt::tabletKey(ch, true);
        return;
    }
    if (!g_webShown) return;
    namespace br = xpt::browser;
    if (!br::started()) return;
    if (editKey) {
        if (down || up) br::push(xptb::CMD_KEY, 0, 0, vk, down ? 1 : 0);
        if (down && vk == 13) br::push(xptb::CMD_CHAR, 0, 0, 13);
    } else if (down && ch >= 32) {
        br::push(xptb::CMD_CHAR, 0, 0, ch);
    }
}

// The click-catching window covers the whole screen, so it is only there while the mouse points at the cockpit tablet (or a press
// that began on it is still held). Left up all the time it sat over X-Plane's own pop-up messages, whose buttons then could not
// be pressed (2026-11-17: the "Understood" button of a scenery warning).
void updateCaptureWindow() {
    float px = 0, py = 0;
    const bool want = panelActive() && g_captureClicks && (g_captureDown || panelPointer(px, py));
    if (want && !g_capture) {
        XPLMCreateWindow_t p;
        std::memset(&p, 0, sizeof p);
        p.structSize = sizeof p;
        p.visible = 1;
        p.drawWindowFunc = Safe<captureDraw, 0>::call;
        p.handleMouseClickFunc = Safe<captureClick, 0>::call;
        p.handleRightClickFunc = Safe<capturePass, 0>::call;
        p.handleMouseWheelFunc = Safe<captureWheel, 0>::call;
        p.handleKeyFunc = Safe<noKey, 0>::call;
        p.handleCursorFunc = Safe<captureCursor, 0>::call;
        p.decorateAsFloatingWindow = xplm_WindowDecorationNone;
        p.layer = xplm_WindowLayerFlightOverlay;
        g_capture = XPLMCreateWindowEx(&p);
    }
    if (g_capture) {
        XPLMSetWindowIsVisible(g_capture, want ? 1 : 0);
        if (want) {
            int l = 0, t = 0, r = 0, b = 0;
            XPLMGetScreenBoundsGlobal(&l, &t, &r, &b);
            XPLMSetWindowGeometry(g_capture, l, t, r, b);
        }
    }
}

// ---- the floating window -------------------------------------------------------------------------------------------------------------
void winToLayout(int x, int y, float& lx, float& ly) {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(g_win, &l, &t, &r, &b);
    lx = ((float)(x - l) - g_winOx) / g_winScale;
    ly = ((float)(t - y) - g_winOy) / g_winScale;
}

void winDraw(XPLMWindowID w, void*) {
    xpt::crashlog::In crashIn_("drawing the window");
    if (!g_ctx || !loadGl()) return;
    ensureFrame();
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(w, &l, &t, &r, &b);
    fillRect((float)l, (float)b, (float)r, (float)t, 0, 0, 0);
    const float bright = userBrightness();   // the window has no aircraft knob: the Settings slider alone
    if (picturePrepare()) drawPicture((float)l + g_winOx, (float)t - g_winOy, g_winScale, g_winScale, bright);
    else if (bright < 0.999f) {
        drawBatches(dimmed(1, bright), (float)l + g_winOx, (float)t - g_winOy, g_winScale, g_winScale);
    } else {
        drawBatches(g_batches, (float)l + g_winOx, (float)t - g_winOy, g_winScale, g_winScale);
    }
    drawEmbedded((float)l + g_winOx, (float)t - g_winOy, g_winScale, g_winScale, g_drUiScale ? std::max(1.0f, XPLMGetDataf(g_drUiScale)) : 1.0f, bright);
}
int winClick(XPLMWindowID, int x, int y, XPLMMouseStatus status, void*) {
    xpt::crashlog::In crashIn_("a click in the window");
    if (!g_ctx) return 1;
    ImGui::SetCurrentContext(g_ctx);
    float lx, ly;
    winToLayout(x, y, lx, ly);
    if (status == xplm_MouseDown) g_lastSimDown = XPLMGetElapsedTime();
    // queued (see pumpPointer): a press that comes with its position, the sim not having reported the pointer there the frame
    // before, moves the pointer first and lands on the next frame. Given straight to Dear ImGui such presses were lost on the
    // home screen's icons (2026-11-21: apps opened only after many clicks, at a low frame rate)
    xpt::queuePointer(lx, ly, status == xplm_MouseDown ? 1 : status == xplm_MouseUp ? 0 : -1);
    if (status == xplm_MouseDown && g_wantKeys && g_win && !XPLMHasKeyboardFocus(g_win)) XPLMTakeKeyboardFocus(g_win);
    g_winHoverCycle = XPLMGetCycleNumber();
    return 1;
}
int winRightClick(XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 1; }
int winWheel(XPLMWindowID, int x, int y, int wheel, int clicks, void*) {
    xpt::crashlog::In crashIn_("the wheel in the window");
    if (!g_ctx) return 1;
    ImGui::SetCurrentContext(g_ctx);
    float lx, ly;
    winToLayout(x, y, lx, ly);
    ImGui::GetIO().AddMousePosEvent(lx, ly);
    if (wheel == 0) ImGui::GetIO().AddMouseWheelEvent(0, (float)clicks); else ImGui::GetIO().AddMouseWheelEvent((float)clicks, 0);
    return 1;
}
XPLMCursorStatus winCursor(XPLMWindowID, int x, int y, void*) {
    if (g_ctx && !g_captureDown) {
        ImGui::SetCurrentContext(g_ctx);
        float lx, ly;
        winToLayout(x, y, lx, ly);
        xpt::queuePointer(lx, ly, -1);   // (in the same queue as the presses, so each stays in its order)
        g_winHoverCycle = XPLMGetCycleNumber();
    }
    return xplm_CursorDefault;
}

void placeWindowForVr() {
    if (!g_win) return;
    const bool vr = g_drVr && XPLMGetDatai(g_drVr) != 0;
    XPLMSetWindowPositioningMode(g_win, vr ? xplm_WindowVR : xplm_WindowPositionFree, -1);
}

// The floating window's place and size, kept in the settings while it is on the screen (not popped out, not in VR), so it opens
// the same next time, after the sim or the plugins reload.
void rememberWindow() {
    if (!g_win || !XPLMGetWindowIsVisible(g_win) || XPLMWindowIsPoppedOut(g_win) || XPLMWindowIsInVR(g_win)) return;
    int sl = 0, st = 0, sr = 0, sb = 0, l = 0, t = 0, r = 0, b = 0;
    XPLMGetScreenBoundsGlobal(&sl, &st, &sr, &sb);
    XPLMGetWindowGeometry(g_win, &l, &t, &r, &b);
    if (r - l < 100 || t - b < 60) return;
    xpt::Settings& s = xpt::settings();
    s.winX = l - sl; s.winY = b - sb; s.winW = r - l; s.winH = t - b;   // (saved with the other settings when it changes)
}

void toggleWindow() {
    if (!g_win) {
        int sl = 0, st = 0, sr = 0, sb = 0;
        XPLMGetScreenBoundsGlobal(&sl, &st, &sr, &sb);
        XPLMCreateWindow_t p;
        std::memset(&p, 0, sizeof p);
        p.structSize = sizeof p;
        p.left = sl + 80; p.bottom = sb + 120; p.right = p.left + 800; p.top = p.bottom + 480;
        if (const xpt::Settings& ks = xpt::settings(); ks.winW > 0) {   // as it was last time, kept on this screen (a smaller one shrinks it)
            const int sw = std::max(400, sr - sl), sh = std::max(240, st - sb);
            const int ww = std::max(400, std::min(ks.winW, sw)), wh = std::max(240, std::min(ks.winH, sh));
            p.left = sl + std::max(0, std::min(ks.winX, sw - ww)); p.bottom = sb + std::max(0, std::min(ks.winY, sh - wh));
            p.right = p.left + ww; p.top = p.bottom + wh;
        }
        p.visible = 1;
        p.drawWindowFunc = Safe<winDraw, 0>::call;
        p.handleMouseClickFunc = Safe<winClick, 1>::call;
        p.handleRightClickFunc = Safe<winRightClick, 1>::call;
        p.handleMouseWheelFunc = Safe<winWheel, 1>::call;
        p.handleKeyFunc = Safe<winKey, 0>::call;
        p.handleCursorFunc = Safe<winCursor, 0>::call;
        p.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
        p.layer = xplm_WindowLayerFloatingWindows;
        g_win = XPLMCreateWindowEx(&p);
        XPLMSetWindowTitle(g_win, "XPTablet");
        XPLMSetWindowResizingLimits(g_win, 400, 240, 3200, 1920);
        placeWindowForVr();
        return;
    }
    const int show = XPLMGetWindowIsVisible(g_win) ? 0 : 1;
    XPLMSetWindowIsVisible(g_win, show);
    if (show) { placeWindowForVr(); XPLMBringWindowToFront(g_win); }
}

// ---- datarefs and commands -------------------------------------------------------------------------------------------------------------
int getInt(void* r) { return *(int*)r; }
void setInt(void* r, int v) {
    int* p = (int*)r;
    // an aircraft switching its tablet on or off (its own pages in turn with the tablet's): the first of them in the log, which
    // shows how that aircraft works its tabs, or that it never does
    if ((p == &g_panelEnabled || p == &g_panelPowered) && g_panelWritesLogged < 30) {   // (every write, the same value too)
        ++g_panelWritesLogged;
        logMsg("the aircraft set the cockpit tablet %s to %d (was %d)", p == &g_panelEnabled ? "enabled" : "powered", v, *p);
    }
    *p = v;
}
float getFloat(void* r) { return *(float*)r; }
void setBrightness(void*, float v) { g_brightness = std::max(0.0f, std::min(1.0f, v)); }
int getOwnsAviTab(void*) { return g_ownsAviTab ? 1 : 0; }
int getInMenu(void*) { return xpt::currentApp() == xpt::APP_HOME ? 1 : 0; }
// avitab/is_in_menu while XPTablet answers to AviTab's signature: never "in its menu". Add-ons that draw their own icon on AviTab's
// home screen take XPTablet for AviTab then (WXPlane up to 5.1.9 drew its WX icon over the home screen, 2026-11-26); they draw
// only when this says the menu shows. xptablet/is_in_menu says how it is.
int getInMenuAsAviTab(void*) { return g_tookAviTabSig ? 0 : getInMenu(nullptr); }
// AviTab's map datarefs: where the Map page looks
float getMapLat(void*) { double la, lo; int z; float r; xpt::mapView(la, lo, z, r); return (float)la; }
float getMapLon(void*) { double la, lo; int z; float r; xpt::mapView(la, lo, z, r); return (float)lo; }
int getMapZoom(void*) { double la, lo; int z; float r; xpt::mapView(la, lo, z, r); return z; }
float getMapRange(void*) { double la, lo; int z; float r; xpt::mapView(la, lo, z, r); return r; }

void regInt(const std::string& name, int* v, bool writable) {
    g_ownedRefs.push_back(XPLMRegisterDataAccessor(name.c_str(), xplmType_Int, writable ? 1 : 0, getInt, writable ? setInt : nullptr, nullptr, nullptr, nullptr, nullptr,
                                                  nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, v, v));
}
void regIntFn(const std::string& name, int (*fn)(void*)) {
    g_ownedRefs.push_back(XPLMRegisterDataAccessor(name.c_str(), xplmType_Int, 0, fn, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                                  nullptr, nullptr, nullptr));
}
void regFloat(const std::string& name, float (*rd)(void*), void (*wr)(void*, float), void* ref) {
    g_ownedRefs.push_back(XPLMRegisterDataAccessor(name.c_str(), xplmType_Float, wr ? 1 : 0, nullptr, nullptr, rd, wr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                                  nullptr, nullptr, ref, ref));
}

// The interface aircraft use to place and switch the tablet. prefix "avitab" (when AviTab is not there) and always "xptablet".
void registerDatarefs(const std::string& prefix) {
    regInt(prefix + "/panel_left", &g_panelLeft, true);
    regInt(prefix + "/panel_bottom", &g_panelBottom, true);
    regInt(prefix + "/panel_width", &g_panelWidth, true);
    regInt(prefix + "/panel_height", &g_panelHeight, true);
    regInt(prefix + "/panel_enabled", &g_panelEnabled, true);
    regInt(prefix + "/panel_powered", &g_panelPowered, true);
    regFloat(prefix + "/brightness", getFloat, setBrightness, &g_brightness);
    regIntFn(prefix + "/is_in_menu", prefix == "avitab" ? getInMenuAsAviTab : getInMenu);
    // 1 when XPTablet provides AviTab's interface (AviTab is not installed). WXPlane reads it: it then leaves the tablet's screen
    // alone and shows on the Weather page, instead of drawing over the screen as it does on AviTab.
    if (prefix == "xptablet") regIntFn(prefix + "/owns_avitab", getOwnsAviTab);
    // the map app's position: filled in when the map exists
    regFloat(prefix + "/map/latitude", getMapLat, nullptr, nullptr);
    regFloat(prefix + "/map/longitude", getMapLon, nullptr, nullptr);
    regIntFn(prefix + "/map/zoom", getMapZoom);
    regFloat(prefix + "/map/vertical_range", getMapRange, nullptr, nullptr);
}

enum { CMD_TOGGLE, CMD_HOME, CMD_CLICK, CMD_WHEEL_UP, CMD_WHEEL_DOWN, CMD_NOP, CMD_PLANE_DOCS, CMD_MAP0 = 50, CMD_APP0 = 100 };

int onCommand(XPLMCommandRef cmd, XPLMCommandPhase phase, void* ref) {
    xpt::crashlog::In crashIn_("a command of XPTablet");
    const int id = (int)(intptr_t)ref;
    {   // the first of them in the log (how an aircraft works its tablet: its own pages in turn with this one)
        static int logged = 0;
        if (phase == xplm_CommandBegin && logged < 40) {
            for (const Cmd& c : g_cmds) if (c.ref == cmd) { ++logged; logMsg("command %d sent to the tablet (id %d)", logged, id); break; }
        }
    }
    if (id == CMD_CLICK) {   // the aircraft's own tablet hotspot: a press while held, at the place the mouse points on the panel
        if (g_vrDown) return 1;   // (in VR the trigger's own press is on: one press, not two)
        if (phase == xplm_CommandBegin) panelClick(xplm_MouseDown);
        else if (phase == xplm_CommandContinue) panelClick(xplm_MouseDrag);
        else panelClick(xplm_MouseUp);
        return 1;
    }
    if (phase != xplm_CommandBegin) return 1;
    if (id == CMD_TOGGLE) toggleWindow();
    else if (id == CMD_HOME) xpt::openApp(xpt::APP_HOME);
    else if (id == CMD_WHEEL_UP || id == CMD_WHEEL_DOWN) {
        float x, y;
        if (g_ctx && panelPointer(x, y)) {
            ImGui::SetCurrentContext(g_ctx);
            ImGui::GetIO().AddMousePosEvent(x, y);
            ImGui::GetIO().AddMouseWheelEvent(0, id == CMD_WHEEL_UP ? 1.0f : -1.0f);
        }
    } else if (id >= CMD_APP0) xpt::openApp(id - CMD_APP0);
    else if (id >= CMD_MAP0) xpt::mapCommand(id - CMD_MAP0);
    else if (id == CMD_PLANE_DOCS) { xpt::openDocuments("This aircraft"); g_sim.docs.listed = false; }
    return 1;
}

void regCmd(const std::string& name, const char* desc, int id) {
    XPLMCommandRef c = XPLMCreateCommand(name.c_str(), desc);
    XPLMRegisterCommandHandler(c, Safe<onCommand, 1>::call, 1, (void*)(intptr_t)id);
    g_cmds.push_back({c, id});
}

void registerCommands(const std::string& p) {
    regCmd(p + "/toggle_tablet", "Show or hide the tablet window", CMD_TOGGLE);
    regCmd(p + "/Home", "Tablet: home screen", CMD_HOME);
    regCmd(p + "/click_left", "Tablet: press at the mouse position on the cockpit tablet", CMD_CLICK);
    regCmd(p + "/wheel_up", "Tablet: scroll up", CMD_WHEEL_UP);
    regCmd(p + "/wheel_down", "Tablet: scroll down", CMD_WHEEL_DOWN);
    regCmd(p + "/app_charts", "Tablet: charts", CMD_APP0 + xpt::APP_CHARTS);
    regCmd(p + "/app_airports", "Tablet: airports", CMD_APP0 + xpt::APP_AIRPORTS);
    regCmd(p + "/app_routes", "Tablet: Flight Plan (routes)", CMD_APP0 + xpt::APP_ROUTES);
    regCmd(p + "/app_maps", "Tablet: map", CMD_APP0 + xpt::APP_MAP);
    regCmd(p + "/app_plane_manual", "Tablet: aircraft documents", CMD_PLANE_DOCS);
    regCmd(p + "/app_notes", "Tablet: notes", CMD_APP0 + xpt::APP_NOTES);
    regCmd(p + "/app_navigraph", "Tablet: Navigraph Charts", CMD_APP0 + xpt::APP_NAVIGRAPH);
    regCmd(p + "/app_about", "Tablet: settings", CMD_APP0 + xpt::APP_SETTINGS);
    // the map's own controls: accepted now so aircraft buttons bound to them do nothing rather than fail, wired up with the map
    {   // the Map page, as AviTab's map: zoom in, out, back on the aircraft, and moved a quarter of the way
        const char* names[7] = {"zoom_in", "zoom_out", "recentre", "pan_left", "pan_right", "pan_up", "pan_down"};
        for (int i = 0; i < 7; ++i) regCmd(p + "/" + names[i], "Tablet: map control", CMD_MAP0 + i);
    }
}

int g_menuCockpit = -1;   // the Plugins menu's item for this aircraft's tablet
void menuHandler(void*, void* item) {
    if ((intptr_t)item == 1) {   // XPTablet on this aircraft's own tablet, or not
        char file[512] = "", path[2048] = "";
        XPLMGetNthAircraftModel(0, file, path);
        xpt::setCockpitTabletOff(file, !xpt::cockpitTabletOff(file));
        return;
    }
    toggleWindow();
}

void findSimRefs() {
    SimRefs& r = g_refs;
    if (!r.found) {
        r.found = true;
        r.windDir = XPLMFindDataRef("sim/weather/aircraft/wind_now_direction_degt");
        r.windMs = XPLMFindDataRef("sim/weather/aircraft/wind_now_speed_msc");
        r.vis = XPLMFindDataRef("sim/weather/aircraft/visibility_reported_sm");
        // (the air temperature at the aircraft, as its thermometer reads it; the weather's own at the aircraft read about 0 C at San
        // Jose in a pilot's flight, and didn't change)
        r.temp = XPLMFindDataRef("sim/cockpit2/temperature/outside_air_temp_degc");
        if (!r.temp || XPLMGetDataRefTypes(r.temp) == xplmType_Unknown) r.temp = XPLMFindDataRef("sim/weather/temperature_ambient_c");
        if (!r.temp) r.temp = XPLMFindDataRef("sim/weather/aircraft/temperature_ambient_deg_c");
        r.dew = XPLMFindDataRef("sim/weather/aircraft/dewpoint_deg_c");
        r.qnh = XPLMFindDataRef("sim/weather/aircraft/qnh_pas");
        r.rain = XPLMFindDataRef("sim/weather/aircraft/precipitation_on_aircraft_ratio");
        r.alt = XPLMFindDataRef("sim/flightmodel/position/elevation");
        r.cBase = XPLMFindDataRef("sim/weather/aircraft/cloud_base_msl_m");
        r.cTop = XPLMFindDataRef("sim/weather/aircraft/cloud_tops_msl_m");
        r.cCover = XPLMFindDataRef("sim/weather/aircraft/cloud_coverage_percent");
        r.aAlt = XPLMFindDataRef("sim/weather/aircraft/wind_altitude_msl_m");
        r.aDir = XPLMFindDataRef("sim/weather/aircraft/wind_direction_degt");
        r.aKt = XPLMFindDataRef("sim/weather/aircraft/wind_speed_kts");
        r.onGround = XPLMFindDataRef("sim/flightmodel/failures/onground_any");
        r.beacon = XPLMFindDataRef("sim/cockpit2/switches/beacon_on");
        r.engRun = XPLMFindDataRef("sim/flightmodel/engine/ENGN_running");
        r.parkBrake = XPLMFindDataRef("sim/cockpit2/controls/parking_brake_ratio");
        r.isChocked = XPLMFindDataRef("sim/flightmodel2/gear/is_chocked");
        r.gs = XPLMFindDataRef("sim/flightmodel/position/groundspeed");
        r.landingLights = XPLMFindDataRef("sim/cockpit/electrical/landing_lights_on");
        r.taxiLight = XPLMFindDataRef("sim/cockpit/electrical/taxi_light_on");
    }
    // other plugins' datarefs appear when they load (an aircraft's own plugin after the aircraft): looked for until found
    if (!r.jwStatus) r.jwStatus = XPLMFindDataRef("opensam/jetway/status");
    if (!r.jwDoorStatus) r.jwDoorStatus = XPLMFindDataRef("opensam/jetway/door/status");
    if (!r.jwNumber) r.jwNumber = XPLMFindDataRef("opensam/jetway/number");
    if (!r.samMode) r.samMode = XPLMFindDataRef("opensam/api/jw/mode");
    if (!r.samState) r.samState = XPLMFindDataRef("opensam/api/jw/state");
    if (!r.samNDoor) r.samNDoor = XPLMFindDataRef("opensam/api/jw/n_door");
    if (!r.samNJws) r.samNJws = XPLMFindDataRef("opensam/api/jw/n_jws");
    if (!r.samNames) r.samNames = XPLMFindDataRef("opensam/api/jw/jw_names");
    if (!r.samMap) r.samMap = XPLMFindDataRef("opensam/api/jw/door_jw_map");
    if (!r.samManageXp) r.samManageXp = XPLMFindDataRef("opensam/manage_xp12_jetways");
    if (!r.bpStarted) r.bpStarted = XPLMFindDataRef("bp/started");
    if (!r.bpConnected) r.bpConnected = XPLMFindDataRef("bp/connected");
    if (!r.bpPlannerOpen) r.bpPlannerOpen = XPLMFindDataRef("bp/planner_open");
    if (!r.bpPlanComplete) r.bpPlanComplete = XPLMFindDataRef("bp/plan_complete");
    if (!r.bpLift) r.bpLift = XPLMFindDataRef("bp/anim/lift");
    if (!r.tlParkBrake) r.tlParkBrake = XPLMFindDataRef("AirbusFBW/ParkBrake");
    if (!r.slides) r.slides = XPLMFindDataRef("AirbusFBW/SlideArmedArray");
    if (!r.cabinPerc) r.cabinPerc = XPLMFindDataRef("AirbusFBW/cabinLightLevel_perc");
    if (!r.cabinLevel) r.cabinLevel = XPLMFindDataRef("AirbusFBW/CabinLightLevel");
    if (!r.exitConfig) r.exitConfig = XPLMFindDataRef("AirbusFBW/A321ExitConfig");
    if (!r.paxDoor) r.paxDoor = XPLMFindDataRef("AirbusFBW/PaxDoorModeArray");
    if (!r.cargoDoor) r.cargoDoor = XPLMFindDataRef("AirbusFBW/CargoDoorModeArray");
    if (!r.chocks) r.chocks = XPLMFindDataRef("AirbusFBW/Chocks");
    if (!r.extPower) r.extPower = XPLMFindDataRef("AirbusFBW/EnableExternalPower");
    if (!r.hpAir) r.hpAir = XPLMFindDataRef("AirbusFBW/GroundHPAir");
    if (!r.lpAir) r.lpAir = XPLMFindDataRef("AirbusFBW/GroundLPAir");
}

// A number from a dataref of whichever kind it is (int, float or double; the first value of an array).
float readNum(XPLMDataRef d) {
    const int t = XPLMGetDataRefTypes(d);
    if (t & xplmType_Int) return (float)XPLMGetDatai(d);
    if (t & xplmType_Float) return XPLMGetDataf(d);
    if (t & xplmType_Double) return (float)XPLMGetDatad(d);
    if (t & xplmType_IntArray) { int v = 0; XPLMGetDatavi(d, &v, 0, 1); return (float)v; }
    if (t & xplmType_FloatArray) { float v = 0; XPLMGetDatavf(d, &v, 0, 1); return v; }
    return 0.0f;
}
void writeNum(XPLMDataRef d, float v) {
    const int t = XPLMGetDataRefTypes(d);
    if (t & xplmType_Int) XPLMSetDatai(d, (int)std::lround(v));
    else if (t & xplmType_Float) XPLMSetDataf(d, v);
    else if (t & xplmType_Double) XPLMSetDatad(d, v);
    else if (t & xplmType_IntArray) { int i = (int)std::lround(v); XPLMSetDatavi(d, &i, 0, 1); }
    else if (t & xplmType_FloatArray) XPLMSetDatavf(d, &v, 0, 1);
}

// Something another plugin offers under this name: a command, or a dataref to set to 1. True when it was there.
bool trigger(const char* name) {
    if (const XPLMCommandRef c = XPLMFindCommand(name)) { XPLMCommandOnce(c); return true; }
    if (const XPLMDataRef d = XPLMFindDataRef(name)) {
        if (!XPLMCanWriteDataRef(d)) { logMsg("%s is a read-only dataref", name); return false; }
        if (XPLMGetDataRefTypes(d) & xplmType_Int) XPLMSetDatai(d, 1); else XPLMSetDataf(d, 1.0f);
        return true;
    }
    logMsg("%s: neither a command nor a dataref", name);
    return false;
}
bool offered(const char* name) { return XPLMFindCommand(name) != nullptr || XPLMFindDataRef(name) != nullptr; }

// An aircraft with a cockpit tablet (AviTab.json): its own datarefs about its tablet (named tablet, efb, ipad, pad or avitab, not
// ours), watched for a while after it loads and their changes put in the log: how it switches its own pages in turn with this one
// (the DA42 never touches avitab/panel_enabled, 2026-11-26: its pages could not be reached over this one).
void tabletPagesWatchStep() {
    struct W { XPLMDataRef d; std::string name; bool isInt; float last; };
    static std::vector<W> watched;
    static double loadedAt = -1, lastLook = 0;
    static int logged = 0;
    static std::string forAircraft;
    const double now = XPLMGetElapsedTime();
    char file[512] = "", path[2048] = "";
    XPLMGetNthAircraftModel(0, file, path);
    if (forAircraft != path) { forAircraft = path; watched.clear(); loadedAt = now; logged = 0; }
    if (g_panelWidth <= 0 || loadedAt < 0) return;
    if (now - loadedAt < 15) return;
    if (now - loadedAt > 1800) return;   // (half an hour of it)
    if (loadedAt > 0 && watched.empty()) {
        loadedAt = -loadedAt;   // (looked once)
        const int n = XPLMCountDataRefs();
        std::vector<XPLMDataRef> all((size_t)std::max(0, n));
        if (n > 0) XPLMGetDataRefsByIndex(0, n, all.data());
        const XPLMPluginID me = XPLMGetMyID();
        for (XPLMDataRef d : all) {
            if (!d) continue;
            XPLMDataRefInfo_t info; std::memset(&info, 0, sizeof info); info.structSize = sizeof info;
            XPLMGetDataRefInfo(d, &info);
            if (!info.name || info.owner == me) continue;
            std::string lo; for (const char* c = info.name; *c; ++c) lo += (char)std::tolower((unsigned char)*c);
            if (lo.compare(0, 4, "sim/") == 0) continue;
            if (lo.find("tablet") == std::string::npos && lo.find("efb") == std::string::npos && lo.find("ipad") == std::string::npos && lo.find("avitab") == std::string::npos && lo.find("/pad") == std::string::npos) continue;
            const int t = info.type;
            if (!(t & (xplmType_Int | xplmType_Float))) continue;
            W w{d, info.name, (t & xplmType_Int) != 0, 0};
            w.last = w.isInt ? (float)XPLMGetDatai(d) : XPLMGetDataf(d);
            watched.push_back(w);
            logMsg("tablet pages: watching %s (%s) = %g", info.name, w.isInt ? "int" : "float", w.last);
            if (watched.size() >= 40) break;
        }
        if (watched.empty()) logMsg("tablet pages: the aircraft has no datarefs about its tablet");
        lastLook = now;
        return;
    }
    if (now - lastLook < 0.5 || logged >= 300) return;
    lastLook = now;
    for (W& w : watched) {
        const float v = w.isInt ? (float)XPLMGetDatai(w.d) : XPLMGetDataf(w.d);
        if (v != w.last && std::fabs(v - w.last) > 1e-4f) { logMsg("tablet pages: %s %g -> %g", w.name.c_str(), w.last, v); w.last = v; if (++logged >= 300) break; }
    }
}

// Once per ToLiss aircraft: what its plugin offers for the Ground page, in Log.txt, so a wrong guess shows up there.
void probeToLiss() {
    // every cabin light dataref the aircraft's plugin has (X-Plane 12 lists them all): in Log.txt, and an "auto" one used for the
    // Aircraft page's Auto button. (The level is AirbusFBW/cabinLightLevel_perc; the selector's position AirbusFBW/CabinLightLevel.)
    {
        const int n = XPLMCountDataRefs();
        std::vector<XPLMDataRef> all((size_t)std::max(0, n));
        if (n > 0) XPLMGetDataRefsByIndex(0, n, all.data());
        int shown = 0;
        for (XPLMDataRef d : all) {
            if (!d) continue;
            XPLMDataRefInfo_t info;
            std::memset(&info, 0, sizeof info);
            info.structSize = sizeof info;
            XPLMGetDataRefInfo(d, &info);
            if (!info.name) continue;
            std::string lo;
            for (const char* c = info.name; *c; ++c) lo += (char)std::tolower((unsigned char)*c);
            if (lo.find("cabin") == std::string::npos || (lo.find("light") == std::string::npos && lo.find("lt") == std::string::npos)) continue;
            const int t = info.type;
            float v = 0;
            if (t & xplmType_Int) v = (float)XPLMGetDatai(d); else if (t & xplmType_Float) v = XPLMGetDataf(d);
            logMsg("ToLiss: cabin light dataref %s (%s%s, %s) = %g", info.name, (t & xplmType_Int) ? "int" : (t & xplmType_Float) ? "float" : "array",
                   (t & (xplmType_IntArray | xplmType_FloatArray)) ? " array" : "", info.writable ? "writable" : "read-only", v);
            if (!g_refs.cabinAuto && info.writable && lo.find("auto") != std::string::npos && (t & (xplmType_Int | xplmType_Float))) {
                g_refs.cabinAuto = d;
                logMsg("ToLiss: %s is used for the Aircraft page's cabin light Auto", info.name);
            }
            if (++shown > 40) break;
        }
        if (!shown) logMsg("ToLiss: no cabin light datarefs listed");
    }
    auto describe = [](const char* name) {
        const XPLMDataRef d = XPLMFindDataRef(name);
        if (XPLMFindCommand(name)) { logMsg("ToLiss: %s is a command", name); return; }
        if (!d) { logMsg("ToLiss: %s not found", name); return; }
        const int t = XPLMGetDataRefTypes(d);
        const int n = (t & xplmType_IntArray) ? XPLMGetDatavi(d, nullptr, 0, 0) : (t & xplmType_FloatArray) ? XPLMGetDatavf(d, nullptr, 0, 0) : 1;
        logMsg("ToLiss: %s is %s%s%s%s, %d value(s), %s", name, (t & xplmType_Int) ? "int " : "", (t & xplmType_Float) ? "float " : "", (t & xplmType_IntArray) ? "int[] " : "",
               (t & xplmType_FloatArray) ? "float[] " : "", n, XPLMCanWriteDataRef(d) ? "writable" : "read-only");
    };
    for (const char* n : {"AirbusFBW/PaxDoorModeArray", "AirbusFBW/CargoDoorModeArray", "AirbusFBW/BulkDoor", "AirbusFBW/Chocks", "AirbusFBW/EnableExternalPower",
                          "toliss_airbus/iscsinterface/animatedDeice", "toliss_airbus/iscsinterface/quickDeice", "toliss_airbus/door_commands/all_to_mode_close",
                          "toliss_airbus/door_commands/all_to_mode_auto", "toliss_airbus/door_commands/arm_slides", "toliss_airbus/door_commands/disarm_slides",
                          "AirbusFBW/SlideArmedArray", "AirbusFBW/cabinLightLevel_perc", "AirbusFBW/CabinLightLevel", "AirbusFBW/A321ExitConfig",
                          "opensam/jetway/status", "opensam/jetway/door/status"})
        describe(n);
}

// The built-in Weather page's numbers and the Ground page's state. A few times a second is plenty.
// Jetways docked some other way (openSAM's own window, its automatic mode) count as connected at their doors
int samConnectDoors();
void adoptDocked(const xpt::GroundState& g, const int docked[3]) {
    SimRefs& r = g_refs;
    if (!g.openSam) return;
    bool any = false;
    for (bool w : r.wantDoor) any = any || w;
    bool anyDocked = false;
    for (int k = 0; k < 3; ++k) anyDocked = anyDocked || docked[k] != 0;
    if (!any && anyDocked) for (int k = 0; k < 3; ++k) r.wantDoor[k] = docked[k] != 0;
    if (!anyDocked && g.jetway != 2 && g.jetway != -1) { static int quiet = 0; if (any && ++quiet > 600) { for (bool& w : r.wantDoor) w = false; quiet = 0; } }
}

// Each door's jetway, as openSAM shows it: connected only once the jetway is there, moving until then. openSAM says by door; X-Plane's
// own jetways (all of a stand's at once) take about 12 s to come or go, from the press that sent for them or sent them away.
constexpr double kXpJetwayS = 12.0;
void jetwayDoors(xpt::GroundState& g, const int docked[3]) {
    SimRefs& r = g_refs;
    const double now = XPLMGetElapsedTime();
    const bool xpThere = r.xpJetway && now - r.xpJetwayT0 >= kXpJetwayS;
    for (int k = 0; k < 3; ++k) {
        const bool here = k < g.jwDoors;
        g.jwWant[k] = here && r.wantDoor[k];   // (asked for: lit at once, before the jetway has come)
        if (g.openSam) {
            g.jwDocked[k] = here && r.wantDoor[k] && docked[k] != 0;
            g.jwMoving[k] = here && r.wantDoor[k] != (docked[k] != 0) && now - r.jwPressT[k] < 60;
        } else {
            g.jwDocked[k] = here && r.wantDoor[k] && xpThere;
            g.jwMoving[k] = here && now - r.xpJetwayT0 < kXpJetwayS && (r.wantDoor[k] ? r.xpJetway : now - r.jwPressT[k] < kXpJetwayS);
        }
    }
}
// The surface temperature and dew point: the nearest airport's METAR (one of the five nearest within 40 nm that reports), X-Plane's own
// download (real weather on) or, when X-Plane has none or NOAA is chosen on the Weather page, NOAA's, looked at again each minute and
// when the nearest airport changes. Until one is had, X-Plane's air at the aircraft brought down to the ground (readSimState)
struct SurfaceMetar { std::string icao, noaaWant; double at = -1e9; bool have = false; float tempC = 0, dewC = 0; std::string near0; };
static SurfaceMetar g_surf;
static std::vector<std::string> surfaceCandidates() {
    static XPLMDataRef la = XPLMFindDataRef("sim/flightmodel/position/latitude"), lo = XPLMFindDataRef("sim/flightmodel/position/longitude");
    std::vector<std::pair<double, std::string>> c;
    if (!la || !lo) return {};
    const double lat = XPLMGetDatad(la), lon = XPLMGetDatad(lo), k = std::cos(lat * 3.14159265358979323846 / 180);
    for (const auto& ap : g_sim.map.airportPoints) {
        if (ap.kind != 1 || ap.icao.size() != 4) continue;
        const double dnm = std::hypot((ap.lon - lon) * k, ap.lat - lat) * 60;
        if (dnm <= 40) c.push_back({dnm, ap.icao});
    }
    std::sort(c.begin(), c.end());
    std::vector<std::string> out;
    for (size_t i = 0; i < c.size() && i < 5; ++i) out.push_back(c[i].second);
    return out;
}
static bool surfaceTake(const std::string& icao, const std::string& raw) {
    wx::Report rep;
    if (raw.empty() || !wx::parseReport(raw, rep) || !rep.hasTemp) return false;
    const bool changed = !g_surf.have || g_surf.icao != icao;
    g_surf.have = true; g_surf.icao = icao; g_surf.tempC = (float)rep.tempC; g_surf.dewC = rep.hasDewp ? (float)rep.dewpC : (float)rep.tempC;
    if (changed) logMsg("weather: the surface temperature from %s's METAR, %.0f C (dew point %.0f C)", icao.c_str(), g_surf.tempC, g_surf.dewC);
    return true;
}
static void surfaceMetarStep() {
    const double now = XPLMGetElapsedTime();
    if (now - g_surf.at < 5) return;   // (the nearest airport looked at every 5 s; its METAR every minute)
    const std::vector<std::string> cand = surfaceCandidates();
    const std::string near0 = cand.empty() ? std::string() : cand[0];
    static double last = -1e9;
    g_surf.at = now;
    if (near0 == g_surf.near0 && now - last < 60) return;
    g_surf.near0 = near0; last = now;
    if (cand.empty()) { if (g_surf.have) logMsg("weather: no airport within 40 nm: the surface temperature from X-Plane's air"); g_surf.have = false; return; }
    if (g_surf.have && std::find(cand.begin(), cand.end(), g_surf.icao) == cand.end()) g_surf.have = false;   // (that airport left behind)
    if (xpt::settings().metarSource == 0)
        if (const XpMetarFn fn = xpMetarFn())
            for (const std::string& icao : cand) {
                XPLMFixedString150_t buf;
                std::memset(&buf, 0, sizeof buf);
                fn(icao.c_str(), &buf);
                std::string raw(buf.buffer, strnlen(buf.buffer, sizeof buf.buffer));
                while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r' || raw.back() == ' ')) raw.pop_back();
                if (raw.compare(0, 6, "METAR ") == 0 || raw.compare(0, 6, "SPECI ") == 0) raw.erase(0, 6);
                if (surfaceTake(icao, raw)) return;
            }
    // (NOAA's: the nearest one, when the METAR search isn't using the download worker)
    if (!g_sim.metar.busy && !xpt::metarBusy()) { g_surf.noaaWant = near0; xpt::metarRequest(near0); }
}
void readSimState() {
    SimRefs& r = g_refs;
    const float mToFt = 3.28084f;
    xpt::SimWeather& x = g_sim.wx;
    x.valid = r.windDir && r.windMs && r.qnh && r.temp;
    if (x.valid) {
        x.windDir = XPLMGetDataf(r.windDir);
        x.windKt = XPLMGetDataf(r.windMs) * 1.943844f;
        x.visSm = r.vis ? XPLMGetDataf(r.vis) : 10.0f;
        x.tempC = XPLMGetDataf(r.temp);
        // (at the surface below: the air's at the aircraft brought down to the ground at the standard lapse rate, 0.65 C per 100 m; on
        // the ground, the air's there)
        static XPLMDataRef rAgl = XPLMFindDataRef("sim/flightmodel/position/y_agl");
        const float aglM = rAgl ? std::max(0.0f, XPLMGetDataf(rAgl)) : 0.0f;
        const float oatC = x.tempC;
        if (aglM > 30) x.tempC = oatC + 0.0065f * aglM;
        static bool told = false;   // (once, a minute in: the temperatures X-Plane gives, for the log)
        if (!told && XPLMGetElapsedTime() > 60) {
            told = true;
            static XPLMDataRef w = XPLMFindDataRef("sim/weather/aircraft/temperature_ambient_deg_c"), o = XPLMFindDataRef("sim/weather/temperature_ambient_c");
            logMsg("weather: the air temperature at the aircraft %.1f C, at the surface %.1f C (the weather's at the aircraft %.1f C, the old one %.1f C)", oatC, x.tempC,
                   w ? XPLMGetDataf(w) : -999.0f, o ? XPLMGetDataf(o) : -999.0f);
        }
        x.qnhHpa = XPLMGetDataf(r.qnh) / 100.0f;
        x.rain = r.rain ? XPLMGetDataf(r.rain) : 0.0f;
        x.altFt = r.alt ? (float)XPLMGetDatad(r.alt) * mToFt : 0.0f;
        float base[3] = {0, 0, 0}, topm[3] = {0, 0, 0}, cov[3] = {0, 0, 0};
        if (r.cBase) XPLMGetDatavf(r.cBase, base, 0, 3);
        if (r.cTop) XPLMGetDatavf(r.cTop, topm, 0, 3);
        if (r.cCover) XPLMGetDatavf(r.cCover, cov, 0, 3);
        x.clouds = 0;
        for (int i = 0; i < 3; ++i)
            if (cov[i] >= 0.06f && topm[i] > base[i]) { x.cloudBaseFt[x.clouds] = base[i] * mToFt; x.cloudTopFt[x.clouds] = topm[i] * mToFt; x.cloudCover[x.clouds] = cov[i]; ++x.clouds; }
        float alt[13] = {}, dir[13] = {}, kt[13] = {}, dews[13] = {};
        const int n = (r.aAlt && r.aDir && r.aKt) ? std::min({XPLMGetDatavf(r.aAlt, alt, 0, 13), XPLMGetDatavf(r.aDir, dir, 0, 13), XPLMGetDatavf(r.aKt, kt, 0, 13)}) : 0;
        x.aloft = 0;
        for (int i = 0; i < n && i < 13; ++i) { x.aloftFt[x.aloft] = alt[i] * mToFt; x.aloftDir[x.aloft] = dir[i]; x.aloftKt[x.aloft] = kt[i]; ++x.aloft; }
        // the dew point comes in layers too: the one nearest the surface below
        x.dewC = x.tempC;
        if (r.dew && n > 0 && XPLMGetDatavf(r.dew, dews, 0, 13) >= n) {
            int best = 0;
            const float groundFt = x.altFt - aglM * mToFt;
            for (int i = 1; i < n; ++i) if (std::fabs(alt[i] * mToFt - groundFt) < std::fabs(alt[best] * mToFt - groundFt)) best = i;
            x.dewC = std::min(x.tempC, dews[best]);
        }
        x.tempFrom.clear();
        if (g_surf.have) { x.tempC = g_surf.tempC; x.dewC = std::min(g_surf.tempC, g_surf.dewC); x.tempFrom = g_surf.icao; }   // (the METAR's, at the ground)
    }
    xpt::GroundState& g = g_sim.ground;
    g.onGround = !r.onGround || XPLMGetDatai(r.onGround) != 0;
    g.openSam = XPLMFindCommand("openSAM/toggle_jwy") != nullptr && r.jwStatus != nullptr;
    const bool samRunning = g.openSam;
    // openSAM set not to manage X-Plane 12's own jetways, and no SAM jetway of its own here: this stand's jetways are X-Plane's, moved by
    // X-Plane's own command (openSAM only passes it on then): driven as without openSAM. Its own jetways near: from its API (5.5), else the
    // scenery's SAM jetways at a stand within reach (not known until the scenery is read: openSAM's, as before)
    g.xpOwnJetways = false;
    if (samRunning && r.samManageXp && XPLMGetDatai(r.samManageXp) == 0) {
        static XPLMDataRef la = XPLMFindDataRef("sim/flightmodel/position/latitude"), lo = XPLMFindDataRef("sim/flightmodel/position/longitude");
        bool samHere;
        if (r.samNJws && r.samState) { const int st = XPLMGetDatai(r.samState); samHere = XPLMGetDatai(r.samNJws) > 0 || (st >= 4 && st <= 7); }   // (its own found; ready, docking, docked or undocking)
        else { const xpt::sam::Install in = xpt::sam::install(); samHere = !in.scanned || !la || !lo || xpt::sam::nearby(XPLMGetDatad(la), XPLMGetDatad(lo)) == 2; }
        if (!samHere) g.openSam = false, g.xpOwnJetways = true;
        static bool told = false;
        if (told != g.xpOwnJetways) { told = g.xpOwnJetways; logMsg("openSAM: %s", told ? "not managing X-Plane 12's jetways and none of its own here: X-Plane's own jetways driven" : "jetways here are openSAM's again"); }
    }
    g.pushSource = XPLMFindCommand("BetterPushback/start") != nullptr ? 1 : 0;   // (BetterPushback's commands: it is installed)
    g.bpStarted = g.pushSource == 1 && r.bpStarted && XPLMGetDatai(r.bpStarted) != 0;
    g.bpConnected = g.pushSource == 1 && r.bpConnected && XPLMGetDatai(r.bpConnected) != 0;
    g.bpStaged = g.pushSource == 1 && r.bpPlannerOpen != nullptr;
    g.bpPlannerOpen = g.bpStaged && XPLMGetDatai(r.bpPlannerOpen) != 0;
    g.bpPlanReady = g.bpStaged && r.bpPlanComplete && XPLMGetDatai(r.bpPlanComplete) != 0;
    {   // lifted: its cradle up, or (a tug whose model shows no lift: a tow bar) the plan accepted with the tug on for 10 seconds
        static float planOnSince = -1;
        const float t = XPLMGetElapsedTime();
        const bool planOn = g.bpStaged && g.bpConnected && g.bpPlanReady && !g.bpPlannerOpen;
        if (!planOn) planOnSince = -1; else if (planOnSince < 0) planOnSince = t;
        g.bpLifted = g.bpStaged && g.bpConnected && ((r.bpLift && XPLMGetDataf(r.bpLift) > 0.6f) || (planOn && t - planOnSince > 10.0f));
    }
    g.landingLights = r.landingLights && XPLMGetDatai(r.landingLights) != 0;
    g.taxiLight = r.taxiLight && XPLMGetDatai(r.taxiLight) != 0;
    g.jetway = g.openSam ? XPLMGetDatai(r.jwStatus) : 0;
    // SAM jetways here that only openSAM moves, and openSAM not running: why, as near as can be told
    g.samNear = 0; g.samProblem = 0;
    if (!samRunning) {
        static XPLMDataRef la = XPLMFindDataRef("sim/flightmodel/position/latitude"), lo = XPLMFindDataRef("sim/flightmodel/position/longitude");
        const xpt::sam::Install in = xpt::sam::install();
        if (in.scanned && la && lo) {
            std::string nm;
            g.samNear = xpt::sam::nearby(XPLMGetDatad(la), XPLMGetDatad(lo), &nm);
            if (g.samNear) {
                g.samName = nm;
                g.samProblem = !in.pluginFolder ? 1 : in.libraryBelowGlobal ? 2 : !in.library ? 4 : 3;
                static std::string told;
                if (told != nm) { told = nm; logMsg("openSAM: SAM jetways %s (%s), openSAM %s", g.samNear == 2 ? "at this stand" : "at this airport", nm.c_str(),
                                                   g.samProblem == 1 ? "not installed" : g.samProblem == 2 ? "not running: openSAM_Library is below Global Airports in scenery_packs.ini" : g.samProblem == 4 ? "not running: openSAM_Library is not in scenery_packs.ini" : "installed but not running"); }
            }
        }
    }
    g.toliss = g_sim.toliss && r.paxDoor != nullptr;
    g.paxDoors = g.cargoDoors = 0;
    // what keeps a jetway from connecting (openSAM: beacon on or not on the ground; and good practice: brake or chocks set, engines off)
    g.beacon = r.beacon && XPLMGetDatai(r.beacon) != 0;
    g.groundSpeedKt = r.gs ? XPLMGetDataf(r.gs) * 1.943844f : 0.0f;
    g.enginesRunning = false;
    if (r.engRun) { int run[8] = {}; const int n = std::min(8, XPLMGetDatavi(r.engRun, nullptr, 0, 0)); XPLMGetDatavi(r.engRun, run, 0, n); for (int i = 0; i < n; ++i) if (run[i]) g.enginesRunning = true; }
    g.parkBrake = (g_sim.toliss && r.tlParkBrake) ? readNum(r.tlParkBrake) > 0.5f : (r.parkBrake && XPLMGetDataf(r.parkBrake) > 0.5f);
    g.chocks = false;
    if (r.isChocked) { int ch[10] = {}; const int n = std::min(10, XPLMGetDatavi(r.isChocked, nullptr, 0, 0)); XPLMGetDatavi(r.isChocked, ch, 0, n); for (int i = 0; i < n; ++i) if (ch[i]) g.chocks = true; }
    // X-Plane's own jetways leave when the plane moves off or flies; what was pressed is forgotten then
    if (!g.onGround || g.groundSpeedKt > 3.0f) { r.xpJetway = false; for (bool& w : r.wantDoor) w = false; }
    if (!g.openSam) g.jetway = r.xpJetway ? 2 : 1;
    g.jwReach = g.openSam && r.jwNumber ? XPLMGetDatai(r.jwNumber) : -1;
    g.samApi = g.openSam && r.samMode && r.samState && r.samNDoor && r.samNJws && r.samNames && r.samMap;
    if (g.samApi) {   // openSAM's remote control: its own state, mode and jetways, read straight (cheap, its notes say)
        g.samState = XPLMGetDatai(r.samState);
        g.samAutoSelect = XPLMGetDatai(r.samMode) == 1;
        g.samDoorsN = std::max(0, std::min(3, XPLMGetDatai(r.samNDoor)));
        g.samJws.clear();
        const int nj = XPLMGetDatai(r.samNJws);
        if (nj > 0 && (g.samState == 3 || g.samState == 4)) {   // (named only while choosing, or ready to dock)
            const int len = XPLMGetDatab(r.samNames, nullptr, 0, 0);
            std::string buf((size_t)std::max(0, std::min(len, 4096)), '\0');
            if (!buf.empty()) buf.resize((size_t)std::max(0, XPLMGetDatab(r.samNames, &buf[0], 0, (int)buf.size())));
            for (size_t at = 0; at < buf.size() && (int)g.samJws.size() < nj;) {
                const size_t z = buf.find('\0', at);
                const std::string nm = buf.substr(at, z == std::string::npos ? std::string::npos : z - at);
                g.samJws.push_back(nm.empty() ? "Jetway " + std::to_string(g.samJws.size() + 1) : nm);
                if (z == std::string::npos) break;
                at = z + 1;
            }
            while ((int)g.samJws.size() < nj) g.samJws.push_back("Jetway " + std::to_string(g.samJws.size() + 1));
        } else if (g.samState >= 5 && g.samState <= 7) g.samJws = r.samNamesWere;   // (docked: the stand's jetways as they were named, for
                                                                                     // another door's choice)
        for (int& m : g.samMap) m = -1;
        if (g.samDoorsN > 0) { int mp[16]; for (int& m : mp) m = -1; XPLMGetDatavi(r.samMap, mp, 0, g.samDoorsN); for (int k = 0; k < g.samDoorsN; ++k) g.samMap[k] = mp[k]; }
        // the tablet's picks hold for the jetways they were made among (moved to another stand, or the jetways gone: forgotten)
        if (!g.samJws.empty() && g.samJws != r.samNamesWere) { r.samNamesWere = g.samJws; for (int& p : r.samPick) p = -1; }
        if (g.samState <= 2 || g.samState == 8) { r.samNamesWere.clear(); for (int& p : r.samPick) p = -1; }   // (idle, parked or none near: nothing to choose among)
        for (int k = 0; k < 3; ++k) g.samPick[k] = r.samPick[k];
        // Manual: openSAM waits for the jetways to be chosen (here, now)
        g.samChoose = !g.samAutoSelect && g.samState == 3;
        g.samBusy = samConnectDoors();
    } else {
        g.samState = -1; g.samDoorsN = 0; g.samJws.clear(); g.samBusy = 0;
        g.samAutoSelect = g.openSam && samAutoSelect();
        // Manual: openSAM waits for its jetways to be ticked in its window (its jetway status says none until then)
        g.samChoose = g.openSam && !g.samAutoSelect && samLog().state == "SELECT_JWS";
    }
    // the doors a jetway serves on other aircraft: as many as openSAM drives (X-Plane's own: one bubble, every boarding door)
    if (!g.toliss) {
        g.jwDoors = 1;
        if (g.openSam && r.jwNumber) g.jwDoors = std::max(1, std::min(3, XPLMGetDatai(r.jwNumber)));
        // (read into room for more than asked: an accessor that fills its whole array whatever the count asked for cannot run
        // past the end of it here)
        int docked[16] = {0};
        if (g.openSam && r.jwDoorStatus) XPLMGetDatavi(r.jwDoorStatus, docked, 0, 3);
        adoptDocked(g, docked);
        for (int k = 0; k < 3; ++k) g.jwDoorPax[k] = 2 * k;
        g.jwDoors = std::min(g.jwDoors, xpt::secondJetwayDoor(g_sim.acfIcao) ? 2 : 1);   // 1L, and 2L ahead of the wing: never a door behind it
                                                                                   // (openSAM's count is the gate's jetways, whatever the type)
        jetwayDoors(g, docked);
        g.paxDoors = g.jwDoors >= 2 ? 8 : 4;   // (the layout with 2L forward)
    }
    if (g.toliss) {
        // the arrays are as long as the largest ToLiss needs: the A319/A320 have two pairs of cabin doors, the A321 four
        const int have = XPLMGetDatavi(r.paxDoor, nullptr, 0, 0);
        // four pairs on the A321s and the widebodies (A330-900, A340-600), two on the A319 and A320s
        const std::string& ic = g_sim.acfIcao;
        const bool long321 = ic.compare(0, 3, "A21") == 0 || ic == "A321";
        const bool wide = ic.compare(0, 2, "A3") == 0 && ic != "A318" && ic != "A319" && ic != "A320" && ic != "A321";
        g.paxDoors = std::min(have, long321 || wide ? 8 : 4);
        XPLMGetDatavi(r.paxDoor, g.paxDoor, 0, g.paxDoors);
        if (r.cargoDoor) { g.cargoDoors = std::min(XPLMGetDatavi(r.cargoDoor, nullptr, 0, 0), 3); XPLMGetDatavi(r.cargoDoor, g.cargoDoor, 0, g.cargoDoors); }   // forward, aft, bulk
        g.deice = offered("toliss_airbus/iscsinterface/animatedDeice") || offered("toliss_airbus/iscsinterface/quickDeice");
        if (!g_refs.probed) { g_refs.probed = true; probeToLiss(); }
        g.chocks = g.chocks || (r.chocks && XPLMGetDatai(r.chocks) != 0);
        g.extPower = r.extPower && XPLMGetDatai(r.extPower) != 0;
        g.hpAir = r.hpAir && XPLMGetDatai(r.hpAir) != 0;
        g.lpAir = r.lpAir && XPLMGetDatai(r.lpAir) != 0;
        // the doors a jetway can reach, as openSAM docks them: 1L; and 2L on the widebodies, and on an A321 / A321neo with the classic
        // door layout (A321ExitConfig 0: the second door ahead of the wing)
        g.jwDoors = 1;
        g.jwDoorPax[0] = 0;
        if (wide && g.paxDoors > 2) { g.jwDoors = 2; g.jwDoorPax[1] = 2; }
        else if (long321 && r.exitConfig && readNum(r.exitConfig) == 0 && g.paxDoors > 2) { g.jwDoors = 2; g.jwDoorPax[1] = 2; }
        int docked[16] = {0};   // (room to spare, as below)
        if (r.jwDoorStatus) XPLMGetDatavi(r.jwDoorStatus, docked, 0, 3);
        adoptDocked(g, docked);
        jetwayDoors(g, docked);
        // Cabin Ready holds for the phase it was given in: gone once the aircraft takes off, or lands
        if (r.cabinReady && g.onGround != r.cabinReadyGround) r.cabinReady = false;
        g.cabinReady = r.cabinReady;
        // slides: armed if any door's is
        g.slides = -1;
        if (r.slides) {
            int sl[8] = {};
            const int n = std::min(8, XPLMGetDatavi(r.slides, nullptr, 0, 0));
            float slf[8] = {};
            if (XPLMGetDataRefTypes(r.slides) & xplmType_IntArray) XPLMGetDatavi(r.slides, sl, 0, n); else { XPLMGetDatavf(r.slides, slf, 0, n); for (int i = 0; i < n; ++i) sl[i] = slf[i] > 0.5f; }
            g.slides = 0;
            for (int i = 0; i < n; ++i) if (sl[i]) g.slides = 1;
        }
        // cabin lights: the level in percent, else ToLiss's 0 / 1 / 2 (off, dim, bright)
        g.cabinLight = r.cabinPerc ? readNum(r.cabinPerc) / 100.0f : r.cabinLevel ? readNum(r.cabinLevel) / 2.0f : -1.0f;
        if (g.cabinLight >= 0) g.cabinLight = std::max(0.0f, std::min(1.0f, g.cabinLight));
        g.cabinAuto = r.cabinAuto ? (readNum(r.cabinAuto) > 0.5f ? 1 : 0) : -1;
    } else {
        g.slides = -1; g.cabinLight = -1;
    }
}

// The cabin door a jetway is on opens once the jetway has docked, and closes when the jetway leaves. Docked by door comes from
// openSAM; without openSAM, X-Plane's own jetways (every boarding door at once) follow the Connect / Disconnect presses.
// (the door opens 2.5 s after the jetway shows docked, once it has really come to rest against the aircraft; on Disconnect the
// door closes first and the jetway is sent away once it has shut, see jetwayUndockStep)
double g_dockedSince[3] = {-1, -1, -1};
double g_undockAt = -1;          // when the jetways are to be sent away (the doors closing first), -1 none
void followJetways() {
    SimRefs& r = g_refs;
    const xpt::GroundState& g = g_sim.ground;
    if (!g.toliss || !r.paxDoor) return;
    const double now = XPLMGetElapsedTime();
    for (int k = 0; k < g.jwDoors && k < 3; ++k) {
        if (g.jwDocked[k] && g_dockedSince[k] < 0) g_dockedSince[k] = now;
        if (!g.jwDocked[k]) g_dockedSince[k] = -1;
        const bool settled = g.jwDocked[k] && now - g_dockedSince[k] >= 2.5;
        if (settled == r.wasDocked[k]) continue;
        r.wasDocked[k] = settled;
        const int pax = g.jwDoorPax[k];
        if (pax < 0 || pax >= g.paxDoors) continue;
        int mode = settled ? 2 : 0;
        XPLMSetDatavi(r.paxDoor, &mode, pax, 1);
        logMsg("jetway %s door %dL: door %s", settled ? "docked at" : "left", pax / 2 + 1, settled ? "opened" : "closed");
    }
}
void once(const char* cmd);
void undockNow() {
    SimRefs& rr = g_refs;
    if (g_sim.ground.openSam) once("openSAM/undock_jwy"); else { once("sim/ground_ops/jetway"); rr.xpJetway = false; rr.xpJetwayT0 = XPLMGetElapsedTime(); }
}
void jetwayUndockStep() {   // the jetways go once the doors they were on have shut (ToLiss), or after 6 s at most
    if (g_undockAt < 0) return;
    const xpt::GroundState& g = g_sim.ground;
    bool shut = true;
    for (int k = 0; k < g.jwDoors && k < 3; ++k) { const int pax = g.jwDoorPax[k]; if (pax >= 0 && pax < 8 && g.paxDoor[pax] != 0) shut = false; }
    const double now = XPLMGetElapsedTime();
    if ((shut && now >= g_undockAt - 4.5) || now >= g_undockAt) { g_undockAt = -1; undockNow(); logMsg("jetway: sent away (the doors shut)"); }
}

bool g_sendingCmd = false;   // a command of ours is being sent (what it sets off is ours too)
void once(const char* cmd) {
    const XPLMCommandRef c = XPLMFindCommand(cmd);
    g_sendingCmd = true;
    if (c) XPLMCommandOnce(c); else logMsg("command %s not found", cmd);
    g_sendingCmd = false;
}
// openSAM and X-Plane's own jetways (a stand with no SAM jetway): openSAM works them with X-Plane's toggle, and its own automatic
// docking presses that toggle again when the beacon goes off. With the jetway already docked from the tablet, that press sent it
// away (2026-11-22, KDTW A50). So X-Plane's toggle is watched: pressed by someone else just after the beacon went off, while the
// tablet has the jetway docked, it is docked again (through openSAM, which keeps its own count of it).
double g_beaconOffAt = -100, g_redockAt = -1;
int jetwayToggleSeen(XPLMCommandRef, XPLMCommandPhase phase, void*) {
    xpt::crashlog::In crashIn_("X-Plane's jetway command (watched)");
    if (phase != xplm_CommandBegin || g_sendingCmd || !g_sim.ground.openSam) return 1;
    bool docked = false;
    for (bool w : g_refs.wantDoor) docked = docked || w;
    const double now = XPLMGetElapsedTime();
    if (docked && now - g_beaconOffAt < 6.0 && g_redockAt < 0) {
        g_redockAt = now + 1.5;   // (after openSAM's own press has gone through)
        logMsg("jetway: openSAM's automatic docking pressed X-Plane's jetway toggle after the beacon went off; docking again");
    }
    return 1;   // (it goes on: openSAM keeps its count)
}
// openSAM's remote control: the jetways chosen on the tablet go to openSAM, which then docks them. How openSAM takes its mode
// (opensam/api/jw/mode): changed while jetways move (DOCKING 5, UNDOCKING 7) they are reset, so it is never written then; Auto while
// choosing (SELECT_JWS 3) pairs the doors at once (CAN_DOCK 4); Manual at CAN_DOCK drops the choice (unlocked, chosen afresh: 3);
// Auto at CAN_DOCK leaves it. openSAM takes a door map only while choosing (3) in Manual, and docks only from CAN_DOCK, all its
// chosen jetways together: with one docked, a change sends it away first (phase 10), then all come.
//   a door's jetway (Manual; or Auto's "1L Only": Manual for the moment, Auto again once docked): its map, then dock
//   Both Doors (Manual): openSAM's own pairing (Auto for the moment), docked, then Manual again
// restore: the mode written back once the jetways are docked (-1 none). Given up after 12 s a step (undocking or docking: 2 minutes).
struct SamConnect { bool on = false, both = false; int restore = -1, tries = 0; int map[3] = {-1, -1, -1}; int phase = 0; double since = 0, phaseAt = 0; } g_samConnect;
int samConnectDoors() {
    if (!g_samConnect.on) return 0;
    if (g_samConnect.both) return (1 << std::max(1, std::min(3, g_sim.ground.samDoorsN))) - 1;
    int m = 0;
    for (int k = 0; k < 3; ++k) if (g_samConnect.map[k] >= 0) m |= 1 << k;
    return m;
}
void once(const char* cmd);
void samConnectStep() {
    SimRefs& r = g_refs;
    SamConnect& c = g_samConnect;
    if (!c.on) return;
    const xpt::GroundState& g = g_sim.ground;
    const double now = XPLMGetElapsedTime();
    const bool moving = g.samState == 5 || g.samState == 7;
    auto setMode = [&](int m) { if (!moving) XPLMSetDatai(r.samMode, m); };   // (never while the jetways move: openSAM would reset them)
    auto finish = [&](const char* why) {
        if (why) logMsg("openSAM: the chosen jetways were not taken: %s (state %d, openSAM's door map %d %d %d, wanted %d %d %d)", why, g.samState,
                        g.samMap[0], g.samMap[1], g.samMap[2], c.map[0], c.map[1], c.map[2]);
        if (c.restore >= 0 && g.samApi && !moving && g.samAutoSelect != (c.restore == 1)) { XPLMSetDatai(r.samMode, c.restore); logMsg("openSAM: jetway selection set back to %s", c.restore ? "Auto" : "Manual"); }
        c.on = false;
    };
    if (!g.samApi) { c.on = false; return; }
    const bool longStep = c.phase == 10 || c.phase == 21;
    if (now - c.since > (longStep ? 120.0 : 12.0)) { if (!moving || now - c.since > 180.0) finish("too long"); return; }
    if (g.samState == 8 && c.phase != 21 && now - c.since > 2.0) { finish("no jetway within reach"); return; }
    auto next = [&](int ph) { c.phase = ph; c.phaseAt = now; c.since = now; };
    switch (c.phase) {
    case 10:   // the docked jetways on their way back first (undocking, idle, parked): then chosen afresh
        if (g.samState == 3 || g.samState == 4) next(c.both ? 0 : 30);
        return;
    case 21:   // docking: the mode back as it was, once they are there (never while they move)
        if (g.samState == 6) finish(nullptr);
        else if (g.samState <= 2) finish("docking stopped");
        return;
    default: break;
    }
    if (c.both) {   // Both Doors: openSAM's own pairing
        if (c.phase == 0) {
            if (g.samState == 3) { setMode(1); next(20); }
            else if (g.samState == 4) { setMode(1); next(22); }   // (a choice it has: Auto, then Manual drops it, then Auto pairs afresh)
        } else if (c.phase == 22 && now - c.phaseAt >= 1.0) { setMode(0); next(23); }
        else if (c.phase == 23 && g.samState == 3 && now - c.phaseAt >= 0.5) { setMode(1); next(20); }
        else if (c.phase == 20 && g.samState == 4 && g.samAutoSelect && now - c.phaseAt >= 1.0) {
            once("openSAM/dock_jwy");
            int n = 0;
            for (int k = 0; k < 3 && k < std::max(1, g.samDoorsN); ++k) if (g.samMap[k] >= 0) { r.wantDoor[k] = true; r.jwPressT[k] = now; ++n; }
            if (n == 0) for (int k = 0; k < std::min(3, std::max(1, g.jwReach)); ++k) { r.wantDoor[k] = true; r.jwPressT[k] = now; }   // (its map not given: its count)
            logMsg("openSAM: docking openSAM's pairing for every door (door map %d %d %d)", g.samMap[0], g.samMap[1], g.samMap[2]);
            next(21);
        }
        return;
    }
    if (c.phase == 30) {   // a door's jetway with openSAM in Auto: Manual for the moment (its own choice dropped: choosing again)
        if (g.samAutoSelect) { if (now - c.phaseAt >= 1.0 || c.phaseAt == c.since) { setMode(0); c.phaseAt = now + 0.001; } return; }
        if (g.samState != 3) return;
        next(0);
    }
    const int n = std::max(1, std::min(3, g.samDoorsN));
    if (g.samState == 4) {
        bool same = true;
        for (int k = 0; k < n; ++k) same = same && g.samMap[k] == c.map[k];
        if (same) {   // openSAM has them: dock
            once("openSAM/dock_jwy");
            for (int k = 0; k < 3; ++k) if (c.map[k] >= 0) { r.wantDoor[k] = true; r.jwPressT[k] = now; }
            logMsg("openSAM: docking the chosen jetways (door map %d %d %d)", c.map[0], c.map[1], c.map[2]);
            if (c.restore >= 0) next(21); else c.on = false;
        } else if (c.phase == 0) {   // another choice of its own: let it go (Auto, then a second later Manual again: openSAM unlocks
                                     // them and chooses afresh; its writes act in their own time, so not both at once)
            setMode(1);
            c.phase = 1; c.phaseAt = now;
        }
    }
    if (c.phase == 1 && now - c.phaseAt >= 1.0) { setMode(0); c.phase = 2; }
    if (g.samState == 3 && c.phase != 1 && !g.samAutoSelect) {
        // the whole map in one write: openSAM takes it only from offset 0 and covering every door it has (its SetDoorJwMap: offset != 0
        // || count < n_door refused; it then reads n_door entries). Its own door count, not the tablet's three: the doors past them -1.
        // An earlier beta refused count == n_door too, so the next try pads one more entry (-1; openSAM reads only its n_door)
        if (c.phase != 3) {
            const int nd = std::max(1, std::min(32, XPLMGetDatai(r.samNDoor)));
            const int cnt = nd + (c.tries % 2);
            std::vector<int> mp((size_t)cnt + 1, -1);
            for (int k = 0; k < 3 && k < nd; ++k) mp[(size_t)k] = c.map[k];
            XPLMSetDatavi(r.samMap, mp.data(), 0, cnt);
            if (c.tries < 4) logMsg("openSAM: door map written (offset 0, count %d of %d doors; openSAM has %d %d %d, wanted %d %d %d)", cnt, nd,
                                    g.samMap[0], g.samMap[1], g.samMap[2], c.map[0], c.map[1], c.map[2]);
            ++c.tries;
            c.phase = 3; c.phaseAt = now;
        } else if (now - c.phaseAt > 3.0) c.phase = 2;   // (not taken yet: written again)
    }
}
bool g_jetwayWatching = false;   // X-Plane's jetway command is watched (not while XGSE works the jetways)
void jetwayWatchStep() {
    static bool beaconWas = false;
    if (!g_jetwayWatching) if (XPLMCommandRef c = XPLMFindCommand("sim/ground_ops/jetway")) { XPLMRegisterCommandHandler(c, Safe<jetwayToggleSeen, 1>::call, 1, nullptr); g_jetwayWatching = true; }
    const double now = XPLMGetElapsedTime();
    const bool beacon = g_sim.ground.beacon;
    if (beaconWas && !beacon) g_beaconOffAt = now;
    beaconWas = beacon;
    if (g_redockAt >= 0 && now >= g_redockAt) { g_redockAt = -1; if (g_sim.ground.openSam) once("openSAM/dock_jwy"); }
}
void jetwayWatchStop() {
    if (g_jetwayWatching) if (XPLMCommandRef c = XPLMFindCommand("sim/ground_ops/jetway")) XPLMUnregisterCommandHandler(c, Safe<jetwayToggleSeen, 1>::call, 1, nullptr);
    g_jetwayWatching = false;
}
void toggleInt(XPLMDataRef ref) { if (ref) XPLMSetDatai(ref, XPLMGetDatai(ref) ? 0 : 1); }

// What was pressed on the Ground page.
// The slides' Auto: as ToLiss does it, armed once the beacon is on with every cabin door shut, disarmed parked with the beacon and
// engines off. Sends ToLiss's own arm / disarm commands, at most once every few seconds.
bool g_slidesAuto = false;
// Arm or Disarm pressed: held so (the aircraft's own arming or disarming undone at once): -1 disarmed, 1 armed (on the ground,
// with the doors shut), 0 none (Auto, or the aircraft's way). Checked every frame, straight from the slides' dataref, so a slide
// the aircraft arms is disarmed again before it is drawn (checked every few frames, it flickered).
int g_slidesHold = 0;
// XPTablet's cabin light Auto: the level follows the sun as the tablet's auto dim does, all the way down: 100 % with the sun up,
// 0 % once it is 18 degrees below the horizon (full night), in 10 % steps; written only when the step changes (a few times a dusk)
void cabinAutoStep() {
    const SimRefs& r = g_refs;
    if (!xpt::settings().cabinAuto || !g_sim.ground.toliss || (!r.cabinPerc && !r.cabinLevel)) return;
    static double lastAt = -100;
    if (XPLMGetElapsedTime() - lastAt < 2.0) return;
    lastAt = XPLMGetElapsedTime();
    static XPLMDataRef sun = XPLMFindDataRef("sim/graphics/scenery/sun_pitch_degrees");
    if (!sun) return;
    const float t = std::max(0.0f, std::min(1.0f, -XPLMGetDataf(sun) / 18.0f));
    const int pct = (int)std::lround((1.0f - t) * 10.0f) * 10;
    const int now = r.cabinPerc ? (int)std::lround(readNum(r.cabinPerc)) : -1;
    if (now == pct) return;
    if (r.cabinAuto && XPLMCanWriteDataRef(r.cabinAuto)) writeNum(r.cabinAuto, 0.0f);   // (ToLiss's own auto would fight it)
    if (r.cabinLevel && XPLMCanWriteDataRef(r.cabinLevel)) writeNum(r.cabinLevel, pct == 0 ? 0.0f : pct <= 50 ? 1.0f : 2.0f);
    if (r.cabinPerc && XPLMCanWriteDataRef(r.cabinPerc)) writeNum(r.cabinPerc, (float)pct);
}
void slidesHoldStep() {
    const SimRefs& r = g_refs;
    const xpt::GroundState& g = g_sim.ground;
    if (!g_slidesHold || !g.toliss || !r.slides) return;
    int sl[8] = {};
    float slf[8] = {};
    const int n = std::min(8, XPLMGetDatavi(r.slides, nullptr, 0, 0));
    if (n <= 0) return;
    if (XPLMGetDataRefTypes(r.slides) & xplmType_IntArray) XPLMGetDatavi(r.slides, sl, 0, n); else { XPLMGetDatavf(r.slides, slf, 0, n); for (int i = 0; i < n; ++i) sl[i] = slf[i] > 0.5f; }
    bool any = false, all = true;
    for (int i = 0; i < n; ++i) { any = any || sl[i]; all = all && sl[i]; }
    static double lastLog = -100, lastArm = -100;
    const double now = XPLMGetElapsedTime();
    if (g_slidesHold < 0 && any) {
        trigger("toliss_airbus/door_commands/disarm_slides");
        if (now - lastLog > 10) { lastLog = now; logMsg("slides: kept disarmed (the aircraft armed them)"); }
    } else if (g_slidesHold > 0 && !all && g.onGround && now - lastArm > 2.0) {
        bool shut = true;
        for (int i = 0; i < g.paxDoors && i < 8; ++i) if (g.paxDoor[i] != 0) shut = false;
        if (shut) { trigger("toliss_airbus/door_commands/arm_slides"); lastArm = now; if (now - lastLog > 10) { lastLog = now; logMsg("slides: kept armed on the ground"); } }
    }
}
void slidesAutoStep() {
    const xpt::GroundState& g = g_sim.ground;
    // Auto: ToLiss arms and disarms them on its own; XPTablet leaves them alone (it only holds them when Arm or Disarm is chosen)
    (void)g;
    return;
    if (g_slidesHold) return;
    if (!g_slidesAuto || !g.toliss || g.slides < 0) return;
    static double last = -10;
    const double now = XPLMGetElapsedTime();
    if (now - last < 4) return;
    bool doorsShut = true;
    for (int i = 0; i < g.paxDoors && i < 8; ++i) if (g.paxDoor[i] == 2) doorsShut = false;
    if (g.slides == 0 && g.beacon && doorsShut) { trigger("toliss_airbus/door_commands/arm_slides"); last = now; logMsg("slides: auto armed (beacon on, doors shut)"); }
    else if (g.slides == 1 && g.onGround && !g.beacon && !g.enginesRunning) { trigger("toliss_airbus/door_commands/disarm_slides"); last = now; logMsg("slides: auto disarmed (parked, beacon and engines off)"); }
}

void doGround(const xpt::Actions& act) {
    const SimRefs& r = g_refs;
    const xpt::GroundState& g = g_sim.ground;
    switch (act.ground) {
    case xpt::GA_JETWAY: once(g.openSam ? "openSAM/toggle_jwy" : "sim/ground_ops/jetway"); break;
    case xpt::GA_OPENSAM_UI: once("openSAM/ToggleUI"); break;   // openSAM's window: its Automatic / Manual jetway selection, and its jetway choice
    case xpt::GA_SAM_MODE:   // openSAM's remote control: Auto and Manual switched from here
        if (g.samApi && r.samMode && (g.samState == 5 || g.samState == 7)) logMsg("openSAM: jetway selection not changed while the jetways move (openSAM would reset them)");
        else if (g.samApi && r.samMode) { XPLMSetDatai(r.samMode, g.samAutoSelect ? 0 : 1); logMsg("openSAM: jetway selection set to %s", g.samAutoSelect ? "Manual" : "Auto"); }
        break;
    case xpt::GA_SAM_PICK:     // a door's jetway, chosen from its menu (Manual): to openSAM, and connected at once
    case xpt::GA_SAM_ONE: {    // Auto: that door only, with the jetway openSAM paired it with (Manual for the moment, then Auto again)
        // (the other doors: as they are, docked with their jetways or not; with one docked, openSAM sends it away first, then docks all)
        SimRefs& rr = g_refs;
        SamConnect& c = g_samConnect;
        const bool one = act.ground == xpt::GA_SAM_ONE;
        const int k = std::max(0, std::min(2, one ? act.groundIndex : act.groundIndex / 64));
        const int j = one ? g.samMap[k] : (act.groundIndex & 31) - 1;
        if (!g.samApi || j < 0) { if (one) logMsg("openSAM: %dL only: openSAM gave that door no jetway", k + 1); break; }
        if (!one) { for (int& p : rr.samPick) if (p == j) p = -1; rr.samPick[k] = j; }
        bool docked = false;
        for (int d = 0; d < 3; ++d) {
            const bool on = !one && d != k && g.jwDocked[d] && g.samMap[d] >= 0 && g.samMap[d] != j;
            c.map[d] = d == k ? j : on ? g.samMap[d] : -1;
            docked = docked || on || (one && g.jwDocked[d]);
        }
        c.on = true; c.both = false; c.tries = 0; c.restore = g.samAutoSelect ? 1 : -1; c.phase = g.samAutoSelect ? 30 : 0; c.since = c.phaseAt = XPLMGetElapsedTime();
        if (g_undockAt >= 0) g_undockAt = -1;
        if (docked || g.samState == 5 || g.samState == 6) { once("openSAM/undock_jwy"); c.phase = 10; }
        logMsg("openSAM: door %d's jetway %s: %s; connecting (door map %d %d %d%s)", k + 1, one ? "alone" : "chosen", j < (int)g.samJws.size() ? g.samJws[(size_t)j].c_str() : "?",
               c.map[0], c.map[1], c.map[2], c.phase == 10 ? ", the docked one sent away first" : "");
        break;
    }
    case xpt::GA_SAM_BOTH: {   // Both Doors (Manual): every door's jetway at once, openSAM pairing them (a docked one sent away first)
        SamConnect& c = g_samConnect;
        if (!g.samApi) break;
        bool docked = false;
        for (int d = 0; d < 3; ++d) docked = docked || g.jwDocked[d];
        for (int& m : c.map) m = -1;
        for (int& p : g_refs.samPick) p = -1;
        c.on = true; c.both = true; c.tries = 0; c.restore = g.samAutoSelect ? -1 : 0; c.phase = 0; c.since = c.phaseAt = XPLMGetElapsedTime();
        if (g_undockAt >= 0) g_undockAt = -1;
        if (docked || g.samState == 5 || g.samState == 6) { once("openSAM/undock_jwy"); c.phase = 10; }
        logMsg("openSAM: Both Doors: openSAM pairs the jetways%s", c.phase == 10 ? " (the docked one sent away first)" : "");
        break;
    }
    case xpt::GA_JETWAY_DOOR: {   // a door's Connect / Disconnect: that door only
        // openSAM or X-Plane's own jetways, whichever the stand has: openSAM's commands when it is installed (it also hands X-Plane's
        // own jetways to X-Plane), else X-Plane's. Neither takes a door: the stand's jetways move together. So they are called for the
        // first door connected and sent away with the last one disconnected; each door opens and closes on its own.
        SimRefs& rr = g_refs;
        const int k = std::max(0, std::min(2, act.groundIndex));
        bool before = false, after = false;
        for (bool w : rr.wantDoor) before = before || w;
        // openSAM chooses (auto select): its jetways dock and leave together, so either door's bubble connects (or disconnects) them all
        const bool tandem = g.openSam && (g.samAutoSelect || g.samApi) && g.jwReach > 1;   // (openSAM docks and sends away all its jetways together)
        rr.wantDoor[k] = tandem ? !before : !rr.wantDoor[k];
        if (tandem) {
            const int n = std::min(3, g.jwReach);
            for (int j = 0; j < n; ++j) if (rr.wantDoor[j] != rr.wantDoor[k]) { rr.wantDoor[j] = rr.wantDoor[k]; rr.jwPressT[j] = XPLMGetElapsedTime(); }
        }
        for (bool w : rr.wantDoor) after = after || w;
        rr.jwPressT[k] = XPLMGetElapsedTime();
        if (!before && after && g_undockAt >= 0) g_undockAt = -1;   // connected again before the jetway left: it stays
        else if (!before && after) {
            if (g.openSam) once("openSAM/dock_jwy"); else { once("sim/ground_ops/jetway"); rr.xpJetway = true; rr.xpJetwayT0 = XPLMGetElapsedTime(); }
        } else if (before && !after) {   // the last door: it closes now (followJetways), the jetways leave when it has shut
            if (g.toliss && rr.paxDoor) g_undockAt = XPLMGetElapsedTime() + 6.0; else undockNow();
        }
        logMsg("jetway: door %d %s (%s jetways)", k + 1, rr.wantDoor[k] ? "connected" : "disconnected", g.openSam ? "openSAM" : "X-Plane's");
        break;
    }
    case xpt::GA_JETWAY_SET: {   // the jetway menu's choice: these doors (a mask), the others not
        // openSAM docks every jetway it gave the stand's doors with dock_jwy (another plugin cannot pick one: its own window does);
        // the doors not chosen stay shut and show no jetway, so only the chosen door is used
        SimRefs& rr = g_refs;
        bool before = false, after = false;
        for (bool w : rr.wantDoor) before = before || w;
        for (int k = 0; k < 3; ++k) { const bool want = (act.groundIndex >> k) & 1; if (want != rr.wantDoor[k]) rr.jwPressT[k] = XPLMGetElapsedTime(); rr.wantDoor[k] = want; }
        for (bool w : rr.wantDoor) after = after || w;
        if (!before && after && g_undockAt >= 0) g_undockAt = -1;
        else if (!before && after) {
            if (g.openSam) once("openSAM/dock_jwy"); else { once("sim/ground_ops/jetway"); rr.xpJetway = true; rr.xpJetwayT0 = XPLMGetElapsedTime(); }
        } else if (before && !after) {
            if (g.toliss && rr.paxDoor) g_undockAt = XPLMGetElapsedTime() + 6.0; else undockNow();
        }
        logMsg("jetway: doors chosen 0x%x (%s jetways)", act.groundIndex, g.openSam ? "openSAM" : "X-Plane's");
        break;
    }
    case xpt::GA_SLIDES_ARM: g_slidesAuto = false; g_slidesHold = 1; if (g.toliss) trigger("toliss_airbus/door_commands/arm_slides"); break;
    case xpt::GA_SLIDES_DISARM: g_slidesAuto = false; g_slidesHold = -1; if (g.toliss) trigger("toliss_airbus/door_commands/disarm_slides"); break;
    case xpt::GA_SLIDES_AUTO: g_slidesAuto = true; g_slidesHold = 0; break;
    case xpt::GA_CABIN_READY:   // the cabin is secure: ToLiss's CABIN READY memo (as its flight attendant panel sends it)
        // pressed again: not ready (ToLiss has no command to take its memo back, so only the tablet's button goes back)
        if (g.toliss && g_refs.cabinReady) g_refs.cabinReady = false;
        else if (g.toliss) { once("AirbusFBW/CheckCabin"); g_refs.cabinReady = true; g_refs.cabinReadyGround = g.onGround; }
        break;
    case xpt::GA_CABIN_LIGHT: {   // the level, 0-100 % in steps of 10; ToLiss's 0 / 1 / 2 switch when there is no percentage
        const int pct = std::max(0, std::min(100, act.groundIndex));
        // the selector (off / dim / bright) moves with the level, and choosing a level leaves Auto
        bool wrote = false;
        if (r.cabinAuto && XPLMCanWriteDataRef(r.cabinAuto)) writeNum(r.cabinAuto, 0.0f);
        if (r.cabinLevel && XPLMCanWriteDataRef(r.cabinLevel)) { writeNum(r.cabinLevel, pct == 0 ? 0.0f : pct <= 50 ? 1.0f : 2.0f); wrote = true; }
        if (r.cabinPerc && XPLMCanWriteDataRef(r.cabinPerc)) { writeNum(r.cabinPerc, (float)pct); wrote = true; }
        if (!wrote) logMsg("cabin lights: no writable ToLiss dataref");
        break;
    }
    case xpt::GA_CABIN_AUTO:
        if (r.cabinAuto && XPLMCanWriteDataRef(r.cabinAuto)) writeNum(r.cabinAuto, readNum(r.cabinAuto) > 0.5f ? 0.0f : 1.0f);
        else logMsg("cabin lights: this aircraft has no cabin light auto setting");
        break;
    case xpt::GA_GPU: if (g.toliss && r.extPower) toggleInt(r.extPower); else once("sim/ground_ops/toggle_gpu_request"); break;
    case xpt::GA_CHOCKS: if (g.toliss) toggleInt(r.chocks); break;
    case xpt::GA_HP_AIR: if (g.toliss) toggleInt(r.hpAir); break;
    case xpt::GA_LP_AIR: if (g.toliss) toggleInt(r.lpAir); break;
    case xpt::GA_TRUCKS: once("sim/ground_ops/service_plane"); break;
    case xpt::GA_PUSH_LEFT: once("sim/ground_ops/pushback_left"); break;
    case xpt::GA_PUSH_STRAIGHT: once("sim/ground_ops/pushback_straight"); break;
    case xpt::GA_PUSH_RIGHT: once("sim/ground_ops/pushback_right"); break;
    case xpt::GA_PUSH_STOP: once("sim/ground_ops/pushback_stop"); break;
    case xpt::GA_BP_PLAN: once("BetterPushback/start_planner"); break;     // its planner: the route drawn on the ground, then Done
    case xpt::GA_BP_CONNECT: once("BetterPushback/connect_first"); break;  // the tug drives up and connects before the route is planned
    case xpt::GA_BP_START: once("BetterPushback/start"); break;
    case xpt::GA_BP_STOP: once("BetterPushback/stop"); break;
    case xpt::GA_BP_DISCONNECT: once("BetterPushback/disconnect"); break;   // the tow bar and headset off (hand signals from then on)
    case xpt::GA_BP_RECONNECT: once("BetterPushback/reconnect"); break;     // the tow back on, waiting
    case xpt::GA_BP_PAUSE: once("BetterPushback/pause_resume"); break;
    case xpt::GA_BP_ACK: once("BetterPushback/acknowledge_clear"); break;   // (1.16) the wing walker's clear signal seen: the operation complete      // (1.16) a controlled stop on the route, or on again
    case xpt::GA_BP_RELEASE: {   // (1.16) Start The Push: the nosewheel lifted, BetterPushback pushes once the parking brake is let off
        if (g_sim.toliss) {
            if (XPLMDataRef tl = XPLMFindDataRef("AirbusFBW/ParkBrake")) { if (XPLMCanWriteDataRef(tl)) { if (XPLMGetDataRefTypes(tl) & xplmType_Int) XPLMSetDatai(tl, 0); else XPLMSetDataf(tl, 0.0f); } }
        }
        if (XPLMDataRef pb = XPLMFindDataRef("sim/cockpit2/controls/parking_brake_ratio")) XPLMSetDataf(pb, 0.0f);
        break;
    }
    case xpt::GA_DOORS_CLOSE: if (g.toliss) trigger("toliss_airbus/door_commands/all_to_mode_close"); break;
    case xpt::GA_DOORS_AUTO: if (g.toliss) trigger("toliss_airbus/door_commands/all_to_mode_auto"); break;
    case xpt::GA_DEICE: if (g.toliss) trigger("toliss_airbus/iscsinterface/animatedDeice"); break;
    case xpt::GA_DEICE_QUICK: if (g.toliss) trigger("toliss_airbus/iscsinterface/quickDeice"); break;
    case xpt::GA_PAX_DOOR:
    case xpt::GA_CARGO_DOOR: {   // ToLiss door modes: 0 closed, 1 automatic, 2 open
        const bool pax = act.ground == xpt::GA_PAX_DOOR;
        const XPLMDataRef ref = pax ? r.paxDoor : r.cargoDoor;
        const int n = pax ? g.paxDoors : g.cargoDoors, i = act.groundIndex;
        if (!g.toliss || !ref || i < 0 || i >= n) break;
        int v = (pax ? g.paxDoor[i] : g.cargoDoor[i]) == 2 ? 0 : 2;
        XPLMSetDatavi(ref, &v, i, 1);
        logMsg("%s door %d: mode %d", pax ? "cabin" : "cargo", i, v);
        break;
    }
    default: break;
    }
}

// ---- Local Connect: the tablet in the sim, mirrored on phones and tablets on the home network. src/localserver.cpp serves the page
// and the connections; src/localmirror.cpp sends the tablet's picture as it changes; a device's touches are fed to the tablet here
// as the mouse's are. Off until switched on in Settings; it listens on the computer's home-network address only.
void ensureFrame();
#if defined(XPT_LOCAL_CONNECT)
bool g_localRunning = false;

// the few OpenGL functions the picture is taken with (the tablet drawn into a texture of its own, and read back)
struct GLMirror {
    void(XPT_GL* GenFramebuffers)(GLsizei, unsigned int*) = nullptr;
    void(XPT_GL* BindFramebuffer)(GLenum, unsigned int) = nullptr;
    void(XPT_GL* FramebufferTexture2D)(GLenum, GLenum, GLenum, unsigned int, GLint) = nullptr;
    GLenum(XPT_GL* CheckFramebufferStatus)(GLenum) = nullptr;
    void(XPT_GL* GetIntegerv)(GLenum, GLint*) = nullptr;
    void(XPT_GL* Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void(XPT_GL* ReadPixels)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
    void(XPT_GL* LoadIdentity)(void) = nullptr;
    void(XPT_GL* Ortho)(double, double, double, double, double, double) = nullptr;
    void(XPT_GL* Clear)(unsigned int) = nullptr;
    void(XPT_GL* ClearColor)(float, float, float, float) = nullptr;
    int state = 0;
} glm;
bool loadMirrorGl() {
    if (glm.state == 0) {
        bool ok = true;
        auto get = [&](auto& f, const char* n, const char* older) { f = (typename std::remove_reference<decltype(f)>::type)glExt(n, older); ok = ok && f != nullptr; };
        get(glm.GenFramebuffers, "glGenFramebuffers", "glGenFramebuffersEXT"); get(glm.BindFramebuffer, "glBindFramebuffer", "glBindFramebufferEXT");
        get(glm.FramebufferTexture2D, "glFramebufferTexture2D", "glFramebufferTexture2DEXT"); get(glm.CheckFramebufferStatus, "glCheckFramebufferStatus", "glCheckFramebufferStatusEXT");
        get(glm.GetIntegerv, "glGetIntegerv", nullptr); get(glm.Viewport, "glViewport", nullptr); get(glm.ReadPixels, "glReadPixels", nullptr);
        get(glm.LoadIdentity, "glLoadIdentity", nullptr); get(glm.Ortho, "glOrtho", nullptr); get(glm.Clear, "glClear", nullptr); get(glm.ClearColor, "glClearColor", nullptr);
        glm.state = ok ? 1 : -1;
        if (!ok) logMsg("local connect: this OpenGL cannot draw into a texture, so devices cannot be shown the tablet");
    }
    return glm.state == 1;
}

// The tablet's frame drawn into a texture of its own at the mirror's scale and read back (rows bottom to top, as OpenGL reads).
// Everything of X-Plane's that is touched is put back: the framebuffer bound, the viewport, the matrices, the scissor test.
int g_mirTex = 0, g_mirW = 0, g_mirH = 0;
unsigned int g_mirFbo = 0;
bool captureTablet(std::vector<unsigned char>& out, int& W, int& H) {
    if (!loadGl() || !loadMirrorGl() || g_mirrorScale <= 0) return false;
    constexpr GLenum kFramebuffer = 0x8D40, kColor0 = 0x8CE0, kComplete = 0x8CD5, kFramebufferBinding = 0x8CA6, kViewport = 0x0BA2, kProjection = 0x1701,
                     kScissorTest = 0x0C11, kPackAlignment = 0x0D05, kPackRowLength = 0x0D02, kColorBufferBit = 0x4000;
    W = ((int)std::lround(g_logW * g_mirrorScale) + 1) & ~1;
    H = ((int)std::lround(xpt::kLogicalH * g_mirrorScale) + 1) & ~1;
    if (!g_mirTex) XPLMGenerateTextureNumbers(&g_mirTex, 1);
    if (W != g_mirW || H != g_mirH) {
        XPLMBindTexture2d(g_mirTex, 0);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
        gl.TexImage2D(GL_TEXTURE_2D, 0, (GLint)GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        XPLMBindTexture2d(0, 0);
        g_mirW = W; g_mirH = H;
    }
    if (!g_mirFbo) glm.GenFramebuffers(1, &g_mirFbo);
    GLint wasFbo = 0, vp[4] = {0, 0, 0, 0};
    glm.GetIntegerv(kFramebufferBinding, &wasFbo);
    glm.GetIntegerv(kViewport, vp);
    const bool scissor = gl.IsEnabled(kScissorTest) != 0;
    glm.BindFramebuffer(kFramebuffer, g_mirFbo);
    glm.FramebufferTexture2D(kFramebuffer, kColor0, GL_TEXTURE_2D, (unsigned int)g_mirTex, 0);
    bool ok = glm.CheckFramebufferStatus(kFramebuffer) == kComplete;
    if (ok) {
        if (scissor) gl.Disable(kScissorTest);
        glm.Viewport(0, 0, W, H);
        gl.MatrixMode(kProjection); gl.PushMatrix(); glm.LoadIdentity(); glm.Ortho(0, W, 0, H, -1, 1);
        gl.MatrixMode(GL_MODELVIEW); gl.PushMatrix(); glm.LoadIdentity();
        glm.ClearColor(0, 0, 0, 1);
        glm.Clear(kColorBufferBit);
        drawBatches(g_batches, 0.0f, (float)H, g_mirrorScale, g_mirrorScale);   // (as it is drawn in the sim, at full brightness)
        drawEmbedded(0.0f, (float)H, g_mirrorScale, g_mirrorScale, 1.0f, 1.0f);    // and what WXPlane or XGSE draws on its page
        out.resize((size_t)W * H * 4);
        gl.PixelStorei(kPackRowLength, 0);
        gl.PixelStorei(kPackAlignment, 1);
        glm.ReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        gl.PixelStorei(kPackAlignment, 4);
        gl.MatrixMode(GL_MODELVIEW); gl.PopMatrix();
        gl.MatrixMode(kProjection); gl.PopMatrix();
        gl.MatrixMode(GL_MODELVIEW);
        if (scissor) gl.Enable(kScissorTest);
    } else {
        static bool told = false;
        if (!told) { told = true; logMsg("local connect: the texture for devices' picture could not be drawn into"); }
    }
    glm.BindFramebuffer(kFramebuffer, (unsigned int)wasFbo);
    glm.Viewport(vp[0], vp[1], vp[2], vp[3]);
    return ok;
}

// ---- the tablet's picture, kept: X-Plane draws its panel (and the window) every frame, often more than once a frame (its passes),
// while the tablet makes a new frame only 15 to 60 times a second. Drawn straight, each pass sent every triangle of the page again:
// a busy page (the Map at an airport, its satellite tiles) took 3 ms of every frame (2026-12-02, Plugin Admin). Drawn once into a
// texture of its own when the tablet has a new frame, each pass is then one textured rectangle. Its alpha is premultiplied (so
// see-through edges blend right), and the brightness is the rectangle's colour. Off in Settings, Performance; and by itself, with
// the straight drawing as before, where this OpenGL cannot draw into a texture.
int g_picTex = 0, g_picW = 0, g_picH = 0;
unsigned int g_picFbo = 0;
unsigned g_picGen = ~0u;
bool g_picBroken = false;
bool picturePrepare() {
    if (g_picBroken || !xpt::pictureCacheOn() || g_batches.empty()) return false;
    if (!loadGl() || !loadMirrorGl()) { g_picBroken = true; return false; }
    if (!g_blendSep) g_blendSep = (void(XPT_GL*)(GLenum, GLenum, GLenum, GLenum))glExt("glBlendFuncSeparate", "glBlendFuncSeparateEXT");
    if (!g_blendSep) { g_picBroken = true; logMsg("the tablet's picture is drawn straight (this OpenGL has no glBlendFuncSeparate)"); return false; }
    const float S = std::max(1.0f, std::min(3.0f, g_fontScale > 0 ? g_fontScale : 1.0f));   // (as fine as the letters are made)
    const int W = (int)std::ceil(g_logW * S), H = (int)std::ceil(xpt::kLogicalH * S);
    if (W < 8 || H < 8 || W > 4096 || H > 4096) return false;
    if (g_picGen == g_batchGen && W == g_picW && H == g_picH) return true;   // (the same frame: the picture as it is)
    constexpr GLenum kFramebuffer = 0x8D40, kColor0 = 0x8CE0, kComplete = 0x8CD5, kFramebufferBinding = 0x8CA6, kViewport = 0x0BA2, kProjection = 0x1701,
                     kScissorTest = 0x0C11, kColorBufferBit = 0x4000, kClampToEdge = 0x812F;
    if (!g_picTex) XPLMGenerateTextureNumbers(&g_picTex, 1);
    if (W != g_picW || H != g_picH) {
        XPLMBindTexture2d(g_picTex, 0);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)GL_LINEAR);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)kClampToEdge);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)kClampToEdge);
        gl.TexImage2D(GL_TEXTURE_2D, 0, (GLint)GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        XPLMBindTexture2d(0, 0);
        g_picW = W; g_picH = H;
    }
    if (!g_picFbo) glm.GenFramebuffers(1, &g_picFbo);
    GLint wasFbo = 0, vp[4] = {0, 0, 0, 0};
    glm.GetIntegerv(kFramebufferBinding, &wasFbo);
    glm.GetIntegerv(kViewport, vp);
    const bool scissor = gl.IsEnabled(kScissorTest) != 0;
    glm.BindFramebuffer(kFramebuffer, g_picFbo);
    glm.FramebufferTexture2D(kFramebuffer, kColor0, GL_TEXTURE_2D, (unsigned int)g_picTex, 0);
    const bool ok = glm.CheckFramebufferStatus(kFramebuffer) == kComplete;
    if (ok) {
        if (scissor) gl.Disable(kScissorTest);
        glm.Viewport(0, 0, W, H);
        gl.MatrixMode(kProjection); gl.PushMatrix(); glm.LoadIdentity(); glm.Ortho(0, W, 0, H, -1, 1);
        gl.MatrixMode(GL_MODELVIEW); gl.PushMatrix(); glm.LoadIdentity();
        glm.ClearColor(0, 0, 0, 0);
        glm.Clear(kColorBufferBit);
        g_premul = true;
        const auto perfP0 = std::chrono::steady_clock::now();
        drawBatches(g_batches, 0.0f, (float)H, S, S);
        g_perf.picMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - perfP0).count(); ++g_perf.pics;
        g_premul = false;
        gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        gl.MatrixMode(GL_MODELVIEW); gl.PopMatrix();
        gl.MatrixMode(kProjection); gl.PopMatrix();
        gl.MatrixMode(GL_MODELVIEW);
        if (scissor) gl.Enable(kScissorTest);
    }
    glm.BindFramebuffer(kFramebuffer, (unsigned int)wasFbo);
    glm.Viewport(vp[0], vp[1], vp[2], vp[3]);
    if (!ok) { g_picBroken = true; logMsg("the tablet's picture could not be drawn into a texture: it is drawn straight"); return false; }
    g_picGen = g_batchGen;
    return true;
}
// the kept picture with its top-left corner at (left, top), sx/sy screen units per layout unit (as drawBatches places the frame)
void drawPicture(float left, float top, float sx, float sy, float bright) {
    ++g_perf.shows;
    const float r = left + g_logW * sx, b = top - xpt::kLogicalH * sy;
    const float v[8] = {left, b, r, b, r, top, left, top};
    const float t[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    const float q[12] = {v[0], v[1], v[2], v[3], v[4], v[5], v[0], v[1], v[4], v[5], v[6], v[7]};
    const float qt[12] = {t[0], t[1], t[2], t[3], t[4], t[5], t[0], t[1], t[4], t[5], t[6], t[7]};
    XPLMSetGraphicsState(0, 1, 0, 0, 1, 0, 0);
    gl.BlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   // (premultiplied)
    const bool cull = gl.IsEnabled(GL_CULL_FACE) != 0;
    gl.Disable(GL_CULL_FACE);
    XPLMBindTexture2d(g_picTex, 0);
    gl.PushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    gl.EnableClientState(GL_VERTEX_ARRAY);
    gl.EnableClientState(GL_TEXTURE_COORD_ARRAY);
    gl.VertexPointer(2, GL_FLOAT, 0, q);
    gl.TexCoordPointer(2, GL_FLOAT, 0, qt);
    const float br = std::max(0.0f, std::min(1.0f, bright));
    gl.Color4f(br, br, br, 1.0f);   // (dimmed: its colours, not its see-through parts)
    gl.DrawArrays(GL_TRIANGLES, 0, 6);
    gl.PopClientAttrib();
    gl.Color4f(1, 1, 1, 1);
    gl.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    XPLMBindTexture2d(0, 0);
    if (cull) gl.Enable(GL_CULL_FACE);
}

// Each frame X-Plane draws (whether or not the tablet is on screen): with a device connected, the tablet's picture for it
int mirrorDraw(XPLMDrawingPhase, int, void*) {
    xpt::crashlog::In crashIn_("drawing the picture for Local Connect");
    if (!g_localRunning) return 1;
    const bool watched = xpt::localserver::clients() > 0;
    g_mirrorScale = watched ? 1.5f : 0.0f;
    const double now = XPLMGetElapsedTime();
    if (!watched || !xpt::mirror::wantsFrame(now, xpt::arcadeOnScreen())) return 1;   // (a game on screen: more pictures a second)
    if (!g_ctx || !loadGl()) return 1;
    ensureFrame();   // (made now if the tablet was not drawn this frame: its window closed, no cockpit tablet in view)
    // the picture is taken only when the tablet's frame is another one (what it draws, or a picture it draws with), when a device
    // waits for a whole picture, and twice a second regardless (WXPlane's page and the like change without telling)
    static std::uint64_t lastHash = 0;
    static unsigned lastTex = 0;
    static double lastAt = -100;
    std::uint64_t hsh = 1469598103934665603ull;
    for (const xpt::Batch& b : g_batches) {
        hsh = (hsh ^ (std::uint64_t)(intptr_t)b.tex) * 1099511628211ull;
        for (int part = 0; part < 2; ++part) {   // (its corners, then its triangles)
            const unsigned char* p = part ? (const unsigned char*)b.i.data() : (const unsigned char*)b.v.data();
            const size_t n = part ? b.i.size() * sizeof(unsigned) : b.v.size() * sizeof(ImDrawVert);
            size_t i = 0;
            for (; i + 8 <= n; i += 8) { std::uint64_t w; std::memcpy(&w, p + i, 8); hsh = (hsh ^ w) * 1099511628211ull; }
            for (; i < n; ++i) hsh = (hsh ^ p[i]) * 1099511628211ull;
        }
    }
    if (hsh == lastHash && g_texChanges == lastTex && now - lastAt < 0.5 && !xpt::localserver::wantKey()) return 1;
    lastHash = hsh; lastTex = g_texChanges; lastAt = now;
    std::vector<unsigned char> px;
    int w = 0, h = 0;
    if (captureTablet(px, w, h)) xpt::mirror::submit(std::move(px), w, h, true);
    return 1;
}

// a device's touches, scrolls and keys: to the tablet, as the sim's mouse and keyboard reach it
void remoteInput() {
    ImGuiIO& io = ImGui::GetIO();
    xpt::mirror::Input in;
    const double now = XPLMGetElapsedTime();
    for (int n = 0; n < 64 && xpt::mirror::nextInput(in); ++n) {
        const float x = in.x * g_logW, y = in.y * xpt::kLogicalH;
        switch (in.kind) {
        // (through the tablet's own stepping of the pointer: where it is first, the press on the next frame, the release on another)
        case xpt::mirror::Input::MOVE: xpt::queuePointer(x, y, -1); g_remotePointerUntil = now + 0.6; break;
        case xpt::mirror::Input::DOWN: xpt::setTouchInput(in.touch); xpt::queuePointer(x, y, 1); g_remotePointerUntil = now + 600; g_lastDeviceDown = now; break;   // (until it lifts)
        case xpt::mirror::Input::UP: xpt::queuePointer(x, y, 0); g_remotePointerUntil = now + (in.touch ? 0.3 : 0.6); break;
        case xpt::mirror::Input::CANCEL: xpt::queuePointer(-1000, -1000, 0); g_remotePointerUntil = now + 0.2; break;
        case xpt::mirror::Input::WHEEL: io.AddMouseWheelEvent(0, (float)in.code); break;
        // keys: into the tablet's own text box, or into a web page's field (as the computer's keyboard reaches it)
        case xpt::mirror::Input::KEY:
            if (xpt::tabletTyping()) xpt::tabletKey(in.code, false);
            else if (xpt::webTyping() && g_webShown && xpt::browser::started()) { xpt::browser::push(xptb::CMD_KEY, 0, 0, in.code, 1); xpt::browser::push(xptb::CMD_KEY, 0, 0, in.code, 0); if (in.code == 13) xpt::browser::push(xptb::CMD_CHAR, 0, 0, 13); }
            break;
        case xpt::mirror::Input::CHAR:
            if (xpt::tabletTyping()) xpt::tabletKey(in.code, true);
            else if (xpt::webTyping() && g_webShown && xpt::browser::started()) xpt::browser::push(xptb::CMD_CHAR, 0, 0, in.code);
            break;
        case xpt::mirror::Input::GAME_KEY: if (xpt::currentApp() == xpt::APP_GAMES && !xpt::tabletTyping()) xpt::gameKeyEvent(in.code, in.down); break;
        }
    }
    if (xpt::localserver::clients() == 0 && g_remotePointerUntil > now + 1) {   // the device left with its finger down: let go
        xpt::queuePointer(-1000, -1000, 0);
        g_remotePointerUntil = now;
    }
}
#else
bool picturePrepare() { return false; }   // (no Local Connect build: its few OpenGL functions are not looked up; drawn straight)
void drawPicture(float, float, float, float, float) {}
#endif

void localConnectStep() {
    xpt::LocalConnectState& L = g_sim.local;
#if defined(XPT_LOCAL_CONNECT)
    // who works the tablet now: a device (its keyboard choice), or the sim's mouse; and whether the device should raise its keyboard
    xpt::setDeviceInput(g_localRunning && xpt::localserver::clients() > 0 && g_lastDeviceDown > g_lastSimDown);
    if (g_localRunning) { xpt::mirror::setDeviceTyping(xpt::deviceKeysWanted()); xpt::mirror::setRate(xpt::localRefreshRate()); }
    if (g_localRunning) {   // the tablet's theme, for the page's own screens
        static float themeAt = -100; static std::string themeWas;
        if (every(themeAt, 2.0f)) { std::string t = xpt::localThemeJson(); if (t != themeWas) { themeWas = t; xpt::localserver::setTheme(t); } }
    }
    static std::string servedIp;
    static double lookedAt = -100;
    const double now = XPLMGetElapsedTime();
    auto halt = [&]() { if (g_localRunning) { xpt::mirror::stop(); xpt::localserver::stop(); g_localRunning = false; } g_mirrorScale = 0; };
    if (!xpt::settings().localConnect) {
        if (g_localRunning) { halt(); servedIp.clear(); logMsg("local connect: off"); }
        L = xpt::LocalConnectState();   // (status 0: off; the page shows its switch)
        lookedAt = -100;
        return;
    }
    if (now - lookedAt > 10) {   // (the network can change: looked at again every 10 s)
        lookedAt = now;
        std::string ip = xpt::localIPv4();
        if (!xpt::isPrivateIPv4(ip)) ip.clear();   // (never on an address the internet can reach)
        if (ip != servedIp) {
            halt();
            servedIp = ip;
            if (!ip.empty()) {
                char sys[2048] = "";
                XPLMGetSystemPath(sys);
                xpt::localserver::Config c;
                c.bindIp = ip; c.port = 8443;
                c.dataDir = std::string(sys) + "Output/XPTablet/localconnect";
                for (const char* piece : xpt::kLocalPage) c.page += piece;
                for (auto [mark, png] : { std::pair{std::string("%XPT_ICON%"), xpt::kLocalIconPng}, std::pair{std::string("%XPT_LOGO%"), xpt::kLocalLogoPng} })
                    for (std::size_t at; (at = c.page.find(mark)) != std::string::npos;) c.page.replace(at, mark.size(), png);
                c.wireVersion = xpt::mirror::kPageVersion;
                xpt::localserver::start(c);
                xpt::mirror::start();
                g_localRunning = true;
                logMsg(("local connect: starting on " + ip).c_str());
            }
        }
    }
    if (!g_localRunning) { L = xpt::LocalConnectState(); L.status = 2; return; }   // (on, but no home network: the page says "No network found")
    const xpt::localserver::Status st = xpt::localserver::status();
    L.status = st.state == 0 ? 1 : st.state;
    L.address = st.address; L.error = st.error; L.pairCode = st.pairCode; L.pairName = st.pairName;
    L.devices.clear();
    const std::time_t today = std::time(nullptr);
    std::tm tn{};
#if IBM
    localtime_s(&tn, &today);
#else
    localtime_r(&today, &tn);
#endif
    for (const xpt::localserver::Device& d : st.devices) {
        xpt::LocalDevice o;
        o.name = d.name; o.kind = d.kind; o.connected = d.connected; o.batteryPct = d.batteryPct; o.charging = d.charging;
        if (d.lastSeen > 0) {   // "Today 14:32", "12 Nov"
            const std::time_t t = (std::time_t)d.lastSeen;
            std::tm tm{};
#if IBM
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            char buf[32];
            if (tm.tm_year == tn.tm_year && tm.tm_yday == tn.tm_yday) std::strftime(buf, sizeof buf, "Today %H:%M", &tm);
            else std::strftime(buf, sizeof buf, "%d %b", &tm);
            o.lastSeen = buf;
        }
        L.devices.push_back(o);
    }
    if (st.state == 2) remoteInput();
#else
    L.status = -2;   // (built without Local Connect: Settings leaves its page out)
#endif
}

// ---- the landing recorder: every sim frame (so the touchdown is the sim's own, whatever the tablet's frame rate) ----------------------
// The approach is kept from about 3000 ft above the ground, a sample every 0.2 s; a climb of 400 ft from below 1000 ft is a go-around
// (the approach starts again). The touchdown is the frame the gear first takes weight: the sink rate of the frame before it (before
// the gear's compression eats it), the attitude, speeds and place; then the G for 2 s (and after each re-touch), and the bounces (off
// the ground again over 0.3 s) for 10 s. Then it is handed to the tablet (g_sim.landing, a new seq) to be judged. Not in a replay.
struct LandRec {
    int state = 0;                 // 0 on the ground, 1 airborne, 2 just landed (G, bounces)
    float airSince = -1, lastSample = -1, tdT = -1, offSince = -1, lastTouch = -1, prevVs = 0, lowFt = 1e9f, highFt = 0, sinkT = -1, gndSince = -1;
    bool bounceCounted = false;
    double lastLat = 0, lastLon = 0; float lastAgl = 0, lastT = -1;
    xpt::LandingCapture cap;
} g_land;
void landingStep() {
    static XPLMDataRef rAgl = XPLMFindDataRef("sim/flightmodel/position/y_agl"), rVy = XPLMFindDataRef("sim/flightmodel/position/local_vy"),
        rElev = XPLMFindDataRef("sim/flightmodel/position/elevation"), rIas = XPLMFindDataRef("sim/flightmodel/position/indicated_airspeed"),
        rGs = XPLMFindDataRef("sim/flightmodel/position/groundspeed"), rTheta = XPLMFindDataRef("sim/flightmodel/position/theta"),
        rPhi = XPLMFindDataRef("sim/flightmodel/position/phi"), rPsi = XPLMFindDataRef("sim/flightmodel/position/psi"),
        rPath = XPLMFindDataRef("sim/flightmodel/position/hpath"), rLat = XPLMFindDataRef("sim/flightmodel/position/latitude"),
        rLon = XPLMFindDataRef("sim/flightmodel/position/longitude"), rGear = XPLMFindDataRef("sim/flightmodel/forces/fnrml_gear"),
        rG = XPLMFindDataRef("sim/flightmodel2/misc/gforce_normal"), rGearDown = XPLMFindDataRef("sim/flightmodel2/gear/deploy_ratio"),
        rFlaps = XPLMFindDataRef("sim/flightmodel2/controls/flap_handle_deploy_ratio"), rReplay = XPLMFindDataRef("sim/time/is_in_replay");
    if (!rAgl || !rVy || !rGear || !rLat || !rLon || !rElev) return;
    if (rReplay && XPLMGetDatai(rReplay)) return;
    LandRec& L = g_land;
    const float t = XPLMGetElapsedTime();
    const float aglFt = XPLMGetDataf(rAgl) * 3.28084f, vs = XPLMGetDataf(rVy) * 196.85f;
    const bool onGnd = XPLMGetDataf(rGear) > 1.0f;
    {   // moved by X-Plane (a new flight, a new position, the map's drag): what was being recorded is not a landing; start over
        const double la = XPLMGetDatad(rLat), lo = XPLMGetDatad(rLon);
        if (L.lastT >= 0) {
            const double dy = (la - L.lastLat) * 111320.0, dx = (lo - L.lastLon) * 111320.0 * std::cos(la * 3.14159265 / 180.0);
            const float dt = std::max(0.001f, t - L.lastT);
            if (std::sqrt(dx * dx + dy * dy) > 600.0 * dt + 200.0 || std::fabs(aglFt - L.lastAgl) > 400.0f * dt + 150.0f || t - L.lastT > 5.0f) {
                L = LandRec();
                logMsg("landing recorder: the aircraft was moved (or the sim paused long): starting over");
            }
        }
        L.lastLat = la; L.lastLon = lo; L.lastAgl = aglFt; L.lastT = t;
    }
    auto sample = [&]() {
        xpt::ApproachSample s;
        s.aglFt = aglFt; s.mslFt = (float)(XPLMGetDatad(rElev) * 3.28084); s.vs = vs;
        s.ias = rIas ? XPLMGetDataf(rIas) : 0; s.gs = rGs ? XPLMGetDataf(rGs) * 1.94384f : 0;
        s.pitch = rTheta ? XPLMGetDataf(rTheta) : 0; s.bank = rPhi ? XPLMGetDataf(rPhi) : 0;
        s.hdg = rPsi ? XPLMGetDataf(rPsi) : 0; s.trk = rPath ? XPLMGetDataf(rPath) : s.hdg;
        if (rGearDown) { float d = 1; XPLMGetDatavf(rGearDown, &d, 0, 1); s.gear = d; } else s.gear = 1;
        s.flaps = rFlaps ? XPLMGetDataf(rFlaps) : 0;
        s.lat = XPLMGetDatad(rLat); s.lon = XPLMGetDatad(rLon);
        return s;
    };
    auto publish = [&]() {
        L.cap.seq = g_sim.landing.seq + 1;
        g_sim.landing = L.cap;
        logMsg("landing recorded: %.0f fpm, %.2f G, %d bounce(s), %zu approach samples", L.cap.vsFpm, L.cap.gMax, L.cap.bounces, L.cap.app.size());
    };
    if (L.state == 0) {
        if (!onGnd && aglFt > 5) { if (L.airSince < 0) L.airSince = t; if (t - L.airSince > 1.0f) { L.state = 1; L.cap = xpt::LandingCapture(); L.lowFt = 1e9f; L.highFt = aglFt; L.lastSample = -1; L.sinkT = -1; L.gndSince = -1; } }
        else L.airSince = -1;
    } else if (L.state == 1) {
        if (aglFt > 3500) { L.cap.app.clear(); L.lowFt = 1e9f; }
        else if (aglFt < 3000 && t - L.lastSample >= 0.2f) {
            L.lastSample = t;
            L.cap.app.push_back(sample());
            if (L.cap.app.size() > 1500) L.cap.app.erase(L.cap.app.begin(), L.cap.app.begin() + 300);   // (5 minutes kept at most)
        }
        L.lowFt = std::min(L.lowFt, aglFt);
        L.highFt = std::max(L.highFt, aglFt);
        if (vs < -60.0f) L.sinkT = t;   // (the last moment it was coming down)
        if (L.lowFt < 1000 && aglFt > L.lowFt + 400) { ++L.cap.goArounds; L.cap.app.clear(); L.lowFt = aglFt; }   // a go-around: the approach again
        // a touchdown is one after a flight: 20 s or more in the air, above 100 ft at some point, and sinking in the last 3 s. Anything
        // else is the take-off's own (a wheel brushing the runway after lift-off, the struts unloading, a hop): never a landing, so
        // the rotation's or the lift-off's G is never logged as one. On the ground 3 s that way: the take-off was abandoned.
        const bool flown = t - L.airSince >= 20.0f && L.highFt >= 100.0f && L.sinkT >= 0 && t - L.sinkT <= 3.0f;
        if (onGnd && !flown) {
            if (L.gndSince < 0) L.gndSince = t;
            if (t - L.gndSince > 3.0f) { L.state = 0; L.airSince = -1; }
        } else if (!onGnd) L.gndSince = -1;
        if (onGnd && flown) {   // the touchdown
            xpt::ApproachSample s = sample();
            L.cap.app.push_back(s);
            L.cap.vsFpm = std::min(L.prevVs, vs); L.cap.pitch = s.pitch; L.cap.bank = s.bank; L.cap.hdg = s.hdg; L.cap.trk = s.trk;
            L.cap.ias = s.ias; L.cap.gs = s.gs; L.cap.lat = s.lat; L.cap.lon = s.lon; L.cap.fieldFt = s.mslFt - aglFt;
            L.cap.gMax = rG ? XPLMGetDataf(rG) : 1; L.cap.bounces = 0;
            {   // the type and its weight: which limits the landing is judged by
                static XPLMDataRef rMtow = XPLMFindDataRef("sim/aircraft/weight/acf_m_max");
                L.cap.icao = g_sim.acfIcao; L.cap.mtowKg = rMtow ? XPLMGetDataf(rMtow) : 0;
            }
            L.state = 2; L.tdT = L.lastTouch = t; L.offSince = -1; L.bounceCounted = false;
        }
    } else if (L.state == 2) {
        // the G: the touchdown's (and a bounce's re-touch), only while the wheels carry weight in the 2 s after it; never once off
        // the ground again, where a rotation (a touch and go, a go-around from the flare) would read as the landing's
        if (rG && onGnd && t - L.lastTouch < 2.0f) L.cap.gMax = std::max(L.cap.gMax, XPLMGetDataf(rG));
        if (!onGnd) {
            if (L.offSince < 0) L.offSince = t;
            if (t - L.offSince > 5.0f && aglFt > 50) {   // a touch and go (or a go-around after touching): this landing is done; flying again
                publish(); L.state = 1; L.airSince = t - 5.0f; L.cap = xpt::LandingCapture(); L.lowFt = aglFt; L.highFt = aglFt; L.sinkT = -1; L.gndSince = -1;
            }
        } else {
            if (L.offSince >= 0 && t - L.offSince > 0.3f) { ++L.cap.bounces; L.lastTouch = t; }   // (back down after a bounce: counted now, its G too)
            L.offSince = -1; L.bounceCounted = false;
            if (t - L.tdT > (L.cap.bounces ? 10.0f : 4.0f)) { publish(); L.state = 0; L.airSince = -1; }
        }
    }
    L.prevVs = vs;
}

float flightLoop(float dt, float, int, void*) {
    xpt::crashlog::In crashIn_("the flight loop");
    backspaceStep();   // (Backspace held: deleting on)
    // XGSE (installed and enabled) works the jetways and the doors that follow them (xgse_embed.h): the tablet's own jetway automation
    // stands down then, so the two never both press openSAM's controls. The cabin's lights and slides stay the tablet's (its Cabin app).
    const bool xgseOn = g_sim.xgse;
    xpt::crashlog::here("the flight loop: jetwayWatchStep");
    if (!xgseOn) jetwayWatchStep();   // (openSAM's beacon-off press undoing the tablet's docking)
    if (!xgseOn) samConnectStep();    // (the doors' jetways chosen on the tablet, on their way to openSAM)
    xpt::crashlog::here("the flight loop: tabletPagesWatchStep");
    tabletPagesWatchStep();   // (an aircraft's own tablet pages: how it switches them, in the log)
    {   // a thread stopped on an exception (caught): told in the log, from here (the main thread)
        const std::string f = xpt::crashlog::takeFailures();
        size_t s = 0;
        while (s < f.size()) { size_t e = f.find('\n', s); if (e == std::string::npos) e = f.size(); if (e > s) logMsg("%s", f.substr(s, e - s).c_str()); s = e + 1; }
    }
    xpt::crashlog::here("the flight loop: the landing recorder");
    landingStep();
    xpt::crashlog::here("the flight loop: findSimRefs");
    findSimRefs();
    surfaceMetarStep();
    if ((XPLMGetCycleNumber() & 7) == 0) { readSimState(); g_sim.ground.slidesAuto = g_slidesAuto; if (!xgseOn) followJetways(); slidesAutoStep(); readMapState(); }
    xpt::crashlog::here("the flight loop: slidesHoldStep");
    slidesHoldStep();
    xpt::crashlog::here("the flight loop: cabinAutoStep");
    cabinAutoStep();
    xpt::crashlog::here("the flight loop: jetwayUndockStep");
    if (!xgseOn) jetwayUndockStep();
    {   // the METAR search's answer: X-Plane's here (its last download, asked in the flight loop as X-Plane wants), NOAA's from the worker
        if (!g_xpMetarWant.empty()) {
            XPLMFixedString150_t buf;
            std::memset(&buf, 0, sizeof buf);
            if (const XpMetarFn fn = xpMetarFn()) fn(g_xpMetarWant.c_str(), &buf);
            std::string raw(buf.buffer, strnlen(buf.buffer, sizeof buf.buffer));
            while (!raw.empty() && (raw.back() == '\n' || raw.back() == '\r' || raw.back() == ' ')) raw.pop_back();
            if (raw.compare(0, 6, "METAR ") == 0) raw.erase(0, 6);
            if (raw.compare(0, 6, "SPECI ") == 0) raw.erase(0, 6);
            if (g_sim.metar.icao == g_xpMetarWant) {
                g_sim.metar.busy = false;
                if (!raw.empty()) g_sim.metar.raw = raw;
                else g_sim.metar.error = "X-Plane has no METAR for " + g_xpMetarWant + ". It has them with real weather on, for airports that report one. Choose NOAA to look it up online.";
            }
            g_xpMetarWant.clear();
        } else {
            xpt::MetarAnswer a;
            if (xpt::metarPoll(a)) {
                if (!g_surf.noaaWant.empty() && a.icao == g_surf.noaaWant) { surfaceTake(a.icao, a.raw); g_surf.noaaWant.clear(); }   // (the surface's)
                if (g_sim.metar.source == "NOAA" && a.icao == g_sim.metar.icao) { g_sim.metar.busy = false; g_sim.metar.raw = a.raw; g_sim.metar.error = a.error; }
            }
            else if (g_sim.metar.source == "NOAA") g_sim.metar.busy = xpt::metarBusy();
        }
    }
    if (g_pendingGround.ground != xpt::GA_NONE) { doGround(g_pendingGround); g_pendingGround = xpt::Actions(); readSimState(); }
    // The battery: fed while any of the aircraft's buses is live (full in about 1.5 h), otherwise it runs down (about 6 h).
    bool fed = false;
    if (g_drBus) {
        float v[6] = {0, 0, 0, 0, 0, 0};
        const int n = XPLMGetDatavf(g_drBus, v, 0, 6);
        for (int i = 0; i < n; ++i) fed = fed || v[i] > 10.0f;
    }
    const float sec = std::max(0.0f, std::min(1.0f, dt));
    g_battery = std::max(0.0f, std::min(100.0f, g_battery + sec * (fed ? 100.0f / 5400.0f : -100.0f / 21600.0f)));
    g_sim.batteryPct = (int)std::lround(g_battery);
    g_sim.charging = fed;
    xpt::crashlog::here("the flight loop: localConnectStep");
    localConnectStep();
    if (xpt::takeSettingsChanged()) saveSettings();
    rememberWindow();
    browserIdleStep();
    saveSettingsIfChanged(sec);
    xpt::crashlog::here("the flight loop: chimeStep");
    chimeStep();
    xpt::crashlog::here("the flight loop: updateNotify");
    updateNotify();
    if (xpt::takeNotesChanged()) saveNotes();
    if (xpt::takeLogbookChanged()) saveLogbook();
    if (g_drZulu) g_sim.zuluSec = (int)XPLMGetDataf(g_drZulu);
    { static XPLMDataRef fu = XPLMFindDataRef("sim/flightmodel/weight/m_fuel_total"); g_sim.fuelKg = fu ? XPLMGetDataf(fu) : -1.0f; }
    { static XPLMDataRef fr = XPLMFindDataRef("sim/time/framerate_period"); if (fr) { const float per = XPLMGetDataf(fr); g_sim.fps = per > 0 ? 1.0f / per : 0.0f; } }
    if (g_drIcao) {
        char icao[41] = "";
        const int n = XPLMGetDatab(g_drIcao, icao, 0, 40);
        icao[std::max(0, std::min(40, n))] = 0;
        if (g_sim.acfIcao != icao) { g_sim.acfIcao = icao; loadChecklist(); }
    }
    if ((XPLMGetCycleNumber() & 127) == 0) g_sim.toliss = isToLissAircraft();   // its plugin loads after the aircraft does
    if ((XPLMGetCycleNumber() & 63) == 0) {   // the engines: their kind (the checklists follow it), and ToLiss's engine choice changed in its menu
        static XPLMDataRef en = XPLMFindDataRef("sim/aircraft/prop/acf_en_type");
        int t = -1;
        if (en) XPLMGetDatavi(en, &t, 0, 1);
        g_sim.engineType = t;
        static int lastToLissEng = -100;
        int k = -1;
        if (XPLMDataRef r = XPLMFindDataRef("AirbusFBW/EngineTypeIndex")) k = (XPLMGetDataRefTypes(r) & xplmType_Int) ? XPLMGetDatai(r) : (int)XPLMGetDataf(r);
        if (k != lastToLissEng) { const bool first = lastToLissEng == -100; lastToLissEng = k; if (!first) loadChecklist(); }
    }
    if ((XPLMGetCycleNumber() & 255) == 0) {   // they may load after us
        g_sim.wxPlane = XPLMFindPluginBySignature(kWxPlaneSignature) != XPLM_NO_PLUGIN_ID;
    { const XPLMPluginID xg = XPLMFindPluginBySignature(kXgseSignature); g_sim.xgse = xg != XPLM_NO_PLUGIN_ID && XPLMIsPluginEnabled(xg); }
        const XPLMPluginID xg = XPLMFindPluginBySignature(kXgseSignature);
        const bool on = xg != XPLM_NO_PLUGIN_ID && XPLMIsPluginEnabled(xg);
        if (on != g_sim.xgse) {
            g_sim.xgse = on; g_sim.xgseEmbed = 0;
            logMsg(on ? "XGSE is running: the GSE page is XGSE's, and XGSE works the jetways" : "XGSE is not running: the GSE page is the tablet's own");
            if (on) jetwayWatchStop();
        }
    }
    xpt::crashlog::here("the flight loop: the VR trigger on the tablet");
    {   // this aircraft's tablet left to it, or not (the setting can change on the tablet, in the menu)
        char file[512] = "", path[2048] = "";
        XPLMGetNthAircraftModel(0, file, path);
        g_sim.acfFile = file;
        const bool off = xpt::cockpitTabletOff(g_sim.acfFile);
        if (off != g_cockpitOff) {
            g_cockpitOff = off;
            logMsg("%s: XPTablet %s this aircraft's own tablet", file, off ? "leaves" : "is shown on");
            if (off && g_captureDown) { g_captureDown = false; xpt::queuePointer(-1000, -1000, 0); }
        }
        if (g_menu && g_menuCockpit >= 0) XPLMCheckMenuItem(g_menu, g_menuCockpit, g_panelWidth <= 0 ? xplm_Menu_NoCheck : off ? xplm_Menu_Unchecked : xplm_Menu_Checked);
    }
    vrTriggerStep();
    xpt::crashlog::here("the flight loop: updateCaptureWindow");
    updateCaptureWindow();
    return -1.0f;   // every frame
}

} // namespace

PLUGIN_API int XPluginStart(char* outName, char* outSig, char* outDesc) {
    std::strcpy(outName, "XPTablet");
    // With AviTab not installed, XPTablet answers to AviTab's plugin signature too: some aircraft look for AviTab by it and, not
    // finding it, never switch it off for their own tablet pages (the Aerobask DA42: its other tabs could not be reached, 2026-11-26;
    // it never touches avitab/panel_enabled without it). AviTab loads before us (plugin folders load in name order); its folder
    // is looked for too, in case. Other plugins tell XPTablet by its xptablet/ datarefs (WXPlane does).
    {
        const bool aviTabThere = XPLMFindPluginBySignature(kAviTabSignature) != XPLM_NO_PLUGIN_ID || XPLMFindDataRef("avitab/panel_enabled") != nullptr;
        bool aviTabFolder = false;
        {
            char sys[2048] = "";
            XPLMGetSystemPath(sys);
            std::error_code ec;
            for (const char* name : {"AviTab", "avitab", "Avitab", "AVITAB"})
                aviTabFolder = aviTabFolder || std::filesystem::exists(std::filesystem::u8path(std::string(sys) + "Resources/plugins/" + name), ec);
        }
        g_tookAviTabSig = !aviTabThere && !aviTabFolder;
        std::strcpy(outSig, g_tookAviTabSig ? kAviTabSignature : "com.alpineaviation.xptablet");
    }
    std::strcpy(outDesc, "XPTablet " XPT_VERSION " by Alpine Aviation - the cockpit tablet");
    XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);
    {   // a crash's record (Windows): written as it happens; the last session's, if any, put in the log now
        char sys[2048] = "";
        XPLMGetSystemPath(sys);
        const std::string dir = std::string(sys) + "Output/XPTablet/";
        makeDirs(dir);
        const std::string last = xpt::crashlog::takeLast(dir);
        if (!last.empty()) {
            logMsg("a crash was recorded in the last session (also in Output/XPTablet/crash-last.txt):");
            std::string line;
            for (size_t i = 0, n = 0; i <= last.size() && n < 400; ++i) {
                if (i == last.size() || last[i] == '\n') { while (!line.empty() && line.back() == '\r') line.pop_back(); if (!line.empty()) { logMsg("  %s", line.c_str()); ++n; } line.clear(); }
                else line += last[i];
            }
        }
        xpt::crashlog::install(dir);
        xpt::g_threadFailed = [](const char* name, const char* what) { xpt::crashlog::threadFailed(name, what); };
    }

    g_drClickX = XPLMFindDataRef("sim/graphics/view/click_3d_x_pixels");
    g_drClickY = XPLMFindDataRef("sim/graphics/view/click_3d_y_pixels");
    g_drZulu = XPLMFindDataRef("sim/time/zulu_time_sec");
    g_drIcao = XPLMFindDataRef("sim/aircraft/view/acf_ICAO");
    g_drVr = XPLMFindDataRef("sim/graphics/VR/enabled");
    g_drUiScale = XPLMFindDataRef("sim/graphics/misc/user_interface_scale");
    g_drBus = XPLMFindDataRef("sim/cockpit2/electrical/bus_volts");

    // AviTab's interface is taken over only when AviTab itself is not there (it loads before us: plugin folders load in name order)
    {   // (ourselves, under AviTab's signature, not counted)
        const XPLMPluginID av = XPLMFindPluginBySignature(kAviTabSignature);
        g_aviTabRunning = (av != XPLM_NO_PLUGIN_ID && av != XPLMGetMyID()) || XPLMFindDataRef("avitab/panel_enabled") != nullptr;
    }
    g_ownsAviTab = !g_aviTabRunning;
    registerDatarefs("xptablet");
    registerCommands("XPTablet");
    if (g_ownsAviTab) {
        registerDatarefs("avitab");
        registerCommands("AviTab");
        logMsg(XPT_VERSION "%s%s: AviTab is not installed, XPTablet takes the cockpit tablet%s", *XPT_COMMIT ? " build " : "", XPT_COMMIT, g_tookAviTabSig ? " (and answers to AviTab's plugin signature, for aircraft that look for it)" : "");
    } else {
        logMsg(XPT_VERSION "%s%s: AviTab is installed and keeps the cockpit tablet. XPTablet runs in its window only; remove AviTab to replace it.", *XPT_COMMIT ? " build " : "", XPT_COMMIT);
    }

    g_ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_ctx);
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().LogFilename = nullptr;
    // ImGui's developer warnings (conflicting IDs, recovered errors) never pop up over the cockpit: the tests and the emulator
    // look for them instead (tests/ui_shot.cpp, emulator/web/web.cpp)
    ImGui::GetIO().ConfigDebugHighlightIdConflicts = false;
    ImGui::GetIO().ConfigErrorRecoveryEnableTooltip = false;
    ImGui::GetIO().ConfigErrorRecoveryEnableAssert = false;   // (a page closed after a caught error: its stacks are put back quietly)
    xpt::applyStyle();
    loadSettings();
    loadNotes();
    loadLogbook();
    loadShapesFile();

    // in the Plugins menu: XPTablet, with the window's show / hide, and XPTablet on this aircraft's own tablet (ticked) or not: an
    // aircraft with tablet pages of its own can have them back, even when XPTablet covers them and its Settings are out of reach
    g_menuItem = XPLMAppendMenuItem(XPLMFindPluginsMenu(), "XPTablet", nullptr, 0);
    g_menu = XPLMCreateMenu("XPTablet", XPLMFindPluginsMenu(), g_menuItem, Safe<menuHandler, 0>::call, nullptr);
    if (XPLMCommandRef toggle = XPLMFindCommand("XPTablet/toggle_tablet")) XPLMAppendMenuItemWithCommand(g_menu, "Show / Hide Tablet Window", toggle);
    else XPLMAppendMenuItem(g_menu, "Show / Hide Tablet Window", (void*)(intptr_t)0, 0);
    g_menuCockpit = XPLMAppendMenuItem(g_menu, "Show On This Aircraft's Tablet", (void*)(intptr_t)1, 0);
    return 1;
}


PLUGIN_API int XPluginEnable(void) {
    {   // the scenery's SAM jetways, for saying when a stand needs openSAM and it is not running (read once, on a thread)
        char sys[2048] = "";
        XPLMGetSystemPath(sys);
        xpt::sam::start(sys);
    }
    updateCheckStart();   // (once a session, in the background)
    XPLMRegisterKeySniffer(Safe<keySniffer, 1>::call, 1, nullptr);   // (before X-Plane's windows: typed keys go to a text box first)
    XPLMRegisterDrawCallback(Safe<drawPanel, 1>::call, xplm_Phase_Gauges, 0, nullptr);
#if defined(XPT_LOCAL_CONNECT)
    XPLMRegisterDrawCallback(Safe<mirrorDraw, 1>::call, xplm_Phase_Window, 0, nullptr);   // (the tablet's picture for paired devices)
#endif
    XPLMCreateFlightLoop_t fl;
    fl.structSize = sizeof fl;
    fl.phase = xplm_FlightLoop_Phase_AfterFlightModel;
    fl.callbackFunc = Safe<flightLoop, -1>::call;
    fl.refcon = nullptr;
    g_loop = XPLMCreateFlightLoop(&fl);
    XPLMScheduleFlightLoop(g_loop, -1.0f, 1);
    g_sim.wxPlane = XPLMFindPluginBySignature(kWxPlaneSignature) != XPLM_NO_PLUGIN_ID;
    wx::httpGlobalInit();
    logMsg("downloads: %s", wx::httpTlsInfo().c_str());
    xpt::metarStart();
    loadAircraftConfig();
    return 1;
}

PLUGIN_API void XPluginDisable(void) {
    updateCheckStop();
    xpt::sam::stop();
#if defined(XPT_LOCAL_CONNECT)
    if (g_localRunning) { xpt::mirror::stop(); xpt::localserver::stop(); g_localRunning = false; }   // (started again by the flight loop when the setting is on)
#endif
    rememberWindow();
    if (xpt::settingsToText() != g_savedSettings) saveSettings();   // nothing changed is lost when the sim or the plugins reload
    XPLMUnregisterKeySniffer(Safe<keySniffer, 1>::call, 1, nullptr);
    XPLMUnregisterDrawCallback(Safe<drawPanel, 1>::call, xplm_Phase_Gauges, 0, nullptr);
#if defined(XPT_LOCAL_CONNECT)
    XPLMUnregisterDrawCallback(Safe<mirrorDraw, 1>::call, xplm_Phase_Window, 0, nullptr);
#endif
    if (g_loop) { XPLMDestroyFlightLoop(g_loop); g_loop = nullptr; }
    if (g_capture) { XPLMDestroyWindow(g_capture); g_capture = nullptr; }
    g_captureDown = false;
    xpt::metarStop();
    xpt::media::stop();
    browserStop();
    mapStop();
    acarsStop();
    chartfoxStop();
    wx::httpGlobalCleanup();
}

PLUGIN_API void XPluginStop(void) {
    jetwayWatchStop();
    if (g_vcThread.joinable()) g_vcThread.join();
    xpt::crashlog::uninstall();
    if (g_win) { XPLMDestroyWindow(g_win); g_win = nullptr; }
    for (const Cmd& c : g_cmds) XPLMUnregisterCommandHandler(c.ref, Safe<onCommand, 1>::call, 1, (void*)(intptr_t)c.id);
    g_cmds.clear();
    for (XPLMDataRef r : g_ownedRefs) XPLMUnregisterDataAccessor(r);
    g_ownedRefs.clear();
    if (g_menu) { XPLMDestroyMenu(g_menu); g_menu = nullptr; }
    if (g_menuItem >= 0) { XPLMRemoveMenuItem(XPLMFindPluginsMenu(), g_menuItem); g_menuItem = -1; }
    if (g_ctx) { ImGui::DestroyContext(g_ctx); g_ctx = nullptr; }
    g_fontScale = 0;   // the fonts went with the context: a later start (without unloading) builds them again
    g_fonts = xpt::Fonts();
    g_batches.clear();
}

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID, int msg, void* param) {
    if ((msg == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) || msg == XPLM_MSG_AIRPORT_LOADED) g_land = LandRec();   // (a new flight: nothing recorded carries over)
    if (msg == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) {   // the user's aircraft
        loadAircraftConfig();
        g_refs.probed = false;
        for (bool& d : g_refs.wasDocked) d = false;
        g_refs.xpJetway = false;
        g_sim.toliss = false;   // looked for again once the new aircraft's plugins are in
        xpt::openApp(xpt::APP_HOME);
    }
    if ((msg == XPLM_MSG_PLANE_LOADED && (intptr_t)param == 0) || msg == XPLM_MSG_AIRPORT_LOADED) {   // a new flight: ACARS starts over
        {
            std::lock_guard<std::mutex> lk(g_acMx);
            g_acIn.clear(); g_acQ.clear();
        }
        g_sim.acars.inbox.clear();
        xpt::acarsReset();
    } else if (msg == XPLM_MSG_ENTERED_VR) {
        if (g_win) XPLMSetWindowPositioningMode(g_win, xplm_WindowVR, -1);
        g_vrScannedAt = -1;   // (the controllers' buttons looked up again)
    } else if (msg == XPLM_MSG_EXITING_VR) {
        if (g_win) XPLMSetWindowPositioningMode(g_win, xplm_WindowPositionFree, -1);
    }
}
