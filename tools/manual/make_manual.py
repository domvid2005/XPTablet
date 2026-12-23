#!/usr/bin/env python3
# The XPTablet user manual (assets/docs/XPTablet_User_Manual.pdf): HTML printed to PDF by Chrome (Playwright)
import html, sys
from playwright.sync_api import sync_playwright

# Run after ui_shot (its pictures in /tmp/shots): python3 tools/manual/make_manual.py assets/docs/XPTablet_User_Manual.pdf
import os
HERE = os.path.dirname(os.path.abspath(__file__))
SH = "/tmp/shots"
FONTS = os.path.join(HERE, "..", "..", "third_party", "fonts")
OUT = sys.argv[1] if len(sys.argv) > 1 else "/home/claude/manual/XPTablet_User_Manual.pdf"
VERSION = "2.1.2"

def esc(t): return html.escape(t, quote=False)
def md(t):   # **bold**, `code`
    import re
    t = esc(t)
    t = re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", t)
    t = re.sub(r"`(.+?)`", r"<code>\1</code>", t)
    return t

parts = []
def h1(t): parts.append(f"<h1>{esc(t)}</h1>")
def h2(t): parts.append(f"<h2>{esc(t)}</h2>")
def h3(t): parts.append(f"<h3>{esc(t)}</h3>")
def p(t): parts.append(f"<p>{md(t)}</p>")
def ul(*items): parts.append("<ul>" + "".join(f"<li>{md(i)}</li>" for i in items) + "</ul>")
def ol(*items): parts.append("<ol>" + "".join(f"<li>{md(i)}</li>" for i in items) + "</ol>")
def img(name, cap=None, path=None):
    src = path or f"{SH}/tablet_{name}.png"
    c = f"<figcaption>{md(cap)}</figcaption>" if cap else ""
    parts.append(f'<figure><img src="file://{src}">{c}</figure>')
def table(head, rows):
    h = "".join(f"<th>{esc(x)}</th>" for x in head)
    r = "".join("<tr>" + "".join(f"<td>{md(x)}</td>" for x in row) + "</tr>" for row in rows)
    parts.append(f"<table><thead><tr>{h}</tr></thead><tbody>{r}</tbody></table>")
def pre(t): parts.append(f"<pre>{esc(t)}</pre>")
def br(): parts.append('<div class="pb"></div>')

# ---------------------------------------------------------------------------------------------------------------------------------
parts.append('<div class="title">XPTablet User Manual</div><div class="sub">Version ' + VERSION + ' · December 2026 · Alpine Aviation</div>')
h1("Welcome")
p("XPTablet is a free cockpit tablet for X-Plane 12 by Alpine Aviation: a moving map with live traffic, ChartFox charts with "
  "your aircraft on them, airports, your SimBrief flight, weather, jetways and pushback, checklists and your music, all in one "
  "place. This manual covers version " + VERSION + ".")
img("", path=os.path.join(HERE, "intro.png"))
p("You need X-Plane 12 on Windows, macOS or Linux. Nothing else is required. These add-ons and accounts are used when you have them:")
table(["Add-on or account", "What it adds to the tablet"], [
    ["ChartFox account (free)", "Charts for any airport, with your aircraft on them and on the Map"],
    ["SimBrief Pilot ID", "Your flight plan, route on the map, and the Dispatch briefing"],
    ["openSAM", "Jetways you connect door by door"],
    ["BetterPushback", "Pushback from the GSE page"],
    ["xPilot", "VATSIM buttons for its windows and labels"],
    ["WXPlane", "WXPlane's weather page in place of the Weather app"],
    ["Hoppie logon code", "ACARS: CPDLC, clearances and telex"],
    ["Navigraph AIRAC in Custom Data", "Current navaids and procedures on the map"],
])
p("XPTablet is for flight simulation only. Never use it for real-world navigation.")

h1("Getting Started")
p("Copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/` and start X-Plane: the tablet appears by itself on any aircraft built for AviTab.")
h2("Install")
ol("Download XPTablet from its X-Plane.org page or github.com/domvid2005/XPTablet/releases, and unzip it.",
   "Copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`.",
   "Start X-Plane and load a flight.")
h2("Updates")
p("XPTablet works with the SkunkCrafts Updater: add it there to install it and keep it up to date. Once a session, the tablet "
  "checks for a newer version and, if there is one, sends a notification.")
h2("Where the tablet appears")
ul("**Aircraft with an AviTab tablet:** XPTablet is on that tablet in the cockpit, in exactly the area AviTab uses. Nothing in the aircraft needs to change.",
   "**Every other aircraft:** open the floating window from the menu **Plugins > XPTablet**, or bind a key or button to the command `XPTablet/toggle_tablet`. The window also works in VR, and opens again where you left it, at the same size.",
   "**Giving an aircraft's tablet back:** some aircraft have pages of their own on their tablet. Settings > General > **Give This Aircraft's Tablet Back** (or untick **Show On This Aircraft's Tablet** in Plugins > XPTablet) leaves the cockpit tablet to the aircraft; XPTablet stays in its window. It is remembered for each aircraft.",
   "**If AviTab is installed:** the two cannot share the cockpit tablet. XPTablet leaves it to AviTab and runs in its window only. To use XPTablet in the cockpit, move the `AviTab` folder out of `Resources/plugins`.")
h2("The status bar")
p("The bar along the top of every screen is always there.")
table(["Where", "What it shows", "Tap it to"], [
    ["Power symbol, far left", "", "Turn the tablet off. Tap the dark screen to turn it on again"],
    ["Clock", "Zulu or local time", "Switch between Zulu and local time"],
    ["XPTablet logo, middle", "", "Pull down from it for media, brightness and notifications"],
    ["Aircraft type", "The aircraft you are flying", ""],
    ["Battery, far right", "The tablet's charge", "Plug in or unplug the charger"],
])
p("The battery runs down while the screen is on: about 2 hours at full brightness and about 5 at the dimmest. Alerts come at 20% "
  "and 10%. When it is empty, tap the battery on the dark screen to plug in the charger. With a phone connected through Local "
  "Connect, the tablet can show the phone's own battery instead.")
h2("Using it with a mouse, VR controller or touch")
ul("**Tap:** click or touch.",
   "**Hold:** keep the button pressed for about a second (used on the home screen and on custom themes).",
   "**Drag:** press and move. Lists, web pages, charts and the map scroll this way.",
   "**Back:** the arrow at the top left of every app returns to the previous page or the home screen.")

br()
h1("The Home Screen")
p("The home screen holds your apps and widgets on pages, with the favorites bar along the bottom on every page. Tap an app to open it. "
  "Drag left or right to change page, or tap the dots above the favorites bar to jump to one.")
