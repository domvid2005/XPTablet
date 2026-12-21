# XPTablet 2.0 – a cockpit tablet for X-Plane 12, now with ChartFox built in

**XPTablet is a free tablet for your cockpit, by Alpine Aviation.** It appears on the tablet of any aircraft that was built for AviTab, with no change to the aircraft, and in a floating window (also in VR) on every other aircraft. On it: ChartFox charts with your aircraft on them, a moving map with live traffic, airports and frequencies, your SimBrief flight plan and briefing, weather, jetways and pushback, checklists, charts and web apps, your music, and the whole tablet on your phone or iPad.

Free. Windows, macOS and Linux. X-Plane 12.

## New in 2.0: ChartFox, built in

XPTablet 2.0 brings the official ChartFox integration. Sign in once with your free ChartFox account, on ChartFox's own sign-in page (XPTablet never sees your password), and every airport's charts open in the tablet itself.

- **Your planned charts first:** your flight plan's departure, arrival and alternate are a tap away, sorted into Ground, SID, STAR, Approach and Other, with the charts for your planned runway and procedures marked Planned. Any other airport by its code.
- **Your aircraft on the chart:** geo-referenced charts show your aircraft on them, turned to your heading. Zoom, Fit, or let Aircraft keep you in the middle. Up to 8 charts open at once as tabs, and Night draws them with dark paper and light ink.
- **Charts on the moving map:** lay a chart over the map in its place, under your route, the traffic and your aircraft. It follows the map's day and night colors.
- **Placed automatically:** airport diagrams and approach charts that have no position data are lined up by XPTablet itself, from their drawn runways, fixes and grid labels, matched to X-Plane's own runways and navigation data. They're marked Approx.
- **Every chart in the tablet's own viewer:** charts are drawn by the tablet (PDFium, Chrome's PDF engine), sharper as you zoom in.

## What it does

