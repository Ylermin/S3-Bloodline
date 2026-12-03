#pragma once
#include "victory_mod_sdk.h"
#include <cmath>

namespace bloodline {
inline victory_game_result measure_distance(const victory_vec3& a, const victory_vec3& b,
                                            victory_waypoint_distance& out) noexcept {
    const double x = static_cast<double>(a.x) - b.x;
    const double y = static_cast<double>(a.y) - b.y;
    const double z = static_cast<double>(a.z) - b.z;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
        return VICTORY_GAME_FAILED;
    const double horizontal = std::hypot(x, y);
    const double spatial = std::hypot(horizontal, z);
    if (!std::isfinite(horizontal) || !std::isfinite(spatial))
        return VICTORY_GAME_FAILED;
    out = {horizontal, spatial};
    return VICTORY_GAME_OK;
}
}
