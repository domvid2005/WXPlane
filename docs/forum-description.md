# WXPlane 5.1.15 – live real-world weather for X-Plane 12

**WXPlane replaces X-Plane 12's weather with live, real-world data.** It reads airport reports, winds aloft, radar, turbulence and pilot reports, and keeps the weather around you current every 5 minutes, all the way along your route. Version 5.1.5 brings natural cloud shapes in rain and storms and a correct altimeter at airports above sea level. Version 5.1.4 shows WXPlane on Alpine Aviation's XPTablet. Version 5.1.3 showed the weather worldwide on the map and put the map on AviTab. Version 5.1.2 added a blend ring and update notices. Version 5.1.1 refined the clouds: natural coverage within each METAR category, cloud tops from the global model, and reported cloud bases kept exactly. Version 5.1 added a live g meter, a windshear odds slider, °T/°M throughout the window, storm and pilot report lists on the map, night dimming, and updates through SkunkCrafts Updater.

Free. No accounts and no API keys. Windows, macOS and Linux.

## What it does

- **Airport weather (METAR + ATIS):** the 40 nearest reports within 120 nm set the wind, visibility, fog and mist, clouds, rain and snow, temperature and pressure. The weather blends smoothly between airports, with no gaps. D-ATIS is merged in at major US airports.
- **Winds and temperatures aloft, worldwide:** GFS model data from the surface to FL600 replaces X-Plane's own, with the tropopause in the right place.
- **Clouds the airports can't see:** cirrus and mid-level decks from the GFS model, plus weather over open water where there is no airport.
- **Real radar storms:** NOAA MRMS over the US and the EUMETNET OPERA composite over Europe, updated every 5 minutes. Rain, showers and thunderstorms appear where the radar shows them, with realistic tops.
- **Realistic turbulence:** clear-air and storm turbulence at every altitude, from NOAA GTGN in the US, an ECMWF-based estimate elsewhere, and live pilot reports. A Max turbulence slider scales it to taste.
- **Realistic windshear:** gust fronts and microburst outflow around real convective storms.
- **Smooth:** downloads run in the background and every update fades in over 1–2 minutes. No freezes, no sudden jumps.

## New in 5.1.15

- **Steady altitude over the ocean:** fixes altitude jumps near lone island airports, and new weather now moves the altimeter slowly in flight instead of in steps.
- **Clouds and visibility closer to the report:** cloud layers and visibility from some automatic stations were being missed, and a reported ceiling could be lost when there was fog or high cloud nearby.
- **No more missing airports:** in areas with many frequently reporting stations, some airports could be left out, even the one you were at. The nearest airports are now always included.
- **Snow on the ground:** old snow now shows, from the weather models' snow depth. WXPlane leaves the snow alone while X-Plane's real weather is on or another snow add-on is running.
- **Runways match the airport:** dry, wet, snow or ice, from the airport's own runway report when there is one, otherwise from its rain and snow. Checked again as you approach your destination and with every new report.
- **No more stripes of fog on the ground from cruise height:** an airport's mist, haze or fog now stays near it, and visibility eases smoothly from one area to the next instead of stepping at hard edges.
- **Works alongside AutoHaze:** WXPlane no longer overwrites the base visibility AutoHaze sets.

## New in 5.1.14

- **Low cloud no longer swallows the deck above it:** a low layer now keeps a clear gap under the next deck, so X-Plane doesn't merge the two and lose the reported layer.
- **Crash fix for X-Plane 12.4.5:** WXPlane no longer writes to X-Plane's log from a background thread, which could crash X-Plane 12.4.5 while loading.
- **Units remembered:** the °C / °F and true / magnetic switches are saved and kept between sessions.
- **Pressure across several flights:** WXPlane keeps X-Plane's base pressure in step on every flight of a session, not just the first few.

## New in 5.1.13

- **No more holes in the cloud around an airport whose cloud sensor is out:** an automatic station that sends no sky at all no longer counts as clear. It takes the clouds of the nearest airport that reported some.

## New in 5.1.12

- **Type on the XPTablet cockpit tablet:** WXPlane's airport search can now be typed in when WXPlane is shown on XPTablet (1.1.7 or later), with the tablet's keyboard or your computer's keys.

## New in 5.1.11

