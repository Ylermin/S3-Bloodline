#include "ui.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace s3::ui {
void Input::reset() {
    held_.fill(false);
    blocked_.fill(false);
    repeat_.fill(0.0f);
    prime_ = true;
    capture_index_ = -1;
    capture_armed_ = false;
}
void Input::poll(const victory_mod_frame* f, const Config& cfg, const View& view,
                 void (*dispatch)(Command), void (*capture)(uint32_t)) {
    if (!f || f->struct_size < offsetof(victory_mod_frame,key_down)+sizeof(f->key_down) ||
        !f->key_down || !dispatch) return;
    const float dt = std::isfinite(f->delta_seconds) ? std::clamp(f->delta_seconds,0.0f,0.1f) : 0.0f;
    if (view.capture_key >= 0 && view.open) {
        if (capture_index_ != view.capture_key) {
            capture_index_ = view.capture_key;
            capture_armed_ = false;
        }
        uint32_t pressed = 0;
        for (uint32_t key=8; key<255; ++key) {
            if (f->key_down(key)) { pressed = key; break; }
        }
        if (!pressed) capture_armed_ = true;
        else if (capture_armed_ && capture) {
            capture_armed_ = false;
            capture(pressed);
            // Swallow all keys involved in rebinding until their release.
            held_.fill(true);
            blocked_.fill(true);
            repeat_.fill(0.35f);
        }
        return;
    }
    capture_index_ = -1;
    constexpr std::array<uint32_t,7> aliases {0,0x68,0x62,0x64,0x66,0x65,0x60};
    if(prime_) {
        for(size_t i=0;i<held_.size();++i) {
            const uint32_t key=cfg.keys[i];
            const bool down=(key>0 && key<255 && f->key_down(key)) ||
                            (aliases[i]!=0 && f->key_down(aliases[i]));
            held_[i]=down;blocked_[i]=down;repeat_[i]=0.35f;
        }
        prime_=false;
        return;
    }
    bool emitted = false;
    for (size_t i=0; i<held_.size(); ++i) {
        const uint32_t key = cfg.keys[i];
        const bool down = (key > 0 && key < 255 && f->key_down(key)) ||
                          (aliases[i] != 0 && f->key_down(aliases[i]));
        if(blocked_[i]) {
            if(!down) {blocked_[i]=false;held_[i]=false;repeat_[i]=0.35f;}
            continue;
        }
        bool fire = down && !held_[i];
        if (!down) repeat_[i] = 0.35f;
        else if (!held_[i]) repeat_[i] = 0.35f;
        else if (i>=1 && i<=4) {
            repeat_[i] -= dt;
            if (repeat_[i] <= 0.0f) { fire = true; repeat_[i] = 0.09f; }
        }
        held_[i] = down;
        if (fire && !emitted && (i==0 || view.open)) {
            dispatch(static_cast<Command>(i));
            emitted = true;
        }
    }
}
}
