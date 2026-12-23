# XPTablet 2.1.2

**Rotate charts and documents.** A sideways chart or page can be turned upright.

**Install:** download `XPTablet-2.1.2.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **Rotate, in ChartFox and Documents.** The new button beside the zoom turns the chart, PDF or picture a quarter turn clockwise each
  time you press it. On a chart, your aircraft and its heading turn with the page; on a picture, so does your markup. The Map's own
  charts are not affected.
- Each document opens the way you left it. A chart keeps its turn until X-Plane closes.
- The SimBrief briefing in Dispatch has the same button, for its sideways weather charts.

---

# XPTablet 2.1.1

**Better in VR.** The VR mouse can click the aircraft's own tablet, and the floating window and web pages are easier to read.

**Install:** download `XPTablet-2.1.1.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **VR mouse clicks on the cockpit tablet.** X-Plane shows where its VR mouse cursor points on the tablet but does not hand its clicks
  to plugins, so icons lit up and nothing opened. XPTablet now reads the mouse's left button itself in VR (Windows, and Linux under
  X11). It can be switched off: Settings, Performance, VR Mouse Clicks.
- **A sharper floating window in VR.** It is drawn with twice the detail each way to start with. Settings, Performance, has VR Window
  Sharpness (Standard, Sharp, Sharpest) and VR Window Size (Default, Large, Largest).
- **Larger web pages in VR.** Navigraph and other web pages start larger in VR, on the window and the cockpit tablet. A zoom you chose
  for a page is kept. Settings, Performance, Larger Web Pages In VR.
- Log.txt has a line on what VR gives the tablet to draw on, for reports about sharpness.

The aircraft's own tablet can only be as sharp as the picture its maker gave it; for small text, the floating window reads better.

---

# XPTablet 2.1

**US sectionals, airspace and holds.** The Map now carries the FAA's VFR sectionals, terminal area and IFR charts, and its airspace
and TFRs, each with a card that says what it takes to fly there. A new Holds app works out the entry, times the legs and draws the
hold on the Map.