- **High cloud where automatic stations can't see it:** a high deck reported by an airport that can see above 12,000 ft now goes on over the airports around it that can't, fading out over about 100 nm. No more straight-edged holes in the high cloud.
- **Softer edges between rain and the dry areas around it:** wide dry areas are split into smaller ones, so their cloud no longer stops along a straight line.
- **Storm cores no longer stand as vertical walls:** a ring of lower cloud and lighter rain slopes their sides down to the deck around them.
- **Cloud whiteness slider:** now only lightens. 0 % is X-Plane's own look, 50 % is 5.1.10's 200 %, and 100 % is whiter still.

## New in 5.1.10

- **No more bands of fog on the ground:** a visibility self-check could cut the visibility to a fifth for a whole flight, which X-Plane drew as white bands of fog lying on the ground. It is now off by default and much more careful when turned on.
- **Low scud and showers stay at their airport:** where one airport covers a large area, its low cloud and showers no longer spread across the whole region (no more ribbons of cloud along the ground).
- **Cloud brightness slider:** make X-Plane's clouds darker or lighter on the Settings tab.

## New in 5.1.9

- **Steady altimeter on approach:** near an airport with no close neighbours (northern Canada, Alaska, islands) the pressure no longer runs several hPa off the airport's own and moves up and down between updates. Around each airport it is now the airport's own.
- **Wrong altimeter settings caught where airports are few:** a station far off is checked against the global model.
- **No pressure dip after each update:** X-Plane's own base pressure follows WXPlane's while it runs, and goes back when WXPlane is switched off.

## New in 5.1.8

- **No false thunderstorms:** heavy rain no longer turns into thunderstorms with lightning unless an airport reports thunder or CB, the global model has a thunderstorm, or the radar shows a real storm top.
- **No preset clouds showing through:** X-Plane's own manual weather preset (IFR, say) no longer leaves its clouds under clear reports. They are cleared while WXPlane runs and put back when it is switched off.
- **Windows fix:** 5.1.6 and 5.1.7 removed the METAR files in Output/real weather and wrote a WXPlane.cfg.bak on every start. Settings were never affected.

## New in 5.1.7

- **No more cloud towers in light rain:** over Europe, light rain no longer builds flat-topped towers standing high above the cloud deck.

## New in 5.1.6

- **Mac:** WXPlane's settings and the METAR file for add-ons are now saved in the right folders (Output/preferences and Output/real weather) instead of X-Plane's main folder. Your settings move over by themselves on the first start.

## New in 5.1.5

- **No more square clouds:** in rain and storms, decks no longer end in tall vertical walls or form flat slabs and square holes. Their tops roll, and they slope down where the cloud thins out.
- **Altimeter at high airports:** with the reported QNH set, the altimeter reads the field elevation on cold and hot days too.
- **Tropopause and temperatures aloft:** steadier across jet streams and fronts, and X-Plane no longer varies its own base weather underneath WXPlane's.
- **European radar:** steady rain and showers told apart, as over the US.
- **Current METARs for your other add-ons:** WXPlane keeps X-Plane's METAR file up to date, so add-ons that read it (Little Navmap, Pilot2ATC and others) no longer show old weather.

## New in 5.1.4

- **XPTablet:** with Alpine Aviation's XPTablet, the whole WXPlane window is on the cockpit tablet's WXPlane page.
- **X-Plane's pop-up messages** can be dismissed again with the AviTab tab in use.
- **Overview:** the °C / °F switch fits a narrow window.

## New in 5.1.3

- **Worldwide map:** every airport in the world with a current METAR, and beyond the weather loaded into the sim, model winds aloft, cloud cover, pilot reports, worldwide turbulence and radar for the US and Europe. Display only, so no cost to the sim's frame rate. Zoom out to 2,500 nm.
- **AviTab tab:** a WXPlane icon on AviTab's home screen puts the WXPlane map on the cockpit tablet. Works alongside AviTab Browser.
- **Detailed log** switch in Settings, for a shorter Log.txt.
- **Blend ring** reads correctly under rain.

## New in 5.1.2

