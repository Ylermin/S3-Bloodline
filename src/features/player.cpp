#include "api_checks.h"

namespace s3 {
bool Game::available(victory_game_feature feature) const {
    return S3_HAS(available) && api_->available(feature) != 0;
}
bool Game::god_supported() const { return available(VICTORY_GAME_FEATURE_GOD_MODE) && S3_HAS(god_mode) && S3_HAS(set_god_mode); }
int Game::god() const { return available(VICTORY_GAME_FEATURE_GOD_MODE) && S3_HAS(god_mode) ? api_->god_mode() : -1; }
victory_game_result Game::set_god(bool value) const { return S3_CALL(VICTORY_GAME_FEATURE_GOD_MODE, set_god_mode, value ? 1 : 0); }
bool Game::wanted_supported() const { return available(VICTORY_GAME_FEATURE_WANTED) && S3_HAS(wanted_mode) && S3_HAS(set_wanted_mode); }
int Game::wanted() const { return available(VICTORY_GAME_FEATURE_WANTED) && S3_HAS(wanted_mode) ? static_cast<int>(api_->wanted_mode()) : -1; }
victory_game_result Game::set_wanted(int value) const {
    if (value < 0 || value > 2) return VICTORY_GAME_INVALID_ARGUMENT;
    return S3_CALL(VICTORY_GAME_FEATURE_WANTED, set_wanted_mode, static_cast<victory_wanted_mode>(value));
}
victory_game_result Game::wanted_status(victory_wanted_status& value) const {
    return S3_CALL(VICTORY_GAME_FEATURE_WANTED, wanted_status, &value);
}
bool Game::counters(victory_game_feature feature, victory_counters& value) const {
    if (!available(feature)) return false;
    if (feature == VICTORY_GAME_FEATURE_GOD_MODE && S3_HAS(god_mode_counters)) {
        api_->god_mode_counters(&value); return true;
    }
    if (feature == VICTORY_GAME_FEATURE_UNLIMITED_AMMO && S3_HAS(unlimited_ammo_counters)) {
        api_->unlimited_ammo_counters(&value); return true;
    }
    return false;
}
bool Game::cash_supported() const { return available(VICTORY_GAME_FEATURE_WALLET) && S3_HAS(add_cash); }
victory_game_result Game::add_cash() const { return S3_CALL(VICTORY_GAME_FEATURE_WALLET, add_cash, 1000, nullptr, nullptr); }
victory_game_result Game::wallet(victory_wallet& value) const { return S3_CALL(VICTORY_GAME_FEATURE_WALLET, wallet, &value); }
const char* result_text(victory_game_result result) noexcept {
    switch (result) {
    case VICTORY_GAME_OK: return "OK";
    case VICTORY_GAME_PENDING: return "PENDING - awaiting game update";
    case VICTORY_GAME_IDLE: return "IDLE";
    case VICTORY_GAME_UNAVAILABLE: return "UNAVAILABLE - binding absent or disabled";
    case VICTORY_GAME_NO_PLAYER: return "NO PLAYER - loading or changing character";
    case VICTORY_GAME_NOT_READY: return "NOT READY - try again after loading";
    case VICTORY_GAME_INVALID_ARGUMENT: return "INVALID ARGUMENT";
    case VICTORY_GAME_FAULT: return "FAULT - SDK disabled the faulty binding";
    case VICTORY_GAME_FAILED: return "FAILED - validation or write failed";
    case VICTORY_GAME_REFUSED: return "REFUSED by the game";
    case VICTORY_GAME_NO_WAYPOINT: return "NO WAYPOINT - place one on the map";
    case VICTORY_GAME_NOT_ON_FOOT: return "NOT ON FOOT - leave vehicle/cutscene";
    case VICTORY_GAME_OUT_OF_WORLD: return "OUT OF WORLD";
    case VICTORY_GAME_NO_CASH_ITEM: return "NO CASH ITEM - wallet currently empty";
    case VICTORY_GAME_AT_LIMIT: return "AT LIMIT";
    case VICTORY_GAME_NO_SPACE: return "NO SPACE";
    default: return "UNKNOWN SDK RESULT";
    }
}
}
