# WXPlane changelog

## 5.1.15
- Altitude jumps over the ocean: with one island airport within 120 nm, WXPlane dropped the global model's points around the aircraft. With a single pressure left it stopped updating the pressure, for half an hour at jet speed, and then set it right at once: a jump of about 300 ft beside a deep low in a simulated North Pacific crossing. The model's points now stay beside one or two airports, and its sea-level pressure counts wherever no airport is within 60 nm over the sea
- Steadier altitude in flight: X-Plane's base pressure moves at most 1 hPa and the temperatures under the aircraft at most 40 ft of altitude every 20 seconds (new weather could move the altimeter 200 ft and more in one step). A new flight or a new place still gets its weather at once
- The 180 degree line: up to a third of the weather around the aircraft was missing beside it, and airports on its other side were not found
- Airport reports read more completely: clouds of automatic stations written as BKN009///, and the visibility of reports without a wind (/////KT), were lost. Blowing snow no longer counts as falling snow, thunder without rain (TS) no longer makes rain, and ice crystals are only a trace
- Reported clouds kept: an airport X-Plane does not know had its clouds averaged with its neighbours', a neighbour's high cloud or fog nearby could push out a reported ceiling, thin layers could end up inside a thunderstorm cloud or overlap, and small holes stayed between the circles of neighbouring airports
- Missing airports: where many automatic stations report every few minutes, airports could be left out of WXPlane's weather without a word, even the one you are parked at, which then got the weather of the next one or none (Hayden, Colorado: light snow reported, no snow and 10 miles shown). NOAA answers with at most 400 reports, and WXPlane asked for 2 hours of them from every airport within 120 nm. It now asks for the latest report of each, and for the last 2 hours only within 30 nm
- Snow on the ground: X-Plane 12.4.4 and later has its own snow cover, but only with its real weather on, and WXPlane needs that off, so old snow never showed. WXPlane now sets X-Plane's snow cover from the weather models' snow depth at the aircraft (Open-Meteo). X-Plane has one value for the whole scene, so it is what lies around the aircraft and changes slowly along the way. ground_snow = 0 in WXPlane.cfg leaves it to X-Plane
- WXPlane never touches the snow while X-Plane's real weather is on, or while another add-on that sets it is running (XP SnowState, xa-snow, ActiveSky, XPNOAAWeather, FlyWithLua and Python scripts with "snow" in their name). Where the models have no snow it is left to X-Plane, and X-Plane's own value is put back when WXPlane is switched off
- Runways on arrival: the runway is now looked at again when you come within 8 nm and below 3,000 ft of another airport, also after starting in the air. It was decided only once, where the flight was loaded
- Runways match the airport: a runway condition in the METAR (such as R24/451293 or CLRD) is now used, dry, damp, wet, snow or ice, with its braking action. Without one, rain gives a wet runway by its strength, damp until 45 minutes after it ended, snow falling at 0 °C or below a snowy one and freezing rain an icy one. It is looked at again with every new report. Always on. X-Plane has one runway condition for the whole area, so it follows the airport you are at or approaching
- No more stripes of fog on the ground seen from cruise height: an airport's mist, haze or fog went into every area record around it out to the search radius, and X-Plane drew each record's low visibility as a white haze on the ground whose edges showed as straight stripes. Mist, haze, fog and smoke now stay near their airport like low cloud and showers (5.1.10): the visibility goes back towards 10 km between 15 and 45 nm from the airport, except where the global model has cloud at the ground there too (widespread fog or low stratus), and except where the record has rain of its own (local_weather_nm)
- Visibility eases from one area record to the next instead of stepping at their edges: each area record without rain takes a weighted mean of the visibility around it (on a log scale). Airports keep exactly what they report, and the area around them eases towards it (vis_smooth_nm, 10 nm; 0 brings back 5.1.14)
- Works alongside AutoHaze (FlyWithLua): with "Override XP12 visibility" ticked in its Live mode, AutoHaze writes X-Plane's base visibility every frame, and WXPlane kept raising that same value to 10 sm in hazy areas. WXPlane now recognises AutoHaze and leaves the base visibility to it (Log.txt says so); the visibility at and around airports still comes from the reports