**Install:** download `XPTablet-2.1.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **New: US sectionals on the Map.** The Map's new **Sectionals** menu (on the left, with Airspace) lays the FAA's VFR sectionals,
  terminal area charts, or IFR enroute low or high charts of the United States over the map you chose (Map, Satellite or No Map,
  which still shows where there's no chart), from the FAA's own chart service. A terminal area chart can go over the sectional; the
  others are one at a time (the rest greyed out). Far out too: sectionals and IFR low out to the 320 nm range (several states on one screen,
  built from the FAA's tiles), IFR high to 640 nm; further out, the Map says to zoom in. A dark map stays dark with a chart on, the chart dimmed to match. Kept two weeks, so each new chart cycle comes
  through.
- **New: Airspace on the Map.** A new Airspace menu on the left draws the FAA's airspace for the whole United States, at every zoom, as
  a sectional does:
  - Class B, C and D with their altitudes; Class E to the surface and from 700 ft (one switch, off to start); Restricted and
    Prohibited areas, MOAs, Warning and Alert areas, and TFRs. Each is switched on or off.
  - Class E from 1,200 ft shows with any class on: beyond its edge Class G goes up to 14,500 ft, as in much of Alaska and the West.
  - Tap inside one for its card: floor and ceiling (exact, 2,999 under a shelf at 3,000), hours, controlling agency, and the rules in
    it (entry, equipment, speed limits, VFR minimums); for a TFR, its NOTAM.
  - **Also Here** on the card opens what's above or below it, as Willow Run's Class D under Detroit's Class B. An airport's card lists
    its own airspace the same way, and highlights it on the Map.
  - Kept 28 days; TFRs are checked every 15 minutes.
- **New: Holds** (App Store, Flight Planning). Type a hold's inbound course (and its fix, if you like), choose Left or Right turns,
  and it gives the entry (Direct, Parallel or Teardrop) for your heading, or for flying straight to the fix; the maximum holding
  speed for the altitude (the FAA's, Transport Canada's or ICAO's rules, chosen by the country or by you), with a warning when
  you're faster; and the leg, 1 or 1.5 minutes, or a distance for DME and RNAV holds. A picture shows the hold and the entry, and
  your aircraft once you're at the hold. **Show On Map** draws it on the Map to scale, sized by your present speed (Back returns to
  Holds; the x beside it takes it off). A **hold timer** counts down the leg, and with **Auto** it starts itself on each outbound
  leg, abeam the fix, then chimes to turn inbound. **Unpublished holds:** type the fix as a radial and distance from any navaid
  or fix (SBN/090/15, or SBN090015 as an FMS takes it); To SBN or From SBN sets the inbound course for holding on the radial.
  **DME holds:** with legs by distance it gives the DME the outbound leg ends at, shows your DME as you fly, and with Auto chimes
  there to turn inbound. Holds now comes installed (added once for those updating; remove it from the App Store if you like). The speed advisories sit in a bubble of their own, amber when you're too fast.
  **As Published, Reset and Hold Here:** A fix's published hold (X-Plane's navigation data, your AIRAC's if
  installed) fills in with As Published, with its speed limit and altitudes; Reset clears the page; a navaid's, waypoint's or plan
  fix's card on the Map has Hold Here, and Back returns to the Map.
- **Changed: Timers** is now a stopwatch and a timer you set to any time (by the minute and 10 seconds, or a preset up to 30
  minutes), with Pause and Reset. It chimes and posts a notification when it runs out, on any page. The hold timer moved to Holds.
- **ACARS: Clear Messages, and a fresh start each flight.** Clear Messages empties the list; a new flight (the sim restarted, or a new
  flight or aircraft loaded) clears the messages, the CPDLC logon and what was typed.
- **Fixed: a card's X didn't close it with a frequency's headset button scrolled under it.**
- **Clear Cache (Settings, Data) clears everything downloaded:** map tiles and the FAA's charts, the FAA's airspace, VATSIM's
  boundaries and OurAirports' facts, got again as they're needed; Data shows how much is kept.
- **Lighter on the sim:** the Map copies its airports, navaids and fixes only when they've changed (not ten times a second), and
  Settings' Data page is read only while it's open.
- **VATSIM on the Map: one switch, in the Airspace menu.** VATSIM ATC Online and VATSIM Airspaces are now one, **VATSIM Airspaces
  And ATC**: the areas (green where a controller is online) and the controllers at each airport (a tower's or ground's has no area of
  its own). Either one ticked before turns it on.
- **Fixed: Ketchikan's (PAKT) airport diagram went on the Map turned and well off.** With one runway to go by, XPTablet took a tinted
  band of dates down the chart's side ("AK, 29 OCT 2026…") for the runway, its "29" for the runway's number; and the real "11",
  standing off the runway's end past its chevrons, wasn't counted. Long boxes filled with words are no longer taken for runways, and a
  runway number off its runway's end, on its line, counts.
- **Fixed: Ketchikan's RNAV (GPS) RWY 29 sat about 150 m off its runway.** Of two fits as good otherwise, the one whose fixes far out
  sat a hair closer was kept over the one whose drawn runway sits on the real one. Now the runways decide first (they're drawn to
  scale), and an approach's chart is set so its runway lies where it's drawn.
- **Fixed: Columbus's (KCMH) airport diagram couldn't go on the Map.** Its runway numbers in its data table ("RWY 10L-28R"), far from
  any runway, were read as saying its fit was wrong. Runway numbers away from every drawn runway now say nothing either way.
- **Fixed: airport diagrams whose runways are drawn with their overruns placed wrong on the Map** (Richmond's, KRIC). A runway drawn
  as one shape with the overrun or blast pad at its ends was longer than X-Plane's, so XPTablet couldn't match it, couldn't place the
  diagram itself, and used ChartFox's position for it, which was well off. Now the runway is found along the longer shape, the
  diagram is placed by its runways, and ChartFox's position is checked against that (and replaced where it's off). And where XPTablet
  can't place a diagram itself, ChartFox's position is still checked by its runways: one that puts none of them on a drawn runway
  is not used, so the diagram stays off the Map rather than showing in the wrong place.
- **Fixed: smears and the wrong place's pictures on the Map zoomed far out.** Zoomed out to a continent or more (above all north of
  the aircraft, or with the map turned with the heading), the street map showed soft blue smears across land and sea, and the
  satellite pictures of somewhere else, not lined up with the coastlines. Far out the map takes in most of the world, and a map
  picture at its edge had one corner more than half the world from the middle: that corner was put on the far side of the world,
  and the picture was drawn stretched across the whole map. Each picture is now placed as a whole.
- **ChartFox's Aircraft button now shows or hides your aircraft** on the chart (grey: hidden; remembered), and **Center On Aircraft**
  sits on the chart's top right, as on the Map: it keeps your aircraft in the middle until you drag the chart.
- **The Report page says what ChartFox can't fix:** where a chart sits on XPTablet's Map (XPTablet places it).
- **Output/XPTablet/Chart Checks keeps only the 5 newest charts** (it kept 40): the FAA charts put on the Map, to send if one is
  drawn off. Older ones are deleted, so it takes a few megabytes at most.
- **Map pictures, charts, documents and album art shown smaller than they are** now use smaller copies XPTablet makes itself, not
  ones left to X-Plane's graphics bridge (which does not always make them).

# XPTablet 2.0

A major update for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation: **ChartFox, built in.** Sign in once
with your free ChartFox account and every airport's charts open in the tablet itself, with your aircraft on them, and lie over
the moving map in their place.

**Install:** download `XPTablet-2.0.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## New: ChartFox, built in

