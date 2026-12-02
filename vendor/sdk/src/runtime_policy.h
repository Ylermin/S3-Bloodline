#pragma once
#include <cstdint>
#include <filesystem>

namespace s3policy {
enum class Mode { Safe, Probe, Overlay, Gameplay, Full };
struct Policy {
    Mode mode = Mode::Safe;
    uint32_t poll_interval_ms = 100;
    bool trace_dx = false;
    bool dred = false;
    bool framegen_off = false; // explicit operator confirmation, not auto detection
    uint32_t feature_mask = 0;
};
// Read once before creating hooks or touching the graphics device. Any invalid
// configuration returns the all-disabled default; no environment override.
Policy read(const std::filesystem::path& config_file);
}