## 5.1.14
- Crash while loading with X-Plane 12.4.5 (and possible random crashes): WXPlane's start-up update check wrote its line to X-Plane's log from its own background thread. X-Plane accepts plugin calls only from its main thread, and since 12.4.5 this could crash X-Plane before the cockpit came up. Every line WXPlane logs from a background thread now waits and is written from the main thread
- Two safeguards for the weather handed to X-Plane: a record with a value that is not a number, or a position off the globe, is never sent (it is logged instead, so it can be fixed), and a record that moves to a new position has its old one removed from X-Plane first, so none can be left behind over a long flight
- The °C / °F and °T / °M switches are saved in WXPlane.cfg (temp_unit, wind_reference) and kept from one session to the next. The small box next to Temp / Dew on the airport card now shows the unit in use, like the other switches (it showed the other one, so with Celsius set it read °F)
- A low cloud layer no longer swallows the deck above it: a layer based less than about 300 ft above the field (FEW003, say) kept only 40 m (130 ft) between its top and the next deck's base, and X-Plane merged two layers that close into one thinner layer, so a reported broken deck went missing over the airport. Only ground fog and 100 ft ceilings keep the 40 m gap now; every other layer keeps 150 m (500 ft) under the next one, as it already did higher up. Reported bases stay where they are
- X-Plane puts its own base sea-level pressure back to standard at every new flight. WXPlane set it again at most 6 times a session and then left it, which could run out after a few flights; the 6 now count per flight (moving the aircraft or loading a new flight starts again)

## 5.1.13
- No more holes in the cloud around an airport whose cloud sensor is out: an automatic station that sends no sky at all (no cloud group and no CLR; one reported rain with no cloud) was read as a clear sky, and cut a hole into the overcast all around it whose edges stood as walls of the deck's whole depth, along straight lines. A report with no sky now takes the clouds of the nearest airport that reported some, at the same height above sea level (without its cumulonimbus or towering cumulus); the station's Completed note says "sky from ..."

## 5.1.12
- Typing on XPTablet: WXPlane's airport search can now be typed in while WXPlane is shown on the XPTablet cockpit tablet. The tablet's keyboard opens under WXPlane's screen (or the computer's keys are passed on, with XPTablet's physical keyboard set), and WXPlane keeps its full layout above it. Needs XPTablet 1.1.7 or later; with an older XPTablet, nothing changes

## 5.1.11
- High cloud over airports that cannot see it: automatic stations report nothing above 12,000 ft, so where a staffed airport reported a high deck, the automatic airports next to it had none and the high cloud ended along straight edges around them. A high deck reported by an airport that can see that high now goes on over the airports around it that cannot, fading out over about 100 nm. An airport whose observer reported a clear sky (SKC) keeps it, and nothing is added where a record already has cloud at that height (high_cloud_spread_nm; 0 brings back 5.1.10)
- Softer edges between rain and the dry areas around it: the dry squares of the radar's natural picture could be 24 nm wide, and their cloud stopped along a straight line. Dry squares wider than 12 nm are now split into smaller ones, each from its own nearest airport, and the low scud and shower fade-out of 5.1.10 applies to them too (natural_dry_max_nm, natural_dry_overlap)
- Storm cores no longer stand as vertical walls: around a deep convective cloud with nothing as tall next to it, a ring of lower cloud with lighter rain now slopes the side of the storm down to the deck around it (storm_skirt; 0 brings back 5.1.10)
- Cloud whiteness: the cloud slider now only lightens. 0 % is X-Plane's own look and the darkest it goes, 50 % is 5.1.10's 200 %, and 100 % is new and whiter still (cloud_brightness 1.0-3.0; a darker setting saved by 5.1.10 becomes 0 %)
- For troubleshooting: dump_records = 1 writes every weather record WXPlane sends to X-Plane to WXPlane-records.csv next to WXPlane.cfg (position, radius, rain, visibility, pressure and the three cloud layers)

