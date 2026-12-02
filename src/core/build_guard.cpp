#include "build_guard.h"
#include <Windows.h>
#include <limits>

namespace s3 {
bool valid_host(const victory_mod_host_api* host) noexcept {
    return host && host->struct_size >= offsetof(victory_mod_host_api, abi_version) + sizeof(host->abi_version)
        && host->abi_version == VICTORY_MOD_SDK_ABI_VERSION;
}
bool compatible_title(const victory_mod_host_api* host) noexcept {
    if (!valid_host(host) || host->struct_size < offsetof(victory_mod_host_api, read_memory) + sizeof(host->read_memory)
        || !host->read_memory || !host->title_base || !host->title_size) return false;
    const auto base = host->title_base();
    constexpr size_t expected_size = 0x0B06D000;
    if (!base || host->title_size() != expected_size || base > (std::numeric_limits<uintptr_t>::max)() - expected_size) return false;
    IMAGE_DOS_HEADER dos{};
    if (!host->read_memory(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE
        || dos.e_lfanew < static_cast<LONG>(sizeof(dos))
        || static_cast<size_t>(dos.e_lfanew) > expected_size - sizeof(IMAGE_NT_HEADERS64)) return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!host->read_memory(base + static_cast<uint32_t>(dos.e_lfanew), &nt, sizeof(nt))) return false;
    return nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64
        && nt.FileHeader.TimeDateStamp == 0x6AF783D4 && nt.FileHeader.SizeOfOptionalHeader >= sizeof(IMAGE_OPTIONAL_HEADER64)
        && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC && nt.OptionalHeader.SizeOfImage == expected_size;
}
}