- **ChartFox charts, built into the tablet.** The ChartFox app is now a page of its own instead of the ChartFox website.
  - Sign in once with your free ChartFox account, in the ChartFox app: ChartFox's own sign-in page shows there. XPTablet never
    sees your password and keeps only the sign-in ChartFox gives back, on this computer, renewed by itself. Sign Out is at the
    bottom of the app's chart list.
  - The flight plan's departure and arrival (and alternate) are a tap away, the departure's charts shown first on the ground
    there; any other airport by its ICAO code. Without a plan, the nearest airport.
  - Charts are sorted into Ground, SID, STAR, Approach and Other. The charts for your planned runway and SID, STAR or approach
    come first, marked Planned.
  - A chart opens beside the list, several at once as tabs (up to 8), with zoom, and its source's copyright line under it.
  - **Your aircraft on the chart.** Charts ChartFox has geo-referenced (most airport diagrams, many approach and departure charts)
    are drawn by the tablet itself, with your aircraft on them, turned to your heading. Drag to move the chart, + / - or the wheel
    to zoom, Fit to see it whole; Aircraft keeps your aircraft in the middle. Each chart's position data is checked against its
    airport first: if it doesn't fit, the chart still shows, without the aircraft. Other charts open in the PDF viewer as before.
  - **On Map, then Back:** Back on the Map returns to ChartFox (it went Home).
  - **Charts on the Map.** A geo-referenced chart can lie over the Map in its place, under your route, the traffic and your
    aircraft. One shows at a time, from a queue: On Map, above a chart in ChartFox, adds it and takes you to the Map, centred on
    the chart and zoomed to fit it. On the Map, swipe the chart's name at the top, or use
    its arrows, to go through the queue; its x takes that chart off. The Map's Charts menu has On The Map (the queue: Show to hide
    or show the chart, pick one, x to take one off) and Add Charts (the departure's, the arrival's or any airport's
    geo-referenced charts). The Map's list matches the charts open in ChartFox: every open chart that can lie on the map is
    there, a chart closed in ChartFox leaves it (and x on the Map, on the chart's name or in the Charts menu, closes it in ChartFox), and one added from the Map opens in
    ChartFox too. On Map in ChartFox now shows that chart on the Map. The Charts button is there only with ChartFox installed from the App Store.
  - **Charts placed right, whatever their turn.** A chart's position data is read every way ChartFox writes it (its angle in
    radians or degrees, its page's rotation counted or not), and the reading that puts the chart's airport on the chart is used.
    Charts drawn turned on their page (Cleveland's diagram, say) were placed beside their airport and a quarter turn off.
  - **Charts with no position data placed by XPTablet.** Airport diagrams and approach charts that ChartFox hasn't
    geo-referenced are placed by the tablet itself:
    - an airport diagram by its runways as drawn, matched to X-Plane's runways (their ends). Its latitude and longitude labels and
      runway numbers, where it has them as text, find them; without them (diagrams whose words are drawn as shapes) the runways
      alone do;
    - an approach chart by its fixes and navaids (each name matched to its symbol, then to X-Plane's navigation data near the
      airport), north up; its fixes in a line (an ILS's along its final course) only where they can't be its profile's. Then its
      plan view's runways, drawn to scale, line it up at the airport (plan views' fixes are often drawn a little off). With fewer
      than five places named (a navaid and the fix at it count once), it's placed only once its runways confirm it; a plan view's
      runways with two named places are enough to place it. A chart whose words are drawn as shapes (Germany's, say) is placed by
      two or more of its runways alone, when they fit one way only (not where the airport is drawn again at another scale).
      An NDB drawn as a ring of dots counts as its symbol, and runways drawn as outlines count as well as solid ones, including
      crossing runways outlined together as one shape (as FAA plan views draw them). Close
      parallel runways (San Jose's 12L and 12R, say) are handled whether the plan view draws them as one line or two: where a fit
      could take one parallel for the other, the one its fixes agree with best is used, and each runway is matched to its own line
      first. A navaid named in its box an inch or so from its symbol counts too. Where two runways or more are found drawn in the
      plan view, they set the chart's place, its size and its turn, and its named fixes only confirm it: an FAA plan view's fixes on
      the final course are ticks across it with their names beside them, and taking the names for the fixes put San Jose's ILS 30L
      a mile and more off. A runway is no longer joined to the approach course drawn on from its end (as San Jose's is), and every
      likely runway match is tried, not only the best-scored (Grand Rapids' ILS 26L).
      A chart's runways are fitted by where they lie across them first: a runway drawn longer than X-Plane's (a blast pad or
      stopway drawn with it, as San Jose's diagram draws them) no longer pulls the chart sideways or off scale, and a runway is left
      out as laid out elsewhere only when it's off across it, not when it's drawn longer.
    - a diagram's runway that disagrees with the others (laid out otherwise in X-Plane's scenery, say) is left out, and the log says
      which.
    It's placed only when enough of these agree and the airport is on the chart; then the aircraft shows on it and On Map works,
    marked "Approx." on the Map (and, held over On Map, a note that the position is estimated). Charts that aren't to scale (most
    SIDs and STARs) are never placed. When a chart can't be placed, the X-Plane log says what was read off it.
  - **Report a problem with a chart** is built but not shown yet: ChartFox hasn't given XPTablet the error-report permission.
    Once it does, a Report button above each chart sends a problem (Not Loading, Outdated, Malformed, Wrong Details, Wrong
    Position, Other) and a few words to ChartFox's team from your account.
  - **Every chart in the tablet's own viewer.** ChartFox's PDF charts, geo-referenced or not, are drawn by the tablet itself with
    PDFium (Chrome's PDF engine, BSD licence, now included next to the plugin): they open without waiting for the browser, each
    page drawn at the size it's shown and drawn again sharper as you zoom in. Charts of several pages scroll (the wheel, or a
    drag), with the page number shown. Charts the tablet can't draw (a picture, or one ChartFox shows on its own site only) open
    in the browser's viewer as before.
  - **Chart tabs show their whole names.** Each open chart's tab is as wide as its name (a name is shortened only if it would take
    half the row or more). With more charts open than fit, the row scrolls side to side: drag it, use the wheel, or tap the
    arrows at its ends. The chart you open or pick is brought into view.
  - **Night mode for charts.** Night, above a chart: dark paper and light ink, the chart's colours kept (a magenta line stays
    magenta). The choice is remembered.
- **Taxi guide: runway intersections and back taxi.**
  - While planning, every place a taxiway meets a runway has a dot on the map. Tap one to taxi onto the runway there, held short
    before it. Tap more dots to pass through them in order (numbered on the map); tap a dot again to take it off. Exit-only
    taxiways (one way off the runway) get no dot.
  - Tap a runway intersection, then the runway near the end to take off from: the route goes onto the runway at that taxiway,
    then back along it to the end (a back taxi), with the hold short at the intersection. Guidance ends at the runway's end:
    turn round, line up and wait.
  - A full-length departure where no taxiway reaches the runway's end (the nearest way on is over 150 m down it) now back taxis
    to the end on its own, with a note saying so, instead of stopping partway down.
- **Taxi guide: runways in ATC's clearance.**
  - "Backtrack", "back taxi" and "back track" are read: on the runway taxied to ("runway 27 via A, backtrack"), on a runway named
    ("backtrack runway 27"), or after landing, on the runway the aircraft is on ("backtrack, exit A1 to gate 5").
  - A runway named along the route ("via runway 10L, A1, A", "via B3 runway 10R B2") is taxied along as part of the route, shown
    as "Enter 10R" on the map and "Cleared onto" in the panel. This works even when the scenery's taxi network doesn't include
    the runway. A runway named last with nowhere else to go ("via A, runway 27") is still where to go.
  - "Line up and wait" is understood (no longer flagged as unread words).
- **Taxi guide fixes:** routes onto a runway never use an exit-only taxiway as the way on, and taxiway chips are measured in the
  bold font they are drawn in, so long names no longer run past the panel's edge.
- **X-Plane's own jetways with openSAM installed:** when openSAM is set not to manage X-Plane 12's jetways and has no jetway of
  its own at the stand, the GSE page now connects and disconnects X-Plane's default jetways itself, as it does without openSAM.
- **Flight plan route on the map, short direct flights:** a SimBrief plan whose navlog has no waypoints (a short direct flight:
  only top of climb, top of descent and the destination) imported fine but drew no route on the map. SimBrief's navlog never
  includes the departure airport, so only one point was left. The tablet now puts the departure airport at the start of every
  plan, from SimBrief's own position for it, and the destination at the end if it's missing. Every route now starts at the
  departure airport instead of the first waypoint, and diverting to the alternate goes from the right place.
- **openSAM jetways chosen on the tablet** (openSAM 5.5 beta and later, with its new remote control):
  - **Jetway Selection** switches openSAM between Auto and Manual right on the GSE page, without opening openSAM's window.
  - **Manual:** a door's **Connect** lists the jetways openSAM found near the doors, by their own names. Choose one and it
    connects straight away. With only one jetway, Connect connects it without a list. A jetway already docked at another door is
    greyed out. Connecting a second door while the first is docked: openSAM docks its jetways together, so the first one pulls
    back and both come in.
  - **Both Doors** (at the bottom of the list on two-door aircraft): connects both doors at once. openSAM pairs the doors with
    jetways that won't cross (its Auto choice, for that moment only), docks them together, and goes back to Manual.
  - **Auto, one door only:** on a two-door aircraft, a door's **Connect** offers **Both Doors** (as openSAM paired them) or
    that door alone (**1L Only**, with its jetway's name). For one door, openSAM is set to Manual just long enough to dock it,
    then back to Auto. With one door docked, the other door's Connect brings in both.
  - While any jetway is moving, every door's jetway button and Jetway Selection are greyed out until it's in place. Changing
    openSAM's mode while a jetway moves makes openSAM reset it.
  - Older openSAM versions work as before (Manual's choice in openSAM's own window).

## Charts placed right

- **Airport diagrams line up better.** A runway drawn as one shape with its taxiways' stubs, or with a bold line close beside it,
  is now lined up by its own middle. And where taxiways drawn beside the runways fit the runways' layout at a smaller scale (San
  Jose's), the boldest shapes, the runways themselves, are taken first: San Jose's diagram was drawn at half its size, about
  1 km off; it now lines up to within a few metres of its VOR.
- **A one-runway airport's diagram is placed by its runway numbers** (and its latitude and longitude labels), so a diagram
  drawn turned on its page, as Kona's is, no longer lands at the wrong angle. Without words to confirm it, it isn't placed. On
  any diagram, runway numbers or grid labels that disagree with the fit now stop it being used.
- **Approach charts whose final course is drawn bold up to the runway** (San Jose's RNAV (GPS) Y 12R) are no longer placed with
  that line taken for the runways. An approach's possible fits are now ranked by what is checked closely (runways each on a
  line of their own, names at their own symbols) before names merely near their labels; and when two fits are equally strong
  but put the chart in different places, it isn't placed rather than placed by a coin toss (the log says so). That chart was off
  by a runway's length at the airport and more farther out; it now lines up at ARTAQ, SUNNE and HIVAK.
- **ChartFox's own position data is checked**: where XPTablet can place a chart by its runways as drawn, and ChartFox's places it
  more than half a percent of the chart's height away (Anchorage's diagram), XPTablet's placing is used, on the Map and in the
  chart viewer, marked Approx. The log gives the difference either way.
- **Charts on the Map follow Map Display** (Settings, Display): with the street map Dark, or Auto after dark, the chart over it is
  drawn in night colours, dark paper and light ink, as the chart viewer's Night; Light, in day colours. It changes over by itself
  when the map does.
- **Every FAA chart drawn on the Map is kept** in Output/XPTablet/Chart Checks (one file per chart, the 40 latest; the log names
  it), so one drawn off can be sent with the log.
- **The Map's Charts menu is tidier**: an Open ChartFox button at its top (Back returns to the Map), Show The Chart only once a
  chart is picked, and shorter hints that fit.
- **The chart viewer shows your aircraft as the Map does**: your aircraft type's own outline, not a generic symbol.

## Home screen and widgets

- **The favorites bar sizes itself**: always centred, as wide as the apps in it (up to seven). Drag an app down onto it to add it,
  along it to reorder, off it to take it out; the bar's size slider in Settings is gone.
- **Widgets go where apps are**: a widget dropped onto icons takes their place, and they move on to the next free places (other
  widgets stay put). The Flight widget is now 5 places wide (was 4).
- **The Weather widget uses the units the airports around you report in**: the altimeter in inches and the visibility in statute
  miles in North America (inches in Mexico, Japan and South Korea too), hectopascals and kilometres or metres elsewhere, the wind
  in metres a second in Russia and China; temperatures in Celsius, as METARs give them. Its temperature is the ground's, from
  the METAR of the nearest airport that reports (of the five nearest within 40 nm; X-Plane's own download, or NOAA's when X-Plane
  has none or NOAA is chosen on the Weather page), named beside the widget's title and looked at again each minute. It showed
  -0 °C wherever you were. Until a METAR is had, X-Plane's air at the aircraft brought down to the ground. It never shows as -0.
  The Weather app's Surface Temp / Dew shows the same.

## Other changes

- **The user manual is updated for 2.0** (in the Documents app, under XPTablet, and in the plugin's `docs` folder): a new
  ChartFox chapter (signing in, finding and reading charts, your aircraft on them, charts on the Map and charts XPTablet places
  itself), the Taxi Guide, landing grades in the Logbook, the jetways chosen on the tablet, Change SID / STAR and diversions, the
  favorites bar and widgets, the Weather widget's METAR temperature, Map Display, and web pages and media on macOS.
- **Fixed: the keyboard came up at every tap on a PDF** in the browser (a document, or a chart a web app opened): Chromium's PDF
  viewer asks for a keyboard whenever its page is tapped, which covered the page, in VR above all. Text fields on web pages still
  bring the keyboard up.
- **The ACARS app's icon is a deep violet.**
- **The X-Plane log's first XPTablet line names the build** (its commit), so a log shows which build it came from.

# XPTablet 1.1.9

An update to 1.1.8 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.9.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **Fixed: XPTablet covered aircraft's own tablet pages** (the Felis 747-200 and others: loading, failures). On a cockpit tablet
  whose screen isn't AviTab's shape, XPTablet stretched to the screen's edges and covered the aircraft's own buttons there. It
  now uses exactly the area AviTab does, and fills to the edge only across a thin strip.
- **New: give an aircraft's tablet back.** Settings, General, **Give This Aircraft's Tablet Back**, or in the Plugins menu,
  XPTablet, untick **Show On This Aircraft's Tablet**. The aircraft's own tablet then shows its own pages, and XPTablet stays
  in its window. It is remembered for each aircraft.
- **Windows: file details.** XPTablet.xpl and xptbrowser.exe now carry their maker, product and version (Properties, Details).
  Unsigned programs without them are more often taken for something else by virus scanners.
- **Fixed: dragging a web map got stuck** (VATSIM Radar and other web apps). The map kept following the pointer after you let
  go. When a heavy page kept the browser busy, the tablet's release could be lost. Now presses and releases are never dropped,
  X-Plane never waits on the browser, stale moves are skipped, and a lost release is put right before the pointer is used again.
- **A much lighter tablet:**
  - **Cached picture:** the tablet is now drawn once into a picture of its own each time it changes, and X-Plane shows that
    picture. Before, the whole page was sent again for every pass X-Plane draws, which is often more than once a frame. Settings,
    Performance, Cached Picture turns it off if the tablet ever looks wrong.
  - **The Map at big airports** draws only the pavement and painted lines on screen, and thins curves to what can be seen: about
    a seventh of what it drew before.
  - **The Map zoomed out:** coastlines, borders, time zones and VATSIM's airspaces are worked out once and thinned to what can be
    seen. Every aircraft keeps its type's outline: each type's outline is now made once and copied for each aircraft, instead of
    made again for every aircraft every frame. Far out (600 nm and more), when nothing is moving the map, the tablet is drawn 10
    times a second instead of every frame (a touch brings the full rate back at once).
  - **The Map toward the poles:** moving the map north or south no longer zooms it out: the zoom stays as it was set. The map
    also never zooms out so far that the world is narrower than the map, which drew lines from one side of it to the other.
  - **Tidier labels close in:** the green wind label at a runway's end sits beyond the runway's number instead of over it, and stand
    names that would land on top of each other are left out.
  - **Less sent to X-Plane:** each picture of the tablet is passed on with its shared corners once, about a quarter of the data.
  - **A cost report in Log.txt:** when the tablet costs more than a millisecond a frame, a line a minute says which part (pages,
    picture, how many times it is shown), to find the rest.
- **COM 1 standby from the Map:** on an airport's card (and an airspace's), every frequency now has a headset button. Tap it
  and the frequency goes into COM 1 standby, as on the Airports page.
- **Taxi guide:** tap **Taxi Guide** on the Map at an airport (above the zoom buttons).
  - **Plan the taxi:** tap the runway near the end you take off from, a stand or a taxiway, and the tablet draws the shortest
    route along the airport's taxiways. Runway crossings are kept to as few as it can, and every runway on the way gets a red
    Hold Short bar, at the painted hold line where the scenery has one.
  - **Or type ATC's route** as it was given, in any order and case: "taxi to runway 10L via B3 B A2 A A1, hold short 10R".
    Typos, capitals, commas and spacing are put right against the airport's own taxiway names ("hld" for hold, "crosss" for
    cross, "aa1" for A1, "a-2" for A2). The page shows what it read and what it put right, and marks any guess in amber.
    Runways ATC cleared you to cross are marked as crossings, not hold shorts. The short link from ATC's last taxiway onto your
    runway (which ATC seldom names) is not marked as a guess.
  - **Intersection departures:** with a runway picked, choose Full Length or an intersection ("At A3"), or type it as ATC says
    it: "runway 28R at A4".
  - **Standard taxi routes:** where an airport publishes them, they are offered in the panel and understood when typed: "taxi to
    runway 7L via South Route", "via standard taxi route". Each comes with what to do on the way (where to hold short and which
    frequency to call), and where a route depends on your stand or the runway you landed on, the right one is picked. Built in:
    - **Phoenix (KPHX):** North, South, East and West Routes, from the FAA's notice.
    - **Denver (KDEN):** Freeze, East, North and Long Routes, from the FAA's notice of June 2025.
    - **Los Angeles (KLAX):** North, South, Coastal and Sunset Routes, from the FAA's notice of September 2024.
    - **Porto (LPPR):** the standard routes to and from every stand group for runways 17 and 35, from Portugal's AIP.
    - **Bermuda (TXKF):** the standard routes to and from Aprons I, IV and VII, from Bermuda's AIP.
  - **Follow it:** Start Taxi Guidance turns the Map track up and close in on your aircraft. It shows the next turn ("Right On
    A2, in 100 m, then A"), each hold short as you come to it, your ground speed, and the distance and time left. It warns you
    when you are too fast into a turn, and offers a reroute if you leave the route. It ends when you are holding short of your
    runway or at your stand. Overview and End Guidance are on its info card at the top right.
  - **Out-of-date scenery:** green is what the scenery has. Amber is the tablet's best guess. If a taxiway ATC names isn't in
    the scenery, the route takes the nearest way instead. If no taxiway joins two places, it bridges the gap with a straight
    line. If you are off the layout (a new apron, a moved gate), the route starts from the nearest taxiway. At an airport with
    no taxi network, it draws a straight line to the runway's hold short. Each case is explained in the panel, so you can check
    it against the chart.
- **Landings rated:** every landing now gets two scores out of 100, each with a grade from A to F: one for the approach, one for
  the touchdown.
  - **The approach** is judged against the stabilized-approach gates airlines use, at 1000 ft and 500 ft above the field: the
    landing configuration, the speed within -5 / +10 kt of the approach speed, a sink rate of 1000 fpm or less, 7 degrees of bank
    or less, and on the 3-degree glide path and the centerline. Only departures that last count, not a gust's flicker.
  - **The touchdown** gets a class from the sink rate and the G together: Smooth, Average, Firm, Hard or Critical. The score adds
    crab, bank, bounces, the distance from the centerline and where on the runway you touched down.
  - **Calibrated to your aircraft:** the rate and the G are measured against the type's own limits. Airliners are certified for
    600 fpm; the G limit is 2.6 G for Airbus, 2.1 G for the 737 and 1.7 G for Boeing's wide-bodies. So 1.8 G is Hard in a 747
    and Average in an A320. Light aircraft, turboprops and business jets use the tablet's own estimates, and the details say so.
- **Logbook:** a Landing Stats card shows your average landing and approach scores, how often you were stable at 500 ft, the
  average touchdown rate and G, how often you touched down in the touchdown zone, how often you bounced, and how many landings
  fell in each class. Each flight shows its grade and class, and Details opens the whole landing: its numbers, the approach's
  profile against a 3-degree path, and what was outside the criteria.
- **No landings logged on take-off:** a touchdown only counts after at least 20 s in the air, above 100 ft, coming down. A wheel
  brushing the runway after lift-off, a rotation or an aborted take-off is no longer logged as a landing, and the G is only read
  while the wheels carry weight right after the touchdown. Moving the aircraft or loading a new flight starts the recording over.

---

# XPTablet 1.1.8

An update to 1.1.7 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.8.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **VR controllers on the cockpit tablet:** in VR, the aircraft's own tablet (ToLiss, the DA62 and the others built for AviTab) now
  answers the controllers' trigger: point at the tablet and press, drag and let go as with the mouse. Before, only the floating
  VR window did. The trigger is whatever X-Plane has bound to VR select.

---

# XPTablet 1.1.7

An update to 1.1.6 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.7.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **One tag per waypoint:** a fix on the flight plan is named once, by the plan's tag. The SID, STAR and approach lines and the
  Waypoints layer no longer add a second tag beside it.
- **Runways for the wind:** every runway lined up with the best one for the wind is outlined green, so parallels (10L and 10R,
  28L and 28R) are highlighted together, each with its Wind tag.
- **Helipads:** a tap on a helipad selects it, outlined in the theme's colour, with a card for its name, size and heading.
- **The SID on the map:** the take-off is drawn along the runway and out on its heading (as the procedure's first leg says)
  before the turn to the first fix, instead of a straight line across the airport. SimBrief's route on the map starts the same way.
- **Breadcrumbs:** your trail adds a point wherever the track bends, so turns and taxiing are drawn as flown. Traffic trails are
  sampled every second instead of every 5 seconds and kept for 15 minutes.
- **Traffic routes:** a selected aircraft's filed route is a solid line (no dashes).
- **You, once, on the VATSIM map:** with VATSIM World traffic shown, your own aircraft is no longer drawn a second time from
  VATSIM's data. It is told apart by the callsign xPilot logged in with, your plan's callsign nearby, or (with neither) the same
  type at your height and heading just behind you, where VATSIM's few-seconds-old report of you would be.
- **BetterPushback 1.16 on the GSE page:** Start The Push is always the top button and does what comes next: it calls the tug,
  then (the tug holding the nosewheel) opens BetterPushback's planner, where accepting the route lifts the nosewheel, then lets the
  parking brake off, which starts the push. Plan The Push plans the route before the tug is called, or changes it while the
  aircraft is still held (BetterPushback's own planner command is refused once the push has begun, which is why planning after the
  tug connected did nothing). Pause / Resume while pushing, End The Push to stop and disconnect, and Acknowledge Clear on the tug's
  button after it leaves. The parking brake stays set until the nosewheel is lifted (let off before, the aircraft crept forward off
  its stand and the route could not be saved). Older BetterPushback versions keep the old buttons.
- **Typing in WXPlane on the tablet:** WXPlane's airport search now opens the tablet's keyboard (or takes the computer's keys,
  with the physical keyboard set), and what is typed goes to WXPlane. Needs WXPlane 5.1.12 or later.

---

# XPTablet 1.1.6

An update to 1.1.5 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.6.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **Music and the radio:** fixed the music lowering or pausing whenever you spoke into your microphone (XPTablet had read xPilot's
  microphone level as ATC being heard). Settings, Media now has three switches for what lowers or pauses it, in any combination:
  **ATC Is Heard** (on), **My Microphone Picks Up Sound** (off) and **Push-To-Talk Is Held** (on). The Now column shows the radio
  and the microphone.
- **Helipads on the map:** helipads are now drawn when you zoom in on an airport, as a ringed H with the pad's name, and as the pad
  itself (its size and heading) when you're close. A new Helipads layer (Navigation), on by default, hides heliports and helipads
  when it's off.
- **GSE:** the aircraft drawing is a little smaller, so its tail no longer runs into the line of help text under it in openSAM's Manual
  mode (the A320 did). The A320 family, the 737 and the regional jets now show only 1L for a jetway (their second door is behind
  the wing); openSAM's count, which is the gate's jetways, had given them a second Connect at two-jetway gates. The A321, the 757 and
  the widebodies keep 2L.
- **Thanksgiving theme:** it now ends on Thanksgiving Day, like the other holidays, instead of staying available through the weekend
  after it. It's offered from the Monday of that week.
- **xPilot's buttons:** each is now a plain command. They no longer stay lit after a window is closed with its own x (only Aircraft
  Labels shows its state, as xPilot reports it).

---

# XPTablet 1.1.5

A fix for 1.1.4 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.5.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **Web pages on Mac:** fixed "X-Plane's CEF is another version". X-Plane for Mac ships a newer build of its Chromium (CEF 117.2.5)
  than Windows and Linux; XPTablet now accepts it.

---

# XPTablet 1.1.4

An update to 1.1.3 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.4.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **Web pages on Mac (new, first version):** the Browser and the web apps now run on macOS too, with X-Plane's own Chromium, as on
  Windows and Linux. If X-Plane's Chromium cannot be found or started, the tablet says so and X-Plane's Log.txt says where it looked.
- **Media controls on Mac (new):** the Media app and the player in the pull-down now work on macOS with Spotify and Apple Music:
  the track and its cover, play / pause / previous / next, seeking, the player's and the Mac's volume, and lowering or pausing for
  the radio. The first time, macOS asks whether "XPTablet Media" may control Spotify or Music; say Allow (it can be changed later in
  System Settings, Privacy & Security, Automation).
- **Linux browser fix:** the web pages' helper program is made runnable again when its permission to run was lost on the way.
- **Jetways with openSAM's auto select:** no jetway menu; Connect docks every jetway openSAM chose. On two-door aircraft the doors
  work in tandem: both buttons light and say Disconnect together, joined by a bracket, and either one connects or disconnects both.
- **Jetway Selection (Auto / Manual):** shown on the GSE page with openSAM. It opens openSAM's window, where the switch is, and the
  tablet follows the change. In Manual, the doors say Choose until a jetway is ticked in openSAM's window (instead of "No Jetway
  At This Stand").
- **Cabin lights:** the light level now sits at the end of its slider, clear of the Auto, On and Off buttons.
- **Crash records:** a stack overflow is now recorded down to the bottom of the stack, which names the add-on that started it.

---

# XPTablet 1.1.3

A small update to 1.1.2 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.3.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **METARs from X-Plane:** the Weather page's METAR search and the Airports page now take their METARs from X-Plane itself (the
  reports its real weather last downloaded), so they match the weather you are flying in. NOAA online can still be chosen beside the
  report. With real weather off, X-Plane has no reports, and the page says so.
- **Long checklists scroll:** a checklist with more sections or items than fit on the page now scrolls (drag it or use the mouse
  wheel) instead of squeezing its rows. A long section name is shortened to fit.

---

# XPTablet 1.1.2

A small update to 1.1.1 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.2.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **Change SID / STAR:** for when ATC gives you something other than your SimBrief plan (asked for by a pilot on IVAO). On the
  Flight Plan page, the Route card's Change SID / STAR opens Runways And Procedures: choose the departure and arrival runways, the SID
  and STAR (only the ones for that runway are listed), their transitions and the approach, all from X-Plane's navigation data. The
  map's route and its SID, STAR and approach lines change to match; Use SimBrief's puts the plan back. The navlog, fuel and times
  stay as SimBrief planned them.
- **Better diversions:** Divert now offers your alternate, direct from where you are, with no new SimBrief plan needed; its runways
  and STARs open to choose from. Diverting to SimBrief's latest plan in flight now goes direct from where you are to the new
  destination's STAR (or the airport) instead of joining the new route part way. Undo Divert still goes back to the plan before.

---

# XPTablet 1.1.1

A small update to 1.1.0 for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.1.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## Changes

- **New color pickers for Custom themes:** each color now has a ring of hues with a triangle inside: drag the ring for the hue and
  the triangle for how strong and how bright it is. Under each are eight ready colors and the hex code. Backgrounds can now be
  light colors too.
- **Ready for XGSE:** the GSE page's link to Alpine Aviation's upcoming XGSE plugin now matches XGSE exactly, with the tablet's
  colors and your SimBrief flight's airline for the ground equipment's livery. While XGSE runs, it works the jetways, and the
  tablet's own jetway automation steps aside (the Cabin app stays the tablet's). Local Connect devices also see what WXPlane and
  XGSE draw on their pages.