## 5.1.10
- No more bands of fog on the ground: WXPlane's visibility self-check could run before its weather had arrived, read X-Plane's own 40 miles at the airport, and cut every visibility it sent to a fifth for the rest of the flight (Omaha: 5 miles reported, 1 mile sent). X-Plane drew those as hard-edged white bands of fog lying on the ground. The check is now off by default, as X-Plane follows the visibility it is sent; turned on (vis_autocal = 1), it waits until X-Plane has WXPlane's clouds at the airport and is off its own visibility, and changes the visibility at most by half or double per pass
- Low scud and showers stay at their airport: where one airport covered a large area (Mildura, Australia), its scattered cloud 400 ft up, its heavy shower and its 1200 m visibility were copied into the whole area out to 120 nm, and the low cloud showed as ribbons along the ground. Cloud under 1,000 ft and shower rain with its visibility now fade out between 15 and 45 nm from the airport; a low overcast stays where the global model has low cloud there too, and steady rain, mist, haze and fog still spread as before (local_weather_nm; 0 brings back 5.1.9)
- Cloud brightness: a slider on the Settings tab makes X-Plane's clouds darker or lighter (50-200 %; 100 % is X-Plane's own look). It changes X-Plane's ambient light on clouds, and X-Plane's own values are put back at 100 % and when WXPlane is switched off (cloud_brightness)

## 5.1.9
- Steady pressure on the approach to an airport far from others: the pressure between airports was a smooth average that gave airports 100 nm away a large share, so near an airport with no close neighbours it could be several hPa off the airport's own. On an approach to Yellowknife X-Plane's altimeter setting read 30.14 inHg at 17 nm and came down to the METAR's 29.92 only inside 12 nm, and it moved up and down between updates. The pressure around each airport is now its own and blends into the average over about 30 nm, with no step at the edge of the airport's circle (pressure_anchor_nm; 0 brings back 5.1.8)
- A wrong altimeter setting is caught where airports are few: a station far from the others was only left out when 3 airports lay within 100 nm, which northern Canada, Alaska and islands often do not have. There it is now checked against the global model's sea-level pressure (pressure_model_check)
- No pressure dip after each update: X-Plane blends its own base weather in while it fades new weather in, so the pressure at the aircraft dipped toward the base for a minute or two after every update and climbed from standard pressure for 2-3 minutes at each start. X-Plane's base sea-level pressure is now set to WXPlane's at the aircraft while WXPlane runs, and put back when it is switched off (xp_base_pressure)

## 5.1.8
- No more false thunderstorms and lightning in heavy rain: a thunderstorm from the radar now needs something besides the radar's strength to agree - thunder, CB or lightning reported by an airport within 60 nm, a thunderstorm in the global model, or (over the US) a radar echo top of 7 km or more. Without that it is built as showers (when showers are reported or in the model, with no cumulonimbus and no lightning) or as steady rain. In a winter front over Dublin that reported light rain and drizzle, 42 radar squares had become thunderstorms with lightning everywhere: melting snow a kilometre or two up shows far stronger on radar than the rain that falls (storm_support; 0 brings back 5.1.7)
- X-Plane's own preset clouds no longer show through: with a manual weather preset (IFR, say) its clouds, rain and low visibility stayed under WXPlane's weather wherever the reports were clear, so a CAVOK airport sat under an IFR overcast. While WXPlane sets the weather, X-Plane's base clouds and rain are cleared and its base visibility raised to 10 sm; the preset's values are put back when WXPlane is switched off (xp_base_clear; 0 leaves them)
- Windows: 5.1.6 and 5.1.7 took a Windows path (D:\X-Plane 12\...) for an old Mac one. On every start they wrote a WXPlane.cfg.bak next to the settings, logged "settings could not be moved", and removed the METAR files in Output/real weather (WXPlane writes its own again within minutes). The settings themselves were never changed. Fixed; a WXPlane.cfg.bak left over can be deleted

## 5.1.7
- No more flat-topped towers in light rain (Europe): squares of light rain stood up to 5 km above a low deck, each its own height, with straight sides. Europe's radar has no echo tops, and the estimate made for showers gave even the lightest rain a cloud at least 3 km tall; light steady rain now falls from the cloud the stations and the global model have there. A single speckled pixel no longer makes a whole radar square of light rain count as showers, and low cloud just above the field is no longer taken for ground fog (which kept it out of the cloud smoothing)