img("home_widgets2")
h2("Arranging apps")
p("Hold any app for about a second to start arranging. The apps wiggle, and these buttons appear along the bottom:")
ul("**Move an app:** drag it to a new place or onto another page.",
   "**+ (bottom left):** opens **New Folder** and **Add Widget**.",
   "**Make a folder:** drag an app onto the + button while it shows New Folder, or choose New Folder from its menu, then drag apps onto the folder.",
   "**Remove a widget or folder:** drag it onto the same button, which turns into a red Remove, Unpack or Delete. Unpacking puts the folder's apps back on the page.",
   "**Compress:** slides everything up to fill the empty places.",
   "**Done:** stops arranging.")
p("To add or remove apps themselves, use the App Store (see App Store, Browser and Web Apps).")
h2("The favorites bar")
p("The favorites bar is always centered and as wide as the apps in it, up to seven. While arranging, drag an app down onto the "
  "bar to add it, along the bar to reorder it, and off the bar to take it out.")
h2("Widgets")
p("Widgets show live information on the home screen. Add them from **+ > Add Widget** while arranging. Drop a widget where apps are "
  "and it takes their place: the apps move on to the next free places, onto a new page if needed. Other widgets stay where they are.")
table(["Widget", "Shows"], [
    ["Weather", "The temperature at the ground from the nearest airport's METAR (that airport is named beside the title), the wind, QNH or altimeter, and visibility, in the units airports there report in"],
    ["Flight (5 places wide)", "Your SimBrief flight and progress along it"],
    ["Now Playing", "What is playing on your computer"],
    ["Frame Rate", "X-Plane's frames per second"],
])
p("The Weather widget's temperature comes from the METAR of the nearest airport that reports, of the five nearest within 40 nm, "
  "looked at again every minute: X-Plane's own download (real weather on), or NOAA's when X-Plane has none or NOAA is chosen on the "
  "Weather page. Until there is one, it shows X-Plane's air at the aircraft brought down to the ground. North America shows the "
  "altimeter in inches and the visibility in statute miles (Mexico, Japan and South Korea use inches too); Russia and China give the "
  "wind in meters a second; elsewhere hectopascals and kilometers or meters.")
h2("The pull-down")
p("Drag down from the XPTablet logo at the top of the screen. The left side holds the media player, the volume sliders and "
  "brightness. The right side lists your notifications: tap one to open its page, or Clear All. Push the pull-down back up to close it.")
img("pulldown_media")

br()
h1("Settings")
p("Open the Settings app and pick a page from the list on the left. Every change is saved as you make it.")
img("settings_display")
table(["Page", "What you set there"], [
    ["General", "A shortcut to the App Store, the tablet's status (version, aircraft, where it is shown, WXPlane found), Give This Aircraft's Tablet Back, and a touch test area"],
    ["Display", "Brightness and Auto Dim, Zulu or local clock, Map Display (Light, Dark or Auto), on-screen or physical keyboard, color theme, seasonal themes, Theme-Colored Apps"],
    ["Notifications", "Notifications on or off, which alerts you get (TCAS, new SimBrief plan, VATSIM ATC online), the chime volume and a test button"],
    ["Media", "Media controls on or off, what happens to your music when the radio receives or transmits, and (Windows) which sound output the PC slider controls"],
    ["Local Connect", "Using the tablet on a phone or iPad (see Local Connect)"],
    ["Performance", "The tablet's frame rate, Cached Picture, closing web pages you are not using, Reduced Memory Use, and VR's settings"],
    ["Accounts", "Your SimBrief Pilot ID (typed on a number keypad) and your Hoppie ACARS logon code"],
    ["Data", "Where the airport, navaid and map data comes from, and how much is kept; Clear Cache (everything downloaded: map tiles, the FAA's charts and airspace, VATSIM boundaries, airport facts, got again as needed), Reset Browser Data, and Reset All"],
    ["Credits", "Who made the parts XPTablet uses, and their licenses"],
])
h2("Map Display")
p("**Light** and **Dark** choose the street map's colors; **Auto** fades it to Dark with the daylight, as Auto Dim does. Charts lying "
  "on the Map follow it: with a dark map they are drawn with dark paper and light ink.")
h2("Themes")
p("On the Display page, tap a color under Color Theme: Ocean, Lavender, Dusk, Sunset, Amber, Noir or Cloud.")
ul("**Custom 1, 2 and 3:** hold one to choose its background and accent colors, or a background picture. Each color has a ring of hues with a triangle inside: drag on the ring for the hue, and in the triangle for how strong and how bright it is. Under each are eight ready colors and the color's hex code, which you can type. **Reset** returns it to the colors picked for you. The best picture size is 1600 x 960 pixels; put your pictures in the plugin's `backgrounds` folder.",
   "**Seasonal:** when a holiday or season comes round, its theme appears under Seasonal for as long as it lasts. Tap it to use it.",
   "**Theme-Colored Apps:** colors the built-in app icons to match the theme. Apps with their own logo (ChartFox, SimBrief and others) keep their colors.")
h2("Media and the radio")
p("Under When The Radios Receive Or Transmit, choose No Change, Lower Media or Pause Media. With Lower Media, the two sliders set how "
  "quiet the music gets while receiving and while transmitting. Paused music plays again when the radio is quiet. Under Computer Volume "
  "Output (Windows), choose which sound output the PC slider changes; with Voicemeeter or another mixer, choose the speakers or headset "
  "your sound actually comes out of.")
h2("Performance")
ul("**Tablet Frame Rate:** 15, 20, 30, 60 or Max (30 to start with). Lower leaves more of the computer to X-Plane. Phones and iPads on Local Connect get the same rate.",
   "**Cached Picture:** the tablet is drawn once into a picture each time it changes, and X-Plane shows that picture. Turn it off only if the tablet ever looks wrong.",
   "**Close Unused Web Pages:** Never, or after 5, 15 or 30 minutes. Web pages are always paused while not on screen; this closes them once none has been seen that long, unless one is playing sound. Sites stay signed in.",
   "**Reduced Memory Use:** keeps fewer map pictures, and puts the map's navaids, fixes and airways away when the Map has not been used for 5 minutes.")
h2("VR")
p("Point at the tablet with a controller and pull the trigger, or use X-Plane's VR mouse cursor and click. With the VR mouse cursor on, "
  "X-Plane points with the mouse, not the controller's laser: to use the controllers alone, switch the VR mouse cursor off in X-Plane's "
  "Settings > VR Hardware. These settings are under Performance:")
