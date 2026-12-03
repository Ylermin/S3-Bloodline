#include "api_checks.h"
#include <cmath>
namespace s3 {
bool Game::teleport_supported() const { return available(VICTORY_GAME_FEATURE_PLAYER) && S3_HAS(player_position) && S3_HAS(waypoint) && S3_HAS(teleport_player); }
victory_game_result Game::position(victory_vec3& value) const { return S3_CALL(VICTORY_GAME_FEATURE_PLAYER, player_position, &value); }
victory_game_result Game::waypoint(victory_vec3& value) const { return S3_CALL(VICTORY_GAME_FEATURE_PLAYER, waypoint, &value); }
victory_game_result Game::waypoint_distance(victory_waypoint_distance& value) const {
    return S3_CALL(VICTORY_GAME_FEATURE_PLAYER, waypoint_distance, &value);
}
victory_game_result Game::teleport(const victory_vec3& value) const {
    if (!std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z)) return VICTORY_GAME_INVALID_ARGUMENT;
    return S3_CALL(VICTORY_GAME_FEATURE_PLAYER, teleport_player, &value);
}
}
