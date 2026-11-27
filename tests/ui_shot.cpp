// Off-line picture of the WXPlane weather window: draws the real UI (src/wxui.cpp) with Dear ImGui and rasterizes ImGui's draw lists
// in software into PNG files, one per tab, so the layout can be checked without X-Plane or a GPU. Also a smoke test: every tab is
// drawn for a few frames with full data, with no data and with mostly empty data.
//   ui_shot <out-dir> [scale]
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <cstring>
#include <string>
#include <vector>

#ifdef WX_UI_PNG
#include <zlib.h>
#endif

#include "imgui.h"
#include "imgui_internal.h"
#include "metar.h"
#include "wxmodel.h"
#include "wxui.h"

using namespace wx;

namespace {

struct Canvas {
    int w, h;
    std::vector<float> rgb;
    Canvas(int W, int H) : w(W), h(H), rgb((size_t)W * H * 3, 0.0f) {}
};

std::vector<unsigned char> g_logo; int g_lw = 0, g_lh = 0;
void raster(Canvas& cv, const ImDrawData* dd, const unsigned char* tex, int tw, int th, float scale) {
    for (int n = 0; n < dd->CmdListsCount; ++n) {
        const ImDrawList* cl = dd->CmdLists[n];
        for (const ImDrawCmd& cmd : cl->CmdBuffer) {
            if (cmd.UserCallback) continue;
            const int cx0 = std::max(0, (int)std::floor(cmd.ClipRect.x * scale)), cy0 = std::max(0, (int)std::floor(cmd.ClipRect.y * scale));
            const int cx1 = std::min(cv.w, (int)std::ceil(cmd.ClipRect.z * scale)), cy1 = std::min(cv.h, (int)std::ceil(cmd.ClipRect.w * scale));
            for (unsigned e = 0; e + 2 < cmd.ElemCount; e += 3) {
                const ImDrawVert* v[3];
                for (int k = 0; k < 3; ++k) v[k] = &cl->VtxBuffer[cmd.VtxOffset + cl->IdxBuffer[cmd.IdxOffset + e + k]];
                float X[3], Y[3];
                for (int k = 0; k < 3; ++k) { X[k] = v[k]->pos.x * scale; Y[k] = v[k]->pos.y * scale; }
                const float area = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
                if (std::fabs(area) < 1e-6f) continue;
                const int x0 = std::max(cx0, (int)std::floor(std::min({X[0], X[1], X[2]}))), x1 = std::min(cx1 - 1, (int)std::ceil(std::max({X[0], X[1], X[2]})));
                const int y0 = std::max(cy0, (int)std::floor(std::min({Y[0], Y[1], Y[2]}))), y1 = std::min(cy1 - 1, (int)std::ceil(std::max({Y[0], Y[1], Y[2]})));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        const float px = x + 0.5f, py = y + 0.5f;
                        float b0 = ((X[1] - px) * (Y[2] - py) - (X[2] - px) * (Y[1] - py)) / area;
                        float b1 = ((X[2] - px) * (Y[0] - py) - (X[0] - px) * (Y[2] - py)) / area;
                        float b2 = 1.0f - b0 - b1;
                        if (b0 < -1e-4f || b1 < -1e-4f || b2 < -1e-4f) continue;
                        float col[4] = {0, 0, 0, 0};
                        for (int k = 0; k < 4; ++k) {
                            const float c0 = ((v[0]->col >> (8 * k)) & 255) / 255.0f, c1 = ((v[1]->col >> (8 * k)) & 255) / 255.0f, c2 = ((v[2]->col >> (8 * k)) & 255) / 255.0f;
                            col[k] = b0 * c0 + b1 * c1 + b2 * c2;
                        }
                        const float u = b0 * v[0]->uv.x + b1 * v[1]->uv.x + b2 * v[2]->uv.x, w = b0 * v[0]->uv.y + b1 * v[1]->uv.y + b2 * v[2]->uv.y;
                        // bilinear sample of the alpha atlas
                        const float fx = u * tw - 0.5f, fy = w * th - 0.5f;
                        const int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
                        const float ax = fx - ix, ay = fy - iy;
                        auto T = [&](int a, int b) { a = std::max(0, std::min(tw - 1, a)); b = std::max(0, std::min(th - 1, b)); return tex[(size_t)b * tw + a] / 255.0f; };
                        const float ta = (T(ix, iy) * (1 - ax) + T(ix + 1, iy) * ax) * (1 - ay) + (T(ix, iy + 1) * (1 - ax) + T(ix + 1, iy + 1) * ax) * ay;
                        float a = col[3] * ta;
                        float tc[3] = {1, 1, 1};
                        if ((intptr_t)cmd.GetTexID() == 2 && g_lw > 0) {   // the logo (RGBA)
                            const int lx = std::max(0, std::min(g_lw - 1, (int)(u * g_lw))), ly = std::max(0, std::min(g_lh - 1, (int)(w * g_lh)));
                            const unsigned char* q = &g_logo[((size_t)ly * g_lw + lx) * 4];
                            for (int k = 0; k < 3; ++k) tc[k] = q[k] / 255.0f;
                            a = col[3] * q[3] / 255.0f;
                        }
                        float* o = &cv.rgb[((size_t)y * cv.w + x) * 3];
                        for (int k = 0; k < 3; ++k) o[k] = o[k] * (1 - a) + col[k] * tc[k] * a;
                    }
            }
        }
    }
}

#ifdef WX_UI_PNG
void be32(std::string& s, uint32_t v) { for (int i = 3; i >= 0; --i) s.push_back((char)((v >> (8 * i)) & 255)); }
void chunk(std::string& png, const char* type, const std::string& data) {
    be32(png, (uint32_t)data.size());
    std::string td = std::string(type, 4) + data;
    png += td;
    be32(png, (uint32_t)crc32(0, (const Bytef*)td.data(), (uInt)td.size()));
}

bool writePng(const Canvas& cv, const std::string& path) {
    std::string raw;
    raw.reserve((size_t)cv.h * (cv.w * 3 + 1));
    for (int y = 0; y < cv.h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < cv.w; ++x)
            for (int k = 0; k < 3; ++k) raw.push_back((char)(unsigned char)std::lround(std::min(1.0f, std::max(0.0f, cv.rgb[((size_t)y * cv.w + x) * 3 + k])) * 255));
    }
    uLongf zn = compressBound(raw.size());
    std::string z(zn, '\0');
    if (compress2((Bytef*)&z[0], &zn, (const Bytef*)raw.data(), raw.size(), 6) != Z_OK) return false;
    z.resize(zn);
    std::string png = "\x89PNG\r\n\x1a\n", ihdr;
    be32(ihdr, (uint32_t)cv.w); be32(ihdr, (uint32_t)cv.h);
    ihdr += std::string("\x08\x02\x00\x00\x00", 5);
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", z);
    chunk(png, "IEND", "");
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(png.data(), 1, png.size(), f);
    std::fclose(f);
    return true;
}
#else
bool writePng(const Canvas&, const std::string&) { return true; }   // no zlib here: the frames are still drawn and rasterized
#endif

