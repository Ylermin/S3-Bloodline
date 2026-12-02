#pragma once
#include "core/model.h"
#include <filesystem>
namespace s3 {
std::filesystem::path config_path();
bool load_config(Config& config, const std::filesystem::path& path);
bool save_config(const Config& config, const std::filesystem::path& path);
bool valid_key(uint32_t key) noexcept;
}