## 5.1.6
- Mac: WXPlane's settings file and the METAR file for add-ons are now where they belong (Output/preferences/WXPlane.cfg, Output/real weather). X-Plane gives a plugin on a Mac old-style paths unless it asks for normal ones, and WXPlane did not ask: since the first Mac build its settings were a file in X-Plane's main folder with the whole path as its name, and 5.1.5's METAR folder the same. On the first start the settings are moved (nothing is lost; a WXPlane.cfg already in Output/preferences, which never took effect, is kept as WXPlane.cfg.bak) and the stray folder is removed. Windows and Linux are unchanged

## 5.1.5
- Clouds in rain and storms: no more square, slab-like clouds. Decks no longer end in vertical walls as high as the deck is deep, tops are no longer one flat level across the area, and the dry gaps between rain no longer open into square pits in solid cloud. A deck's top now comes down where it thins out, deep decks have uneven tops, and few or scattered clouds are no longer made as deep as the frontal cloud above them (deck_shape; 0 brings back 5.1.4's clouds)
- Altimeter at airports above sea level: with the reported QNH set, the altimeter reads the field elevation on a cold or hot day too. WXPlane sent the QNH as X-Plane's sea-level pressure; X-Plane works pressure out through the real temperatures, so the altimeter was 30-50 ft out at fields around 650 ft and hundreds of feet at high fields in cold or hot air (qnh_temp_correct)
- Tropopause: a front under a jet stream is no longer taken for the tropopause, and its height no longer steps by thousands of feet between neighbouring weather records across a jet stream; the temperature at the tropopause belongs to the height written (tropo_smooth)
- X-Plane's own variation and evolution of its base weather are held off while WXPlane sets the weather (put back when WXPlane is switched off), and Log.txt says when X-Plane changes its base temperatures by itself (xp_base_steady)
- METARs for other add-ons: WXPlane writes the world's current METARs into X-Plane's real-weather folder (Output/real weather) every 10 minutes, as X-Plane's own METAR file. With X-Plane's real weather off, which WXPlane needs, X-Plane stopped writing that file, and add-ons that read it (Little Navmap, Pilot2ATC and others) showed METARs days or weeks old. Not while X-Plane's own real weather is on (xp_metar_file)
- European radar: steady rain and showers told apart from the reflectivity, as the US radar does, so steady rain is no longer built as convective cells; more, smaller squares for widespread rain (radar_natural_max 400)

## 5.1.4
- XPTablet: with Alpine Aviation's XPTablet installed, the WXPlane window fills the tablet's WXPlane page, with all its tabs, touch and scrolling (no Pop out tab there). XPTablet asks for it through a plugin message (embed.h)
- AviTab tab: only with AviTab itself, never on XPTablet's screen; its full-screen click window is there only while the mouse points at the tablet, so X-Plane's own pop-up messages can be dismissed again
- Overview: in a narrow window the °C / °F switch stands after the temperature instead of being cut off

