#include "config.h"
#include <Windows.h>
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <locale>
#include <sstream>
#include <string>
#include <system_error>

namespace s3 {
namespace {
std::wstring environment(const wchar_t* name) {
    const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (!required || required > 32768) return {};
    std::wstring buffer(required, L'\0');
    const DWORD size = GetEnvironmentVariableW(name, buffer.data(), required);
    if (!size || size >= required) return {};
    buffer.resize(size);
    return buffer;
}
template<class T> bool parse(const std::string& value, T& out) {
    T parsed{};
    const auto r = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (r.ec != std::errc{} || r.ptr != value.data() + value.size()) return false;
    out = parsed;
    return true;
}
bool position_valid(const victory_vec3& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)
        && std::abs(p.x) <= 1'000'000 && std::abs(p.y) <= 1'000'000 && std::abs(p.z) <= 100'000;
}
}
bool valid_key(uint32_t key) noexcept {
    // Reserve Escape, F1/F5/F9 and numpad navigation for game/SDK and recovery.
    return key >= 8 && key <= 254 && key != VK_ESCAPE && key != VK_F1 && key != VK_F5 && key != VK_F9
        && key != VK_NUMPAD0 && key != VK_NUMPAD2 && key != VK_NUMPAD4 && key != VK_NUMPAD5
        && key != VK_NUMPAD6 && key != VK_NUMPAD8 && key != VK_DECIMAL;
}
std::filesystem::path config_path() {
    const auto override_dir = environment(L"S3_CONFIG_DIR");
    if (!override_dir.empty()) return std::filesystem::path(override_dir) / L"settings.ini";
    const auto local = environment(L"LOCALAPPDATA");
    if (local.empty()) return {};
    return std::filesystem::path(local) / L"S3" / L"settings.ini";
}
bool load_config(Config& config, const std::filesystem::path& path) {
    config = {};
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > 65536) return false;
    std::ifstream input(path);
    if (!input) return false;
    std::string line;
    auto candidate = config;
    std::array<bool,8> favorite_seen{};
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto equals = line.find('=');
        if (equals == std::string::npos) continue;
        const auto key = line.substr(0, equals), value = line.substr(equals + 1);
        int integer{}; float number{};
        if (key == "theme" && parse(value, integer) && integer >= 0 && integer < 5) candidate.theme = integer;
        else if (key == "scale" && parse(value, number) && std::isfinite(number) && number >= .6f && number <= 2.f) candidate.scale = number;
        else if (key == "x" && parse(value, number) && std::isfinite(number) && number >= 0 && number <= 3000) candidate.x = number;
        else if (key == "y" && parse(value, number) && std::isfinite(number) && number >= 0 && number <= 2000) candidate.y = number;
        else if (key == "opacity" && parse(value, number) && std::isfinite(number) && number >= .2f && number <= 1.f) candidate.opacity = number;
        else if (key == "fps" && parse(value, integer) && (integer == 0 || integer == 1)) candidate.fps = integer != 0;
        else if (key == "position" && parse(value, integer) && (integer == 0 || integer == 1)) candidate.position = integer != 0;
        else if (key.size() == 4 && key.compare(0,3,"key") == 0 && key[3] >= '0' && key[3] <= '6'
            && parse(value, integer) && valid_key(static_cast<uint32_t>(integer))) candidate.keys[key[3]-'0'] = static_cast<uint32_t>(integer);
        else if (key.size() == 9 && key.compare(0,8,"favorite") == 0 && key[8] >= '0' && key[8] <= '7') {
            std::istringstream stream(value); stream.imbue(std::locale::classic());
            victory_vec3 p{}; char comma1{}, comma2{};
            if (stream >> p.x >> comma1 >> p.y >> comma2 >> p.z && comma1 == ',' && comma2 == ',' && position_valid(p)) {
                stream >> std::ws;
                if (stream.eof()) { candidate.favorites[key[8]-'0'] = p; favorite_seen[key[8]-'0'] = true; }
            }
        }
    }
    for (size_t i=0; i<candidate.keys.size(); ++i)
        for (size_t j=0; j<i; ++j)
            if (candidate.keys[i] == candidate.keys[j]) { candidate.keys = Config{}.keys; i = candidate.keys.size(); break; }
    candidate.favorite_count = 0;
    for (size_t i=0; i<favorite_seen.size(); ++i)
        if (favorite_seen[i]) candidate.favorites[candidate.favorite_count++] = candidate.favorites[i];
    config = candidate;
    return !input.bad();
}
bool save_config(const Config& config, const std::filesystem::path& path) {
    if (path.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) return false;
    auto temporary = path; temporary += L".tmp";
    {
        std::ofstream out(temporary, std::ios::trunc);
        out.imbue(std::locale::classic()); out.precision(9);
        if (!out) return false;
        out << "# S3 preferences; gameplay switches deliberately not persisted\n"
            << "theme=" << config.theme << "\nscale=" << config.scale << "\nx=" << config.x
            << "\ny=" << config.y << "\nopacity=" << config.opacity << "\nfps=" << config.fps << "\nposition=" << config.position << '\n';
        for (size_t i=0; i<config.keys.size(); ++i) out << "key" << i << '=' << config.keys[i] << '\n';
        for (size_t i=0; i<std::min(config.favorite_count, config.favorites.size()); ++i) {
            const auto& p = config.favorites[i]; out << "favorite" << i << '=' << p.x << ',' << p.y << ',' << p.z << '\n';
        }
        out.flush(); if (!out) return false;
    }
    return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}
}