Station mk(const char* id, double lat, double lon, double elevM, const char* raw) {
    Station s;
    s.icao = id; s.lat = lat; s.lon = lon; s.elevM = elevM; s.rawMetar = raw;
    parseReport(raw, s.report);
    return s;
}

} // namespace

namespace wx { double uiLocalOffsetForTest(const UiData& d, double lat, double lon); }

int main(int argc, char** argv) {
    const std::string out = argc > 1 ? argv[1] : ".";
    const float scale = argc > 2 ? (float)std::atof(argv[2]) : 1.0f;
    const float W = std::getenv("UI_W") ? (float)std::atof(std::getenv("UI_W")) : 1240, H = std::getenv("UI_H") ? (float)std::atof(std::getenv("UI_H")) : 820;
    const std::time_t now = 1794451800;   // 2026-11-12 02:50Z
    if (std::getenv("UI_EMBED")) uiSetEmbedded(true);   // as on XPTablet's screen: no Pop out tab

    // Boston, 2026-11-12 (from the user's log), with a made-up line of showers to the west so the radar has something to draw
    FetchResult res;
    res.ok = true; res.fetchedAt = now - 70; res.centerLat = 42.36; res.centerLon = -71.01;
    res.stations = {
        mk("KBOS", 42.3606, -71.0106, 6, "KBOS 120154Z 03006KT 10SM OVC200 10/03 A2988 RMK AO2 SLP118"),
        mk("KBED", 42.4700, -71.2890, 40, "KBED 120156Z AUTO 00000KT 10SM CLR 08/02 A2989 RMK AO2"),
        mk("KOWD", 42.1905, -71.1729, 15, "KOWD 120153Z AUTO 36004KT 10SM CLR 08/03 A2989 RMK AO2"),
        mk("KBVY", 42.5842, -70.9165, 33, "KBVY 120153Z AUTO 00000KT 10SM CLR 07/03 A2988 RMK AO2"),
        mk("KLWM", 42.7172, -71.1234, 45, "KLWM 120154Z AUTO 32003KT 10SM CLR 06/01 A2989"),
        mk("KORH", 42.2673, -71.8757, 306, "KORH 120154Z AUTO 31005KT 10SM SCT055 BKN070 06/M01 A2990"),
        mk("KPVD", 41.7240, -71.4282, 17, "KPVD 120151Z AUTO 32004KT 10SM FEW050 09/02 A2989"),
        mk("KEWB", 41.6761, -70.9569, 24, "KEWB 120153Z AUTO 00000KT 4SM -RA BR OVC014 08/06 A2988"),
        mk("KHYA", 41.6693, -70.2804, 16, "KHYA 120156Z AUTO 02008KT 2SM RA BR OVC008 09/08 A2987"),
        mk("KCON", 43.2027, -71.5023, 104, "KCON 120151Z AUTO 00000KT 10SM CLR 03/M01 A2990")};
    res.stations[0].hasAtis = true; res.stations[0].atisLetter = "Y";
    res.stations[0].atisText = "BOS ATIS INFO Y 0154Z. 03006KT 10SM OVC200 10/03 A2988. ILS 22L, DEP 22R. RWY 27 IS AP";
    spreadHighCloud(res.stations, 80.0);
    for (auto& s : res.stations) s.distNm = 0;
    // winds aloft from the log (3x3 GFS points, here all the same profile)
    const double prof[][4] = {{2441, 236, 2, 4}, {4705, 285, 13, -1}, {9793, 267, 24, -7}, {18291, 259, 47, -19}, {23614, 258, 55, -31},
                              {30120, 250, 65, -45}, {34027, 255, 66, -52}, {38638, 255, 80, -57}, {44521, 262, 70, -59}, {52767, 260, 44, -60}, {60059, 274, 30, -62}};
    for (int k = 0; k < 9; ++k) {
        AloftStation a;
        a.id = "GFS" + std::to_string(k); a.model = true; a.located = true;
        a.lat = 41 + k / 3; a.lon = -72 + k % 3;
        for (const auto& p : prof) { AloftLevel L; L.altFt = p[0]; L.hasWind = true; L.dirDeg = p[1]; L.speedKt = p[2]; L.hasTemp = true; L.tempC = p[3]; a.levels.push_back(L); }
        res.aloft.push_back(a);
    }
    {   // NOAA FD stations around Boston, each its own winds (they turn and strengthen with height)
        const struct { const char* id; double lat, lon, dirOff, ktMul; } fd[] = {{"BOS", 42.36, -71.0, 0, 1.0}, {"ALB", 42.75, -73.8, -15, 0.9}, {"ACK", 41.25, -70.06, 10, 1.15},
                                                                              {"PWM", 43.65, -70.31, -25, 0.8}, {"EMI", 41.55, -71.6, 5, 1.05}, {"CON", 43.2, -71.5, -10, 0.85}, {"BDL", 41.94, -72.68, -5, 0.95}};
        for (const auto& q : fd) {
            AloftStation a;
            a.id = q.id; a.located = true; a.lat = q.lat; a.lon = q.lon;
            for (const auto& p : prof) {
                if (p[0] > 39500) break;
                AloftLevel L; L.altFt = p[0]; L.hasWind = true; L.dirDeg = std::fmod(p[1] + q.dirOff + 360, 360); L.speedKt = p[2] * q.ktMul; L.hasTemp = p[0] > 5000; L.tempC = p[3] + q.dirOff * 0.1;
                a.levels.push_back(L);
            }
            res.aloft.push_back(a);
        }
    }
    res.radar.ok = true; res.radar.attempted = true; res.radar.source = "NOAA MRMS (CONUS)"; res.radar.dataTime = now - 240; res.radar.topsFromRadar = true;
    for (int i = 0; i < 26; ++i) {
        RadarCell c;
        c.lat = 41.75 + 0.05 * i + 0.04 * std::sin(i * 1.7); c.lon = -72.30 + 0.035 * i + 0.05 * std::cos(i * 2.3);
        c.dbz = (float)(20 + 5 * ((i * 7) % 6)); c.dbzFine = c.dbz; c.rateMmH = (float)std::pow(10.0, (c.dbz - 23) / 16.0);
        c.topM = 3000 + 250 * (i % 9); c.topKnown = true; c.key = "c" + std::to_string(i);
        res.radar.cells.push_back(c);
    }
    res.radar.echoBlocks = (int)res.radar.cells.size();
    {   // the radar picture for the map (like the natural picture's 1 nm mosaic): the cells' echoes, soft-edged and blended
        RadarResult& R = res.radar;
        R.natural = true; R.cosRef = std::cos(42.0 * 3.14159265358979 / 180.0);
        const double X0 = -73.6 * 60 * R.cosRef, Y0 = 40.6 * 60, g = 1.0;
        R.viewX0 = X0; R.viewY0 = Y0; R.viewG = g; R.viewW = 200; R.viewH = 200;
        R.view.assign(200 * 200, 0);
        for (int j = 0; j < 200; ++j) for (int i = 0; i < 200; ++i) {
            const double X = X0 + (i + 0.5) * g, Y = Y0 + (j + 0.5) * g;
            double best = 0;
            for (const auto& c : R.cells) {
                const double dx = X - c.lon * 60 * R.cosRef, dy = Y - c.lat * 60, sg = 3.2;
                const double w = std::exp(-(dx * dx + dy * dy) / (2 * sg * sg));
                best = std::max(best, c.dbz * (0.55 + 0.45 * w) * (w > 0.12 ? 1.0 : w / 0.12));
            }
            R.view[(size_t)j * 200 + i] = (unsigned char)std::min(255.0, std::round(best * 3));
        }
    }
    res.services = {
        {"NOAA Aviation Weather Center", "METARs", SvcState::Ok, "40 report(s)", now - 70},
        {"D-ATIS (clowd.io)", "ATIS", SvcState::Ok, "1 airport(s)", now - 70},
        {"Open-Meteo (NOAA GFS)", "winds and temperatures aloft", SvcState::Ok, "9 model point(s), downloaded 02:05Z", now - 2700},
        {"Open-Meteo (NOAA GFS)", "clouds aloft, open-water weather", SvcState::Ok, "9 model point(s), downloaded 02:20Z", now - 1800},
        {"NOAA MRMS", "radar storms (US)", SvcState::Ok, "CONUS, valid 02:46Z", now - 70},
        {"EUMETNET OPERA", "radar storms (Europe)", SvcState::NotHere, "outside Europe", 0}};
    Config cfg;

    UiData d;
    d.res = &res; d.haveData = true; d.cfg = &cfg; d.now = now;
    d.cloudLookAvailable = true;   // 5.1.10: X-Plane has the cloud lighting controls (the Settings tab's brightness slider)
    d.havePos = true; d.lat = 42.3606; d.lon = -71.0106; d.altFt = 22; d.trackDeg = 220; d.headingDeg = 220;
    d.nextUpdateS = 192;
    d.extraServices = {{"NOAA Aviation Weather Center", "pilot reports", SvcState::Degraded, "5 report(s), downloaded 02:40Z; failed: PIREPs: HTTP 502;", now - 600},
                       {"NOAA GTGN", "turbulence (US)", SvcState::Ok, "analysis 02:30Z", now - 1200},
                       {"ECMWF Open Data", "turbulence (outside the US)", SvcState::NotHere, "GTGN covers this area", 0}};
    d.haveG = true; d.gNormal = 1.04f;
    d.turbOn = true; d.turbEdr = 0.055; d.turbSource = "GTGN"; d.turbData = "GTGN 02:30Z";
    const double alts[] = {1000, 2000, 3000, 4500, 6000, 9000, 12000, 18000, 24000, 30000, 34000, 39000, 45000};
    const double edrs[] = {0.06, 0.07, 0.05, 0.04, 0.03, 0.05, 0.08, 0.10, 0.14, 0.19, 0.12, 0.07, 0.04};
    for (int k = 0; k < 13; ++k) d.turbProfile.push_back({alts[k], edrs[k], true});
    auto snap = std::make_shared<hz::Snapshot>();
    snap->fetched = now - 600;
    const char* ints[] = {"LGT", "", "MOD", "LGT-MOD", "NEG"};
    for (int k = 0; k < 5; ++k) { hz::Pirep p; p.lat = 42 + 0.4 * k; p.lon = -72 + 0.5 * k; p.altFt = 9000 + 6000 * k; p.intensity = ints[k]; p.urgent = k == 2; p.kind = "PIREP"; p.tbType = k == 2 ? "CAT" : ""; p.baseFt = k == 2 ? 19000 : -1; p.topFt = k == 2 ? 23000 : -1; p.acType = k % 2 ? "B738" : "A321"; p.obsTime = now - 900 * (k + 1); p.raw = std::string(k == 2 ? "UUA" : "UA") + " /OV ORW270020/TM 0215/FL" + std::to_string((int)(p.altFt / 100)) + "/TP " + p.acType + "/TB " + std::string(ints[k]); snap->pireps.push_back(p); }
    {   // reports without turbulence: icing, sky and weather, wind and temperature
        hz::Pirep a; a.lat = 42.9; a.lon = -71.6; a.altFt = 7000; a.kind = "PIREP"; a.acType = "DH8D"; a.obsTime = now - 1200; a.icing = "MOD RIME FL060-FL080";
        a.raw = "UA /OV MHT180010/TM 0230/FL070/TP DH8D/IC MOD RIME 060-080"; snap->pireps.push_back(a);
        hz::Pirep b; b.lat = 41.9; b.lon = -70.6; b.altFt = 3000; b.kind = "PIREP"; b.acType = "C172"; b.obsTime = now - 2400; b.sky = "OVC 025"; b.wx = "-RA";
        b.raw = "UA /OV PVC270015/TM 0210/FL030/TP C172/SK OVC025/WX -RA"; snap->pireps.push_back(b);
        for (int k = 0; k < 9; ++k) {   // more reports than the home page's list can show at once (it scrolls, in whole rows)
            hz::Pirep q; q.lat = 41.2 + 0.31 * k; q.lon = -73.4 + 0.27 * k; q.altFt = 4000 + 3500 * k; q.kind = "PIREP"; q.acType = k % 2 ? "CRJ9" : "B39M";
            q.obsTime = now - 300 * (k + 2); q.intensity = k % 3 == 0 ? "LGT" : (k % 3 == 1 ? "NEG" : "LGT-MOD");
            q.raw = "UA /OV BDL" + std::to_string(100 + k) + "/TM 0220/FL" + std::to_string((int)(q.altFt / 100)) + "/TP " + q.acType + "/TB " + q.intensity;
            snap->pireps.push_back(q);
        }
        hz::Pirep c; c.lat = 42.6; c.lon = -72.4; c.altFt = 35000; c.kind = "AIREP"; c.acType = "B763"; c.obsTime = now - 300; c.windDir = 255; c.windKt = 82; c.tempC = -54;
        c.raw = "ARP UAL123 4236N 07224W 0245 F350 MS54 255/082KT"; snap->pireps.push_back(c);
    }
    {   // advisories around Boston: a convective SIGMET line, a turbulence SIGMET, AIRMETs for IFR and icing
        hz::Advisory c; c.cls = hz::Advisory::Convective; c.hazard = "CONVECTIVE"; c.name = "Convective SIGMET 12E"; c.line = false;
        c.raw = "CONVECTIVE SIGMET 12E\nVALID UNTIL 0455Z\nMA CT NY\nFROM 20W ALB-30N BDL-40W PVD-20W ALB\nAREA EMBD TS MOV FROM 24025KT. TOPS TO FL380.";
        c.from = now - 1200; c.to = now + 6000; c.topFt = 38000; c.movement = "MOV 240 25 KT";
        c.pts = {{42.7, -73.9}, {42.3, -72.4}, {41.7, -72.0}, {41.6, -73.2}, {42.7, -73.9}};
        hz::Advisory t; t.cls = hz::Advisory::Sigmet; t.hazard = "TURB"; t.name = "SIGMET UNIFORM 3"; t.from = now - 3600; t.to = now + 7200; t.baseFt = 24000; t.topFt = 38000;
        t.raw = "SIGMET UNIFORM 3 VALID UNTIL 0600Z\nME NH VT MA\nOCNL SEV TURB BTN FL240 AND FL380."; t.pts = {{44.5, -72.5}, {44.6, -69.0}, {43.2, -68.8}, {42.9, -71.8}, {44.5, -72.5}};
        hz::Advisory i; i.cls = hz::Advisory::Airmet; i.hazard = "ICE"; i.name = "G-AIRMET ZULU ICE"; i.from = now - 600; i.to = now + 10000; i.baseFt = 8000; i.topFt = 18000;
        i.pts = {{43.8, -74.5}, {43.9, -70.5}, {42.6, -70.0}, {41.4, -71.0}, {41.2, -74.2}, {43.8, -74.5}};
        hz::Advisory r; r.cls = hz::Advisory::Airmet; r.hazard = "IFR"; r.name = "G-AIRMET SIERRA IFR"; r.qualifier = "CIG BLW 010/VIS BLW 3SM BR"; r.from = now - 600; r.to = now + 10000; r.baseFt = 0;
        r.pts = {{41.9, -70.9}, {41.9, -69.8}, {41.3, -69.8}, {41.3, -70.9}, {41.9, -70.9}};
        snap->advisories = {i, r, t, c};
    }
    d.reports = snap;
    for (int gy = 0; gy < 25; ++gy)
        for (int gx = 0; gx < 25; ++gx) {
            const double la = d.lat + (gy - 12) * 0.2, lo = d.lon + (gx - 12) * 0.27;
            const double e = 0.05 + 0.3 * std::exp(-((la - 43.2) * (la - 43.2) + (lo + 72.5) * (lo + 72.5) * 0.4) / 0.5);
            d.turbGrid.push_back({la, lo, e});
        }
    d.turbGridDLat = 0.2; d.turbGridDLon = 0.27;
    d.haveLocalOffset = true; d.localOffsetS = -5 * 3600;   // Boston in November: EST
    {   // the clouds sent to X-Plane: a mid-level deck with gaps, a deep band along the storm line, low stratus to the south-east
        auto g = std::make_shared<UiCloudGrid>();
        g->nx = g->ny = 61; g->dLat = 0.1; g->dLon = 0.134; g->lat0 = 42.36 - 30 * g->dLat; g->lon0 = -71.0 - 30 * g->dLon;
        g->n.assign((size_t)g->nx * g->ny, 0); g->layers.assign((size_t)g->nx * g->ny * 3, UiCloudLayer{});
        for (int iy = 0; iy < g->ny; ++iy)
            for (int ix = 0; ix < g->nx; ++ix) {
                const double la = g->lat0 + iy * g->dLat, lo = g->lon0 + ix * g->dLon;
                const size_t c = (size_t)iy * g->nx + ix;
                int n = 0;
                auto add = [&](float b, float t, float cv, float ty) { if (n < 3 && cv > 0.02f) g->layers[c * 3 + n++] = UiCloudLayer{b, t, cv, ty}; };
                const double nz = std::sin(la * 7.1) * std::cos(lo * 5.3) + 0.6 * std::sin(la * 13.0 + lo * 9.0);
                const double dl = (la - 41.75) - (lo + 72.30) * (1.3 / 0.9);   // distance from the storm line (rough)
                if (std::fabs(dl) < 0.45 && la > 41.5 && la < 43.3) add(2500, (float)(33000 - 30000 * std::fabs(dl)), 0.95f, 3);
                if (nz > -0.4) add(15000, (float)(20500 + 2500 * nz), (float)std::min(1.0, 0.55 + 0.3 * nz), 1);
                if (la < 42.0 && lo > -71.2) add(800, 3800, 0.9f, 1);
                g->n[c] = (unsigned char)n;
            }
        d.clouds = g;
    }
    d.wsOn = true;

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;   // as the plugin's renderer (xpimgui.cpp): large draw lists split
    io.DisplaySize = ImVec2(W, H);
    uiStyle();
    UiFonts f = uiLoadFonts(scale);
    unsigned char* tex = nullptr;
    int tw = 0, th = 0;
    io.Fonts->GetTexDataAsAlpha8(&tex, &tw, &th);
    io.Fonts->SetTexID((ImTextureID)1);
    if (uiLogoRgba(g_logo, g_lw, g_lh)) { f.logo = (void*)(intptr_t)2; f.logoAspect = (float)g_lw / (float)g_lh; }

    const char* names[] = {"overview", "airports", "radar", "winds", "turbulence", "services", "settings"};
    int frames = 0;
    for (int tab = 0; tab < 7; ++tab) {
        // the Turbulence tab: 30 s of a bumpy ride first, so its g meter shows a trace (light chop with a few jolts)
        const int nfr = tab == 4 ? 930 : 3;
        for (int fr = 0; fr < nfr; ++fr) {
            if (tab == 4) {
                const double t = fr / 30.0;
                d.haveG = true;
                d.gNormal = (float)(1.0 + 0.06 * std::sin(t * 7.3) + 0.04 * std::sin(t * 13.1 + 1.0) + 0.03 * std::sin(t * 23.7)
                                    + 0.22 * std::exp(-std::pow((t - 11.0) / 0.35, 2)) - 0.17 * std::exp(-std::pow((t - 11.8) / 0.3, 2))
                                    + 0.15 * std::exp(-std::pow((t - 22.5) / 0.4, 2)));
            }
            io.DeltaTime = 1.0f / 30.0f;
            io.AddMousePosEvent(-1000, -1000);
            ImGui::NewFrame();
            d.forceTab = fr == 0 ? tab : -1;
            UiActions act;
            uiDraw(d, f, W, H, false, act);
            ImGui::Render();
            ++frames;
        }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        const std::string p = out + "/ui_" + names[tab] + ".png";
        if (!writePng(cv, p)) { std::printf("cannot write %s\n", p.c_str()); return 1; }
        std::printf("wrote %s\n", p.c_str());
    }
    // the wind dial turned with the aircraft: KBOS 030/06 on a heading of 220 (runway 22) and of 040
    res.stations[0].report.gustKt = 17;   // a gusty wind, so the dial shows the gusts (blue)
    for (double hdg : {220.0, 40.0}) {
        d.headingDeg = hdg;
        for (int fr = 0; fr < 3; ++fr) {
            io.DeltaTime = 1.0f / 30.0f;
            ImGui::NewFrame();
            d.forceTab = fr == 0 ? 0 : -1;
            d.forceDial = 1;
            UiActions act;
            uiDraw(d, f, W, H, false, act);
            ImGui::Render();
            ++frames;
        }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        const std::string p = out + "/ui_dial_hdg" + std::to_string((int)hdg) + ".png";
        (void)0;
        if (!writePng(cv, p)) return 1;
        std::printf("wrote %s\n", p.c_str());
    }
    res.stations[0].report.gustKt = 0;
    // the radar tab heading up with every layer on (the rotation eases in: run frames until it has arrived)
    d.headingDeg = 220; d.forceDial = 1; d.forceLayers = 7; d.forcePirep = 2; d.forceAdv = 1;
    for (int fr = 0; fr < 40; ++fr) {
        io.DeltaTime = 1.0f / 30.0f;
        ImGui::NewFrame();
        d.forceTab = fr == 0 ? 2 : -1;
        UiActions act;
        uiDraw(d, f, W, H, false, act);
        ImGui::Render();
        ++frames;
    }
    {
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        if (!writePng(cv, out + "/ui_radar_layers.png")) return 1;
        std::printf("wrote %s\n", (out + "/ui_radar_layers.png").c_str());
    }
    d.forceDial = 0; d.forceLayers = 1; d.forcePirep = -1; d.forceAdv = 0;
    // winds aloft and clouds at FL180 (the altitude slider), one wind barb decoded; then clouds alone low down
    // (pass 2: the surface - SFC: airport winds and the lowest clouds, one airport's wind decoded)
    d.magVarEast = -14.5;   // Boston: 14.5 degrees west
    for (int pass = 0; pass < 4; ++pass) {   // pass 3: the composite (all altitudes), turbulence, clouds and the strongest winds
        d.forceLayers = pass == 0 ? 5 : (pass == 1 ? 3 : (pass == 3 ? 3 : 1)); d.forceAloftLayers = pass == 1 ? 2 : 3;   // pass 0: pilot reports too, two windows open
        d.forcePirep = pass == 0 ? 2 : -1; d.forceMapAltFt = pass == 0 ? 18000 : (pass == 1 ? 3000 : -1);
        d.forceMapMode = pass == 2 ? 2 : (pass == 3 ? 3 : -1);
        for (int fr = 0; fr < 40; ++fr) {
            d.forceWindSel = (pass == 0 && fr == 0) ? 9 : ((pass == 2 && fr == 20) ? 3 : ((pass == 3 && fr == 36) ? 9 : -1));
            io.DeltaTime = 1.0f / 30.0f;
            ImGui::NewFrame();
            d.forceTab = fr == 0 ? 2 : -1;
            UiActions act;
            uiDraw(d, f, W, H, false, act);
            ImGui::Render();
            ++frames;
        }
        d.forceWindSel = -1;
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        const std::string p = out + (pass == 0 ? "/ui_map_aloft.png" : (pass == 1 ? "/ui_map_clouds_low.png" : (pass == 2 ? "/ui_map_sfc.png" : "/ui_map_composite.png")));
        if (!writePng(cv, p)) return 1;
        std::printf("wrote %s\n", p.c_str());
    }
    d.forceAloftLayers = 0; d.forceMapAltFt = -1; d.forceMapMode = 1; d.forceLayers = 1; d.forcePirep = -1;
    // the time zone lines, zoomed out and moved west of the aircraft: the + in the middle, local time there
    d.forceAloftLayers = 4; d.forceRange = 8; d.forcePanEastNm = -420; d.forcePanNorthNm = 60; d.forceLocalTime = 1;
    for (int fr = 0; fr < 40; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = fr == 0 ? 2 : -1; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
    {
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        if (!writePng(cv, out + "/ui_map_tz.png")) return 1;
        std::printf("wrote %s\n", (out + "/ui_map_tz.png").c_str());
    }
    {   // in July over Arizona: its line to Utah and New Mexico, the Navajo Nation's edge and the Hopi Reservation are drawn (no daylight time)
        UiData z = d;
        z.lat = 35.2; z.lon = -111.6; z.now = 1782907200; z.forcePanEastNm = 0; z.forcePanNorthNm = 0; z.forceRange = 7;
        for (int fr = 0; fr < 20; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); z.forceTab = fr == 0 ? 2 : -1; UiActions act; uiDraw(z, f, W, H, false, act); ImGui::Render(); ++frames; }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        if (!writePng(cv, out + "/ui_map_tz_arizona.png")) return 1;
        std::printf("wrote %s\n", (out + "/ui_map_tz_arizona.png").c_str());
    }
    {   // the world METARs (map only): zoomed out to 1280 nm, every airport with a current METAR as a small dot by flight category
        auto world = std::make_shared<std::vector<Station>>();
        const char* kinds[4] = {"XXXX 171800Z 27010KT 9999 FEW040 15/08 Q1015", "XXXX 171800Z 27010KT 4000 BR BKN025 15/08 Q1015",
                                "XXXX 171800Z 27010KT 2000 BR OVC006 15/08 Q1015", "XXXX 171800Z 27010KT 0400 FG VV001 15/08 Q1015"};
        unsigned seed = 12345;
        auto rnd = [&]() { seed = seed * 1103515245u + 12345u; return (seed >> 8) / 16777216.0; };
        for (int i = 0; i < 3000; ++i) {
            Station st;
            st.icao = "W" + std::to_string(1000 + i);
            st.lat = 15 + rnd() * 50; st.lon = -130 + rnd() * 80;
            st.rawMetar = kinds[(int)(rnd() * 4) & 3];
            parseReport(st.rawMetar, st.report);
            world->push_back(st);
        }
        UiData z = d;
        z.worldStations = world;
        // and the whole radar mosaic, coarse, beyond the loaded area: a few rain areas across the US
        FetchResult r2 = *d.res;
        {
            auto m = std::make_shared<RadarMosaic>();
            m->lat0 = 54.975; m->lon0 = -129.975; m->dLat = m->dLon = 0.05; m->ni = 1400; m->nj = 700;
            m->v.assign((size_t)m->ni * m->nj, 0);
            const double blobs[][4] = {{33, -97, 2.5, 50}, {41, -88, 1.8, 40}, {30, -84, 3.0, 35}, {46, -100, 2.0, 30}, {38, -77, 1.2, 45}};
            for (int j = 0; j < m->nj; ++j)
                for (int i = 0; i < m->ni; ++i) {
                    const double la = m->lat0 - j * m->dLat, lo = m->lon0 + i * m->dLon;
                    double z = 0;
                    for (const auto& b : blobs) {
                        const double dd = std::hypot((la - b[0]) / b[2], (lo - b[1]) / (b[2] * 1.6));
                        if (dd < 1) z = std::max(z, b[3] * (1 - dd * dd) + 10 * std::sin(la * 7 + lo * 5) * (1 - dd));
                    }
                    m->v[(size_t)j * m->ni + i] = (unsigned char)std::max(0.0, std::min(255.0, z * 3));
                }
            r2.radar.mosaic = m;
        }
        z.res = &r2;
        z.forceAloftLayers = 0; z.forceRange = 10; z.forcePanEastNm = 0; z.forcePanNorthNm = 0; z.forceLocalTime = 0;
        {
            for (int fr = 0; fr < 40; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); z.forceTab = fr == 0 ? 2 : -1; UiActions act; uiDraw(z, f, W, H, false, act); ImGui::Render(); ++frames; }
            Canvas cv((int)(W * scale), (int)(H * scale));
            raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
            if (!writePng(cv, out + "/ui_map_world.png")) return 1;
            std::printf("wrote %s\n", (out + "/ui_map_world.png").c_str());
        }
        // and the far field: model winds and cloud cover on a 10-degree grid, pilot reports, Europe's radar (pan east over the Atlantic)
        auto farData = std::make_shared<FarData>();
        farData->gridDeg = 10;
        for (int la = 10; la <= 70; la += 10)
            for (int lo = -140; lo <= 40; lo += 10) {
                AloftStation a; a.id = "m"; a.model = true; a.located = true; a.lat = la; a.lon = lo;
                for (int ft = 3000; ft <= 45000; ft += 3000) {
                    AloftLevel L; L.altFt = ft; L.hasWind = true; L.dirDeg = std::fmod(250 + la * 2 + lo * 0.5 + 360, 360); L.speedKt = 10 + ft / 600.0 + (la % 20);
                    L.hasTemp = true; L.tempC = 15 - ft / 500.0;
                    a.levels.push_back(L);
                }
                farData->aloft.push_back(a);
                FarData::Cloud c; c.lat = la; c.lon = lo; c.low = 0.2 + 0.6 * std::fabs(std::sin(la * 0.3 + lo * 0.1)); c.mid = c.low * 0.7; c.high = 0.4;
                farData->clouds.push_back(c);
            }
        for (int i = 0; i < 12; ++i) { hz::Pirep p; p.lat = 35 + i * 2; p.lon = -40 + i * 5; p.altFt = 35000; p.intensity = i % 3 ? "LGT" : "MOD"; p.raw = "UA /OV TEST" + std::to_string(i); p.obsTime = 1000 + i; p.urgent = i == 5; farData->pireps.push_back(p); }
        {
            auto m = std::make_shared<RadarMosaic>();
            m->lat0 = 72; m->lon0 = -12; m->dLat = m->dLon = 0.03; m->ni = 1500; m->nj = 1000;
            m->v.assign((size_t)m->ni * m->nj, 0);
            for (int j = 0; j < m->nj; ++j)
                for (int i = 0; i < m->ni; ++i) {
                    const double la = m->lat0 - j * m->dLat, lo = m->lon0 + i * m->dLon;
                    const double dd = std::hypot((la - 51) / 3.0, (lo - 5) / 5.0);
                    if (dd < 1) m->v[(size_t)j * m->ni + i] = (unsigned char)std::min(255.0, (45 * (1 - dd * dd)) * 3);
                }
            farData->radar = m;
        }
        z.farView = farData;
        z.forceAloftLayers = 3; z.forceLayers = 1 | 4; z.forceRange = 11; z.forcePanEastNm = 1700; z.forcePanNorthNm = 300; z.forceMapAltFt = 30000; z.forceMapMode = -1;
        {
            for (int fr = 0; fr < 40; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); z.forceTab = fr == 0 ? 2 : -1; UiActions act; uiDraw(z, f, W, H, false, act); ImGui::Render(); ++frames; }
            Canvas cv((int)(W * scale), (int)(H * scale));
            raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
            if (!writePng(cv, out + "/ui_map_far.png")) return 1;
            std::printf("wrote %s\n", (out + "/ui_map_far.png").c_str());
        }
        {   // the AviTab tab: the map alone on AviTab's screen (1000 units across, below AviTab's header)
            const float TW = 1000, TH = 1000 * 0.6f * (1 - 0.068f);
            z.forceRange = 9;
            for (int fr = 0; fr < 40; ++fr) { io.DeltaTime = 1.0f / 30.0f; io.DisplaySize = ImVec2(TW, TH); ImGui::NewFrame(); UiActions act; uiDrawTablet(z, f, TW, TH, act); ImGui::Render(); ++frames; }
            Canvas cv((int)(TW * scale), (int)(TH * scale));
            raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
            io.DisplaySize = ImVec2(W, H);
            if (!writePng(cv, out + "/ui_tablet.png")) return 1;
            std::printf("wrote %s\n", (out + "/ui_tablet.png").c_str());
        }
        z.forceLayers = -1; z.forceMapAltFt = -1;
    }
    d.forceAloftLayers = 0; d.forceRange = 6; d.forcePanEastNm = d.forcePanNorthNm = 0; d.forceLocalTime = 0;   // back to 80 nm, on the aircraft
    for (int fr = 0; fr < 2; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
    d.forceLocalTime = -1; d.forceRange = -1;
    // a full reset: the countdown in the header
    d.loadingS = 83; d.loadingWhat = "Loading weather";
    for (int fr = 0; fr < 3; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = fr == 0 ? 0 : -1; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
    {
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        if (!writePng(cv, out + "/ui_loading.png")) return 1;
        std::printf("wrote %s\n", (out + "/ui_loading.png").c_str());
    }
    {   // before the first weather: the tabs stay (waiting), and a download past its usual time shows the time it has taken
        const bool had = d.haveData; const auto keepRes = d.res;
        d.haveData = false; d.res = nullptr; d.loadingS = 66; d.loadingSlowS = 47;
        d.status1 = "Downloading NOAA weather..."; 
        for (int fr = 0; fr < 3; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = fr == 0 ? 2 : -1; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        if (!writePng(cv, out + "/ui_waiting.png")) return 1;
        std::printf("wrote %s\n", (out + "/ui_waiting.png").c_str());
        d.haveData = had; d.res = keepRes; d.loadingSlowS = -1; d.status1.clear();
    }
    d.loadingS = -1;
    // X-Plane's real weather on: the warning over a locked window; then the weather off: the settings greyed out
    for (int pass = 0; pass < 2; ++pass) {
        d.xpRealWeather = pass == 0;
        Config off = cfg; off.enabled = false;
        if (pass == 1) d.cfg = &off;
        for (int fr = 0; fr < 3; ++fr) {
            io.DeltaTime = 1.0f / 30.0f;
            ImGui::NewFrame();
            d.forceTab = fr == 0 ? (pass == 0 ? 0 : 6) : -1;
            UiActions act;
            uiDraw(d, f, W, H, false, act);
            ImGui::Render();
            ++frames;
        }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        const std::string p = out + (pass == 0 ? "/ui_realweather.png" : "/ui_settings_off.png");
        if (!writePng(cv, p)) return 1;
        std::printf("wrote %s\n", p.c_str());
        d.cfg = &cfg;
    }
    d.xpRealWeather = false;
    // a newer WXPlane on the SkunkCrafts Updater: the yellow notice over the window, with its Dismiss button; then the blend ring
    // round the status dot at 64 %
    for (int pass = 0; pass < 2; ++pass) {
        d.updateVersion = pass == 0 ? "5.1.11" : ""; d.blendProgress = pass == 1 ? 0.64f : -1.0f;
        for (int fr = 0; fr < 3; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = fr == 0 ? 0 : -1; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        const std::string p = out + (pass == 0 ? "/ui_update_notice.png" : "/ui_blend_ring.png");
        if (!writePng(cv, p)) return 1;
        std::printf("wrote %s\n", p.c_str());
    }
    d.updateVersion.clear(); d.blendProgress = -1.0f;
    // another turbulence add-on running: the caution over the Turbulence tab (its controls locked), the setting greyed out
    d.turbConflict = "XPRealisticPro"; d.xprRunning = true;   // with the "Turbulence with XPRealistic" row on the Settings tab
    for (int pass = 0; pass < 2; ++pass) {
        for (int fr = 0; fr < 3; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = fr == 0 ? (pass == 0 ? 4 : 6) : -1; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        const std::string p = out + (pass == 0 ? "/ui_turb_conflict.png" : "/ui_settings_conflict.png");
        if (!writePng(cv, p)) return 1;
        std::printf("wrote %s\n", p.c_str());
    }
    d.turbConflict.clear(); d.xprRunning = false;
    {   // turbulence & windshear switched off: the home page says so, the Turbulence tab fades out
        Config nt = cfg; nt.realisticTurbulence = false; nt.windshear = false;
        d.cfg = &nt; d.turbOn = false; d.wsOn = false;
        for (int fr = 0; fr < 20; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = fr == 0 ? 0 : -1; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
        Canvas cv((int)(W * scale), (int)(H * scale));
        raster(cv, ImGui::GetDrawData(), tex, tw, th, scale);
        if (!writePng(cv, out + "/ui_turb_off.png")) return 1;
        std::printf("wrote %s\n", (out + "/ui_turb_off.png").c_str());
        d.cfg = &cfg; d.turbOn = true; d.wsOn = true;
        for (int fr = 0; fr < 10; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
    }
    // the altitude slider's value box never covers the map: every altitude (the widest labels too), SFC and ALL, at several window widths
    {
        extern float g_testMapRight, g_testAltBoxLeft;
        int overlaps = 0, checks = 0;
        const float widths[] = {W, 1500, 1100, 900, 700};
        const float alts[] = {0, 900, 9900, 10000, 17900, 18000, 45000, 60000};
        for (float ww : widths)
            for (int m = 0; m < 10; ++m) {
                d.forceMapMode = m < 8 ? -1 : (m == 8 ? 2 : 3); d.forceMapAltFt = m < 8 ? alts[m] : -1;
                for (int fr = 0; fr < 30; ++fr) { io.DeltaTime = 1.0f / 30.0f; io.DisplaySize = ImVec2(ww, H); ImGui::NewFrame(); d.forceTab = fr == 0 ? 1 : -1; UiActions act; uiDraw(d, f, ww, H, false, act); ImGui::Render(); ++frames; }
                ++checks;
                if (g_testAltBoxLeft < g_testMapRight + 2) { ++overlaps; std::printf("altitude box over the map: width %.0f, case %d (box %.1f, map %.1f)\n", ww, m, g_testAltBoxLeft, g_testMapRight); }
            }
        d.forceMapMode = 1; d.forceMapAltFt = -1; io.DisplaySize = ImVec2(W, H);
        for (int fr = 0; fr < 2; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; }
        if (overlaps) { std::printf("UI: %d altitude box overlap(s) of %d\n", overlaps, checks); return 1; }
        std::printf("altitude box clear of the map in %d cases\n", checks);
    }
    // local time on the map (2026-11-14): a point across a time zone line near the aircraft shows its own zone, not the aircraft's
    {
        UiData z = d;
        z.havePos = true; z.lat = 41.79; z.lon = -87.75;   // Chicago Midway, Central time
        z.haveLocalOffset = true; z.localOffsetS = -6 * 3600.0;   // X-Plane's time there (CST)
        z.now = 1794680000;   // 2026-11-14: standard time
        const double chi = wx::uiLocalOffsetForTest(z, 41.9, -87.6), ind = wx::uiLocalOffsetForTest(z, 39.77, -86.16);
        std::printf("local time on the map: Chicago %+.1f h, Indianapolis (140 nm away, Eastern) %+.1f h\n", chi / 3600.0, ind / 3600.0);
        if (chi != -6 * 3600.0 || ind != -5 * 3600.0) { std::printf("UI: local time on the map: wrong zone across the line\n"); return 1; }
        // the same standard zone, another summer clock: aircraft at Phoenix in July (MST, UTC-7), Albuquerque 290 nm and Gallup 190 nm
        // away keep daylight time (MDT, UTC-6) - within 250 nm X-Plane's time was used for the whole standard zone (2026-11-14 review)
        UiData az = z;
        az.lat = 33.43; az.lon = -112.01; az.localOffsetS = -7 * 3600.0; az.now = 1782907200;
        const double phx = wx::uiLocalOffsetForTest(az, 33.5, -112.0), gup = wx::uiLocalOffsetForTest(az, 35.53, -108.74);
        std::printf("local time on the map in July: Phoenix %+.1f h, Gallup NM (190 nm away) %+.1f h\n", phx / 3600.0, gup / 3600.0);
        if (phx != -7 * 3600.0 || gup != -6 * 3600.0) { std::printf("UI: local time on the map: Arizona's clock shown in New Mexico\n"); return 1; }
    }
    // map windows: never on one of the map's buttons, and dragging one onto another (or onto a button) only slides it up to them,
    // it never overlaps them, and no window closes ("max popups")
    {
        extern int g_testPopups, g_testPopupTouches, g_testKeepOuts;
        extern float g_testPopupRect[8][4], g_testKeepOut[8][4];
        auto frame = [&](int tab) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = tab; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); ++frames; };
        d.forceLayers = 5; d.forceAloftLayers = 3; d.forceMapAltFt = 18000;
        for (int fr = 0; fr < 40; ++fr) { d.forcePirep = fr == 3 ? 2 : -1; d.forceWindSel = fr == 3 ? 9 : -1; frame(fr == 0 ? 2 : -1); }
        d.forcePirep = -1; d.forceWindSel = -1;
        int bad = 0;
        const int n0 = g_testPopups;
        if (n0 < 2) { std::printf("map windows: expected 2 open, %d\n", n0); bad++; }
        if (g_testPopupTouches) { std::printf("map windows: %d touch after opening\n", g_testPopupTouches); bad++; }
        // drag the first window to the second one's centre, then to every map button, then back
        std::vector<ImVec2> goals;
        if (n0 >= 2) goals.push_back(ImVec2((g_testPopupRect[1][0] + g_testPopupRect[1][2]) * 0.5f, (g_testPopupRect[1][1] + g_testPopupRect[1][3]) * 0.5f));
        for (int k = 0; k < g_testKeepOuts; ++k) goals.push_back(ImVec2((g_testKeepOut[k][0] + g_testKeepOut[k][2]) * 0.5f, (g_testKeepOut[k][1] + g_testKeepOut[k][3]) * 0.5f));
        for (const ImVec2& goal : goals) {
            if (g_testPopups < 1) break;
            const ImVec2 grab(g_testPopupRect[0][0] + 3, (g_testPopupRect[0][1] + g_testPopupRect[0][3]) * 0.5f);
            io.AddMousePosEvent(grab.x, grab.y); frame(-1);
            io.AddMouseButtonEvent(0, true); frame(-1);
            for (int st = 1; st <= 30; ++st) {
                io.AddMousePosEvent(grab.x + (goal.x - grab.x) * st / 30.0f, grab.y + (goal.y - grab.y) * st / 30.0f);
                frame(-1);
                if (g_testPopupTouches || g_testPopups != n0) { std::printf("map windows: dragging toward %.0f,%.0f: %d shown, %d touching\n", goal.x, goal.y, g_testPopups, g_testPopupTouches); bad++; break; }
            }
            io.AddMouseButtonEvent(0, false); frame(-1); frame(-1);
            if (std::getenv("UI_DBG")) std::printf("dbg after drag to %.0f,%.0f: shown %d, r0 %.0f,%.0f-%.0f,%.0f r1 %.0f,%.0f-%.0f,%.0f\n", goal.x, goal.y, g_testPopups, g_testPopupRect[0][0], g_testPopupRect[0][1], g_testPopupRect[0][2], g_testPopupRect[0][3], g_testPopupRect[1][0], g_testPopupRect[1][1], g_testPopupRect[1][2], g_testPopupRect[1][3]);
            if (g_testPopupTouches || g_testPopups != n0) { std::printf("map windows: after the drag: %d shown, %d touching\n", g_testPopups, g_testPopupTouches); bad++; }
        }
        io.AddMousePosEvent(-1000, -1000); frame(-1);
        d.forceLayers = 1; d.forceAloftLayers = 0; d.forceMapAltFt = -1;
        if (bad) { std::printf("UI: map windows touched or closed (%d)\n", bad); return 1; }
        std::printf("map windows: %d drags, none touched another window or a map button\n", (int)goals.size());
    }
    // duplicate ImGui IDs (ImGui outlines them in red when one is hovered): sweep the mouse over every tab with every map layer on
    {
        d.forceLayers = 7; d.forceAdv = 1; d.forceAloftLayers = 3;
        int conflicts = 0;
        for (int tab = 0; tab < 7; ++tab) {
            for (int fr = 0; fr < 2; ++fr) { io.DeltaTime = 1.0f / 30.0f; ImGui::NewFrame(); d.forceTab = fr == 0 ? tab : -1; UiActions act; uiDraw(d, f, W, H, false, act); ImGui::Render(); }
            d.forceTab = -1;
            for (float y = 4; y < H; y += 9)
                for (float x = 4; x < W; x += 23) {
                    io.AddMousePosEvent(x, y);
                    io.DeltaTime = 1.0f / 30.0f;
                    ImGui::NewFrame();
                    UiActions act;
                    uiDraw(d, f, W, H, false, act);
                    ImGui::Render();
                    if (GImGui->DebugDrawIdConflicts != 0 && conflicts < 12) {
                        ++conflicts;
                        std::printf("ID conflict on tab %d at %.0f,%.0f (id 0x%08X, %s)\n", tab, x, y, GImGui->DebugDrawIdConflicts, GImGui->HoveredWindow ? GImGui->HoveredWindow->Name : "?");
                    }
                }
        }
        io.AddMousePosEvent(-1000, -1000);
        d.forceLayers = 1; d.forceAdv = 0; d.forceAloftLayers = 0;
        if (conflicts) { std::printf("UI: %d ID conflict(s)\n", conflicts); return 1; }
    }
    // no data yet, and data with nothing in it
    UiData empty; empty.cfg = &cfg; empty.now = now; empty.status1 = "Starting...";
    FetchResult bare; bare.fetchedAt = now;
    UiData thin; thin.res = &bare; thin.haveData = true; thin.cfg = &cfg; thin.now = now;
    for (UiData* x : {&empty, &thin})
        for (int tab = 0; tab < 7; ++tab)
            for (int fr = 0; fr < 2; ++fr) {
                io.DeltaTime = 1.0f / 30.0f;
                ImGui::NewFrame();
                x->forceTab = fr == 0 ? tab : -1;
                UiActions act;
                uiDraw(*x, f, W, H, false, act);
                ImGui::Render();
                ++frames;
            }
    ImGui::DestroyContext();
    std::printf("UI OK (%d frames)\n", frames);
    return 0;
}