- **Fits the aircraft you already fly:** XPTablet reads the same `AviTab.json` in the aircraft's folder and answers to AviTab's datarefs and commands, so the tablet in the cockpit just works. Aircraft without a tablet get a window: Plugins > XPTablet, or the command `XPTablet/toggle_tablet`.
- **Home screen:** apps, folders, widgets (weather, flight, frame rate) and a favorites bar, arranged the way you like. Drop a widget onto apps and they make room; the favorites bar sizes and centers itself. Pull down from the top for notifications, media, volume and brightness.
- **Moving map:** street map, satellite or no map, north up or heading up. Navaids, fixes, airports, time zones and the day/night line.
- **Live traffic:** X-Plane's and VATSIM's aircraft with trails and routes. Tap one for its altitude, speed, route and pilot. TCAS-style alerts can send a notification.
- **Airports down to the gate:** runways, taxiways and stands from X-Plane's airport data and your own scenery. Tap a stand for its size and airlines, and select your parking. Departure and arrival gates are highlighted.
- **Route and procedures:** your SimBrief route on the map with its SID, STAR and approach. ATC gave you something else? Change the runways, SID, STAR, transitions and approach on the Flight Plan page and the map follows.
- **VATSIM:** airspaces and who is online, controller details and ATIS, a notification when ATC comes online at your departure or destination, and buttons for xPilot's windows (messages, nearby ATC, notifications, aircraft labels).
- **Airports:** search any airport by code or name: runways, elevation, local time, radio frequencies, CTAF and live VATSIM ATC. Tap the headset beside a frequency to put it in COM1 standby.
- **Flight Plan:** import your latest SimBrief flight with your SimBrief Pilot ID: route, fuel and weights, navlog (times, or track, heading, wind correction and wind) and progress along the route. A new plan can load by itself. Divert to your alternate direct from where you are, or to SimBrief's latest plan, and undo it to go back.
- **Dispatch:** the SimBrief briefing by section: Briefing, Summary, Navlog, Weather, NOTAMs and ATC Flight Plan.
- **Mac:** web pages (X-Plane's own Chromium) and media controls for Spotify and Apple Music.
- **Weather:** the weather widget shows the nearest airport's METAR temperature, in the units airports there report in. X-Plane's own weather at the aircraft (wind, visibility, clouds, winds aloft) and decoded METARs for any airport, from X-Plane (or NOAA online). With WXPlane installed, WXPlane's page appears here.
- **GSE:** connect openSAM jetways door by door, and call BetterPushback or X-Plane's own tug, with what is still in the way listed. Top views for many aircraft types.
- **Cabin (ToLiss):** the cabin lights with a dimmer, the slides and Cabin Ready, in an app of its own (App Store, Aircraft Management).
- **Checklists:** normal, abnormal and emergency checklists for airliners, turboprops and light aircraft. Add your own as a text file per aircraft type.
- **Documents:** your PDFs and pictures (and AviTab's charts folder), browsed folder by folder with a search, several open at once as tabs, with a list that folds away to read across the page.
- **App Store:** add only what you use. Charts (ChartFox, built in; Navigraph, SkyVector and ForeFlight as web apps), SimBrief, D-ATIS, VATSIM Radar, Flightradar24, Discord, Spotify, YouTube and YouTube Music, Apple Music, SoundCloud, plus XPTablet's own Timers, Logbook, ACARS, Games and Cabin.
- **Browser:** tabs, bookmarks, history, zoom and an on-screen keyboard, with touch scrolling.
- **ACARS:** Hoppie's ACARS with CPDLC, pre-departure clearances and telex (a free Hoppie logon code).
- **Taxi guide:** plan your taxi on the Map: tap a runway (full length or from an intersection) or a gate, pick a published standard taxi route (Phoenix, Denver, Los Angeles, Porto and Bermuda), or type ATC's taxi route as it was given, typos and all. Then follow it turn by turn: the next turn and how far, every hold short marked, the distance and time left, and warnings where the route had to guess or the scenery is out of date.
- **Logbook, Timers, Notes, Navaids:** every flight logged by itself (times, route, fuel), each landing rated for its approach and its touchdown, by your aircraft type's own limits; a stopwatch, hold timer, ETA and top of descent; a clearance form, ATIS form and scratchpad; and a search for any VOR, NDB, ILS, DME or fix.
- **Media:** what is playing on your computer, with its cover and controls. It can lower or pause your music while the radio receives or transmits. On Windows, choose which sound output the volume controls (Voicemeeter users: your speakers or headset).
- **Local Connect:** the same tablet on a phone or iPad on your Wi-Fi, worked by touch. Details below.
- **Performance:** choose the tablet's frame rate, close web pages you are not using, and a reduced memory mode. Web pages pause by themselves while not on screen.
- **Themes:** seven color themes, three custom ones (your own colors, picked on a color ring and triangle, or a background picture), seasonal and holiday themes, and an option to color the built-in app icons to match.
- **Games:** 2048, Knots and Crosses, and six aviation games of its own: Contrail, Taxi Rush, Sky Patrol, Hangar Climb, Cockpit 21 and Cargo Load.

## Install

1. Unzip, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`.
2. Start X-Plane. On an aircraft with an AviTab tablet, XPTablet is on it. On any other, open it from Plugins > XPTablet.

**Updates:** XPTablet works with the SkunkCrafts Updater, which installs it and keeps it up to date. The tablet also tells you when a new version is out.

**User manual:** a full manual with pictures comes with the plugin, in `XPTablet/docs`, and opens in the tablet's own Documents app.

**If AviTab is installed:** the two cannot share the cockpit tablet. XPTablet leaves the cockpit tablet to AviTab and runs in its window only. To put XPTablet on the cockpit tablet, move the `AviTab` folder out of `Resources/plugins`.

## Local Connect

Settings > Local Connect, switch it on, and open the address it shows in the browser of a phone or iPad on the same Wi-Fi. The browser warns once that the connection is not private, because the certificate is one your own computer made: choose Advanced or Show Details, then continue. Enter the 6-digit code XPTablet shows in the sim, and after that the device comes straight in each time.

The device shows the tablet in the sim and works it by touch. It is one tablet: what you open on the device is open in the cockpit.

How it is kept safe: it is off until you switch it on, it answers only on your home network, everything is encrypted, each device is paired once with a code shown in the sim, and you can remove a device at any time.

## Good to know

- **macOS:** the web pages (Browser, web apps, PDFs) and the media controls are not available on macOS yet. Everything else is.
- **Optional, and used when installed:** openSAM (jetways), BetterPushback, xPilot, WXPlane, a SimBrief Pilot ID, a Hoppie logon code, and Navigraph's AIRAC in Custom Data.
- **Accounts:** your SimBrief Pilot ID and Hoppie code are kept only in XPTablet's settings on your computer.
- **Your files:** documents go in `Output/XPTablet/Documents`, your own checklists in `Output/XPTablet/Checklists`.
- **Found a problem?** Please report it here with X-Plane's `Log.txt`, and `Output/XPTablet/crash-last.txt` if there is one.
- For flight simulation only. Never for real-world navigation.

## Pictures

1. `01_XPTablet_Intro.png` – XPTablet 2.0
2. `02_XPTablet_Home.png` – Home screen and widgets
3. `03_XPTablet_ChartFox.png` – ChartFox, built in: planned charts first, your aircraft on the chart
4. `04_XPTablet_Charts_On_The_Map.png` – Charts on the moving map
5. `05_XPTablet_Moving_Map.png` – Moving map with live traffic and navaids
6. `06_XPTablet_Airport_Map_And_Taxi_Guide.png` – Airport map and the taxi guide
7. `07_XPTablet_Route_And_Procedures.png` – Route and procedures
8. `08_XPTablet_Airports.png` – Airports, frequencies and VATSIM ATC
9. `09_XPTablet_Flight_Plan_And_Dispatch.png` – SimBrief flight plan and Dispatch
10. `10_XPTablet_Weather.png` – Weather and METAR search
11. `11_XPTablet_GSE_And_Cabin.png` – GSE (jetways and pushback) and Cabin
12. `12_XPTablet_Checklists_And_Pilot_Tools.png` – Checklists and the logbook
13. `13_XPTablet_Media_And_App_Store.png` – Media and the App Store
14. `14_XPTablet_Themes_And_Games.png` – Themes and games
15. `15_XPTablet_Local_Connect.png` – Local Connect

## Credits

XPTablet is made by Alpine Aviation. It stands on the work of others, with thanks:

- Dear ImGui by Omar Cornut and contributors (MIT)
- AircraftShapesSVG by RexKramer1 and amnesica (GPL-3.0): the aircraft top views
- FlightGear A320-family by Josh Davidson, Jonathan Redpath and contributors (GPL-2.0): the Airbus checklists, adapted
- IBM Plex Sans (IBM) and JetBrains Mono (SIL Open Font License)
- libcurl, zlib, Mbed TLS, stb_image and stb_image_write
- Chromium Embedded Framework (X-Plane's own copy) for the web pages
- ChartFox: charts through ChartFox's API, an integration made with ChartFox's approval. Charts are their sources' own (the FAA's and others'), served by ChartFox
- PDFium (BSD) for drawing the charts
- Map: © OpenStreetMap contributors; satellite imagery: Esri, Maxar, Earthstar Geographics; US sectional, terminal area and IFR charts, airspace and TFRs: FAA Aeronautical Information Services (public domain)
- Airport layouts: X-Plane's airport data, the Scenery Gateway and its contributors
- Airport facts: OurAirports. Time zones: Natural Earth. METARs: X-Plane, or NOAA Aviation Weather Center online
- VATSIM's data feed, SimBrief, Hoppie's ACARS
- openSAM by Holger Teutsch (hotbso) and contributors: XPTablet uses its commands and datarefs, and contains none of its code
- Material Design Icons by Pictogrammers and Google's Material Icons (Apache 2.0)

XPTablet is not made by or affiliated with the FAA, ForeFlight, Navigraph, SkyVector, VATSIM Radar, SimBrief, VATSIM, Flightradar24, Discord, Spotify, Google / YouTube, Apple, SoundCloud or openSAM. Their names and logos belong to them and are shown only to open their own web apps. AviTab is a separate plugin by Folke Will; XPTablet is not affiliated with it.

## License

Freeware, © 2026 Alpine Aviation. Free to download and use. Please do not sell it, re-upload it elsewhere or publish changed versions: link to this page instead. Screenshots, videos and streams are welcome. Full terms are in `LICENSE.txt`, and the third-party licenses in `LICENSES.txt`.

Source code: https://github.com/domvid2005/XPTablet
