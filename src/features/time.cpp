#include "api_checks.h"
namespace s3 {
bool Game::time_supported() const { return available(VICTORY_GAME_FEATURE_WORLD_CLOCK) && S3_HAS(world_time) && S3_HAS(set_world_time); }
victory_game_result Game::time(uint32_t& hour, uint32_t& minute) const {
    const auto result = S3_CALL(VICTORY_GAME_FEATURE_WORLD_CLOCK, world_time, &hour, &minute);
    if (result == VICTORY_GAME_OK && (hour > 23 || minute > 59)) return VICTORY_GAME_FAILED;
    return result;
}
victory_game_result Game::set_time(uint32_t hour, uint32_t minute) const {
    if (hour > 23 || minute > 59) return VICTORY_GAME_INVALID_ARGUMENT;
    return S3_CALL(VICTORY_GAME_FEATURE_WORLD_CLOCK, set_world_time, hour, minute);
}
}