- **Blend ring:** a ring round the status dot fills while X-Plane blends new weather in at your aircraft.
- **Update notice:** when a newer WXPlane is out on SkunkCrafts Updater, a yellow notice says so at start-up, with a Dismiss button.
- **Rain at airports:** under radar rain, an airport's rain cloud keeps its full height, so the rain falls and the overcast above stays (it was cut to a thin, fog-like sheet).
- **Overcast** at a steady 97% coverage.
- **Local time on the map** is right next to time-zone lines, and Arizona and Saskatchewan, which stay on standard time all year, are outlined in summer.
- **Turbulence add-ons:** X-ProTurb is now recognised, and WXPlane's turbulence can run alongside XPRealistic (Settings).
- **Radar:** the US radar download retries after a short failure.

## New in 5.1.1

- **Natural cloud coverage:** each METAR category varies within its real range – FEW 10–25%, SCT 35–50%, BKN 70–85%, OVC 97–100% – leaning heavier next to heavier sky and lighter next to lighter or clear sky.
- **Realistic cloud tops:** an airport report gives only where a cloud starts. Where the global model has cloud at that height, the deck now reaches the model's top instead of a fixed thickness.
- **Cloud bases where they are reported**, even for decks reported a few hundred feet apart. Decks are never joined; if there are more than X-Plane can show, the lightest one is left out, never a storm.
- **Cleaner cloud blending:** clouds blend with their neighbours only where the layers touch, start at the same height and are the same kind, so there are no waves hanging under the cloud and no layers out of order. Next to an airport, its decks keep their reported heights and coverage, also in the rain around it.
- **Mist** is shown by the visibility alone, leaving the cloud slot for a real deck. Fog keeps its ground layer, only near the airports that report it.
- **Turbulence settings** are no longer locked by the X-Crafts ERJ's EICAS on a Mac either.
- **Log.txt** records the frame rate around every weather change, and the rain and the model's cloud cover at the aircraft.

## New in 5.1

- **Updates through SkunkCrafts Updater:** WXPlane appears in the updater next to your other add-ons.
- **Live turbulence feedback:** the Turbulence tab shows the turbulence at your aircraft now (EDR) on a bar over the intensity bands, and a g meter of the last 30 seconds.
- **Windshear odds slider** (0–1.0): how often gust fronts and microbursts form around storms.
- **°T / °M everywhere:** one switch for the whole window. The wind dial's letters, the aloft arrows, the map's rotation, the heading lock readout, PIREP winds and storm bearings all follow it. The same goes for °C / °F.
- **Map tab:**
  - **Strongest cells:** cells within 3 nm are merged into one storm. The list is sortable and shows a count; click a cell to glide the map there.
  - **Pilot reports:** listed under the storms. Click one to fly the map to it and open its details.
- **North Lock / Heading Lock** switch on the Winds & Temps and Airports tabs, with direction arrows.
- **Natural-looking storms:** softer storm edges and no cloud spires in the sim, and a smoother radar picture on the map.
- **Cleaner window:**
  - Lists show whole rows with a scroll bar, and their counts sit beside the titles.
  - Map popups never appear outside the map, even for a moment.
  - The altitude slider never covers the map.
  - The map's unit switches sit at the bottom right, and the tabs are all one size.
  - The logo is sharp at every size.
