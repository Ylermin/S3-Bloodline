#pragma once
#include <victory_mod_sdk.h>
namespace s3 {
bool valid_host(const victory_mod_host_api* host) noexcept;
bool compatible_title(const victory_mod_host_api* host) noexcept;
}
