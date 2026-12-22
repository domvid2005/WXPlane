#include "groundsnow.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

#include "geo.h"
#include "json_mini.h"

namespace wx {

std::vector<std::pair<double, double>> snowGrid(double lat, double lon) {
    std::vector<std::pair<double, double>> v;
    const double c = std::max(0.2, std::cos(lat * 3.14159265358979323846 / 180.0));
    for (int i = -1; i <= 1; ++i)
        for (int j = -1; j <= 1; ++j) {
            double la = std::max(-89.0, std::min(89.0, lat + 0.5 * i)), lo = lon + 0.5 * j / c;
            if (lo > 180.0) lo -= 360.0;
            if (lo < -180.0) lo += 360.0;
            v.push_back({la, lo});
        }
    return v;
}

std::string snowUrl(const std::vector<std::pair<double, double>>& pts) {
    std::string la, lo;
    char b[64];
    for (size_t i = 0; i < pts.size(); ++i) {
        std::snprintf(b, sizeof b, "%s%.2f", i ? "," : "", pts[i].first); la += b;
        std::snprintf(b, sizeof b, "%s%.2f", i ? "," : "", pts[i].second); lo += b;
    }
    return "https://api.open-meteo.com/v1/forecast?latitude=" + la + "&longitude=" + lo + "&hourly=snow_depth&forecast_hours=2&timeformat=unixtime";
}

std::vector<SnowPoint> parseSnow(const std::string& body, const std::vector<std::pair<double, double>>& pts, long long now, std::string* err) {
    std::vector<SnowPoint> out;
    Json root;
    if (!parseJson(body, root)) { if (err) *err = "unreadable answer from open-meteo.com"; return out; }
    std::vector<const Json*> locs;
    if (root.type == Json::Arr) for (const auto& o : root.arr) locs.push_back(&o);
    else if (root.type == Json::Obj) locs.push_back(&root);
    for (size_t i = 0; i < locs.size() && i < pts.size(); ++i) {
        const Json* h = locs[i]->type == Json::Obj ? locs[i]->get("hourly") : nullptr;
        const Json* a = h && h->type == Json::Obj ? h->get("snow_depth") : nullptr;
        const Json* tm = h && h->type == Json::Obj ? h->get("time") : nullptr;
        if (!a || a->type != Json::Arr || a->arr.empty()) continue;
        size_t idx = 0;
        if (tm && tm->type == Json::Arr) {
            double best = 1e18;
            for (size_t k = 0; k < tm->arr.size() && k < a->arr.size(); ++k) { const double d = std::fabs(tm->arr[k].asNum(0) - (double)now); if (d < best) { best = d; idx = k; } }
        }
        if (a->arr[idx].type != Json::Num) continue;
        SnowPoint p;
        p.lat = pts[i].first; p.lon = pts[i].second; p.depthM = a->arr[idx].num;
        if (!std::isfinite(p.depthM) || p.depthM < 0 || p.depthM > 50) continue;
        const Json* e = locs[i]->get("elevation");
        if (e && e->type == Json::Num) p.elevM = e->num;
        out.push_back(p);
    }
    if (out.empty() && err) *err = "open-meteo.com answered without snow depths";
    return out;
}

double snowDepthAt(const std::vector<SnowPoint>& pts, double lat, double lon) {
    double sw = 0, sv = 0, seaNm = 1e9;
    for (const auto& p : pts) {
        const double d = distNm(lat, lon, p.lat, p.lon);
        if (d > 60.0) continue;
        if (p.elevM <= 0.0 && p.depthM <= 0.0) { seaNm = std::min(seaNm, d); continue; }
        const double w = 1.0 / (d * d + 9.0);
        sw += w; sv += w * p.depthM;
    }
    if (sw > 0) return sv / sw;
    return seaNm < 1e8 ? 0.0 : -1.0;
}

double snowTempFactor(double t) { return std::max(0.0, std::min(1.0, (10.0 - t) / 6.0)); }

float snowCoverFor(double depthM) {
    if (!(depthM >= 0.01)) return 0.0f;
    return (float)std::min(0.8, std::max(0.2, 1.0 - std::exp(-depthM / 0.11)));
}

bool runwayGroup(const std::string& metar, int& state, std::string& text) {
    std::istringstream in(metar);
    std::string t;
    bool any = false;
    while (in >> t) {
        if (t == "RMK") break;
        while (!t.empty() && (t.back() == '=' || t.back() == ',')) t.pop_back();
        if (t == "R/SNOCLO" || t == "SNOCLO") { state = 9; text = t; return true; }
        const size_t sl = t.find('/');
        if (t.size() < 4 || t[0] != 'R' || !std::isdigit((unsigned char)t[1]) || sl == std::string::npos || sl < 3 || sl > 4) continue;
        const std::string g = t.substr(sl + 1);
        int s = -1;
        if (g.compare(0, 4, "CLRD") == 0) s = 0;
        else if (g == "D") s = 0;
        else {
            // six characters, digits or '/': deposit, extent, depth, braking (an RVR has four digits, then a letter)
            if (g.size() != 6 || !std::all_of(g.begin(), g.end(), [](char c) { return std::isdigit((unsigned char)c) || c == '/'; }) || g[0] == '/') continue;
            static const int kState[10] = {0, 1, 2, 1, 7, 8, 8, 11, 8, 13};
            s = kState[g[0] - '0'];
            const int brk = std::isdigit((unsigned char)g[4]) && std::isdigit((unsigned char)g[5]) ? std::atoi(g.substr(4, 2).c_str()) : -1;
            const bool good = brk == 95 || brk == 94 || (brk >= 36 && brk <= 90), poor = brk == 91 || brk == 92 || (brk >= 0 && brk <= 29);
            if (g[0] == '3' && poor) s = 10;                                  // rime or frost: good braking unless it says otherwise
            else if (s >= 7) {
                if (g[1] == '1' && !poor) s = 3;                              // a tenth of the runway or less: wet at most
                else if (good) s = s >= 10 ? 10 : 7;
                else if (poor) s = s >= 13 ? 14 : (s >= 10 ? 12 : 9);
            }
        }
        if (!any || s < state) { state = s; text = t; }
        any = true;
    }
    return any;
}

// What is falling now, from the report's weather groups: X-Plane's wet states 1 light, 2 moderate, 3 heavy; 0 nothing. Puddles (4-6) are
// X-Plane's own to build up as it rains on.
static int wetFalling(const std::string& wx) {
    int w = 0;
    std::istringstream in(wx);
    for (std::string t; in >> t;) {
        if (t.compare(0, 2, "VC") == 0 || t.find("BLSN") != std::string::npos || t.find("DRSN") != std::string::npos) continue;
        for (const char* k : {"RA", "DZ", "SN", "SG", "PL", "GR", "GS", "UP"})
            if (t.find(k) != std::string::npos) { w = std::max(w, t[0] == '-' ? 1 : t[0] == '+' ? 3 : 2); break; }
    }
    return w;
}

RunwayGoal runwayGoal(const Station& s, std::time_t now, double dryMin, double snowDepthM) {
    RunwayGoal g;
    const double age = reportAgeSeconds(s.report, now) / 60.0;
    if (age > 90.0) { runwayShouldBeDry(s, now, dryMin, &g.why); return g; }
    int st = -1; std::string text;
    if (runwayGroup(s.rawMetar, st, text)) {
        g.reported = true;
        g.why = "the airport reports its runway: " + text;
        g.state = st;
        const int w = wetFalling(s.report.wxText);
        if (st < 7 && w && s.report.hasTemp && s.report.tempC > 0.0) { g.state = std::max(st, w); g.reported = false; g.why += ", and there is precipitation now"; }   // at least: more water is X-Plane's to add
        else if (st == 0 && s.rainMinAgo == 0) { g.state = -1; g.why += ", but there is precipitation now"; }
        return g;
    }
    // what is falling now, on a runway cold enough to keep it
    int fall = 0; bool freezing = false;   // fall: 1 light, 2 moderate, 3 heavy snow
    std::istringstream in(s.report.wxText);
    for (std::string t; in >> t;) {
        if (t.compare(0, 2, "VC") == 0 || t.find("BLSN") != std::string::npos || t.find("DRSN") != std::string::npos) continue;
        const int k = t[0] == '-' ? 1 : (t[0] == '+' ? 3 : 2);
        if (t.find("SN") != std::string::npos) fall = std::max(fall, k);
        else if (t.find("SG") != std::string::npos || t.find("PL") != std::string::npos) fall = std::max(fall, 1);
        if (t.find("FZRA") != std::string::npos || t.find("FZDZ") != std::string::npos) freezing = true;
    }
    const double tc = s.report.hasTemp ? s.report.tempC : 99.0;
    char b[160];
    if (freezing && tc <= 0.0) {
        g.state = 10;
        std::snprintf(b, sizeof b, "freezing rain or drizzle at %.0f C", tc); g.why = b;
        return g;
    }
    if (fall && tc <= 0.0) {
        // runways are ploughed: snow, but never X-Plane's heaviest unless it snows heavily on snow already there
        g.state = fall == 3 && snowDepthM >= 0.02 ? 9 : (fall >= 2 && snowDepthM >= 0.02 ? 8 : 7);
        std::snprintf(b, sizeof b, "%s snow at %.0f C", fall == 1 ? "light" : fall == 2 ? "moderate" : "heavy", tc); g.why = b;
        return g;
    }
    if (runwayShouldBeDry(s, now, dryMin, &g.why)) { g.state = 0; return g; }
    // not dry: wet while it falls, damp until dryMin after it ended. At 0 C and below what is left may be ice or nothing: X-Plane's.
    if (tc > 0.0 && tc < 90.0) {
        const int w = wetFalling(s.report.wxText);
        if (w) g.state = w;
        else if (s.rainMinAgo >= 0 && !s.frozenRecent) g.state = 1;
    }
    return g;
}

} // namespace wx
