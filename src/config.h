#pragma once
#include <string>

namespace wx {

constexpr int kConfigVersion = 32;   // bumped when defaults change; older config files get the new start-up defaults once

struct Config {
    bool enabled = true;          // master switch (also in the plugin menu)
    bool useAtis = true;          // merge D-ATIS data for airports near the aircraft
    bool frameCheck = true;       // the frame-time recorder: logs the frame rate around every weather change, and when X-Plane's clouds settle
    bool avitabTab = true;        // a WXPlane icon on AviTab's home screen (3D cockpit AviTab): the map on the tablet
    double avitabIconX = 0.357, avitabIconY = 0.568;   // the icon's centre on AviTab's home screen, 0..1 from the left / the bottom
    bool detailedLog = true;      // Log.txt gets WXPlane's detail lines (record dumps, weather watch, blend, frame and visibility checks...); off: only the main events and problems
    bool xpBaseClear = true;      // 5.1.8: X-Plane's own base clouds and rain cleared (its manual preset's) while WXPlane sets the weather (baseSteady)
    double localWeatherNm = 15;   // 5.1.10: an airport's low cloud and showers fade out of gap-fill records from here to 3x here (0 = copied out to the search radius)
    double cloudBrightness = 1.0; // X-Plane's cloud lighting (ambient light on clouds), 1.0 (X-Plane's own) .. 3.0 whitest (5.1.11; 5.1.10 had 0.5-2.0); the slider shows (x-1)/2 as 0-100 %
    double highCloudSpreadNm = 100; // 5.1.11: a high deck (12,000 ft and up) an airport reports reaches the records of airports that cannot report that high, fading out by here (0 = off)
    double naturalDryMaxNm = 12;  // 5.1.11: dry squares of the radar's natural picture wider than this are split (0 = keep 24 nm squares)
    double naturalDryOverlap = 0.9; // 5.1.11: a dry square's record radius as a share of its side, 0.9-1.5 (0.9 as rain squares; more overlap made walls in the harness)
    bool stormSkirt = true;       // 5.1.11: a ring of lower towering cumulus around thunderstorm cores that stand alone (no vertical walls)
    bool tempFahrenheit = false;  // 5.1.14: the window's °C / °F switch (temp_unit = C or F)
    bool windMagnetic = false;    // 5.1.14: the window's °T / °M switch for airport winds (wind_reference = true or magnetic)
    double visSmoothNm = 10;      // 5.1.15: area records' visibility eased towards their neighbours' (Gaussian sigma, nm; 0 = off)
    bool dumpRecords = false;     // 5.1.11: write every record of each update to Output/preferences/WXPlane-records.csv
    bool xpBasePressure = true;   // 5.1.9: X-Plane's own base sea-level pressure set to WXPlane's at the aircraft (it shows through while X-Plane fades records in)
    bool stormSupport = true;     // 5.1.8: a thunderstorm from the radar needs a report, the model or a high echo top to agree (confirmConvection)
    bool xpMetarFile = true;      // 5.1.5: the world's METARs written as X-Plane's own METAR file (Output/real weather), for add-ons that read it
    bool worldMetars = true;      // the map shows every current METAR in the world (aviationweather.gov, every 10 min): display only, never sent to X-Plane
    bool updateCheck = true;      // at start-up, ask the SkunkCrafts release which version is out; a newer one gets a yellow notice in the window
    bool nightDim = true;         // the in-sim window dims with the daylight (X-Plane's auto exposure counts it at night)
    bool useAloft = true;         // NOAA winds/temps aloft instead of X-Plane's own above the surface
    // X-Plane cloud type for low/overcast layers: 1 = stratus (smooth sheet, curtain-like edges), 2 = cumulus, 3 = cumulonimbus.
    // 2 since 2026-11-04: X-Plane flies 3 as a thunderstorm cloud, with strong up- and downdrafts, so with every deck at 3 an aircraft
    // in or near ordinary cloud (around mountains especially) lost 2000 ft and could not hold altitude.
    double lowCloudType = 2.0;
    // Stratus look for overcast decks (low stratus and mid-level altostratus): between stratus (1) and cumulus (2). 1.0 renders as a smooth
    // sheet with hard vertical edges, so the default is a mix; broken low decks get halfway between this and low_cloud_type.
    double stratusCloudType = 1.5;
    bool modelTops = true;            // the tops of reported decks (and steady rain) from the global model's cloud cover, where it has cloud at the base
    bool modelClouds = true;          // cloud layers above 12,000 ft AGL from the global model's cloud cover on pressure levels
    bool oceanModelWeather = true;    // no airport within the search radius: the global model's surface weather around the aircraft
    bool modelCirrus = true;          // add cirrus from the global model's high cloud cover where the reports cannot see it
    double stormTopVariationM = 1500; // estimated storm tops (no radar echo-top data) vary by up to +/- this, stable per block, so tops are not one flat plateau
    double startupCalmS = 1.5;        // scenery loading must have been finished this long before the first download starts
    double regenWaitS = 1.5;          // pause between X-Plane's weather reset and our first update
    bool regenWeatherOnStart = true;  // before the first load is applied, run X-Plane's own 'regenerate weather' command so none of its previous clouds are left
    double radarMinutes = 5;         // storm radar (MRMS publishes every ~2 min) is refetched this often, on its own
    bool stormSmoothTops = true;  // tame lone tall echo tops that render as thin spikes
    int updateMinutes = 5;        // periodic refresh
    double searchNm = 120;        // METARs are fetched within this distance of the aircraft
    int maxStations = 40;         // nearest N stations are applied
    double radiusNm = 30;         // influence radius of each report
    double atisRangeNm = 35;      // ATIS lookups for airports this close to the aircraft
    int atisMaxAirports = 2;
    double maxAgeHours = 3;       // ignore older METARs
    double refetchMoveNm = 40;    // refresh early when the aircraft moves this far from the last fetch point
    bool fogLayer = true;         // render FG/BCFG/MIFG/VV as a ground-hugging stratus layer
    double fogTopAglM = 200;      // depth of a full fog layer (thin layers shimmer when seen from above)
    bool fogHaze = true;          // fog / mist / haze also cap visibility (and saturate the air for fog)
    int normalCeilingFt = 10000;  // reach of a report that has no aloft data (X-Plane default)
    int cruiseCeilingFt = 60000;  // reach of a report carrying winds/temps aloft (FL600)
    double aloftRangeNm = 250;    // use global-model points up to this far from each weather report
    int aloftStations = 4;        // global-model points blended per report
    double clearVisM = 40000;     // visibility used for "10 SM / 9999 or more" and when a report gives none
    bool visCapWeather = true;    // "10 km or more" with rain/drizzle/snow or a ceiling below 2,000 ft: 12-25 km instead of clear_vis_m
    double roughMinCoverage = 0.65; // layers at least this solid get rough-top records (0.65 = broken and overcast; 0.85 = overcast only)
    bool topBumps = false;        // EXPERIMENTAL: scatter records over thick overcasts that differ from the parent only by a slightly higher top
    int bumpCount = 10;           // rough-top records per overcast station
    int bumpMax = 200;            // most of them in one update
    int bumpFillCount = 1;        // rough-top records per gap-fill tile that carries an overcast
    double bumpHeightM = 550;     // how far a bump can stand above the deck top (m)
    double bumpRadiusFactor = 0.26; // record radius = this x the station record radius
    double visScale = 1.0;        // factor on reported visibility below 10 SM before it goes to X-Plane (1 = exactly the METAR/ATIS value)
    bool visAutocal = false;      // compare what X-Plane reports with the METAR/ATIS and correct our input (5.1.10: off by default, see config v32)
    int visCheckS = 100;          // seconds after an update to run that comparison
    // Radar storms (NOAA MRMS mosaic, optional global fallback)
    bool radar = true;            // turn radar echoes into storm cells
    double radarRangeNm = 150;    // storms within this distance of the aircraft
    double stormRadiusFactor = 1.3;   // storm record radius = this x radar cell size (min 6 nm); cells sit at the centre of their echo (storm_centroid), up to half a block off the grid, so 1.3 keeps them overlapping each other and the gap-fill tiles
    bool stormCentroid = true;       // a storm cell sits at the reflectivity-weighted centre of its echo instead of the block centre (breaks up the square grid)
    double stormRainBlend = 0.4;     // 0..0.8: pull each cell's reflectivity (rain rate) toward its neighbours', so rain steps between blocks round off
    double stormTopStepM = 250;      // storm tops are rounded to this step (smaller = fewer terraces between neighbouring cells, more records change between updates)
    double stormTopBlend = 0.4;      // 0 = only tall spikes are clipped; 0.3-0.5 also pulls every top toward its neighbours (rounds plateau steps)
    double stormTopVariationKnownM = 0; // fixed per-block height variation (m) added to MEASURED echo tops too (estimated tops always use storm_top_variation_m)
    int stormRimRings = 3;           // 1..3: how many fading rings of rim cells go around a storm (more = softer, rounder edge, more records)
    bool stormReplacesFill = true;   // no background (gap-fill) tile where a confirmed storm cell covers: its low deck would cut a canyon through the storm
    bool stormFillPits = true;       // a block much lower than the ring of blocks around it is lifted toward them (no sheer rectangular craters inside a storm)
    double stormTopMaxDropM = 0;     // largest top difference allowed between neighbouring storm cells, per cell width (0 = off)
    bool stormBaseSmooth = true;     // storm cells next to each other share a smoothed cloud base, so the underside has no steps where nearest stations differ
    int loadFadeS = 60;              // the weather window's start-up countdown: seconds X-Plane is given to blend a rebuilt weather in
    int stormLevelDelayS = 30;       // the intensity-outline records follow the rest of an update this many seconds later, in their own update
    bool stormLevelContours = true;  // the same smooth outline for every intensity level inside a storm (30/40/50 dBZ), so cores are curved, not grid squares
    bool stormContour = true;        // draw one smooth, randomised outline around the storm blocks (instead of random rim rings) and keep the records inside it
    bool stormRim = true;            // ragged, tapered rim cells around the confirmed storm blocks (and in their inner corners), so outlines are not square walls
    bool stormFillHoles = true;      // a block enclosed by storm cells but missing from the kept set (cap, weak echo, no echo) gets a cell interpolated from its neighbours
    double radarCellNm = 12;      // block size one storm record represents
    int radarMaxCells = 60;       // cap on storm records handed to X-Plane
    // Natural radar picture (2026-11): instead of 12 nm blocks, the radar mosaic is smoothed, given a gentle random warp (stable between
    // updates) and covered with records that are small where the picture changes (edges, intensity steps) and large where it does not.
    bool radarNatural = true;
    bool smoothPressure = true;
    double pressureAnchorNm = 30;     // 5.1.9: the pressure field is each airport's own around it, back to the smooth mean over about this distance (0 = 5.1.8's smooth mean)
    bool pressureModelCheck = true;   // 5.1.9: where fewer than 3 airports lie within 100 nm, a station far from the global model's sea-level pressure is left out of the field
    bool groundSnow = true;           // 5.1.16: snow on the ground from the weather models (WXPlane.cfg only; runways always follow the reports)
    double dryRunwayMin = 45;         // minutes without precipitation before the runway is dried
    bool windshear = true;            // realistic windshear (menu: Enable Realistic Windshear), on by default since config v29
    int windshearSeed = 1;            // fixed seed: the same weather gives the same windshear fields
    double windshearGain = 2.5;       // X-Plane delivered ~40 % of the cells' outflow in the first microburst test (2026-11-06): sent this much stronger
    double windshearLeadS = 120;      // records are sent for the state this far ahead: X-Plane takes ~2 min to fade one in
    int diagVerbosity = 1;            // 0 = no flight-state log, 1 = events + a summary every 5 min, 2 = every 10 s
    bool stormCloudsAtStations = true; // a station inside a storm gets the storm cloud too (its circle was a hole in the storm deck)
    bool qnhAsSeaLevel = true;        // send the QNH as sea-level pressure (pressure_sl): X-Plane read it in pressure_alt as station pressure
    bool qnhTempCorrect = true;       // ...as the sea-level pressure X-Plane needs for that QNH at the field's height and temperatures (5.1.5): X-Plane works the
                                      // pressure at a field out through the real temperatures, so the QNH itself left the altimeter out at high, cold or hot fields
    bool deckShape = true;            // the shape of deep decks (5.1.5, "square clouds"): a deck is counted in whichever slot the records around carry it (it
                                      // was thinned to a fifth in the dry squares beside rain: pits with walls as high as the deck is deep), a few or
                                      // scattered clouds are not made as deep as the model's cloud, tops are uneven by up to a tenth of the depth, and a
                                      // deck gets shallower where the cloud around it ends; overlapping layers on one base are one layer (a rain
                                      // record's deck in the same slot as next door), empty-slot placeholders keep the deck's base but not its
                                      // top, and a deck's thin fringe is shallow. Off: as 5.1.4
    bool tropoSmooth = true;          // the tropopause height given to X-Plane is a smooth field over the records, each with its own temperature there (5.1.5);
                                      // off: every record its own tropopause, which X-Plane blended into one that was on neither profile across a jet stream
    bool xpBaseSteady = true;         // while WXPlane sets the weather: X-Plane's own "variation across region" 0 and "evolution over time" static (put back when
                                      // WXPlane is switched off); they move its temperatures, pressure and winds aloft away from what WXPlane writes
    bool fillQnhAtSeaLevel = true;    // gap-fill and radar records give X-Plane their QNH calibrated at sea level, not at the nearest station's elevation (which jumps by
                                      // thousands of feet from tile to tile in the mountains, so the same QNH made a different pressure in each record)
    bool regionWinds = true;          // write the winds aloft into X-Plane's region wind arrays: X-Plane ignores the upper wind layers of records (see pushRegionWinds)       // one smooth QNH field over all records (no pressure steps where records meet), airports keep their own within 2 hPa of it
    double cloudSmoothNm = 8.0;         // cloud edges: every layer is averaged over the records within ~3x this (Gaussian sigma, nm); 0 = off
    double emptyLayerCoverage = 0.01;   // coverage given to an empty cloud slot that takes a neighbour's height (no ribbons; 1% shows nothing, but keeps the height)
    int radarNaturalMax = 400;          // records the natural picture may use (rain and the dry records around it); 250 before 5.1.5 left 12-24 nm squares at the far side of widespread storms
    double radarNaturalFineNm = 3.0;    // smallest record near the aircraft (grows with distance, and when the budget runs short)
    double radarMinDbz = 20;      // ignore weaker echoes
    bool radarPrecipType = true;  // MRMS PrecipFlag: only convection becomes cumulonimbus; steady rain and snow are capped (bright band)
    double radarStratiformMaxDbz = 33;   // strongest reflectivity used for steady rain or snow (the melting-layer bright band reads 40-45 dBZ over light rain)
    double radarRainFullMmH = 40; // rain rate that maps to X-Plane's full precipitation (1.0)
    // Max turbulence (menu, bottom): 0 = no turbulence from WXPlane at all, 1 = full realism. Scales every turbulence
    // WXPlane sends: the real-data (EDR) turbulence, the storm turbulence and the gust turbulence at airports.
    double maxTurbulence = 1.0;
    double windshearOdds = 1.0;         // 0..1: how often windshear forms (1 = the realistic rate; 0 = none, like Max turbulence 0)
    bool realisticTurbulence = true;
    bool turbWithXPRealistic = false; // XPRealistic used for its sounds only (its motion off): WXPlane does the turbulence anyway (a customer, 2026-11-14)
    bool turbReports = true;          // pilot reports raise the turbulence outside GTGN coverage (SIGMETs/AIRMETs are map-only)  // menu: Enable Realistic Turbulence (NOAA GTGN in the US, ECMWF estimate elsewhere)
    bool radarEchoTops = true;    // download MRMS echo tops for storm heights
    double stormCoreCoverage = 0.95; // coverage of storm cells that are surrounded by other storm cells (35+ dBZ); rim cells keep storm_coverage_max, so only the outline breaks up
    double stormCoverageMax = 0.95; // coverage of the densest storm cloud
    double manualRefreshGapS = 60;   // menu refreshes closer together than this are coalesced into one
    bool manualRefreshImmediate = false; // Refresh Weather from the menu: true = the new weather appears at once but the sim freezes for a few seconds; false = it fades in
    bool firstLoadImmediate = true;  // the start-up updates (stations, then radar storms) skip X-Plane's slow fade-in, so the clouds do not dissolve in patches
    int keptAirportsMax = 200;    // airports left in place behind the aircraft before one replacing clean-up update
    double applyFrameMs = 6.0;    // in flight, records are handed over at most this long per tick (0 = all in one update)
    int applyPerTick = 500;       // most records handed to X-Plane in one update; every update makes the sim rebuild, so fewer is better
    int startupDelayS = 0;        // wait this long after the plugin loads before the first download
    bool fillGaps = true;            // fill the gaps between station circles so every point takes the nearest station's weather
    int fillRangeNm = 60;            // ...within this distance of the aircraft
    int fillFarRangeNm = 120;        // coarse fill out to here (never beyond the METAR search radius)
    int fillFarCellNm = 30;          // ...on a grid this size
    int fillCellNm = 12;             // ...using location records on a grid this size
    bool fillStagger = false;         // offset every other row of the fill grid by half a tile and wobble each tile a little, so cloud edges are not grid steps. Off by default: in X-Plane it opened clear gaps under storms with thin ribbons of cloud along them (2026-11-03)
    double stationRadiusFactor = 0.49; // station radius = this x distance to nearest neighbour (0.49 = circles just touch; above that they overlap and X-Plane blends the edge)
    double fillRadiusFactor = 1.0;    // gap-fill record radius = this x grid cell size (0.71 would just cover the corners; 1.0 overlaps the neighbouring tiles and the storm cells so no gap is left)
    bool stationRadiusAuto = true;   // shrink each station's radius so close neighbours do not blend into it
    bool startupWaitFps = false;     // true: hold the first update until the frame rate has been steady for a few seconds (up to startup_max_wait_s)
    bool startupStaged = false;      // true: first update = METAR/ATIS/winds only, radar storms follow startup_radar_delay_s later
    int startupRadarDelayS = 8;      // staged start-up: seconds after the first update before radar storms are added
    int startupMaxWaitS = 90;        // never hold the first update back longer than this after the sim starts running
    bool startupWaitScenery = false; // also wait (up to 2.5 min) until X-Plane reports scenery loading finished
    int transitionS = 0;          // first load: release the weather records evenly over this many seconds (0 = all in one update, recommended: each extra update is another hitch)
    int updateTransitionS = 0;    // later updates: same, for the records that changed       
};

bool loadConfig(const std::string& path, Config& cfg);
bool saveConfig(const std::string& path, const Config& cfg);

} // namespace wx