ul("**VR Mouse Clicks:** the mouse's left button presses the aircraft's own tablet (Windows, and Linux). You can also bind any button or key to the command `XPTablet/click_left`.",
   "**VR Window Sharpness:** how finely the floating window is drawn in VR. Sharp to start with; Sharpest takes more of the graphics card.",
   "**VR Window Size:** Default leaves X-Plane's size; Large and Largest open it bigger, with more detail.",
   "**Larger Web Pages In VR:** Navigraph and other web pages start larger, so their text can be read. Tap the zoom % on a page to set your own.")
p("The aircraft's own tablet can only be as sharp as the picture its maker gave it. For small text, the floating window (Plugins > XPTablet) reads better.")
p("**Data > Reset All** puts every setting back to its default. Tap it twice to confirm.")

br()
h1("Map")
p("The Map app shows your aircraft in the middle, with range rings, traffic, airports and your route around it. Tap anything on it for its details.")
img("map_traffic_crowd")
h2("Moving around")
ul("**Zoom:** the - and + buttons at the bottom left, or the mouse wheel. The number between them is the range of the outer ring.",
   "**Pan:** drag the map. **Center On Aircraft** brings it back.",
   "**North Lock / Heading Lock:** tap to turn the map with your heading, and again to keep north up.",
   "**Map, Satellite, No Map:** the picture under everything. Street map and satellite pictures are downloaded once and kept for a month.",
   "**Time box (top left):** tap to switch the clock between Zulu and local time at the aircraft.")
h2("What the map shows")
p("The buttons on the left open a menu of check boxes. All and Clear tick or untick the whole menu.")
table(["Menu", "Choices"], [
    ["Navigation", "Airports And Taxiways, Parking Spaces, Best Runway (Wind), ILS, Navaids, Waypoints (GPS), Flight Plan Route, SID, STAR And Approach, Range Rings"],
    ["Traffic", "Show Traffic, Trail When Selected, Filed Route When Selected; Source (Nearby, or + VATSIM World), Range and Altitude limits"],
    ["Features", "My Breadcrumbs, Coastlines And Borders, Time Zones, Daylight"],
    ["Airspace", "Class B, Class C, Class D, Class E (Surface And 700 Ft), Restricted And Prohibited, MOA, Warning And Alert, TFR, Altitudes On Class B, C And D (the FAA's, for the United States); VATSIM Airspaces And ATC (worldwide)"],
    ["Sectionals", "Sectional, Terminal Area (Over Sectional), IFR Low, IFR High: the FAA's charts of the United States over the map. A terminal area chart can go over the sectional; the rest are one at a time, the others greyed out. Sectionals and IFR low show out to the 320 nm range, IFR high to 640 nm, terminal area charts to about 40 nm; further out, the Map says to zoom in. A dark map stays dark, with the chart dimmed to match. Kept two weeks, so new charts come through"],
    ["Charts", "The ChartFox charts on the Map (see ChartFox, below)"],
])
h2("Airspace")
p("The **Airspace** menu draws the FAA's airspace the way a sectional does: Class B solid blue, Class C solid magenta, Class D dashed "
  "blue; Class E to the surface dashed magenta, and Class E from 700 ft (the transition areas round airports with instrument approaches) as a shaded magenta band inside its edge, on one switch, Class E (pieces that join, as an extension to its circle, drawn as one); and Class E from 1,200 ft or higher with a shaded blue band (outside that edge, Class G goes up to 14,500 ft MSL, as in much of Alaska and the West), shown with any class of airspace on, from far out; Restricted, Prohibited, Warning and Danger areas blue with ticks along the inside of "
  "their edge, MOAs and Alert areas magenta; TFRs red. Close in, Class B and C shelves show their ceiling and floor in hundreds of feet "
  "(100/30: 10,000 ft down to 3,000 ft), and Class D its ceiling [25]. A ceiling up to, but not including, a shelf's floor shows as "
  "its last foot: [2,999] for a Class D under a Class B shelf at 3,000 ft.")
p("Tap inside one for its card: its name, floor and ceiling, hours, controlling agency, and the rules in it: how to enter, the "
  "equipment, the speed limit and the VFR cloud and visibility minimums. A TFR's card gives its NOTAM; read the NOTAM for its "
  "altitudes and times. Anything else at the same spot is listed under Also Here: tap a row to open that one (the "
  "Class D under a Class B shelf), or tap the same spot on the Map again. An airport's card lists its own airspace the same way, and "
  "draws it in the accent.")
p("It covers the United States and its territories, all of it at once, at every zoom (Class D and E from about 100 nm in). It's "
  "downloaded the first time, and again every 28 days; TFRs are checked every 15 minutes. It's for flight simulation only.")
img("map_faa_airspace_under", "The Class D under a Class B shelf, tapped again")
img("map_faa_airspace", "Class C, Class D, a Restricted Area, a MOA and a TFR")
img("map_faa_airspace_card", "A Restricted Area's card")
h2("Traffic")
p("X-Plane's own traffic and VATSIM pilots appear as their own aircraft type, with their callsign, type and height above or below you "
  "(+35 = 3,500 ft above). Tap one to open its card: altitude, speed, heading, vertical speed, distance, and for VATSIM pilots their "
  "name, rating, server and squawk. With Trail When Selected and Filed Route When Selected ticked, the selected aircraft also shows "
  "where it has been and where it is going.")
p("Traffic is colored by how close it is, the way TCAS judges it: by the time to the closest point as well as height and distance. "
  "Only traffic within 6 nm is colored, and only traffic within 3 nm can be a resolution advisory: those aircraft turn red, and a "
  "notification can open the Map for you.")
h2("Airports, stands and parking")
p("Zoom in on an airport to see its runways, taxiways, stands and helipads. Tap an airport dot for its card, with Open In Airports "
  "for the full details; tap the headset beside any frequency on a card to put it in COM1 standby. Every runway lined up with the "
  "best one for the wind is outlined green.")
p("Tap a stand (or its name) to see its size, what it is for and which airlines use it. Tap **Select Parking** to mark it as your "
  "stand; it stays highlighted until you tap **Clear Parking**. The departure and arrival gates you set in Flight Plan show in green.")
img("map_gate")
h2("Route and procedures")
p("With a SimBrief flight loaded, the map draws your route with each fix named once, plus the SID, STAR and approach in their own colors.")
img("map_procedures")
h2("VATSIM airspace")
p("With **VATSIM Airspaces And ATC** ticked (in the Airspace menu), VATSIM's center and approach areas are drawn, green with their "
  "callsign where a controller is online, and each airport with controllers online gets a badge of letters (D Delivery, G Ground, T "
  "Tower, A Approach, I its ATIS). Tap a label or badge for the controller, frequency, time online and their message.")
