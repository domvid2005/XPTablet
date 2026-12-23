// The tablet's user interface, drawn with Dear ImGui and nothing else: no X-Plane calls here, so the same code runs inside the
// plugin and in the off-line picture test. The host (src/plugin.cpp) gives it the sim's state and gets the user's requests back.
#pragma once

#include "chartfox.h"
#include <memory>
#include <utility>
#include <string>
#include <vector>

#include "aptgeo.h"
#include "holding.h"
#include "imgui.h"

namespace xpt {

constexpr float kLogicalH = 480.0f;   // the tablet is always laid out 480 units tall; its width follows the screen's shape

// The tablet's apps. Charts, Live Map, SimBrief and ForeFlight are web apps: each opens its site as a page of its own.
// Each web site is an app of its own (APP_CHARTS is ChartFox, APP_LIVEMAP Volanta, APP_FOREFLIGHT ForeFlight); new apps go at the end,
// as the settings file keeps the home screen by these numbers.
enum App { APP_HOME = -1, APP_MAP, APP_AIRPORTS, APP_CHARTS, APP_DOCUMENTS, APP_ROUTES, APP_WEATHER, APP_GROUND, APP_CHECKLISTS,
           APP_PERFORMANCE, APP_TRAFFIC, APP_NOTES, APP_SIMBRIEF, APP_LIVEMAP, APP_FOREFLIGHT, APP_BROWSER, APP_SETTINGS,
           APP_NAVIGRAPH, APP_VATSIM, APP_SKYVECTOR, APP_MUSIC, APP_DISPATCH, APP_NAVSEARCH,
           // the App Store and what it offers (web apps, installed or not), and Games
           APP_APPSTORE, APP_GAMES, APP_DATIS, APP_SPOTIFY, APP_YTMUSIC, APP_APPLEMUSIC, APP_SOUNDCLOUD, APP_YOUTUBE, APP_VATSIMHUB, APP_NATTRAK, APP_IVAO,
           APP_TIMERS, APP_LOGBOOK, APP_ACARS, APP_XPILOT, APP_FR24, APP_DISCORD,   // (App Store apps of XPTablet's own)
           APP_CABIN,   // the ToLiss cabin (lights, slides, Cabin Ready): an App Store app, under Aircraft Management
           APP_HOLDS,   // holds: the entry, the maximum speed and the leg (an App Store app, under Flight Planning)
           APP_COUNT };

constexpr int kMaxFavorites = 7;   // the favorites bar holds up to 7 places (icons, or the 1 x 1 and 7 x 1 widgets); its size is chosen in Settings, 0 removes it

// What the user chose. Kept between sessions by the host (settingsToText / settingsFromText).
struct Settings {
    // the web apps on the home screen, each on or off: charts (ChartFox, Navigraph), live maps (Volanta, VATSIM), chart providers
    // (ForeFlight, SkyVector), flight planning (SimBrief)
    bool showCharts = true, showNavigraph = false, showLive = false, showVatsim = false, showForeflight = true, showSkyvector = false, showSimbrief = true;
    std::vector<int> order;       // the home screen's icons, in the order the user arranged them
    std::vector<std::string> installed = {"datis", "games", "cabin", "holds"};   // the App Store's apps on the home screen (their ids)
    struct Folder { std::string name; std::vector<int> apps; };
    std::vector<Folder> folders;  // the home screen's folders (in order as kFolder0 + their index)
    int homePages = 1;            // the home screen's pages
    std::string volantaOverlay = "http://localhost:53011";   // Volanta's stream overlay (its widget)
    float brightness = 1.0f;      // the screen's brightness set in Settings, 0.1 to 1 (on top of what the aircraft sets)
    int favoriteSlots = 4;        // how many icons the favorites bar holds, 0 (no bar) to kMaxFavorites
    std::vector<int> favorites = {APP_MAP, APP_CHARTS, APP_WEATHER, APP_SIMBRIEF};   // the icons in the bar along the bottom (they leave the grid)
    std::vector<std::pair<std::string, std::string>> bookmarks;   // the browser's own bookmarks: title, address
    std::vector<std::pair<std::string, std::string>> history;     // the Browser's pages, newest last (not the web apps'): title, address
    float browserVolume = 1.0f;   // the Browser's videos and sounds, 0..1 (not the web apps')
    // the Map page
    int mapSource = 0;            // 0 OpenStreetMap, 1 satellite imagery
    bool mapDark = false;         // Display: the street map in night colours (light labels)
    bool mapDarkAuto = false;     // Display: the street map fades to its night colours with the daylight (as auto dim)
    bool mapAirports = true;      // X-Plane's airport layouts (apt.dat) over the map
    std::vector<std::string> cockpitOff;   // aircraft (their .acf file names) whose own tablet XPTablet leaves to them: the window only
    bool mapHelipads = true;      // heliports among them (their dots and layouts); off: fixed-wing airports and seaplane bases only
    bool mapTimeZones = false;    // the time zone boundaries
    bool mapHeadingUp = false;    // Heading Lock (else North Lock)
    bool mapLocalTime = false;    // the time bubble shows local time (else Zulu)
    bool mapTraffic = true;       // AI and multiplayer aircraft
    bool mapOutlines = false;     // coastlines, borders, states and provinces
    bool mapNavaids = true;       // VORs, NDBs and DMEs
    int wallpaper = 0;            // Display: the theme (0 navy .. 4 amber, from the logo's colours; 5 Noir, 6 Cloud, 7-9 the Customs)
    struct CustomTheme { int bg = 0x2A3E5C, accent = 0x46A0FF; std::string picture; };   // colours 0xRRGGBB; a picture from plugins/XPTablet/backgrounds
    CustomTheme customs[3] = {{0x2A3E5C, 0x46A0FF, ""}, {0x2E5A3A, 0xF0A030, ""}, {0x4A2A52, 0xFF7AB0, ""}};   // the three Custom themes (7, 8, 9)
    int wallpaperBase = 0;        // the theme chosen before a seasonal one (it comes back when the season ends)
    std::string seasonalTold;     // the seasonal themes already announced ("index-year" items, space-separated)
    int accent = 0;               // Display: the colour of what is chosen (0 violet .. 4 gold), from the logo's letters
    bool localConnect = false;    // Local Connect: the tablet on a phone or tablet on the same network (off until switched on)
    bool localBattery = true;     // with a device connected that tells its battery: the tablet's battery is that device's
    int arcadeBest[6] = {0, 0, 0, 0, 0, 0};   // the best scores of Contrail, Taxi Rush, Sky Patrol, Hangar Climb, Cockpit 21 (most miles), Cargo Load
    bool physicalKeys = false;    // typing: the computer's own keyboard (a thin bar instead of the on-screen keys)
    bool localPhysicalKeys = false;   // typing from a Local Connect device: the device's own keyboard (the bar) instead of the tablet's keys
    bool mapRings = true;         // range rings round the aircraft (a quarter, half and all of the range), as on WXPlane's map
    bool mapIls = true;           // ILS and localizer courses (a layer of their own)
    bool mapWaypoints = false;    // fixes
    bool mapRoute = true;         // the SimBrief flight plan
    bool mapTrail = true;         // the trail flown since the plan was imported (the map's Features)
    bool pdfNight = false;        // PDFs drawn by the tablet (charts) in night colours: dark paper, light ink
    bool pdfAircraft = true;      // the aircraft shown on a geo-referenced chart (ChartFox's Aircraft: off, hidden and not centred on)
    bool mapStands = true;        // parking spaces (stands and gates) on the airport layouts
    bool mapBestRunway = true;    // the runway most into the wind outlined in green on the airport layouts
    bool mapDaylight = false;     // day and night across the map (the sun's height where it is, from the sim's time)
    bool cabinAuto = false;       // the cabin lights follow the daylight, as the tablet's auto dim: 100 % by day, down to 0 % at full night
    // the Holds app: the fix, the inbound course and the hold's altitude as typed ("" altitude: the aircraft's), the turns, the leg by
    // time or by distance (and how long), and whose rules (hold::Rules: 0 Auto, 1 FAA, 2 Canada, 3 ICAO)
    std::string holdFix, holdCourse, holdAlt;
    bool holdLeft = false, holdDistLeg = false;
    float holdLegNm = 4;
    int holdRules = 0;
    bool holdTimerAuto = false;   // the Holds page's hold timer starts itself (abeam the fix, on the outbound heading)
    bool mapAirspaces = false;    // the Map shows VATSIM's airspaces (green where a controller is online) and its controllers at airports
    // the Map's Airspace menu (the FAA's, the United States): which kinds it draws (FaaKind order: B, C, D, E (to the surface, and from
    // 700 ft: the transition areas, one switch), Restricted
    // and Prohibited, MOA, Warning, Alert and Danger, TFR), and the altitudes on Class B and C
    bool aspB = true, aspC = true, aspD = true, aspE = false, aspRP = true, aspMoa = true, aspWA = false, aspTfr = true, aspLabels = true;
    bool vatsimAtcNotes = true;   // a notification when a controller comes online at the flight's airports
    int mapTrafficSource = 0;     // 0 nearby (X-Plane's TCAS: AI and multiplayer), 1 nearby and VATSIM worldwide
    bool mapTrafficTrails = false;   // each aircraft's trail behind it
    bool mapTrafficRoute = true;  // a VATSIM aircraft's filed route on the map while its card is open
    float mapTrafficRangeNm = 0;  // traffic shown within this distance of us (0: any)
    float mapTrafficAltFt = 0;    // and within this height of us (0: any)
    std::string gatesFor;         // the flight plan the gates are for (its SimBrief id)
    std::string startGate;        // the stand the flight left from (found when the plan came in on the ground; "N/A" in the air)
    std::string arrivalGate;      // the stand it is going to (typed; shown on the destination's layout)
    std::string parkingPick;      // a stand chosen on the map (Select Parking): "ICAO|NAME", marked green on the map
    std::string simbriefUser;     // SimBrief user name or pilot ID (the Flight Plan page and the route on the map)
    std::string hoppieCode;       // the user's Hoppie ACARS logon code (Settings, Accounts): the ACARS app
    bool mapProcedures = true;    // the plan's SID, STAR and approach on the map
    bool themedIcons = false;     // the tablet's own apps (no brand logo) in the theme's colours
    bool mapUsSectional = true;   // the Map's Sectionals menu (the FAA's charts): Display's switch
    // the FAA's charts over the map (the Sectionals menu): a sectional, a terminal area chart over it, or IFR low or high on its own
    bool faaSect = false, faaTac = false, faaIfrLow = false, faaIfrHigh = false;
    bool autoDim = false;         // the screen dims itself as the daylight goes (WXPlane's curve); the brightness slider rests
    bool statusLocalTime = false; // the status bar's clock: local time where the aircraft is (else Zulu)
    bool mediaEnabled = true;     // the Music app and the music controls in the pull-down (not on macOS)
    int mediaDuck = 0;            // while the radios receive: 0 leave the music alone, 1 lower it (duckRx / duckTx), 2 pause it (and play it again after)
    int tabletFps = 30;           // Performance: the tablet draws itself this many times a second at most (0: every frame X-Plane draws);
                                  // Local Connect's devices get the same rate (15 to 60)
    int webCloseMin = 0;          // Performance: web pages unseen this many minutes are closed (0 never; not while one plays sound)
    bool vrMouse = true;         // VR: the mouse's left button presses the cockpit tablet (X-Plane does not hand VR mouse clicks to it)
    int vrSharp = 2;             // VR: the floating window drawn at this many pixels for each of X-Plane's (1 to 3)
    int vrWindow = 0;            // VR: the floating window's size: 0 X-Plane's, 1 1200 x 720, 2 1600 x 960
    bool vrBigWeb = true;        // VR: web pages start larger
    bool pictureCache = true;     // Performance: the tablet drawn once into a picture of its own, that picture shown each X-Plane frame
    bool lowMemory = false;       // Performance: fewer map tiles kept, the map's navaids and fixes put away when it is unused 5 minutes
    int winX = 0, winY = 0, winW = 0, winH = 0;   // the floating window: its place (from the screen's bottom-left) and size; winW 0 not yet kept
    int metarSource = 0;          // where METARs come from: 0 X-Plane (its real weather's last download), 1 NOAA (online)
    bool navlogHeadings = false;  // the navlogs (Flight Plan, Dispatch) show track, heading, wind correction and wind instead of times
    bool docsListHidden = false;  // Documents: the file list folded away (the document across the page)
    std::string mediaOutput;      // Windows: the sound output the computer volume (the PC slider) controls; "" Windows' default
    float duckRx = 0.5f;          // lowered: the media's volume while receiving, 0..1
    float duckTx = 0.3f;          // and while transmitting
    // what lowers or pauses it (any of them, as switched on): ATC heard (xPilot's COM1 / COM2, X-Plane's ATC, voice apps), anything
    // the microphone picks up (xPilot's input level), push-to-talk held (xPilot's and X-Plane's)
    bool duckOnRx = true, duckOnMic = false, duckOnPtt = true;
    float notifyVolume = 0.7f;    // the notification chime, 0 (silent) .. 1
    bool notifyEnabled = true;    // notifications: banners, and the list in the pull-down
    bool notifyTcas = true;       // a TCAS alert (traffic in resolution-advisory range)
    bool notifySimbrief = true;   // a new SimBrief flight plan (checked every 2 minutes with the SimBrief ID)
};
Settings& settings();
std::string settingsToText();
void settingsFromText(const std::string& text);
bool takeSettingsChanged();   // true once after the user changed a setting: time to save

struct Fonts {
    ImFont* body = nullptr;
    ImFont* bold = nullptr;
    ImFont* small = nullptr;
    ImFont* title = nullptr;
    ImFont* mono = nullptr;
    ImTextureID wxLogo = 0;       // the WXPlane icon's picture (wxLogoPixels), uploaded by the host; 0: the icon is drawn without it
    ImTextureID logo = 0;         // XPTablet's logo (logoPixels), uploaded by the host; 0: the name is written instead
    ImTextureID logoMask = 0;     // the same logo in white (logoMaskPixels): drawn in the theme's colours
    ImTextureID icons = 0;        // the app icons' atlas (iconsPixels), uploaded by the host like the logo; 0: drawn icons instead
};

// XPTablet's logo (XP in white, TABLET in the gradient): w x h RGBA, followed by its halved copies down to 1 pixel high.
const unsigned char* logoPixels(int& w, int& h, int& levels);
// the logo, every pixel white with its own alpha (all its levels), and where TABLET starts across it (0..1)
const unsigned char* logoMaskPixels(int& w, int& h, int& levels, float& tabletFrom);
bool logoLetterBox(int n, float& u0, float& u1, float& v0, float& v1);   // TABLET's nth letter's box in the logo (fractions)
const unsigned char* iconsPixels(int& w, int& h, int& levels);   // the same layout as the logo's

// The WXPlane icon's picture: 256 x 256 RGBA (WXPlane's logo, WX above PLANE), followed by its mip levels down to 1 x 1.
const unsigned char* wxLogoPixels(unsigned int& bytes);

// X-Plane's own weather where the aircraft is (the built-in Weather page, shown when WXPlane is not installed).
struct SimWeather {
    bool valid = false;
    float windDir = 0, windKt = 0;           // degrees true, knots
    float visSm = 0, tempC = 0, dewC = 0, qnhHpa = 0, rain = 0;   // tempC, dewC: at the surface below the aircraft; rain: 0..1 on the aircraft
    std::string tempFrom;                    // the airport whose METAR gave tempC, dewC ("" none: X-Plane's air, brought to the ground)
    float altFt = 0;                         // the aircraft's altitude
    int clouds = 0;                          // layers with any cover
    float cloudBaseFt[3] = {0, 0, 0}, cloudTopFt[3] = {0, 0, 0}, cloudCover[3] = {0, 0, 0};   // cover 0..1
    int aloft = 0;                           // wind layers
    float aloftFt[13] = {}, aloftDir[13] = {}, aloftKt[13] = {};
};

// The METAR search on the built-in Weather page: what the host last got back.
struct MetarLookup {
    bool busy = false;            // a request is on its way
    std::string icao, raw, error; // the answer: raw is the report, or error says why there is none
    std::string source;           // "X-Plane" or "NOAA"
};

// The ground services the aircraft and the scenery offer right now (the Ground page).
struct GroundState {
    bool onGround = true;
    bool openSam = false;         // openSAM is installed: it drives the jetways and reports their state
    bool xpOwnJetways = false;    // openSAM installed but set not to manage X-Plane 12's jetways, none of its own here: X-Plane's driven (openSam false then)
    int jetway = 0;               // openSAM's state: 0 no jetway at this stand, 1 ready to dock, 2 docked, -1 moving or unavailable
    // SAM jetways (moved only by openSAM) and openSAM not running: 2 one at this stand, 1 the airport's scenery has them, 0 none;
    // and why openSAM is not running: 1 not installed, 2 openSAM_Library below Global Airports in scenery_packs.ini, 3 installed but
    // it did not start, 4 openSAM_Library missing from scenery_packs.ini
    int samNear = 0, samProblem = 0;
    std::string samName;          // the airport (or scenery pack) with them
    bool toliss = false;          // a ToLiss aircraft: its doors, chocks and ground power can be set
    int paxDoors = 0, cargoDoors = 0;        // how many of each this aircraft has
    int paxDoor[8] = {}, cargoDoor[4] = {};  // 0 closed, 1 automatic, 2 open (ToLiss's door modes); cargo: forward, aft, bulk
    bool deice = false;           // the aircraft offers de-icing
    bool chocks = false, extPower = false, hpAir = false, lpAir = false;
    // ToLiss: the doors a jetway can reach (1L; 2L too on an A321 with the classic door layout), each with the cabin door it is
    // (an index into paxDoor) and whether a jetway is docked there (openSAM, by door)
    int jwDoors = 0;
    bool samAutoSelect = false;
    // openSAM's remote control (its opensam/api/jw datarefs, from 5.5): Auto / Manual set from here, and in Manual each door's jetway
    // chosen here from its list (no openSAM window), and connected at once. samState: openSAM's own (0 disabled, 1 idle, 2 parked, 3 choosing jetways, 4 can dock,
    // 5 docking, 6 docked, 7 undocking, 8 can't dock); samJws: the jetways it found near the doors, nearest first; samMap: each
    // door's jetway as openSAM has it (-1 none); samPick: as last chosen here (-1 none)
    bool samApi = false;
    int samState = -1, samDoorsN = 0;
    std::vector<std::string> samJws;
    int samMap[3] = {-1, -1, -1}, samPick[3] = {-1, -1, -1};
    int samBusy = 0;              // bit k: door k's chosen jetway on its way to openSAM (given to it, then docked)
    bool samChoose = false;       // openSAM in Manual, waiting for the jetways to be ticked in its window   // openSAM's "auto select jetways" on: it docks every jetway it chose together (no choosing here)
    int jwReach = -1;   // openSAM: the jetways it gave the doors (1L first, then 2L: one only when a second would cross); -1 not known
    int jwDoorPax[3] = {0, 2, 4};
    bool jwDocked[3] = {false, false, false};
    bool jwWant[3] = {false, false, false};     // the doors connected on the tablet (the jetway on its way or there)
    int slides = -1;              // ToLiss: the cabin doors' slides, 1 armed, 0 disarmed, -1 unknown
    // what keeps a jetway from connecting (the Ground page's status)
    bool beacon = false, enginesRunning = false, parkBrake = false;
    // pushback: 1 BetterPushback is installed (its planner, tug and its state), 0 X-Plane's own (left, straight, right, stop)
    int pushSource = 0;
    bool bpStarted = false, bpConnected = false;
    // BetterPushback 1.16 and later (its bp/planner_open): the tug is called, catches the nosewheel and holds it, the push is planned
    // then (accepting it starts the lift), then the parking brake is let off. Before 1.16: planned first, then started
    bool bpStaged = false, bpPlannerOpen = false, bpPlanReady = false;
    bool bpLifted = false;        // (1.16) its cradle has the nosewheel up (bp/anim/lift): the push starts when the parking brake is let off
    bool landingLights = false, taxiLight = false;   // on: BetterPushback's tug will not push (it stops and calls out until they are off)   // BetterPushback: a pushback under way; its tug is connected
    float groundSpeedKt = 0;
    float cabinLight = -1;        // ToLiss: the cabin lights, 0..1, -1 unknown
    int cabinAuto = -1;           // ToLiss: the cabin lights' auto setting, 1 on, 0 off, -1 the aircraft has none (XPTablet's own Auto: Settings::cabinAuto)
    bool cabinReady = false;      // ToLiss: Cabin Ready was given (AirbusFBW/CheckCabin) for this phase; again after takeoff or landing
    bool jwMoving[3] = {false, false, false};   // a jetway is still moving to or from this door (not connected until it is there)
    bool slidesAuto = false;      // ToLiss: the slides follow the aircraft's own rule (armed once the beacon is on and the doors shut, disarmed parked)
};

// The web browser (a program of its own, run by the plugin): what it shows.
struct BrowserState {
    int status = -2;              // -3 not on this computer (message), -2 not started, 0 starting, 1 running, -1 stopped (message)
    std::string message;
    ImTextureID tex = 0;          // the page's picture, texW x texH screen pixels
    int texW = 0, texH = 0;
    std::string url, title;
    bool loading = false, canBack = false, canForward = false;
    bool wantsKeyboard = false;   // a text field on the page has the focus
    struct Tab { int id = 0; std::string title, url; bool loading = false; int group = 0; };   // group: 0 the Browser's, else a web app's
    std::vector<Tab> tabs;        // the open pages, in order
    int activeTab = 0;            // the shown one's id
    int zoomPct = 100;            // the shown page's zoom
    bool zoomAuto = true;         // it is the zoom fitting the page to the view (none chosen for the tab)
    bool fullscreen = false;      // the shown page is full screen (a video): it takes the whole tablet
    bool mediaPlaying = false;    // a video or sound is playing in one of the tablet's pages (the Browser's or a web app's)
};

// A pilot on VATSIM (the Map's traffic card): who, where, and the filed flight plan.
// What is playing on the computer (Windows: the system's media controls; Linux: MPRIS players), from the host
// the Documents page's folders, as the plugin labels its files and the page's filters look for them (one spelling for both)
inline constexpr const char* kDocsFolderXPTablet = "XPTablet Docs";
inline constexpr const char* kDocsFolderAviTab = "AviTab Charts";

struct MediaState {
    bool supported = false;       // this computer's media controls can be used (Windows, Linux)
    bool active = false;          // a player is there
    std::string app, title, artist, album;
    bool playing = false, canPrev = true, canNext = true;
    ImTextureID art = 0;          // the cover, artW x artH pixels; 0: none
    int artW = 0, artH = 0;
    ImTextureID artPrev = 0;      // the cover before it (it fades out under the new one), artPrevW x artPrevH
    int artPrevW = 0, artPrevH = 0;
    double artChangedAt = -100;   // when the cover changed (the plugin's clock: ImGui's time)
    ImU32 artColor = 0;           // the cover's own colour (its average, made deeper): the Media page's background; 0 none
    bool radioRx = false;         // the radios are receiving (xPilot's COM1/COM2, VATSIM voice apps)
    double posSec = -1, lenSec = -1;   // the track's point and length, in seconds (-1: the player does not say)
    bool canSeek = false;         // the player can be moved to another point
    bool radioTx = false;         // push-to-talk is held (xPilot's xpilot/ptt): the music is lowered or paused for it too
    bool radioMic = false;        // the microphone picks something up (xPilot's input level)
    bool ducked = false;          // the music is lowered or paused for the radio now
    std::string radioSource;      // what the radio is heard through ("xPilot", "TrackAudio"...), "" none
    float playerVolume = -1;      // the player's own volume, 0..1 (-1: it keeps it to itself)
    float masterVolume = -1;      // the computer's (Windows), 0..1 (-1: not here)
    bool playerMuted = false, masterMuted = false;   // muted, as Windows has them (the player's sound; the computer's)
    std::vector<std::pair<std::string, std::string>> outputs;   // Windows: the sound outputs (id, name) the computer volume can control
};

struct VatsimPilot {
    bool found = false, hasPlan = false;
    std::string callsign, name, cid, server, rating, squawk, logon;
    int altitudeFt = 0, groundspeedKt = 0, heading = 0, qnhMb = 0;
    double lat = 0, lon = 0;
    std::string rules, aircraft, aircraftFull, departure, arrival, alternate, cruiseAlt, cruiseTas, depTime, enroute, fuel, route, remarks, assignedSquawk;
};

// A VATSIM controller (or ATIS) online: its call sign ("KORD_TWR"), frequency ("120.750"), kind (facility: 1 FSS, 2 DEL, 3 GND,
// 4 TWR, 5 APP, 6 CTR; 7 the ATIS) and its text
struct VatsimController { std::string callsign, freq, name, text; int facility = 0; std::string logon; };   // logon: "14:02Z"

// VATSIM's airspaces (the VATSpy data): each area's outline (rings of lat, lon), its box and label point; and the FIRs, which say
// which area a center's call sign covers
struct AirspaceArea { std::string id; bool oceanic = false; double labelLat = 0, labelLon = 0, la0 = 0, lo0 = 0, la1 = 0, lo1 = 0;
                      std::vector<std::vector<std::pair<float, float>>> rings; };
struct AirspaceSet { std::vector<AirspaceArea> areas; struct Fir { std::string icao, name, prefix, boundary; }; std::vector<Fir> firs; };
// The FAA's airspace for the Map's Airspace menu (United States): Class B, C and D, Class E to the surface, special use airspace
// (Restricted, Prohibited, MOAs, Warning, Alert, Danger) and the TFRs in force. Each area's outline (rings of lat, lon), its box,
// and what its card says: its name, altitudes (as written: "Surface", "4,500 ft MSL", "FL180"), hours, controlling agency; for a TFR its NOTAM.
enum FaaKind { FAA_B, FAA_C, FAA_D, FAA_E, FAA_R, FAA_P, FAA_MOA, FAA_W, FAA_A, FAA_DANGER, FAA_TFR, FAA_E700, FAA_E6, FAA_KINDS };   // (E700: Class E from 700 ft above the ground, the transition areas;
                                                                     // E6: Class E from 1,200 ft AGL or higher: outside it, Class G up to 14,500 ft MSL)
struct FaaArea { int kind = FAA_D; std::string id, name, ident, lower, upper, times, agency, notam, remarks;
                 int lowerFt = 0, upperFt = 0;   // (the labels: hundreds of feet; -1 the surface, -2 unlimited, a flight level as its feet)
                 double la0 = 0, lo0 = 0, la1 = 0, lo1 = 0;
                 std::vector<std::vector<std::pair<float, float>>> rings;
                 std::vector<char> holes; };   // (rings[i] a hole in the polygon before it: its inside not the area's)
struct FaaAirspaceSet { std::vector<FaaArea> areas; };

// The Map page: the aircraft, the time, and what the host has loaded for the view.
struct MapState {
    bool havePos = false;
    double lat = 0, lon = 0;
    float hdgTrue = 0, gsKt = 0;
    float hdgMag = 0, iasKt = 0;  // the magnetic heading, the indicated airspeed (the Holds app)
    std::string nearAirport;      // the nearest airport's code (a few seconds old; the Holds app's rules: the FAA's, Canada's or ICAO's)
    long long utc = 0;            // the sim's date and time, seconds since 1970 UTC; 0 unknown
    bool haveLocalOffset = false; // X-Plane's local time at the aircraft minus UTC
    double localOffsetS = 0;
    // a tile's texture, or 0 while it is not loaded (with request, the host fetches it); null in the off-line test
    ImTextureID (*tile)(int source, int z, int x, int y, bool request) = nullptr;
    std::vector<std::shared_ptr<const AptGeo>> airports;   // layouts around the view
    std::vector<AptPoint> airportPoints;                    // positions around the view
    bool aptIndexing = false;     // the airport index is still being built
    int aptCount = 0;
    float altFt = 0;              // the aircraft's altitude (MSL)
    float vsFpm = 0, aglFt = 0;   // its vertical speed, its height above the ground
    bool onGround = false;
    // other aircraft (X-Plane's AI and multiplayer, as TCAS sees them)
    struct Traffic { double lat = 0, lon = 0; float altFt = 0, hdg = 0, gsKt = 0, vsFpm = 0; bool onGround = false; std::string callsign, type; };
    std::vector<Traffic> traffic;
    // radio navaids and fixes around the view (X-Plane's nav data: Custom Data first, else its own)
    struct Navaid { int type = 3; double lat = 0, lon = 0; float freq = 0, bearing = 0; std::string ident, name;
                    float magCourse = -1, gsAngle = 0; std::string airport, runway; bool dme = false; };   // type: 2 NDB, 3 VOR, 4/5 localizer, 12/13 DME
                    // (localizers: magCourse, the glide slope's angle (0: none), their airport and runway, a DME with them)
    std::vector<Navaid> navaids;
    struct Fix { double lat = 0, lon = 0; std::string ident; bool enroute = true; };
    std::vector<Fix> fixes;
    // the SimBrief flight plan
    struct RoutePoint { double lat = 0, lon = 0; std::string ident; };
    std::vector<RoutePoint> route;
    struct Procedure { std::string name; int kind = 0; std::vector<RoutePoint> pts; };   // kind 0 SID, 1 STAR, 2 approach
    std::vector<Procedure> procedures;   // the plan's departure, arrival and approach, from X-Plane's CIFP (drawn on the map)
    std::vector<RoutePoint> trafficRoute;   // the selected VATSIM aircraft's filed route (its fixes found in X-Plane's nav data)
    std::string routeStatus;      // "KSBN to KORD, 12 fixes", or why there is none
    // the traffic card's aircraft on VATSIM (for Actions::trafficSelected)
    VatsimPilot vatsim;
    std::string vatsimStatus;     // "" when the data is fresh; else what is happening
    std::shared_ptr<const AirspaceSet> airspaces;   // VATSIM's airspaces, once read (the Map's airspace layer)
    std::string airspaceStatus;   // how they stand ("Reading VATSIM's airspaces..."), "" when there
    std::shared_ptr<const FaaAirspaceSet> faaAirspace;   // the FAA's airspace around the view (the Map's Airspace menu)
    std::string faaAirspaceStatus;                       // how it stands ("Reading the FAA's airspace..."), "" when there
};

// The Flight Plan page: the latest SimBrief plan (the operational flight plan's summary and its navigation log).
struct FlightPlan {
    bool loaded = false, busy = false;
    std::string status;           // what happened ("Imported 18:42Z", "No plan for that name"...)
    std::string callsign, aircraft, registration, units;   // units: lbs or kgs
    std::string origin, originName, originRunway, dest, destName, destRunway, alternate, alternateName;
    std::string alternateRunway;  // SimBrief's planned runway there
    double alternateLat = 0, alternateLon = 0;   // 0, 0 not given
    std::string route, cruise, distanceNm, ete, costIndex, avgWind, sid, star;
    std::string blockFuel, tripFuel, reserveFuel, altnFuel, taxiFuel, extraFuel, zfw, tow, ldw;
    std::string oew, paxCount, paxWeight, bags, bagWeight, freight, payload, maxZfw, maxTow, maxLdw;   // the load, from SimBrief's weights
    std::string pdfUrl;           // the briefing (the OFP as SimBrief's PDF)
    // the briefing's parts, for the Dispatch app's tabs (from SimBrief's answer): weather reports, NOTAMs, the ATC flight plan, the OFP's text
    struct Brief { std::string head, text; };   // head: what it is ("KSBN METAR", "KORD NOTAM A1234/26")
    std::vector<Brief> weather, notams;
    std::string atcPlan;          // the ICAO flight plan, as filed ("(FPL-...")
    std::string ofpText;          // the whole OFP, as text (SimBrief's plan_html with its markup taken out)
    std::string importedAt;       // when (Zulu)
    std::string ofpId;            // SimBrief's request id and generation time: a new plan has a new one
    struct Leg { std::string ident, airway, alt, legNm, totalTime, type; double lat = 0, lon = 0;
                 std::string cross;   // the SID's or STAR's crossing restriction there ("at or above FL220", "... 280 kt"), from X-Plane's CIFP
                 // the leg to this fix, as SimBrief planned it (-1: not given): its track and the heading that holds it in the wind,
                 // magnetic, degrees; the wind (from, true degrees, and knots, averaged over the leg); true airspeed and groundspeed
                 int trkMag = -1, hdgMag = -1, windDir = -1, windKt = -1, tasKt = -1, gsKt = -1;
                 int proc = 0;        // SimBrief's SID (1) or STAR (2) leg; 0 the route between
    };
    std::vector<Leg> legs;
    // the procedures as flown, changed on the Flight Plan page (a runway or SID changed by ATC): SimBrief's own kept to go back to.
    // sidTrans / starTrans: a transition chosen ("" the one on the route); approach: a CIFP approach ("I28C"; "" the best for the runway)
    std::string sidTrans, starTrans, approach;
    std::string ofpOriginRunway, ofpSid, ofpDestRunway, ofpStar;   // as SimBrief planned them
    bool proceduresChanged() const { return originRunway != ofpOriginRunway || sid != ofpSid || destRunway != ofpDestRunway || star != ofpStar || !sidTrans.empty() || !starTrans.empty() || !approach.empty(); }
    std::string divertKey;        // a diversion: the plan it replaced (its breadcrumbs go on), "" when none
};

// An airport's procedures, from X-Plane's CIFP (Custom Data first): what the Flight Plan page offers when a runway or SID changes
struct AirportProcs {
    std::string icao;             // "" not read
    std::vector<std::string> runways;   // "27", "09L"
    struct Proc { std::string id; std::vector<std::string> runways; std::vector<std::string> transitions; };   // runways empty: every runway
    std::vector<Proc> sids, stars, approaches;   // approaches: one runway each ("I28C", "R28CY")
    bool serves(const Proc& p, const std::string& rwy) const;
};
// a jetway can reach the type's second door (2L ahead of the wing): the A321, the 757 and the widebodies; not the A318-A320, the 737,
// the regional jets (their second door is behind the wing, or they have one)
bool secondJetwayDoor(const std::string& icao);
// a pilot in VATSIM's data who is this aircraft: the callsign xPilot logged in with, or the plan's callsign close by, or the same type
// where VATSIM's (a few seconds old) position of us would be: at our height and heading, just behind us along our track
bool isOwnTraffic(const MapState& me, const MapState::Traffic& t, const std::string& networkCallsign, const std::string& planCallsign,
                  const std::string& acfIcao);
// the runways for the wind: per runway the end landed from (0 from A, 1 from B), or -1; the best one and every runway lined up with it
std::vector<int> windRunways(const AptGeo& g, float windFrom, float windKt);
std::string approachName(const std::string& id);   // "I28C" -> "ILS 28C", "R28CY" -> "RNAV 28C Y"
bool approachFor(const std::string& id, const std::string& rwy);   // "I28C", "R28C-Z" for 28C; "I27" but not "I27L" for 27

// The Airports page: one airport, read from X-Plane's scenery (apt.dat) and OurAirports.
struct AirportInfo {
    std::string icao;
    bool busy = false;            // being read
    bool found = false;
    std::shared_ptr<const AptGeo> geo;   // runways, radio, stands, layout
    std::string name, city, country, region, iata;   // from OurAirports when it knows the airport
    struct Freq { std::string what; double mhz = 0; std::string note; };
    std::vector<Freq> freqs;      // every frequency, X-Plane's and OurAirports' merged
    Freq ctaf;                    // always set: published CTAF, else UNICOM, else the tower's (when closed), else 122.900 MULTICOM
    double vatsimCtaf = 0;        // VATSIM's CTAF for it (its AIP's; 122.800 UNICOM when it sets none); 0 not known yet
    std::string vatsimCtafNote;
    std::string metar;            // the latest report, when fetched
};

// The Documents page: what is in the folders, and the picture being looked at.
struct DocEntry { std::string name, path, folder; bool pdf = false; long long bytes = 0;
                  std::string dir; };   // dir: its folder under the top folder (folder), "/" between levels, "" at the top

struct DocsState {
    bool listed = false;
    int gen = 0;                  // a new listing each time the folders are looked through
    std::vector<DocEntry> files;
    std::vector<std::string> folders;   // the folders looked in (to tell the user where to put files)
    std::string shownPath;        // the picture shown
    ImTextureID tex = 0;
    int texW = 0, texH = 0;
    bool light = false;           // the picture is mostly light (paper): the white pen draws black on it
    bool busy = false;
    std::string error;
};

// Local Connect: the tablet in a phone's or tablet's browser on the home network (the plugin serves it)
struct LocalDevice {
    std::string name;             // as the device calls itself ("Dom's iPhone"), or its kind
    std::string kind;             // "iPhone", "iPad", "Android phone", "Android tablet", "Computer"
    bool connected = false;       // open now (paired devices that are not open are listed too)
    int batteryPct = -1;          // its battery, -1 not told (iPhone and iPad browsers do not share it)
    bool charging = false;
    std::string lastSeen;         // when it was last open ("Today 14:32"), for one not connected
};
struct LocalConnectState {
    int status = 0;               // 0 off, 1 starting, 2 on (waiting or connected), -1 cannot start (error), -2 not in this build yet
    std::string address;          // what to open on the device: https://192.168.1.20:8443
    std::string error;            // why it could not start
    std::string pairCode;         // a device asking to pair: the code it must enter ("482913"), empty none
    std::string pairName;         // and its name
    std::vector<LocalDevice> devices;
};
// Hoppie's ACARS: a message up (from a station) or down (sent); CPDLC's numbers and the reply it wants
struct AcarsMsg {
    bool up = true;
    std::string station, type, text;   // type: telex, cpdlc, ...
    long long utc = 0;
    int min = 0, mrn = 0; std::string ra;   // CPDLC: its number, the one it answers, the reply it wants (WU, AN, R, Y, N, NE)
    std::string answer;                // the reply given (WILCO...), or "" none yet
};
struct AcarsState {
    std::vector<AcarsMsg> inbox;       // what came up, in order (only added to)
    std::string status;                // "Polling every minute", an error from Hoppie
    long long lastPoll = 0;            // sim UTC of the last poll
};

// ---- a landing, as the sim had it: the approach from about 3000 ft above the ground, every 0.2 s, and the touchdown itself (the
// frame the gear first took weight). Recorded by the host every sim frame (exact, whatever the tablet's frame rate); judged by
// analyzeLanding (the runway from the airport's layout, the stabilized-approach gates, the touchdown).
struct ApproachSample {
    float aglFt = 0, mslFt = 0, ias = 0, gs = 0, vs = 0, pitch = 0, bank = 0, hdg = 0, trk = 0;   // ft, kt, fpm, degrees (true)
    float gear = 0, flaps = 0;    // 0..1 down / out
    double lat = 0, lon = 0;
};
struct LandingCapture {
    int seq = 0;                  // a new one each landing (the tablet judges it once)
    std::vector<ApproachSample> app;   // oldest first, the last one at the touchdown
    float vsFpm = 0, gMax = 1, pitch = 0, bank = 0, hdg = 0, trk = 0, ias = 0, gs = 0;   // at the touchdown (gMax: the most in the 2 s after)
    float fieldFt = 0;            // the ground's elevation there (MSL, ft)
    double lat = 0, lon = 0;
    int bounces = 0;              // off the ground again (over 0.3 s) after the first touch
    int goArounds = 0;            // climbs away from below 1000 ft above the ground before this approach
    std::string icao;             // the aircraft's type, and its maximum weight (kg): which limits it is judged by
    float mtowKg = 0;
};
// A type's touchdown limits: the rate and the G its maker calls a hard landing (an inspection). The rating's bands scale from them,
// so a 1.5 G touchdown is firm in a 747 (1.7 G limit) and average in an A320 (2.6 G).
struct LandingLimits { std::string name; float hardFpm = 600, hardG = 2.1f; bool published = false; };
LandingLimits landingLimits(const std::string& icao, float mtowKg);
struct LandingReport {
    bool have = false;
    std::string runway;           // "10L" (empty: no runway of the layouts under the touchdown)
    int score = 0;                // the landing's (the touchdown): 0-100
    char grade = '-';             // A B C D F
    int appScore = -1;            // the approach's: 0-100 (-1: not judged, it began below 500 ft)
    char appGrade = '-';
    std::string verdict;          // the touchdown, its rate and G together: "Smooth", "Average", "Firm", "Hard", "Critical"
    float severity = 0;           // (that combination: the rate's and the G's fractions of the type's limits, 1 = at a limit)
    float rateFpm = 0, g = 1, pitch = 0, bank = 0, crab = 0, centerlineM = 0, tdzM = -1, vapp = 0;   // centerline: + right of it
    int bounces = 0;
    std::string limitsName;       // the limits it was judged by ("A320 family") and them
    float hardFpm = 600, hardG = 2.1f;
    bool hard = false;            // at or over the type's hard-landing limit (Hard or Critical)
    int stable1000 = -1, stable500 = -1;   // the gates: 1 stable, 0 not, -1 not flown through (a short approach)
    std::vector<std::string> issues;       // the touchdown's: what was outside the criteria ("Long: 1100 m past the threshold")
    std::vector<std::string> appIssues;    // the approach's, and where ("Sink 1240 fpm at 820 ft")
    struct TracePt { float distNm = 0, hFt = 0, ias = 0, vs = 0; };
    std::vector<TracePt> trace;   // the approach's profile: distance to the touchdown, height above it (for the chart)
};
LandingReport analyzeLanding(const LandingCapture& c, const std::vector<std::shared_ptr<const AptGeo>>& airports);
bool logbookDetailOpen();   // (the tests) a landing shown in full on the Logbook page
// the taxi guide on the Map (the tests): 0 its state (0 off, 1 planning, 2 guiding); 1 open its panel; 2 a destination (kind, id: as
// TaxiDest); 3 ATC's route (text); 4 start the guidance; 5 open the ATC page with the text typed; 6 end it
// the aircraft whose own tablet XPTablet leaves alone (Settings, General; the Plugins menu): its pages, never covered
bool cockpitTabletOff(const std::string& acfFile);
void setCockpitTabletOff(const std::string& acfFile, bool off);
struct TaxiRoute;
int taxiGuideTest(int op, const std::string& text = std::string(), int kind = 0, const std::string& id = std::string());
const TaxiRoute& taxiGuideRoute();

// ChartFox (the Charts app): the pilot's ChartFox account and an airport's charts, from ChartFox's API (src/chartfox.h)
struct ChartFoxChart { std::string id, name, code; int type = 0; std::vector<std::string> runways, procs; bool geo = false; };
struct ChartFoxState {
    int account = 0;              // 0 signed out, 1 signing in (ChartFox's page shown), 2 signed in
    std::string user;             // the pilot's name on ChartFox ("" not known yet)
    std::string signInUrl;        // signing in: ChartFox's sign-in page, shown in the Charts page
    std::string status;           // a line to show: why the sign-in did not work, "Signing in..."
    std::string icao;             // the airport listed
    bool busy = false;            // its charts on their way
    std::string error;            // why there are none
    std::vector<ChartFoxChart> charts;
    int listGen = 0;              // a new list came
    // the chart asked for: its file, to show (openGen moves on each time one is ready)
    std::string openId, openName, openCode, openUrl, openCopyright;
    bool opening = false;
    int openGen = 0;
    bool openGeo = false;         // the chart shown is geo-referenced
    // the chart on the Map (a picture of its own, so the Charts app can show another): asked for with cfMap
    std::string mapWant, mapId, mapName, mapError;
    bool mapBusy = false;
    ImTextureID mapTex = 0;
    int mapW = 0, mapH = 0, mapGen = 0;
    std::vector<chartfox::GeoRef> mapGeos;
    int mapMain = -1;
    bool mapAuto = false;         // placed by XPTablet (by its labels: approximate)
    // reporting a problem with a chart: canReport (the sign-in allows it), its answer (reportGen moves on with each)
    bool canReport = true, reportBusy = false, reportOk = false;
    std::string reportStatus;
    int reportGen = 0;
};

// PDFs drawn by the tablet itself (PDFium, src/pdfrender.h): documents opened by key ("cf:<ChartFox chart id>"), each page's
// picture drawn when it is on screen, at the size it is shown (level: kPdfLevelPx), and dropped when not seen for a while
struct PdfDoc {
    std::string key;
    int status = 0;               // 0 opening, 1 open, -1 not drawn here (error says why: the browser's viewer shows it instead)
    std::string error;
    std::vector<float> pageW, pageH;   // points, as drawn (turned)
    std::vector<chartfox::GeoRef> geos;   // ChartFox's geo-references (each one's page says which page)
    bool geoOk = false;           // they put the chart's airport on the chart: the aircraft can be shown
    bool placing = false;         // no geo-references of ChartFox's: being placed by XPTablet (by its labels)
    bool autoPlaced = false;      // placed so (approximate)
};
struct PdfPic { std::string key; int page = 0, level = 0; bool night = false; ImTextureID tex = 0; int w = 0, h = 0; };
constexpr int kPdfLevels = 6;
inline int pdfLevelPx(int level) { static const int px[kPdfLevels] = {640, 960, 1440, 2160, 3240, 4096}; return px[level < 0 ? 0 : level >= kPdfLevels ? kPdfLevels - 1 : level]; }
struct PdfState {
    bool missing = false;         // PDFium is not there: PDFs in the browser's viewer
    std::vector<PdfDoc> docs;
    std::vector<PdfPic> pics;
};

struct SimState {
    PdfState pdf;
    std::string acfIcao;          // "A321", "" when unknown
    int zuluSec = -1;             // seconds since 00:00Z, -1 when unknown
    bool onPanel = false;         // drawn on the aircraft's own tablet (else only the floating window)
    std::string acfFile;          // the aircraft's .acf file name (for the per-aircraft cockpit tablet switch)
    int panel[4] = {0, 0, 0, 0};  // left, bottom, width, height on the panel texture
    bool panelEnabled = false, panelPowered = false;
    bool aviTabRunning = false;   // AviTab is installed and active: the cockpit tablet stays AviTab's
    bool wxPlane = false;         // WXPlane is installed
    int wxEmbed = 0;              // WXPlane drew itself on the Weather page: 1 yes, -1 asked but it did not, 0 not asked yet
    bool wxWantsText = false;     // WXPlane's own text field (its airport search) is being typed in: the tablet's keys go to it
    bool xgse = false;            // XGSE is installed: the GSE page is XGSE's (xgse_embed.h)
    int xgseEmbed = 0;            // XGSE drew itself on the GSE page: 1 yes, -1 asked but it did not, 0 not asked yet
    bool toliss = false;          // a ToLiss aircraft: its own tablet does the performance calculations, so ours is left out
    float brightness = 1.0f;      // what the aircraft sets for its tablet (avitab/brightness)
    float pixelScale = 1.0f;      // screen pixels per layout unit
    int batteryPct = 100;         // the tablet's own battery
    LocalConnectState local;      // Local Connect (Settings)
    AcarsState acars;             // Hoppie's ACARS (the ACARS app)
    int xpilotLabels = -1;        // xPilot's aircraft labels: 1 on, 0 off, -1 not known (from its saved settings)
    bool xpilotLoaded = false;    // xPilot's plugin is running (by its signature, whatever its version's commands)
    int xpilotLogin = -1;         // xPilot's connection (its xpilot/login/status): 0 not connected, 1 a pilot, 2 an observer; -1 not known
    bool clipboardHas = false;    // the computer's clipboard holds text (looked at while typing): the keyboard offers Paste
    std::string xpilotCallsign, xpilotCom1, xpilotCom2;   // its callsign on the network, the stations tuned on COM1 and COM2
    int xpilotAircraft = 0;       // the aircraft it is drawing
    std::vector<std::string> xpilotCmds;   // xPilot's own commands found in the sim (its message window, nearby ATC...): buttons for them
    float fuelKg = -1;            // the fuel on board, kg (-1 unknown): the logbook's fuel used
    LandingCapture landing;       // the last landing, as the host recorded it
    bool charging = false;        // the aircraft's electrical system is feeding it
    SimWeather wx;
    BrowserState browser;
    MetarLookup metar;
    GroundState ground;
    MapState map;
    AirportInfo airport;
    std::vector<AptPoint> airportList;   // the search's results, or the nearest airports
    std::string airportStatus;    // why the list is empty ("Finding X-Plane's airports...")
    DocsState docs;
    ChartFoxState chartfox;
    std::string checklistText;    // the aircraft's own checklist file (see Checklists), "" for the built-in ones
    std::string checklistSource;  // where it came from
    FlightPlan plan;
    FlightPlan planOriginal;      // the plan a diversion replaced (Undo Divert brings it back); loaded false when none
    AirportProcs depProcs, arrProcs;   // the plan's departure's and destination's procedures (for changing them)
    float autoDimLevel = 1.0f;    // what auto dim makes of the brightness now (from the sun)
    std::vector<std::pair<std::string, std::string>> dataInfo;   // Settings, Data: where the tablet's data comes from, and how it is
    bool mac = false;             // macOS: no media controls (no Music app, no Media settings)
    MediaState media;
    float fps = 0;                // X-Plane's frame rate
    std::vector<std::string> backgroundFiles;   // the pictures in plugins/XPTablet/backgrounds (for a Custom theme)
    std::string backgroundsFolder;              // that folder (to tell the user)
    ImTextureID bgTex = 0;        // the Custom theme's picture, loaded (bgPicture: which), 0 none
    int bgW = 0, bgH = 0;
    std::string bgPicture;
    int bgAverage = -1;           // its average colour (0xRRGGBB, made deeper): the theme's tone with it, -1 not known
    int bgAccent = -1;            // its strongest colour, made bright enough to read (0xRRGGBB): the theme's accent with it, -1 not known
    struct NavHit { int type = 0; std::string ident, name; double lat = 0, lon = 0; float freq = 0; std::string nearAirport; std::string region; };   // type: XPLMNavType; nearAirport: the airport nearest it (exact matches only: the Holds app's rules)
    std::vector<NavHit> navHits;  // what the Navigation page's search found
    std::vector<hold::PublishedHold> navHolds;   // the published holds at the search's exact match nearest you (earth_hold.dat; the Holds app's As Published)
    std::vector<VatsimController> vatsimAtc;   // VATSIM's controllers and ATIS online (when fetched; empty otherwise)
    bool vatsimAtcHave = false;   // the list is from a fetch (else it is not known)
    int engineType = -1;          // the first engine's kind (X-Plane's acf_en_type: 0/1 piston, 2/8 turboprop, 3 electric, 4/5 jet), -1 unknown
    FlightPlan planPreview;       // a plan fetched from SimBrief, waiting for Import or Dismiss (loaded: the window shows it)
    bool planPreviewOpen = false; // its window is up (Dismiss closes it; the plan stays, to review again)
    std::string planDismissed;    // the last plan dismissed (its ofpId): the 2-minute check does not offer it again
    int newPlanSeq = 0;           // goes up when the 2-minute check finds a new SimBrief plan (then newPlanText says which)
    std::string newPlanText;
};

// What the user asked for on the Ground page; the host carries it out.
enum GroundAction { GA_NONE, GA_JETWAY, GA_GPU, GA_CHOCKS, GA_HP_AIR, GA_LP_AIR, GA_TRUCKS, GA_PUSH_LEFT, GA_PUSH_STRAIGHT, GA_PUSH_RIGHT, GA_PUSH_STOP,
                    GA_PAX_DOOR, GA_CARGO_DOOR, GA_DOORS_CLOSE, GA_DOORS_AUTO, GA_DEICE, GA_DEICE_QUICK,
                    GA_JETWAY_DOOR, GA_SLIDES_ARM, GA_SLIDES_DISARM, GA_CABIN_LIGHT, GA_SLIDES_AUTO, GA_CABIN_READY, GA_CABIN_AUTO, GA_OPENSAM_UI, GA_JETWAY_SET,
                    GA_BP_PLAN, GA_BP_CONNECT, GA_BP_START, GA_BP_STOP, GA_BP_DISCONNECT, GA_BP_RECONNECT, GA_BP_PAUSE, GA_BP_RELEASE, GA_BP_ACK,
                    GA_SAM_MODE, GA_SAM_PICK, GA_SAM_BOTH, GA_SAM_ONE };   // GA_SAM_*: openSAM's remote control: Auto / Manual;
                    // a door's jetway chosen and connected (groundIndex: door * 64 + jetway + 1); every door's at once, paired by openSAM;
                    // Auto: that door only (groundIndex: the door)   // GA_BP_*: BetterPushback's planner, tug, start and stop   // GA_JETWAY_SET: groundIndex a mask of the doors to connect

struct Actions {
    std::string xpilotCmd;           // one of xPilot's commands, pressed once (from SimState::xpilotCmds)
    struct AcarsOut { std::string to, type, packet; };
    std::vector<AcarsOut> acarsOut;   // ACARS messages to send now (from acarsFrom, with the logon code in Settings, Accounts)
    std::string acarsFrom;           // the callsign ACARS uses; empty: no polling (no logon code, no callsign, or the app not installed)
    std::string localForget;      // Local Connect: a paired device removed (its name)
    bool localPairDeny = false;   // Local Connect: the device asking to pair is turned away
    int ground = GA_NONE;
    int groundIndex = 0;          // which door (GA_PAX_DOOR, GA_CARGO_DOOR, GA_JETWAY_DOOR); GA_CABIN_LIGHT: the level, 0-100 %
    std::string metarSearch;      // look this airport's METAR up (the Weather page's search)
    // the browser: shown this frame (start it if it is not running), where the page is (layout units) and what to send it
    struct WebEvent { int type; float x, y; int code; int code2 = 0; int ctrl = 0; };   // type: an xptb::CmdType (mouse, wheel, char, key); a wheel's code2: across, ctrl: Ctrl held (a PDF zooms)
    bool webShown = false, webRetry = false;
    float webX = 0, webY = 0, webW = 0, webH = 0;
    std::vector<WebEvent> web;
    std::string webNavigate;
    std::string webFind;             // text to find in the shown page (the Dispatch app: in the briefing PDF)
    int webNav = 0;               // 1 back, 2 forward, 3 reload, 4 stop
    bool webTabNew = false;       // open a tab (at webTabUrl, or blank) in group webTabGroup, and show it
    int webTabGroup = 0;
    int webZoom = 0;              // the shown page: +1 closer, -1 farther, 2 back to 100 %, 3 to webZoomPct
    int webZoomPct = 100;
    int webVolume = -1;           // the Browser's media volume, 0..100, when changed (-1 none)
    int webEdit = 0;              // the page: 1 copy, 2 cut, 3 paste, 4 select all (0 none)
    bool paste = false;           // Paste on the keyboard: the clipboard's text into the tablet's own text box (pasteText)
    float mediaPlayerVol = -1;    // the player's own volume set (0..1), -1 none
    float mediaMasterVol = -1;    // the computer's volume set (0..1), -1 none
    int mediaPlayerMute = -1, mediaMasterMute = -1;   // muted (1) or not (0) set by a tap on a slider's speaker, -1 none
    bool webExitFullscreen = false;
    std::string webTabUrl;
    int webTabSelect = 0, webTabClose = 0;   // a tab's id: show it, close it (0: none)
    // the Map page: shown this frame, its centre, and the airports to have ready around it
    bool mapShown = false, mapLayouts = false;
    float mapPointMinFt = 0;      // the map's airport dots: only airports with a runway at least this long (the bigger ones further out)
    // the Airports page: list airports matching this text ("" with airportsShown: the nearest), or read one in full
    bool airportsShown = false;
    bool backgroundsList = false; // list the backgrounds folder again
    std::string backgroundWanted; // the picture the theme shown wants ("" none)
    double com1Standby = 0;       // tune COM1's standby to this (MHz), 0 none
    std::string airportSearch;    // sent when it changes
    std::string airportOpen;      // the airport to show
    std::string navSearch;        // the Navigation page's search (sent each frame while it is shown; the host looks when it changes)
    // the Documents page: list the folders (again), show a picture
    bool docsList = false;
    std::string trafficSelected;  // the Map's traffic card is open on this call sign (look it up on VATSIM)
    bool cfSignIn = false, cfSignOut = false, cfSignInCancel = false;   // ChartFox: sign in (its page in the Charts page), out, give up
    std::string cfAirport;        // ChartFox: list this airport's charts
    std::string cfOpen;           // ChartFox: this chart's file, to show
    std::string cfMap;            // ChartFox: put this (geo-referenced) chart on the Map
    // PDFs drawn by the tablet: documents to open (keys) or close, and the pages wanted on screen this frame
    struct PdfWant { std::string key; int page = 1, level = 0; bool night = false; };
    std::vector<std::string> pdfOpen, pdfClose;
    std::vector<PdfWant> pdfWant;
    std::string cfReportChart;    // ChartFox: report a problem with this chart (cfReportIssue: chartfox::Issue; cfReportText: the pilot's words)
    int cfReportIssue = 0;
    std::string cfReportText;
    bool planImport = false;      // fetch the SimBrief plan (with the saved name / ID) into the preview
    bool planAccept = false;      // the preview's Import: it becomes the flight plan
    bool planDismiss = false;
    bool planReview = false;      // open the window again on the plan dismissed     // the preview's Dismiss: it goes, the flight plan stays as it was
    bool planClear = false;       // forget it
    bool planDivert = false;      // a diversion: SimBrief's latest plan, taken from where the aircraft is (Undo goes back)
    bool planUndoDivert = false;
    bool planDivertAlt = false;   // a diversion to the plan's alternate (no new SimBrief plan): direct from where the aircraft is
    // a procedure changed on the Flight Plan page (procValue: the runway, procedure or transition; "" none / auto)
    enum { PE_NONE, PE_DEP_RWY, PE_SID, PE_SID_TRANS, PE_ARR_RWY, PE_STAR, PE_STAR_TRANS, PE_APPROACH, PE_RESET };
    int procEdit = PE_NONE;
    std::string procValue;
    bool dataShown = false;       // Settings' Data page is on the screen (its facts and the cache's size are read only then)
    bool clearTileCache = false;  // delete what's kept on disk that can be downloaded again (Clear Cache): map tiles, FAA airspace, VATSIM boundaries, OurAirports
    bool resetBrowserData = false;   // the browser's profile (logins, cookies, history, cache): stopped, deleted, started afresh
    std::string docOpen;
    int media = 0;                // the media player: 1 play / pause, 2 previous, 3 next
    double mediaSeek = -1;        // move the track to this point (seconds); -1: no
    double mapLat = 0, mapLon = 0, mapLayoutNm = 0, mapPointNm = 0;
    double mapNavNm = 0, mapFixNm = 0;   // navaids and fixes to have ready around the centre (0: none)
};

Fonts loadFonts(float pixelScale);   // (re)builds the font atlas for this many pixels per layout unit
void applyStyle();
void build(const Fonts& f, const SimState& s, float w, float h, Actions& act);   // one frame of the tablet, w x h layout units

// The part of the screen another plugin draws (WXPlane on the Weather page), and the pointer in it. In layout units.
struct EmbedArea {
    bool active = false;
    int owner = 0;                  // who draws there: 0 WXPlane (the Weather page), 1 XGSE (the GSE page)
    float x = 0, y = 0, w = 0, h = 0;
    float mx = -1e9f, my = -1e9f;   // the pointer, from the area's top-left corner; far outside when not over it
    bool down = false;
    float wheel = 0;
    float visH = 0;                 // drawn only this far down (the tablet's keys under it); 0 all of it
};
std::vector<unsigned> takeWxKeys();   // the keys typed for WXPlane's text field since the last call (wxplane_embed.h's codes)
const EmbedArea& embedArea();   // as of the last build()

// The aircraft top views (the plugin's shapes/aircraft_shapes.txt, from AircraftShapesSVG): the file's text. Returns how many
// shapes were read; types without one are drawn from their measurements instead.
int loadShapes(const std::string& text);
bool hasShape(const std::string& icao);
void setBattery(float pct);
// The bundled checklists' lines for one aircraft: a line "[TAGS] item | value" is kept when a tag is its ICAO type or its engine
std::string checklistFor(const std::string& text, const std::string& icao, const std::string& engine);   // the tablet's battery level (the emulators' test controls)   // a drawing for this type (its own, or its family's)

int currentApp();
bool browserBarsHidden();
int localRefreshRate();   // Local Connect's pictures a second: the tablet's frame rate (Settings, Performance), 15 to 60
int tabletFrameCap();
int tabletQuietCap();   // a lower rate for now (the Map far out and nothing moving it: 10 a second), else 0; any press goes back to the usual rate
float mapNightLevel(const SimState& s);   // Display, Map Display: how dark the street map is (Light 0, Dark 1, Auto with the daylight)
bool mapChartsDark(const SimState& s);    // the charts on the Map drawn in night colours: the street map dark (as Map Display sets it)
bool onScreenKeyboardUp();  // the tablet's on-screen keyboard shown (the tests)
void chartTabsClear();    // the Charts app's tabs all closed, as if none were opened (the tests' pictures)
bool pictureCacheOn();     // Settings, Performance: the tablet's picture kept between its own frames (see plugin.cpp, picturePrepare)     // the tablet's most frames a second (Settings, Performance); 0 every frame
std::string localThemeJson();   // the tablet's theme colours as JSON (Local Connect's page follows them)
void themeColors(unsigned& accentRgb, unsigned& skyRgb);   // for XGSE (xgse_embed.h): the accent, and the bottom of the background, 0xRRGGBB
// The pointer (the sim's mouse, a finger, a paired device): queued, and fed to Dear ImGui a step a frame, so that a press always
// finds the pointer on its spot the frame before (call pumpPointer before NewFrame)
void queuePointer(float x, float y, int down);   // down: -1 a move, 1 pressed, 0 released
void pumpPointer();
bool pointerPending();   // a press or release still waits in the queue
void setTouchInput(bool on);   // the pointer is a finger (the map's cards then open on a double tap)
// The browser's address bar is taking typed keys (the floating window's keyboard goes there instead of to the page).
bool webTypingAddress();
bool webTyping();
int chimeSeq();               // counted up for each notification chime: the host plays it (at settings().notifyVolume) when it changes            // a web page's text field has the keyboard (its keys go to the page)
// Something on the tablet is taking typed keys (the address bar, a note, a search): the floating window's keyboard goes there.
bool tabletTyping();
bool simbriefIdTyping();   // the SimBrief pilot ID is being typed (no check of SimBrief meanwhile)
// A C++ error was caught while the tablet's page was built: the page is closed (home again, the keys put away), told once a minute.
void recoverAfterError();
bool gameWantsKeys();                    // 2048's board was pressed: W A S D and the arrows play it
void gameKey(int dir);                   // a move for it: 0 left, 1 right, 2 up, 3 down
bool arcadeOnScreen();                  // an arcade game is showing (its picture changes every frame)
void gameKeyEvent(int key, bool down);  // the arcade games: 0 left, 1 right, 2 up, 3 down, 4 the action (Space), pressed or let go
void tabletKey(int code, bool isChar);   // code: a character, or 8 (back) / 13 (enter)
// The Notes page's contents, kept between sessions by the host
std::string logbookToText();   // the logbook's flights, one a line (saved by the host: Output/XPTablet/logbook.txt)
void logbookFromText(const std::string& text);
bool takeLogbookChanged();
void setSeasonalPreview(bool all);
int settingsTabShown();   // the Settings page's tab (for the tests)
void celebrate(int which);   // the midnight celebration now: 0 New Year, 1 Christmas (it starts by itself at midnight; this is for a preview)
bool celebrationShown();     // it is up (it stays until its Dismiss button is pressed)
void pasteText(const std::string& text);   // typed into the text box being typed in (the tablet's own, or the address bar)
std::string typedText();                   // what that box holds (for copying it)
void clearTyped();                         // emptied (a cut)
void setDeviceInput(bool on);   // a Local Connect device is working the tablet now (its keyboard choice applies)
bool deviceKeysWanted();        // typing now, from a device that uses its own keyboard (the device raises it)
unsigned settingsReveal();   // which of Settings' hidden fields are shown now (a bit each: SimBrief, Hoppie, Volanta, Local Connect's address)
bool seasonalOnDate(int theme, int year, int month, int day);   // seasonal theme n (0 New Year .. 15 Breast Cancer Awareness) on that date
const char* seasonalName(int theme);   // every seasonal colour theme offered whatever the date (the browser emulator)
// A Custom background's colours, from its pixels (RGBA): its average made deeper (the background), and its most striking colour made
// bright and clear enough for buttons and switches (the accent). Shared by the plugin and the emulator.
void pictureColors(const unsigned char* rgba, int w, int h, int& average, int& accent);
int documentTurns(const std::string& key);   // a document's or chart's quarter turns clockwise (Rotate): by its path, "cf:<id>", "dsp:<address>"
std::string notesToText();
void notesFromText(const std::string& text);
bool takeNotesChanged();
// Open the Map page centred on a place (the Airports page's "Show on map")
void showOnMap(double lat, double lon);
ImVec2 mapCardClose();    // where the open card's X is
ImVec2 mapCardButton();   // where the Map card's button was last drawn (-1, -1: none yet)
std::vector<ImVec2> mapCardRows();   // where the open card's rows that open another card are (style 7: an airspace)
void holdEntryNow(float& arrive, int& entry);   // the Holds page's entry as last drawn: the heading it reaches the fix on, and which entry
bool holdFixAt(double& lat, double& lon);
bool faaInside(const FaaArea& a, double lat, double lon);   // inside an FAA area's rings (a hole's inside not)
size_t acarsLogSize();   // the ACARS page's messages (the tests)
void acarsReset();   // a new flight: the ACARS log, CPDLC logon and fields start over (the host empties SimState::acars.inbox with it)   // the Holds page's fix as last found (a radial and distance's worked out): false for none
double holdTimerLeft();   // the Holds page's hold timer: seconds left while it runs, else -1
double timerLeft();       // the Timers app's timer: seconds left while it runs, else -1
bool holdShownOnMap();   // the Holds app's hold is on the Map (its Show On Map; off by its x there, or Hide From Map)
// AviTab's map commands and datarefs: 0 zoom in, 1 zoom out, 2 recentre, 3 pan left, 4 right, 5 up, 6 down
void mapCommand(int what);
void mapView(double& lat, double& lon, int& zoom, float& verticalRangeNm);
// The Documents page, showing one folder ("This aircraft" for AviTab/app_plane_manual), or all ("")
void openDocuments(const std::string& folder);
void webAddressKey(int code, bool isChar);   // code: a character, or 8 (back) / 13 (enter)
void openApp(int app);   // APP_HOME: the home screen
const char* appName(int app);                // the icon's label (Charts and Live Map carry their provider's name)
// the home screen's places hold an app, a folder (kFolder0 + its index) or a widget (kWidget0 + its kind), or -1 (free)
constexpr int kFolder0 = 1000, kWidget0 = 2000;
enum WidgetKind { W_WEATHER, W_FLIGHT, W_MEDIA, W_FPS, W_VOLANTA, W_COUNT };
bool appInstalled(int app);
void layoutHome();
void pushInWidget(int widget, int start, int cap);   // a widget at the start of a page, what was there moved on after it (the + menu's Add Widget)                       // the home screen's places put in order (as it is drawn)               // an App Store app is on the home screen only once installed
bool appVisible(int app);                 // on the home screen (web app icons can be switched off)
std::vector<std::pair<int, int>> wrapLines(struct ImFont* font, float px, const std::string& v, float wrapW);   // a typed text's lines (the tests)
void mapSelect(int kind, const std::string& key);
int mapSelectedKind(std::string* key = nullptr);   // what the map has selected (its card open): 0 nothing, 8 a helipad...
void openDispatchFromPlan();
std::string navlogCorrection(const FlightPlan::Leg& l);   // the navlog's wind correction: "R5", "L3", "0", "-" (none given)
std::string navlogWind(const FlightPlan::Leg& l);         // "220/42" (from, true / knots), "-"
std::string navlogDegrees(int d);                         // "095", "-"
bool tabletPoweredOn();   // the tablet is on (not switched off, not flat): only then does it lower or pause media, or make sounds   // the Dispatch page, as the Flight Plan's Briefing PDF opens it (for the tests)   // opens the map's card for an item (for the tests)
int touchTestCount();                     // marks in the Settings touch test (for the tests)
const char* browserUrl();                 // the address the web page shows
bool browserChrome();                     // the full browser (address bar, bookmarks) rather than a web app's own page

bool trafficInRA(const MapState& m, const MapState::Traffic& t);
int trafficThreat(const MapState& m, const MapState::Traffic& t);   // 0 none, 1 TCAS TA, 2 TCAS RA, 3 runway collision (the tests)
int powerState();
void notify(const std::string& title, const std::string& body, int app);   // a notification (a banner, then the pull-down's list); tapping opens app
int notificationCount();
bool pullDownOpen();   // 0 on, 1 fading off, 2 off, 3 starting, 4 waking   // TCAS RA range (or about to collide): drawn pulsing red

} // namespace xpt
