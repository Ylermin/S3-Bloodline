#include "app.h"
#include "build_guard.h"
#include "config/config.h"
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace s3 {
namespace {
constexpr const char* themes[] = {"Bloodline", "Ghost", "Amethyst", "Vice", "Emerald"};
constexpr const char* police_modes[] = {"Normal", "Hide Identity", "Never Wanted"};
constexpr const char* key_names[] = {"Open / Close", "Previous", "Next", "Decrease", "Increase", "Select", "Back"};
template<size_t N> void copy(std::array<char,N>& out, const char* text) {
    std::snprintf(out.data(), out.size(), "%s", text ? text : "");
}
int cycle(int value, int direction, int count) { return (value + direction + count) % count; }
bool finite_position(const victory_vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
}
void App::load(const victory_mod_host_api* host) {
    host_ = valid_host(host) ? host : nullptr;
    path_ = config_path();
    load_config(config_, path_);
    view_ = {}; page_ = Page::Home; game_.bind(nullptr);
    bound_once_ = false; bound_base_ = 0; check_timer_ = 0;
    pending_ = false; god_ = {}; ammo_ = {}; wanted_ = {};
    freeze_time_ = false; freeze_timer_ = 0.f;
    dirty_ = false; weapon_index_ = 0; weapon_scan_ = 0; equipped_name_ = {}; scan_name_ = {};
    status(host_ ? "Waiting for verified build 6AF783D4" : "LOCKED - incompatible host ABI", !host_);
    rebuild();
}
void App::status(const char* text, bool error) {
    copy(view_.status, text);
    if (host_ && host_->struct_size >= offsetof(victory_mod_host_api, log) + sizeof(host_->log) && host_->log)
        host_->log(error ? VICTORY_MOD_LOG_WARNING : VICTORY_MOD_LOG_INFO, view_.status.data());
}
void App::result(const char* action, victory_game_result value) {
    char message[192]{};
    std::snprintf(message, sizeof(message), "%s: %s", action, result_text(value));
    status(message, value != VICTORY_GAME_OK && value != VICTORY_GAME_PENDING);
}
void App::update(const victory_mod_frame* frame) {
    if (!frame || frame->struct_size < offsetof(victory_mod_frame, delta_seconds) + sizeof(frame->delta_seconds)) return;
    const auto dt = std::isfinite(frame->delta_seconds) ? std::clamp(frame->delta_seconds, 0.f, 1.f) : 0.f;
    check_timer_ -= dt;
    if (host_ && check_timer_ <= 0) {
        check_timer_ = 1.f;
        const bool compatible = compatible_title(host_);
        const auto base = compatible ? host_->title_base() : 0;
        const bool was_compatible = view_.compatible;
        if (compatible != view_.compatible || base != bound_base_ || !bound_once_) {
            // A title replacement invalidates leases: never restore into a different title.
            if (base != bound_base_) { god_ = {}; ammo_ = {}; wanted_ = {}; pending_ = false; equipped_name_ = {}; freeze_time_ = false; }
            bound_base_ = base; view_.compatible = compatible;
            game_.bind(compatible ? victory_mod_game(host_) : nullptr);
            if (compatible) status("Build 6AF783D4 verified - offline story only");
            else if (!bound_once_ || was_compatible) status("LOCKED - title absent or incompatible", true);
            bound_once_ = true;
        }
        // The game API can appear after the title; retry without accessing a stale table.
        game_.bind(compatible ? victory_mod_game(host_) : nullptr);
    }
    if (freeze_time_) {
        freeze_timer_ -= dt;
        if (freeze_timer_ <= 0.f) {
            freeze_timer_ = .1f;
            uint32_t h{}, m{};
            auto r = game_.time(h,m);
            if (!view_.compatible || !host_ || !compatible_title(host_) || host_->title_base() != bound_base_)
                r = VICTORY_GAME_NOT_READY;
            if (r == VICTORY_GAME_OK && (h != frozen_hour_ || m != frozen_minute_))
                r = game_.set_time(frozen_hour_, frozen_minute_);
            if (r != VICTORY_GAME_OK) { freeze_time_ = false; result("Freeze Time stopped", r); }
        }
    }
    if (config_.position || (view_.open && page_ == Page::Teleport)) {
        victory_vec3 position{};
        const auto r = game_.position(position);
        if (r == VICTORY_GAME_OK && finite_position(position))
            std::snprintf(view_.position.data(), view_.position.size(), "X %.2f   Y %.2f   Z %.2f", position.x, position.y, position.z);
        else copy(view_.position, result_text(r == VICTORY_GAME_OK ? VICTORY_GAME_FAILED : r));
    }
    poll_weapons(dt);
    if (view_.open) rebuild();
}
Row& App::add(const char* label, const char* value, const char* description, Action action, int argument, bool enabled) {
    const auto index = view_.count++;
    auto& row = view_.rows[index]; row = {};
    copy(row.label, label); copy(row.value, value); row.description = description;
    row.enabled = enabled; row.submenu = action == Action::Page;
    actions_[index] = action; arguments_[index] = argument;
    return row;
}
void App::enter(Page page) {
    page_ = page; view_.selected = 0; view_.capture_key = -1;
    if (page == Page::Weapons) { weapon_scan_ = 0; equipped_name_ = {}; scan_name_ = {}; }
    rebuild();
}
void App::rebuild() {
    view_.count = 0;
    char value[96]{};
    const auto toggle_row = [this](const char* name, bool enabled, int state, const char* description, Action action) {
        auto& row = add(name, enabled ? (state ? "ON" : "OFF") : "LOCKED", description, action, 0, enabled);
        row.toggle = true; row.checked = state > 0;
    };
    switch (page_) {
    case Page::Home:
        view_.title = "HOME";
        add("Player Options", "", "Health, position, wallet and police.", Action::Page, static_cast<int>(Page::Player));
        add("Weapon Options", "", "Ammo and the game's dynamic weapon catalogue.", Action::Page, static_cast<int>(Page::Weapons));
        add("Time Options", "", "Read and set the game's world clock.", Action::Page, static_cast<int>(Page::Time));
        add("Teleport Options", "", "Waypoint and eight saved positions; on foot only.", Action::Page, static_cast<int>(Page::Teleport));
        add("Vehicle Options", "UNAVAILABLE", vehicle_limitation(), Action::Page, static_cast<int>(Page::Vehicles));
        add("Weather Options", "UNAVAILABLE", weather_limitation(), Action::Page, static_cast<int>(Page::Weather));
        add("Police Options", "", "Police mode and live pursuit diagnostics.", Action::Page, static_cast<int>(Page::Police));
        add("World Options", "", "World clock, weather and future environment controls.", Action::Page, static_cast<int>(Page::World));
        add("NPC Options", "", "Planned NPC controls; no unverified bindings.", Action::Page, static_cast<int>(Page::Npcs));
        add("Camera Options", "", "Planned cinematic controls; no unverified bindings.", Action::Page, static_cast<int>(Page::Camera));
        add("Developer", "", "Live feature capability and hook diagnostics.", Action::Page, static_cast<int>(Page::Developer));
        add("Settings", "", "Theme, layout, keys and persistent preferences.", Action::Page, static_cast<int>(Page::Settings));
        break;
    case Page::Player: {
        view_.title = "PLAYER";
        toggle_row("God Mode", game_.god_supported(), game_.god(), "Protects the current local player via SDK damage hooks.", Action::God);
        toggle_row("Show Position", true, config_.position, "Coordinates remain visible with the menu closed.", Action::Position);
        add("Add $1,000", game_.cash_supported() ? "ENTER" : "LOCKED", "Story cash persists. HUD may refresh on the next purchase.", Action::Cash, 0, game_.cash_supported());
        const auto wanted = game_.wanted();
        add("Police Mode", wanted >= 0 && wanted <= 2 ? police_modes[wanted] : "LOCKED", "Experimental SDK modes; existing police knowledge may remain.", Action::Wanted, 0, game_.wanted_supported());
        victory_wallet wallet{};
        if (game_.wallet(wallet) == VICTORY_GAME_OK) std::snprintf(value, sizeof(value), "$%lld", static_cast<long long>(wallet.cash));
        else std::snprintf(value, sizeof(value), "UNAVAILABLE");
        add("Cash Balance", value, "Current cash item, separate from bank balance.");
        break;
    }
    case Page::Weapons: {
        view_.title = "WEAPONS";
        toggle_row("Unlimited Ammo", game_.ammo_supported(), game_.ammo(), "Follows the player's weapons automatically; clip and reserve.", Action::Ammo);
        const auto count = game_.weapon_count();
        if (count) weapon_index_ %= count; else weapon_index_ = 0;
        victory_weapon_info info{};
        const bool valid = count && game_.weapon(weapon_index_, info) == VICTORY_GAME_OK;
        add("Weapon", valid ? info.name : "NOT READY", "Left / Right browses the dynamic weapon catalogue.", Action::Weapon, 0, valid);
        std::snprintf(value, sizeof(value), "%u / %u", count ? weapon_index_+1 : 0, count);
        add("Catalogue Position", value, "Names are read from the game in its language.");
        add("Give Weapon", pending_ ? "PENDING" : "250 rounds", "Queues once and waits for the game's confirmed result.", Action::GiveWeapon, 0, valid && game_.weapons_supported() && !pending_);
        add("Equipped Weapon", equipped_name_[0] ? equipped_name_.data() : "UNKNOWN", "Catalogue checked incrementally; unknown during loading.");
        if (valid) std::snprintf(value, sizeof(value), "0x%08X", info.type);
        else std::snprintf(value, sizeof(value), "UNAVAILABLE");
        add("Selected Type", value, "SDK type hash of the selected weapon.");
        break;
    }
    case Page::Time: {
        view_.title = "TIME";
        uint32_t hour{}, minute{}; const auto r = game_.time(hour, minute);
        const bool ready = r == VICTORY_GAME_OK && game_.time_supported();
        if (r == VICTORY_GAME_OK) std::snprintf(value, sizeof(value), "%02u:%02u", hour, minute);
        else std::snprintf(value, sizeof(value), "UNAVAILABLE");
        add("Live Clock", value, "Read directly through world_time.");
        std::snprintf(value, sizeof(value), "%02u", hour);
        add("Hours", ready ? value : "LOCKED", "Left / Right adjusts the live hour from 0 to 23.", Action::Hour, 0, ready);
        std::snprintf(value, sizeof(value), "%02u", minute);
        add("Minutes", ready ? value : "LOCKED", "Left / Right adjusts the live minute from 0 to 59.", Action::Minute, 0, ready);
        for (const int preset : {6,12,18,0}) {
            std::snprintf(value, sizeof(value), "%02d:00", preset);
            add(value, ready ? "ENTER" : "LOCKED", "Sets world time through the SDK; no absolute address.", Action::Preset, preset, ready);
        }
        toggle_row("Freeze Time", ready, freeze_time_, "Hold HH:MM while the native callback runs; not a simulation pause.", Action::Freeze);
        break;
    }
    case Page::Teleport: {
        view_.title = "TELEPORT";
        add("Teleport to Waypoint", game_.teleport_supported() ? "ENTER" : "LOCKED", "Place a map waypoint first; player must be on foot.", Action::Waypoint, 0, game_.teleport_supported());
        add("Coordinates", view_.position.data(), "Current player position; no cached entity pointer.");
        victory_waypoint_distance distance{};
        const auto distance_result = game_.waypoint_distance(distance);
        if (distance_result == VICTORY_GAME_OK && std::isfinite(distance.horizontal_metres))
            std::snprintf(value, sizeof(value), "%.0f m", distance.horizontal_metres);
        else std::snprintf(value, sizeof(value), "%s", distance_result == VICTORY_GAME_NO_WAYPOINT ? "NO WAYPOINT" : "UNAVAILABLE");
        add("Waypoint Distance", value, "Read-only horizontal distance through the new Bloodline SDK extension.");
        std::snprintf(value, sizeof(value), "%zu / 8", config_.favorite_count);
        add("Save Current Position", value, "Saves the current coordinates into the next favorite slot.", Action::SavePosition, 0, game_.available(VICTORY_GAME_FEATURE_PLAYER) && config_.favorite_count < config_.favorites.size());
        for (size_t i=0; i<config_.favorite_count; ++i) {
            char label[32]{}; std::snprintf(label, sizeof(label), "Favorite %zu", i+1);
            const auto& p = config_.favorites[i]; std::snprintf(value, sizeof(value), "%.0f, %.0f, %.0f", p.x,p.y,p.z);
            add(label, value, "Teleport on foot to this saved position.", Action::Favorite, static_cast<int>(i), game_.teleport_supported());
        }
        break;
    }
    case Page::Police: {
        view_.title = "POLICE";
        const auto wanted = game_.wanted();
        add("Police Mode", wanted >= 0 && wanted <= 2 ? police_modes[wanted] : "LOCKED",
            "Experimental SDK modes; existing police knowledge may remain.", Action::Wanted, 0, game_.wanted_supported());
        victory_wanted_status police{};
        const bool ok = game_.wanted_status(police) == VICTORY_GAME_OK;
        std::snprintf(value, sizeof(value), "%d / 6", police.level);
        add("Wanted Level", ok ? value : "UNAVAILABLE", "Read-only live wanted level, not a set-level function.");
        std::snprintf(value, sizeof(value), "%d", police.score);
        add("Wanted Score", ok ? value : "UNAVAILABLE", "Live SDK wanted score.");
        add("Police Engaged", ok ? (police.police_engaged ? "YES" : "NO") : "UNAVAILABLE", "Whether police are actively engaged.");
        std::snprintf(value, sizeof(value), "%u", police.crimes_dropped);
        add("Crimes Dropped", ok ? value : "UNAVAILABLE", "SDK counter since police mode changed.");
        std::snprintf(value, sizeof(value), "%u", police.chases_ended);
        add("Chases Ended", ok ? value : "UNAVAILABLE", "SDK counter since police mode changed.");
        break;
    }
    case Page::Developer: {
        view_.title = "DEVELOPER";
        add("Title Build", view_.compatible ? "6AF783D4" : "LOCKED", "Build guard must pass before game APIs are accessed.");
        constexpr const char* names[] = {"Player", "World Clock", "Wallet", "God Mode", "Unlimited Ammo", "Wanted", "Weapons", "Vehicles"};
        static_assert(std::size(names) == VICTORY_GAME_FEATURE_COUNT);
        for (size_t i = 0; i < std::size(names); ++i)
            add(names[i], game_.available(static_cast<victory_game_feature>(i)) ? "AVAILABLE" : "LOCKED",
                "Runtime capability; availability does not imply every action is ready.");
        victory_counters counters{};
        bool ok = game_.counters(VICTORY_GAME_FEATURE_GOD_MODE, counters);
        std::snprintf(value, sizeof(value), "%u / %u", counters.acted, counters.seen);
        add("Damage Blocked", ok ? value : "UNAVAILABLE", "Damage events blocked / seen by the SDK.");
        counters = {};
        ok = game_.counters(VICTORY_GAME_FEATURE_UNLIMITED_AMMO, counters);
        std::snprintf(value, sizeof(value), "%u / %u", counters.acted, counters.seen);
        add("Ammo Writes Held", ok ? value : "UNAVAILABLE", "Ammo writes held / seen by the SDK.");
        break;
    }
    case Page::World:
        view_.title = "WORLD";
        add("World Clock", "", "Existing validated clock controls.", Action::Page, static_cast<int>(Page::Time));
        add("Weather", "UNAVAILABLE", weather_limitation(), Action::Page, static_cast<int>(Page::Weather));
        add("Gravity", "RESEARCH", "No verified title binding.", Action::None, 0, false);
        add("Traffic Density", "RESEARCH", "No verified title binding.", Action::None, 0, false);
        break;
    case Page::Camera:
        view_.title = "CAMERA";
        add("Free Camera", "RESEARCH", "Camera transform and lifetime not yet validated.", Action::None, 0, false);
        add("Field of View", "RESEARCH", "No validated camera projection API.", Action::None, 0, false);
        break;
    case Page::Npcs:
        view_.title = "NPCS";
        add("Spawn NPC", "RESEARCH", "No validated entity factory or lifetime binding.", Action::None, 0, false);
        add("Bodyguards", "RESEARCH", "No validated NPC task API.", Action::None, 0, false);
        break;
    case Page::Vehicles:
        view_.title = "VEHICLES";
        add("Spawn Vehicle", "UNAVAILABLE", vehicle_limitation(), Action::None, 0, false);
        break;
    case Page::Weather:
        view_.title = "WEATHER";
        add("Change Weather", "UNAVAILABLE", weather_limitation(), Action::None, 0, false);
        break;
    case Page::Settings:
        view_.title = "SETTINGS";
        add("Theme", themes[config_.theme], "Bloodline is the official identity; Ghost is the temporary default.", Action::Theme);
        std::snprintf(value, sizeof(value), "%.0f%%", config_.scale*100); add("Menu Size", value, "340 px at 1080p and 100%; resolution scaling is automatic.", Action::Scale);
        std::snprintf(value, sizeof(value), "%.0f", config_.x); add("Position X", value, "Horizontal position in 1080p reference pixels.", Action::X);
        std::snprintf(value, sizeof(value), "%.0f", config_.y); add("Position Y", value, "Vertical position in 1080p reference pixels.", Action::Y);
        std::snprintf(value, sizeof(value), "%.0f%%", config_.opacity*100); add("Opacity", value, "Background opacity; text remains readable.", Action::Opacity);
        toggle_row("Show FPS", true, config_.fps, "FPS indicator remains visible with the menu closed.", Action::Fps);
        add("Key Bindings", "", "Numpad fallback stays available; reserved SDK keys cannot be assigned.", Action::Page, static_cast<int>(Page::Keys));
        add("Save Preferences", dirty_ ? "UNSAVED" : "SAVED", "Preferences also save on clean unloading.", Action::SaveConfig);
        add("Reset Preferences", "ENTER", "Resets theme, layout and keys; preserves favorite positions.", Action::ResetConfig);
        break;
    case Page::Keys:
        view_.title = "SETTINGS / KEYS";
        for (size_t i=0; i<config_.keys.size(); ++i) {
            std::snprintf(value, sizeof(value), "VK 0x%02X", config_.keys[i]);
            add(key_names[i], view_.capture_key == static_cast<int>(i) ? "PRESS KEY" : value,
                "Enter to rebind; Escape cancels. Duplicate/reserved keys are refused.", Action::Key, static_cast<int>(i));
        }
        break;
    }
    if (view_.count) view_.selected = std::min(view_.selected, view_.count - 1); else view_.selected = 0;
}
void App::command(Command command) {
    if (command == Command::Toggle) { view_.open = !view_.open; view_.capture_key = -1; if (view_.open) rebuild(); return; }
    if (!view_.open) return;
    if (command == Command::Back) { if (view_.capture_key >= 0) view_.capture_key = -1;
        else if (page_ == Page::Home) view_.open = false;
        else enter(page_ == Page::Keys ? Page::Settings : Page::Home); return; }
    if (view_.capture_key >= 0 || !view_.count) return;
    if (command == Command::Up) view_.selected = (view_.selected + view_.count - 1) % view_.count;
    else if (command == Command::Down) view_.selected = (view_.selected + 1) % view_.count;
    else if (command == Command::Select || command == Command::Left || command == Command::Right) {
        if (!view_.rows[view_.selected].enabled) { status("UNAVAILABLE - action is locked", true); return; }
        const int direction = command == Command::Left ? -1 : 1;
        act(actions_[view_.selected], arguments_[view_.selected], direction, command == Command::Select);
        rebuild();
    }
}
void App::toggle(Lease& lease, bool god) {
    const int current = god ? game_.god() : game_.ammo();
    if (current < 0) { result("Switch", VICTORY_GAME_UNAVAILABLE); return; }
    if (lease.owned && current != lease.last) lease.owned = false;
    const int target = current ? 0 : 1;
    const auto r = god ? game_.set_god(target != 0) : game_.set_ammo(target != 0);
    if (r == VICTORY_GAME_OK) { if (!lease.owned) lease.initial = current; lease.last = target; lease.owned = true; }
    result(god ? "God Mode" : "Unlimited Ammo", r);
}
void App::act(Action action, int argument, int direction, bool activate) {
    switch (action) {
    case Action::None: break;
    case Action::Page: if (activate) enter(static_cast<Page>(argument)); break;
    case Action::God: if (activate) toggle(god_, true); break;
    case Action::Ammo: if (activate) toggle(ammo_, false); break;
    case Action::Position: if (activate) { config_.position = !config_.position; dirty_ = true; } break;
    case Action::Cash: if (activate) result("Add cash", game_.add_cash()); break;
    case Action::Wanted: {
        const int current = game_.wanted();
        if (current < 0 || current > 2) { result("Police", VICTORY_GAME_UNAVAILABLE); break; }
        if (wanted_.owned && current != wanted_.last) wanted_.owned = false;
        const auto target = cycle(current,direction,3); const auto r = game_.set_wanted(target);
        if (r == VICTORY_GAME_OK) { if (!wanted_.owned) wanted_.initial = current; wanted_.last = target; wanted_.owned = true; }
        result("Police (experimental)", r); break;
    }
    case Action::Weapon: {
        const auto count = game_.weapon_count();
        if (count) weapon_index_ = direction < 0 ? (weapon_index_ ? weapon_index_-1 : count-1) : (weapon_index_+1)%count;
        break;
    }
    case Action::GiveWeapon:
        if (activate && !pending_) {
            victory_weapon_info info{}; auto r = game_.weapon(weapon_index_, info);
            if (r == VICTORY_GAME_OK) r = game_.give_weapon(info.type);
            pending_ = r == VICTORY_GAME_PENDING; pending_type_ = info.type; pending_age_ = 0; pending_timer_ = .1f;
            result("Give weapon", r);
        }
        break;
    case Action::Freeze:
        if (activate) {
            if (freeze_time_) { freeze_time_ = false; status("Freeze Time: OFF"); }
            else {
                const auto r = game_.time(frozen_hour_, frozen_minute_);
                freeze_time_ = r == VICTORY_GAME_OK;
                freeze_timer_ = 0.f;
                if (freeze_time_) status("Freeze Time: ON (clock hold)");
                else result("Freeze Time", r);
            }
        }
        break;
    case Action::Hour: case Action::Minute: case Action::Preset: {
        if (action == Action::Preset && !activate) break;
        uint32_t hour{}, minute{}; auto r = game_.time(hour, minute);
        if (r == VICTORY_GAME_OK) {
            if (action == Action::Hour) hour = static_cast<uint32_t>(cycle(static_cast<int>(hour),direction,24));
            else if (action == Action::Minute) minute = static_cast<uint32_t>(cycle(static_cast<int>(minute),direction,60));
            else { hour = static_cast<uint32_t>(argument); minute = 0; }
            r = game_.set_time(hour, minute);
            if (r == VICTORY_GAME_OK && freeze_time_) { frozen_hour_ = hour; frozen_minute_ = minute; }
        }
        result("World time", r); break;
    }
    case Action::Waypoint:
        if (activate) { victory_vec3 p{}; auto r = game_.waypoint(p); if (r == VICTORY_GAME_OK) r = game_.teleport(p); result("Waypoint",r); }
        break;
    case Action::SavePosition:
        if (activate && config_.favorite_count < config_.favorites.size()) {
            victory_vec3 p{}; auto r = game_.position(p);
            if (r == VICTORY_GAME_OK && finite_position(p)) { config_.favorites[config_.favorite_count++] = p; dirty_ = true; save(); }
            else result("Save position",r == VICTORY_GAME_OK ? VICTORY_GAME_FAILED : r);
        }
        break;
    case Action::Favorite:
        if (activate && argument >= 0 && static_cast<size_t>(argument) < config_.favorite_count) result("Teleport",game_.teleport(config_.favorites[argument]));
        break;
    case Action::Theme: config_.theme = cycle(config_.theme,direction,5); dirty_ = true; break;
    case Action::Scale: config_.scale = std::clamp(config_.scale + direction*.05f,.6f,2.f); dirty_ = true; break;
    case Action::X: config_.x = std::clamp(config_.x + direction*8.f,0.f,3000.f); dirty_ = true; break;
    case Action::Y: config_.y = std::clamp(config_.y + direction*8.f,0.f,2000.f); dirty_ = true; break;
    case Action::Opacity: config_.opacity = std::clamp(config_.opacity + direction*.05f,.2f,1.f); dirty_ = true; break;
    case Action::Fps: if (activate) { config_.fps = !config_.fps; dirty_ = true; } break;
    case Action::SaveConfig: if (activate) save(); break;
    case Action::ResetConfig:
        if (activate) { const auto favorites = config_.favorites; const auto count = config_.favorite_count;
            config_ = {}; config_.favorites = favorites; config_.favorite_count = count; dirty_ = true; save(); }
        break;
    case Action::Key: if (activate) view_.capture_key = argument; break;
    }
}
void App::capture(uint32_t key) {
    if (!view_.open || view_.capture_key < 0 || view_.capture_key >= static_cast<int>(config_.keys.size())) return;
    if (key == VK_ESCAPE) { view_.capture_key = -1; rebuild(); return; }
    const auto index = static_cast<size_t>(view_.capture_key);
    if (!valid_key(key)) { status("Reserved key - choose another key",true); return; }
    for (size_t i=0;i<config_.keys.size();++i)
        if (i != index && config_.keys[i] == key) { status("Key already assigned - choose another key",true); return; }
    config_.keys[index] = key; dirty_ = true; view_.capture_key = -1;
    status("Key assigned; numpad fallback remains available"); rebuild();
}
void App::poll_weapons(float dt) {
    if (pending_) {
        pending_age_ += dt; pending_timer_ -= dt;
        if (pending_timer_ <= 0) {
            pending_timer_ = .1f; uint32_t type{}; const auto r = game_.give_result(type);
            if (r != VICTORY_GAME_PENDING) {
                pending_ = false;
                if (r == VICTORY_GAME_OK && type != pending_type_) status("Give weapon: result belongs to another request", true);
                else result("Give weapon", r);
            } else if (pending_age_ >= 10.f) { pending_ = false; status("Give weapon: timed out; completion unknown (not resubmitted)",true); }
        }
    }
    if (!view_.open || page_ != Page::Weapons) return;
    const auto count = game_.weapon_count();
    if (!count) { equipped_name_ = {}; scan_name_ = {}; weapon_scan_ = 0; return; }
    // At most eight catalogue entries per frame, never a full unbounded scan.
    for (uint32_t i=0;i<std::min(count,8u);++i) {
        weapon_scan_ %= count;
        if (weapon_scan_ == 0) scan_name_ = {};
        victory_weapon_info info{};
        if (game_.weapon(weapon_scan_,info) == VICTORY_GAME_OK && game_.equipped(info.type) == 1) copy(scan_name_,info.name);
        weapon_scan_ = (weapon_scan_+1)%count;
        if (weapon_scan_ == 0) equipped_name_ = scan_name_;
    }
}
void App::save() {
    if (save_config(config_,path_)) { dirty_ = false; status("Preferences saved"); }
    else status("Preferences could not be saved",true);
}
void App::unload() {
    // Restore only if our last write is still observable and the title is unchanged.
    if (view_.compatible && compatible_title(host_) && host_->title_base() == bound_base_) {
        if (god_.owned && game_.god() == god_.last) result("Restore god mode", game_.set_god(god_.initial != 0));
        if (ammo_.owned && game_.ammo() == ammo_.last) result("Restore ammo", game_.set_ammo(ammo_.initial != 0));
        if (wanted_.owned && game_.wanted() == wanted_.last) result("Restore police", game_.set_wanted(wanted_.initial));
    }
    if (dirty_) save();
    game_.bind(nullptr); host_ = nullptr; view_.open = false; view_.compatible = false;
    god_ = {}; ammo_ = {}; wanted_ = {}; pending_ = false; freeze_time_ = false;
}
}