h2("Taxi Guide")
p("At an airport, tap **Taxi Guide** (above the zoom buttons).")
ul("**Plan the taxi:** tap the runway near the end you take off from, a stand or a taxiway, and the tablet draws the shortest route along the airport's taxiways, with as few runway crossings as it can. Every runway on the way gets a red Hold Short bar.",
   "**Intersection departures:** with a runway picked, choose Full Length or an intersection (\"At A3\").",
   "**Type ATC's route:** tap **Type ATC Route** and type it as it was given, in any order and case: \"taxi to runway 10L via B3 B A2 A A1, hold short 10R\". Typos and spacing are put right against the airport's own taxiway names; the page shows what it read, and marks any guess in amber.",
   "**Standard taxi routes:** where an airport publishes them (Phoenix, Denver, Los Angeles, Porto and Bermuda), they are offered in the panel and understood when typed (\"via South Route\").",
   "**Follow it:** **Start Taxi Guidance** turns the Map track up and close in on your aircraft. It shows the next turn and how far, each hold short as you come to it, your ground speed, and the distance and time left. It warns you when you are too fast into a turn, and offers a reroute if you leave the route. **Overview** and **End Guidance** are on its card.")
img("map_taxi_plan", "Planning the route")
img("map_taxi_guide_turn", "Following it turn by turn")
p("Green is what the scenery has; amber is the tablet's best guess, where the scenery is out of date. Each guess is explained in the panel, so you can check it against the chart.")

br()
h1("ChartFox")
p("ChartFox is built into XPTablet, as an official integration: free charts for any airport, in the tablet itself. Get ChartFox "
  "from the App Store (Charts) if it is not on your home screen.")
h2("Signing in")
ol("Open ChartFox and tap **Sign In With ChartFox**.",
   "ChartFox's own sign-in page opens in the app. Sign in with your free ChartFox account (or create one there).",
   "You're back in the app, signed in. XPTablet never sees your password: it keeps only the sign-in ChartFox gives back, on this computer, and renews it by itself.")
p("**Sign Out** is at the bottom of the chart list.")
h2("Finding a chart")
p("Your flight plan's departure and arrival (and alternate) are a tap away at the top of the list, the departure's charts shown first "
  "while you are on the ground there; type any other airport's code in the box beside them. Without a plan, the nearest airport is shown.")
p("Charts are sorted into **Ground**, **SID**, **STAR**, **Appr** and **Other**. The charts for your planned runway, SID, STAR or "
  "approach come first, marked **Planned**. Tap a chart to open it beside the list.")
img("promo_charts_sjc12r", "San Jose's RNAV (GPS) Y RWY 12R, planned, open beside the list")
h2("Reading a chart")
ul("**Tabs:** up to 8 charts open at once, each in a tab above the chart; the x closes one. With more than fit, drag the row or use its arrows.",
   "**Zoom:** - and +, or the mouse wheel; drag to move the chart. **Fit** shows the whole page. Each page is drawn again, sharper, as you zoom in.",
   "**Aircraft:** shows or hides your aircraft on the chart (grey: hidden). The choice is remembered.",
   "**Center On Aircraft** (top right of the chart, as on the Map): keeps your aircraft in the middle, zoomed in, until you drag the chart.",
   "**Night:** dark paper and light ink, the chart's colors kept. The choice is remembered.",
   "**Rotate** (the page with an arrow): turns the chart a quarter turn clockwise each time you press it; your aircraft turns with it. The chart on the Map isn't affected.",
   "**On Map:** puts the chart on the Map (see below).",
   "Charts of several pages scroll, with the page number shown. The chart's source is credited under it.")
h2("Your aircraft on the chart")
p("Charts that can be placed (airport diagrams and approach charts) show your aircraft on them, turned to your heading, in your "
  "aircraft type's own outline. ChartFox has position data for many charts; the others are placed by XPTablet itself (below).")
img("promo_charts_sjc12r_aircraft", "Center On Aircraft: the chart follows you, on final for 12R")
h2("Charts on the Map")
p("**On Map**, above a chart, lays it over the Map in its place, under your route, the traffic and your aircraft, and takes you to the "
  "Map, centered on the chart. **Back** returns to ChartFox. One chart shows at a time: swipe its name at the top of the Map, or use its "
  "arrows, to go through the charts you have open; its x takes that chart off.")
img("", "San Jose's ILS 12R on the Map", path=os.path.join(HERE, "map_chartfox.png"))
p("The Map's **Charts** menu has **Open ChartFox**, the charts on the Map (Show The Chart hides or shows it; tap one to show it), and "
  "**Add Charts** for the departure's, the arrival's or any airport's charts. The Map's list always matches the charts open in "
  "ChartFox. With Map Display set to Dark (or Auto after dark), the chart on the Map is drawn in night colors.")
img("map_charts_queue")
h2("Charts placed by XPTablet")
p("Where ChartFox has no position data for a chart, XPTablet places it itself, and the chart is marked **Approx.**:")
ul("**Airport diagrams** by their runways as drawn, matched to X-Plane's own runways, with their runway numbers and latitude and longitude labels to confirm it.",
   "**Approach charts** by their plan view's runways and their named fixes and navaids, matched to X-Plane's navigation data.")
p("A chart is placed only when enough of these agree; when two placings are equally strong, it isn't placed at all, rather than "
  "placed wrong. Where XPTablet can place a chart by its runways and ChartFox's position data puts it noticeably elsewhere, XPTablet's "
  "is used. Charts that aren't drawn to scale (most SIDs and STARs) are never placed.")
p("ChartFox's team can't fix where a chart sits on XPTablet's Map, since XPTablet places it. If one looks off, send its PDF from "
  "`Output/XPTablet/Chart Checks` (the 5 FAA charts you put on the Map last are kept there) to Alpine Aviation, with X-Plane's `Log.txt`.")

br()
h1("Airports")
p("The Airports app finds any airport and lists everything you need to call it: frequencies, the latest METAR, live VATSIM controllers and the runways.")
img("airports_vatsim")
ol("Type an airport code or name in Search, or pick one from Nearest below it.",
   "The right side shows its name, place, elevation, and its distance and bearing from you.",
   "Scroll down for the CTAF, VATSIM controllers online, radio frequencies and runways (length, width and surface).",
   "Tap the headset beside any frequency to put it in COM1 standby. It lights up when it is set.",
   "Tap **Show On Map** to see the airport on the Map.")
p("The CTAF box says which frequency to use when the tower is closed. Airport facts come from OurAirports and are refreshed once a month.")

h1("Flight Plan and Dispatch")
p("Both apps read your latest SimBrief flight. Enter your SimBrief Pilot ID once under **Settings > Accounts**: it is the number under "
  "Account Settings on simbrief.com. Tap the field and type it on the keypad that opens, then tap Done.")
