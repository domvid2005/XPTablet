# XPTablet 2.1 – a free cockpit tablet for X-Plane 12: sectionals, airspace, holds and ChartFox

**XPTablet is a free tablet for your cockpit, by Alpine Aviation.** It appears on the tablet of any aircraft that was built for AviTab, with no change to the aircraft, and in a floating window (also in VR) on every other aircraft. On it: ChartFox charts with your aircraft on them, a moving map with US sectionals, airspace and live traffic, your SimBrief flight plan and briefing, weather, jetways and pushback, checklists, web apps, your music, and the whole tablet on your phone or iPad.

Free. Windows, macOS and Linux. X-Plane 12.

## New in 2.1

**US sectionals and IFR charts on the map**
- The FAA's VFR sectionals, terminal area charts, and IFR low and high enroute charts, under your route, the traffic and your aircraft.
- A terminal area chart can sit on top of the sectional. A dark map stays dark, with the chart dimmed to match.
- Works far out too: sectionals show with several states on one screen.

**Airspace and TFRs on the map**
- The FAA's airspace for the whole United States, drawn the way a sectional draws it: Class B, C, D and E, restricted and prohibited areas, MOAs, warning and alert areas, and current TFRs. Switch each on or off.
- Tap one for its floor and ceiling, hours, controlling agency, and what it takes to fly there: entry, equipment, speed limits and VFR minimums.
- Airspace stacked under a shelf is listed on the card, one tap away. An airport's card lists its own airspace and highlights it.

**Holds, a new app**
- Type the inbound course and turn direction, and it gives you the entry (direct, parallel or teardrop), the maximum holding speed and the leg.
- Published holds fill in from your navigation data. Unpublished ones work too, from a radial and distance off any navaid or fix (SBN/090/15).
- Timed or DME legs, with a hold timer that can start itself and chimes when it's time to turn. Show the hold on the map, or start one from any navaid or fix there.

**Also new**
- Timers is now a stopwatch plus a timer for any length, which chimes on any page.
- ACARS has Clear Messages, and starts fresh each flight.
- The ChartFox viewer can hide your aircraft or keep it centered.
- Clear Cache in Settings removes everything XPTablet has downloaded, and shows how much that is.
- Fixed: airport diagrams and approach charts that were placed wrong on the map, or not at all, when XPTablet lined them up itself (KRIC, KCMH, PAKT and others like them), and smeared map pictures when zoomed far out.

The sectionals, IFR charts, airspace and TFRs cover the United States only.

## ChartFox, built in

XPTablet has the official ChartFox integration. Sign in once with your free ChartFox account, on ChartFox's own sign-in page (XPTablet never sees your password), and every airport's charts open in the tablet itself.

- **Your planned charts first:** your flight plan's departure, arrival and alternate are a tap away, sorted into Ground, SID, STAR, Approach and Other, with the charts for your planned runway and procedures marked Planned. Any other airport by its code.
- **Your aircraft on the chart:** geo-referenced charts show your aircraft on them, turned to your heading. Zoom, Fit, or let Aircraft keep you in the middle. Up to 8 charts open at once as tabs, and Night draws them with dark paper and light ink.
- **Charts on the moving map:** lay a chart over the map in its place, under your route, the traffic and your aircraft. It follows the map's day and night colors.
- **Placed automatically:** airport diagrams and approach charts that have no position data are lined up by XPTablet itself, from their drawn runways, fixes and grid labels, matched to X-Plane's own runways and navigation data. They're marked Approx.
- **Every chart in the tablet's own viewer:** charts are drawn by the tablet (PDFium, Chrome's PDF engine), sharper as you zoom in.

## What it does

