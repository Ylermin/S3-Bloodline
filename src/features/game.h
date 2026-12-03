#pragma once
#include <victory_mod_sdk.h>

namespace s3 {
// Every public method checks the append-only ABI, the pointer and live capability.
class Game {
public:
    void bind(const victory_game_api* api) noexcept { api_ = api; }
    bool available(victory_game_feature feature) const;
    int god() const;
    victory_game_result set_god(bool value) const;
    int ammo() const;
    victory_game_result set_ammo(bool value) const;
    int wanted() const;
    victory_game_result wanted_status(victory_wanted_status& value) const;
    bool counters(victory_game_feature feature, victory_counters& value) const;
    victory_game_result set_wanted(int value) const;
    victory_game_result add_cash() const;
    victory_game_result wallet(victory_wallet& value) const;
    victory_game_result time(uint32_t& hour, uint32_t& minute) const;
    victory_game_result set_time(uint32_t hour, uint32_t minute) const;
    victory_game_result position(victory_vec3& value) const;
    victory_game_result waypoint(victory_vec3& value) const;
    victory_game_result waypoint_distance(victory_waypoint_distance& value) const;
    victory_game_result teleport(const victory_vec3& value) const;
    uint32_t weapon_count() const;
    victory_game_result weapon(uint32_t index, victory_weapon_info& value) const;
    int equipped(uint32_t type) const;
    victory_game_result give_weapon(uint32_t type) const;
    victory_game_result give_result(uint32_t& type) const;
    bool god_supported() const;
    bool ammo_supported() const;
    bool wanted_supported() const;
    bool time_supported() const;
    bool teleport_supported() const;
    bool cash_supported() const;
    bool weapons_supported() const;
private:
    const victory_game_api* api_ = nullptr;
};
const char* result_text(victory_game_result result) noexcept;
const char* vehicle_limitation() noexcept;
const char* weather_limitation() noexcept;
}
