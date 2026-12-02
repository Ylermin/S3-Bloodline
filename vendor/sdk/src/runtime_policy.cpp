#include "runtime_policy.h"
#include <array>
#include <charconv>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

namespace s3policy {
namespace {
std::string_view trim(std::string_view value) {
    const auto first = value.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    const auto last = value.find_last_not_of(" \t\r");
    return value.substr(first, last - first + 1);
}
bool integer(std::string_view text, uint32_t& result) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result, 10);
    return !text.empty() && parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}
}
Policy read(const std::filesystem::path& config_file) {
    try {
        std::error_code error;
        const auto size = std::filesystem::file_size(config_file, error);
        if (error || size == 0 || size > 4096) return {};
        std::ifstream input(config_file, std::ios::binary);
        if (!input) return {};
        Policy candidate;
        std::array<bool,6> seen{};
        std::string line;
        bool first_line = true;
        while (std::getline(input, line)) {
            if (first_line && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
            first_line = false;
            const auto text = trim(line);
            if (text.empty() || text.front() == '#' || text.front() == ';') continue;
            const auto equal = text.find('=');
            if (equal == std::string_view::npos) return {};
            const auto key = trim(text.substr(0, equal));
            const auto value = trim(text.substr(equal + 1));
            size_t index = seen.size();
            if (key == "mode") index = 0;
            else if (key == "delay_ms" || key == "poll_interval_ms") index = 1;
            else if (key == "trace_dx") index = 2;
            else if (key == "dred") index = 3;
            else if (key == "feature_mask") index = 4;
            else if (key == "framegen_off") index = 5;
            if (index >= seen.size() || seen[index]) return {};
            seen[index] = true;
            if (index == 0) {
                if (value == "safe" || value == "SAFE_MODE") candidate.mode = Mode::Safe;
                else if (value == "probe" || value == "host" || value == "HOST_ONLY") candidate.mode = Mode::Probe;
                else if (value == "overlay" || value == "OVERLAY_ONLY") candidate.mode = Mode::Overlay;
                else if (value == "gameplay" || value == "GAMEPLAY_ONLY") candidate.mode = Mode::Gameplay;
                else if (value == "full" || value == "FULL") candidate.mode = Mode::Full;
                else return {};
                continue;
            }
            uint32_t number = 0;
            if (!integer(value, number)) return {};
            if (index == 1) {
                if (key == "delay_ms") {
                    if (number < 3000 || number > 60000) return {};
                    // Legacy value was a proposed startup delay, never readiness evidence.
                    candidate.poll_interval_ms = 100;
                } else {
                    if (number < 10 || number > 1000) return {};
                    candidate.poll_interval_ms = number;
                }
            } else if (index == 2 || index == 3) {
                if (number > 1) return {};
                if (index == 2) candidate.trace_dx = number != 0;
                else candidate.dred = number != 0;
            } else if (index == 4) {
                if (number > 127) return {};
                candidate.feature_mask = number;
            } else {
                if (number > 1) return {};
                candidate.framegen_off = number != 0;
            }
        }
        if (input.bad() || !seen[0]) return {};
        if (candidate.mode == Mode::Full) {
            if (candidate.feature_mask == 0 || !candidate.framegen_off) return {};
        } else if ((candidate.mode == Mode::Gameplay) != (candidate.feature_mask != 0)) return {};
        if (candidate.framegen_off && candidate.mode != Mode::Overlay && candidate.mode != Mode::Full) return {};
        return candidate;
    } catch (...) {
        return {}; // Filesystem/parser failures must never enable a component.
    }
}
}
