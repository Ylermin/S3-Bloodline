#pragma once
#include "model.h"
#include "features/game.h"
#include <filesystem>

namespace s3 {
class App {
public:
    void load(const victory_mod_host_api* host);
    void update(const victory_mod_frame* frame);
    void command(Command command);
    void capture(uint32_t key);
    void unload();
    const Config& config() const noexcept { return config_; }
    const View& view() const noexcept { return view_; }
private:
    enum class Page { Home, Player, Weapons, Time, Teleport, Vehicles, Weather, Settings, Keys, Police, Developer, Camera, Npcs, World };
    enum class Action { None, Page, God, Ammo, Position, Cash, Wanted, Weapon, GiveWeapon,
        Hour, Minute, Preset, Freeze, Waypoint, SavePosition, Favorite, Theme, Scale, X, Y, Opacity,
        Fps, SaveConfig, ResetConfig, Key };
    struct Lease { int initial=0, last=0; bool owned=false; };
    const victory_mod_host_api* host_ = nullptr;
    Game game_;
    Config config_;
    View view_;
    Page page_ = Page::Home;
    std::array<Action,20> actions_{};
    std::array<int,20> arguments_{};
    std::filesystem::path path_;
    bool dirty_ = false, bound_once_ = false;
    float check_timer_ = 0, pending_timer_ = 0, pending_age_ = 0;
    uintptr_t bound_base_ = 0;
    uint32_t weapon_index_ = 0, weapon_scan_ = 0, pending_type_ = 0;
    bool pending_ = false;
    std::array<char,96> equipped_name_{};
    std::array<char,96> scan_name_{};
    Lease god_, ammo_, wanted_;
    bool freeze_time_ = false;
    uint32_t frozen_hour_ = 0, frozen_minute_ = 0;
    float freeze_timer_ = 0.f;
    void rebuild();
    Row& add(const char* label, const char* value, const char* description, Action action=Action::None,
        int argument=0, bool enabled=true);
    void enter(Page page);
    void act(Action action, int argument, int direction, bool activate);
    void status(const char* text, bool error=false);
    void result(const char* action, victory_game_result value);
    void toggle(Lease& lease, bool god);
    void poll_weapons(float dt);
    void save();
};
}