## 5.1.3
- Map, worldwide: every airport in the world with a current METAR, as smaller dots by flight category; click one for its METAR (aviationweather.gov, every 10 minutes; world_metars)
- Map beyond the weather loaded into X-Plane, for the part in view: global-model winds aloft (Winds), cloud cover as grey shading (Clouds), pilot reports (PIREPs), ECMWF turbulence for the whole world at 1 degree (Turb), the whole US radar mosaic and Europe's radar (OPERA). Display only: none of it is sent to X-Plane, so the sim's frame rate is not affected
- Map: zoom out to 640, 1280 and 2500 nm
- AviTab tab: a WXPlane icon on AviTab's home screen (AviTab in the 3D cockpit); tapped, the WXPlane map fills the tablet, with its layers, range, altitude and info windows, until AviTab's Home. Works alongside AviTab Browser, whatever order X-Plane draws the add-ons in. Only with AviTab itself: no icon when AviTab is not running, or while XPTablet runs (avitab_tab, avitab_icon_x / avitab_icon_y)
- Settings: Detailed log. Off, Log.txt gets only WXPlane's main events, warnings and errors (detailed_log)
- Blend ring: measures against the weather sent over the aircraft (rain counts), judges the sky as a whole rather than layer by layer, and compares the sea-level pressure correctly (it stopped at 1-5 % under rain); shown only while the weather at the aircraft is changing
- Rain at an airport (from 5.1.2) and the first-load check: no second send of the first load (X-Plane's read-back lags what it draws by 2-3 minutes); Log.txt notes after 4 minutes whether it caught up

## 5.1.2
- Overcast (OVC) at a steady 97% coverage
- Rain at an airport: the airport's rain cloud is no longer cut to a thin sheet under the deck above it (it looked like fog, X-Plane dropped the overcast over it and no rain fell)
- Blend ring round the status dot: fills while X-Plane blends new weather in at the aircraft (shown only when the weather there is changing)
- Update notice: at start-up, a yellow notice in the window when a newer WXPlane is out on SkunkCrafts Updater, with a Dismiss button (update_check)
- Map: the local time under the cursor is right next to time-zone lines; Arizona (outside the Navajo Nation) and Saskatchewan, which keep standard time all year, are outlined in summer
- Turbulence add-on check: X-ProTurb (a FlyWithLua script) is now recognised; with XPRealistic, WXPlane's turbulence can run alongside it (Turbulence with XPRealistic, in Settings)
- Radar: the US radar download is retried after a short failure, and the rain-type check no longer flattens storms in an area just flown into
- Log.txt: when the blend settled at the aircraft, and whether X-Plane's read-back took the first load (it lags what X-Plane draws by 2-3 minutes)

## 5.1.1
- Cloud coverage varies within each METAR category – FEW 10–25%, SCT 35–50%, BKN 70–85%, OVC 97–100% (97% from 5.1.2) – leaning to the heavy end next to heavier sky and to the light end next to lighter or clear sky
- Cloud tops from the global model's humidity where it has cloud at a reported base (model_tops, on by default)
- Reported cloud bases kept exactly, also for decks reported close together; decks are never joined (with more decks than slots the lightest goes, never a storm)
- Clouds blend between neighbours only where the layers touch, start at the same height and are the same kind; no waves under the cloud, no layers out of order
- Overcast and broken decks next to an airport keep the airport's heights and coverage in the rain around it; radar squares over an airport are split finer
- Mist (BR) shown by the visibility alone, freeing a cloud slot; fog keeps its ground layer only near foggy airports
- Turbulence add-on check: the X-Crafts ERJ's EICAS no longer locks the turbulence settings on a Mac either
- Log.txt: a frame-rate check on every weather change (frame_check), and rain and model cloud cover at the aircraft

## 5.1
- Updates through SkunkCrafts Updater
- Turbulence tab: live EDR bar and 30 s g meter
- Windshear odds slider (0–1.0)
- One °T/°M and °C/°F setting for the whole window; dial, arrows, map rotation, heading lock, PIREP winds and storm bearings follow it
- Map tab: strongest cells merged within 3 nm, sortable, with a count; pilot report list beside the map; click either to fly the map there
- North/Heading Lock on the Winds & Temps and Airports tabs
- Softer storm edges, no cloud spires; smoother map radar
- Lists in whole rows with scroll bars and counts beside titles; popups never outside the map; altitude slider clear of the map; sharper logo; even tabs
- Aircraft plugins (e.g. ERJ EICAS) no longer lock turbulence settings
- Dim at night (Settings, on by default): the window dims with the daylight so the night cockpit no longer darkens while it is open
- Overcast (OVC) at 97% coverage, never thinned below 95% where it blends with its neighbours
- Broken (BKN) at 75–80% coverage (was 70%), varying from station to station
- Refresh and Pop out as tabs, with the status in a bubble above them
- All tabs stay up during the first download; a slow download shows "Still downloading… 0:47" instead of a frozen countdown
- Map popups keep off the map's buttons and can't be dragged onto each other ("max popups" fixed)
- North Lock: north is the north at the + when the map is moved off the aircraft (°M turns the map with the local variation); "Center On Aircraft"
- Pop-in opens a fresh window in the sim; sturdier METAR/ATIS reading
- Australia/New Zealand daylight saving time; rough-top clouds keep their deck's layers; many smaller fixes

## 5.0
- Winds aloft, clouds and time zones on the map, with an altitude slider (ACFT / SFC / COMP)
- Units per section, PIREPs of every type, draggable map popups
- Turbulence add-on detection (ActiveSky XP, xProTurb …), OPERA backup feed, search by FAA code, 320 nm zoom
