#pragma once
// Snow on the ground and the state of the runway (5.1.16). See groundSnowTick and dryRunwayTick in plugin.cpp for how they are used.
#include <ctime>
#include <string>
#include <vector>

#include "wxmodel.h"

namespace wx {

struct SnowPoint { double lat = 0, lon = 0, elevM = 0, depthM = 0; };

// Where the snow depth is asked for: a 3 x 3 grid around the aircraft, half a degree of latitude (30 nm) apart.
std::vector<std::pair<double, double>> snowGrid(double lat, double lon);
std::string snowUrl(const std::vector<std::pair<double, double>>& pts);
std::vector<SnowPoint> parseSnow(const std::string& body, const std::vector<std::pair<double, double>>& pts, long long now, std::string* err);
// Snow depth (m) at a place, distance-weighted from the points; -1: nothing within 60 nm. Points at sea (0 m, no snow) do not thin the
// snow of the land beside them.
double snowDepthAt(const std::vector<SnowPoint>& pts, double lat, double lon);
// The model's snow against the airport's own thermometer: all of it up to 4 C, none from 10 C (a mountain's snow in a green valley).
double snowTempFactor(double tempC);
// X-Plane's snow cover (sim/private/controls/wxr/snow_now, 0 none .. 1 full) for a depth: 2 cm shows on the grass, 10 cm covers
// it. At most 0.8: from about 0.9 X-Plane buries the pavement too, and airports plough theirs.
float snowCoverFor(double depthM);

// X-Plane's runway state (sim/weather/region/runway_friction): 0 dry, 1-3 wet, 4-6 standing water, 7-9 snow, 10-12 ice, 13-15 both.
struct RunwayGoal {
    int state = -1;        // -1: left to X-Plane; 0 dry; 1..3 wet; 7..13 snow or ice
    bool reported = false; // from the report's own runway state group
    std::string why;
};
// The runway state group of a METAR (R24/451293, R88/CLRD95): the least contaminated runway counts, that is the one kept in use. False: none.
bool runwayGroup(const std::string& metar, int& state, std::string& text);
RunwayGoal runwayGoal(const Station& s, std::time_t now, double dryMin, double snowDepthM);

} // namespace wx