h2("Flight Plan")
p("Tap **Import From SimBrief** to fetch your latest flight. A preview shows the departure, destination, alternate and fuel; tap Import to load it.")
img("flightplan")
ul("**Route:** departure and arrival with runways, the route string, cruise level, distance, time en route, cost index, average wind and alternate.",
   "**Fuel and weights:** block, trip, reserve, alternate, taxi and extra fuel; zero fuel, takeoff and landing weights against their limits.",
   "**Navlog:** every fix with its airway, altitude, distance and time. **Headings** shows each leg's track, the heading to fly, the wind correction and the wind; **Times** goes back.",
   "**Progress:** in flight, a bar along the top shows how far along the route you are.")
table(["Button", "Does"], [
    ["Show On Map", "Opens the Map with your route"],
    ["Briefing PDF", "Opens the briefing in the Dispatch app"],
    ["Divert", "Divert to your alternate, direct from where you are, or to SimBrief's latest plan. Undo Divert goes back to the plan before"],
    ["Clear", "Removes the flight from the tablet"],
    ["Import From SimBrief", "Loads your latest SimBrief flight"],
])
h3("Change SID / STAR")
p("ATC gave you something else? The Route card's **Change SID / STAR** opens Runways And Procedures: choose the departure and arrival "
  "runways, the SID and STAR, their transitions and the approach, from X-Plane's navigation data. The map follows. **Use SimBrief's** "
  "puts the plan back. The navlog, fuel and times stay as SimBrief planned them.")
img("flightplan_procedures")
p("Tap **Set** beside Departure Gate and Arrival Gate to pick your stands; they show in green on the Map. With the New SimBrief Flight "
  "Plan alert on, XPTablet checks SimBrief every 2 minutes and loads a new plan by itself.")
h2("Dispatch")
p("Dispatch is the SimBrief briefing, split into tabs: Briefing, Summary, Navlog, Weather, NOTAMs and ATC Flight Plan. Briefing shows "
  "the whole PDF. On the other tabs, tap any part (a METAR, a NOTAM, a fix) to jump to it in the briefing PDF.")
img("dispatch_navlog")

br()
h1("Weather")
p("The Weather app has two pages, chosen at the top right.")
ul("**At The Aircraft:** X-Plane's own weather where you are: a wind arrow, visibility, the surface temperature and dew point (from the nearest airport's METAR, as on the widget), QNH and rain; the cloud layers with their bases and tops, your height marked beside them; and winds aloft from the surface to FL450, with your level highlighted.",
   "**METAR Search:** type an airport code on the keypad and tap Search. The latest report is shown raw and decoded (wind, visibility, weather, clouds, temperature and QNH), with its flight category. **From** chooses X-Plane's own METARs or NOAA's online.")
img("weather_builtin")
img("weather_metar")
p("With WXPlane installed, the Weather app is replaced by WXPlane's own page, and the dock shows the WXPlane icon.")

h1("GSE: Jetways and Pushback")
p("The GSE app shows your aircraft from above with its doors, and the ground services for it: the jetways on the aircraft, and pushback "
  "in the right third of the page. With Alpine Aviation's XGSE plugin installed, XGSE takes over this page.")
img("ground_jetway_api_choose")
h2("Jetways (openSAM)")
p("Jetways need the free openSAM plugin, and its `openSAM_Library` above Global Airports in `scenery_packs.ini`. **Jetway Selection** "
  "switches openSAM between Auto and Manual right on the page.")
ul("**Manual:** a door's **Connect** lists the jetways openSAM found near the doors, by their own names. Choose one and it connects. **Both Doors** (on two-door aircraft) connects both at once, on jetways that won't cross.",
   "**Auto:** Connect docks the jetways openSAM chose; on a two-door aircraft you can also connect one door alone.",
   "While a jetway is moving, the jetway buttons are greyed out until it is in place. Tap **Disconnect** before you leave.")
p("The jetway status at the top right says whether openSAM is running, and what is wrong if it is not. Older openSAM versions choose the jetway in openSAM's own window.")
h2("Pushback")
p("Pushback is always on the right of the page. Above its buttons, a list shows what is still in the way of the push (chocks, ground "
  "power, doors, the parking brake, a connected jetway).")
ul("**With BetterPushback:** **Plan Route** draws the push; the top button always does what comes next (call the tug, connect it, start the push). **Stop** halts it.",
   "**Without BetterPushback:** Left, Straight and Right call X-Plane's own tug; steer with the rudder while it pushes.")
h2("Cabin (ToLiss aircraft)")
p("The Cabin app works the cabin of ToLiss Airbus aircraft. Get it from the App Store, under Aircraft Management.")
ul("**Cabin Lights:** Auto, On or Off, or a level on the dimmer below them. Auto follows the daylight.",
   "**Slides:** Arm, Disarm, or Auto, which arms them once the beacon is on and the doors are shut, and disarms them when parked.",
   "**Cabin Ready:** tells the aircraft the cabin is secure.")
p("In any other aircraft, the Cabin icon is greyed and does not open.")

br()
h1("Checklists and Documents")
h2("Checklists")
p("Pick the kind of aircraft at the top left (Airliner, Light Aircraft or Turboprop) and the kind of checklist at the top right "
  "(Normal, Abnormal or Emergency). Airbus types get Airbus checklists by themselves.")
img("checklists_airliner_auto")
ol("Choose a section in the list on the left.",
   "Tap each item as you complete it. The count beside the section goes up.",
   "**Next Section** moves on. **Reset** clears this section; **Reset All** clears every section.")
p("To use your own normal checklist, write a text file named after the aircraft's ICAO type, for example "
  "`Output/XPTablet/Checklists/C172.txt`. Aircraft makers can ship one as `xptablet_checklist.txt` in the aircraft's folder. One line per item:")
pre("# Before Start\nDoors | CLOSED\nParking brake | SET\nBeacon | ON")
p("A line starting with # begins a new section. The checklists are general procedures, for the simulator only.")
h2("Documents")
p("The Documents app shows your PDFs and pictures in their folders, as they are on disk. At the top are **XPTablet Docs** (your own "
  "documents) and **AviTab Charts** (AviTab's charts folder, if you have one). This manual is there too, under XPTablet.")
ul("**Folders:** tap a folder to open it; the number beside it counts the files inside. The arrow pointing up goes back.",
   "**Search:** finds files by name in the folder you have open and every folder inside it.",
   "**Tabs:** every document you open gets a tab along the top, up to eight. A dot beside a file in the list means it is open.",
   "**Rotate:** the page with an arrow turns a PDF or picture a quarter turn clockwise each time you press it. Your markup on a picture turns with it, and each document opens the way you left it.",
   "**More room:** the arrow at the top right of the list folds it away; the arrow at the top left brings it back.")
p("Put your files in `Output/XPTablet/Documents`, in folders of your own if you like. Tap the round arrow to look for new files.")