- **Fits the aircraft you already fly:** XPTablet reads the same `AviTab.json` in the aircraft's folder and answers to AviTab's datarefs and commands, so the tablet in the cockpit just works. Aircraft without a tablet get a window: Plugins > XPTablet, or the command `XPTablet/toggle_tablet`.
- **Home screen:** apps, folders, widgets (weather, flight, frame rate) and a favorites bar, arranged the way you like. Drop a widget onto apps and they make room; the favorites bar sizes and centers itself. Pull down from the top for notifications, media, volume and brightness.
- **Moving map:** street map, satellite or no map, north up or heading up, with US sectionals, IFR charts and airspace over it. Navaids, fixes, airports, time zones and the day/night line.
- **Live traffic:** X-Plane's and VATSIM's aircraft with trails and routes. Tap one for its altitude, speed, route and pilot. TCAS-style alerts can send a notification.
- **Airports down to the gate:** runways, taxiways and stands from X-Plane's airport data and your own scenery. Tap a stand for its size and airlines, and select your parking. Departure and arrival gates are highlighted.
- **Route and procedures:** your SimBrief route on the map with its SID, STAR and approach. ATC gave you something else? Change the runways, SID, STAR, transitions and approach on the Flight Plan page and the map follows.
- **VATSIM:** airspaces and who is online, controller details and ATIS, a notification when ATC comes online at your departure or destination, and buttons for xPilot's windows (messages, nearby ATC, notifications, aircraft labels).
- **Airports:** search any airport by code or name: runways, elevation, local time, radio frequencies, CTAF and live VATSIM ATC. Tap the headset beside a frequency to put it in COM1 standby.
- **Flight Plan:** import your latest SimBrief flight with your SimBrief Pilot ID: route, fuel and weights, navlog (times, or track, heading, wind correction and wind) and progress along the route. A new plan can load by itself. Divert to your alternate direct from where you are, or to SimBrief's latest plan, and undo it to go back.
- **Dispatch:** the SimBrief briefing by section: Briefing, Summary, Navlog, Weather, NOTAMs and ATC Flight Plan.
- **Weather:** the weather widget shows the nearest airport's METAR temperature, in the units airports there report in. X-Plane's own weather at the aircraft (wind, visibility, clouds, winds aloft) and decoded METARs for any airport, from X-Plane (or NOAA online). With WXPlane installed, WXPlane's page appears here.
- **GSE:** connect openSAM jetways door by door, and call BetterPushback or X-Plane's own tug, with what is still in the way listed. Top views for many aircraft types.
- **Cabin (ToLiss):** the cabin lights with a dimmer, the slides and Cabin Ready, in an app of its own (App Store, Aircraft Management).
- **Checklists:** normal, abnormal and emergency checklists for airliners, turboprops and light aircraft. Add your own as a text file per aircraft type.
- **Documents:** your PDFs and pictures (and AviTab's charts folder), browsed folder by folder with a search, several open at once as tabs, with a list that folds away to read across the page.
- **App Store:** add only what you use. Charts (ChartFox, built in; Navigraph, SkyVector and ForeFlight as web apps), SimBrief, D-ATIS, VATSIM Radar, Flightradar24, Discord, Spotify, YouTube and YouTube Music, Apple Music, SoundCloud, plus XPTablet's own Holds, Timers, Logbook, ACARS, Games and Cabin.
- **Browser:** tabs, bookmarks, history, zoom and an on-screen keyboard, with touch scrolling.
- **ACARS:** Hoppie's ACARS with CPDLC, pre-departure clearances and telex (a free Hoppie logon code).
- **Taxi guide:** plan your taxi on the Map: tap a runway (full length or from an intersection) or a gate, pick a published standard taxi route (Phoenix, Denver, Los Angeles, Porto and Bermuda), or type ATC's taxi route as it was given, typos and all. Then follow it turn by turn: the next turn and how far, every hold short marked, the distance and time left, and warnings where the route had to guess or the scenery is out of date.
- **Logbook, Timers, Notes, Navaids:** every flight logged by itself (times, route, fuel), each landing rated for its approach and its touchdown, by your aircraft type's own limits; a stopwatch, a timer, ETA and top of descent; a clearance form, ATIS form and scratchpad; and a search for any VOR, NDB, ILS, DME or fix.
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

- **macOS:** the media controls work with Spotify and Apple Music.
- **Optional, and used when installed:** openSAM (jetways), BetterPushback, xPilot, WXPlane, a SimBrief Pilot ID, a Hoppie logon code, and Navigraph's AIRAC in Custom Data.
- **Accounts:** your SimBrief Pilot ID and Hoppie code are kept only in XPTablet's settings on your computer.
- **Your files:** documents go in `Output/XPTablet/Documents`, your own checklists in `Output/XPTablet/Checklists`.
- **Found a problem?** Please report it here with X-Plane's `Log.txt`, and `Output/XPTablet/crash-last.txt` if there is one.
- For flight simulation only. Never for real-world navigation.

## Pictures

1. `01_XPTablet_Intro.png` – XPTablet 2.1
2. `02_XPTablet_Home.png` – Home screen and widgets
3. `03_XPTablet_Sectionals.png` – VFR sectionals and IFR enroute charts on the moving map
4. `04_XPTablet_Airspace.png` – Airspace: a Class B shelf's card, with the rules and what's under it
5. `05_XPTablet_Holds.png` – Holds: the entry, the speed and the timer
6. `06_XPTablet_ChartFox.png` – ChartFox, built in: planned charts first, your aircraft on the chart
7. `07_XPTablet_Charts_On_The_Map.png` – Charts on the moving map
8. `08_XPTablet_Moving_Map.png` – Moving map: live traffic, your route and procedures
9. `09_XPTablet_Airport_Map_And_Taxi_Guide.png` – Airport map and the taxi guide
10. `10_XPTablet_Flight_Plan_And_Dispatch.png` – SimBrief flight plan and Dispatch
11. `11_XPTablet_Weather.png` – Weather and METAR search
12. `12_XPTablet_GSE_And_Cabin.png` – GSE (jetways and pushback) and Cabin
13. `13_XPTablet_Checklists_And_Pilot_Tools.png` – Checklists and the logbook
14. `14_XPTablet_App_Store_And_Themes.png` – The App Store and themes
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
- PDFium (BSD) for drawing the charts, in builds by Benoit Blanchon
- Map: © OpenStreetMap contributors; satellite imagery: Esri, Maxar, Earthstar Geographics
- US sectional, terminal area and IFR charts, airspace and TFRs: Federal Aviation Administration, Aeronautical Information Services (public domain)
- Airport layouts: X-Plane's airport data, the Scenery Gateway and its contributors
- Airport facts: OurAirports. Time zones: Natural Earth. METARs: X-Plane, or NOAA Aviation Weather Center online
- VATSIM's data feed, and FIR and airspace boundaries from the VATSpy Data Project (CC BY-SA 4.0); SimBrief; Hoppie's ACARS
- openSAM by Holger Teutsch (hotbso) and contributors: XPTablet uses its commands and datarefs, and contains none of its code
- Material Design Icons by Pictogrammers and Google's Material Icons (Apache 2.0)

XPTablet is not made by or affiliated with the FAA, ForeFlight, Navigraph, SkyVector, VATSIM Radar, ChartFox, SimBrief, VATSIM, Flightradar24, Discord, Spotify, Google / YouTube, Apple, SoundCloud or openSAM. Their names and logos belong to them and are shown only to open their own web apps. AviTab is a separate plugin by Folke Will; XPTablet is not affiliated with it.

## License

Freeware, © 2026 Alpine Aviation. Free to download and use. Please do not sell it, re-upload it elsewhere or publish changed versions: link to this page instead. Screenshots, videos and streams are welcome. Full terms are in `LICENSE.txt`, and the third-party licenses in `LICENSES.txt`.

Source code: https://github.com/domvid2005/XPTablet