---

# XPTablet 1.1.0

A feature release for XPTablet, the free cockpit tablet for X-Plane 12 by Alpine Aviation.

**Install:** download `XPTablet-1.1.0.zip` below, unzip it, and copy the `XPTablet` folder into `X-Plane 12/Resources/plugins/`,
replacing the old one. SkunkCrafts Updater users get it automatically.

## New

- **GSE (was Aircraft):** a redesigned ground page. The aircraft is drawn larger with its jetway bubbles by the doors and the jetway
  status beside the nose, and pushback (BetterPushback or X-Plane's tug) always sits in the right third, with what is still in the
  way listed above its buttons.
- **Cabin:** a new app in the App Store, under the new **Aircraft Management** category, with a lightbulb icon. It has the ToLiss
  cabin lights (Auto, On, Off and a dimmer), the slides (Arm, Disarm, Auto) and Cabin Ready. Outside a ToLiss its icon is greyed and
  does nothing. Existing users get it installed once, since these controls used to be on the Aircraft page.
- **Performance settings:** a new Settings page.
  - **Tablet Frame Rate:** 15, 20, 30, 60 or Max (default 30). Lower leaves more of the computer to X-Plane. Local Connect devices
    get the same rate (its own Refresh Rate slider is gone).
  - **Close Unused Web Pages:** Never, or after 5, 15 or 30 minutes unseen (not while something plays). The Browser's tabs open
    again, and sites stay signed in.
  - **Reduced Memory Use:** fewer map tiles kept, and the map's navaids, fixes and airways put away after 5 minutes without the Map.
- **Headings in the navlog:** Flight Plan's and Dispatch's navlogs have a **Headings** view beside **Times**: each leg's track, the
  heading to fly in the wind, the wind correction (left or right) and the wind, from your SimBrief plan (Dispatch adds the
  groundspeed).
- **Documents with folders and tabs:** Documents now shows your folders as they are on disk, as AviTab does with its charts: XPTablet
  Docs and AviTab Charts at the top, the folders inside them, then the files. Open several documents at once and switch between them
  as tabs along the top; a PDF stays open where you left it, and a picture shows again at once. A search box finds files by name
  in the folder you have open and every folder inside it.
- **Documents lists every file:** it stopped after 500 files, so a large chart collection (a country's whole AIP) was cut off part
  way. Every file is listed now, and the list scrolls with the wheel anywhere over it.
- **The floating window remembers its place and size** after the sim or the plugins reload.

## Faster, lighter

- Web pages are paused while they are not on screen: no more drawing in the background (music keeps playing).
- The map's navaids, fixes and airways load when the Map is first opened, not as soon as you are on the ground.
- Less work each frame when the screen is dimmed.

## Ready for XGSE

- Alpine Aviation's upcoming XGSE ground services plugin will take over the GSE page with its own screen when it is installed, the
  way WXPlane takes over Weather. Until then, nothing changes.