br()
h1("App Store, Browser and Web Apps")
h2("App Store")
p("The App Store adds apps to your home screen and removes them. Pick a category at the top or type in Search Apps. Tap **Get** to "
  "add an app, or **Remove** to take it off the home screen.")
img("appstore")
table(["Category", "Apps"], [
    ["Charts", "ChartFox (built in), ForeFlight, Navigraph (needs a Navigraph account), SkyVector"],
    ["Flight Planning", "SimBrief, D-ATIS, Timers, Logbook, Holds"],
    ["Networks", "ACARS, VATSIM Radar, VATSIM, Flightradar24, Discord"],
    ["Music & Video", "Spotify, YouTube Music, Apple Music, SoundCloud, YouTube"],
    ["Games", "Games"],
    ["Aircraft Management", "Cabin (ToLiss aircraft)"],
])
h2("Web apps")
p("Web apps such as SimBrief, Navigraph and Discord open in their own page inside the tablet. The bar at the top has zoom out, the "
  "zoom level, zoom in, a home button, back and reload. You sign in to each site the same way as in any browser; the tablet remembers "
  "it. Spotify is greyed out while a phone or iPad is connected through Local Connect, because Spotify will not play in two places at once.")
h2("Browser")
p("The Browser app is a full web browser with tabs.")
ul("**Tabs:** + opens a new tab; the x on a tab closes it.",
   "**Address bar:** tap it to type an address or a search. The on-screen keyboard appears (or use your own keyboard, set under Settings > Display). The keyboard also comes up when you tap a text field on a page.",
   "**Back, forward, reload, zoom:** the buttons on either side of the address bar.",
   "**Bookmarks:** the star adds the page; your bookmarks show in the row underneath. **History** lists pages you visited.",
   "**Sound:** the speaker button mutes or sets the browser's volume.",
   "**More room:** the arrow at the top right folds the tabs and address bar away.",
   "**Scrolling:** drag the page, or use the mouse wheel.")
p("The Browser and web apps use X-Plane's built-in Chromium, on Windows, macOS and Linux. **Settings > Data > Reset Browser Data** "
  "signs you out of every site and clears the browser's history.")

br()
h1("Pilot Tools")
p("These small apps cover the rest of a flight. ACARS, Logbook, Timers and VATSIM come from the App Store; Notes, Navaids, D-ATIS and Holds are on the home screen from the start.")
h2("ACARS (Hoppie)")
p("ACARS sends and receives datalink messages on VATSIM and IVAO. Get a free logon code at hoppie.nl/acars and enter it under Settings > Accounts.")
ol("Enter your callsign and the station (for example `KSBN`), then tap **CPDLC Logon**.",
   "**Request PDC** asks for a pre-departure clearance; enter the ATIS letter beside it first.",
   "For a free-text message, fill in To and Telex Message, then Send.",
   "Messages that need an answer show WILCO, UNABLE and STANDBY. Tap one to reply.",
   "**Clear Messages** empties the list. A new flight (the sim restarted, or a new flight or aircraft loaded) starts ACARS over: the messages, the CPDLC logon and what was typed.")
h2("Logbook")
p("Every flight is logged by itself, from block out (engines running and moving) to block in, with block and air times, route and fuel. "
  "Every landing gets two scores out of 100, each graded A to F:")
ul("**The approach**, against the stabilized-approach gates airlines use at 1000 ft and 500 ft: landing configuration, speed, sink rate, bank, glide path and centerline.",
   "**The touchdown**, classed Smooth, Average, Firm, Hard or Critical from the sink rate and G, measured against your aircraft type's own limits, with crab, bank, bounces, centerline and where on the runway you touched down.")
p("A Landing Stats card shows your averages. Each flight's **Details** opens the whole landing, with the approach's profile against a 3-degree path. **Delete** removes a flight.")
img("logbook_landing")
h2("Holds")
p("Holds works out a hold for you: the entry, the fastest you may fly it and how long its legs are.")
img("holds_teardrop", "Right turns, inbound 360, arriving on 135: a teardrop entry")
ul("**Fix (optional):** type its code. Holds finds it in X-Plane's navigation data, nearest first, and gives the entry for flying straight to it from where you are. Without a fix, the entry is for the heading you're flying now.",
   "**Unpublished holds:** for a fix ATC defines by a radial and distance (\"hold east of the 15 mile fix on the South Bend 090 radial\"), type it in **Fix** as navaid/radial/distance: **SBN/090/15**, or the way an FMS takes it, **SBN090015**. Any navaid or fix works, with its bearing in degrees magnetic. Holds works out the point and gives the entry to it; **To SBN** or **From SBN** under the altitude sets the inbound course for holding on the radial, toward the navaid or away from it.",
   "**Inbound Course:** the hold's inbound course, in degrees magnetic, typed on the number keypad.",
   "**Turns:** **Right** (standard, as the note under them says) or **Left**.",
   "**Hold Altitude:** leave it empty for your current altitude, or type the altitude you'll hold at.",
   "**Leg:** **Time** gives 1 minute at or below 14,000 ft and 1.5 minutes above (and how far that is at your speed now); **Distance** gives legs in nautical miles (4 to start), for DME and RNAV holds.",
   "**Rules:** **Auto** uses the FAA's rules in the United States and its territories, Transport Canada's in Canada, and ICAO's everywhere else, by the airport nearest the fix (or nearest you). Or choose **FAA**, **Canada** or **ICAO**.",
   "**As Published:** when the fix has a published hold in X-Plane's navigation data (yours, if you've installed an AIRAC), the line under the altitude shows it, and **As Published** fills in its inbound course, turns and leg. Its speed limit and altitudes are shown too. Where a fix has more than one, **1/2** steps through them.",
   "**Reset** (top right) clears the page for a new hold.",
   "**From the Map:** a navaid's, waypoint's or flight plan fix's card has **Hold Here**, which opens Holds with that fix. **Back** returns to the Map.")
img("holds_published", "As Published: SBNAP's published hold, its speed limit and altitudes")
table(["Rules", "Maximum holding speed"], [
    ["FAA and Canada", "200 KIAS up to 6,000 ft, 230 KIAS from 6,001 to 14,000 ft, 265 KIAS above 14,000 ft"],
    ["ICAO", "230 KIAS up to 14,000 ft, 240 KIAS to 20,000 ft, 265 KIAS to 34,000 ft, Mach 0.83 above"],
])
p("A bubble under the speed says what else applies, such as speeds where charted, turbulence and Cat A and B holds. It turns amber "
  "when you're faster than the maximum: slow down within 3 minutes of the fix. The entry is Direct, Parallel or Teardrop, by the 70\u00b0 line through the "
  "fix; within 5\u00b0 of a sector's edge, either entry will do. A picture shows the hold with your arrival and the entry flown, and your "
  "aircraft once you're at the hold.")