- **Dim at night** (Settings, on by default): the window dims as the daylight goes and brightens again at dawn, so a night cockpit no longer goes dark while the window is open. A popped-out window is never dimmed.
- **Fuller cloud decks:** OVC is sent at 97% coverage and never thins below 95% where WXPlane blends it with the weather around it; BKN is 75–80% (was 70%), varying from station to station.
- **Map:** popups keep clear of the map's buttons and can't be dragged onto each other. With the map moved off the aircraft in North Lock, north is the north at the + (with °M the map turns with the local magnetic variation).
- **Smoother start:** all tabs stay up while the first weather downloads, and a slow download counts the time it has taken ("Still downloading… 0:47") instead of freezing.
- **Refresh and Pop out** are tabs at the right of the tab row, with the update status in a bubble above them.
- **Aircraft plugins** (such as the X-Crafts ERJ's EICAS) no longer lock the turbulence settings. WXPlane shows a note instead.
- Daylight saving time for Australia and New Zealand local times, plus many smaller fixes.

## New in 5.0

- **Winds aloft on the map:** wind barbs (blue, deeper the stronger) at any level; click one to decode it, with the headwind and crosswind on your heading.
- **Clouds on the map:** the cloud layers WXPlane gives X-Plane, darker grey the deeper the layer.
- **Altitude slider** beside the map for winds, clouds and turbulence: ACFT follows your aircraft, SFC shows the surface, COMP overlays all altitudes. It snaps to the nearest 1,000 ft, more firmly at 5,000 and 10,000 ft (which light up amber).
- **Time zones:** a Time Zone layer draws the zone boundaries. The map's LOCAL time follows the + at the map centre when you pan away from the aircraft. Zulu, local time, sunrise and sunset are shown for every airport.
- **Units per section:** °T / °M and °C / °F switches for the airports, the map and the winds aloft. METAR and ATIS can be toggled on the home page, with magnetic winds for performance calculations.
- **Pilot reports:** every PIREP type, sortable, with details on click.
- **Map popups:** as many as fit, never overlapping and never leaving the map; they can be dragged.
- **Turbulence add-on detection:** with ActiveSky XP, xProTurb or similar running, WXPlane leaves the turbulence to it and says so.
- **Search by FAA code:** small US fields such as 35D or 1B9 work without the K.
- Zoom out to 320 nm, European radar backup feed, and many smaller fixes.

## The weather window

Open it from **Plugins → WXPlane**, or bind it to a key or joystick button. It can pop out to a second monitor and works in VR.

- **Overview:** the nearest airport decoded, with a wind dial. Click the dial to switch between North Lock and Airplane Heading Lock, which shows the headwind/tailwind and crosswind components. Also shows nearby airports, a mini map, winds and temperatures aloft, and turbulence and windshear at your aircraft.
- **Map:** zoom smoothly from 1 to 320 nm with the mouse wheel, drag to pan, and re-centre on the aircraft. Layers:
  - live radar
  - built-in coastlines and borders
  - airports by flight category (click one for its METAR and ATIS)
  - a turbulence grid, wind barbs and clouds at the slider's altitude
  - time zone boundaries
  - PIREPs (UUA red, UA orange, click one for details)
  - colour-coded AIRMETs, SIGMETs and convective SIGMETs (click one for details)

  Beside the map are the strongest storm cells and the pilot reports, both sortable; click one to fly the map to it.
- **Airports:** worldwide METAR/ATIS search, plus every station in use, sortable by any column, with wind arrows in North or Heading Lock.
- **Winds & Temps:** the full profile up to FL600 with ISA deviation.
- **Turbulence:** EDR by altitude, a live EDR bar and g meter at your aircraft, and the windshear odds.
- **Services:** the live status of every data source.
- **Settings:** every option in one place.

## Requirements

- X-Plane 12.3 or newer.
- Internet connection.
- **Turn off X-Plane's own real-world weather.** WXPlane warns you if it is on.

## Installation

Copy the `WXPlane` folder into `X-Plane 12/Resources/plugins/` and restart X-Plane. Delete any older WXPlane folder first. Updates come through **SkunkCrafts Updater**: WXPlane shows up in the updater app like your other add-ons. A full user manual (`WXPlane_Manual.txt`, next to the plugin in its platform folder) is in the download.

## Credits

**Weather data**
- NOAA / National Weather Service – Aviation Weather Center: METARs, pilot reports, G-AIRMETs, SIGMETs and convective SIGMETs (public domain)
- NOAA MRMS radar (public domain)
- NOAA GTGN turbulence – Graphical Turbulence Guidance by NCAR for the FAA (public domain)
- Open-Meteo.com – NOAA GFS model data (CC BY 4.0)
- EUMETNET OPERA radar composite – Open Radar Data (CC BY 4.0)
- ECMWF Open Data (CC BY 4.0)
- D-ATIS by clowd.io

**Map:** Natural Earth (public domain)

**Software**
- Dear ImGui (MIT)
- IBM Plex Sans and JetBrains Mono (SIL Open Font License)
- libcurl, zlib, OpenSSL
- OpenJPEG and libaec
- X-Plane SDK by Laminar Research

Full licence texts are in `LICENSES.txt` in the download. WXPlane is not affiliated with NOAA, EUMETNET, ECMWF, Open-Meteo, clowd.io or Laminar Research. It is for flight simulation only and must not be used for real-world flight planning.

**Source and issues:** https://github.com/domvid2005/WXPlane. When reporting a problem, please attach `X-Plane 12/Log.txt`.
