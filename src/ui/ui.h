#pragma once
#include "core/model.h"
#include <array>

namespace s3::ui {
class Input {
public:
    void reset();
    void poll(const victory_mod_frame*, const Config&, const View&,
              void (*dispatch)(Command), void (*capture)(uint32_t));
private:
    std::array<bool,7> held_{};
    std::array<bool,7> blocked_{};
    std::array<float,7> repeat_{};
    bool prime_ = true;
    int capture_index_ = -1;
    bool capture_armed_ = false;
};
class Renderer {
public:
    void reset();
    void draw(const victory_mod_frame*, const Config&, const View&);
private:
    float selection_ = 0.0f;
    float selection_start_ = 0.0f, selection_target_ = 0.0f, selection_time_ = 0.15f;
    float fps_ = 0.0f;
    const char* title_ = nullptr;
    bool was_open_ = false;
};
}
