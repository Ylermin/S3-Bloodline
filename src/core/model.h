#pragma once
#include <victory_mod_sdk.h>
#include <array>
#include <cstdint>
#include <cstddef>

namespace s3 {
enum class Command { Toggle, Up, Down, Left, Right, Select, Back };
struct Config {
    int theme = 1; // Ghost temporarily; Bloodline remains the official identity.
    float scale = 1.0f, x = 24.0f, y = 24.0f, opacity = 0.94f;
    bool fps = false, position = false;
    std::array<uint32_t,7> keys {0x2D,0x26,0x28,0x25,0x27,0x0D,0x08};
    std::array<victory_vec3,8> favorites {};
    size_t favorite_count = 0;
};
struct Row {
    std::array<char,96> label {};
    std::array<char,96> value {};
    const char* description = "";
    bool enabled = true, toggle = false, checked = false, submenu = false;
};
struct View {
    std::array<Row,20> rows {};
    size_t count = 0, selected = 0;
    const char* title = "HOME";
    std::array<char,192> status {};
    std::array<char,96> position {};
    bool open = false, compatible = false;
    int capture_key = -1; // index in Config::keys, -1 when not rebinding
};
}
