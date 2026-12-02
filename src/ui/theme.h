#pragma once
#include <cstdint>

namespace s3::ui {
struct Theme {
    const char* name;
    uint32_t background, surface, accent, text, secondary;
};
class ThemeManager {
public:
    static const Theme& get(int index);
    static constexpr int count = 5;
    static uint32_t alpha(uint32_t color, float opacity);
};
}
