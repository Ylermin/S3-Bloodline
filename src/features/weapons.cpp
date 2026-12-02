#include "api_checks.h"
namespace s3 {
bool Game::ammo_supported() const { return available(VICTORY_GAME_FEATURE_UNLIMITED_AMMO) && S3_HAS(unlimited_ammo) && S3_HAS(set_unlimited_ammo); }
int Game::ammo() const { return available(VICTORY_GAME_FEATURE_UNLIMITED_AMMO) && S3_HAS(unlimited_ammo) ? api_->unlimited_ammo() : -1; }
victory_game_result Game::set_ammo(bool value) const { return S3_CALL(VICTORY_GAME_FEATURE_UNLIMITED_AMMO, set_unlimited_ammo, value ? 1 : 0); }
bool Game::weapons_supported() const {
    return available(VICTORY_GAME_FEATURE_WEAPONS) && S3_HAS(weapon_count) && S3_HAS(weapon_info)
        && S3_HAS(give_weapon) && S3_HAS(give_weapon_result);
}
uint32_t Game::weapon_count() const {
    const auto count = available(VICTORY_GAME_FEATURE_WEAPONS) && S3_HAS(weapon_count) ? api_->weapon_count() : 0;
    return count <= 4096 ? count : 0; // Refuse malformed/implausible host catalogue lengths.
}
victory_game_result Game::weapon(uint32_t index, victory_weapon_info& value) const {
    const auto result = S3_CALL(VICTORY_GAME_FEATURE_WEAPONS, weapon_info, index, &value);
    value.name[sizeof(value.name)-1] = '\0';
    return result;
}
int Game::equipped(uint32_t type) const { return available(VICTORY_GAME_FEATURE_WEAPONS) && S3_HAS(weapon_equipped) ? api_->weapon_equipped(type) : -1; }
victory_game_result Game::give_weapon(uint32_t type) const { return S3_CALL(VICTORY_GAME_FEATURE_WEAPONS, give_weapon, type, 250); }
victory_game_result Game::give_result(uint32_t& type) const { return S3_CALL(VICTORY_GAME_FEATURE_WEAPONS, give_weapon_result, &type); }
}