p("**Show On Map** (with a fix found) draws the hold on the Map to scale: legs and turns as flown at your present speed, so a minute's "
  "leg grows as you speed up. **Back** on the Map returns to Holds. Take it off with the x beside its name on the Map, or **Hide From Map**.")
img("holds_on_map", "The hold at SBNAP on the Map")
img("holds_radial_dme", "An unpublished hold: 15 nm on SBN's 090 radial, inbound to SBN")
p("**The hold timer**, at the foot of the page, counts down the leg: 1 minute, or 1.5 above 14,000 ft. **Start** starts it and "
  "**Reset** stops it. Turn on **Auto** and it starts itself on each outbound leg, once you're on the outbound heading and abeam the "
  "fix (or, with no fix, on the outbound heading alone), and is ready again once you turn back inbound. When the time is up it "
  "chimes and says to turn inbound, whichever page is open.")
p("**DME holds:** with a radial and distance's fix and **Distance** legs, Holds gives the DME the outbound leg ends at: held on the radial, "
  "the fix's DME plus the leg when inbound to the navaid, or minus it when inbound away (SBN/090/15 with 5 nm legs, inbound to SBN: 20 DME). "
  "The strip at the foot shows your DME as you fly, and with **Auto** it chimes at the end of each outbound leg to turn inbound. "
  "For a fix on its own (an RNAV hold), the distance is from the fix.")
img("holds_dme", "A DME hold: 5 nm legs from SBN's 15 DME fix, ending at 20 DME")
img("holds_timer_auto", "Auto: timing the outbound leg, abeam SBNAP")
h2("Timers")
ul("**Stopwatch:** Start, Stop and Reset, in tenths of a second.",
   "**Timer:** set it with **-** and **+** (a minute, or 10 seconds, at a time) or a preset from 1 to 30 minutes, then **Start**. "
   "**Pause** holds it, and **Reset** goes back to the time you set. When it runs out it chimes and posts a notification, whichever page is open.")
img("timers_running", "The timer counting down from 0:10")
h2("Notes")
ul("**Clearance:** fields for Clearance limit, Route, Altitude, Frequency and Transponder, plus Remarks (the CRAFT order).",
   "**ATIS:** fields for each part of an ATIS broadcast.",
   "**Scratchpad:** free text.")
p("**Clear** empties the page you are on.")
h2("Navaids and D-ATIS")
p("**Navaids:** type a VOR, NDB, ILS, DME or fix by code or name; results show the type, name and frequency. **D-ATIS** shows the "
  "digital ATIS text for airports that publish one.")
h2("VATSIM and xPilot")
p("The VATSIM app (from the App Store) opens six tiles: Stats, AIP, Events, Pilot Resources, natTrak (North Atlantic oceanic "
  "clearances) and xPilot. The first five open VATSIM's web pages. The xPilot tile shows whether you are connected, your callsign and "
  "COM1, and four buttons:")
table(["Button", "Opens or does"], [
    ["Messages", "xPilot's text window: ATC, private and frequency messages"],
    ["Nearby ATC", "The controllers in range and their frequencies"],
    ["Notifications", "xPilot's notification panel"],
    ["Aircraft Labels", "Turns other aircraft's labels on or off"],
])

br()
h1("Media")
p("The Media app shows what is playing on your computer (Spotify, a browser, any player) with its cover, and controls it. Turn it on under Settings > Media.")
img("media")
ul("**Back, play/pause, next:** the three buttons under the title.",
   "**Progress bar:** drag it to jump through the track.",
   "**Media slider:** the player's own volume. **PC slider:** your computer's main volume.")
p("The same player sits in the pull-down. The Radio line at the bottom says whether the radio is quiet, receiving or transmitting, and "
  "what XPTablet is doing to your music. When X-Plane closes, any volume you changed from the tablet goes back to what it was. On "
  "macOS, Media works with Spotify and Apple Music.")

h1("Local Connect")
p("Local Connect puts the same tablet on a phone or iPad on your home Wi-Fi. You see the cockpit's tablet on the device and work it by "
  "touch; whatever you open on one is open on the other.")
img("settings_local_connect")
h2("Connecting a device the first time")
ol("In the sim, open **Settings > Local Connect** and tap **Local Connect: Off** to switch it on.",
   "Under Address, tap the eye button to show the address, for example `https://192.168.x.x:8443`.",
   "On the phone or iPad, on the same Wi-Fi, open that address in Safari or Chrome.",
   "The browser warns that the connection is not private. This is expected: the certificate was made by your own computer. Choose Advanced or Show Details, then continue to the page.",
   "The tablet in the sim shows a 6-digit code and the device's name. Enter that code on the device.")
p("After that, the device comes straight in each time you open the address. If a device you do not know asks to connect, tap **Not Me**.")
table(["Setting", "What it does"], [
    ["Use The Device's Battery", "The tablet shows the phone's charge instead of its own (iPhone and iPad browsers don't share it)"],
    ["Typing On The Device", "Tablet's Keys uses the tablet's on-screen keyboard; Device's Keyboard uses the phone's own"],
    ["Frame Rate", "The device gets the tablet's frame rate, set under Settings > Performance"],
    ["Devices", "Every paired device, with Remove to unpair it"],
])
p("**Full screen:** tap the full-screen button on the device's page. On an iPhone, tap Share, then Add To Home Screen, and open XPTablet from your home screen instead.")
h2("How it is kept safe")
ul("It is off until you switch it on.", "It only answers devices on your home network.",
   "Everything between the computer and the device is encrypted.",
   "Each device is paired once with the code shown in the sim. Five wrong codes and that device must wait a minute.",
   "A paired device can do anything the tablet can, so pair only devices you would hand the tablet to.")

br()
h1("Games")
p("The Games app holds eight games for the long cruise. Tap a card to play; All Games goes back to the list. Your best score is kept.")
img("games")
table(["Game", "The idea"], [
    ["2048", "Slide the tiles; equal ones join. Reach 2048"], ["Knots and Crosses", "Three in a row against the tablet"],
    ["Contrail", "Take on fuel; never cross your own contrail"], ["Taxi Rush", "Taxi for every light while the ground vehicles patrol"],
    ["Sky Patrol", "Clear the sky of rogue drones that swoop in formation"], ["Hangar Climb", "Jump the rolling tires to reach the loader's stop"],
    ["Cockpit 21", "Twenty-one against the dealer, for air miles"], ["Cargo Load", "Load the hold; full rows and columns ship out"],
])
p("Play by touch on the on-screen pad, by swiping on the board, or with W A S D or the arrow keys. Press beside the board to give the keys back to X-Plane.")

