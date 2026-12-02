#include "theme.h"
#include <algorithm>
#include <cmath>

namespace s3::ui {
namespace {
constexpr Theme themes[] = {
    {"Bloodline",0x0B0B0DFF,0x19191EFF,0xC11232FF,0xF5F5F5FF,0xB6B6BFFF},
    {"Ghost",0x09090BFF,0x202024FF,0x727278FF,0xF5F5F5FF,0xB6B6BFFF},
    {"Amethyst",0x100D18FF,0x21192FFF,0x8955E8FF,0xF1E9FFFF,0xC2B6D1FF},
    {"Vice",0x101522FF,0x20283CFF,0xE84891FF,0x77E6EDFF,0xC1D0E4FF},
    {"Emerald",0x080F0DFF,0x14221DFF,0x10B981FF,0xE7FFF2FF,0xB5D2C5FF}
};
}
const Theme& ThemeManager::get(int index) {
    return themes[index >= 0 && index < count ? index : 1];
}
uint32_t ThemeManager::alpha(uint32_t color, float opacity) {
    const float safe = std::isfinite(opacity) ? std::clamp(opacity,0.0f,1.0f) : 1.0f;
    return (color & 0xFFFFFF00u) | static_cast<uint32_t>(static_cast<float>(color & 255u)*safe);
}
}
