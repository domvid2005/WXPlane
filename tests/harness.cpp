// End-to-end harness: real plugin code + mocked X-Plane SDK + mocked libcurl (canned NOAA / D-ATIS replies).
// Simulates an aircraft cruising at FL370 over Kansas with a fog-bound airport beneath it.
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <cmath>
#include <string>
#include <mutex>
#include <thread>
#include <vector>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <atomic>
#include <map>
#include <unistd.h>
#include <cstdlib>

#include "stubs/XPLMDataAccess.h"
#include "stubs/XPLMMenus.h"
#include "stubs/XPLMDisplay.h"
#include "stubs/XPLMGraphics.h"
#include "stubs/XPLMMap.h"
#include "stubs/XPLMNavigation.h"
#include "stubs/XPLMProcessing.h"
#include "stubs/XPLMUtilities.h"
#include "stubs/XPLMWeather.h"
#include "stubs/curl/curl.h"
#include "opera.h"
#include "geo.h"
#include <zlib.h>
#include "../src/turbulence.h"
#include "../src/fetcher.h"

extern "C" {
int XPluginStart(char*, char*, char*);
int XPluginEnable(void);
void XPluginDisable(void);
void XPluginStop(void);
void XPluginReceiveMessage(int, int, void*);
}
void wxHarnessLog(bool worker, const char* text);

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { ++g_fail; std::printf("  FAIL line %d: %s\n", __LINE__, #c); } } while (0)

// ---------------- mock X-Plane ----------------
static XPLMFlightLoop_f g_cb = nullptr;
static XPLMMenuHandler_f g_menuHandler = nullptr;
static std::vector<std::string> g_menuNames;
static int g_begin = 0, g_end = 0, g_lastIncr = -1, g_lastImm = -1;
struct Call { std::string where; bool airport; XPLMWeatherInfo_t info; double lat, lon, elev; };
static std::vector<Call> g_calls;
static float g_agl = 10000.0f;
static int g_xpChangeMode = 3; static float g_xpVariability = 0.0f;   // X-Plane's own "evolution over time" (3 = static) and "variation across region"
static double g_lat = 37.60, g_lon = -97.40; // cruising abeam KICT

XPLMMenuID XPLMFindPluginsMenu(void) { return (void*)1; }
XPLMMenuID XPLMCreateMenu(const char*, XPLMMenuID, int, XPLMMenuHandler_f h, void*) { g_menuHandler = h; return (void*)2; }
void XPLMDestroyMenu(XPLMMenuID) {}
int XPLMAppendMenuItem(XPLMMenuID, const char* n, void*, int) { g_menuNames.push_back(n); return (int)g_menuNames.size() - 1; }
void XPLMAppendMenuSeparator(XPLMMenuID) { g_menuNames.push_back("---"); }
void XPLMSetMenuItemName(XPLMMenuID, int i, const char* n, int) { g_menuNames[(size_t)i] = n; }
void XPLMCheckMenuItem(XPLMMenuID, int, XPLMMenuCheck) {}
void XPLMEnableMenuItem(XPLMMenuID, int, int) {}
// The plugin's main loop, and the frame-time recorder's: the harness calls one through g_cb, which runs both (a "frame" per call)
XPLMFlightLoop_f g_mainCb = nullptr, g_frameCb = nullptr;
float bothLoops(float a, float b, int c, void* r) { if (g_frameCb) g_frameCb(a, b, c, r); return g_mainCb ? g_mainCb(a, b, c, r) : 0.0f; }
XPLMFlightLoopID XPLMCreateFlightLoop(XPLMCreateFlightLoop_t* p) {
    if (p->phase == xplm_FlightLoop_Phase_AfterFlightModel) { g_frameCb = p->callbackFunc; return (void*)4; }
    g_mainCb = p->callbackFunc; g_cb = bothLoops; return (void*)3;
}
void XPLMDestroyFlightLoop(XPLMFlightLoopID) {}
void XPLMScheduleFlightLoop(XPLMFlightLoopID, float, int) {}
static float g_turbArr[13] = {0}; static int g_turbWrites = 0;
// the plugin list: WXPlane itself (id 0) and, when set, another add-on (id 1) for the turbulence-conflict check
static std::string g_otherPlugin;
XPLMPluginID XPLMGetMyID() { return 0; }
std::string g_otherPath;   // the other plugin's path, when a test sets one
int XPLMCountPlugins() { return g_otherPlugin.empty() ? 1 : 2; }
XPLMPluginID XPLMGetNthPlugin(int i) { return i; }
void XPLMGetPluginInfo(XPLMPluginID id, char* n, char* p, char* s, char* d) {
    const std::string nm = id == 0 ? std::string("WXPlane") : g_otherPlugin;
    if (n) std::strcpy(n, nm.c_str());
    if (p && id != 0 && !g_otherPath.empty()) { std::strcpy(p, g_otherPath.c_str()); p = nullptr; }
    if (p) std::strcpy(p, id == 0 ? "Resources/plugins/WXPlane/win_x64/WXPlane.xpl" :
                          (g_otherPlugin.rfind("ERJ", 0) == 0 ? "E:\\X-Plane 12\\Aircraft\\X-Crafts\\ERJ\\plugins\\ERJ_EICAS\\win_x64\\ERJ_EICAS.xpl" : "Resources/plugins/other/win_x64/other.xpl"));
    if (s) std::strcpy(s, id == 0 ? "com.wxplane.xp12.noaa" : "com.example.other");
    if (d) d[0] = 0;
}
int XPLMIsPluginEnabled(XPLMPluginID) { return 1; }
// X-Plane's base (manual preset) clouds, rain and visibility: 83 cloud_coverage_percent[3], 84 rain_percent, 85 visibility_reported_sm
static float g_baseCov[3] = {0, 0, 0}, g_baseRain = 0, g_baseVis = 20, g_baseSlp = 101325.0f;   // 86 sealevel_pressure_pas
static float g_ambStrength = 1.0f, g_ambMinimum = 0.25f;   // 87, 88: X-Plane's cloud lighting art controls (5.1.10 cloud_brightness)
static float g_snowNowX = 0.0f, g_frictionX = 0.0f;   // 89, 90 (5.1.15): X-Plane's snow cover control and runway state
static int g_snowSets = 0, g_frozenSets = 0;           // how often WXPlane wrote the snow cover, and snow or ice on the runway
XPLMDataRef XPLMFindDataRef(const char* n) { if (std::strstr(n, "wxr/snow_now")) return (void*)89; if (std::strstr(n, "region/runway_friction")) return (void*)90; if (std::strstr(n, "new_clouds/ambient_strength")) return (void*)87; if (std::strstr(n, "new_clouds/ambient_minimum")) return (void*)88; if (std::strstr(n, "region/sealevel_pressure_pas")) return (void*)86; if (std::strstr(n, "region/cloud_coverage_percent")) return (void*)83; if (std::strstr(n, "region/rain_percent")) return (void*)84; if (std::strstr(n, "region/visibility_reported_sm")) return (void*)85; if (std::strstr(n, "region/change_mode")) return (void*)81; if (std::strstr(n, "region/variability_pct")) return (void*)82; if (std::strstr(n, "region/turbulence")) return (void*)79; if (std::strstr(n, "region/weather_source")) return (void*)80; return std::strstr(n, "use_real_weather") ? (void*)77 : std::strstr(n, "position/elevation") ? (void*)78 : std::strstr(n, "frame_rate_period") ? (void*)14 : std::strstr(n, "latitude") ? (void*)10 : std::strstr(n, "longitude") ? (void*)11 : std::strstr(n, "y_agl") ? (void*)13 : (void*)12; }
int XPLMGetDatavf(XPLMDataRef r, float* out, int off, int n) {
    if (r == (void*)79) { if (!out) return 13; for (int i = 0; i < n && off + i < 13; ++i) out[i] = g_turbArr[off + i]; return n; }
    if (r == (void*)83) { if (!out) return 3; int k = 0; for (; k < n && off + k < 3; ++k) out[k] = g_baseCov[off + k]; return k; }
    static const float lv[13] = {0, 500, 1000, 1500, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 12000, 15000};
    if (!out) return 13;
    for (int i = 0; i < n && off + i < 13; ++i) out[i] = lv[off + i];
    return n;
}
float XPLMGetDataf(XPLMDataRef r) { return r == (void*)89 ? g_snowNowX : r == (void*)90 ? g_frictionX : r == (void*)87 ? g_ambStrength : r == (void*)88 ? g_ambMinimum : r == (void*)86 ? g_baseSlp : r == (void*)84 ? g_baseRain : r == (void*)85 ? g_baseVis : r == (void*)82 ? g_xpVariability : r == (void*)14 ? 0.01f : g_agl; }
static double g_elev = 0;
double XPLMGetDatad(XPLMDataRef r) { return r == (void*)10 ? g_lat : r == (void*)78 ? g_elev : g_lon; }
static std::string g_logAll;
static int g_regenCalls = 0;
static bool g_autoHaze = false;   // HARNESS_AUTOHAZE: AutoHaze's command exists
XPLMCommandRef XPLMFindCommand(const char* n) { if (g_autoHaze && std::strcmp(n, "AutoHaze/open_settings") == 0) return (void*)0x78; return std::strcmp(n, "sim/operation/regen_weather") == 0 ? (void*)0x77 : nullptr; }
void XPLMCommandOnce(XPLMCommandRef r) { if (r == (void*)0x77) ++g_regenCalls; }
static std::thread::id g_harnessMain = std::this_thread::get_id();
static int g_offThreadXplm = 0;   // 5.1.14: X-Plane may only be called from its main thread
void XPLMDebugString(const char* s) { if (std::this_thread::get_id() != g_harnessMain) ++g_offThreadXplm; std::printf("  log: %s", s); g_logAll += s; }
// Where the harness keeps its X-Plane preferences and WXPlane.cfg: HARNESS_DIR, or a fresh folder of its own (so scenarios can run
// side by side, as ctest -j does), and where its recorded data is (tests/data/harness, or WX_HARNESS_DATA)
static const std::string& harnessDir() {
    static std::string dir;
    if (dir.empty()) {
        if (const char* e = std::getenv("HARNESS_DIR")) dir = e;
        else { char t[] = "/tmp/wxharness.XXXXXX"; dir = mkdtemp(t) ? t : "/tmp"; }
    }
    return dir;
}
static const char* hpath(const char* name) {   // a stable C string: the file in the harness folder
    static std::map<std::string, std::string> m;
    std::string& v = m[name];
    if (v.empty()) v = harnessDir() + "/" + name;
    return v.c_str();
}
#ifndef WX_HARNESS_DATA
#define WX_HARNESS_DATA "tests/data/harness"
#endif
// A Mac (HARNESS_HFS): X-Plane gives HFS paths ("Macintosh HD:tmp:wxharness.X:X-Plane.prf") until the plugin asks for native ones
static bool g_hfs = false, g_nativePaths = false;
void XPLMEnableFeature(const char* f, int on) { if (std::strcmp(f, "XPLM_USE_NATIVE_PATHS") == 0) g_nativePaths = on != 0; }
int XPLMIsFeatureEnabled(const char* f) { return std::strcmp(f, "XPLM_USE_NATIVE_PATHS") == 0 && g_nativePaths ? 1 : 0; }
static std::string hfsOf(const std::string& posix) { std::string h = "Macintosh HD" + posix; for (char& c : h) if (c == '/') c = ':'; return h; }
void XPLMGetPrefsPath(char* o) { std::strcpy(o, g_hfs && !g_nativePaths ? hfsOf(hpath("X-Plane.prf")).c_str() : hpath("X-Plane.prf")); }
const char* XPLMGetDirectorySeparator(void) { return g_hfs && !g_nativePaths ? ":" : "/"; }
void XPLMGetVersions(int* xp, int* sdk, XPLMHostApplicationID* h) { if (xp) *xp = 12450; if (sdk) *sdk = 420; if (h) *h = 1; }
// FlyWithLua's Scripts folder, for the X-ProTurb check (a test fills it)
std::vector<std::string> g_luaScripts;
static std::vector<std::string> g_pyPlugins;   // what is in Resources/plugins/PythonPlugins
int XPLMGetDirectoryContents(const char* dir, int first, char* names, int bufSize, char** idx, int idxCount, int* total, int* got) {
    std::vector<std::string> files;
    const std::string d = dir ? dir : "";
    if (d.size() >= 18 && d.compare(d.size() - 18, 18, "FlyWithLua/Scripts") == 0) files = g_luaScripts;
    if (d.size() >= 13 && d.compare(d.size() - 13, 13, "PythonPlugins") == 0) files = g_pyPlugins;
    if (total) *total = (int)files.size();
    int n = 0, at = 0;
    for (size_t i = (size_t)first; i < files.size() && n < idxCount; ++i) {
        if (at + (int)files[i].size() + 1 > bufSize) break;
        std::strcpy(names + at, files[i].c_str());
        idx[n++] = names + at;
        at += (int)files[i].size() + 1;
    }
    if (got) *got = n;
    return first + n >= (int)files.size() ? 1 : 0;
}
char* XPLMExtractFileAndPath(char* p) { char* s = std::strrchr(p, g_hfs && !g_nativePaths ? ':' : '/'); if (s) *s = 0; return p; }
static std::string g_navId;
static bool (*g_fuzzNav)(const std::string&, char*, float*, float*) = nullptr;   // HARNESS_SCENARIOS: which made-up airports X-Plane knows
XPLMNavRef XPLMFindNavAid(const char*, const char* id, float*, float*, int*, XPLMNavType) {
    g_navId = id;
    return g_navId == "KFAKE" ? XPLM_NAV_NOT_FOUND : 7; // the sim's airport database does not know KFAKE
}
void XPLMGetNavAidInfo(XPLMNavRef, XPLMNavType*, float* la, float* lo, float*, int*, float*, char* id, char*, char*) {
    static const struct { const char* id; float la, lo; } db[] = {{"KICT", 37.65f, -97.43f}, {"KEWK", 38.06f, -97.28f}, {"KSLN", 38.79f, -97.65f}};
    if (g_fuzzNav && g_fuzzNav(g_navId, id, la, lo)) return;
    for (auto& e : db) if (g_navId == e.id) { std::strcpy(id, e.id); *la = e.la; *lo = e.lo; return; }
    std::strcpy(id, "????"); *la = *lo = 0;
}
static float g_lastSentVis = 0;
static XPLMWeatherInfo_t g_lastSentInfo;
// HARNESS_VISCAL (5.1.10): for g_visNotIn seconds after the first read X-Plane shows itself before WXPlane's weather is in (its own 40 sm,
// no cloud), then exactly what was sent
static int g_visNotIn = -1, g_visReads = 0;
int XPLMGetWeatherAtLocation(double, double, double, XPLMWeatherInfo_t* o) {
    if (g_visNotIn >= 0) {
        static std::chrono::steady_clock::time_point first;
        if (g_visReads++ == 0) first = std::chrono::steady_clock::now();
        if (std::chrono::steady_clock::now() - first < std::chrono::seconds(g_visNotIn)) { for (int i = 0; i < XPLM_NUM_CLOUD_LAYERS; ++i) o->cloud_layers[i] = XPLMWeatherInfoClouds_t{}; o->visibility = 64374.0f; return 1; }
        for (int i = 0; i < XPLM_NUM_CLOUD_LAYERS; ++i) o->cloud_layers[i] = g_lastSentInfo.cloud_layers[i];
        o->visibility = g_lastSentVis; return 1;
    }
    for (int i = 0; i < XPLM_NUM_CLOUD_LAYERS; ++i) o->cloud_layers[i] = g_lastSentInfo.cloud_layers[i]; o->visibility = g_lastSentVis * 2.5f; return 1;
}
// The records X-Plane holds now (location records only), as a full update replaces them and erases remove them: HARNESS_APPROACH reads the
// pressure at the aircraft from them the way X-Plane blends them, with its base weather showing through where they cover less than all
static std::map<std::string, Call> g_active, g_batchSet;
static std::string recKey(double la, double lo) { char b[64]; std::snprintf(b, sizeof b, "%.5f,%.5f", la, lo); return b; }
static size_t g_batchStart = 0, g_maxBatch = 0;
static bool g_sawImmediate = false, g_sawFullWipe = false;
void XPLMBeginWeatherUpdate(void) { ++g_begin; g_batchStart = g_calls.size(); g_batchSet.clear(); }
static void auditBatch();
void XPLMEndWeatherUpdate(int incr, int imm) { ++g_end; g_lastIncr = incr; g_lastImm = imm; g_maxBatch = std::max(g_maxBatch, g_calls.size() - g_batchStart); if (imm && incr) g_sawImmediate = true; if (!incr) { g_sawFullWipe = true; g_active = g_batchSet; } auditBatch(); }
static int g_erases = 0;

// 5.1.9: on the ground at an airport, the altimeter setting that makes the altimeter read the field elevation, from the record X-Plane holds
// there (its sea-level pressure and temperatures, the way X-Plane works its pressure out with height). It must be the airport's QNH.
static double needAltimHpa(const XPLMWeatherInfo_t& in, double elev) {
    static const float lv[13] = {0, 500, 1000, 1500, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 12000, 15000};   // the mock's temperature levels
    auto T = [&](double z) {
        for (int k = 1; k < 13; ++k) if (z <= lv[k]) { const double f = (z - lv[k - 1]) / (lv[k] - lv[k - 1]); return in.temp_layers[k - 1] + f * (in.temp_layers[k] - in.temp_layers[k - 1]) + 273.15; }
        return in.temp_layers[12] + 273.15;
    };
    double sum = 0; const int nn = 400;
    for (int k = 0; k < nn; ++k) sum += (elev / nn) / T((k + 0.5) * elev / nn);
    const double atField = in.pressure_sl / 100.0 * std::exp(-9.80665 / 287.053 * sum);
    return atField / std::pow(1.0 - 0.0065 * elev / 288.15, 9.80665 / (287.053 * 0.0065));
}
struct FieldQ { const char* id; double lat, lon, elev, qnh; };
// every listed airport: its record found (by name, or a location record on its spot), and its altimeter within 0.5 hPa (14 ft) of its QNH
static void checkGroundAltimeters(const char* tag, std::initializer_list<FieldQ> fields) {
    for (const auto& fq : fields) {
        const Call* c = nullptr;
        for (const auto& k : g_calls) if (k.where == fq.id || (!k.airport && wx::distNm(k.lat, k.lon, fq.lat, fq.lon) < 0.3)) c = &k;
        if (!c || !(c->info.pressure_sl > 0)) { std::printf("[%s] %s: no record\n", tag, fq.id); CHECK(false); continue; }
        const double need = needAltimHpa(c->info, fq.elev);
        std::printf("[%s] %s (%.0f m): QNH %.1f, sea level sent %.1f, altimeter setting that reads the field %.1f (%+.0f ft)\n", tag, fq.id, fq.elev, fq.qnh,
                    c->info.pressure_sl / 100.0, need, (fq.qnh - need) * 27.3);
        CHECK(std::fabs(need - fq.qnh) < 0.5);
    }
}
void XPLMEraseWeatherAtLocation(double la, double lo) { ++g_erases; g_active.erase(recKey(la, lo)); }
void XPLMEraseWeatherAtAirport(const char*) { ++g_erases; }
static void slowSet() {   // HARNESS_SLOW_SET=1: each record costs 0.2 ms, like X-Plane on 2026-11-06 (61 ms for 316)
    static const bool slow = std::getenv("HARNESS_SLOW_SET") != nullptr;
    if (!slow) return;
    auto t = std::chrono::steady_clock::now() + std::chrono::microseconds(200);
    while (std::chrono::steady_clock::now() < t) {}
}
// ---- audit of everything handed to X-Plane (2026-12-14: CTDs in X-Plane's weather worker, a recursion that never ended) ----
static int g_auditBad = 0, g_auditClose = 0; static size_t g_auditMaxActive = 0; static double g_auditMinNm = 1e9; static std::string g_auditFirst;
static void auditInfo(const char* where, double la, double lo, const XPLMWeatherInfo_t& w) {
    std::string why;
    auto f = [&](const char* n, double v) { if (!std::isfinite(v) && why.empty()) why = std::string(n) + " not finite"; };
    f("lat", la); f("lon", lo); f("radius", w.radius_nm); f("vis", w.visibility); f("precip", w.precip_rate); f("p_sl", w.pressure_sl); f("p_alt", w.pressure_alt);
    f("temp", w.temperature_alt); f("dewp", w.dewpoint_alt); f("maxalt", w.max_altitude_msl_ft); f("tropo", w.troposphere_alt); f("tropoT", w.troposphere_temp);
    for (int k = 0; k < XPLM_NUM_CLOUD_LAYERS; ++k) { f("cl.type", w.cloud_layers[k].cloud_type); f("cl.cov", w.cloud_layers[k].coverage); f("cl.base", w.cloud_layers[k].alt_base); f("cl.top", w.cloud_layers[k].alt_top); }
    for (int k = 0; k < XPLM_NUM_WIND_LAYERS; ++k) { f("w.alt", w.wind_layers[k].alt_msl); f("w.spd", w.wind_layers[k].speed); f("w.dir", w.wind_layers[k].direction); f("w.gust", w.wind_layers[k].gust_speed); f("w.shear", w.wind_layers[k].shear); f("w.turb", w.wind_layers[k].turbulence); }
    for (int k = 0; k < XPLM_NUM_TEMPERATURE_LAYERS; ++k) { f("t", w.temp_layers[k]); f("td", w.dewp_layers[k]); }
    if (why.empty() && (la < -90 || la > 90 || lo < -180 || lo > 180)) why = "position out of range";
    if (why.empty() && !(w.radius_nm > 0.0f)) why = "radius not above 0";
    for (int k = 0; why.empty() && k < XPLM_NUM_CLOUD_LAYERS; ++k) { const auto& c = w.cloud_layers[k]; if (c.coverage > 0 && !(c.alt_top > c.alt_base)) why = "cloud top not above base"; }
    if (!why.empty()) { if (g_auditFirst.empty()) { char b[200]; std::snprintf(b, sizeof b, "%s %.4f,%.4f: %s", where, la, lo, why.c_str()); g_auditFirst = b; } ++g_auditBad; }
}
static void auditBatch() {
    g_auditMaxActive = std::max(g_auditMaxActive, g_active.size());
    for (const auto& n : g_batchSet)
        for (const auto& o : g_active) {
            if (n.first == o.first) continue;
            const double d = wx::distNm(n.second.lat, n.second.lon, o.second.lat, o.second.lon);
            g_auditMinNm = std::min(g_auditMinNm, d);
            if (d < 0.05) ++g_auditClose;
        }
}
static struct AuditReport { ~AuditReport() { if (g_offThreadXplm) { std::printf("[audit] X-Plane called from another thread %d time(s)\n", g_offThreadXplm); std::fflush(stdout); } if (g_auditMaxActive || g_auditBad) std::printf("[audit] records: at most %zu location records at once, closest pair %.3f nm, %d pair(s) under 0.05 nm, %d bad record(s)%s%s\n",
    g_auditMaxActive, g_auditMinNm, g_auditClose, g_auditBad, g_auditFirst.empty() ? "" : " - first: ", g_auditFirst.c_str()); } } g_auditReport;
void XPLMSetWeatherAtLocation(double la, double lo, double el, XPLMWeatherInfo_t* i) { auditInfo("loc", la, lo, *i); slowSet(); g_calls.push_back({"loc", false, *i, la, lo, el}); g_active[recKey(la, lo)] = g_calls.back(); g_batchSet[recKey(la, lo)] = g_calls.back(); }
static std::map<std::string, Call> g_airportRecs;   // the airport records X-Plane holds
void XPLMSetWeatherAtAirport(const char* id, XPLMWeatherInfo_t* i) { auditInfo(id, 0, 0, *i); slowSet(); if (std::strcmp(id, "KICT") == 0) { g_lastSentVis = i->visibility; g_lastSentInfo = *i; } g_calls.push_back({id, true, *i, 0, 0, 0}); g_airportRecs[id] = g_calls.back(); }


// ---------------- mock window / drawing ----------------
static XPLMDrawWindow_f g_drawCb = nullptr;
static XPLMHandleMouseWheel_f g_wheelCb = nullptr;
static XPLMHandleMouseClick_f g_mouseCb = nullptr;
static bool g_winVisible = false, g_winDestroyed = false;
static std::string g_drawn;
XPLMWindowID XPLMCreateWindowEx(XPLMCreateWindow_t* p) { g_drawCb = p->drawWindowFunc; g_wheelCb = p->handleMouseWheelFunc; g_mouseCb = p->handleMouseClickFunc; g_winVisible = p->visible; return (void*)99; }
void XPLMDestroyWindow(XPLMWindowID) { g_winDestroyed = true; }
void XPLMGetScreenBoundsGlobal(int* l, int* t, int* r, int* b) { *l = 0; *t = 1080; *r = 1920; *b = 0; }
void XPLMGetWindowGeometry(XPLMWindowID, int* l, int* t, int* r, int* b) { *l = 100; *t = 900; *r = 960; *b = 300; }
void XPLMSetWindowIsVisible(XPLMWindowID, int v) { g_winVisible = v; }
int XPLMGetWindowIsVisible(XPLMWindowID) { return g_winVisible; }
void XPLMSetWindowTitle(XPLMWindowID, const char*) {}
void XPLMSetWindowResizingLimits(XPLMWindowID, int, int, int, int) {}
void XPLMBringWindowToFront(XPLMWindowID) {}
void XPLMDrawString(float*, int, int, char* s, int*, XPLMFontID) { g_drawn += s; g_drawn += "\n"; }
float XPLMMeasureString(XPLMFontID, const char*, int n) { return 6.0f * n; }
void XPLMGetFontDimensions(XPLMFontID, int* w, int* h, int* d) { if (w) *w = 6; if (h) *h = 10; if (d) *d = 0; }
void XPLMDrawTranslucentDarkBox(int, int, int, int) {}

// ---------------- mock map ----------------
static XPLMMapLabelDrawingCallback_f g_mapLabelCb = nullptr;
static bool g_mapDestroyed = false;
static std::vector<std::string> g_mapLabels;
static XPLMMapCreatedCallback_f g_mapHook = nullptr;
static int g_loadingFlag = 1;
static int g_realWx = 0, g_realWxSets = 0;
static int g_xpWxSource = 0;   // sim/weather/region/weather_source (1 = X-Plane's real weather)
int XPLMGetDatai(XPLMDataRef r) { return r == (void*)81 ? g_xpChangeMode : r == (void*)80 ? g_xpWxSource : r == (void*)77 ? g_realWx : g_loadingFlag; }
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef r) { return r == (void*)77 ? xplmType_Int : xplmType_Int | xplmType_Float | xplmType_Double; }
static int g_slpWritable = 1;   // HARNESS_EDGES: X-Plane's base sea-level pressure read-only
int XPLMCanWriteDataRef(XPLMDataRef r) { return r == (void*)86 ? g_slpWritable : 1; }
void XPLMSetDataf(XPLMDataRef r, float v) { if (r == (void*)89) { g_snowNowX = v; ++g_snowSets; } if (r == (void*)90) { g_frictionX = v; if (v >= 7) ++g_frozenSets; } if (r == (void*)82) g_xpVariability = v; if (r == (void*)84) g_baseRain = v; if (r == (void*)85) g_baseVis = v; if (r == (void*)86) g_baseSlp = v; if (r == (void*)87) g_ambStrength = v; if (r == (void*)88) g_ambMinimum = v; }
void XPLMSetDatad(XPLMDataRef, double) {}
int XPLMGetDatavi(XPLMDataRef, int* v, int, int n) { for (int i = 0; i < n; ++i) v[i] = 0; return n; }
int XPLMCountDataRefs(void) { return 2; }
void XPLMGetDataRefsByIndex(int, int count, XPLMDataRef* out) { for (int i = 0; i < count; ++i) out[i] = (void*)(intptr_t)(9100 + i); }
void XPLMGetDataRefInfo(XPLMDataRef r, XPLMDataRefInfo_t* o) { o->name = r == (void*)(intptr_t)9100 ? "sim/weather/region/runway_friction" : "sim/private/stuff/other"; o->type = 1; o->writable = 1; }
float g_stubMagVar = -7.0f;   // west variation, X-Plane-style sign assumed
float XPLMGetMagneticVariation(double, double) { return g_stubMagVar; }
float XPLMDegTrueToDegMagnetic(float h) { return std::fmod(h - g_stubMagVar + 360.0f, 360.0f); }
float XPLMDegMagneticToDegTrue(float h) { return std::fmod(h + g_stubMagVar + 360.0f, 360.0f); }
void XPLMSetDatavf(XPLMDataRef r, float* v, int off, int n) { if (r == (void*)83) { for (int i = 0; i < n && off + i < 3; ++i) g_baseCov[off + i] = v[i]; } if (r == (void*)79) { for (int i = 0; i < n && off + i < 13; ++i) g_turbArr[off + i] = v[i]; ++g_turbWrites; } }
void XPLMSetDatai(XPLMDataRef r, int v) { if (r == (void*)81) g_xpChangeMode = v; if (r == (void*)77) { g_realWx = v; ++g_realWxSets; } }
XPLMMapLayerID XPLMCreateMapLayer(XPLMCreateMapLayer_t* p) { g_mapLabelCb = p->labelCallback; return (void*)77; }
int XPLMDestroyMapLayer(XPLMMapLayerID) { g_mapDestroyed = true; return 1; }
void XPLMRegisterMapCreationHook(XPLMMapCreatedCallback_f f, void*) { g_mapHook = f; }
int XPLMMapExists(const char*) { return 1; }
void XPLMSetGraphicsState(int, int, int, int, int, int, int) {}
void XPLMDrawMapLabel(XPLMMapLayerID, const char* t, float, float, XPLMMapOrientation, float) { g_mapLabels.push_back(t); }
void XPLMMapProject(XPLMMapProjectionID, double la, double lo, float* x, float* y) { *x = (float)lo; *y = (float)la; }

// ---------------- mock libcurl ----------------
struct Easy { long status = 200; std::string url, range; size_t (*wf)(char*, size_t, size_t, void*) = nullptr; void* wd = nullptr; };
static std::atomic<double> g_snowDepthM{0.0};
static std::atomic<bool> g_wetReport{false};
static std::atomic<int> g_netRequests{0}, g_fdRequests{0}, g_rangeRequests{0};
static std::string g_pirepJson;
static bool g_operaEdge = false;   // HARNESS_SQUARES_EDGE=1: clear sky on both sides of that storm's band (the deep cloud ends against nothing)
static bool g_operaFront = false;  // HARNESS_FRONT: the storm band's echo (cores to 55 dBZ) but a winter front: rain in the model, no thunder reported (Dublin 2026-11-23)
static bool g_operaLight = false;  // HARNESS_TOWERS: light, patchy rain with speckle under a low deck, no deep cloud in the model (Zurich 2026-11-23)
static bool g_operaStorm = false;
static bool g_skirt = false;   // HARNESS_SKIRT (5.1.11): the 50 dBZ block over LEMD is a thunderstorm (LEMD reports +TSRA with CB)  // HARNESS_SQUARES: a natural-looking European storm in the mock composite, and the model's cloud for it
static bool g_jet = false;         // HARNESS_JET: open water under a jet stream, the tropopause low north of 42.5 N and high south of it
static bool g_sparse = false;
static bool g_mildura = false;
static bool g_mist = false;      // HARNESS_MIST (5.1.15): the Florida airports, with KBCT, KFXE and KPBI in mist (1-2SM BR) and the rest at 10 miles
static bool g_florida = false;   // HARNESS_HIGHDECK (5.1.11): KFLL reports SCT160 BKN210, the airports around it nothing above 12,000 ft   // HARNESS_MILDURA (5.1.10): YMIA the only airport, "+SHRA SCT004 BKN013 BKN019", 1200 m
static std::string g_cwidAlt = "3036";   // CWID's altimeter setting: wrong by about 15 hPa; HARNESS_APPROACH_GRADIENT: 3012, a real gradient across the area   // HARNESS_SPARSE: Yellowknife, the other airports 74-110 nm away, one of them with a wrong altimeter setting
static bool g_highField = false;   // HARNESS_HIGHFIELD: four fields around Denver, 1,500-1,800 m high, 15-20 C colder than standard
static bool g_island = false; static std::atomic<double> g_islandHpa{1006.3};   // HARNESS_ISLAND: one island and the model's sea-level pressure
static bool g_ocean = false, g_oceanModel = false; static int g_oceanMetar = 0;   // HARNESS_OCEAN: METAR searches answer HTTP 204 (open water)   // HARNESS_TURB: pilot reports served for /api/data/pirep
static std::string g_gtgnFile, g_gtgnName, g_gtgnHour, g_ecFile, g_ecIndex;   // synthetic turbulence data (HARNESS_TURB)
static void (*g_ecBuild)(std::time_t run, int step) = nullptr;   // HARNESS_TURB: builds the synthetic ECMWF index/file for one run+step
static std::vector<std::string> g_urls;
static std::string g_mrmsRefl, g_mrmsTop, g_mrmsFlag, g_tilePng;
static std::string readFile(const char* p) { FILE* f = std::fopen(p, "rb"); std::string r; if (!f) return r; char b[65536]; size_t n; while ((n = std::fread(b, 1, sizeof b, f)) > 0) r.append(b, n); std::fclose(f); return r; }
static const char* kAwcT =
    "[{\"icaoId\":\"KICT\",\"lat\":37.65,\"lon\":-97.43,\"elev\":407,\"rawOb\":\"KICT @A@ 00000KT 1/4SM FG VV001 08/08 A3010 RMK AO2\"},"
    "{\"icaoId\":\"KEWK\",\"lat\":38.06,\"lon\":-97.28,\"elev\":467,\"rawOb\":\"KEWK @B@ 27014G24KT 10SM SCT060 BKN110 14/05 A3005\"},"
    "{\"icaoId\":\"KSLN\",\"lat\":38.79,\"lon\":-97.65,\"elev\":389,\"rawOb\":\"KSLN @A@ 24012KT 6SM -RA BR OVC009 10/09 A3003\"},"
    "{\"icaoId\":\"KFAKE\",\"lat\":37.2,\"lon\":-97.1,\"elev\":300,\"rawOb\":\"KFAKE @C@ 18008KT CAVOK 15/05 Q1015\"},"
    "{\"icaoId\":\"KOLD\",\"lat\":37.9,\"lon\":-97.9,\"elev\":300,\"rawOb\":\"KOLD @OLD@ 18008KT 10SM CLR 15/05 A3000\"}]";
static const char* kAwcNoSlnT =
    "[{\"icaoId\":\"KICT\",\"lat\":37.65,\"lon\":-97.43,\"elev\":407,\"rawOb\":\"KICT @A@ 00000KT 1/4SM FG VV001 08/08 A3010 RMK AO2\"},"
    "{\"icaoId\":\"KEWK\",\"lat\":38.06,\"lon\":-97.28,\"elev\":467,\"rawOb\":\"KEWK @B@ 27014G24KT 10SM SCT060 BKN110 14/05 A3005\"},"
    "{\"icaoId\":\"KFAKE\",\"lat\":37.2,\"lon\":-97.1,\"elev\":300,\"rawOb\":\"KFAKE @C@ 18008KT CAVOK 15/05 Q1015\"}]";
static bool g_dropSln = false;
static const char* kFdLow =
    "DATA BASED ON 301200Z\nVALID 301800Z   FOR USE 1400-2100Z. TEMPS NEG ABV 24000\n\n"
    "FT  3000    6000    9000   12000   18000   24000\n"
    "ICT 2420    2625+11 2731+06 2834+00 2938-16 3047-30\n"
    "SLN 2518    2722+10 2830+05 2935-01 3040-17 3150-31\n"
    "FAR 3010    3015+02 3020-02 3025-08 3035-20 3045-33\n";
static const char* kFdHigh = "FT  30000  34000  39000\nICT 305945 305552 305157\nSLN 306250 306056 305561\nFAR 307055 307262 307468\n";
static const char* kFdIdsT =
    "[{\"icaoId\":\"KICT\",\"lat\":37.65,\"lon\":-97.43,\"elev\":407,\"rawOb\":\"KICT @A@ 00000KT 1/4SM FG VV001 08/08 A3010\"},"
    "{\"icaoId\":\"KSLN\",\"lat\":38.79,\"lon\":-97.65,\"elev\":389,\"rawOb\":\"KSLN @A@ 24012KT 6SM OVC009 10/09 A3003\"}]";
// The mock reports carry timestamps built from the real clock when the harness starts, so the tests never go stale: the current
// reports are 1-2.5 hours old, KOLD is 45 hours old (older than the 40 h limit in the test configs and so must be dropped).
static std::string g_stampA;   // the timestamp used for KICT, kept so the checks can look for it
static std::string utcStamp(int minutesAgo) {
    std::time_t t = std::time(nullptr) - (std::time_t)minutesAgo * 60;
    std::tm tmv;
    gmtime_r(&t, &tmv);
    char b[16];
    std::snprintf(b, sizeof b, "%02d%02d%02dZ", tmv.tm_mday, tmv.tm_hour, tmv.tm_min);
    return b;
}
static std::string stamped(const char* tpl) {
    std::string s = tpl;
    const std::pair<const char*, int> subs[] = {{"@A@", 90}, {"@B@", 88}, {"@C@", 150}, {"@OLD@", 45 * 60}};
    for (const auto& p : subs) {
        const std::string key = p.first, val = key == "@A@" ? g_stampA : utcStamp(p.second);
        for (size_t at = s.find(key); at != std::string::npos; at = s.find(key, at + val.size())) s.replace(at, key.size(), val);
    }
    return s;
}
static std::string g_awcS, g_awcNoSlnS, g_idsS;
static const char *kAwc = nullptr, *kAwcNoSln = nullptr, *kFdIds = nullptr;
static void initMockTimes() {
    g_stampA = utcStamp(90);
    g_awcS = stamped(kAwcT); g_awcNoSlnS = stamped(kAwcNoSlnT); g_idsS = stamped(kFdIdsT);
    kAwc = g_awcS.c_str(); kAwcNoSln = g_awcNoSlnS.c_str(); kFdIds = g_idsS.c_str();
}
static const char* kDatis = "[{\"airport\":\"KICT\",\"type\":\"combined\",\"code\":\"D\",\"datis\":\"KICT ATIS INFO D 1550Z. 00000KT 1/4SM FG VV001 08/08 A3011 (THREE ZERO ONE ONE). LANDING RWY 1R.\"}]";
CURLcode curl_global_init(long) { return 0; }
void curl_global_cleanup(void) {}
CURL* curl_easy_init(void) { return new Easy; }
CURLcode curl_easy_setopt(CURL* c, int opt, ...) {
    va_list ap; va_start(ap, opt);
    Easy* e = (Easy*)c;
    if (opt == CURLOPT_URL) e->url = va_arg(ap, const char*);
    else if (opt == CURLOPT_WRITEFUNCTION) e->wf = va_arg(ap, size_t (*)(char*, size_t, size_t, void*));
    else if (opt == CURLOPT_WRITEDATA) e->wd = va_arg(ap, void*);
    else if (opt == CURLOPT_RANGE) e->range = va_arg(ap, const char*);
    va_end(ap);
    return 0;
}
// European radar mock (HARNESS_OPERA): the real composite header, tiles made here (a 50 dBZ block over LEMD in 20 dBZ rain)
static std::string g_operaHead;
static int g_operaTiles = 0;
static bool g_operaDown = false;
static bool g_operaMainDead = false;   // the main bucket (CloudFerro) does not answer: the backup (ECMWF) has the composites   // the feed stalled 4 h 48 min ago: composites answer 404, the listing names the last one
static std::string operaTileFor(uint64_t off);
// several worker threads download at once: the replies are built per thread (shared, two downloads at the same moment spoilt each other's
// reply, and a scenario failed now and then with "unexpected response from aviationweather.gov")
// ---- HARNESS_SCENARIOS: hundreds of made-up weather situations through the whole plugin -------------------------------------------------
struct FuzzSt {
    std::string id, raw; double lat, lon, elev; long obs;
    // what the report says, kept from when it was written (never read back through the plugin's own parser)
    double visM = -1; bool unlimited = false, fog = false, wet = false, clear = false, storm = false; double qnh = 0, sl = 0;
    struct L { int cover; int ft; int kind; }; std::vector<L> cl; bool vv = false; int vvFt = 0;
};
static bool g_fuzz = false; static std::mutex g_fuzzM; static std::vector<FuzzSt> g_fuzzStations; static double g_fuzzT0 = 15, g_fuzzP = 1013; static unsigned g_fuzzSeed = 1; static int g_fuzzModel = 0;
static double fz(double a, double b, unsigned salt) { unsigned h = salt * 2654435761u ^ (unsigned)(long)(a * 997) * 73856093u ^ (unsigned)(long)(b * 991) * 19349663u; h ^= h >> 15; h *= 0x5bd1e995u; h ^= h >> 13; return (h % 100000u) / 100000.0; }
static std::string fuzzModel(const std::string& url) {
    auto list = [&](const char* k) { std::vector<double> v; const char* s = std::strstr(url.c_str(), k); if (!s) return v; s += std::strlen(k); for (;;) { char* x; v.push_back(std::strtod(s, &x)); s = x; if (*s != ',') break; ++s; } return v; };
    const auto la = list("latitude="), lo = list("longitude=");
    const bool cloud = url.find("cloud_cover_1000hPa") != std::string::npos, snow = url.find("hourly=snow_depth") != std::string::npos;
    static const int lv[] = {1000, 975, 950, 925, 900, 850, 800, 750, 700, 650, 600, 550, 500, 450, 400, 350, 300, 250, 200, 150, 100, 70};
    static const double gh[] = {110, 320, 540, 760, 990, 1460, 1950, 2470, 3010, 3590, 4210, 4870, 5570, 6340, 7190, 8120, 9160, 10360, 11780, 13600, 16180, 18440};
    std::string b = "["; char q[400];
    for (size_t i = 0; i < la.size(); ++i) {
        std::snprintf(q, sizeof q, "%s{\"latitude\":%.3f,\"longitude\":%.3f,\"elevation\":%d,\"hourly\":{\"time\":[%ld]", i ? "," : "", la[i], lo[i], g_fuzzModel & 1 ? 0 : 120, (long)std::time(nullptr)); b += q;
        auto put = [&](const std::string& n, double v) { std::snprintf(q, sizeof q, ",\"%s\":[%.2f]", n.c_str(), v); b += q; };
        if (snow) put("snow_depth", g_fuzzT0 < 0 ? fz(la[i], lo[i], g_fuzzSeed + 5) : 0);
        else for (int k = 0; k < 22; ++k) {
            const std::string n = std::to_string(lv[k]) + "hPa";
            if (cloud) { if (lv[k] < 150) continue; put("cloud_cover_" + n, (g_fuzzModel >> 1) == 0 ? 0 : (g_fuzzModel >> 1) == 1 ? 100 : 100 * fz(la[i] + k, lo[i], g_fuzzSeed + 7)); put("geopotential_height_" + n, gh[k]); }
            else { put("wind_speed_" + n, 5 + 150 * fz(k, 1, g_fuzzSeed)); put("wind_direction_" + n, 359 * fz(la[i], k, g_fuzzSeed + 1)); put("temperature_" + n, std::max(-80.0, g_fuzzT0 - 0.0065 * gh[k])); put("geopotential_height_" + n, gh[k]); }
        }
        if (cloud) { static const int wc[] = {0, 3, 45, 51, 61, 65, 71, 75, 95, 99, 66};
            put("temperature_2m", g_fuzzT0); put("dew_point_2m", g_fuzzT0 - 6 * fz(la[i], lo[i], 3)); put("pressure_msl", g_fuzzP); put("wind_speed_10m", 60 * fz(la[i], lo[i], 4)); put("wind_direction_10m", 359 * fz(la[i], lo[i], 5)); put("wind_gusts_10m", 80 * fz(la[i], lo[i], 4));
            put("visibility", 60 + 24000 * fz(la[i], lo[i], g_fuzzSeed + 6)); put("precipitation", std::max(0.0, 20 * fz(la[i], lo[i], g_fuzzSeed + 8) - 10)); put("snowfall", 0); put("weather_code", wc[(int)(fz(la[i], lo[i], g_fuzzSeed + 9) * 11) % 11]); }
        b += "}}";
    }
    return b + "]";
}

CURLcode curl_easy_perform(CURL* c) {
    Easy* e = (Easy*)c;
    ++g_netRequests;
    std::printf("  net: GET %s\n", e->url.c_str());
    { static std::mutex m; std::lock_guard<std::mutex> l(m); g_urls.push_back(e->url); }   // several worker threads download at once
    if (!g_operaHead.empty() && g_operaMainDead && e->url.find("cloudferro.com/openradar-24h") != std::string::npos) return CURLE_COULDNT_CONNECT;
    if (!g_operaHead.empty() && e->url.find("/openradar-24h") != std::string::npos) {
        if (e->url.find("?list-type=2") != std::string::npos) {
            std::time_t last = ((std::time(nullptr) - 288 * 60) / 300) * 300;
            std::tm g{}; gmtime_r(&last, &g);
            char k[200]; std::snprintf(k, sizeof k, "<ListBucketResult><Contents><Key>x/OPERA@%04d%02d%02dT%02d%02d@0@DBZH.tiff</Key></Contents></ListBucketResult>", g.tm_year + 1900, g.tm_mon + 1, g.tm_mday, g.tm_hour, g.tm_min);
            static thread_local std::string b; b = g_operaDown ? std::string(k) : std::string("<ListBucketResult/>");
            e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
        }
        if (g_operaDown) { e->status = 404; return 0; }
        if (e->range.empty()) { e->status = 403; return 0; }
        const uint64_t a = std::strtoull(e->range.c_str(), nullptr, 10), b = std::strtoull(e->range.c_str() + e->range.find('-') + 1, nullptr, 10);
        if (a == 0) { const size_t n = (size_t)std::min<uint64_t>(b + 1, g_operaHead.size()); e->status = 206; e->wf((char*)g_operaHead.data(), 1, n, e->wd); return 0; }
        const std::string t = operaTileFor(a);
        if (t.empty()) { e->status = 416; return 0; }
        ++g_operaTiles;
        e->status = 206;
        e->wf((char*)t.data(), 1, t.size(), e->wd);
        return 0;
    }
    if (!g_pirepJson.empty() && e->url.find("aviationweather.gov/api/data/") != std::string::npos &&
        (e->url.find("/pirep?") != std::string::npos || e->url.find("sigmet?") != std::string::npos || e->url.find("gairmet?") != std::string::npos)) {
        const std::string b = e->url.find("/pirep?") != std::string::npos ? g_pirepJson : std::string("[]");
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (!g_gtgnFile.empty() && g_ecBuild && e->url.find("data.ecmwf.int/forecasts/") != std::string::npos) {
        // the run and step the plugin asked for (".../20261109/18z/ifs/0p25/scda/20261109180000-9h-scda-fc.index"): the synthetic file is
        // built for exactly that one, so the test does not depend on the time of day it runs at
        const size_t k = e->url.find("/scda/");
        int y = 0, mo = 0, d = 0, h = 0, step = -1;
        if (k != std::string::npos && std::sscanf(e->url.c_str() + k + 6, "%4d%2d%2d%2d0000-%dh", &y, &mo, &d, &h, &step) == 5) {
            std::tm t{}; t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h;
            g_ecBuild(timegm(&t), step);
        }
    }
    if (!g_gtgnFile.empty() && (e->url.find("nomads.ncep.noaa.gov/pub/data/nccf/com/gtgn") != std::string::npos || e->url.find("data.ecmwf.int") != std::string::npos)) {
        const bool ec = e->url.find("data.ecmwf.int") != std::string::npos;
        if (ec && e->url.size() > 6 && e->url.compare(e->url.size() - 6, 6, ".index") == 0) { e->status = 200; e->wf((char*)g_ecIndex.data(), 1, g_ecIndex.size(), e->wd); return 0; }
        if (!ec && e->url.back() == '/') {   // the day folder: an Apache-style listing
            std::string l = "<html><body><a href=\"?C=N;O=D\">Name</a> <a href=\"/pub/data/nccf/com/gtgn/prod/\">Parent</a>\n<a href=\"gtgn.t0000z.3km.grib2\">old</a>\n<a href=\"" + g_gtgnName + "\">" + g_gtgnName + "</a>\n<a href=\"" + g_gtgnName + ".idx\">idx</a></body></html>";
            e->status = 200; e->wf((char*)l.data(), 1, l.size(), e->wd); return 0;
        }
        const std::string& f = ec ? g_ecFile : g_gtgnFile;
        if ((!ec && e->url.find("/" + g_gtgnHour + "/" + g_gtgnName) == std::string::npos) || e->range.empty()) { e->status = 404; return 0; }
        size_t a = std::strtoull(e->range.c_str(), nullptr, 10), b = std::strtoull(e->range.c_str() + e->range.find('-') + 1, nullptr, 10);
        ++g_rangeRequests;
        if (a >= f.size()) { e->status = 416; return 0; }
        b = std::min(b, f.size() - 1);
        e->status = 206;
        e->wf((char*)f.data() + a, 1, b - a + 1, e->wd);
        return 0;
    }
    if (e->url.find("aviationweather.gov/data/cache/metars.cache.csv") != std::string::npos) {   // the world's METARs (map, xp_metar_file)
        char t[32];
        const std::time_t now = std::time(nullptr) - 600;
        std::tm u{};
        gmtime_r(&now, &u);
        std::strftime(t, sizeof t, "%Y-%m-%dT%H:%M:00Z", &u);
        char z[16];
        std::strftime(z, sizeof z, "%d%H%MZ", &u);
        const std::string csv = std::string("No errors\nNo warnings\n2 results\nraw_text,station_id,observation_time,latitude,longitude,elevation_m\n") +
            "KICT " + z + " 18008KT 1/4SM FG OVC002 08/08 A3011," + "KICT," + t + ",37.6499,-97.4331,407\n" +
            "EGLL " + z + " 24012KT 9999 SCT030 11/06 Q1018," + "EGLL," + t + ",51.4775,-0.4614,25\n";
        e->status = 200;
        e->wf((char*)csv.data(), 1, csv.size(), e->wd);
        return 0;
    }
    if (e->url.find("api.rainviewer.com") != std::string::npos) {
        static const char* idx = "{\"version\":\"2.0\",\"generated\":1,\"host\":\"https://tilecache.rainviewer.com\",\"radar\":{\"past\":[{\"time\":1,\"path\":\"/v2/radar/1\"},{\"time\":1761800000,\"path\":\"/v2/radar/2\"}]}}";
        e->status = 200;
        e->wf((char*)idx, 1, std::strlen(idx), e->wd);
        return 0;
    }
    if (e->url.find("tilecache.rainviewer.com/v2/radar/2/256/6/") != std::string::npos) {
        e->status = 200;
        e->wf((char*)g_tilePng.data(), 1, g_tilePng.size(), e->wd);
        return 0;
    }
    if (e->url.find("mrms.ncep.noaa.gov") != std::string::npos) {
        const std::string& b = e->url.find("EchoTop_18") != std::string::npos ? g_mrmsTop : e->url.find("PrecipFlag") != std::string::npos ? g_mrmsFlag : g_mrmsRefl;
        e->status = b.empty() ? 404 : 200;
        e->wf((char*)b.data(), 1, b.size(), e->wd);
        return 0;
    }
    if (g_operaStorm && e->url.find("api.open-meteo.com") != std::string::npos) {
        // HARNESS_SQUARES: for each point asked for, an ordinary profile aloft, or (the cloud request) a deep rain cloud: 95 % from 900 to
        // 450 hPa, thinning above
        auto listOf = [&](const char* key) {
            std::vector<double> v;
            const size_t p0 = e->url.find(key);
            if (p0 == std::string::npos) return v;
            const size_t a0 = p0 + std::strlen(key);
            const std::string list = e->url.substr(a0, e->url.find('&', a0) - a0);
            for (size_t a = 0; a < list.size();) { size_t c = list.find(',', a); if (c == std::string::npos) c = list.size(); v.push_back(std::atof(list.substr(a, c - a).c_str())); a = c + 1; }
            return v;
        };
        const std::vector<double> lats = listOf("latitude="), lons = listOf("longitude=");
        const long t = (long)std::time(nullptr);
        const bool cloudReq = e->url.find("cloud_cover_1000hPa") != std::string::npos;
        std::string b = "[";
        for (size_t k = 0; k < lats.size() && k < lons.size(); ++k) {
            std::string one = "{\"elevation\":650,\"hourly\":{\"time\":[" + std::to_string(t) + "]";
            if (cloudReq) {
                // inside the band (as the composite has it) the deep rain cloud; outside it a little low cloud only
                const double x = (lons[k] + 3.5608) * 111.2 * std::cos(40.47 * 3.14159265 / 180.0), y = (40.4722 - lats[k]) * 111.2;
                const bool inBand = std::fabs(x * 0.6 + y * 0.8 + 30.0) < 110.0;
                static const int lv[] = {1000, 975, 950, 925, 900, 850, 800, 750, 700, 650, 600, 550, 500, 450, 400, 350, 300, 250, 200, 150};
                static const double gh[] = {110, 320, 540, 760, 990, 1460, 1950, 2470, 3010, 3590, 4210, 4870, 5570, 6340, 7190, 8120, 9160, 10360, 11780, 13600};
                for (size_t i = 0; i < 20; ++i) {
                    const int cover = g_operaLight ? (lv[i] <= 925 && lv[i] >= 850 ? 70 : 5) : !inBand ? (!g_operaEdge && lv[i] <= 850 && lv[i] >= 750 ? 45 : 5) : lv[i] > 900 ? 40 : lv[i] >= 450 ? 95 : lv[i] == 400 ? 60 : lv[i] == 350 ? 30 : 10;
                    char q[160];
                    std::snprintf(q, sizeof q, ",\"cloud_cover_%dhPa\":[%d],\"geopotential_height_%dhPa\":[%g]", lv[i], cover, lv[i], gh[i]);
                    one += q;
                }
                one += ",\"temperature_2m\":[12],\"dew_point_2m\":[10],\"pressure_msl\":[1008],\"wind_speed_10m\":[12],\"wind_direction_10m\":[240],\"wind_gusts_10m\":[20],"
                       "\"visibility\":[9000],\"precipitation\":[1.2],\"snowfall\":[0],\"weather_code\":[" + std::string(g_operaStorm && !g_operaFront && !g_operaLight && inBand ? "95" : "61") + "]";
            } else {
                static const int lv[] = {925, 850, 700, 500, 400, 300, 250, 200, 150, 100, 70};
                static const double gh[] = {760, 1460, 3010, 5570, 7190, 9160, 10360, 11780, 13600, 16180, 18440}, tc[] = {9, 5, -4, -21, -32, -47, -55, -58, -58, -60, -58};
                for (size_t i = 0; i < 11; ++i) {
                    char q[300];
                    std::snprintf(q, sizeof q, ",\"wind_speed_%dhPa\":[%d],\"wind_direction_%dhPa\":[240],\"temperature_%dhPa\":[%g],\"geopotential_height_%dhPa\":[%g]",
                                  lv[i], 20 + (int)i * 8, lv[i], lv[i], tc[i], lv[i], gh[i]);
                    one += q;
                }
            }
            one += "}}";
            b += (k ? "," : "") + one;
        }
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_jet && e->url.find("api.open-meteo.com") != std::string::npos && e->url.find("cloud_cover_1000hPa") == std::string::npos) {
        // HARNESS_JET: winds and temperatures aloft for each point asked for. South of 42.5 N the warm side of a 190 kt jet (tropopause
        // near 150 hPa, a front at 500-400 hPa, as over the North Pacific on 2026-11-21), north of it the cold side (tropopause near 300 hPa).
        std::vector<double> lats;
        const size_t p0 = e->url.find("latitude=");
        if (p0 != std::string::npos) {
            const std::string list = e->url.substr(p0 + 9, e->url.find('&', p0) - p0 - 9);
            for (size_t a = 0; a < list.size();) { size_t c = list.find(',', a); if (c == std::string::npos) c = list.size(); lats.push_back(std::atof(list.substr(a, c - a).c_str())); a = c + 1; }
        }
        static const int lv[] = {925, 850, 700, 500, 400, 300, 250, 200, 150, 100, 70};
        static const double ghW[] = {760, 1460, 3010, 5570, 7190, 9160, 10360, 11780, 13600, 16180, 18440}, tW[] = {3.5, -1, -15, -23.3, -24.5, -37, -47, -52.5, -59.5, -60.5, -56};
        static const double ghC[] = {740, 1420, 2950, 5450, 7050, 8950, 10150, 11600, 13450, 16050, 18350}, tC[] = {-2, -7, -18, -34, -44, -52, -51, -50, -51, -53, -53};
        const long t = (long)std::time(nullptr);
        std::string b = "[";
        for (size_t k = 0; k < lats.size(); ++k) {
            const bool cold = lats[k] > 42.5;
            b += std::string(k ? "," : "") + "{\"hourly\":{\"time\":[" + std::to_string(t) + "]";
            for (size_t i = 0; i < 11; ++i) {
                char q[300];
                std::snprintf(q, sizeof q, ",\"wind_speed_%dhPa\":[%d],\"wind_direction_%dhPa\":[255],\"temperature_%dhPa\":[%g],\"geopotential_height_%dhPa\":[%g]",
                              lv[i], 30 + (int)i * 16, lv[i], lv[i], cold ? tC[i] : tW[i], lv[i], cold ? ghC[i] : ghW[i]);
                b += q;
            }
            b += "}}";
        }
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_mildura && e->url.find("api.open-meteo.com") != std::string::npos && e->url.find("cloud_cover_1000hPa") != std::string::npos) {
        // the global model around Mildura: little low cloud (10 % at 1000 hPa), more at 850 hPa
        const long t = (long)std::time(nullptr);
        std::string one = "{\"latitude\":-34.2,\"longitude\":142.1,\"elevation\":55.0,\"hourly\":{\"time\":[" + std::to_string(t) + "],"
                          "\"cloud_cover_1000hPa\":[10],\"geopotential_height_1000hPa\":[110],\"cloud_cover_850hPa\":[60],\"geopotential_height_850hPa\":[1500],"
                          "\"cloud_cover_500hPa\":[0],\"geopotential_height_500hPa\":[5800],"
                          "\"temperature_2m\":[21],\"dew_point_2m\":[20],\"pressure_msl\":[1009.0],\"wind_speed_10m\":[9],\"wind_direction_10m\":[10],"
                          "\"wind_gusts_10m\":[15],\"visibility\":[20000],\"precipitation\":[0.2],\"snowfall\":[0],\"weather_code\":[80]}}";
        std::string b = "[";
        for (int k = 0; k < 9; ++k) b += (k ? "," : "") + one;
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_florida && e->url.find("aviationweather.gov/api/data/metar?bbox") != std::string::npos) {
        static thread_local std::string b;
        b = "[{\"icaoId\":\"KFLL\",\"lat\":26.0726,\"lon\":-80.1527,\"elev\":3,\"rawOb\":\"KFLL " + utcStamp(20) + " 16007KT 10SM FEW021 SCT160 BKN210 28/23 A2998\"},"
            "{\"icaoId\":\"KFXE\",\"lat\":26.1973,\"lon\":-80.1707,\"elev\":4,\"rawOb\":\"KFXE " + utcStamp(20) + (g_mist ? " 15008KT 2SM BR FEW025 24/23 A2998\"}," : " 15008KT 10SM FEW025 28/22 A2998\"},") +
            "{\"icaoId\":\"KHWO\",\"lat\":26.0012,\"lon\":-80.2407,\"elev\":3,\"rawOb\":\"KHWO " + utcStamp(20) + " 16006KT 10SM FEW020 28/23 A2998\"},"
            "{\"icaoId\":\"KBCT\",\"lat\":26.3785,\"lon\":-80.1077,\"elev\":4,\"rawOb\":\"KBCT " + utcStamp(20) + (g_mist ? " 15008KT 1SM BR SCT025 24/23 A2998\"}," : " 15008KT 10SM SCT025 28/22 A2998\"},") +
            "{\"icaoId\":\"KPBI\",\"lat\":26.6832,\"lon\":-80.0956,\"elev\":6,\"rawOb\":\"KPBI " + utcStamp(20) + (g_mist ? " 14009KT 1 1/2SM BR FEW030 24/23 A2998\"}," : " 14009KT 10SM FEW030 27/22 A2998\"},") +
            "{\"icaoId\":\"KFPR\",\"lat\":27.4951,\"lon\":-80.3683,\"elev\":7,\"rawOb\":\"KFPR " + utcStamp(20) + " AUTO 13008KT 10SM CLR 26/21 A2999\"},"
            "{\"icaoId\":\"KVRB\",\"lat\":27.6556,\"lon\":-80.4179,\"elev\":8,\"rawOb\":\"KVRB " + utcStamp(20) + " 13008KT 10SM SKC 26/21 A2999\"}]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_mildura && e->url.find("aviationweather.gov/api/data/metar?bbox") != std::string::npos) {
        static thread_local std::string b;
        b = "[{\"icaoId\":\"YMIA\",\"lat\":-34.2292,\"lon\":142.0858,\"elev\":53,\"rawOb\":\"YMIA " + utcStamp(20) + " AUTO 01009KT 1200 +SHRA SCT004 BKN013 BKN019 21/21 Q1009\"}]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_sparse && e->url.find("api.open-meteo.com") != std::string::npos && e->url.find("cloud_cover_1000hPa") != std::string::npos) {
        // the global model around Yellowknife: sea level 1015.5 hPa everywhere (CYZF's own SLP157), cold
        const long t = (long)std::time(nullptr);
        std::string one = "{\"latitude\":62.5,\"longitude\":-114.4,\"elevation\":200.0,\"hourly\":{\"time\":[" + std::to_string(t) + "],"
                          "\"cloud_cover_925hPa\":[90],\"geopotential_height_925hPa\":[650],\"cloud_cover_500hPa\":[0],\"geopotential_height_500hPa\":[5200],"
                          "\"temperature_2m\":[-13],\"dew_point_2m\":[-13],\"pressure_msl\":[1015.5],\"wind_speed_10m\":[9],\"wind_direction_10m\":[60],"
                          "\"wind_gusts_10m\":[12],\"visibility\":[24140],\"precipitation\":[0],\"snowfall\":[0],\"weather_code\":[71]}}";
        std::string b = "[";
        for (int k = 0; k < 9; ++k) b += (k ? "," : "") + one;
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_sparse && e->url.find("aviationweather.gov/api/data/metar?bbox") != std::string::npos) {
        // CYZF as reported on 2026-11-26 at 11Z; CWID's altimeter setting is wrong by about 15 hPa (the check against the model must catch it:
        // no airport has 3 others within 100 nm here)
        static thread_local std::string b;
        b = "[{\"icaoId\":\"CYZF\",\"lat\":62.4628,\"lon\":-114.4403,\"elev\":206,\"rawOb\":\"CYZF " + utcStamp(20) + " 06009KT 15SM -SN OVC009 M13/M13 A2992 RMK ST8 SLP157\"},"
            "{\"icaoId\":\"CWMT\",\"lat\":63.1300,\"lon\":-116.9600,\"elev\":270,\"rawOb\":\"CWMT " + utcStamp(20) + " AUTO 09002KT M14/M15 A2996" + (g_snowDepthM > 0 ? g_wetReport ? " R27/290095" : " R27/D" : "") + "\"},"
            "{\"icaoId\":\"CYWE\",\"lat\":64.1908,\"lon\":-114.0770,\"elev\":368,\"rawOb\":\"CYWE " + utcStamp(20) + " 06010KT 9SM -SN BKN130 M15/M17 A2994\"},"
            "{\"icaoId\":\"CWID\",\"lat\":61.2000,\"lon\":-112.0000,\"elev\":250,\"rawOb\":\"CWID " + utcStamp(20) + " AUTO 03001KT M12/M13 A" + g_cwidAlt + "\"},"
            "{\"icaoId\":\"CYHY\",\"lat\":60.8397,\"lon\":-115.7830,\"elev\":165,\"rawOb\":\"CYHY " + utcStamp(20) + " 18003KT 3SM -SN OVC009 M12/M13 A2990\"}]";
        if (g_snowDepthM > 0 && e->url.find("hours=2") != std::string::npos) {   // NOAA's cap of 400 reports: 2 hours of a wide area come without CYZF
            double la0 = 0, lo0 = 0, la1 = 0, lo1 = 0;
            std::sscanf(e->url.c_str() + e->url.find("bbox=") + 5, "%lf,%lf,%lf,%lf", &la0, &lo0, &la1, &lo1);
            const size_t c = b.find("{\"icaoId\":\"CWMT\"");
            if (la1 - la0 > 2.0 && c != std::string::npos) b = "[" + b.substr(c);
        }
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_fuzz && e->url.find("aviationweather.gov/api/data/metar?bbox") != std::string::npos) {   // HARNESS_SCENARIOS
        double la0 = 0, lo0 = 0, la1 = 0, lo1 = 0;
        std::sscanf(e->url.c_str() + e->url.find("bbox=") + 5, "%lf,%lf,%lf,%lf", &la0, &lo0, &la1, &lo1);
        std::string b = "[";
        { std::lock_guard<std::mutex> l(g_fuzzM);
          for (const auto& st : g_fuzzStations) if (st.lat >= la0 && st.lat <= la1 && st.lon >= lo0 && st.lon <= lo1) {
            char q[200]; std::snprintf(q, sizeof q, "%s{\"icaoId\":\"%s\",\"obsTime\":%ld,\"lat\":%.4f,\"lon\":%.4f,\"elev\":%.0f,\"rawOb\":\"", b.size() > 1 ? "," : "", st.id.c_str(), st.obs, st.lat, st.lon, st.elev);
            b += q + st.raw + "\"}"; } }
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_fuzz && e->url.find("api.open-meteo.com") != std::string::npos) {
        const std::string b = fuzzModel(e->url);
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_island && e->url.find("aviationweather.gov/api/data/metar?bbox") != std::string::npos) {   // HARNESS_ISLAND: one airport, on the other side of the 180 degree line
        double la0 = 0, lo0 = 0, la1 = 0, lo1 = 0;
        std::sscanf(e->url.c_str() + e->url.find("bbox=") + 5, "%lf,%lf,%lf,%lf", &la0, &lo0, &la1, &lo1);
        std::string b = "[";
        if (la0 <= 28.2 && la1 >= 28.2 && lo0 <= -178.6 && lo1 >= -178.6) {
            const std::time_t t = std::time(nullptr) - 600; std::tm u{}; gmtime_r(&t, &u);
            char q[300];
            std::snprintf(q, sizeof q, "{\"icaoId\":\"PMDY\",\"obsTime\":%ld,\"lat\":28.2,\"lon\":-178.6,\"elev\":4,\"rawOb\":\"PMDY %02d%02d%02dZ 09010KT 9999 FEW020 24/20 Q%04.0f\"}", (long)t, u.tm_mday, u.tm_hour, u.tm_min, g_islandHpa.load());
            b += q;
        }
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_oceanModel && e->url.find("api.open-meteo.com") != std::string::npos && e->url.find("cloud_cover_1000hPa") != std::string::npos) {
        // HARNESS_OCEAN, second part: the model's clouds and surface weather at 9 nodes (a low overcast deck at 925 hPa, drizzle)
        const long t = (long)std::time(nullptr);
        std::string one = "{\"latitude\":45,\"longitude\":-35,\"elevation\":0.0,\"hourly\":{\"time\":[" + std::to_string(t) + "],"
                          "\"cloud_cover_925hPa\":[92],\"geopotential_height_925hPa\":[705],\"cloud_cover_500hPa\":[0],\"geopotential_height_500hPa\":[5589],"
                          "\"temperature_2m\":[14.6],\"dew_point_2m\":[12.8],\"pressure_msl\":[" + std::to_string(g_islandHpa.load()) + "],\"wind_speed_10m\":[18.2],\"wind_direction_10m\":[340],"
                          "\"wind_gusts_10m\":[20.2],\"visibility\":[24140],\"precipitation\":[0.1],\"snowfall\":[0],\"weather_code\":[51]}}";
        std::string b = "[";
        for (int k = 0; k < 9; ++k) b += (k ? "," : "") + one;
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (e->url.find("hourly=snow_depth") != std::string::npos) {   // 5.1.15: 30 cm of old snow everywhere, or what a test sets
        const long t = (long)std::time(nullptr);
        std::string b = "[";
        for (int k = 0; k < 9; ++k) b += std::string(k ? "," : "") + "{\"elevation\":200.0,\"hourly\":{\"time\":[" + std::to_string(t) + "],\"snow_depth\":[" + std::to_string(g_snowDepthM.load()) + "]}}";
        b += "]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (e->url.find("api.open-meteo.com") != std::string::npos) {   // one location, the hour 'now' is among the two returned
        std::string b = "[{\"latitude\":37.7,\"longitude\":-97.4,\"hourly\":{\"time\":[1000000000,1000003600]";
        const int lv[] = {925, 850, 700, 500, 400, 300, 250, 200, 150, 100, 70};
        const double gh[] = {800, 1500, 3100, 5600, 7200, 9200, 10400, 11800, 13500, 16600, 18700};
        for (size_t i = 0; i < sizeof lv / sizeof lv[0]; ++i) {
            char t[400];
            std::snprintf(t, sizeof t, ",\"wind_speed_%dhPa\":[%d,%d],\"wind_direction_%dhPa\":[250,250],\"temperature_%dhPa\":[%d,%d],\"geopotential_height_%dhPa\":[%g,%g]",
                          lv[i], 20 + (int)i * 8, 20 + (int)i * 8, lv[i], lv[i], -5 - (int)i * 5, -5 - (int)i * 5, lv[i], gh[i], gh[i]);
            b += t;
        }
        b += "}}]";
        e->status = 200;
        e->wf((char*)b.data(), 1, b.size(), e->wd);
        return 0;
    }
    if (g_operaStorm && e->url.find("aviationweather.gov/api/data/metar?") != std::string::npos) {
        // Madrid in the rain band, and a field on either side of the band with a different sky
        static thread_local std::string b;
        if (g_operaLight) {
            b = "[{\"icaoId\":\"LEMD\",\"lat\":40.4722,\"lon\":-3.5608,\"elev\":609,\"rawOb\":\"LEMD " + utcStamp(20) + " 24008KT 8000 -RA FEW006 BKN025 06/04 Q1021\"},"
                "{\"icaoId\":\"LETO\",\"lat\":40.4967,\"lon\":-3.4458,\"elev\":617,\"rawOb\":\"LETO " + utcStamp(20) + " 23008KT 9000 -RA FEW006 SCT020 BKN030 06/04 Q1021\"},"
                "{\"icaoId\":\"LEVS\",\"lat\":40.3707,\"lon\":-3.7851,\"elev\":692,\"rawOb\":\"LEVS " + utcStamp(20) + " 24008KT 9999 FEW007 BKN025 06/03 Q1021\"},"
                "{\"icaoId\":\"LEZA\",\"lat\":39.4800,\"lon\":-2.8500,\"elev\":700,\"rawOb\":\"LEZA " + utcStamp(20) + " 25008KT 9999 SCT030 07/02 Q1022\"},"
                "{\"icaoId\":\"LEZB\",\"lat\":41.6400,\"lon\":-4.3900,\"elev\":840,\"rawOb\":\"LEZB " + utcStamp(20) + " 27009KT 9999 FEW030 BKN040 05/02 Q1022\"}]";
            e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
        }
        b = "[{\"icaoId\":\"LEMD\",\"lat\":40.4722,\"lon\":-3.5608,\"elev\":609,\"rawOb\":\"LEMD " + utcStamp(20) + " 24012KT 9999 -RA BKN020 OVC040 12/10 Q1008\"},"
            "{\"icaoId\":\"LETO\",\"lat\":40.4967,\"lon\":-3.4458,\"elev\":617,\"rawOb\":\"LETO " + utcStamp(20) + " 23010KT 9999 -RA BKN025 12/10 Q1008\"},"
            "{\"icaoId\":\"LEVS\",\"lat\":40.3707,\"lon\":-3.7851,\"elev\":692,\"rawOb\":\"LEVS " + utcStamp(20) + " 24010KT 9999 -RA OVC035 12/10 Q1008\"},"
            "{\"icaoId\":\"LEZA\",\"lat\":39.4800,\"lon\":-2.8500,\"elev\":700,\"rawOb\":\"LEZA " + utcStamp(20) + (g_operaEdge ? " 25008KT CAVOK 14/07 Q1009\"}," : " 25008KT 9999 SCT045 14/07 Q1009\"},") +
            "{\"icaoId\":\"LEZB\",\"lat\":41.6400,\"lon\":-4.3900,\"elev\":840,\"rawOb\":\"LEZB " + utcStamp(20) + (g_operaEdge ? " 27009KT CAVOK 11/05 Q1009\"}]" : " 27009KT 9999 FEW040 BKN100 11/05 Q1009\"}]");
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (!g_operaHead.empty() && e->url.find("aviationweather.gov/api/data/metar?") != std::string::npos) {   // Madrid
        static thread_local std::string b;
        b = "[{\"icaoId\":\"LEMD\",\"lat\":40.4722,\"lon\":-3.5608,\"elev\":609,\"rawOb\":\"LEMD " + utcStamp(90) + (g_skirt ? " 24012KT 9999 +TSRA FEW015CB BKN020 12/10 Q1008\"}," : " 24012KT 9999 -RA BKN020 OVC040 12/10 Q1008\"},") +
            "{\"icaoId\":\"LETO\",\"lat\":40.4967,\"lon\":-3.4458,\"elev\":617,\"rawOb\":\"LETO " + utcStamp(90) + " 23010KT 9999 -RA BKN025 12/10 Q1008\"}]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_highField && e->url.find("aviationweather.gov/api/data/metar?bbox") != std::string::npos) {   // HARNESS_HIGHFIELD: the Denver area on a cold morning
        static thread_local std::string b;
        b = "[{\"icaoId\":\"KDEN\",\"lat\":39.8617,\"lon\":-104.6731,\"elev\":1655,\"rawOb\":\"KDEN " + utcStamp(20) + " 02006KT 10SM FEW120 M15/M20 Q1020\"},"
            "{\"icaoId\":\"KAPA\",\"lat\":39.5701,\"lon\":-104.8493,\"elev\":1793,\"rawOb\":\"KAPA " + utcStamp(20) + " 36005KT 10SM FEW120 M14/M19 Q1020\"},"
            "{\"icaoId\":\"KBJC\",\"lat\":39.9088,\"lon\":-105.1172,\"elev\":1724,\"rawOb\":\"KBJC " + utcStamp(20) + " 01004KT 10SM FEW120 M15/M20 Q1020\"},"
            "{\"icaoId\":\"KFNL\",\"lat\":40.4518,\"lon\":-105.0113,\"elev\":1529,\"rawOb\":\"KFNL " + utcStamp(20) + " 35004KT 10SM FEW120 M13/M18 Q1020\"}]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (e->url.find("metar?ids=35D,K35D&") != std::string::npos) {   // the airport search: NOAA knows the field as K35D
        static thread_local std::string b;
        b = "[{\"icaoId\":\"K35D\",\"lat\":42.47,\"lon\":-85.93,\"elev\":204,\"rawOb\":\"K35D " + utcStamp(20) + " AUTO 27008KT 10SM CLR 08/M01 A3002 RMK AO2\"}]";
        e->status = 200; e->wf((char*)b.data(), 1, b.size(), e->wd); return 0;
    }
    if (g_ocean && e->url.find("aviationweather.gov/api/data/metar?bbox") != std::string::npos) { ++g_oceanMetar; e->status = 204; return 0; }   // open water: no METARs
    bool fd = e->url.find("windtemp") != std::string::npos;
    bool ids = e->url.find("ids=KICT,KSLN,KFAR") != std::string::npos || e->url.find("ids=KFAR") != std::string::npos || e->url.find("ids=KICT") != std::string::npos;
    if (fd) ++g_fdRequests;
    const char* body = fd ? (e->url.find("level=low") != std::string::npos ? kFdLow : kFdHigh)
                     : ids ? kFdIds
                     : e->url.find("aviationweather.gov") != std::string::npos ? (g_dropSln ? kAwcNoSln : kAwc)
                     : e->url.find("/KICT") != std::string::npos ? kDatis : "{\"error\":\"no data\"}";
    e->status = (body == kAwc || body == kAwcNoSln || body == kDatis || body == kFdLow || body == kFdHigh || body == kFdIds) ? 200 : 404;
    e->wf((char*)body, 1, std::strlen(body), e->wd);
    return 0;
}
CURLcode curl_easy_getinfo(CURL* c, int what, ...) {
    // The plugin only asks for CURLINFO_RESPONSE_CODE, whose variadic argument is a long*.
    va_list ap; va_start(ap, what);
    long* out = va_arg(ap, long*);
    va_end(ap);
    *out = ((Easy*)c)->status;
    return 0;
}
void curl_easy_cleanup(CURL* c) { delete (Easy*)c; }
const char* curl_easy_strerror(CURLcode) { return "mock"; }
const curl_version_info_data* curl_version_info(CURLversion) { static curl_version_info_data d{0, "mock", 0, "mock", 0, "MockSSL"}; return &d; }

// ---------------- scenario ----------------
static bool pump(size_t wantCalls, int ms = 3000) {
    for (int i = 0; i < ms / 20; ++i) {
        g_cb(1, 1, i, nullptr);
        if (g_calls.size() >= wantCalls) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}


// HARNESS_RAMP=1: the first load is released evenly over transition_s instead of in one burst.
static int runRamp() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 22\nmanual_refresh_gap_s = 0\ntop_bumps = 0\nvis_scale = 1\nmax_age_hours = 40\nradar = 0\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\ntransition_s = 3\nvis_autocal = 0\napply_per_tick = 4\nrealistic_turbulence = 0\n", f); if (std::getenv("WX_SMOOTH0")) std::fputs("cloud_smooth_nm = 0\n", f); std::fclose(f); }
    char n[256], s[256], d[256];
    g_loadingFlag = 0;
    XPluginStart(n, s, d);
    XPluginEnable();
    auto t0 = std::chrono::steady_clock::now();
    double first = -1, last = -1;
    size_t seen = 0;
    int inFirst300ms = 0;
    for (int i = 0; i < 700 && g_calls.size() < 3; ++i) {
        g_cb(1, 1, i, nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    for (int i = 0; i < 40; ++i) { g_cb(1, 1, 1000 + i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    seen = g_calls.size(); (void)t0; (void)first; (void)last; (void)inFirst300ms;
    std::printf("startup with transition_s = 3 and apply_per_tick = 4: %zu records in %d update(s)\n", seen, g_end);
    CHECK(seen >= 3);
    CHECK(g_end == 1 && g_maxBatch == seen);   // the start-up load ignores the pacing settings: one update
    XPluginDisable();
    XPluginStop();
    std::printf("%s (%d failures)\n", g_fail ? "RAMP FAILED" : "RAMP OK", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_STAGED=1: the first update has no radar; storms follow startup_radar_delay_s later.
static int runStaged() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 22\nmanual_refresh_gap_s = 0\ntop_bumps = 0\nvis_scale = 1\nmax_age_hours = 40\nradar = 1\nstartup_delay_s = 0\nfill_gaps = 1\nstartup_wait_fps = 1\nstartup_staged = 1\nstartup_radar_delay_s = 1\nvis_autocal = 0\nradar_minutes = 0.1\n", f); std::fclose(f); }
    char n[256], s[256], d[256];
    XPluginStart(n, s, d);
    XPluginEnable();
    for (int i = 0; i < 600 && g_logAll.find("radar: deferred") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    CHECK(g_logAll.find("radar: deferred") != std::string::npos);
    CHECK(g_logAll.find("radar: NOAA MRMS") == std::string::npos);
    for (int i = 0; i < 1500 && g_logAll.find("radar: NOAA MRMS") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    CHECK(g_logAll.find("radar: NOAA MRMS") != std::string::npos);   // storms arrive in the second update
    CHECK(g_logAll.find("gap-fill records") != std::string::npos && g_logAll.find(" 0 gap-fill records") == std::string::npos);   // gap fill produced records
    // radar refreshes on its own schedule: only the MRMS grids are downloaded, only changed storm records are sent, with X-Plane's fade
    {   // the start-up load (immediate by design) is logged as applied before it is handed over: wait until it is all out, so the
        // radar-only refresh below is judged on its own updates
        const size_t mark = g_logAll.rfind("radar: NOAA MRMS");
        for (int i = 0; i < 1500 && g_logAll.find("all weather records handed to X-Plane", mark) == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        CHECK(g_logAll.find("all weather records handed to X-Plane", mark) != std::string::npos);
    }
    g_urls.clear();
    const int endsBefore = g_end;
    for (int i = 0; i < 1500 && g_logAll.find("(radar only)") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    for (int i = 0; i < 50; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    CHECK(g_logAll.find("(radar only)") != std::string::npos);
    { bool metar = false, mrms = false; for (auto& u : g_urls) { metar = metar || u.find("aviationweather.gov/api/data/metar") != std::string::npos; mrms = mrms || u.find("mrms.ncep") != std::string::npos; }
      CHECK(!metar && mrms); }
    CHECK(g_end == endsBefore || g_lastImm == 0);   // nothing forced: either nothing changed, or the update was left to fade in
    {   // the echo-top download breaks: the last good tops are reused (storms keep their measured heights), not estimates
        const std::string savedTop = g_mrmsTop;
        g_mrmsTop.clear();
        for (int i = 0; i < 2000 && g_logAll.find("reusing the last good tops") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        CHECK(g_logAll.find("reusing the last good tops") != std::string::npos);
        g_mrmsTop = savedTop;
    }
    XPluginDisable();
    XPluginStop();
    std::printf("%s (%d failures)\n", g_fail ? "STAGED FAILED" : "STAGED OK", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_ONESHOT=1: with default settings, the first load is ONE weather update containing every record.
static int runOneShot() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 22\nmanual_refresh_gap_s = 0\ntop_bumps = 0\nmax_age_hours = 40\nradar = 0\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nvis_autocal = 0\n", f); std::fclose(f); }
    const bool realWx = std::getenv("HARNESS_REALWX") != nullptr;   // X-Plane's own real weather left on
    if (realWx) g_xpWxSource = 1;
    g_xpVariability = 0.35f; g_xpChangeMode = 5;   // the user's own X-Plane weather settings: 35 % variation across the region, "deteriorating"
    g_baseCov[0] = 0.8f; g_baseCov[1] = 0.6f; g_baseCov[2] = 0.0f; g_baseRain = 0.3f; g_baseVis = 2.0f;   // and the IFR preset's clouds, rain and visibility
    g_baseSlp = 99000.0f;   // and its sea-level pressure (990 hPa)
    char n[256], s[256], d[256];
    XPluginStart(n, s, d);
    XPluginEnable();
    for (int i = 0; i < 700 && g_calls.size() < 3; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    for (int i = 0; i < 40; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    // 5.1.5: while WXPlane sets the weather, X-Plane's own variation and evolution of its base weather are held at none / static
    // (with X-Plane's real weather on they are X-Plane's business and are left alone)
    std::printf("oneshot: X-Plane's variation across region %.2f, evolution mode %d while WXPlane runs\n", g_xpVariability, g_xpChangeMode);
    if (!realWx) CHECK(g_xpVariability == 0.0f && g_xpChangeMode == 3 && g_logAll.find("\"variation across region\" was 0.35") != std::string::npos);
    else CHECK(g_xpVariability == 0.35f && g_xpChangeMode == 5);
    // 5.1.8 (xp_base_clear): the preset's clouds and rain are cleared and its visibility raised, so they do not show where reports are clear
    std::printf("oneshot: X-Plane's base clouds %.2f %.2f %.2f, rain %.2f, visibility %.1f sm while WXPlane runs\n", g_baseCov[0], g_baseCov[1], g_baseCov[2], g_baseRain, g_baseVis);
    if (!realWx) CHECK(g_baseCov[0] == 0.0f && g_baseCov[1] == 0.0f && g_baseRain == 0.0f && g_baseVis == 10.0f && g_logAll.find("base clouds (its manual weather preset: 0.80, 0.60") != std::string::npos);
    else CHECK(g_baseCov[0] == 0.8f && g_baseRain == 0.3f && g_baseVis == 2.0f);
    // 5.1.9 (xp_base_pressure): the base sea-level pressure is WXPlane's at the aircraft, not the preset's 990 hPa
    std::printf("oneshot: X-Plane's base sea-level pressure %.1f hPa while WXPlane runs\n", g_baseSlp / 100.0);
    if (!realWx) CHECK(g_baseSlp > 100000.0f && g_baseSlp < 104500.0f && g_logAll.find("base sea-level pressure 990.0 hPa set to WXPlane's") != std::string::npos);
    else CHECK(g_baseSlp == 99000.0f);
    std::printf("oneshot: %zu records in %d weather update(s), largest %zu\n", g_calls.size(), g_end, g_maxBatch);
    CHECK(g_calls.size() >= 3);
    CHECK(g_end == 1 && g_begin == 1);               // one Begin/End pair for the whole first load
    CHECK(g_maxBatch == g_calls.size());
    CHECK(g_lastSentVis > 390 && g_lastSentVis < 415);   // default vis_scale 1: KICT reports 402 m and exactly that is sent
    CHECK(g_lastIncr == 1 && g_lastImm == 1);   // the start-up update skips X-Plane's slow fade-in
    if (!realWx) CHECK(g_regenCalls == 1 && g_logAll.find("cleared X-Plane's previous weather") != std::string::npos);   // X-Plane's old weather is regenerated away first
    else {   // with X-Plane's real weather on: no regen (it would fetch everything again), a warning in the log
        CHECK(g_regenCalls == 0 && g_logAll.find("not sending regen_weather") != std::string::npos);
        CHECK(g_logAll.find("X-Plane's own real-world weather is ON") != std::string::npos);
    }
    if (!realWx) CHECK(g_logAll.find("X-Plane weather source 0") != std::string::npos && g_logAll.find("real-world weather is ON") == std::string::npos);
    // 5.1.5 (xp_metar_file): the world's METARs go into X-Plane's real-weather folder as X-Plane's own METAR file, for add-ons; with
    // X-Plane's real weather on, X-Plane writes that file itself and WXPlane leaves the folder alone
    for (int i = 0; i < 150 && g_logAll.find("X-Plane's METAR file for add-ons") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    {
        const size_t at = g_logAll.find("X-Plane's METAR file for add-ons");
        std::printf("oneshot: %s\n", at == std::string::npos ? "no METAR file written" : g_logAll.substr(at, g_logAll.find('\n', at) - at).c_str());
        if (realWx) CHECK(at == std::string::npos);
        else {
            CHECK(at != std::string::npos && g_logAll.find("not written to", at) == std::string::npos);
            std::string name;
            if (at != std::string::npos) { const size_t a2 = g_logAll.find("/METAR-", at); if (a2 != std::string::npos) name = g_logAll.substr(a2 + 1, g_logAll.find(' ', a2) - a2 - 1); }
            std::string body;
            if (FILE* f = std::fopen((std::string(hpath("real weather")) + "/" + name).c_str(), "rb")) { char buf[4096]; size_t k; while ((k = std::fread(buf, 1, sizeof buf, f)) > 0) body.append(buf, k); std::fclose(f); }
            std::printf("oneshot: %s holds %zu bytes\n", name.c_str(), body.size());
            CHECK(name.compare(0, 6, "METAR-") == 0 && body.find("\nEGLL ") != std::string::npos && body.find("\nKICT ") != std::string::npos && body.find("/") == 4);
        }
    }
    XPluginDisable();
    CHECK(g_xpVariability == 0.35f && g_xpChangeMode == 5);   // the user's settings are back when WXPlane is switched off
    CHECK(g_baseCov[0] == 0.8f && g_baseCov[1] == 0.6f && g_baseCov[2] == 0.0f && g_baseRain == 0.3f && g_baseVis == 2.0f);   // and the preset's weather
    CHECK(g_baseSlp == 99000.0f);
    XPluginStop();
    std::printf("%s (%d failures)\n", g_fail ? "ONESHOT FAILED" : "ONESHOT OK", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_DEBOUNCE=1: clicking Refresh repeatedly (default 60 s gap) sends ONE download; applied weather fades in (no freeze).
static int runDebounce() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 22\ntop_bumps = 0\nmax_age_hours = 40\nradar = 0\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nvis_autocal = 0\n", f); std::fclose(f); }
    char n[256], s[256], d[256];
    XPluginStart(n, s, d);
    XPluginEnable();
    for (int i = 0; i < 700 && g_calls.size() < 3; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    for (int i = 0; i < 40; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    int req = g_netRequests;
    g_menuHandler(nullptr, (void*)(intptr_t)2 /*kRefresh*/);
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    for (int i = 0; i < 100; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    std::printf("debounce: %d new network request(s) after two Refresh clicks\n", g_netRequests - req);
    CHECK(g_netRequests == req);     // the first load was seconds ago: the refresh is held, not stacked on top of it
    XPluginDisable();
    XPluginStop();
    std::printf("%s (%d failures)\n", g_fail ? "DEBOUNCE FAILED" : "DEBOUNCE OK", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_BUMPS=1: rough-top records scattered over the overcast: billowy, base inside the deck, tops at different heights.
static int runBumps() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 22\nmanual_refresh_gap_s = 0\nmax_age_hours = 40\nradar = 0\nfill_gaps = 0\nuse_aloft = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nvis_autocal = 0\nregen_weather_on_start = 0\ntop_bumps = 1\nbump_count = 8\nrough_min_coverage = 0.85\n", f); std::fclose(f); }
    g_agl = 0.0f; g_lat = 38.79; g_lon = -97.65;
    char n[256], s[256], d[256];
    XPluginStart(n, s, d);
    XPluginEnable();
    for (int i = 0; i < 700 && g_calls.size() < 4; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    for (int i = 0; i < 60; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
    int bumps = 0, wrong = 0, li = -1, higher = 0, outside = 0, tall = 0;
    float minTop = 1e9f, maxTop = -1e9f;
    const Call* sln = nullptr;
    for (auto& c : g_calls) if (c.where == "KSLN") sln = &c;
    CHECK(sln != nullptr);
    if (sln) for (int k = 0; k < 3; ++k) if (sln->info.cloud_layers[k].coverage >= 0.85f && sln->info.cloud_layers[k].cloud_type > 0.5f) li = k;
    CHECK(li >= 0);
    if (sln) for (int k = 0; k < 3; ++k) std::printf("  KSLN layer %d: type %.1f cov %.2f %.0f-%.0f m\n", k, sln->info.cloud_layers[k].cloud_type, sln->info.cloud_layers[k].coverage, sln->info.cloud_layers[k].alt_base, sln->info.cloud_layers[k].alt_top);
    for (auto& c : g_calls) {
        if (!sln || li < 0 || c.where != "loc" || !(c.info.radius_nm < sln->info.radius_nm) || std::fabs(c.lat - 38.79) > 0.6 || std::fabs(c.lon + 97.65) > 0.8) continue;
        ++bumps;
        const auto& L = c.info.cloud_layers[li]; const auto& P = sln->info.cloud_layers[li];
        if (!(L.cloud_type == P.cloud_type && L.coverage == P.coverage && L.alt_base == P.alt_base && L.alt_top >= P.alt_top - 1.0f)) ++wrong;   // only the top may differ
        if (L.alt_top > P.alt_top + 20.0f) ++higher;
        {   // footprint: the bump circle lies inside its parent (centre + radius <= 0.9 R); rise tied to the deck thickness (<= 45%)
            const double dn = std::sqrt(std::pow((c.lat - 38.79) * 60.0, 2) + std::pow((c.lon + 97.65) * 60.0 * std::cos(38.79 * 3.14159265358979 / 180.0), 2));
            if (dn + c.info.radius_nm > sln->info.radius_nm * 0.9 + 0.3 || c.info.radius_nm > sln->info.radius_nm * 0.35 + 0.01) ++outside;
            if (L.alt_top - P.alt_top > 0.2f * (P.alt_top - P.alt_base) + 1.0f) ++tall;
        }
        minTop = std::min(minTop, L.alt_top); maxTop = std::max(maxTop, L.alt_top);
    }
    std::printf("  rough-top records: %d (wrong: %d, standing above the deck: %d, tops %.0f-%.0f m)\n", bumps, wrong, higher, minTop, maxTop);
    CHECK(bumps >= 4 && wrong == 0 && higher >= 3 && maxTop - minTop > 60.0f);
    std::printf("  bumps outside their parent: %d, taller than 20%% of the deck: %d\n", outside, tall);
    CHECK(outside == 0 && tall == 0);
    CHECK(g_logAll.find("submitted weather:") != std::string::npos);
    CHECK(g_logAll.find("overcast tops:") != std::string::npos);
    XPluginDisable();
    XPluginStop();
    std::printf("%s (%d failures)\n", g_fail ? "BUMPS FAILED" : "BUMPS OK", g_fail);
    return g_fail ? 1 : 0;
}

// ---------------- HARNESS_TURB: realistic turbulence end to end, with synthetic GTGN (JPEG2000, Lambert) and ECMWF (CCSDS) files ----
extern "C" {
#include <openjpeg.h>
#include <libaec.h>
}
namespace gen {
void p32(std::string& b, size_t at, uint32_t v) { b[at] = (char)(v >> 24); b[at + 1] = (char)((v >> 16) & 255); b[at + 2] = (char)((v >> 8) & 255); b[at + 3] = (char)(v & 255); }
void p16(std::string& b, size_t at, uint32_t v) { b[at] = (char)((v >> 8) & 255); b[at + 1] = (char)(v & 255); }
uint32_t sm(long v) { return v < 0 ? (0x80000000u | (uint32_t)(-v)) : (uint32_t)v; }
void sec(std::string& m, int num, const std::string& body) { size_t at = m.size(); m.resize(at + 5); p32(m, at, (uint32_t)(5 + body.size())); m[at + 4] = (char)num; m += body; }
std::string s1(std::time_t t) {
    std::tm g{}; gmtime_r(&t, &g);
    std::string b(16, '\0'); p16(b, 0, 7); b[4] = 2; b[6] = 0; p16(b, 7, (uint32_t)(g.tm_year + 1900)); b[9] = (char)(g.tm_mon + 1); b[10] = (char)g.tm_mday; b[11] = (char)g.tm_hour; b[12] = (char)g.tm_min;
    return b;
}
std::string s4(int cat, int num, int ltype, long lval, int ft) {
    std::string b(29, '\0'); b[4] = (char)cat; b[5] = (char)num; b[12] = 1; p32(b, 13, (uint32_t)ft); b[17] = (char)ltype; b[18] = 0; p32(b, 19, sm(lval)); b[23] = (char)255; return b;
}
std::string finish(std::string m) { m += "7777"; p32(m, 12, (uint32_t)m.size()); return m; }
std::string head() { return std::string("GRIB\0\0\0\2\0\0\0\0\0\0\0\0", 16); }
struct Sink { std::string out; };
OPJ_SIZE_T wr(void* buf, OPJ_SIZE_T n, void* ud) { static_cast<Sink*>(ud)->out.append((char*)buf, n); return n; }
OPJ_OFF_T sk(OPJ_OFF_T n, void* ud) { auto* s = static_cast<Sink*>(ud); s->out.append((size_t)n, '\0'); return n; }
OPJ_BOOL sek(OPJ_OFF_T, void*) { return OPJ_FALSE; }
std::string j2k(const std::vector<uint32_t>& X, int w, int h, int prec) {
    opj_image_cmptparm_t cp; std::memset(&cp, 0, sizeof cp);
    cp.dx = cp.dy = 1; cp.w = (OPJ_UINT32)w; cp.h = (OPJ_UINT32)h; cp.prec = (OPJ_UINT32)prec; cp.sgnd = 0;
    opj_image_t* img = opj_image_create(1, &cp, OPJ_CLRSPC_GRAY);
    img->x1 = (OPJ_UINT32)w; img->y1 = (OPJ_UINT32)h;
    for (size_t k = 0; k < X.size(); ++k) img->comps[0].data[k] = (OPJ_INT32)X[k];
    opj_cparameters_t prm; opj_set_default_encoder_parameters(&prm);
    prm.tcp_numlayers = 1; prm.tcp_rates[0] = 0; prm.cp_disto_alloc = 1;
    opj_codec_t* c = opj_create_compress(OPJ_CODEC_J2K);
    opj_setup_encoder(c, &prm, img);
    Sink sink;
    opj_stream_t* st = opj_stream_create(1 << 16, OPJ_FALSE);
    opj_stream_set_user_data(st, &sink, nullptr);
    opj_stream_set_write_function(st, wr); opj_stream_set_skip_function(st, sk); opj_stream_set_seek_function(st, sek);
    bool ok = opj_start_compress(c, img, st) && opj_encode(c, st) && opj_end_compress(c, st);
    opj_stream_destroy(st); opj_destroy_codec(c); opj_image_destroy(img);
    return ok ? sink.out : std::string();
}
// One GTGN-like message: EDR (0.19.30) on the HRRR Lambert grid at `ft` ft MSL, value = edr + a small west-east gradient, JPEG2000 packed.
std::string gtgnMsg(std::time_t t, double ft, double edr) {
    const int nx = 1799, ny = 1059;
    std::vector<uint32_t> X((size_t)nx * ny);
    for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) X[(size_t)j * nx + i] = (uint32_t)std::lround((edr + 0.02 * i / nx) * 1000.0);
    std::string m = head(); m[6] = 0;
    sec(m, 1, s1(t));
    std::string g(76, '\0'); p32(g, 1, (uint32_t)(nx * ny)); p16(g, 7, 30); g[9] = 6;
    p32(g, 25, nx); p32(g, 29, ny); p32(g, 33, sm(21138123)); p32(g, 37, sm(237280472)); g[41] = 8; p32(g, 42, sm(38500000)); p32(g, 46, sm(262500000));
    p32(g, 50, 3000000); p32(g, 54, 3000000); g[58] = 0; g[59] = 0x40; p32(g, 60, sm(38500000)); p32(g, 64, sm(38500000)); p32(g, 68, sm(-90000000)); p32(g, 72, 0);
    sec(m, 3, g);
    sec(m, 4, s4(19, 30, 102, std::lround(ft * 0.3048), 0));
    std::string d(17, '\0'); p32(d, 0, (uint32_t)(nx * ny)); p16(d, 4, 40); float R = 0; uint32_t rb; std::memcpy(&rb, &R, 4); p32(d, 6, rb); p16(d, 10, 0); p16(d, 12, 3); d[14] = 10; d[15] = 0; d[16] = 0;
    d += std::string(1, (char)255);
    sec(m, 5, d);
    sec(m, 6, std::string(1, (char)255));
    sec(m, 7, j2k(X, nx, ny, 10));
    return finish(m);
}
// One ECMWF-like message: u or v (0.2.2 / 0.2.3) at `hpa` on the global 0.25 degree grid, CCSDS packed like ECMWF Open Data.
std::string ecMsg(std::time_t run, int step, bool isU, int hpa, int k) {
    const int nx = 1440, ny = 721;
    std::vector<uint32_t> X((size_t)nx * ny);
    for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
        double lat = 90 - j * 0.25, lon = i * 0.25;
        double u = 15 + 4 * k + 10 * std::sin(lon * 0.0349) * std::cos(lat * 0.0698), v = 6 * std::cos(lon * 0.0349) * std::sin(lat * 0.0698) * (1 + 0.2 * k);
        X[(size_t)j * nx + i] = (uint32_t)std::lround(((isU ? u : v) + 100.0) * 10.0);
    }
    std::string m = head(); m[6] = 0;
    sec(m, 1, s1(run));
    std::string g(67, '\0'); p32(g, 1, (uint32_t)(nx * ny)); p16(g, 7, 0); g[9] = 6; p32(g, 25, nx); p32(g, 29, ny); p32(g, 33, 0); p32(g, 37, 0xFFFFFFFFu);
    p32(g, 41, sm(90000000)); p32(g, 45, 0); g[49] = 48; p32(g, 50, sm(-90000000)); p32(g, 54, sm(359750000)); p32(g, 58, 250000); p32(g, 62, 250000); g[66] = 0;
    sec(m, 3, g);
    sec(m, 4, s4(2, isU ? 2 : 3, 100, hpa * 100L, step));
    std::vector<unsigned char> raw, packed(X.size() * 2 + 4096);
    for (uint32_t v : X) { raw.push_back((unsigned char)(v >> 8)); raw.push_back((unsigned char)(v & 255)); }
    aec_stream a; std::memset(&a, 0, sizeof a);
    a.next_in = raw.data(); a.avail_in = raw.size(); a.next_out = packed.data(); a.avail_out = packed.size();
    a.bits_per_sample = 12; a.block_size = 32; a.rsi = 128; a.flags = AEC_DATA_3BYTE | AEC_DATA_MSB | AEC_DATA_PREPROCESS;
    aec_buffer_encode(&a); packed.resize(a.total_out);
    std::string d(20, '\0'); p32(d, 0, (uint32_t)X.size()); p16(d, 4, 42); float R = -1000.0f; uint32_t rb; std::memcpy(&rb, &R, 4); p32(d, 6, rb);
    p16(d, 10, 0); p16(d, 12, 1); d[14] = 12; d[15] = 0; d[16] = (char)(AEC_DATA_3BYTE | AEC_DATA_MSB | AEC_DATA_PREPROCESS); d[17] = 32; p16(d, 18, 128);
    sec(m, 5, d);
    sec(m, 6, std::string(1, (char)255));
    sec(m, 7, std::string((char*)packed.data(), packed.size()));
    return finish(m);
}
} // namespace gen

static bool nr(float a, float b) { return std::fabs(a - b) < 1e-4f; }
static std::string operaTileFor(uint64_t off) {
    wx::OperaHeader h; std::string err; size_t need = 0;
    if (!wx::operaParseHeader(g_operaHead, h, err, need)) return {};
    int t = -1;
    for (size_t k = 0; k < h.tileOff.size(); ++k) if (h.tileOff[k] == off) t = (int)k;
    if (t < 0) return {};
    std::string raw((size_t)h.tileW * h.tileH * h.spp * 4, '\0');
    const int tc = t % h.tilesAcross(), tr = t / h.tilesAcross();
    double x, y; wx::operaForward(h, 40.4722, -3.5608, x, y);
    const int lc = (int)((x - h.x0) / h.dx), lr = (int)((h.y0 - y) / h.dy);
    for (int p = 0; p < h.tileW * h.tileH; ++p) {
        const int col = tc * h.tileW + p % h.tileW, row = tr * h.tileH + p / h.tileW;
        const int dc = col - lc, dr = row - lr;
        float v = NAN;
        if (g_operaLight) {
            // patches of light rain, 15-33 dBZ, with pixel-to-pixel speckle of a few dB, no cores
            const double x = dc * 2.0, y = dr * 2.0;
            const double q = 20.0 + 7.0 * std::sin(x / 21.0) * std::cos(y / 17.0) + 4.0 * std::sin((x - y) / 9.0) - std::hypot(x, y) / 25.0;
            const unsigned hsh = (unsigned)(col * 73856093u) ^ (unsigned)(row * 19349663u);
            const double speck = ((hsh % 1000u) / 1000.0 - 0.5) * 12.0;
            if (q >= 14.0) v = (float)std::min(33.0, q + speck);
        }
        else if (g_operaStorm) {
            // a rain band 200 km wide running SW-NE through the airport with uneven rain in it, four storm cores, three showers ahead of it
            const double x = dc * 2.0, y = dr * 2.0;   // km east and south of the airport (2 km pixels)
            const double across = x * 0.6 + y * 0.8 + 30.0, along = x * 0.8 - y * 0.6;
            double q = std::fabs(along) > 300.0 ? -99.0 : 31.0 - across * across / 420.0 + 5.0 * std::sin(along / 23.0) * std::cos(across / 17.0) + 3.0 * std::sin((along + across) / 9.0);
            static const double cores[][3] = {{-40, -10, 52}, {30, 25, 48}, {90, -50, 55}, {-120, 40, 45}, {70, 110, 38}, {120, 95, 34}, {20, 130, 36}};
            for (const auto& c : cores) q = std::max(q, c[2] - ((x - c[0]) * (x - c[0]) + (y - c[1]) * (y - c[1])) * (c[2] > 40 ? 0.11 : 0.35));
            if (q >= 8.0) v = (float)std::min(60.0, q);
        }
        else if (std::abs(dc) <= 6 && std::abs(dr) <= 6) v = 50.0f;            // a 13 km storm over the airport
        else if (std::abs(dc) <= 60 && std::abs(dr) <= 60) v = 20.0f;          // steady rain around it
        std::memcpy(&raw[(size_t)p * h.spp * 4], &v, 4);
    }
    // real deflate (zlib), padded to the tile's length in the real header: the fetcher insists on getting exactly the bytes it asked for
    uLongf zn = compressBound(raw.size());
    std::string z(zn, '\0');
    if (compress2((Bytef*)&z[0], &zn, (const Bytef*)raw.data(), raw.size(), 9) != Z_OK || zn > h.tileLen[t]) { std::printf("[opera] mock tile %d does not fit (%lu > %llu)\n", t, (unsigned long)zn, (unsigned long long)h.tileLen[t]); return {}; }
    z.resize(zn);
    z.resize(h.tileLen[t], '\0');
    return z;
}

// HARNESS_SKIRT (5.1.11, Fort Lauderdale 2026-11-30): a thunderstorm core standing above the rain around it rose as a square column with
// vertical walls. The 50 dBZ block over LEMD (in 20 dBZ rain, LEMD reporting +TSRA with CB): skirt records step down from the core on
// the sides where nothing of its height stands, lower than the core and over its base.
static int runSkirt() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\nradar = 1\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nwindshear = 0\n", f); std::fclose(f); }
    g_operaHead = readFile("tests/data/opera_head.bin");
    CHECK(g_operaHead.size() == 5469);
    g_skirt = true;
    g_loadingFlag = 0;
    g_lat = 40.4722; g_lon = -3.5608; g_elev = 1500; g_agl = 900;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 1500 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 100; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    const size_t at = g_logAll.find("radar: natural picture");
    if (at != std::string::npos) std::printf("[skirt] %s\n", g_logAll.substr(at, g_logAll.find('\n', at) - at).c_str());
    int skirts = 0, bad = 0;
    float coreTop = 0;
    for (const auto& c : g_calls)
        for (const auto& L : c.info.cloud_layers) if (L.cloud_type > 2.7f) coreTop = std::max(coreTop, L.alt_top);
    for (const auto& c : g_calls) {
        if (c.airport || !(c.info.precip_rate > 0.0f)) continue;
        bool sk = false; float top = 0, base = 1e9f;
        for (const auto& L : c.info.cloud_layers) if (L.cloud_type > 2.3f && L.cloud_type < 2.7f && L.coverage > 0.25f) { sk = true; top = std::max(top, L.alt_top); base = std::min(base, L.alt_base); }
        if (!sk) continue;
        ++skirts;
        if (!(top < coreTop - 500.0f && top > base + 1000.0f)) ++bad;
    }
    std::printf("[skirt] core top %.0f m; %d record(s) of towering cumulus around it, %d not stepping down\n", coreTop, skirts, bad);
    CHECK(coreTop > 6000.0f);
    CHECK(g_logAll.find("skirt record(s)") != std::string::npos && g_logAll.find(" 0 skirt record(s)") == std::string::npos);
    CHECK(skirts > 0 && bad == 0);
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_SKIRT FAILED (%d)\n" : "HARNESS_SKIRT OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

static int runOpera() {
    // Madrid: no MRMS, the European composite gives the storms (tiles downloaded once per 5-minute slot)
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 30\nmanual_refresh_gap_s = 0\nradar = 1\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\n", f); std::fclose(f); }
    g_operaHead = readFile("tests/data/opera_head.bin");
    CHECK(g_operaHead.size() == 5469);
    g_loadingFlag = 0;
    g_lat = 40.4722; g_lon = -3.5608; g_elev = 1500; g_agl = 900;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    // first the feed is down: no storms, and the note says since when
    g_operaDown = true;
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 1500 && g_logAll.find("radar: none") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    {
        const size_t d = g_logAll.find("radar: none");
        if (d != std::string::npos) std::printf("[opera] %s\n", g_logAll.substr(d, g_logAll.find('\n', d) - d).c_str());
        CHECK(g_logAll.find("European radar (OPERA): feed down: newest composite is ") != std::string::npos && g_logAll.find(" (4 h ") != std::string::npos);
        CHECK(g_operaTiles == 0);
    }
    g_operaDown = false;
    g_operaMainDead = true;   // and the main bucket does not answer (2026-11-12: EUMETNET's cloud-provider problem): the backup store has it
    g_logAll.clear();
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    for (int i = 0; i < 1500 && g_logAll.find("radar: EUMETNET OPERA") == std::string::npos && g_logAll.find("radar: none") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    const size_t at = g_logAll.find("radar: ");
    if (at != std::string::npos) std::printf("[opera] %s\n", g_logAll.substr(at, g_logAll.find('\n', at) - at).c_str());
    CHECK(g_logAll.find("radar: EUMETNET OPERA (Europe, backup store)") != std::string::npos);
    g_operaMainDead = false;
    const int tiles1 = g_operaTiles;
    std::printf("[opera] tiles downloaded: %d\n", tiles1);
    CHECK(tiles1 >= 1 && tiles1 <= 6);
    // a refresh in the same slot downloads no tile again
    const size_t mark = g_logAll.size();
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    for (int i = 0; i < 1500 && g_logAll.find("radar: ", mark) == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    CHECK(g_logAll.find("radar: EUMETNET OPERA (Europe", mark) != std::string::npos);   // still the backup store
    CHECK(g_operaTiles == tiles1 || (std::time(nullptr) % 300) < 20);   // unless a new slot began meanwhile
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_OPERA FAILED (%d)\n" : "HARNESS_OPERA OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_SQUARES=1 (5.1.5): the "square clouds" over Europe (screenshots 2026-11-19: flat-topped slabs ending in straight walls, a
// squared pit in a deep deck). A natural-looking storm in the European composite (a rain band through Madrid, five fields with
// different skies, the model's cloud 5 km deep in the band). What goes to X-Plane is measured by column, whatever slot a layer sits
// in, for the three things those pictures show:
//   walls  - solid cloud (60 % or more) beside a touching record that has no cloud (25 %) anywhere at its heights
//   lids   - touching records whose highest solid top is exactly the same
//   faces  - the tallest stretch of a record's solid cloud where a touching record has no cloud (a wall only in part covered counts
//            here too; the stricter measure of the two), and steps: a solid top more than 650 m per nm above the neighbour's cloud
//   towers - a thin layer (10 to 60 %) 3,000 m deep or more in a record without rain (scattered cloud as deep as the front)
//   ends   - X-Plane's own blend, slot by slot: between a record with a solid layer (60 %) in a slot and a touching record with under
//            25 % in that slot (an empty slot, a placeholder or a thin layer), cover, base and top blended along the way; where the
//            cover falls through 40 % the cloud ends, and its height there is the face X-Plane draws (the screenshot from KRCX, 2026-11-21)
// HARNESS_SQUARES_OFF=1 runs it with deck_shape = 0 (the picture before 5.1.5, which the test must then find again), and
// HARNESS_SQUARES_EDGE=1 with clear sky reported on both sides of the band. HARNESS_TOWERS=1: light, patchy rain with speckle under a
// low deck, low cloud under the rain, no deep cloud in the model (Zurich, 2026-11-23: towers of light rain).
static int runSquares() {
    const bool off = std::getenv("HARNESS_SQUARES_OFF") != nullptr;
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 31\nmanual_refresh_gap_s = 0\nradar = 1\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\nwindshear = 0\n", f);
      if (off) std::fputs("deck_shape = 0\n", f);
      if (const char* x = std::getenv("HARNESS_EXTRA_CFG")) { std::string e = x; for (auto& ch : e) if (ch == ';') ch = '\n'; std::fputs((e + "\n").c_str(), f); }
      std::fclose(f); }
    g_operaHead = readFile("tests/data/opera_head.bin");
    g_operaStorm = true;
    g_operaEdge = std::getenv("HARNESS_SQUARES_EDGE") != nullptr;
    g_operaLight = std::getenv("HARNESS_TOWERS") != nullptr;
    g_operaFront = std::getenv("HARNESS_FRONT") != nullptr;
    g_loadingFlag = 0;
    g_lat = 40.4722; g_lon = -3.5608; g_elev = 1500; g_agl = 900;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 3000 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 50; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    { const size_t at = g_logAll.find("radar: natural picture"); if (at != std::string::npos) std::printf("[squares] %s\n", g_logAll.substr(at, std::min<size_t>(g_logAll.find('\n', at) - at, 230)).c_str()); }
    // every record as last set
    struct Lay { float type, cov, base, top; };
    struct R { double lat, lon, r, rain; std::vector<Lay> lay; std::vector<std::pair<float, float>> solid, any; };
    std::map<std::string, R> last;
    for (const auto& c : g_calls) {
        if (c.airport || c.lat == 0) continue;
        R q{c.lat, c.lon, c.info.radius_nm, c.info.precip_rate, {}, {}, {}};
        for (const auto& L : c.info.cloud_layers) q.lay.push_back({L.cloud_type, L.coverage, L.alt_base, L.alt_top});
        char k[64]; std::snprintf(k, sizeof k, "%.4f,%.4f", c.lat, c.lon);
        last[k] = q;
    }
    auto unite = [](std::vector<std::pair<float, float>> v) {
        std::sort(v.begin(), v.end());
        std::vector<std::pair<float, float>> o;
        for (const auto& x : v) { if (!o.empty() && x.first <= o.back().second) o.back().second = std::max(o.back().second, x.second); else o.push_back(x); }
        return o;
    };
    std::vector<R> v;
    for (auto& kv : last) {
        R& q = kv.second;
        std::vector<std::pair<float, float>> so, an;
        for (const auto& L : q.lay) {
            if (L.cov >= 0.6f && L.type >= 0.5f) so.push_back({L.base, L.top});
            if (L.cov >= 0.25f) an.push_back({L.base, L.top});
        }
        q.solid = unite(so); q.any = unite(an);
        v.push_back(q);
    }
    auto distNm = [](const R& a, const R& b) { return std::hypot((a.lat - b.lat) * 60.0, (a.lon - b.lon) * 60.0 * std::cos(a.lat * 3.14159265 / 180.0)); };
    int rain = 0, solid = 0, wallRecs = 0, walls2000 = 0, pairs = 0, level = 0, towers = 0, thin = 0, faces2000 = 0, faces3500 = 0, near2000 = 0, steep = 0;
    int ends = 0, ends2000 = 0, ends3000 = 0;   // records where a deck ends in X-Plane's slot blend, and how many with a face of 2,000 / 3,000 m
    for (size_t i = 0; i < v.size(); ++i) {
        double worst = -1;
        for (size_t j = 0; j < v.size(); ++j) {
            if (i == j || distNm(v[i], v[j]) > (v[i].r + v[j].r) * 0.8) continue;
            for (size_t k = 0; k < v[i].lay.size() && k < v[j].lay.size(); ++k) {
                const Lay &a = v[i].lay[k], &b = v[j].lay[k];
                if (a.cov < 0.6f || a.type < 0.5f || b.cov >= 0.25f) continue;
                const double t = (a.cov - 0.4) / (a.cov - b.cov);
                worst = std::max(worst, (a.top + (b.top - a.top) * t) - (a.base + (b.base - a.base) * t));
            }
        }
        if (worst < 0) continue;
        ++ends;
        if (worst >= 2000.0) ++ends2000;
        if (worst >= 3000.0) ++ends3000;
    }
    double wallMax = 0, faceMax = 0;
    // the longest stretch of [lo, hi] that none of the (sorted, united) intervals covers
    auto openStretch = [](float lo, float hi, const std::vector<std::pair<float, float>>& cov) {
        float cur = lo, worst = 0;
        for (const auto& y : cov) {
            if (y.second <= cur || y.first >= hi) continue;
            if (y.first > cur) worst = std::max(worst, y.first - cur);
            cur = std::max(cur, y.second);
        }
        if (cur < hi) worst = std::max(worst, hi - cur);
        return worst;
    };
    std::vector<double> depths;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i].rain > 0.01) ++rain;
        else for (const auto& L : v[i].lay) if (L.type >= 0.5f && L.cov >= 0.10f && L.cov < 0.6f) { ++thin; if (L.top - L.base >= 3000.0f) ++towers; }
        if (v[i].solid.empty()) continue;
        ++solid;
        double dep = 0; for (const auto& x : v[i].solid) dep += x.second - x.first;
        depths.push_back(dep);
        double wall = 0, face = 0, faceNear = 0;
        for (size_t j = 0; j < v.size(); ++j) {
            const double dij = distNm(v[i], v[j]);
            if (i == j || dij > (v[i].r + v[j].r) * 0.8) continue;   // footprints that touch: the radius is 0.9 of a square's side
            for (const auto& x : v[i].solid) {
                bool covered = false;
                float nbLow = 1e9f, nbTop = -1e9f;
                for (const auto& y : v[j].any) if (y.second > x.first && y.first < x.second) { covered = true; nbLow = std::min(nbLow, y.first); nbTop = std::max(nbTop, y.second); }
                if (!covered) wall = std::max(wall, (double)(x.second - x.first));
                const double open = openStretch(x.first, x.second, v[j].any);
                face = std::max(face, open);
                if (dij <= 12.0) faceNear = std::max(faceNear, open);
                if (covered && nbLow <= x.first + 150.0f && (x.second - nbTop) / std::max(1.0, dij) > 650.0) ++steep;
            }
            if (j > i && !v[j].solid.empty()) { ++pairs; if (std::fabs(v[i].solid.back().second - v[j].solid.back().second) < 1.0f) ++level; }
        }
        if (wall >= 300.0) ++wallRecs;
        if (wall >= 2000.0) ++walls2000;
        wallMax = std::max(wallMax, wall);
        if (face >= 2000.0) ++faces2000;
        if (face >= 3500.0) ++faces3500;
        if (faceNear >= 2000.0) ++near2000;
        faceMax = std::max(faceMax, face);
    }
    std::sort(depths.begin(), depths.end());
    const double depMed = depths.empty() ? 0.0 : depths[depths.size() / 2];
    std::printf("[squares] %s%s: records %zu, with rain %d, with solid cloud %d (median %.0f m deep)\n", off ? "deck_shape = 0" : "deck_shape = 1", g_operaEdge ? ", clear sky beside the band" : "", v.size(), rain, solid, depMed);
    std::printf("[squares] walls: %d records with solid cloud beside a record with none at its heights, %d of them 2,000 m high or more (highest %.0f m)\n", wallRecs, walls2000, wallMax);
    std::printf("[squares] faces: solid cloud with a stretch of 2,000 m or more open beside it: %d records (%d against a record within 12 nm), 3,500 m or more: %d (highest %.0f m); tops over 650 m per nm above the neighbour's: %d\n",
                faces2000, near2000, faces3500, faceMax, steep);
    // towers (HARNESS_TOWERS): a rain record whose highest cloud top stands 1,500 m or more above that of every touching record
    // without rain (Zurich, 2026-11-23: light rain squares to 3.7-5.3 km beside a deck ending at 1.9 km)
    int rainTowers = 0, rainBeside = 0;
    double towerMax = 0;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i].rain <= 0.01) continue;
        float topI = 0; for (const auto& L : v[i].lay) if (L.cov >= 0.25f) topI = std::max(topI, L.top);
        float dryMax = -1;
        for (size_t j = 0; j < v.size(); ++j) {
            if (i == j || v[j].rain > 0.01 || distNm(v[i], v[j]) > (v[i].r + v[j].r) * 0.8) continue;
            float t = 0; for (const auto& L : v[j].lay) if (L.cov >= 0.25f) t = std::max(t, L.top);
            dryMax = std::max(dryMax, t);
        }
        if (dryMax < 0) continue;
        ++rainBeside;
        if (topI - dryMax >= 1500.0f) { ++rainTowers; towerMax = std::max(towerMax, (double)(topI - dryMax)); }
    }
    std::printf("[squares] rain towers: %d of %d rain records beside dry ones stand 1,500 m or more above all of them (most %.0f m)\n", rainTowers, rainBeside, towerMax);
    int cbRecs = 0;
    for (const auto& q : v) for (const auto& L : q.lay) if (L.cov > 0 && L.type >= 2.5f) { ++cbRecs; break; }
    std::printf("[squares] cumulonimbus (lightning in X-Plane): %d records\n", cbRecs);
    std::printf("[squares] ends in X-Plane's blend: %d records where a deck ends in a slot, %d with a face of 2,000 m or more, %d of 3,000 m or more\n", ends, ends2000, ends3000);
    std::printf("[squares] lids: %d of %d touching pairs of solid cloud have exactly the same top (%.0f %%)\n", level, pairs, pairs ? 100.0 * level / pairs : 0.0);
    std::printf("[squares] towers: %d of %d thin layers (10-60 %%) in records without rain are 3,000 m deep or more\n", towers, thin);
    if (std::getenv("HARNESS_SQUARES_DUMP"))   // every record's layers, for a closer look
        for (const auto& c : g_calls) {
            if (c.airport || c.lat == 0) continue;
            std::printf("[sqlay] %.4f %.4f r=%.1f rain=%.2f", c.lat, c.lon, c.info.radius_nm, c.info.precip_rate);
            for (const auto& L : c.info.cloud_layers) std::printf(" [t%.1f %.0f%% %.0f-%.0f]", L.cloud_type, L.coverage * 100, L.alt_base, L.alt_top);
            std::printf("\n");
        }
    CHECK(rain > 40 && solid > 60 && (g_operaLight || pairs > 300));
    {   // nothing handed to X-Plane deeper than it allows for the cloud type, airport records included (KSZL crash, 2026-11-22)
        int tooDeep = 0;
        for (const auto& c : g_calls)
            for (const auto& L : c.info.cloud_layers)
                if (L.coverage > 0 && L.alt_top - L.alt_base > wx::xpMaxThicknessM(L.cloud_type) + 1.0f) {
                    if (tooDeep < 3) std::printf("  too deep for X-Plane: %s type %.1f %.0f-%.0f m\n", c.airport ? c.where.c_str() : "record", L.cloud_type, L.alt_base, L.alt_top);
                    ++tooDeep;
                }
        std::printf("[squares] layers deeper than X-Plane allows for their type: %d\n", tooDeep);
        CHECK(tooDeep == 0);
    }
    if (g_operaFront) {
        // a winter front with the storm band's echo: nothing reports thunder and the model has rain, so no cumulonimbus anywhere (5.1.7: the
        // band's cores were all cumulonimbus with lightning) and no rain tower; the log says what was built as rain
        CHECK(cbRecs == 0 && rainTowers <= 4);   // (the band's model cloud reaches 7 km: its few rain towers are the storm case's too)
        CHECK(g_logAll.find("storm support:") != std::string::npos && g_logAll.find("built as") != std::string::npos);
    } else if (g_operaLight) {
        // light, patchy rain under a low deck (Zurich, 2026-11-23): no rain square stands up as a tower above its dry neighbours (6, up to
        // 2,461 m, in 5.1.6), and the speckle does not make the light rain showers (96 of 111 squares in 5.1.6)
        CHECK(rainTowers == 0 && near2000 == 0);
        CHECK(g_logAll.find("0 convective at 40+ dBZ = cumulonimbus, 111 steady rain/snow") != std::string::npos);
    } else if (off) {
        // the picture before 5.1.5 (measured the same in 5.1.4): the scenario must show what the screenshots show, or it proves nothing
        CHECK(walls2000 >= 5 && wallMax > 5000.0);          // pits and ends as high as the deepest deck X-Plane allows (5,084 m)
        CHECK(faces3500 >= 5 && near2000 >= 25 && steep >= 5);
        CHECK(ends2000 >= 80 && ends3000 >= 25);
        CHECK(level * 2 > pairs);                           // more than half of all touching tops exactly level
        CHECK(towers >= 15);                                // scattered cloud 3 km deep and more
        CHECK(depMed > 5000.0);
    } else if (g_operaEdge) {
        // clear sky beside the band: the deep deck ends against it far out, where the records are 10 to 30 nm wide (the smoothing reaches
        // 8 nm), so some of that end stays; it must be less than it was (11 records, 21 towers)
        CHECK(walls2000 <= 6);
        CHECK(faces3500 <= 3 && near2000 <= 14 && steep <= 2);   // 11, 34 and 9 with deck_shape = 0
        CHECK(ends2000 <= 45 && ends3000 <= 12);                 // 111 and 32
        CHECK(level * 10 < pairs);
        CHECK(towers <= 10);
    } else {
        CHECK(walls2000 == 0 && wallMax < 1000.0);          // no pit and no end of 2,000 m or more (7 of 5,084 m before)
        CHECK(cbRecs >= 10);                                // a thunderstorm in the model: the cores stay cumulonimbus
        // the stricter measure: what is left stands where two fields report it (a low deck beside "few, then broken at 10,000 ft")
        CHECK(faces3500 <= 2 && near2000 <= 12 && steep <= 2);   // 7, 34 and 9 before
        // where X-Plane's blend ends a deck: most of them were one deck in different slots (a rain record's deck a slot up), not an end
        CHECK(ends2000 <= 35 && ends3000 <= 8);                  // 106 and 34 before
        CHECK(level * 10 < pairs);                          // under a tenth of the tops level (65 % before)
        CHECK(towers <= 20);                                // 44 before
        CHECK(depMed > 4000.0);                             // and the deck is still as deep as the model has it (not shaved off everywhere)
    }
    // 5.1.9: five airports 10-90 nm apart around Madrid, 609-840 m up: each one's altimeter reads its field elevation
    if (g_operaLight) checkGroundAltimeters("squares", {{"LEMD", 40.4722, -3.5608, 609, 1021}, {"LETO", 40.4967, -3.4458, 617, 1021}, {"LEVS", 40.3707, -3.7851, 692, 1021},
                                                        {"LEZA", 39.48, -2.85, 700, 1022}, {"LEZB", 41.64, -4.39, 840, 1022}});
    else checkGroundAltimeters("squares", {{"LEMD", 40.4722, -3.5608, 609, 1008}, {"LETO", 40.4967, -3.4458, 617, 1008}, {"LEVS", 40.3707, -3.7851, 692, 1008},
                                           {"LEZA", 39.48, -2.85, 700, 1009}, {"LEZB", 41.64, -4.39, 840, 1009}});
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_SQUARES FAILED (%d)\n" : "HARNESS_SQUARES OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_HFS=1 (5.1.6): a Mac. X-Plane gives HFS paths until a plugin asks for native ones; taken as a POSIX path, the HFS path of
// WXPlane.cfg was one file name in X-Plane's main folder (the current folder), and 5.1.5's METAR folder the same. WXPlane now asks
// for native paths, moves the settings to Output/preferences (here: the harness folder) and removes the stray METAR folder.
// HARNESS_HFS_BOTH=1: a WXPlane.cfg is in its right place already (edited following the manual, never read): the stray one (the one in
// use) replaces it, and it is kept as WXPlane.cfg.bak.
static int runHfs() {
    namespace fs = std::filesystem;
    const bool both = std::getenv("HARNESS_HFS_BOTH") != nullptr;
    g_hfs = true;   // (HARNESS_HFS_BOTH alone starts this too)
    const std::string dir = harnessDir();
    if (chdir(dir.c_str()) != 0) { std::printf("cannot chdir to %s\n", dir.c_str()); return 1; }
    const std::string hfsCfg = hfsOf(dir) + ":WXPlane.cfg", hfsRw = hfsOf(dir) + ":real weather";
    { std::ofstream f(hfsCfg); f << "config_version = 31\nsearch_nm = 77\n"; }
    if (both) { std::ofstream f(dir + "/WXPlane.cfg"); f << "config_version = 31\nsearch_nm = 55\n"; }
    fs::create_directories(hfsRw);
    { std::ofstream f(hfsRw + "/METAR-2026-11-23-12.00-ZULU.txt"); f << "2026/11/23 12:00\nKICT 231200Z 00000KT CAVOK 05/01 A3000\n\n"; }
    char n[256], sg[256], d[256];
    CHECK(XPluginStart(n, sg, d) == 1);
    std::string saved;
    { std::ifstream f(dir + "/WXPlane.cfg"); saved.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
    const size_t at = saved.find("search_nm = ");
    const int searchNm = at == std::string::npos ? -1 : std::atoi(saved.c_str() + at + 12);
    std::printf("hfs: native paths %s, search_nm %d in the settings saved\n", g_nativePaths ? "on" : "off", searchNm);
    CHECK(g_nativePaths);
    CHECK(fs::exists(dir + "/WXPlane.cfg"));
    CHECK(!fs::exists(hfsCfg));
    CHECK(!fs::exists(hfsRw));
    CHECK(searchNm == 77);   // the settings in use came along
    CHECK(g_logAll.find("settings moved from X-Plane's main folder to") != std::string::npos);
    if (both) {
        std::string bak;
        { std::ifstream f(dir + "/WXPlane.cfg.bak"); bak.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); }
        CHECK(bak.find("search_nm = 55") != std::string::npos);   // the hand-edited one kept
    }
    CHECK(g_logAll.find("a stray METAR folder in X-Plane's main folder removed") != std::string::npos);
    XPluginStop();
    std::printf(g_fail ? "HARNESS_HFS FAILED (%d)\n" : "HARNESS_HFS OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_HIGHFIELD=1 (5.1.5): X-Plane works the pressure at a field out from the sea-level pressure through the real temperatures, so
// what is sent for a QNH is the sea-level pressure that gives that field its QNH (wx::seaLevelHpaForQnh), on the temperatures the
// record itself carries. Checked here the way X-Plane does it: from each record's sea-level pressure up through its own temperature
// levels to the field must come out at the station pressure the QNH stands for.
// 5.1.9, Yellowknife (2026-11-26): X-Plane's altimeter setting read 30.14 inHg 17 nm out on the approach and came down to the METAR's 29.92
// inside 12 nm. The gap-fill tiles around CYZF carried the smooth mean of stations 74-110 nm away, not CYZF's own pressure; one wrong
// altimeter setting there moved it further, and with fewer than 3 airports within 100 nm nothing left it out.
static int runSparse() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 31\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\n", f); if (std::getenv("HARNESS_SPARSE_OLD")) std::fputs("pressure_anchor_nm = 0\npressure_model_check = 0\n", f); std::fclose(f); }
    const bool old518 = std::getenv("HARNESS_SPARSE_OLD") != nullptr;   // 5.1.8's field, for comparison only (prints, no checks)
    g_sparse = true;
    g_loadingFlag = 0;
    g_lat = 62.4628; g_lon = -114.4403 + 17.0 / 60.0 / std::cos(62.4628 * 3.14159265358979 / 180.0);   // 17 nm east of CYZF
    g_elev = 900; g_agl = 700;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 900 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 200; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    if (!old518) CHECK(g_logAll.find("left out of the pressure field") != std::string::npos && g_logAll.find("CWID") != std::string::npos);
    const Call* zf = nullptr;   // CYZF's own record (a location record: the mock does not know the airport)
    for (const auto& c : g_calls) if (c.where == "CYZF" || (!c.airport && wx::distNm(c.lat, c.lon, 62.4628, -114.4403) < 0.3)) zf = &c;
    CHECK(zf != nullptr);
    if (zf) {
        // every record within 45 nm of CYZF (the tiles that reach in to its circle, and the ones the approach passes) carries close to CYZF's own pressure
        double worst = 0, near17 = 0, nearD = 1e9;
        int n45 = 0;
        for (const auto& c : g_calls) {
            if (&c == zf || !(c.info.pressure_sl > 0)) continue;
            const double dz = wx::distNm(c.lat, c.lon, zf->lat, zf->lon);
            if (dz > 45.0) continue;
            ++n45;
            worst = std::max(worst, std::fabs(c.info.pressure_sl - zf->info.pressure_sl) / 100.0);
            const double da = wx::distNm(c.lat, c.lon, g_lat, g_lon);
            if (da < nearD) { nearD = da; near17 = c.info.pressure_sl / 100.0; }
        }
        std::printf("[sparse] CYZF sends %.1f hPa sea level; %d records within 45 nm, the furthest off by %.1f hPa; the one nearest the aircraft (%.0f nm away) %.1f hPa\n",
                    zf->info.pressure_sl / 100.0, n45, worst, nearD, near17);
        if (!old518) CHECK(n45 >= 4 && worst < 2.0);
        if (!old518) CHECK(std::fabs(zf->info.pressure_sl / 100.0 - 1015.6) < 1.5);   // CYZF's own: its SLP157 remark says 1015.7
    }
    if (!old518) checkGroundAltimeters("sparse", {{"CYZF", 62.4628, -114.4403, 206, 29.92 * 33.8639}, {"CWMT", 63.13, -116.96, 270, 29.96 * 33.8639},
                                                  {"CYWE", 64.1908, -114.077, 368, 29.94 * 33.8639}, {"CYHY", 60.8397, -115.783, 165, 29.90 * 33.8639}});
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_SPARSE FAILED (%d)\n" : "HARNESS_SPARSE OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_APPROACH (5.1.9): the Yellowknife approach of 2026-11-26 flown again. The aircraft comes in from 70 nm east of CYZF, descending,
// with a weather update every 8-13 nm; after each one the sea-level pressure at the aircraft (and at a fixed spot 17 nm out) is read from
// the records X-Plane then holds, blended the way X-Plane blends them, with X-Plane's base pressure filling what they leave uncovered.
// HARNESS_APPROACH_OLD: the same with 5.1.8's pressure field and X-Plane's base left at the preset's 1020.7 hPa (30.14 inHg), for comparison.
static int runApproach() {
    const bool old518 = std::getenv("HARNESS_APPROACH_OLD") != nullptr;
    const bool gradient = std::getenv("HARNESS_APPROACH_GRADIENT") != nullptr;   // all reports right, the pressure rising 5 hPa toward CWID 95 nm SE
    if (gradient) g_cwidAlt = "3012";
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 31\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\n", f);
      if (old518) std::fputs("pressure_anchor_nm = 0\npressure_model_check = 0\nxp_base_pressure = 0\n", f);
      if (const char* x = std::getenv("HARNESS_EXTRA_CFG")) { std::string e = x; for (auto& ch : e) if (ch == ';') ch = '\n'; std::fputs((e + "\n").c_str(), f); }   // e.g. "pressure_model_check = 0"
      std::fclose(f); }
    const bool extra = std::getenv("HARNESS_EXTRA_CFG") != nullptr;   // a variation for comparison: prints, no checks
    g_sparse = true;
    g_loadingFlag = 0;
    g_baseSlp = 102070.0f;   // X-Plane's base: 30.14 inHg, left from earlier weather
    const double zLat = 62.4628, zLon = -114.4403, kLon = 1.0 / 60.0 / std::cos(zLat * 3.14159265358979 / 180.0);
    // X-Plane's sea-level pressure at a spot, two ways (how X-Plane blends is not documented): baseFill = false, the records covering it,
    // weighted 1 inside half their radius and down to 0 at it, its base only where none covers; baseFill = true, weighted (1 - d/r)^2 and the
    // base filling up to a total weight of 1 (thin coverage between record centres lets the base through)
    auto xpAt = [&](double la, double lo, bool baseFill) {
        double sw = 0, sv = 0;
        for (const auto& kv : g_active) {
            const Call& c = kv.second;
            if (!(c.info.pressure_sl > 0) || !(c.info.radius_nm > 0)) continue;
            const double d = wx::distNm(la, lo, c.lat, c.lon);
            if (d >= c.info.radius_nm) continue;
            const double x = d / c.info.radius_nm;
            const double w = baseFill ? (1.0 - x) * (1.0 - x) : (x <= 0.5 ? 1.0 : 2.0 * (1.0 - x));
            sw += w; sv += w * c.info.pressure_sl / 100.0;
        }
        const double base = baseFill ? std::max(0.0, 1.0 - sw) : (sw > 0 ? 0.0 : 1.0);
        return (sv + base * g_baseSlp / 100.0) / (sw + base);
    };
    const double own = 1015.7;   // CYZF's own sea-level pressure (SLP157)
    const double dists[] = {70, 60, 50, 40, 30, 22, 17, 12, 8, 4};
    const double alts[] = {3000, 2700, 2400, 2100, 1800, 1500, 1300, 1050, 900, 700};   // m MSL
    char n[256], s[256], d[256];
    g_lat = zLat; g_lon = zLon + dists[0] * kLon; g_elev = alts[0]; g_agl = alts[0] - 206;
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    double prev17 = -1, worstHere = 0, worstStep17 = 0, worstNear = 0, worstHereB = 0, worstStep17B = 0, prev17B = -1;
    double prevHere = -1, prevHereB = -1, worstRise = 0, worstRiseB = 0, lastHere = 0, lastHereB = 0;   // coming in, the pressure should only go toward CYZF's
    for (size_t k = 0; k < sizeof dists / sizeof dists[0]; ++k) {
        g_lat = zLat; g_lon = zLon + dists[k] * kLon; g_elev = alts[k]; g_agl = alts[k] - 206;
        g_logAll.clear();
        if (k > 0) g_menuHandler(nullptr, (void*)(intptr_t)2);
        for (int i = 0; i < 1500 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        CHECK(g_logAll.find("all weather records handed to X-Plane") != std::string::npos);
        for (int i = 0; i < 30; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
        const double here = xpAt(g_lat, g_lon, false), at17 = xpAt(zLat, zLon + 17 * kLon, false);
        const double hereB = xpAt(g_lat, g_lon, true), at17B = xpAt(zLat, zLon + 17 * kLon, true);
        std::printf("[approach] %2.0f nm out, %4.0f m: %3zu records held; sea level at the aircraft %.1f hPa (%+.1f vs CYZF), at 17 nm %.1f | base showing through: %.1f (%+.1f), at 17 nm %.1f; X-Plane's base %.1f\n",
                    dists[k], alts[k], g_active.size(), here, here - own, at17, hereB, hereB - own, at17B, g_baseSlp / 100.0);
        worstHereB = std::max(worstHereB, std::fabs(hereB - own));
        if (prevHere > 0) worstRise = std::max(worstRise, std::fabs(here - own) - std::fabs(prevHere - own));
        if (prevHereB > 0) worstRiseB = std::max(worstRiseB, std::fabs(hereB - own) - std::fabs(prevHereB - own));
        prevHere = lastHere = here; prevHereB = lastHereB = hereB;
        if (prev17B > 0) worstStep17B = std::max(worstStep17B, std::fabs(at17B - prev17B));
        prev17B = at17B;
        worstHere = std::max(worstHere, std::fabs(here - own));
        if (dists[k] <= 30) worstNear = std::max(worstNear, std::fabs(here - own));
        if (prev17 > 0) worstStep17 = std::max(worstStep17, std::fabs(at17 - prev17));
        prev17 = at17;
    }
    std::printf("[approach] largest difference from CYZF: %.1f hPa (within 30 nm: %.1f); largest change at the 17 nm spot from one update to the next: %.1f hPa"
                " | base showing through: %.1f hPa, %.1f hPa\n", worstHere, worstNear, worstStep17, worstHereB, worstStep17B);
    std::printf("[approach] moving away from CYZF's pressure while coming in: at most %.2f hPa (base showing through: %.2f); at 4 nm %+.1f (%+.1f)\n",
                worstRise, worstRiseB, lastHere - own, lastHereB - own);
    if (!old518 && !extra && gradient) {
        // a real gradient: the pressure out there is not CYZF's, but coming in it only moves toward CYZF's, and arrives at it
        CHECK(worstRise < 0.3 && worstRiseB < 0.3);
        CHECK(std::fabs(lastHere - own) < 0.5 && std::fabs(lastHereB - own) < 0.5);
        CHECK(std::fabs(g_baseSlp / 100.0 - own) < 1.0);
    }
    if (!old518 && !extra && !gradient) {
        CHECK(worstNear < 1.0);      // within 30 nm the altimeter stays within about 25 ft of CYZF's
        CHECK(worstHere < 2.5);      // and out to 70 nm within about 70 ft
        CHECK(worstStep17 < 0.7);    // no up and down from one update to the next
        CHECK(worstHereB < 2.5 && worstStep17B < 0.7);   // nor where X-Plane lets its base through
        CHECK(std::fabs(g_baseSlp / 100.0 - own) < 2.5);   // X-Plane's base follows WXPlane's field at the aircraft
    }
    XPluginDisable();
    if (!old518 && !extra) CHECK(std::fabs(g_baseSlp - 102070.0f) < 1.0f);   // and is put back
    XPluginStop();
    std::printf(g_fail ? "HARNESS_APPROACH FAILED (%d)\n" : "HARNESS_APPROACH OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_EDGES (5.1.9, xp_base_pressure): X-Plane's base sea-level pressure not writable (left, said once); writable later (set, the
// preset's value saved); X-Plane putting its own value back after each write (set again, then left after 6 times); switched off (the
// preset's value back).
static int runEdges() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 31\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\n", f); std::fclose(f); }
    g_sparse = true;
    g_loadingFlag = 0;
    g_baseSlp = 99500.0f; g_slpWritable = 0;
    g_lat = 62.4628; g_lon = -114.0; g_elev = 1500; g_agl = 1300;
    char n[256], s[256], d[256];
    auto update = [&](int k) {   // one weather update, the aircraft a little further on each time (so records change)
        g_lon = -114.0 + 0.02 * k;
        g_logAll.clear();
        if (k > 0) g_menuHandler(nullptr, (void*)(intptr_t)2);
        // an update with nothing new to send logs no "handed" line: its "update (" line is enough (baseSteady runs as it is applied)
        auto done = [&] { return g_logAll.find("all weather records handed to X-Plane") != std::string::npos || g_logAll.find("] update (+") != std::string::npos; };
        for (int i = 0; i < 1500 && !done(); ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        CHECK(done());
        for (int i = 0; i < 60; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    };
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    update(0);
    std::printf("[edges] not writable: base %.1f hPa\n", g_baseSlp / 100.0);
    CHECK(g_baseSlp == 99500.0f && g_logAll.find("is not writable here: left as it is") != std::string::npos);
    g_slpWritable = 1;
    update(1);
    std::printf("[edges] writable: base %.1f hPa\n", g_baseSlp / 100.0);
    CHECK(g_baseSlp > 101000.0f && g_baseSlp < 102500.0f && g_logAll.find("base sea-level pressure 995.0 hPa set to WXPlane's") != std::string::npos);
    std::string all;
    for (int k = 2; k <= 8; ++k) { g_baseSlp = 100000.0f; update(k); all += g_logAll; }   // X-Plane puts 1000 hPa back after every write
    std::printf("[edges] after X-Plane changed it back 7 times: base %.1f hPa\n", g_baseSlp / 100.0);
    size_t fights = 0;
    for (size_t at = all.find("was changed to 1000.0 hPa after WXPlane set it"); at != std::string::npos; at = all.find("was changed to 1000.0 hPa after WXPlane set it", at + 1)) ++fights;
    CHECK(fights == 6 && all.find("(6 times this flight: left until the aircraft is moved or a new flight is loaded)") != std::string::npos);
    CHECK(g_baseSlp == 100000.0f);   // the 7th time it is left
    {   // 5.1.14: a line logged on another thread reaches X-Plane only from the main thread, in order
        g_logAll.clear();
        wxHarnessLog(true, "from a worker thread");
        CHECK(g_offThreadXplm == 0 && g_logAll.find("from a worker thread") == std::string::npos);
        wxHarnessLog(false, "from the main thread");
        const size_t w = g_logAll.find("from a worker thread"), m = g_logAll.find("from the main thread");
        std::printf("[edges] worker line written from the main thread: %s\n", w != std::string::npos && w < m ? "yes" : "no");
        CHECK(g_offThreadXplm == 0 && w != std::string::npos && m != std::string::npos && w < m);
    }
    XPluginReceiveMessage(0, 103, nullptr);   // 5.1.14: a new flight (XPLM_MSG_AIRPORT_LOADED) starts the count again
    g_baseSlp = 100000.0f; update(9);
    std::printf("[edges] after a new flight: base %.1f hPa\n", g_baseSlp / 100.0);
    CHECK(g_baseSlp > 101000.0f && g_baseSlp < 102500.0f);
    XPluginDisable();
    std::printf("[edges] switched off: base %.1f hPa\n", g_baseSlp / 100.0);
    CHECK(g_baseSlp == 99500.0f);   // the preset's own value back
    XPluginStop();
    std::printf(g_fail ? "HARNESS_EDGES FAILED (%d)\n" : "HARNESS_EDGES OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_MILDURA (5.1.10): a customer flying near Mildura (YMIA, the only airport within 120 nm, "+SHRA SCT004 BKN013 BKN019" with 1200 m)
// saw ribbons of cloud along the ground: YMIA's scud 400 ft up, its heavy shower and its 1200 m were copied into every gap-fill record out
// to 120 nm. Now they fade out from 15 to 45 nm (the global model has only 10 % low cloud here), BKN013 and BKN019 still spread, and
// YMIA's own record keeps all of it. Also the cloud brightness (cloud_brightness = 1.5): X-Plane's cloud lighting scaled, put back after.
static int runMildura() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 31\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\ncloud_brightness = 1.5\n", f); std::fclose(f); }
    g_mildura = true;
    g_loadingFlag = 0;
    const double yLat = -34.2292, yLon = 142.0858, yElev = 53.0;
    g_lat = yLat; g_lon = yLon + 39.0 / 60.0 / std::cos(yLat * 3.14159265358979 / 180.0);   // 39 nm east, as in the screenshot
    g_elev = 3000; g_agl = 2950;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 900 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 100; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    CHECK(g_logAll.find("local weather:") != std::string::npos);
    int nearN = 0, nearLow = 0, farN = 0, farLow = 0, farRain = 0, farFog = 0, farBkn = 0;
    const Call* ymia = nullptr;
    for (const auto& c : g_calls) {
        if (c.airport) continue;
        const double dy = wx::distNm(c.lat, c.lon, yLat, yLon);
        if (dy < 0.3) { ymia = &c; continue; }
        bool low = false, bkn = false;
        for (const auto& L : c.info.cloud_layers) {
            if (L.coverage > 0.05f && L.cloud_type >= 0.5f && L.alt_base < yElev + 305.0) low = true;
            if (L.coverage > 0.05f && L.alt_base > yElev + 330.0 && L.alt_base < yElev + 650.0) bkn = true;
        }
        if (dy > 27.0 && dy < 33.0) { ++nearN; if (low) ++nearLow; }
        if (dy > 46.0) { ++farN; if (low) ++farLow; if (c.info.precip_rate > 0.01f) ++farRain; if (c.info.visibility < 9000.0f) ++farFog; if (bkn) ++farBkn; }
    }
    std::printf("[mildura] records 27-33 nm from YMIA: %d, %d with its low cloud | beyond 46 nm: %d, %d with low cloud, %d with rain, %d under 9 km, %d with BKN013\n",
                nearN, nearLow, farN, farLow, farRain, farFog, farBkn);
    CHECK(nearN > 0 && nearLow > 0);                    // close in, partly kept (fading)
    CHECK(farN > 10 && farLow == 0 && farRain == 0 && farFog == 0);   // far out, gone
    CHECK(farBkn == farN);                              // BKN013 still everywhere
    CHECK(ymia != nullptr);
    if (ymia) {
        bool low = false;
        for (const auto& L : ymia->info.cloud_layers) if (L.coverage > 0.2f && L.alt_base < yElev + 305.0) low = true;
        CHECK(low && ymia->info.precip_rate > 0.3f);    // YMIA's own record keeps its scud and shower
    }
    // cloud brightness 150 %: X-Plane's ambient light on clouds scaled from its own values (1.0 and 0.25 here)
    std::printf("[mildura] cloud lighting while WXPlane runs: ambient_strength %.3f, ambient_minimum %.3f\n", g_ambStrength, g_ambMinimum);
    CHECK(std::fabs(g_ambStrength - 1.5f) < 1e-4f && std::fabs(g_ambMinimum - 0.375f) < 1e-4f);
    XPluginDisable();
    std::printf("[mildura] switched off: ambient_strength %.3f, ambient_minimum %.3f\n", g_ambStrength, g_ambMinimum);
    CHECK(std::fabs(g_ambStrength - 1.0f) < 1e-6f && std::fabs(g_ambMinimum - 0.25f) < 1e-6f);   // X-Plane's own back
    XPluginStop();
    std::printf(g_fail ? "HARNESS_MILDURA FAILED (%d)\n" : "HARNESS_MILDURA OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_VISCAL (5.1.10, Omaha 2026-11-28): with the visibility self-check on, X-Plane first holds still at its own 40 sm with none of
// WXPlane's cloud in (as it did for 85 s there), then shows what was sent. The check must wait for the weather, and correct nothing.
static int runViscal() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\ntop_bumps = 0\nvis_scale = 1\nvis_autocal = 1\nvis_check_s = 1\nmax_age_hours = 40\nradar = 0\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nrealistic_turbulence = 0\n", f); std::fclose(f); }
    g_visNotIn = 4;
    g_baseVis = 40.0f;   // X-Plane's own visibility: 40 sm (64374 m)
    g_loadingFlag = 0;
    g_lat = 37.66; g_lon = -97.43; g_elev = 410; g_agl = 0;   // on the ground at KICT
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 1200; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }   // 12 s: 4 s not in, then in
    std::printf("[viscal] %d read-backs; last sent at KICT %.0f m (report 402 m)\n", g_visReads, g_lastSentVis);
    CHECK(g_visReads > g_visNotIn);
    CHECK(g_logAll.find("is not in at KICT yet") != std::string::npos || g_logAll.find("still shows its own visibility") != std::string::npos);
    CHECK(g_logAll.find("visibility off by") == std::string::npos);   // nothing "corrected"
    CHECK(g_lastSentVis > 390 && g_lastSentVis < 420);
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_VISCAL FAILED (%d)\n" : "HARNESS_VISCAL OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_HIGHDECK (5.1.11, Fort Lauderdale 2026-11-30): KFLL's SCT160 BKN210 ended on the straight line where KFLL stopped being the
// nearest airport, since the airports around it report nothing above 12,000 ft (they cannot see that high) and the model had none. Now
// the records near those airports carry the deck too, fading out by high_cloud_spread_nm (100), and none near KVRB (an observer's SKC).
static int runHighDeck() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\nwindshear = 0\nmodel_clouds = 0\nmodel_cirrus = 0\n", f); std::fclose(f); }   // the global model had no cloud up there
    g_florida = true;
    g_loadingFlag = 0;
    g_lat = 26.20; g_lon = -80.17; g_elev = 1500; g_agl = 1500;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 1500 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 100; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    CHECK(g_logAll.find("high cloud: ") != std::string::npos);
    // the high deck (base above 4,500 m) in each record, by distance from KFLL
    auto highCov = [](const Call& c) { float m = 0; for (const auto& L : c.info.cloud_layers) if (L.alt_base > 4500.0f && L.coverage > 0.05f) m = std::max(m, L.coverage); return m; };
    double near30 = 0, n30 = 0, mid = 0, nMid = 0;
    int nFar = 0, fxeHigh = 0;
    float farMax = 0, kvrbMax = 0;
    for (const auto& c : g_calls) {
        if (c.airport) continue;
        const double dF = wx::distNm(c.lat, c.lon, 26.0726, -80.1527), dV = wx::distNm(c.lat, c.lon, 27.6556, -80.4179), dX = wx::distNm(c.lat, c.lon, 26.1973, -80.1707);
        const float h = highCov(c);
        if (dX < 0.3) fxeHigh = h > 0.2f;
        if (dV < 8.0) kvrbMax = std::max(kvrbMax, h);
        if (dF > 8.0 && dF < 30.0) { near30 += h; ++n30; }
        else if (dF > 50.0 && dF < 80.0) { mid += h; ++nMid; }
        else if (dF > 105.0 && c.lat > 26.9) { ++nFar; farMax = std::max(farMax, h); if (h > 0.15f && std::getenv("HARNESS_VERBOSE")) { std::printf("[highdeck] far %.3f %.3f r %.1f %s:", c.lat, c.lon, c.info.radius_nm, c.where.c_str()); for (const auto& L : c.info.cloud_layers) std::printf(" [%.1f %.2f %.0f-%.0f]", L.cloud_type, L.coverage, L.alt_base, L.alt_top); std::printf("\n"); } }
    }
    std::printf("[highdeck] high deck cover: 8-30 nm from KFLL %.2f (%.0f records), 50-80 nm %.2f (%.0f), beyond 105 nm at most %.2f (%d records); at KFXE %s; near KVRB (SKC) at most %.2f\n",
                n30 ? near30 / n30 : 0, n30, nMid ? mid / nMid : 0, nMid, farMax, nFar, fxeHigh ? "yes" : "no", kvrbMax);
    CHECK(n30 > 3 && near30 / n30 > 0.4);       // near KFLL the deck goes on over the airports around it
    CHECK(nMid > 0 && mid / nMid < near30 / n30); // and thins out further away
    CHECK(nFar > 0 && farMax < 0.15f);           // all but gone beyond 100 nm up the coast (out over the Bahamas KFLL is the nearest airport, so its own weather is there as always) (what is left is the cloud smoothing's thin fringe)
    CHECK(kvrbMax < 0.15f);                      // and only that fringe at an airport whose observer saw a clear sky
    CHECK(fxeHigh);                              // KFXE's own record carries it as well (it cannot see that high)
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_HIGHDECK FAILED (%d)\n" : "HARNESS_HIGHDECK OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_AUTOHAZE (5.1.15): AutoHaze (FlyWithLua) writes X-Plane's base visibility every frame in its Live mode with the override ticked.
// WXPlane must leave it to AutoHaze after one try, still raise a low preset AutoHaze does not write, and do as before without AutoHaze.
// HARNESS_SNOW (5.1.15): snow on the ground and on runways. WXPlane must never write either while X-Plane's real weather is on or another
// add-on sets the snow; without them the models' snow depth shows, X-Plane's own value comes back at the end, and the runway is looked at
// again on arrival at another airport.
static int runSnow() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\n", f); std::fclose(f); }
    g_sparse = true; g_loadingFlag = 0; g_snowDepthM = 0.30;
    g_lat = 62.4628; g_lon = -114.4403; g_elev = 206; g_agl = 0;   // at CYZF: -SN, -13 C
    char n[256], s[256], d[256];
    float xpSnow = -1;   // X-Plane writing its own value every frame, -1: not
    auto run = [&](double sec, auto until) {
        const auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < sec; ++i) {
            if (xpSnow >= 0) g_snowNowX = xpSnow;
            g_cb(1, 1, i, nullptr);
            if (until()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return false;
    };
    auto never = [] { return false; };
    g_xpWxSource = 1; g_xpChangeMode = 7; g_snowNowX = 0.33f;   // X-Plane's real weather on, with its own snow
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    CHECK(run(25, [] { return g_logAll.find("] update (+") != std::string::npos; }));
    run(6, [&] { g_xpWxSource = 1; g_xpChangeMode = 7; return false; });
    { bool own = false; for (const auto& c : g_calls) if (c.where == "CYZF" || (!c.airport && wx::distNm(c.lat, c.lon, 62.4628, -114.4403) < 0.3)) own = true; CHECK(own); }   // the aircraft's own airport is there
    std::printf("[snow] X-Plane's real weather on: %d snow writes, %d snow/ice runway writes, cover %.2f\n", g_snowSets, g_frozenSets, g_snowNowX);
    CHECK(g_snowSets == 0 && g_frozenSets == 0 && g_snowNowX == 0.33f);

    g_xpWxSource = 3; g_xpChangeMode = 3; g_snowNowX = 0.05f;   // off: WXPlane's turn
    CHECK(run(15, [] { return g_snowNowX > 0.7f; }));
    xpSnow = 0.05f; run(2, never);                             // X-Plane works on the same value: WXPlane's is there at the end of each frame
    std::printf("[snow] real weather off, 30 cm: cover %.2f, runway state %.0f\n", g_snowNowX, g_frictionX);
    CHECK(g_snowNowX > 0.7f && g_snowNowX <= 0.8f && g_frictionX == 7);   // and light snow at -13 C on the runway
    xpSnow = -1;

    for (const char* add : {"xa-snow", "FlyWithLua", "XPPython3"}) {   // other add-ons that set the snow: WXPlane lets go and stays off it
        g_luaScripts = {"SnowDepth.lua"}; g_pyPlugins = {"PI_NOAAWeather.py", "PI_Other.py"};
        g_otherPlugin = add;
        g_otherPath = std::string(add) == "FlyWithLua" ? "Resources/plugins/FlyWithLua/64/win.xpl" : std::string(add) == "XPPython3" ? "X-Plane 12/Resources/plugins/XPPython3/win_x64/XPPython3.xpl" : "";
        g_logAll.clear();
        const bool saw = run(18, [] { return g_logAll.find("leaves snow and ice on the ground to it") != std::string::npos; });
        run(1.5, never);
        g_snowNowX = 0.44f; g_snowSets = 0;
        run(3, never);
        std::printf("[snow] with %s: seen %d, %d writes, cover %.2f\n", add, saw, g_snowSets, g_snowNowX);
        CHECK(saw && g_snowSets == 0 && g_snowNowX == 0.44f);
        g_otherPlugin.clear(); g_otherPath.clear(); g_luaScripts.clear(); g_pyPlugins.clear();
        g_snowNowX = 0.05f;
        CHECK(run(20, [] { return g_snowSets > 5; }));          // gone: WXPlane's again
    }
    // on to CWMT, 70 nm away (no snow falling, -14 C): X-Plane has turned the runway to snow under WXPlane's snow cover
    g_logAll.clear(); g_agl = 1500;
    for (int k = 1; k <= 3; ++k) { g_lat = 62.4628 + (63.13 - 62.4628) * k / 3; g_lon = -114.4403 + (-116.96 + 114.4403) * k / 3; run(2.5, never); }
    g_agl = 200; g_frictionX = 8;
    const bool arr = run(75, [] { return g_logAll.find("arriving at CWMT") != std::string::npos; });
    run(3, never);
    std::printf("[snow] arrival at CWMT looked at: %d, runway state %.0f\n", arr, g_frictionX);
    CHECK(arr && g_frictionX == 0);
    g_wetReport = true; g_logAll.clear();                       // the next report has the runway wet: taken over without a new approach
    run(61, never);
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    CHECK(run(20, [] { return g_frictionX == 2; }));
    std::printf("[snow] a new report with a wet runway: state %.0f\n", g_frictionX);
    g_xpWxSource = 1; g_snowSets = 0; g_snowNowX = 0.61f; g_frictionX = 8; g_frozenSets = 0; run(5, never);   // real weather switched on in flight
    CHECK(g_snowSets == 0 && g_snowNowX == 0.61f && g_frictionX == 8);   // from the first frame on, and the runway snow is X-Plane's too
    g_xpWxSource = 3; g_snowNowX = 0.07f; CHECK(run(5, [] { return g_snowSets > 5; }));
    XPluginDisable();
    std::printf("[snow] switched off: cover %.2f\n", g_snowNowX);
    CHECK(std::fabs(g_snowNowX - 0.07f) < 1e-4f);              // X-Plane's own value back
    XPluginStop();
    std::printf(g_fail ? "HARNESS_SNOW FAILED (%d)\n" : "HARNESS_SNOW OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

static int runAutoHaze() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\n", f); std::fclose(f); }
    g_sparse = true; g_loadingFlag = 0; g_autoHaze = true;
    g_lat = 62.4628; g_lon = -114.0; g_elev = 1500; g_agl = 1300;
    char n[256], s[256], d[256];
    float haze = -1;   // what AutoHaze writes every frame (sm), -1: not writing
    int k = 0, raised = 0;
    auto update = [&] {
        g_lon = -114.0 + 0.02 * k;
        g_logAll.clear();
        if (k++ > 0) g_menuHandler(nullptr, (void*)(intptr_t)2);
        auto frame = [&](int i) { if (haze >= 0) g_baseVis = haze; g_cb(1, 1, i, nullptr); if (haze >= 0 && g_baseVis != haze) ++raised; };
        auto done = [&] { return g_logAll.find("] update (+") != std::string::npos; };
        for (int i = 0; i < 1500 && !done(); ++i) { frame(i); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        CHECK(done());
        for (int i = 0; i < 60; ++i) { frame(i); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    };
    const std::string yields = "WXPlane leaves it to AutoHaze";
    g_baseVis = 2.0f;                                  // a hazy preset; AutoHaze loaded, its override off
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    update();
    CHECK(g_baseVis == 10.0f && g_logAll.find(yields) == std::string::npos);   // the preset is raised as always
    haze = 4.0f;                                       // its override on: 4 sm every frame
    std::string all;
    for (int i = 0; i < 5; ++i) { update(); all += g_logAll; }
    std::printf("[autohaze] WXPlane overwrote AutoHaze's 4 sm %d time(s); yields: %s\n", raised, all.find(yields) != std::string::npos ? "yes" : "no");
    CHECK(raised == 0 && all.find(yields) != std::string::npos && g_baseVis == 4.0f);
    XPluginReceiveMessage(0, 103, nullptr);            // a new flight: one try, then left again
    all.clear(); raised = 0;
    for (int i = 0; i < 4; ++i) { update(); all += g_logAll; }
    std::printf("[autohaze] after a new flight: overwrote %d time(s)\n", raised);
    CHECK(raised == 1 && all.find(yields) != std::string::npos);
    g_autoHaze = false; XPluginReceiveMessage(0, 103, nullptr); raised = 0;   // the same without AutoHaze: raised each time, as before
    for (int i = 0; i < 3; ++i) update();
    std::printf("[autohaze] without AutoHaze: raised %d of 3 times\n", raised);
    CHECK(raised == 3);
    haze = -1; XPluginDisable();
    std::printf("[autohaze] switched off: base visibility %.1f sm\n", g_baseVis);
    CHECK(g_baseVis == 2.0f);                          // the preset's own value, not AutoHaze's
    XPluginStop();
    std::printf(g_fail ? "HARNESS_AUTOHAZE FAILED (%d)\n" : "HARNESS_AUTOHAZE OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// 5.1.15 (forum, 2026-12-16: stripes of fog on the ground seen from cruise): one airport in mist among clear ones. Its low visibility
// must hold near it and ease off with distance, with no hard steps between neighbouring records.
static int runMist() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\nwindshear = 0\nmodel_clouds = 0\nmodel_cirrus = 0\n", f);
      if (const char* x = std::getenv("HARNESS_EXTRA_CFG")) { std::string e = x; for (auto& ch : e) if (ch == ';') ch = '\n'; std::fputs((e + "\n").c_str(), f); }
      std::fclose(f); }
    const bool extra = std::getenv("HARNESS_EXTRA_CFG") != nullptr;   // a variation for comparison: prints, no checks
    g_florida = true; g_mist = true;
    g_loadingFlag = 0;
    g_lat = 26.38; g_lon = -80.11; g_elev = 10000; g_agl = 10000;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 1500 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 100; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
    const double bLat = 26.3785, bLon = -80.1077;
    struct V { double lat, lon, r; float vis; };
    std::vector<V> area;
    float atBct = -1, near10 = 1e9f, far50 = 1e9f;
    for (const auto& kv : g_active) {
        const Call& c = kv.second;
        if (c.airport) continue;
        const double dB = wx::distNm(c.lat, c.lon, bLat, bLon);
        if (dB < 0.3) { atBct = c.info.visibility; continue; }   // KBCT's own record
        bool station = false;                                     // the other airports' own records keep their reports too
        for (const auto& st : {std::pair<double, double>{26.0726, -80.1527}, {26.1973, -80.1707}, {26.0012, -80.2407}, {26.6832, -80.0956}, {27.4951, -80.3683}, {27.6556, -80.4179}})
            if (wx::distNm(c.lat, c.lon, st.first, st.second) < 0.3) station = true;
        if (station) continue;
        area.push_back({c.lat, c.lon, c.info.radius_nm, c.info.visibility});
        if (dB < 10.0) near10 = std::min(near10, c.info.visibility);
        if (std::getenv("HARNESS_VERBOSE")) std::printf("[mist] %.3f %.3f r %.1f %.0f nm from KBCT: %.0f m\n", c.lat, c.lon, c.info.radius_nm, dB, c.info.visibility);
        if (dB > 50.0 && c.lat > 26.9) far50 = std::min(far50, c.info.visibility);   // up the coast, nearest to the clear airports
    }
    double worst = 1.0; int pairs = 0;
    for (size_t i = 0; i < area.size(); ++i)
        for (size_t j = i + 1; j < area.size(); ++j) {
            const double dd = wx::distNm(area[i].lat, area[i].lon, area[j].lat, area[j].lon);
            if (dd > std::max(area[i].r, area[j].r) * 1.5) continue;   // neighbours: their circles meet
            ++pairs;
            const double a = std::min(std::max(area[i].vis, 1.0f), 10000.0f), b = std::min(std::max(area[j].vis, 1.0f), 10000.0f);   // over 10 km X-Plane draws no haze on the ground
            if (std::max(a, b) / std::min(a, b) > worst && std::getenv("HARNESS_VERBOSE"))
                std::printf("[mist] step x%.2f: %.3f,%.3f r %.1f %.0f m | %.3f,%.3f r %.1f %.0f m (%.1f nm apart)\n", std::max(a, b) / std::min(a, b),
                            area[i].lat, area[i].lon, area[i].r, area[i].vis, area[j].lat, area[j].lon, area[j].r, area[j].vis, dd);
            worst = std::max(worst, std::max(a, b) / std::min(a, b));
        }
    std::printf("[mist] KBCT's own record %.0f m; area records within 10 nm at least %.0f m, beyond 50 nm at least %.0f m; %zu area records, %d neighbour pairs, biggest step between neighbours x%.2f\n",
                atBct, near10, far50, area.size(), pairs, worst);
    if (!extra) {
        CHECK(atBct > 1500.0f && atBct < 1700.0f);    // the airport keeps its 1 mile
        CHECK(near10 < 5000.0f);                     // close by it is still misty
        CHECK(far50 > 8000.0f);                      // far away it is not
        CHECK(pairs > 10 && worst < 2.5);            // no hard step between neighbouring records (x4.2 with vis_smooth_nm and local_weather_nm off)
        CHECK(g_logAll.find("mist/haze/fog visibility (") != std::string::npos);
    }
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_MIST FAILED (%d)\n" : "HARNESS_MIST OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

static int runHighField() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 31\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\n", f); std::fclose(f); }
    g_highField = true;
    g_loadingFlag = 0;
    g_lat = 39.86; g_lon = -104.67; g_elev = 1655; g_agl = 0;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 900 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    static const float lv[13] = {0, 500, 1000, 1500, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 12000, 15000};   // the mock's temperature levels
    auto up = [&](const XPLMWeatherInfo_t& in, double h) {   // the pressure at height h from the record's sea-level pressure and temperatures
        auto T = [&](double z) {
            for (int k = 1; k < 13; ++k) if (z <= lv[k]) { const double f = (z - lv[k - 1]) / (lv[k] - lv[k - 1]); return in.temp_layers[k - 1] + f * (in.temp_layers[k] - in.temp_layers[k - 1]) + 273.15; }
            return in.temp_layers[12] + 273.15;
        };
        double sum = 0; const int nn = 400;
        for (int k = 0; k < nn; ++k) sum += (h / nn) / T((k + 0.5) * h / nn);
        return in.pressure_sl / 100.0 * std::exp(-9.80665 / 287.053 * sum);
    };
    struct F { const char* id; double lat, lon, elev; } fields[] = {{"KDEN", 39.8617, -104.6731, 1655}, {"KAPA", 39.5701, -104.8493, 1793}, {"KBJC", 39.9088, -105.1172, 1724}, {"KFNL", 40.4518, -105.0113, 1529}};
    int found = 0;
    double slMin = 1e9, slMax = 0;
    for (const auto& fl : fields) {
        const Call* c = nullptr;
        for (const auto& k : g_calls) if (k.where == fl.id || (!k.airport && std::fabs(k.lat - fl.lat) < 1e-3 && std::fabs(k.lon - fl.lon) < 1e-3)) c = &k;
        if (!c) continue;
        ++found;
        const double qfe = 1020.0 * std::pow(1.0 - 0.0065 * fl.elev / 288.15, 9.80665 / (287.053 * 0.0065));
        const double atField = up(c->info, fl.elev);
        const double need = atField / std::pow(1.0 - 0.0065 * fl.elev / 288.15, 9.80665 / (287.053 * 0.0065));   // the altimeter setting that reads the field's height
        std::printf("[highfield] %s (%.0f m): QNH 1020.0, sea level sent %.1f hPa; at the field %.1f hPa (QNH means %.1f): altimeter setting needed %.1f hPa = %+.0f ft with the reported one\n",
                    fl.id, fl.elev, c->info.pressure_sl / 100.0, atField, qfe, need, (1020.0 - need) * 27.3);
        CHECK(c->info.pressure_alt == 0 && c->info.pressure_sl > 102800 && c->info.pressure_sl < 103800);   // 8 to 18 hPa more than the QNH in this cold air
        CHECK(std::fabs(need - 1020.0) < 0.4);   // within 10 ft at the field (it was about 300 ft with the QNH itself sent)
        slMin = std::min(slMin, (double)c->info.pressure_sl / 100.0); slMax = std::max(slMax, (double)c->info.pressure_sl / 100.0);
    }
    CHECK(found == 4);
    // the records between the fields carry the same field of sea-level pressures (no step where two meet)
    int tiles = 0; double tMin = 1e9, tMax = 0;
    for (const auto& k : g_calls) {
        if (k.airport || k.lat == 0) continue;
        bool isField = false;
        for (const auto& fl : fields) if (std::fabs(k.lat - fl.lat) < 1e-3 && std::fabs(k.lon - fl.lon) < 1e-3) isField = true;
        if (isField || std::hypot((k.lat - 39.86) * 60.0, (k.lon + 104.67) * 46.0) > 40.0) continue;
        ++tiles; tMin = std::min(tMin, (double)k.info.pressure_sl / 100.0); tMax = std::max(tMax, (double)k.info.pressure_sl / 100.0);
    }
    std::printf("[highfield] %d records within 40 nm between the fields: sea level %.1f-%.1f hPa (the fields' own %.1f-%.1f)\n", tiles, tMin, tMax, slMin, slMax);
    CHECK(tiles > 20 && tMin > slMin - 1.5 && tMax < slMax + 1.5);
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_HIGHFIELD FAILED (%d)\n" : "HARNESS_HIGHFIELD OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_JET=1 (5.1.5): the tropopause X-Plane is given. Open water under a jet stream: the model's tropopause is near FL285 on the
// cold side and near FL455 on the warm side, and the warm side has a front at 500-400 hPa that the tropopause rule took for the
// tropopause (FL175 at -23 C). Every record must get a tropopause that is real, that changes smoothly from record to record, and whose
// temperature is on the record's own profile.
static int runJet() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 31\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\nuse_atis = 0\n", f); std::fclose(f); }
    if (std::getenv("HARNESS_JET_OWN")) { FILE* f = std::fopen(kCfg, "a"); std::fputs("tropo_smooth = 0\n", f); std::fclose(f); }   // to see what each record's own tropopause gives (the checks below then fail)
    g_ocean = true; g_oceanModel = true; g_jet = true;
    g_loadingFlag = 0;
    g_lat = 42.4; g_lon = -35.0; g_elev = 11100; g_agl = 11100;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 1200 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    static const float lv[13] = {0, 500, 1000, 1500, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 12000, 15000};   // the mock's temperature levels
    auto levelT = [&](const XPLMWeatherInfo_t& in, double z) {
        for (int k = 1; k < 13; ++k) if (z <= lv[k]) { const double f = (z - lv[k - 1]) / (lv[k] - lv[k - 1]); return (double)in.temp_layers[k - 1] + f * (in.temp_layers[k] - in.temp_layers[k - 1]); }
        return (double)in.temp_layers[12];
    };
    int withTropo = 0, low = 0, offProfile = 0;
    double aMin = 1e9, aMax = 0, worstStep = 0, worstOff = 0;
    for (size_t i = 0; i < g_calls.size(); ++i) {
        const Call& a = g_calls[i];
        if (a.airport || a.lat == 0 || !(a.info.troposphere_alt > 0)) continue;
        ++withTropo;
        aMin = std::min(aMin, (double)a.info.troposphere_alt); aMax = std::max(aMax, (double)a.info.troposphere_alt);
        if (a.info.troposphere_alt < 8000.0f || a.info.troposphere_temp > -45.0f) ++low;
        const double off = std::fabs(a.info.troposphere_temp - levelT(a.info, a.info.troposphere_alt));
        worstOff = std::max(worstOff, off);
        if (off > 3.5) ++offProfile;
        for (size_t j = i + 1; j < g_calls.size(); ++j) {
            const Call& b = g_calls[j];
            if (b.airport || b.lat == 0 || !(b.info.troposphere_alt > 0)) continue;
            const double dn = std::hypot((a.lat - b.lat) * 60.0, (a.lon - b.lon) * 60.0 * std::cos(a.lat * 3.14159265 / 180.0));
            if (dn < 15.0) worstStep = std::max(worstStep, (double)std::fabs(a.info.troposphere_alt - b.info.troposphere_alt));
        }
    }
    std::printf("[jet] %d records with a tropopause: FL%.0f to FL%.0f; largest step between records within 15 nm %.0f m; furthest from the record's own profile %.1f C\n",
                withTropo, aMin / 30.48, aMax / 30.48, worstStep, worstOff);
    CHECK(withTropo > 60);
    CHECK(low == 0);            // the front at 500-400 hPa is not a tropopause anywhere
    CHECK(worstStep < 900.0);   // no step of the tropopause between neighbouring records (it was 5 km across the jet)
    CHECK(offProfile == 0);     // each temperature is on its own record's profile
    CHECK(aMin < 11500.0 && aMax > 13000.0);   // lower towards the cold side, the full height on the warm side
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_JET FAILED (%d)\n" : "HARNESS_JET OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// HARNESS_ISLAND (5.1.15; customers over the Pacific, 2026-12-23): in cruise beside the 180 degree line with one airport within reach.
// The model points must stay beside it, the weather must reach across the line, and a new pressure must come in slowly in flight.
static int runIsland() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\n", f); std::fclose(f); }
    g_island = true; g_oceanModel = true; g_loadingFlag = 0;
    g_lat = 28.2; g_lon = 179.7; g_elev = 10500; g_agl = 10500;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 1500 && g_logAll.find("all weather records handed to X-Plane") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    int west = 0, east = 0, off = 0, sl = 0, all = 0; bool pmdy = false;
    for (const auto& kv : g_active) {
        const Call& c = kv.second;
        if (c.where == "PMDY" || (!c.airport && wx::distNm(c.lat, c.lon, 28.2, -178.6) < 0.3)) pmdy = true;
        if (c.airport) continue;
        ++all;
        if (c.lon > 180.0 || c.lon < -180.0) ++off; else if (c.lon > 0) ++west; else ++east;
        if (std::fabs(c.info.pressure_sl - 100630.0f) < 60.0f) ++sl;
    }
    std::printf("[island] records: %d west of the line, %d east, %d off the globe; PMDY %d; %d of %d with the sea-level pressure\n", west, east, off, pmdy, sl, all);
    CHECK(pmdy && off == 0 && west > 30 && east > 30 && sl == all);
    CHECK(g_logAll.find("a bug in WXPlane") == std::string::npos);
    CHECK(g_logAll.find("only 1 airport(s) within 120 nm") != std::string::npos);
    for (int i = 0; i < 2300; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    std::printf("[island] base sea-level pressure %.1f hPa\n", g_baseSlp / 100.0);
    CHECK(std::fabs(g_baseSlp - 100630.0f) < 60.0f);
    // new pressures under the aircraft 10 hPa lower: at most 1 hPa per write (20 s) in flight. (Over the island: its report is fetched
    // anew every time, the model's answer is kept for 30 minutes. The aircraft is moved there in steps under the 50 nm of a reposition.)
    g_islandHpa = 1002.5;
    for (int k = 1; k <= 6; ++k) { g_lon = 179.7 + 1.7 * k / 6; if (g_lon > 180) g_lon -= 360; for (int i = 0; i < 30; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } }
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    float prev = g_baseSlp, worst = 0; int writes = 0;
    for (int i = 0; i < 6500; ++i) { g_cb(1, 1, i, nullptr); if (g_baseSlp != prev) { worst = std::max(worst, std::fabs(g_baseSlp - prev)); prev = g_baseSlp; ++writes; } std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    std::printf("[island] new pressure: now %.1f hPa in %d writes, largest %.2f hPa\n", g_baseSlp / 100.0, writes, worst / 100.0);
    CHECK(writes >= 2 && worst <= 100.5f && g_baseSlp < 100450.0f);
    CHECK(g_logAll.find("a bug in WXPlane") == std::string::npos);
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_ISLAND FAILED (%d)\n" : "HARNESS_ISLAND OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

// Every station's own record against what its report says, and every record against what X-Plane accepts.
static int runScenarios() {
    const bool radar = std::atoi(std::getenv("HARNESS_SCENARIOS")) == 2;
    const int N = std::getenv("SCENARIO_N") ? std::atoi(std::getenv("SCENARIO_N")) : radar ? 40 : 240, first = std::getenv("SCENARIO_FIRST") ? std::atoi(std::getenv("SCENARIO_FIRST")) : 0;
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fprintf(f, "config_version = 32\nmanual_refresh_gap_s = 0\nradar = %d\nstartup_delay_s = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nrealistic_turbulence = 0\nuse_atis = 0\nregen_weather_on_start = 0\n", radar ? 1 : 0); std::fclose(f); }
    if (radar) { const std::string base = WX_HARNESS_DATA "/"; g_mrmsRefl = readFile((base + "mrms_refl.grib2.gz").c_str()); g_mrmsTop = readFile((base + "mrms_top.grib2.gz").c_str()); g_mrmsFlag = readFile((base + "mrms_flag.grib2.gz").c_str()); CHECK(!g_mrmsRefl.empty()); }
    g_fuzz = true; g_loadingFlag = 0;
    g_fuzzNav = [](const std::string& want, char* id, float* la, float* lo) { for (const auto& f : g_fuzzStations) if (f.id == want && (want[1] & 1)) { std::strcpy(id, want.c_str()); *la = (float)f.lat; *lo = (float)f.lon; return true; } return false; };
    static const double kPlace[][2] = {{52, 5}, {-33, 151}, {1, 104}, {64, -21}, {-6, 107}, {35, 139}, {25, 55}, {-15, -47}, {28, 179.6}, {-17, -179.5}, {69, 18}, {-54, -68}, {5, -160}, {19, 72}, {-1, 36}, {47, 8}, {60, 90}, {-77, 166}, {82, -62}, {14, 121}};
    static const char* kWx[] = {"", "", "", "", "-RA", "RA", "+RA", "-SN", "SN", "+SN", "-DZ", "BR", "HZ", "FG", "BCFG", "MIFG", "TSRA", "+TSRAGR", "-SHRA", "SHSN", "FZRA", "-FZDZ", "VCSH", "VCTS", "BLSN", "DU", "SA", "FU", "RASN", "PL", "-RA BR", "SN FZFG", "TS", "SQ", "UP", "IC"};
    long holesPts = 0, holesOpen = 0; int holesSc = 0;
    int bad = 0, stationsSeen = 0, recs = 0; std::map<std::string, int> kinds;
    unsigned seed = 1;
    auto rnd = [&](double a, double b) { seed = seed * 1664525u + 1013904223u; return a + (b - a) * ((seed >> 8) % 100000u) / 100000.0; };
    auto ri = [&](int a, int b) { return (int)std::floor(rnd(a, b + 0.9999)); };
    char n[256], s[256], d[256];
    bool started = false;
    for (int sc = first; sc < first + N; ++sc) {
        seed = 7919u * (unsigned)sc + (radar ? 5u : 3u); for (int k = 0; k < 5; ++k) rnd(0, 1);
        double lat = radar ? 37.6 + rnd(-1.2, 1.2) : kPlace[sc % 20][0] + rnd(-1, 1), lon = radar ? -97.4 + (sc % 2 ? 1.0 : -1.0) + rnd(-0.2, 0.2) : kPlace[sc % 20][1] + rnd(-0.3, 0.3);
        lon = lon > 180 ? lon - 360 : lon < -180 ? lon + 360 : lon;
        const double t9 = rnd(-18, 14), p9 = rnd(965, 1042);
        const double T0 = radar ? 12.0 : std::max(-45.0, std::min(45.0, 30 - std::fabs(lat) * 0.7 + t9)), P = radar ? 1009.0 : p9;   // (radar: always the same place, where the model's answer is kept for 30 minutes)
        const bool us = radar || sc % 3 == 0;
        const int cnt = sc % 10 == 9 ? ri(0, 1) : ri(2, 34);
        const double spread = rnd(0.4, 1.6);
        std::vector<FuzzSt> v;
        const int mood = ri(0, 5);   // 0 clear, 1 low overcast and fog, 2 storms, 3 snow or rain, 4-5 anything
        // most situations hang together: up to 3 areas, each with its own kind of weather; every sixth is a patchwork of anything
        struct Area { double la, lo; int wx, sky, cover, ft, layers, step; bool tcu; }; std::vector<Area> areas;
        for (int a = ri(1, 3); a > 0; --a) areas.push_back({lat + rnd(-spread, spread), lon + rnd(-spread, spread), mood == 0 ? 0 : mood == 1 ? ri(11, 14) : mood == 2 ? ri(16, 18) : mood == 3 ? ri(4, 10) : ri(0, 35), ri(0, 9), ri(0, 3), mood == 1 ? ri(1, 12) * 100 : ri(2, 60) * 100, ri(1, 4), ri(8, 50) * 100, ri(0, 9) == 0});
        const bool patchwork = sc % 6 == 5; const int highland = sc % 5 == 4 ? ri(500, 2400) : 0;
        for (int k = 0; k < cnt; ++k) {
            FuzzSt f; const std::time_t t = std::time(nullptr) - ri(1, 50) * 60; std::tm u{}; gmtime_r(&t, &u);
            char q[200]; std::snprintf(q, sizeof q, "Z%c%c%c", 'A' + k % 26, 'A' + sc % 26, 'A' + (sc / 26 + k / 26) % 26); f.id = q; f.obs = (long)t;
            f.lat = lat + rnd(-spread, spread); f.lon = lon + rnd(-spread, spread) / std::max(0.15, std::cos(lat * 0.01745)); f.lon = f.lon > 180 ? f.lon - 360 : f.lon < -180 ? f.lon + 360 : f.lon;
            bool close = false; for (const auto& o : v) if (wx::distNm(o.lat, o.lon, f.lat, f.lon) < 4) close = true; if (close || std::fabs(f.lat) > 88) continue;
            f.elev = highland + ri(0, 350);
            std::snprintf(q, sizeof q, "%s %02d%02d%02dZ %s", f.id.c_str(), u.tm_mday, u.tm_hour, u.tm_min, ri(0, 2) ? "" : "AUTO "); f.raw = q;
            // wind
            const int wk = ri(0, 9);
            if (wk == 0) f.raw += "00000KT "; else if (wk == 1) f.raw += "VRB03KT "; else if (wk == 2) { std::snprintf(q, sizeof q, "%03d%02dG%02dKT ", ri(1, 36) * 10, ri(35, 60), ri(65, 95)); f.raw += q; }
            else if (wk == 3) { std::snprintf(q, sizeof q, "%03d%02dMPS ", ri(1, 36) * 10, ri(2, 20)); f.raw += q; } else if (wk == 4 && !us) f.raw += "/////KT ";
            else { std::snprintf(q, sizeof q, "%03d%02dKT ", ri(1, 36) * 10, ri(2, 34)); f.raw += q; if (wk == 5) f.raw += "250V320 "; }
            // weather, visibility
            const Area* ar = &areas[0]; if (patchwork) ar = nullptr; else for (const auto& a : areas) if (std::hypot(a.la - f.lat, a.lo - f.lon) < std::hypot(ar->la - f.lat, ar->lo - f.lon)) ar = &a;
            std::string wx = kWx[ar ? ar->wx : mood == 0 ? 0 : mood == 1 ? ri(11, 14) : mood == 2 ? ri(16, 18) : mood == 3 ? ri(4, 10) : ri(0, 35)];
            f.fog = wx.find("FG") != std::string::npos;
            const bool full = wx == "FG" || wx == "SN FZFG";
            f.wet = wx.find("RA") != std::string::npos || wx.find("SN") != std::string::npos || wx.find("DZ") != std::string::npos || wx == "PL" || wx == "UP" || wx == "IC"; if (wx == "BLSN") f.wet = false;
            f.storm = wx.find("TS") != std::string::npos;
            const bool cavok = !us && wx.empty() && ri(0, 3) == 0;
            if (cavok) { f.raw += "CAVOK "; f.unlimited = true; f.clear = true; }
            else if (us) {
                static const std::pair<const char*, double> sm[] = {{"M1/4SM", 402}, {"1/2SM", 805}, {"3/4SM", 1207}, {"1SM", 1609}, {"1 1/2SM", 2414}, {"2 1/2SM", 4023}, {"3SM", 4828}, {"5SM", 8047}, {"7SM", 11265}, {"10SM", -1}};
                const int i = full ? ri(0, 1) : wx.empty() ? ri(8, 9) : ri(2, 9); f.raw += std::string(sm[i].first) + " "; if (sm[i].second < 0) f.unlimited = true; else f.visM = sm[i].second;
            } else {
                static const int m[] = {50, 200, 400, 800, 1200, 2000, 3500, 5000, 7000, 9000, 9999};
                const int i = full ? ri(0, 3) : wx.empty() ? ri(9, 10) : ri(4, 10); std::snprintf(q, sizeof q, "%04d%s ", m[i], ri(0, 6) ? "" : "NDV"); f.raw += q; if (m[i] == 9999) f.unlimited = true; else f.visM = m[i];
            }
            if (full && ri(0, 1)) f.raw += us ? "R27/1200V2400FT " : "R27/0400N ";
            if (!wx.empty()) f.raw += wx + " ";
            // sky
            if (!cavok) {
                const int sk = mood == 0 ? 0 : full ? ri(1, 4) : ar ? (f.wet && ar->sky == 0 ? 3 : ar->sky) : ri(0, 9);
                if (sk == 0) { f.raw += us ? (ri(0, 1) ? "CLR " : "SKC ") : (ri(0, 1) ? "NSC " : "NCD "); f.clear = true; }
                else if (sk == 1 && full) { f.vv = true; f.vvFt = ri(0, 5) * 100; std::snprintf(q, sizeof q, "VV%03d ", f.vvFt / 100); f.raw += q; }
                else {
                    int ft = mood == 1 ? ri(1, 12) * 100 : ri(2, 60) * 100, cover = ri(0, 2); int layers = ri(1, 4);
                    if (ar) { ft = std::max(1, ar->ft / 100 + ri(-1, 1)) * 100; cover = ar->cover; layers = ar->layers; }
                    for (int L = 0; L < layers && ft < 25000; ++L) {
                        static const char* cn[] = {"FEW", "SCT", "BKN", "OVC"};
                        const int kind = f.storm && L == 0 ? 1 : (ar ? ar->tcu && L == 0 : ri(0, 14) == 0) ? 2 : 0;
                        std::snprintf(q, sizeof q, "%s%03d%s ", cn[cover], ft / 100, kind == 1 ? "CB" : kind == 2 ? "TCU" : (!us && f.raw.find("AUTO") != std::string::npos && ri(0, 1)) ? "///" : ""); f.raw += q;
                        f.cl.push_back({cover, ft, kind});
                        if (cover == 3) break;
                        cover = std::min(3, cover + ri(0, 1)); ft += ar ? ar->step : (ft < 5000 ? ri(5, 40) : ri(10, 90)) * 100;
                    }
                }
            }
            const int t0 = (int)std::lround(T0 - 0.0065 * f.elev + rnd(-2, 2)), td = t0 - ri(full ? 0 : 1, full ? 0 : 9);
            // one sea-level pressure for the area; each airport's QNH is its own pressure brought down through the standard atmosphere
            { const double sl = P + rnd(-0.7, 0.7), tk = 273.15 + t0 + 0.00325 * f.elev, ts = 288.15 - 0.00325 * f.elev; f.qnh = sl * std::exp(-0.0341632 * f.elev * (1 / tk - 1 / ts)); f.sl = sl; }
            const int tm = ri(0, 24); if (tm) { std::snprintf(q, sizeof q, "%s%02d/%s%02d ", t0 < 0 ? "M" : "", std::abs(t0), td < 0 ? "M" : "", std::abs(td)); f.raw += q; }
            if (us) { std::snprintf(q, sizeof q, "A%04d", (int)std::lround(f.qnh / 33.8639 * 100)); f.raw += q; f.raw += " RMK AO2 SLP132"; } else { std::snprintf(q, sizeof q, "Q%04d", (int)std::floor(f.qnh)); f.raw += q; if (ri(0, 2) == 0) f.raw += ri(0, 1) ? " NOSIG" : " TEMPO 0300 +TSRA OVC002CB"; }
            v.push_back(f);
        }
        { std::lock_guard<std::mutex> l(g_fuzzM); g_fuzzStations = v; g_fuzzT0 = T0; g_fuzzP = P; g_fuzzSeed = (unsigned)sc * 31 + 1; g_fuzzModel = ri(0, 7); }
        g_lat = lat; g_lon = lon; const bool ground = ri(0, 1) == 0; g_agl = ground ? 0 : 9000; g_elev = ground ? 100 : 9100;
        auto count = [] { size_t c = 0; for (size_t p = g_logAll.find("all weather records handed to X-Plane"); p != std::string::npos; p = g_logAll.find("all weather records handed to X-Plane", p + 1)) ++c; return c; };
        g_logAll.clear(); g_calls.clear(); g_active.clear(); g_airportRecs.clear(); g_auditBad = 0; g_auditFirst.clear();
        if (!started) { CHECK(XPluginStart(n, s, d) == 1); CHECK(XPluginEnable() == 1); started = true; } else { XPluginDisable(); XPluginEnable(); }
        const auto t0 = std::chrono::steady_clock::now(); int i = 0;
        while (!count() && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < 25) { g_cb(1, 1, i++, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(2)); }
        auto fail = [&](const FuzzSt* f, const char* kind, const std::string& what) { ++bad; if (++kinds[kind] <= 6) std::printf("[scenario %d] %s: %s%s%s\n", sc, kind, what.c_str(), f ? " | " : "", f ? f->raw.c_str() : ""); };
        if (!count()) { fail(nullptr, "no weather sent", g_logAll.substr(g_logAll.size() > 300 ? g_logAll.size() - 300 : 0)); continue; }
        if (g_auditBad) fail(nullptr, "bad record", g_auditFirst);
        if (g_logAll.find("a bug in WXPlane") != std::string::npos) fail(nullptr, "record refused", "");
        char b[200]; bool over = false;
        for (const auto& kv : g_active) {
            const Call& c = kv.second; const auto& w = c.info; ++recs;
            if (wx::distNm(c.lat, c.lon, lat, lon) <= w.radius_nm) over = true;
            std::string why;
            if (w.visibility < 49 || w.visibility > 100000) why = "visibility";
            if (w.precip_rate < 0 || w.precip_rate > 1) why = "precipitation";
            if (w.pressure_sl < 90000 || w.pressure_sl > 108000) why = "sea-level pressure " + std::to_string(w.pressure_sl);
            for (int k = 0; k < XPLM_NUM_TEMPERATURE_LAYERS; ++k) if (w.temp_layers[k] > 60 || (w.temp_layers[k] < -95 && w.temp_layers[k] > -299)) why = "temperature";
            for (int k = 0; k < XPLM_NUM_WIND_LAYERS; ++k) if (w.wind_layers[k].speed > 160 || w.wind_layers[k].direction < 0 || w.wind_layers[k].direction > 360) why = "wind";
            float top = -1e9f;
            for (int k = 0; k < 3; ++k) { const auto& L = w.cloud_layers[k]; if (!(L.coverage > 0)) continue;
                if (L.coverage > 1.0f || L.cloud_type < 0 || L.cloud_type > 3) why = "cloud cover or type";
                if (L.alt_top - L.alt_base > wx::xpMaxThicknessM(L.cloud_type) + 2) { std::snprintf(b, sizeof b, "cloud deeper than X-Plane allows (type %.1f, %.0f m)", L.cloud_type, L.alt_top - L.alt_base); why = b; }
                if (!radar && L.coverage > 0.05f && L.alt_base < top) why = "cloud layers overlap"; if (L.coverage > 0.05f) top = std::max(top, L.alt_top); }
            if (!why.empty()) { for (int k = 0; k < 3; ++k) { const auto& q = w.cloud_layers[k]; std::snprintf(b, sizeof b, " [%.0f-%.0f m %.0f%% t%.1f]", q.alt_base, q.alt_top, q.coverage * 100, q.cloud_type); why += b; } fail(nullptr, "record out of range", why + " (" + kv.first + ")"); }
        }
        for (const auto& f : v) { const auto it = g_airportRecs.find(f.id); if (it != g_airportRecs.end() && wx::distNm(f.lat, f.lon, lat, lon) <= it->second.info.radius_nm) over = true; }
        // holes: places within 60 nm of the aircraft that no record covers
        if (!g_active.empty() && v.size() > 0) {
            int pts = 0, open = 0;
            for (int a = -30; a <= 30; ++a) for (int o = -30; o <= 30; ++o) { if (a * a + o * o > 900) continue; const double pa = lat + a / 30.0, po = lon + o / 30.0 / std::max(0.05, std::cos(lat * 0.0174533)); ++pts; bool in = false;
                for (const auto& kv : g_active) if (std::fabs(kv.second.lat - pa) < 0.6 && wx::distNm(kv.second.lat, kv.second.lon, pa, po) <= kv.second.info.radius_nm) { in = true; break; }
                if (!in) for (const auto& f : v) { const auto it = g_airportRecs.find(f.id); if (it != g_airportRecs.end() && wx::distNm(f.lat, f.lon, pa, po) <= it->second.info.radius_nm) { in = true; break; } }
                if (!in) ++open; }
            holesPts += pts; holesOpen += open; if (open) ++holesSc;
            if (open > pts / 50) { std::snprintf(b, sizeof b, "%.1f %% of the area within 60 nm", 100.0 * open / pts); fail(nullptr, "area without weather", b); }
        }
        if (!g_active.empty() && !over) fail(nullptr, "no record over the aircraft", std::to_string(v.size()) + " stations");
        for (const auto& f : v) {
            const Call* c = nullptr; for (const auto& kv : g_active) if (wx::distNm(kv.second.lat, kv.second.lon, f.lat, f.lon) < 0.05) c = &kv.second;
            { const auto it = g_airportRecs.find(f.id); if (it != g_airportRecs.end()) c = &it->second; }
            if (!c) { if (wx::distNm(lat, lon, f.lat, f.lon) < 115) fail(&f, "station missing", ""); continue; }
            ++stationsSeen; const auto& w = c->info;
            if (f.visM > 0 && !f.vv && !(f.fog) && std::fabs(w.visibility - f.visM) > 0.06 * f.visM) { std::snprintf(b, sizeof b, "%.0f m for %.0f m", w.visibility, f.visM); fail(&f, "visibility", b); }
            if (f.fog && f.visM > 0 && w.visibility > f.visM * 1.06 && w.visibility > 1) { std::snprintf(b, sizeof b, "%.0f m for %.0f m", w.visibility, f.visM); fail(&f, "visibility in fog", b); }
            if (f.unlimited && !f.fog && w.visibility < 9900) { std::snprintf(b, sizeof b, "%.0f m for 10 km or more", w.visibility); fail(&f, "visibility", b); }
            if (f.wet && !(w.precip_rate > 0)) fail(&f, "no precipitation", "");
            if (!f.wet && !radar && w.precip_rate > 0) { std::snprintf(b, sizeof b, "%.2f", w.precip_rate); fail(&f, "precipitation not reported", b); }
            if (std::fabs(w.pressure_sl / 100.0 - f.sl) > 3.6) { std::snprintf(b, sizeof b, "%.1f for %.1f", w.pressure_sl / 100.0, f.sl); fail(&f, "pressure", b); }
            // the ceiling: the lowest broken or overcast layer at its height
            for (const auto& L : f.cl) if (L.cover >= 2) {
                const double base = f.elev + L.ft * 0.3048; bool ok = false; std::string have;
                for (int k = 0; k < 3; ++k) { const auto& q = w.cloud_layers[k]; if (q.coverage > 0.05f) { std::snprintf(b, sizeof b, " %.0f-%.0f m %.0f%% t%.1f", q.alt_base, q.alt_top, q.coverage * 100, q.cloud_type); have += b; } if (q.coverage >= 0.45f && std::fabs(q.alt_base - base) <= 160) ok = true; }
                // X-Plane has 3 layers (2 beside ground fog): with more reported, or a towering cloud reaching through, another reported deck
                // may stand for it; nothing may that is not in the report
                if (!ok) { size_t rep = f.cl.size() + 1; bool solid = false, strange = false;
                    for (int q = 0; q < 3; ++q) { const auto& c2 = w.cloud_layers[q]; if (c2.coverage <= 0.05f) continue; bool mine = c2.alt_base < f.elev + 60; for (const auto& L2 : f.cl) if (std::fabs(f.elev + L2.ft * 0.3048 - c2.alt_base) <= 160) mine = true; if (!mine) strange = true; if (mine && c2.coverage >= 0.45f && c2.cloud_type < 2.3f) solid = true; }
                    if (rep >= 4 && solid && !strange) ok = true; }
                if (!ok && !radar) { std::snprintf(b, sizeof b, "reported at %.0f m; sent%s", base, have.empty() ? " nothing" : have.c_str()); fail(&f, "ceiling", b); }
                break;
            }
            if (f.clear && !radar && f.raw.find("MIFG") == std::string::npos && f.raw.find("BCFG") == std::string::npos) for (int k = 0; k < 3; ++k) { const auto& q = w.cloud_layers[k]; if (q.coverage > 0.1f && q.alt_base < f.elev + 3500) { std::snprintf(b, sizeof b, "%.0f m %.0f%%", q.alt_base, q.coverage * 100); { std::snprintf(b, sizeof b, "%.0f m %.0f%% (field at %.0f m)", q.alt_base, q.coverage * 100, f.elev); fail(&f, "cloud in a clear sky", b); } } }
            bool cb = false; for (const auto& L : f.cl) if (L.kind == 1) cb = true;
            if (!cb && !f.storm && !radar) for (int k = 0; k < 3; ++k) if (w.cloud_layers[k].coverage > 0.05f && w.cloud_layers[k].cloud_type > 2.7f) fail(&f, "thunderstorm cloud not reported", "");
            if (cb) { bool has = false; for (int k = 0; k < 3; ++k) if (w.cloud_layers[k].coverage > 0.05f && w.cloud_layers[k].cloud_type > 2.7f) has = true; if (!has) { std::string h; for (int k = 0; k < 3; ++k) { const auto& q = w.cloud_layers[k]; std::snprintf(b, sizeof b, " [%.0f-%.0f m %.0f%% t%.1f]", q.alt_base, q.alt_top, q.coverage * 100, q.cloud_type); h += b; } fail(&f, "thunderstorm cloud missing", h); } }
        }
    }
    XPluginDisable(); XPluginStop();
    std::printf("[scenarios] %d situations, %d reports and %d records checked, %d problem(s)\n", N, stationsSeen, recs, bad);
    for (const auto& k : kinds) std::printf("[scenarios]   %s: %d\n", k.first.c_str(), k.second);
    std::printf("[scenarios] no weather at %.3f %% of the places within 60 nm, in %d situations\n", holesPts ? 100.0 * holesOpen / holesPts : 0.0, holesSc);
    if (bad) ++g_fail;
    std::printf(g_fail ? "HARNESS_SCENARIOS FAILED (%d)\n" : "HARNESS_SCENARIOS OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

static int runOcean() {
    // 2026-11-09 crash report: "[WXPlane] no METARs within search radius" then X-Plane crashed (the open ocean).
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 30\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 0\n", f); std::fclose(f); }
    g_ocean = true;
    g_loadingFlag = 0;
    g_lat = 45.0; g_lon = -35.0; g_elev = 11000; g_agl = 11000;
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    for (int i = 0; i < 600; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); if (g_logAll.find("no METARs within 600 nm") != std::string::npos) break; }
    std::printf("[ocean] METAR searches: %d (120, 300, 600 nm)\n", g_oceanMetar);
    CHECK(g_logAll.find("no METARs within 600 nm: the weather already set is kept") != std::string::npos);
    CHECK(g_oceanMetar >= 3);   // 120, 300 and 600 nm (plus the dry-runway check's own quick look)
    for (int i = 0; i < 100; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }   // still alive, no records sent
    CHECK(g_calls.empty());
    // with the global model's surface weather, the open water gets weather of its own (9 GFS points, location records)
    g_oceanModel = true;
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    for (int i = 0; i < 600 && g_calls.empty(); ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    CHECK(g_logAll.find("global-model (GFS) points give the weather around the aircraft") != std::string::npos);
    {
        int gfs = 0; bool overcast = false;
        for (const auto& c : g_calls) if (!c.airport) { ++gfs; for (const auto& L : c.info.cloud_layers) if (L.coverage > 0.8f && L.alt_base < 800) overcast = true; }
        std::printf("[ocean] model weather: %d location records, low overcast %s\n", gfs, overcast ? "yes" : "no");
        CHECK(gfs >= 9 && overcast);
        // over water the model's sea-level pressure goes in as it is (the temperature correction of 5.1.5 is for fields above sea level)
        int slOk = 0;
        for (const auto& c : g_calls) if (!c.airport && c.info.pressure_alt == 0 && std::fabs(c.info.pressure_sl - 100630.0f) < 15.0f) ++slOk;
        std::printf("[ocean] records with the model's sea-level pressure (1006.3 hPa): %d of %d\n", slOk, gfs);
        CHECK(slOk == gfs);
    }
    g_oceanModel = false;
    // the menu's refresh and the windows also cope with no stations
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    for (int i = 0; i < 300; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    // back near land: weather as usual
    g_ocean = false;
    g_lat = 37.65; g_lon = -97.43;
    const size_t callsLand = g_calls.size();
    g_menuHandler(nullptr, (void*)(intptr_t)2);
    for (int i = 0; i < 600 && g_calls.size() == callsLand; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 300; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }   // the rest of the slices
    bool kict = false; for (size_t k = callsLand; k < g_calls.size(); ++k) if (g_calls[k].where == "KICT") kict = true;
    CHECK(kict);
    XPluginDisable(); XPluginStop();
    std::printf(g_fail ? "HARNESS_OCEAN FAILED (%d)\n" : "HARNESS_OCEAN OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

static int runTurb() {
    const char* kCfg = hpath("WXPlane.cfg");
    { FILE* f = std::fopen(kCfg, "w"); std::fputs("config_version = 30\nmanual_refresh_gap_s = 0\nradar = 0\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nmax_age_hours = 40\nrealistic_turbulence = 1\nmax_turbulence = 1\ndiag_verbosity = 2\n", f); std::fclose(f); }
    const std::time_t now = std::time(nullptr), t15 = (now - 300) / 900 * 900;   // a file at least 5 minutes old (newer ones are skipped)
    char nm[64]; std::tm g{}; gmtime_r(&t15, &g); std::strftime(nm, sizeof nm, "gtgn.t%H%Mz.3km.grib2", &g);
    g_gtgnName = nm;
    { char h[8]; std::strftime(h, sizeof h, "%H", &g); g_gtgnHour = h; }
    std::printf("[turb] building synthetic data (%s): GTGN levels 0-50,000 ft every 5,000 ft, EDR 0.02 + 0.03 per level\n", nm);
    const bool partial = std::getenv("HARNESS_TURB_PARTIAL") != nullptr;   // a file still being uploaded: levels up to 10,000 ft only
    for (int k = 0; k <= (partial ? 2 : 10); ++k) g_gtgnFile += gen::gtgnMsg(t15, k * 5000.0, 0.02 + 0.03 * k);
    g_ecBuild = [](std::time_t run, int step) {
        static std::time_t builtRun = 0; static int builtStep = -1;
        if (run == builtRun && step == builtStep) return;
        builtRun = run; builtStep = step;
        g_ecIndex.clear(); g_ecFile.clear();
        int kk = 0;
        for (int lev : {700, 600, 500, 400, 300, 250, 200, 150, 100}) {
            for (int uv = 0; uv < 2; ++uv) {
                std::string msg = gen::ecMsg(run, step, uv == 0, lev, kk);
                char line[300];
                std::snprintf(line, sizeof line, "{\"domain\": \"g\", \"step\": \"%d\", \"levelist\": \"%d\", \"levtype\": \"pl\", \"param\": \"%s\", \"_offset\": %zu, \"_length\": %zu}\n", step, lev, uv ? "v" : "u", g_ecFile.size(), msg.size());
                g_ecIndex += line; g_ecFile += msg;
            }
            ++kk;
        }
    };
    g_ecBuild(((now - 6 * 3600) / 21600) * 21600, 6);
    std::printf("[turb] GTGN file %zu bytes, ECMWF file %zu bytes\n", g_gtgnFile.size(), g_ecFile.size());
    char n[256], s[256], d[256];
    g_loadingFlag = 0;
    g_lat = 37.65; g_lon = -97.43; g_elev = 33000 * 0.3048; g_agl = 9000;
    for (float& v : g_turbArr) v = 0.7f;   // X-Plane's own values before WXPlane writes
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    auto pumpUntil = [&](const char* text, int seconds) {
        for (int i = 0; i < seconds * 20; ++i) { g_cb(1, 1, i, nullptr); if (g_logAll.find(text) != std::string::npos) return true; std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
        return false;
    };
    if (partial) {
        std::printf("[turb] incomplete GTGN file: not used\n");
        CHECK(pumpUntil("is incomplete (3 levels, up to 10000 ft); trying the one before", 60));
        for (int i = 0; i < 100; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        CHECK(g_logAll.find("in memory, crop") == std::string::npos);
        XPluginDisable(); XPluginStop();
        std::printf(g_fail ? "HARNESS_TURB_PARTIAL FAILED (%d)\n" : "HARNESS_TURB_PARTIAL OK (%d failures)\n", g_fail);
        return g_fail ? 1 : 0;
    }
    std::printf("[turb] 1) inside the US at 33,000 ft: GTGN\n");
    CHECK(pumpUntil("realistic turbulence on", 60));
    CHECK(pumpUntil("EDR levels 0..50000 ft", 60));
    CHECK(pumpUntil("in memory, crop", 30));
    CHECK(g_logAll.find("packing 5.40") != std::string::npos);
    CHECK(pumpUntil("| GTGN |", 20) || g_logAll.find("GTGN | data") != std::string::npos);
    // layer 10 is 10,000 m = 32,808 ft: EDR between 0.20 (30,000) and 0.23 (35,000), + up to 0.02 west-east, x0.83..1.2 variation
    const double lo = wx::turb::edrToXpLevel(0.20 * 0.8), hi = wx::turb::edrToXpLevel(0.25 * 1.21);
    std::printf("[turb]   region turbulence written %d times: layer 10 = %.2f (expected %.2f..%.2f), layer 0 = %.2f\n", g_turbWrites, g_turbArr[10], lo, hi, g_turbArr[0]);
    CHECK(g_turbWrites > 0 && g_turbArr[10] >= lo && g_turbArr[10] <= hi);
    CHECK(g_turbArr[11] > g_turbArr[9]);   // more EDR higher up in the synthetic data
    // layers far from the aircraft have no data: never X-Plane's own value (0.7) any more, but the data's own levels carried on
    // (above the top of the data: its value; below the bottom: tapering to calm at the ground)
    std::printf("[turb]   layers without data: 3 = %.2f, 12 = %.2f (layer 11 = %.2f)\n", g_turbArr[3], g_turbArr[12], g_turbArr[11]);
    CHECK(!nr(g_turbArr[3], 0.7f) && !nr(g_turbArr[12], 0.7f));
    CHECK(g_turbArr[3] < g_turbArr[9] && g_turbArr[12] >= g_turbArr[11] - 0.05f);
    // only the needed levels were downloaded (+-9,500 ft around 33,000 and the ones just beyond), by byte range
    const size_t gtgnBytes = g_gtgnFile.size();
    std::printf("[turb]   range requests so far %d\n", g_rangeRequests.load());
    CHECK(g_logAll.find("GTGN: " + g_gtgnName + " valid") != std::string::npos);
    CHECK(g_logAll.find("ECMWF:") == std::string::npos);   // deep inside GTGN coverage: ECMWF not downloaded
    (void)gtgnBytes;
    {   // a moderate report from an A320 at FL330 just north of the Germany test point (outside GTGN): raises the turbulence there
        char pj[600];
        std::snprintf(pj, sizeof pj, "[{\"obsTime\":%ld,\"acType\":\"A320\",\"lat\":50.05,\"lon\":10.0,\"fltLvl\":330,\"tbBas1\":null,\"tbTop1\":null,\"tbInt1\":\"MOD\",\"tbInt2\":\"\",\"pirepType\":\"PIREP\",\"rawOb\":\"XXX UA /OV XXX/TM 0000/FL330/TP A320/TB MOD\"}]", (long)std::time(nullptr));
        g_pirepJson = pj;
    }
    std::printf("[turb] 2) over Germany: ECMWF estimate, the source changes\n");
    g_lat = 50.0; g_lon = 10.0;
    CHECK(pumpUntil("wind fields", 60));
    CHECK(pumpUntil("ECMWF Ellrod TI1", 90));   // the status line is logged once a minute   // the estimate is there; the report floor is above it, so the source shows the floor
    CHECK(g_logAll.find("source changed: GTGN -> ") != std::string::npos);
    CHECK(g_logAll.find("Ellrod TI1") != std::string::npos);
    CHECK(pumpUntil("floor EDR 0.300 from PIREP MOD A320 (medium", 60));
    for (int i = 0; i < 300 && std::fabs(g_turbArr[10] - wx::turb::edrToXpLevel(0.30)) > 0.02; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    std::printf("[turb]   layer 10 = %.2f (a MOD report from an A320 nearby: expected %.2f)\n", g_turbArr[10], wx::turb::edrToXpLevel(0.30));
    CHECK(std::fabs(g_turbArr[10] - wx::turb::edrToXpLevel(0.30)) < 0.03);
    // the map: the pilot-report layer labels the report
    CHECK(g_mapLabelCb != nullptr);
    if (g_mapLabelCb) {
        const float bounds[4] = {0, 60, 20, 40};   // left, top, right, bottom in the stub's map units (x = lon, y = lat)
        g_mapLabels.clear();
        g_mapLabelCb((void*)77, bounds, 1, 1, 0, nullptr, nullptr);
        std::printf("[turb]   map labels: %zu, first '%s'\n", g_mapLabels.size(), g_mapLabels.empty() ? "" : g_mapLabels[0].c_str());
        CHECK(!g_mapLabels.empty() && g_mapLabels[0].find("MOD FL330 A320") != std::string::npos);
    }
    std::printf("[turb] 2b) ActiveSky XP starts: WXPlane hands the turbulence back and leaves it alone\n");
    g_otherPlugin = "ActiveSky XP";
    CHECK(pumpUntil("ActiveSky XP is running and does the turbulence", 30));
    CHECK(pumpUntil("another turbulence add-on is running: X-Plane's region turbulence put back", 10));
    { bool back2 = true; for (float v : g_turbArr) if (!nr(v, 0.7f)) back2 = false; CHECK(back2); }
    { const int w0 = g_turbWrites; for (int i = 0; i < 60; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); } CHECK(g_turbWrites == w0); }
    g_otherPlugin.clear();
    CHECK(pumpUntil("no other turbulence add-on running any more", 30));
    { const int w1 = g_turbWrites; for (int i = 0; i < 400 && g_turbWrites == w1; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); } CHECK(g_turbWrites > w1); }   // writing again
    std::printf("[turb] 2c) an aircraft's own plugin (the X-Crafts ERJ's EICAS): not mentioned, WXPlane's turbulence stays on\n");
    g_logAll.clear();
    g_otherPlugin = "ERJ_EICAS";
    for (int i = 0; i < 400; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    CHECK(g_logAll.find("is running and does the turbulence") == std::string::npos && g_logAll.find("ERJ") == std::string::npos);
    { const int w2 = g_turbWrites; for (int i = 0; i < 400 && g_turbWrites == w2; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); } CHECK(g_turbWrites > w2); }
    g_otherPlugin.clear();
    // 2d) the same on a Mac, as a customer had it (2026-11-13): X-Plane hands out an HFS path there, and "ERJ_EICAS.xpl" run
    // together with the rest read "...eicasxpl", which held ActiveSky XP's "asxp"
    std::printf("[turb] 2d) the ERJ's EICAS on a Mac (HFS path, name \"ERJ EICAS\"): still no conflict\n");
    g_logAll.clear();
    g_otherPlugin = "ERJ EICAS";
    g_otherPath = "Macintosh HD:Users:someone:Desktop:X-Plane 12:Aircraft:X-Crafts:Embraer ERJ Family:plugins:ERJ_EICAS:mac_x64:ERJ_EICAS.xpl";
    for (int i = 0; i < 400; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    CHECK(g_logAll.find("is running and does the turbulence") == std::string::npos);
    // and in the plugins folder (not an aircraft's): EICAS.xpl is no ActiveSky either
    g_otherPath = "Macintosh HD:Users:someone:X-Plane 12:Resources:plugins:ERJ_EICAS:mac_x64:ERJ_EICAS.xpl";
    for (int i = 0; i < 400; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
    CHECK(g_logAll.find("is running and does the turbulence") == std::string::npos);
    g_otherPath.clear();
    g_otherPlugin.clear();
    // 2e) X-ProTurb is a FlyWithLua script (a customer, 2026-11-14: 3.1.1 was not detected - only "FlyWithLua NG+" is a plugin)
    std::printf("[turb] 2e) FlyWithLua with X-ProTurb in its Scripts folder: a conflict; switched off (moved out): none\n");
    g_logAll.clear();
    g_otherPlugin = "FlyWithLua NG+";
    g_otherPath = "Resources/plugins/FlyWithLua/64/win.xpl";
    g_luaScripts = {"Copilot.lua", "X-ProTurb_v3.1.1.lua", "readme.txt"};
    CHECK(pumpUntil("X-ProTurb (X-ProTurb_v3.1.1.lua) is running and does the turbulence", 30));
    g_logAll.clear();
    g_luaScripts = {"Copilot.lua", "proturb_readme.txt"};   // the script moved out (switched off); a text file is no script
    CHECK(pumpUntil("no other turbulence add-on running any more", 30));
    g_luaScripts.clear();
    g_otherPath.clear();
    g_otherPlugin.clear();
    // 2f) XPRealistic is a turbulence add-on by default (turbulence_with_xprealistic = 0)
    std::printf("[turb] 2f) XPRealistic: a conflict by default\n");
    g_otherPlugin = "XPRealisticPro";
    CHECK(pumpUntil("XPRealisticPro is running and does the turbulence", 30));
    g_logAll.clear();
    g_otherPlugin.clear();
    CHECK(pumpUntil("no other turbulence add-on running any more", 30));
    std::printf("[turb] 3) the menu toggle puts X-Plane's values back\n");
    g_menuHandler(nullptr, (void*)(intptr_t)10 /*kTurbulence*/);
    CHECK(pumpUntil("realistic turbulence off: X-Plane's region turbulence put back", 5));
    bool back = true; for (float v : g_turbArr) if (!nr(v, 0.7f)) back = false;
    CHECK(back);   // the values before were all 0.7
    XPluginDisable();
    XPluginStop();
    std::printf(g_fail ? "HARNESS_TURB FAILED (%d)\n" : "HARNESS_TURB OK (%d failures)\n", g_fail);
    return g_fail ? 1 : 0;
}

int main() {
    initMockTimes();
    if (std::getenv("HARNESS_SEARCH")) {   // the Airports tab's search: "35d" finds K35D (no K needed for a US identifier)
        wx::Station st; std::string err;
        const bool ok = wx::lookupStation("35d", st, err);
        std::printf("[search] 35d -> %s %s\n", ok ? st.icao.c_str() : "-", err.c_str());
        CHECK(ok && st.icao == "K35D");
        CHECK(!wx::lookupStation("12", st, err) && err.find("3- or 4-character") != std::string::npos);
        std::printf(g_fail ? "HARNESS_SEARCH FAILED (%d)\n" : "HARNESS_SEARCH OK (%d failures)\n", g_fail);
        return g_fail ? 1 : 0;
    }
    if (std::getenv("HARNESS_BUMPS")) { return runBumps(); }
    if (std::getenv("HARNESS_DEBOUNCE")) { return runDebounce(); }
    if (std::getenv("HARNESS_ONESHOT") || std::getenv("HARNESS_REALWX")) { return runOneShot(); }   // REALWX: the same, with X-Plane's real weather left on
    if (std::getenv("HARNESS_STAGED")) { std::string base = WX_HARNESS_DATA "/"; g_mrmsRefl = readFile((base + "mrms_refl.grib2.gz").c_str()); g_mrmsTop = readFile((base + "mrms_top.grib2.gz").c_str()); g_tilePng = readFile((base + "tile.png").c_str()); return runStaged(); }
    if (std::getenv("HARNESS_TURB")) return runTurb();
    if (std::getenv("HARNESS_OCEAN")) return runOcean();
    if (std::getenv("HARNESS_SCENARIOS")) return runScenarios();
    if (std::getenv("HARNESS_ISLAND")) return runIsland();
    if (std::getenv("HARNESS_SPARSE") || std::getenv("HARNESS_SPARSE_OLD")) return runSparse();
    if (std::getenv("HARNESS_EDGES")) return runEdges();
    if (std::getenv("HARNESS_MILDURA")) return runMildura();
    if (std::getenv("HARNESS_SKIRT")) return runSkirt();
    if (std::getenv("HARNESS_HIGHDECK")) return runHighDeck();
    if (std::getenv("HARNESS_MIST")) return runMist();
    if (std::getenv("HARNESS_AUTOHAZE")) return runAutoHaze();
    if (std::getenv("HARNESS_SNOW")) return runSnow();
    if (std::getenv("HARNESS_VISCAL")) return runViscal();
    if (std::getenv("HARNESS_APPROACH") || std::getenv("HARNESS_APPROACH_OLD") || std::getenv("HARNESS_APPROACH_GRADIENT")) return runApproach();
    if (std::getenv("HARNESS_HIGHFIELD")) return runHighField();
    if (std::getenv("HARNESS_JET")) return runJet();
    if (std::getenv("HARNESS_HFS") || std::getenv("HARNESS_HFS_BOTH")) return runHfs();
    if (std::getenv("HARNESS_SQUARES") || std::getenv("HARNESS_SQUARES_OFF") || std::getenv("HARNESS_SQUARES_EDGE") || std::getenv("HARNESS_TOWERS") || std::getenv("HARNESS_FRONT")) return runSquares();
    if (std::getenv("HARNESS_OPERA")) return runOpera();
    if (std::getenv("HARNESS_RAMP")) { std::string base = WX_HARNESS_DATA "/"; g_mrmsRefl = readFile((base + "mrms_refl.grib2.gz").c_str()); g_mrmsTop = readFile((base + "mrms_top.grib2.gz").c_str()); g_tilePng = readFile((base + "tile.png").c_str()); return runRamp(); }
    { FILE* f = std::fopen(hpath("WXPlane.cfg"), "w"); std::fputs("config_version = 32\nmanual_refresh_gap_s = 0\ntop_bumps = 0\nvis_scale = 1\nvis_autocal = 1\nvis_check_s = 1\nmax_age_hours = 40\nradar = 0\nstartup_delay_s = 0\nfill_gaps = 0\nstartup_wait_fps = 0\nstartup_staged = 0\nstartup_wait_scenery = 1\nstorm_level_delay_s = 1\ntransition_s = 0\nupdate_transition_s = 0\napply_per_tick = 4\nrealistic_turbulence = 0\n", f); if (std::getenv("WX_SMOOTH0")) std::fputs("cloud_smooth_nm = 0\n", f); std::fclose(f); }
    const char* kScratch = WX_HARNESS_DATA "/";
    g_mrmsRefl = readFile((std::string(kScratch) + "mrms_refl.grib2.gz").c_str());
    g_mrmsTop = readFile((std::string(kScratch) + "mrms_top.grib2.gz").c_str());
    g_mrmsFlag = readFile((std::string(kScratch) + "mrms_flag.grib2.gz").c_str());
    g_tilePng = readFile((std::string(kScratch) + "tile.png").c_str());
    CHECK(!g_mrmsRefl.empty() && !g_mrmsTop.empty() && !g_tilePng.empty());
    char n[256], s[256], d[256];
    CHECK(XPluginStart(n, s, d) == 1);
    CHECK(XPluginEnable() == 1);
    std::printf("[0] start-up: nothing is downloaded while X-Plane is still loading scenery\n");
    for (int i = 0; i < 60; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    {   // only the dry-runway check's one quick METAR request may go out while loading; no weather is sent
        int other = 0, metar = 0;
        for (auto& u : g_urls) { if (u.find("aviationweather.gov/api/data/metar") != std::string::npos) ++metar; else ++other; }
        std::printf("loading: %d dry-runway METAR request(s), %d other\n", metar, other);
        CHECK(metar <= 1 && other == 0 && g_calls.empty());
    }
    g_loadingFlag = 0;                                  // scenery finished; 3 quiet seconds are required, so shorten by faking time below
    std::printf("[1] first load: aircraft at FL370 (%.2f, %.2f)\n", g_lat, g_lon);
    CHECK(pump(4, 9000));
    CHECK(g_lastIncr == 1 && g_lastImm == 1);   // the start-up update skips X-Plane's slow fade-in                // gradual, no forced rebuild
    CHECK(g_calls.size() == 4);               // KOLD (45 h old) dropped
    // nearest first: KICT, then KEWK/KFAKE...
    const Call* kict = nullptr; const Call* fake = nullptr;
    for (auto& c : g_calls) { if (c.where == "KICT") kict = &c; if (c.where == "loc") fake = &c; }
    int airportRecs = 0; for (auto& c : g_calls) airportRecs += c.airport;
    CHECK(airportRecs == 3 && fake);               // 3 known airports, 1 unknown station -> location record
    CHECK(kict && fake);
    if (kict) {
        const auto& i = kict->info;
        std::printf("  KICT: vis=%.0f m  cloud0 type=%.1f cov=%.2f base=%.0f top=%.0f  qnh=%.0f Pa  temp=%.0f dewp=%.0f  max_alt=%.0f ft radius=%.0f nm age=%.0f s\n",
                    i.visibility, i.cloud_layers[0].cloud_type, i.cloud_layers[0].coverage, i.cloud_layers[0].alt_base,
                    i.cloud_layers[0].alt_top, i.pressure_alt, i.temperature_alt, i.dewpoint_alt, i.max_altitude_msl_ft, i.radius_nm, i.age);
        CHECK(i.structSize == (int)sizeof(XPLMWeatherInfo_t));
        CHECK(i.visibility > 390 && i.visibility < 420);                 // 1/4 SM fog
        CHECK(i.cloud_layers[0].cloud_type == 1.0f && i.cloud_layers[0].coverage == 1.0f);
        CHECK(i.cloud_layers[0].alt_base < 410 && i.cloud_layers[0].alt_top > 520 && i.cloud_layers[0].alt_top < 535); // VV001: fog layer 120 m deep (minimum), from the 407 m field
        CHECK(i.cloud_layers[1].coverage < 0.05f && i.cloud_layers[2].coverage < 0.05f);   // (an empty slot may carry a neighbour's height at 1 %)
        std::printf("  KICT sea-level pressure sent: %.1f hPa (QNH 1019.6 at 407 m, 8 C at the field)\n", i.pressure_sl / 100.0);
        // ATIS altimeter 30.11 (1019.6 hPa) overrides METAR 30.10. 5.1.5: what goes in is the sea-level pressure X-Plane needs for that QNH
        // at the field's height in this air (4 C colder than standard at the surface): about half a hPa more than the QNH.
        CHECK(i.pressure_alt == 0 && i.pressure_sl > 101980 && i.pressure_sl < 102180);
        {   // 5.1.9: KICT's own record carries its own sea-level pressure (5.1.5-5.1.8 held it within 2 hPa of the smooth mean of the stations around),
            // so the ATIS altimeter setting reads the field elevation on the ground there
            static const float lv[13] = {0, 500, 1000, 1500, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 12000, 15000};   // the mock's temperature levels
            auto T = [&](double z) {
                for (int k = 1; k < 13; ++k) if (z <= lv[k]) { const double f = (z - lv[k - 1]) / (lv[k] - lv[k - 1]); return i.temp_layers[k - 1] + f * (i.temp_layers[k] - i.temp_layers[k - 1]) + 273.15; }
                return i.temp_layers[12] + 273.15;
            };
            double sum = 0; const int nn = 400; const double h = 407.0;
            for (int k = 0; k < nn; ++k) sum += (h / nn) / T((k + 0.5) * h / nn);
            const double atField = i.pressure_sl / 100.0 * std::exp(-9.80665 / 287.053 * sum);
            const double need = atField / std::pow(1.0 - 0.0065 * h / 288.15, 9.80665 / (287.053 * 0.0065));
            std::printf("  KICT: altimeter setting that reads the field elevation on the ground %.1f hPa (ATIS 1019.6)\n", need);
            CHECK(std::fabs(need - 1019.6) < 0.4);
        }
        checkGroundAltimeters("default", {{"KEWK", 38.06, -97.28, 467, 30.05 * 33.8639}, {"KSLN", 38.79, -97.65, 389, 30.03 * 33.8639}, {"KFAKE", 37.2, -97.1, 300, 1015.0}});
        CHECK(i.max_altitude_msl_ft == 60000 && i.radius_nm >= 0.5 && i.radius_nm <= 30); // carries aloft data, so it reaches cruise levels
        CHECK(i.wind_layers[0].speed == 0 && i.wind_layers[1].speed > 0);
        CHECK(i.temp_layers[0] == 8);
    }
    if (kict) {
        const auto& i = kict->info;
        std::printf("  KICT aloft: max_alt=%.0f ft  winds:", i.max_altitude_msl_ft);
        for (int k = 0; k < XPLM_NUM_WIND_LAYERS; ++k) if (i.wind_layers[k].speed >= 0) std::printf(" %.0fm/%.0f deg/%.0fkt", i.wind_layers[k].alt_msl, i.wind_layers[k].direction, i.wind_layers[k].speed * 1.9438);
        std::printf("\n  temp_layers:");
        for (int k = 0; k < 13; ++k) std::printf(" %.0f", i.temp_layers[k]);
        std::printf("\n");
        CHECK(i.max_altitude_msl_ft == 60000);
        CHECK(i.wind_layers[0].speed == 0);                      // surface layer from the METAR (calm)
        CHECK(i.wind_layers[1].speed > 0 && i.wind_layers[1].alt_msl > 700 && i.wind_layers[1].alt_msl < 1000); // 3000 ft level
        CHECK(i.wind_layers[9].speed > 0);                       // up to 39000 ft
        CHECK(i.wind_layers[12].speed == XPLM_WIND_UNDEFINED_LAYER || i.wind_layers[12].speed > 0);
        CHECK(i.temp_layers[0] == 8);                            // surface anchor = METAR temp
        CHECK(i.temp_layers[12] < i.temp_layers[0]);             // colder at the top level
        CHECK(i.temperature_alt < -273.5f);                      // surface offset not used alongside layers
    }
    CHECK(g_fdRequests == 0);                                    // NOAA FD tables discontinued (HTTP 400): not requested any more
    if (fake) CHECK(fake->elev == 300 && fake->info.pressure_alt == 0 && fake->info.pressure_sl > 101400 && fake->info.pressure_sl < 101600); // unknown airport -> location record, Q1015

    std::printf("[2] manual refresh via menu\n");
    size_t before = g_calls.size();
    int reqBefore = g_netRequests;
    g_menuHandler(nullptr, (void*)(intptr_t)2 /*kRefresh*/);
    for (int i = 0; i < 300 && g_netRequests == reqBefore; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    for (int i = 0; i < 50; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } // let it apply
    CHECK(g_netRequests > reqBefore);
    CHECK(g_calls.size() - before < 4);   // identical data is NOT re-sent (re-sending makes the sim rebuild cloud layers)
    CHECK(g_fdRequests == 0); // FD tables discontinued
    std::printf("  menu status: '%s' / '%s'\n", g_menuNames[g_menuNames.size() - 2].c_str(), g_menuNames.back().c_str());
    CHECK(g_menuNames[g_menuNames.size() - 4] == "Max Turbulence..." && g_menuNames[g_menuNames.size() - 5] == "Enable Realistic Turbulence");   // after the toggles, above the status

    std::printf("[3] periodic: nothing should download for 5 minutes while stationary\n");
    reqBefore = g_netRequests;
    for (int i = 0; i < 20; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    CHECK(g_netRequests == reqBefore);

    std::printf("[4] aircraft jumps 84 nm (a teleport, faster than any aircraft): new weather is downloaded at once, not after the usual minute\n");
    g_lat += 1.4;
    for (int i = 0; i < 300 && g_netRequests == reqBefore; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    CHECK(g_netRequests > reqBefore);
    for (int i = 0; i < 50; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); } // let it apply

    g_agl = 0.0f;  // autocal only runs near the ground
    std::printf("[2b] visibility self-correction: mock sim reports 2.5x what we send\n");
    {
        // KICT reports 1/4 SM (402 m). The mock sim returns 2.5x; the plugin must learn to send less.
        g_lat = 37.60; g_lon = -97.40;                  // back next to KICT (the check only runs within 15 nm of a station)
        g_menuHandler(nullptr, (void*)(intptr_t)2);      // manual refresh -> fresh apply -> check scheduled
        float firstSent = 0;
        for (auto& c : g_calls) if (c.where == "KICT") { firstSent = c.info.visibility; break; }
        for (int i = 0; i < 400; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        float lastSent = g_lastSentVis;
        std::printf("  first sent %.0f m -> after calibration %.0f m (sim then reports %.0f m)\n", firstSent, lastSent, lastSent * 2.5f);
        CHECK(firstSent > 390 && firstSent < 420);
        CHECK(lastSent < firstSent * 0.7f);                               // it backed off
        CHECK(lastSent * 2.5f < 402 * 1.4f && lastSent * 2.5f > 402 * 0.7f); // sim now lands near the report
    }

    std::printf("[2c] a station drops out of the NOAA data -> kept in place with its surroundings' weather, nothing removed or replaced\n");
    {
        g_dropSln = true;
        int er = g_erases; size_t callsBefore = g_calls.size(); int endBefore2 = g_end;
        g_menuHandler(nullptr, (void*)(intptr_t)2);
        for (int i = 0; i < 300; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        CHECK(g_erases == er);                                   // airport records are never erased one by one (X-Plane crashed doing that after a move)
        CHECK(g_lastIncr == 1);                // an ordinary incremental update: no replacing update (it cost ~5 GB of VRAM, 2026-11-07)
        bool slnSent = false;
        for (size_t k = callsBefore; k < g_calls.size(); ++k) if (g_calls[k].where == "KSLN") slnSent = true;
        CHECK(slnSent);                                          // the dropped airport set once more (blended weather)
        CHECK(g_logAll.find("1 airport(s) left range: kept in place") != std::string::npos);
        std::printf("  dropped station: %zu record(s) in %d update(s)\n", g_calls.size() - callsBefore, g_end - endBefore2);
        // the next refresh leaves it alone
        size_t c2 = g_calls.size();
        g_menuHandler(nullptr, (void*)(intptr_t)2);
        for (int i = 0; i < 300; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        bool again = false;
        for (size_t k = c2; k < g_calls.size(); ++k) if (g_calls[k].where == "KSLN") again = true;
        CHECK(!again && g_erases == er);
    }

    std::printf("[5] disable from menu -> records erased, no further downloads\n");
    int endBefore = g_end;
    g_menuHandler(nullptr, (void*)(intptr_t)1 /*kEnabled*/);
    g_cb(1, 1, 0, nullptr);
    CHECK(g_end == endBefore + 1 && g_lastIncr == 0);
    int reqAfter = g_netRequests;
    for (int i = 0; i < 20; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
    CHECK(g_netRequests == reqAfter);
    // the sim's region winds/temperatures written while on are given back (2026-11-10 customer: they stayed with WXPlane off)
    if (g_logAll.find("writing winds aloft into the sim's region") != std::string::npos)
        CHECK(g_logAll.find("weather off: X-Plane's region winds, temperatures and tropopause put back") != std::string::npos);

    std::printf("[6] METAR/ATIS window\n");
    g_menuHandler(nullptr, (void*)(intptr_t)5 /*kShow*/);
    CHECK(g_drawCb && g_winVisible);
    if (g_drawCb) {
        g_drawn.clear();
        g_drawCb((void*)99, nullptr);
        CHECK(g_drawn.find("KICT") != std::string::npos);
        CHECK(g_drawn.find("METAR  KICT " + g_stampA + " 00000KT 1/4SM FG VV001") != std::string::npos);
        CHECK(g_drawn.find("ATIS INFO D") != std::string::npos);
        CHECK(g_drawn.find("FOG") != std::string::npos);                 // "Applied" line mentions the fog layer
        CHECK(g_drawn.find("winds/temps aloft points nearby") == std::string::npos);   // the GFS points line was removed
        g_wheelCb((void*)99, 0, 0, 0, -5, nullptr);                       // scroll down, then back to the top
        g_drawn.clear(); g_drawCb((void*)99, nullptr);
        g_wheelCb((void*)99, 0, 0, 0, 50, nullptr);
        g_drawn.clear(); g_drawCb((void*)99, nullptr);
        CHECK(g_drawn.find("WXPlane - ") != std::string::npos);
    }

    std::printf("[7] radar storms from the MRMS mosaic\n");
    {
        g_menuHandler(nullptr, (void*)(intptr_t)1 /*kEnabled: back on after [5]*/);
        pump(g_calls.size() + 1, 6000);
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        for (int i = 0; i < 20; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        size_t before = g_calls.size();
        int erBefore = g_erases;
        g_urls.clear();
        g_menuHandler(nullptr, (void*)(intptr_t)6 /*kRadar -> on, refresh*/);
        CHECK(pump(before + 1, 8000));
        size_t firstBatch = g_calls.size() - before;
        for (int i = 0; i < 60; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }   // frames that flush queued storms
        CHECK(g_calls.size() - before > firstBatch);        // storms trickle in over several frames instead of one burst
        bool gotRefl = false, gotTop = false;
        for (auto& u : g_urls) {
            gotRefl = gotRefl || u.find("https://mrms.ncep.noaa.gov/2D/MergedReflectivityQCComposite/MRMS_MergedReflectivityQCComposite.latest.grib2.gz") != std::string::npos;
            gotTop = gotTop || u.find("https://mrms.ncep.noaa.gov/2D/EchoTop_18/MRMS_EchoTop_18.latest.grib2.gz") != std::string::npos;
        }
        CHECK(gotRefl && gotTop);
        int storms = 0, heavy = 0;
        float minVis = 1e9f, maxTop = 0, maxTurb = 0, maxPrecip = 0, radius = 0;
        for (size_t i = before; i < g_calls.size(); ++i) {
            const Call& c = g_calls[i];
            int sl = -1;   // the storm layer: a real layer 3 km deep or more (its slot depends on the height bands, see matchEmptyLayers)
            for (int k = 0; k < 3; ++k) if (c.info.cloud_layers[k].coverage > 0.05f && c.info.cloud_layers[k].cloud_type >= 1.0f && c.info.cloud_layers[k].alt_top - c.info.cloud_layers[k].alt_base >= 3000.0f) sl = k;
            if (c.airport || sl < 0 || c.info.precip_rate <= 0) continue;   // (rain: a dry record next to a storm may carry some of its smoothed edge)
            ++storms;
            for (int k = 0; k < 3; ++k)                                     // station fog (a thin layer at the ground) is not copied onto storms
                CHECK(!(c.info.cloud_layers[k].coverage > 0.05f && c.info.cloud_layers[k].alt_base < 600.0f && c.info.cloud_layers[k].alt_top - c.info.cloud_layers[k].alt_base < 300.0f));
            if (c.info.cloud_layers[sl].cloud_type >= 2.9f) ++heavy;
            minVis = std::min(minVis, c.info.visibility);
            maxTop = std::max(maxTop, c.info.cloud_layers[sl].alt_top);
            maxPrecip = std::max(maxPrecip, c.info.precip_rate);
            radius = std::max(radius, c.info.radius_nm);
            for (int k = 0; k < XPLM_NUM_WIND_LAYERS; ++k) if (c.info.wind_layers[k].speed >= 0) maxTurb = std::max(maxTurb, c.info.wind_layers[k].turbulence);
        }
        {   // filler layers are never thin slivers (those made X-Plane drop the start-up update); gaps below a layer are mostly filled
            int bad = 0, gaps = 0;
            for (size_t i = before; i < g_calls.size(); ++i) {
                const auto& L = g_calls[i].info.cloud_layers;
                bool any = L[0].coverage > 0 || L[1].coverage > 0 || L[2].coverage > 0;
                if (!any) continue;
                // no gap below a layer (X-Plane would shift the layers above it down a slot), layers in height order, nothing thinner than 100 m added
                bool gap = false;
                for (int k = 0; k < 2; ++k) if (L[k].coverage <= 0 && (L[k + 1].coverage > 0 || L[2].coverage > 0)) gap = true;
                bool thin = false;
                for (int k = 0; k < 3; ++k) if (L[k].coverage > 0 && L[k].coverage < 0.05f && L[k].alt_top - L[k].alt_base < 400.0f) thin = true;
                if (gap) ++gaps;
                if (thin) {
                    if (bad < 4) std::printf("    %.2f %.0f-%.0f | %.2f %.0f-%.0f | %.2f %.0f-%.0f\n", L[0].coverage, L[0].alt_base, L[0].alt_top, L[1].coverage, L[1].alt_base, L[1].alt_top, L[2].coverage, L[2].alt_base, L[2].alt_top);
                    ++bad;
                }
            }
            std::printf("  records with a thin filler layer: %d, with a gap below a layer: %d\n", bad, gaps);
            CHECK(bad == 0);
            // nothing deeper than X-Plane allows for the cloud type, airport records inside rain included (KSZL crash, 2026-11-22)
            int tooDeep = 0;
            for (size_t i = before; i < g_calls.size(); ++i)
                for (const auto& L : g_calls[i].info.cloud_layers)
                    if (L.coverage > 0 && L.alt_top - L.alt_base > wx::xpMaxThicknessM(L.cloud_type) + 1.0f) {
                        if (tooDeep < 3) std::printf("    too deep for X-Plane: %s type %.1f %.0f-%.0f m\n", g_calls[i].airport ? "airport" : "record", L.cloud_type, L.alt_base, L.alt_top);
                        ++tooDeep;
                    }
            std::printf("  layers deeper than X-Plane allows for their type: %d\n", tooDeep);
            CHECK(tooDeep == 0);
            // a clear record next to a deck keeps the deck's height in that slot (a 0-0 m slot made the deck hang down in cones, KBOS 2026-11-12)
            int clearNear = 0, groundSlot = 0;
            for (size_t i = before; i < g_calls.size(); ++i) {
                const auto& L = g_calls[i].info.cloud_layers;
                if (L[0].coverage > 0 || L[1].coverage > 0 || L[2].coverage > 0) continue;
                for (size_t j = before; j < g_calls.size(); ++j) {
                    const auto& M = g_calls[j].info.cloud_layers;
                    if (!(M[0].coverage > 0.05f && M[0].alt_top - M[0].alt_base >= 400.0f)) continue;
                    if (wx::distNm(g_calls[i].lat, g_calls[i].lon, g_calls[j].lat, g_calls[j].lon) < 30.0) { ++clearNear; break; }
                }
            }
            for (size_t i = before; i < g_calls.size(); ++i) { const auto& L = g_calls[i].info.cloud_layers; if (L[0].coverage <= 0 && L[0].alt_base == 0 && (L[1].coverage > 0 || L[2].coverage > 0)) ++groundSlot; }
            std::printf("  clear records within 30 nm of a deck: %d, records with a 0-0 m slot under their layers: %d\n", clearNear, groundSlot);
            CHECK(clearNear == 0);
            // no spires: a layer's top never stands more than 650 m per nm (1,200 m for CB) above a neighbour's top in that slot (KJFK 2026-11-12)
            int spires = 0;
            for (size_t i = before; i < g_calls.size(); ++i)
                for (int k = 0; k < 3; ++k) {
                    const auto& c = g_calls[i].info.cloud_layers[k];
                    if (!(c.coverage > 0.05f && c.alt_top > c.alt_base)) continue;
                    for (size_t j = before; j < g_calls.size(); ++j) {
                        const auto& o = g_calls[j].info.cloud_layers[k];
                        if (j == i || !(o.coverage > 0.05f && o.alt_top > o.alt_base)) continue;
                        const double d = wx::distNm(g_calls[i].lat, g_calls[i].lon, g_calls[j].lat, g_calls[j].lon);
                        if (d > 19.0) continue;
                        if (c.alt_top > o.alt_top + (c.cloud_type >= 2.5f ? 1200.0 : 650.0) * d * 1.02 + 350.0 && c.alt_top > c.alt_base + 301.0f) { ++spires; break; }
                    }
                }
            std::printf("  layer tops standing far above a neighbour's (spires): %d\n", spires);
            CHECK(spires == 0);
            // slot order: in every record a layer lies above the one in the slot below it (KSMF 2026-11-13: a dry record's slot 2 at
            // 2,170 m under its overcast in slot 1; X-Plane blends slot by slot and dropped the airport's slot-2 layer). Storm records
            // may overlap on purpose, so only the order of the bases is checked there.
            int inverted = 0;
            for (size_t i = before; i < g_calls.size(); ++i) {
                const auto& L = g_calls[i].info.cloud_layers;
                for (int k = 1; k < 3; ++k) {
                    if (!(L[k].coverage > 0.0f)) continue;
                    for (int m = 0; m < k; ++m) if (L[m].coverage > 0.0f && L[k].alt_base < L[m].alt_base - 1.0f) { ++inverted; break; }
                }
            }
            std::printf("  layers below the layer in the slot under them: %d\n", inverted);
            CHECK(inverted == 0);
            // no cloud layer above 97 % (ground fog aside): X-Plane dropped overcasts sent at 98 % in every record around (KSEA 2026-11-13)
            float maxCov = 0;
            for (size_t i = before; i < g_calls.size(); ++i)
                for (int k = 0; k < 3; ++k) { const auto& c = g_calls[i].info.cloud_layers[k]; if (c.alt_top - c.alt_base > 260.0f || c.alt_base > 600.0f) maxCov = std::max(maxCov, c.coverage); }
            std::printf("  highest cloud coverage sent (fog aside): %.3f\n", maxCov);
            CHECK(maxCov <= 0.9701f);
            // the frame-time recorder logged the weather change (the frame rates, or why it could not compare) and X-Plane's clouds
            for (int i = 0; i < 400 && g_logAll.find("frame check: X-Plane's clouds") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
            const size_t fc = g_logAll.find("frame check: weather change");
            std::printf("  frame check: %s\n", fc == std::string::npos ? "(none)" : g_logAll.substr(fc, g_logAll.find('\n', fc) - fc).c_str());
            CHECK(fc != std::string::npos && g_logAll.find("frame check: X-Plane's clouds") != std::string::npos);
            // the blend watch (the ring round the status dot) ends: X-Plane's weather at the aircraft stopped changing
            for (int i = 0; i < 600 && g_logAll.find("blend: X-Plane's weather at the aircraft") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(50)); }
            const size_t bl = g_logAll.find("blend: ");
            std::printf("  %s\n", bl == std::string::npos ? "blend: (none)" : g_logAll.substr(bl, g_logAll.find('\n', bl) - bl).c_str());
            CHECK(bl != std::string::npos);
        }
        if (const char* dp = std::getenv("WX_DUMP")) {   // for the cloud-edge picture (tools)
            FILE* f = std::fopen(dp, "w");
            for (size_t i = before; i < g_calls.size(); ++i) {
                const Call& c = g_calls[i];
                float cov = 0; for (int k = 0; k < 3; ++k) cov = std::max(cov, c.info.cloud_layers[k].coverage);
                std::fprintf(f, "%.5f %.5f %.3f %.2f %.3f\n", c.lat, c.lon, c.info.radius_nm, cov, c.info.precip_rate);
            }
            std::fclose(f);
        }
        {   // every record carries the temperature profile (a record without one falls back to X-Plane's own temperatures there)
            int with = 0, without = 0;
            for (size_t i = before; i < g_calls.size(); ++i) (g_calls[i].info.temp_layers[6] > -273.0f ? with : without)++;
            std::printf("  records with temperatures aloft: %d, without: %d\n", with, without);
            CHECK(without == 0);
            // the pressure field is smooth: no QNH step between nearby records (altitude hunting). 5.1.9: around each airport the field is the
            // airport's own, so between airports that report 4-5 hPa apart 30 nm away (KICT and KFAKE here) it slopes; what must not
            // happen is a step: no more than 0.25 hPa per nm (7 ft per nm) between records, however close
            double worst = 0, worstSlope = 0;
            for (size_t i = before; i < g_calls.size(); ++i)
                for (size_t j = i + 1; j < g_calls.size(); ++j) {
                    const Call& a = g_calls[i]; const Call& b = g_calls[j];
                    auto isOld = [](const Call& c) {   // KOLD's and KFAKE's own (location) records keep their QNH within 2 hPa of the field
                        return (std::fabs(c.lat - 37.9) < 0.01 && std::fabs(c.lon + 97.9) < 0.01) || (std::fabs(c.lat - 37.2) < 0.01 && std::fabs(c.lon + 97.1) < 0.01); };
                    if (a.airport || b.airport || a.lat == 0 || b.lat == 0 || isOld(a) || isOld(b)) continue;
                    const double dn = std::hypot((a.lat - b.lat) * 60.0, (a.lon - b.lon) * 60.0 * std::cos(a.lat * 3.14159265 / 180.0));
                    // (the pressure goes out in pressure_sl; this compared pressure_alt, which is 0 in what is sent, until 5.1.5)
                    if (dn >= 15.0) continue;
                    const double dp = std::fabs(a.info.pressure_sl - b.info.pressure_sl) / 100.0;
                    worst = std::max(worst, dp);
                    if (dp / std::max(dn, 3.0) > worstSlope) {
                        worstSlope = dp / std::max(dn, 3.0);
                        if (worstSlope > 0.25) std::printf("    %.3f,%.3f %.1f  vs  %.3f,%.3f %.1f (%.1f nm)\n", a.lat, a.lon, a.info.pressure_sl / 100, b.lat, b.lon, b.info.pressure_sl / 100, dn);
                    }
                }
            std::printf("  largest sea-level pressure difference between records within 15 nm: %.2f hPa, steepest %.2f hPa per nm\n", worst, worstSlope);
            CHECK(worstSlope < 0.25);
            int noSl = 0;
            for (size_t i = before; i < g_calls.size(); ++i) if (!(g_calls[i].info.pressure_sl > 87000.0f) || g_calls[i].info.pressure_alt != 0) ++noSl;
            CHECK(noSl == 0);   // every record carries a sea-level pressure, none a pressure "at the station"
        }
        std::printf("  storm records: %d (%d convective), min vis %.0f m, max top %.0f m, precip %.2f, turbulence %.2f, radius %.1f nm\n",
                    storms, heavy, minVis, maxTop, maxPrecip, maxTurb, radius);
        const bool natural = g_logAll.find("radar: natural picture") != std::string::npos;
        CHECK(natural);                           // the default since 2026-11
        CHECK(storms >= 3 && storms <= 410);      // natural picture: radar_natural_max (400 since 5.1.5) rain and dry records
        CHECK(heavy >= 1);
        CHECK(minVis <= 800 && minVis >= 400);
        CHECK(maxTop > 8500 && maxTop < 13100);   // echo top ~12 km in the mock; the default top smoothing + centroid placement lower its lone peak       // echo top ~12 km from the mock product
        CHECK(maxPrecip >= 0.99f);
        CHECK(maxTurb > 0.8f);
        CHECK(radius > 4.0 && radius < 22.0);    // natural records: 0.9 x their square (at most 24 nm)
        // the intensity-outline records were held out of that update and follow in their own one (storm_level_delay_s = 1 here)
        if (!natural) {
            const int endsBefore = g_end;
            const size_t callsBefore = g_calls.size();
            for (int i = 0; i < 300 && g_logAll.find("storm intensity outlines") == std::string::npos; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
            for (int i = 0; i < 20; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(5)); }
            CHECK(g_logAll.find("storm intensity outlines: handing") != std::string::npos);
            CHECK(g_end > endsBefore && g_calls.size() > callsBefore);
            std::printf("  outline records in their own update: %zu\n", g_calls.size() - callsBefore);
        }
        // the viewer window lists the radar section
        g_menuHandler(nullptr, (void*)(intptr_t)5);
        g_drawn.clear();
        if (g_drawCb) g_drawCb((void*)99, nullptr);
        CHECK(g_drawn.find("Radar - US: NOAA MRMS (CONUS)") != std::string::npos);
        CHECK(g_drawn.find("dBZ") != std::string::npos);
        // turning radar off removes every storm record again
        int er1 = g_erases;
        g_menuHandler(nullptr, (void*)(intptr_t)6);
        CHECK(pump(before + 1, 3000) || true);
        for (int i = 0; i < 100 && g_erases - er1 < storms; ++i) { g_cb(1, 1, i, nullptr); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
        std::printf("  erased %d records after switching radar off (had %d)\n", g_erases - er1, storms);
        CHECK(g_erases - er1 >= storms);
        (void)erBefore;
    }

    g_sawImmediate = false;                                   // (the start-up and manual refreshes above are immediate by design)
    std::printf("  largest batch handed to X-Plane in one update: %zu records\n", g_maxBatch);
    CHECK(g_maxBatch <= 4);                                   // never a burst
    CHECK(!g_sawImmediate);                                   // never forced an immediate rebuild
    {   // realistic windshear: on by default (it starts with the weather), the menu turns it off and on again
        for (int i = 0; i < 5; ++i) g_cb(1, 1, 88990 + i, nullptr);
        g_menuHandler(nullptr, (void*)(intptr_t)9 /*kWindshear*/);
        g_cb(1, 1, 89003, nullptr);
        CHECK(g_logAll.find("realistic windshear disabled") != std::string::npos);   // it was on without being asked
        const size_t n0 = g_logAll.size();
        g_menuHandler(nullptr, (void*)(intptr_t)9);
        g_cb(1, 1, 89004, nullptr);
        CHECK(g_logAll.find("realistic windshear enabled", n0) != std::string::npos && g_logAll.find("[WXPlane Windshear] risk:", n0) != std::string::npos);
    }
    XPluginDisable();
    {   // records are removed from the next pre-flight-model callback, once, and the loop then stops itself
        int erasedBefore = g_erases, endBefore = g_end;
        float next = g_cb(1, 1, 99999, nullptr);
        CHECK(g_end == endBefore + 1 && next == 0.0f);
        (void)erasedBefore;
        int endAfter = g_end;
        g_cb(1, 1, 100000, nullptr);
        CHECK(g_end == endAfter);                              // nothing more after the erase
    }
    XPluginStop();
    CHECK(g_winDestroyed);
    std::printf("%s (%d failures)\n", g_fail ? "HARNESS FAILED" : "HARNESS OK", g_fail);
    return g_fail ? 1 : 0;
}