h1("Files, Folders and Troubleshooting")
h2("Where XPTablet keeps things")
table(["Folder (inside X-Plane 12)", "Holds"], [
    ["`Resources/plugins/XPTablet`", "The plugin itself"],
    ["`Resources/plugins/XPTablet/docs`", "This manual, shown in the Documents app; you can add PDFs and pictures here too"],
    ["`Resources/plugins/XPTablet/backgrounds`", "Your pictures for the Custom themes"],
    ["`Output/XPTablet/Documents`", "Your PDFs and pictures for the Documents app"],
    ["`Output/XPTablet/Checklists`", "Your own checklists, one <ICAO>.txt per aircraft type"],
    ["`Output/XPTablet/Chart Checks`", "The last 5 FAA charts you put on the Map, to send if one is drawn off (older ones deleted)"],
    ["`Output/XPTablet/tiles`", "Downloaded map pictures, kept a month (Settings > Data > Clear Cache empties it, with the FAA's airspace, VATSIM's boundaries and OurAirports' facts)"],
    ["`Output/XPTablet/browser`", "The browser's sign-ins, history and cache"],
    ["`Output/XPTablet/crash-last.txt`", "Details of a crash, if one happened"],
])
h2("Common questions")
table(["Problem", "What to do"], [
    ["The tablet does not appear in the cockpit", "Check that AviTab is not installed in `Resources/plugins`, and that Give This Aircraft's Tablet Back is off for this aircraft (Settings > General). If the aircraft has no AviTab tablet, use Plugins > XPTablet for the window"],
    ["ChartFox says Signed Out", "Tap Sign In With ChartFox again. A sign-in lasts a long time and renews by itself, but ChartFox can end it"],
    ["A chart on the Map is off", "Send its PDF from `Output/XPTablet/Chart Checks` with X-Plane's `Log.txt` to Alpine Aviation (ChartFox's team can't fix where XPTablet places it)"],
    ["Flight Plan says to enter a SimBrief Pilot ID", "Enter your SimBrief Pilot ID (the number under Account Settings on simbrief.com) under Settings > Accounts"],
    ["Jetways say openSAM is missing", "Install openSAM, and move `openSAM_Library` above Global Airports in `Custom Scenery/scenery_packs.ini`"],
    ["Web pages do not open", "Wait for \"Starting the browser...\" to finish, then reload"],
    ["A phone cannot reach Local Connect", "Make sure the phone is on the same Wi-Fi (not mobile data), the address is typed exactly, and your computer's firewall allows X-Plane"],
    ["Keys typed on the keyboard go to the tablet instead of X-Plane", "Tap outside the text box, or tap Done on the on-screen keyboard"],
])
h2("Reporting a problem")
p("When you report a problem, include X-Plane's `Log.txt` (in the X-Plane 12 folder) from the session it happened in, and "
  "`Output/XPTablet/crash-last.txt` if there is one. XPTablet writes what it was doing into the log, which shows exactly where things went wrong.")

CSS = f"""
@font-face {{ font-family: Plex; src: url(file://{FONTS}/IBMPlexSans-Regular.ttf); font-weight: 400; }}
@font-face {{ font-family: Plex; src: url(file://{FONTS}/IBMPlexSans-SemiBold.ttf); font-weight: 600; }}
@font-face {{ font-family: Plex; src: url(file://{FONTS}/IBMPlexSans-Bold.ttf); font-weight: 700; }}
@font-face {{ font-family: Mono; src: url(file://{FONTS}/JetBrainsMono-Regular.ttf); }}
@page {{ size: Letter; margin: 0.7in 0.75in 0.75in 0.75in; }}
body {{ font-family: Plex, sans-serif; font-size: 11pt; line-height: 1.45; color: #1d2430; }}
.title {{ font-size: 30pt; font-weight: 700; color: #0e1d38; margin-top: 0; }}
.sub {{ color: #66718a; font-size: 11pt; margin-bottom: 14pt; }}
h1 {{ font-size: 20pt; font-weight: 700; color: #0e1d38; margin: 20pt 0 6pt; page-break-after: avoid; }}
h2 {{ font-size: 14pt; font-weight: 600; color: #1b3a6b; margin: 14pt 0 4pt; page-break-after: avoid; }}
h3 {{ font-size: 12pt; font-weight: 600; color: #1b3a6b; margin: 10pt 0 3pt; page-break-after: avoid; }}
p {{ margin: 0 0 7pt; }}
ul, ol {{ margin: 0 0 8pt; padding-left: 18pt; }}
li {{ margin-bottom: 3pt; }}
code, pre {{ font-family: Mono, monospace; font-size: 9.5pt; background: #eef1f6; border-radius: 3px; padding: 0 3px; }}
pre {{ padding: 6pt 9pt; white-space: pre-wrap; }}
figure {{ margin: 6pt 0 10pt; page-break-inside: avoid; }}
figure img {{ width: 100%; border-radius: 8px; box-shadow: 0 0 0 1px #c9d1df; }}
figcaption {{ font-size: 9.5pt; color: #66718a; text-align: center; margin-top: 3pt; }}
table {{ border-collapse: collapse; width: 100%; margin: 4pt 0 10pt; font-size: 10pt; page-break-inside: auto; }}
tr {{ page-break-inside: avoid; }}
th {{ text-align: left; background: #e6ebf3; font-weight: 600; }}
th, td {{ border: 1px solid #c9d1df; padding: 4pt 6pt; vertical-align: top; }}
.pb {{ page-break-after: always; }}
"""
doc = f'<!DOCTYPE html><html><head><meta charset="utf-8"><title>XPTablet User Manual</title><style>{CSS}</style></head><body>' + "\n".join(parts) + "</body></html>"
HTML = "/tmp/xpt_manual.html"
open(HTML, "w").write(doc)
with sync_playwright() as pw:
    b = pw.chromium.launch(executable_path="/usr/bin/google-chrome", args=["--no-sandbox", "--allow-file-access-from-files"])
    pg = b.new_page()
    pg.goto("file://" + HTML)
    pg.wait_for_timeout(500)
    pg.pdf(path=OUT, format="Letter", print_background=True, display_header_footer=True,
           header_template='<div style="font-family:sans-serif;font-size:7.5pt;color:#8a93a6;width:100%;padding:0 0.75in">XPTablet User Manual</div>',
           footer_template='<div style="font-family:sans-serif;font-size:7.5pt;color:#8a93a6;width:100%;padding:0 0.75in;text-align:right">Page <span class="pageNumber"></span> of <span class="totalPages"></span></div>',
           margin={"top": "0.7in", "bottom": "0.75in", "left": "0.75in", "right": "0.75in"})
    b.close()
print(OUT)
