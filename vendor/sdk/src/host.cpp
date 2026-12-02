#include <Windows.h>
#include <TlHelp32.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <MinHook.h>
#include <imgui.h>
#include <imgui_impl_dx12.h>
#include <victory_mod_sdk.h>

#include "host.h"
#include "runtime_policy.h"
#include "dx_diagnostics.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace {

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using CreateChainForHwndFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffers1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);
using D3D12CreateDeviceFn = HRESULT(WINAPI*)(IUnknown*, D3D_FEATURE_LEVEL, REFIID, void**);
using CreateDXGIFactory1Fn = HRESULT(WINAPI*)(REFIID, void**);

PresentFn original_present = nullptr;
ResizeBuffersFn original_resize_buffers = nullptr;
CreateChainForHwndFn original_create_chain = nullptr;
Present1Fn original_present1 = nullptr;
ResizeBuffers1Fn original_resize_buffers1 = nullptr;
// Association is set only at a creation call observed by this host. No guessing
// from queues sharing a device. DXGI owns the reference stored on the chain.
constexpr GUID s3_queue_key = {0x5638b4e1,0xcac5,0x461e,{0x82,0x4d,0x66,0x50,0x8f,0x12,0x52,0xab}};
HMODULE host_module = nullptr;
// S3: fonts belong to the existing host atlas. No second renderer or DX hook.
ImFont* s3_regular = nullptr;
ImFont* s3_semibold = nullptr;

ImFont* s3_font(float size) {
    ImFont* result = size >= 18.0f ? s3_semibold : s3_regular;
    return result ? result : ImGui::GetFont();
}

ImFont* s3_load_font(int resource_id, ImGuiIO& io) {
    const HRSRC resource = FindResourceW(host_module, MAKEINTRESOURCEW(resource_id), RT_RCDATA);
    if (!resource) return nullptr;
    const DWORD size = SizeofResource(host_module, resource);
    const HGLOBAL loaded = LoadResource(host_module, resource);
    void* bytes = loaded ? LockResource(loaded) : nullptr;
    if (!bytes || size == 0) return nullptr;
    ImFontConfig config{};
    config.FontDataOwnedByAtlas = false;
    return io.Fonts->AddFontFromMemoryTTF(bytes, static_cast<int>(size), 22.0f, &config,
                                       io.Fonts->GetGlyphRangesDefault());
}

std::mutex overlay_mutex;
std::mutex log_mutex;
std::atomic_bool stopping = false;
std::array<uint8_t, 256> current_keys{};
std::array<uint8_t, 256> previous_keys{};

struct LoadedMod {
    HMODULE module = nullptr;
    const victory_mod_descriptor* descriptor = nullptr;
    bool enabled = true;
    std::filesystem::path path;
    std::filesystem::file_time_type write_time{};
    std::vector<void*> hooks; // targets installed by this mod, removed on hot reload
};

std::vector<LoadedMod> mods;
// Hooks installed while a mod callback runs are attributed to that mod (callbacks are serialized).
std::vector<void*>* hook_sink = nullptr;

std::filesystem::path host_path() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(host_module, path.data(), static_cast<DWORD>(path.size()));
    path.resize(length);
    return std::filesystem::path(path);
}

// The SDK's folder: beside the host DLL, named like it (%LOCALAPPDATA%\victory\mods\gta6-mod-sdk.dll
// -> %LOCALAPPDATA%\victory\mods\gta6-mod-sdk\). It holds the mod DLLs and the log. VIctory's
// native loader only loads the DLLs at the top of its mods folder, so it loads the host and the
// host loads these.
std::filesystem::path sdk_directory() {
    const std::filesystem::path host = host_path();
    return host.parent_path() / host.stem();
}

void VICTORY_MOD_CALL sdk_log(victory_mod_log_level level, const char* message) {
    const char* label = "INFO";
    if (level == VICTORY_MOD_LOG_WARNING) {
        label = "WARN";
    } else if (level == VICTORY_MOD_LOG_ERROR) {
        label = "ERROR";
    }
    const std::string line = std::string("[") + label + "] " + (message ? message : "") + "\r\n";
    OutputDebugStringA(("[gta6-mod-sdk] " + line).c_str());

    std::scoped_lock lock(log_mutex);
    const std::filesystem::path directory = sdk_directory();
    std::error_code ignored;
    std::filesystem::create_directories(directory, ignored);
    const std::filesystem::path log_path = directory / (host_path().stem().wstring() + L".log");
    HANDLE file = CreateFileW(
        log_path.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        CloseHandle(file);
    }
}

// A single strict parser, shared with the portable policy tests.
using HostMode = s3policy::Mode;
enum class HostState { Boot, HostInitialized, BuildVerified, WaitingForGame,
    GameReady, RendererInitializing, RendererReady, Running, Degraded, Failed };
constexpr const char* state_names[] = {"BOOT", "HOST_INITIALIZED", "BUILD_VERIFIED",
    "WAITING_FOR_GAME", "GAME_READY", "RENDERER_INITIALIZING", "RENDERER_READY",
    "RUNNING", "DEGRADED", "FAILED"};
std::atomic<int> state_index{-1};
s3policy::Policy policy{};
std::atomic_bool renderer_latched{false};
std::atomic_bool hooks_ready{false};
bool mods_ready = false; // under overlay_mutex
unsigned resize_depth = 0; // under overlay_mutex; handles nested resize calls
thread_local bool inside_present1 = false;
bool mode_wants_renderer() { return policy.mode == HostMode::Overlay || policy.mode == HostMode::Full; }
// Full mode permits only explicitly selected, build-checked feature groups.
bool full_native_policy() { return policy.mode == HostMode::Full && policy.feature_mask != 0 && policy.framegen_off; }
bool mode_wants_gameplay() { return full_native_policy() && (policy.feature_mask & ~2u) != 0; }
bool mode_wants_clock() { return full_native_policy() && (policy.feature_mask & 2u) != 0; }
std::atomic<uintptr_t> native_clock_base{0};
void set_state(HostState state, const char* detail) {
    const int next = static_cast<int>(state);
    const int prev = state_index.exchange(next);
    if (prev == next) return;
    std::string line = std::string("[STATE] ") + (prev < 0 ? "NONE" : state_names[prev]) + " -> " + state_names[next];
    if (detail && *detail) line += std::string(": ") + detail;
    sdk_log(VICTORY_MOD_LOG_INFO, line.c_str());
}
void dx_log(const char* line) { sdk_log(VICTORY_MOD_LOG_INFO, line); }
void latch_renderer(const char* why) {
    if (!renderer_latched.exchange(true)) {
        sdk_log(VICTORY_MOD_LOG_ERROR, why);
        set_state(HostState::Degraded, why);
    }
}
void load_runtime_policy() {
    policy = s3policy::read(sdk_directory() / L"s3-runtime.ini");
    s3dx::set_logger(dx_log);
    s3dx::configure(policy.trace_dx);
    const char* mode = policy.mode == HostMode::Safe ? "SAFE_MODE" :
        policy.mode == HostMode::Probe ? "HOST_ONLY" : policy.mode == HostMode::Overlay ? "OVERLAY_ONLY" :
        policy.mode == HostMode::Gameplay ? "GAMEPLAY_ONLY" : "FULL";
    char text[160]{};
    std::snprintf(text, sizeof(text), "Policy: mode=%s mask=%u poll_ms=%u trace_dx=%d dred=%d",
        mode, policy.feature_mask, policy.poll_interval_ms, int(policy.trace_dx), int(policy.dred));
    set_state(HostState::Boot, mode);
    sdk_log(VICTORY_MOD_LOG_INFO, text);
}

bool verified_image(uintptr_t base) {
    if (!base) return false;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < static_cast<LONG>(sizeof(IMAGE_DOS_HEADER)) || dos->e_lfanew > 0x10000) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        return nt->Signature == IMAGE_NT_SIGNATURE && nt->FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
            nt->FileHeader.TimeDateStamp == 0x6AF783D4u && nt->FileHeader.SizeOfOptionalHeader >= sizeof(IMAGE_OPTIONAL_HEADER64) &&
            nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC && nt->OptionalHeader.SizeOfImage == 0x0B06D000u;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uintptr_t VICTORY_MOD_CALL sdk_title_base() {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    MODULEENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    uintptr_t result = 0;
    if (Module32FirstW(snapshot, &entry)) {
        do {
            const std::wstring name = entry.szModule;
            const auto base = reinterpret_cast<uintptr_t>(entry.modBaseAddr);
            if ((name.starts_with(L"victory-image-") || name.starts_with(L"darner-image-")) && name.ends_with(L".dll") && verified_image(base)) {
                result = base; break;
            }
        } while (Module32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);
    return result;
}

size_t image_size(uintptr_t base) {
    if (!base) {
        return 0;
    }
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
            return 0;
        }
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) {
            return 0;
        }
        return nt->OptionalHeader.SizeOfImage;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

size_t VICTORY_MOD_CALL sdk_title_size() {
    return image_size(sdk_title_base());
}

bool readable_protection(DWORD protection) {
    if ((protection & PAGE_GUARD) || (protection & PAGE_NOACCESS)) {
        return false;
    }
    const DWORD access = protection & 0xff;
    return access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_WRITECOPY ||
        access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
}

bool writable_protection(DWORD protection) {
    if ((protection & PAGE_GUARD) || (protection & PAGE_NOACCESS)) {
        return false;
    }
    const DWORD access = protection & 0xff;
    return access == PAGE_READWRITE || access == PAGE_WRITECOPY ||
        access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
}

bool range_has_protection(uintptr_t address, size_t size, bool (*accepts)(DWORD)) {
    if (!address || !size || size > UINTPTR_MAX - address) {
        return false;
    }

    const uintptr_t end = address + size;
    uintptr_t cursor = address;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &region, sizeof(region)) || region.State != MEM_COMMIT ||
            !accepts(region.Protect)) {
            return false;
        }
        const uintptr_t region_end = reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize;
        if (region_end <= cursor) {
            return false;
        }
        cursor = std::min(end, region_end);
    }
    return true;
}

int VICTORY_MOD_CALL sdk_read_memory(uintptr_t address, void* output, size_t size) {
    if (!output || !range_has_protection(address, size, readable_protection)) {
        return 0;
    }
    __try {
        memcpy(output, reinterpret_cast<const void*>(address), size);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int VICTORY_MOD_CALL sdk_write_memory(uintptr_t address, const void* data, size_t size) {
    if (!mode_wants_gameplay() || !data || !range_has_protection(address, size, writable_protection)) {
        return 0;
    }
    __try {
        memcpy(reinterpret_cast<void*>(address), data, size);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

uintptr_t VICTORY_MOD_CALL sdk_scan_title(const uint8_t* pattern, const char* mask) {
    if (!pattern || !mask || !*mask) {
        return 0;
    }
    const uintptr_t base = sdk_title_base();
    const size_t size = image_size(base);
    const size_t pattern_size = strlen(mask);
    if (!base || pattern_size > size) {
        return 0;
    }

    const uintptr_t end = base + size;
    uintptr_t cursor = base;
    while (cursor < end) {
        MEMORY_BASIC_INFORMATION region{};
        if (!VirtualQuery(reinterpret_cast<const void*>(cursor), &region, sizeof(region))) {
            break;
        }
        const uintptr_t region_start = std::max(cursor, reinterpret_cast<uintptr_t>(region.BaseAddress));
        const uintptr_t region_end = std::min(end, reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize);
        if (region.State == MEM_COMMIT && readable_protection(region.Protect) && region_end - region_start >= pattern_size) {
            const auto* bytes = reinterpret_cast<const uint8_t*>(region_start);
            const size_t available = region_end - region_start;
            for (size_t i = 0; i <= available - pattern_size; ++i) {
                bool found = true;
                for (size_t j = 0; j < pattern_size; ++j) {
                    if (mask[j] == 'x' && bytes[i + j] != pattern[j]) {
                        found = false;
                        break;
                    }
                }
                if (found) {
                    return region_start + i;
                }
            }
        }
        cursor = region_end > cursor ? region_end : cursor + 0x1000;
    }
    return 0;
}

int VICTORY_MOD_CALL sdk_install_hook(void* target, void* detour, void** original) {
    if (!mode_wants_gameplay() || !target || !detour || !original) {
        return 0;
    }
    const MH_STATUS created = MH_CreateHook(target, detour, original);
    if (created != MH_OK) {
        return 0;
    }
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        return 0;
    }
    if (hook_sink) {
        hook_sink->push_back(target);
    }
    return 1;
}

// Restricted clock API: no legacy game::frame(), no title function calls or hooks.
// This RVA and the pair of uint32s are from game/core.cpp (build 6AF783D4).
constexpr uintptr_t s3_clock_rva = 0x0AB5CDD0;
bool clock_read(uintptr_t base, std::array<uint32_t, 2>& values) {
    return base && verified_image(base) &&
        sdk_read_memory(base + s3_clock_rva, values.data(), sizeof(values)) &&
        values[0] < 24 && values[1] < 60;
}
victory_game_result VICTORY_MOD_CALL clock_time(uint32_t* hour, uint32_t* minute) {
    if (!mode_wants_clock()) return VICTORY_GAME_UNAVAILABLE;
    std::array<uint32_t, 2> values{};
    if (!clock_read(native_clock_base.load(std::memory_order_acquire), values)) return VICTORY_GAME_NOT_READY;
    if (hour) *hour = values[0];
    if (minute) *minute = values[1];
    return VICTORY_GAME_OK;
}
int VICTORY_MOD_CALL clock_available(victory_game_feature feature) {
    if (feature == VICTORY_GAME_FEATURE_WORLD_CLOCK) return clock_time(nullptr, nullptr) == VICTORY_GAME_OK;
    if (!mode_wants_gameplay()) return 0;
    const auto index = static_cast<unsigned>(feature);
    if (index >= 7 || !(policy.feature_mask & (1u << index))) return 0;
    return game::api()->available(feature);
}
victory_game_result VICTORY_MOD_CALL clock_set(uint32_t hour, uint32_t minute) {
    if (hour >= 24 || minute >= 60) return VICTORY_GAME_INVALID_ARGUMENT;
    if (!mode_wants_clock()) return VICTORY_GAME_UNAVAILABLE;
    const auto base = native_clock_base.load(std::memory_order_acquire);
    std::array<uint32_t, 2> before{};
    if (!base || sdk_title_base() != base || !clock_read(base, before)) return VICTORY_GAME_NOT_READY;
    const auto address = base + s3_clock_rva;
    const std::array<uint32_t, 2> values{hour, minute};
    if (!range_has_protection(address, sizeof(values), writable_protection)) return VICTORY_GAME_FAILED;
    // Only this exact validated pair may be written. Never change page protection.
    __try { memcpy(reinterpret_cast<void*>(address), values.data(), sizeof(values)); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return VICTORY_GAME_FAULT; }
    sdk_log(VICTORY_MOD_LOG_INFO, "WorldClock: guarded time write completed");
    return VICTORY_GAME_OK;
}
const victory_game_api* VICTORY_MOD_CALL sdk_game() {
    static const victory_game_api clock_api = [] {
        victory_game_api api = *game::api();
        api.struct_size = sizeof(api);
        api.available = clock_available;
        api.world_time = clock_time;
        api.set_world_time = clock_set;
        return api;
    }();
    return full_native_policy() ? &clock_api : nullptr;
}

const victory_menu_api* VICTORY_MOD_CALL sdk_menu() {
    return menu::api();
}

const victory_mod_host_api host_api = {
    sizeof(victory_mod_host_api),
    VICTORY_MOD_SDK_ABI_VERSION,
    sdk_log,
    sdk_title_base,
    sdk_title_size,
    sdk_scan_title,
    nullptr, // no arbitrary mod hooks in this staged build
    sdk_read_memory,
    nullptr, // no arbitrary mod memory writes
    sdk_game,
    sdk_menu,
};

const victory_mod_descriptor* safe_query(victory_mod_query_fn query) {
    __try {
        return query();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool safe_on_load(void(VICTORY_MOD_CALL* callback)(const victory_mod_host_api*)) {
    __try {
        callback(&host_api);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool safe_on_frame(void(VICTORY_MOD_CALL* callback)(const victory_mod_frame*), const victory_mod_frame* frame) {
    __try {
        callback(frame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::vector<std::filesystem::path> mod_paths() {
    const std::filesystem::path directory = sdk_directory();
    std::error_code error;
    std::vector<std::filesystem::path> paths;
    if (!std::filesystem::is_directory(directory, error)) {
        return paths;
    }
    for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
        if (!error && entry.is_regular_file() && entry.path().filename() == L"S3.dll") {
            paths.push_back(entry.path());
        }
    }
    std::ranges::sort(paths);
    return paths;
}

bool load_mod(const std::filesystem::path& path, LoadedMod* out) {
    HMODULE module = LoadLibraryExW(
        path.c_str(),
        nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) {
        sdk_log(VICTORY_MOD_LOG_ERROR, ("Could not load mod: " + path.filename().string()).c_str());
        return false;
    }
    const auto query = reinterpret_cast<victory_mod_query_fn>(GetProcAddress(module, "victory_mod_query"));
    const victory_mod_descriptor* descriptor = query ? safe_query(query) : nullptr;
    if (!descriptor || descriptor->struct_size < sizeof(victory_mod_descriptor) ||
        descriptor->abi_version != VICTORY_MOD_SDK_ABI_VERSION || !descriptor->name) {
        sdk_log(VICTORY_MOD_LOG_ERROR, ("Invalid mod ABI: " + path.filename().string()).c_str());
        FreeLibrary(module);
        return false;
    }

    LoadedMod mod;
    mod.module = module;
    mod.descriptor = descriptor;
    mod.path = path;
    std::error_code error;
    mod.write_time = std::filesystem::last_write_time(path, error);
    hook_sink = &mod.hooks;
    menu::set_current(module, descriptor->name);
    const bool loaded = !descriptor->on_load || safe_on_load(descriptor->on_load);
    menu::set_current(nullptr, nullptr);
    hook_sink = nullptr;
    if (!loaded) {
        mod.enabled = false;
        menu::remove_owner(module);
        sdk_log(VICTORY_MOD_LOG_ERROR, (std::string("Mod crashed in on_load: ") + descriptor->name).c_str());
        menu::notify(VICTORY_MENU_BAD, (std::string(descriptor->name) + " crashed while loading").c_str());
    } else {
        const std::string version = descriptor->version ? descriptor->version : "unknown";
        sdk_log(VICTORY_MOD_LOG_INFO, (std::string("Loaded mod: ") + descriptor->name + " " + version).c_str());
        menu::notify(VICTORY_MENU_GOOD, (std::string(descriptor->name) + " " + version + " loaded").c_str());
    }
    *out = std::move(mod);
    return true;
}

void load_mods() {
    const auto paths = mod_paths();
    if (paths.empty()) {
        sdk_log(VICTORY_MOD_LOG_WARNING, "No mods found");
        return;
    }
    for (const auto& path : paths) {
        LoadedMod mod;
        if (load_mod(path, &mod)) {
            mods.push_back(std::move(mod));
        }
    }
}

bool safe_on_unload(void(VICTORY_MOD_CALL* callback)()) {
    __try {
        callback();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// F9: unload every mod whose DLL changed on disk (rebuilt, or renamed aside and replaced), then
// load it again; new DLLs in the mods folder are loaded too. Unchanged mods (including the Go
// runtime mod, which cannot be unloaded) are left alone. Runs on the render thread with
// overlay_mutex held, so no on_frame call is in progress.
void reload_changed_mods() {
    sdk_log(VICTORY_MOD_LOG_INFO, "Hot reload requested");
    size_t reloaded = 0;
    for (auto& mod : mods) {
        std::error_code error;
        const auto now = std::filesystem::last_write_time(mod.path, error);
        if (error || now == mod.write_time) {
            continue;
        }
        const std::string name = mod.descriptor && mod.descriptor->name ? mod.descriptor->name : "?";
        if (mod.descriptor && mod.descriptor->on_unload) {
            safe_on_unload(mod.descriptor->on_unload);
        }
        menu::remove_owner(mod.module);
        for (void* target : mod.hooks) {
            MH_DisableHook(target);
            MH_RemoveHook(target);
        }
        // Let title threads that were inside the mod's detours return before its code goes away.
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        FreeLibrary(mod.module);
        LoadedMod fresh;
        if (load_mod(mod.path, &fresh)) {
            mod = std::move(fresh);
            ++reloaded;
        } else {
            mod.module = nullptr;
            mod.descriptor = nullptr;
            mod.enabled = false;
            mod.hooks.clear();
            sdk_log(VICTORY_MOD_LOG_ERROR, ("Hot reload failed for " + name).c_str());
        }
    }
    for (const auto& path : mod_paths()) {
        const bool known = std::ranges::any_of(mods, [&](const LoadedMod& m) { return m.path == path; });
        LoadedMod mod;
        if (!known && load_mod(path, &mod)) {
            mods.push_back(std::move(mod));
            ++reloaded;
        }
    }
    sdk_log(VICTORY_MOD_LOG_INFO, ("Hot reload done: " + std::to_string(reloaded) + " mod(s) (re)loaded").c_str());
    if (reloaded == 0) {
        menu::notify(VICTORY_MENU_INFO, "Hot reload: nothing new to load");
    }
}

int VICTORY_MOD_CALL frame_key_pressed(uint32_t virtual_key);

// One frame for everything that draws or reads keys: the game bindings, each mod's on_frame, then
// the menu. Runs with overlay_mutex held.
void run_frame(const victory_mod_frame& frame) {
    if (mode_wants_gameplay()) game::frame_selected(frame.delta_seconds, policy.feature_mask);
    // Hot reload deliberately disabled during crash isolation.
    for (auto& mod : mods) {
        if (!mod.enabled || !mod.descriptor || !mod.descriptor->on_frame) {
            continue;
        }
        hook_sink = &mod.hooks;
        menu::set_current(mod.module, mod.descriptor->name);
        const bool ok = safe_on_frame(mod.descriptor->on_frame, &frame);
        menu::set_current(nullptr, nullptr);
        hook_sink = nullptr;
        if (!ok) {
            mod.enabled = false;
            menu::remove_owner(mod.module);
            sdk_log(VICTORY_MOD_LOG_ERROR, (std::string("Disabled mod after on_frame crash: ") + mod.descriptor->name).c_str());
        }
    }
    menu::frame(&frame);
}

void VICTORY_MOD_CALL frame_draw_text(float x, float y, float size, uint32_t color, const char* text) {
    if (!text || !ImGui::GetCurrentContext()) {
        return;
    }
    const ImU32 imgui_color = IM_COL32(
        (color >> 24) & 0xff,
        (color >> 16) & 0xff,
        (color >> 8) & 0xff,
        color & 0xff);
    ImGui::GetForegroundDrawList()->AddText(s3_font(size), size, ImVec2(x, y), imgui_color, text);
}

void VICTORY_MOD_CALL frame_draw_rect(float x, float y, float width, float height, uint32_t color) {
    if (!ImGui::GetCurrentContext() || width <= 0.0f || height <= 0.0f) {
        return;
    }
    const ImU32 imgui_color = IM_COL32(
        (color >> 24) & 0xff,
        (color >> 16) & 0xff,
        (color >> 8) & 0xff,
        color & 0xff);
    ImGui::GetForegroundDrawList()->AddRectFilled(ImVec2(x, y), ImVec2(x + width, y + height), imgui_color);
}

void VICTORY_MOD_CALL frame_measure_text(float size, const char* text, float* width, float* height) {
    if (width) {
        *width = 0.0f;
    }
    if (height) {
        *height = 0.0f;
    }
    if (!text || !ImGui::GetCurrentContext()) {
        return;
    }
    ImFont* font = s3_font(size);
    const ImVec2 base = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const float scale = 1.0f;
    if (width) {
        *width = base.x * scale;
    }
    if (height) {
        *height = base.y * scale;
    }
}

int VICTORY_MOD_CALL frame_key_down(uint32_t virtual_key) {
    return virtual_key < current_keys.size() && current_keys[virtual_key] ? 1 : 0;
}

int VICTORY_MOD_CALL frame_key_pressed(uint32_t virtual_key) {
    return virtual_key < current_keys.size() && current_keys[virtual_key] && !previous_keys[virtual_key] ? 1 : 0;
}

void poll_keys() {
    previous_keys = current_keys;
    for (size_t key = 0; key < current_keys.size(); ++key) {
        current_keys[key] = (GetAsyncKeyState(static_cast<int>(key)) & 0x8000) != 0;
    }
}

struct FrameResources {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12Resource> back_buffer;
    D3D12_CPU_DESCRIPTOR_HANDLE rtv{};
};

bool same_device(ID3D12Device* left, ID3D12Device* right) {
    ComPtr<IUnknown> a, b;
    return left && right && SUCCEEDED(left->QueryInterface(IID_PPV_ARGS(&a))) &&
        SUCCEEDED(right->QueryInterface(IID_PPV_ARGS(&b))) && a.Get() == b.Get();
}

class Overlay {
public:
    bool initialize(IDXGISwapChain* chain, ID3D12CommandQueue* queue) {
        DXGI_SWAP_CHAIN_DESC desc{};
        if (!s3dx::check(nullptr, "SwapChain.GetDesc", chain->GetDesc(&desc)) ||
            !s3dx::check(nullptr, "SwapChain.GetDevice", chain->GetDevice(IID_PPV_ARGS(&device_)))) return false;
        ComPtr<ID3D12Device> queue_device;
        if (!queue || queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT ||
            FAILED(queue->GetDevice(IID_PPV_ARGS(&queue_device))) || !same_device(device_.Get(), queue_device.Get())) return false;
        // Conservative supported subset: no shared/protected/read-only or multisample buffers.
        char info[256]{};
        std::snprintf(info, sizeof(info), "Chain: %ux%u buffers=%u format=%u usage=0x%X flags=0x%X effect=%u",
            desc.BufferDesc.Width, desc.BufferDesc.Height, desc.BufferCount, unsigned(desc.BufferDesc.Format),
            desc.BufferUsage, desc.Flags, unsigned(desc.SwapEffect));
        sdk_log(VICTORY_MOD_LOG_INFO, info);
        if (desc.BufferCount < 2 || desc.BufferCount > 16 || !desc.BufferDesc.Width || !desc.BufferDesc.Height ||
            desc.BufferDesc.Format == DXGI_FORMAT_UNKNOWN || desc.SampleDesc.Count != 1 ||
            !(desc.BufferUsage & DXGI_USAGE_RENDER_TARGET_OUTPUT) || (desc.BufferUsage & DXGI_USAGE_READ_ONLY) ||
            (desc.Flags & (DXGI_SWAP_CHAIN_FLAG_RESTRICTED_CONTENT | DXGI_SWAP_CHAIN_FLAG_RESTRICT_SHARED_RESOURCE_DRIVER |
                           DXGI_SWAP_CHAIN_FLAG_DISPLAY_ONLY | DXGI_SWAP_CHAIN_FLAG_HW_PROTECTED)) ||
            (desc.SwapEffect != DXGI_SWAP_EFFECT_FLIP_DISCARD && desc.SwapEffect != DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL)) return false;
        D3D12_FEATURE_DATA_FORMAT_SUPPORT support{desc.BufferDesc.Format};
        if (!check("Device.CheckFeatureSupport", device_->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support))) ||
            !(support.Support1 & D3D12_FORMAT_SUPPORT1_RENDER_TARGET) || !(support.Support1 & D3D12_FORMAT_SUPPORT1_BLENDABLE)) return false;
        if (!check("SwapChain.QueryInterface3", chain->QueryInterface(IID_PPV_ARGS(&chain_)))) return false;
        queue_ = queue;
        width_ = desc.BufferDesc.Width; height_ = desc.BufferDesc.Height;
        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; heap.NumDescriptors = desc.BufferCount;
        if (!check("Device.CreateRTVHeap", device_->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&rtv_heap_)))) return false;
        heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors = 1; heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (!check("Device.CreateSRVHeap", device_->CreateDescriptorHeap(&heap, IID_PPV_ARGS(&srv_heap_)))) return false;
        auto rtv = rtv_heap_->GetCPUDescriptorHandleForHeapStart();
        const UINT step = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        frames_.resize(desc.BufferCount);
        for (UINT i = 0; i < desc.BufferCount; ++i) {
            auto& f = frames_[i];
            if (!check("SwapChain.GetBuffer", chain_->GetBuffer(i, IID_PPV_ARGS(&f.back_buffer)))) return false;
            const auto rd = f.back_buffer->GetDesc();
            ComPtr<ID3D12Device> owner;
            D3D12_HEAP_PROPERTIES props{}; D3D12_HEAP_FLAGS flags{};
            char buffer_info[320]{};
            std::snprintf(buffer_info, sizeof(buffer_info),
                "BackBuffer[%u]: dimension=%u resource_flags=0x%X samples=%u array=%u mips=%u format=%u chain_format=%u",
                unsigned(i), unsigned(rd.Dimension), unsigned(rd.Flags), unsigned(rd.SampleDesc.Count),
                unsigned(rd.DepthOrArraySize), unsigned(rd.MipLevels), unsigned(rd.Format), unsigned(desc.BufferDesc.Format));
            sdk_log(VICTORY_MOD_LOG_INFO, buffer_info);
            auto refuse_buffer = [i](const char* reason) {
                char message[256]{};
                std::snprintf(message, sizeof(message), "Overlay refused: BackBuffer[%u]: %s", unsigned(i), reason);
                sdk_log(VICTORY_MOD_LOG_WARNING, message);
                return false;
            };
            if (rd.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D) return refuse_buffer("not a TEXTURE2D");
            if (!(rd.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)) return refuse_buffer("ALLOW_RENDER_TARGET missing");
            if (rd.SampleDesc.Count != 1) return refuse_buffer("unsupported sample count");
            if (rd.DepthOrArraySize != 1) return refuse_buffer("unsupported array size");
            if (rd.MipLevels != 1) return refuse_buffer("unsupported mip count");
            if (rd.Format != desc.BufferDesc.Format) return refuse_buffer("resource format differs from swap chain");
            if (!check("Resource.GetDevice", f.back_buffer->GetDevice(IID_PPV_ARGS(&owner)))) return refuse_buffer("GetDevice failed");
            if (!same_device(owner.Get(), device_.Get())) return refuse_buffer("resource device identity mismatch");
            if (!check("Resource.GetHeapProperties", f.back_buffer->GetHeapProperties(&props, &flags))) return refuse_buffer("GetHeapProperties failed");
            std::snprintf(buffer_info, sizeof(buffer_info), "BackBuffer[%u]: heap_type=%u heap_flags=0x%X",
                unsigned(i), unsigned(props.Type), unsigned(flags));
            sdk_log(VICTORY_MOD_LOG_INFO, buffer_info);
            if (flags & (D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER)) return refuse_buffer("shared heap rejected by diagnostic policy");
            if (!check("Device.CreateCommandAllocator", device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&f.allocator)))) return false;
            f.rtv = rtv;
            device_->CreateRenderTargetView(f.back_buffer.Get(), nullptr, f.rtv); // void API
            s3dx::event("Device.CreateRenderTargetView");
            if (!check("Device.AfterCreateRTV", device_->GetDeviceRemovedReason())) return false;
            rtv.ptr += step;
        }
        if (!check("Device.CreateCommandList", device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frames_[0].allocator.Get(), nullptr, IID_PPV_ARGS(&list_))) ||
            !check("CommandList.Close.Initial", list_->Close()) ||
            !check("Device.CreateFence", device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)))) return false;
        IMGUI_CHECKVERSION();
        context_ = ImGui::CreateContext();
        ImGui::StyleColorsDark();
        auto& io = ImGui::GetIO(); io.IniFilename = nullptr; io.LogFilename = nullptr;
        s3_regular = s3_load_font(101, io); s3_semibold = s3_load_font(102, io);
        if (s3_regular) io.FontDefault = s3_regular;
        ImGui_ImplDX12_InitInfo init{};
        init.Device = device_.Get(); init.CommandQueue = queue_.Get(); init.NumFramesInFlight = 1;
        init.RTVFormat = desc.BufferDesc.Format; init.DSVFormat = DXGI_FORMAT_UNKNOWN;
        init.SrvDescriptorHeap = srv_heap_.Get();
        init.LegacySingleSrvCpuDescriptor = srv_heap_->GetCPUDescriptorHandleForHeapStart();
        init.LegacySingleSrvGpuDescriptor = srv_heap_->GetGPUDescriptorHandleForHeapStart();
        backend_ = ImGui_ImplDX12_Init(&init);
        if (!backend_) return false;
        last_frame_ = std::chrono::steady_clock::now();
        return true;
    }
    ~Overlay() {
        // All callers prove completion (or device removal) before destroying.
        if (context_) {
            ImGui::SetCurrentContext(context_);
            if (backend_) ImGui_ImplDX12_Shutdown();
            ImGui::DestroyContext(context_);
            s3_regular = s3_semibold = nullptr;
        }
    }
    bool matches(IDXGISwapChain* chain) const {
        ComPtr<IUnknown> a,b;
        return chain_ && SUCCEEDED(chain_->QueryInterface(IID_PPV_ARGS(&a))) &&
            SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(&b))) && a.Get() == b.Get();
    }
    bool can_release() {
        if (device_ && FAILED(device_->GetDeviceRemovedReason())) return true;
        if (uncertain_submission_) return false;
        if (submitted_) {
            if (!fence_) return false;
            const auto completed = fence_->GetCompletedValue();
            if (completed == UINT64_MAX || completed < fence_value_) return false;
        }
        if (backend_) { ImGui::SetCurrentContext(context_); return ImGui_ImplDX12_CanShutdown(); }
        return true;
    }
    bool render() {
        ImGui::SetCurrentContext(context_);
        if (!check("Device.BeforeFrame", device_->GetDeviceRemovedReason()) || uncertain_submission_) return false;
        if (submitted_) {
            const auto completed = fence_->GetCompletedValue();
            if (completed == UINT64_MAX) return check("Fence.DeviceRemoved", DXGI_ERROR_DEVICE_REMOVED);
            if (completed < fence_value_) return true; // one global in-flight slot, no wait in Present
            submitted_ = false;
        }
        if (!objects_created_) {
            if (!ImGui_ImplDX12_CreateDeviceObjects() || ImGui_ImplDX12_HasError()) return false;
            objects_created_ = true;
        }
        // Atlas upload is asynchronous. Do not start a frame until its fence completes.
        if (!ImGui_ImplDX12_CanShutdown()) return !ImGui_ImplDX12_HasError();
        if (ImGui_ImplDX12_HasError() || !check("Device.AfterAtlas", device_->GetDeviceRemovedReason())) return false;
        const UINT index = chain_->GetCurrentBackBufferIndex();
        if (index >= frames_.size()) return false;
        auto& f = frames_[index];
        const auto now = std::chrono::steady_clock::now();
        const float delta = std::clamp(std::chrono::duration<float>(now-last_frame_).count(), 1.f/240.f, .1f);
        last_frame_ = now;
        auto& io = ImGui::GetIO(); io.DisplaySize = ImVec2(float(width_), float(height_)); io.DeltaTime = delta;
        ImGui::NewFrame(); poll_keys();
        if (!mods_ready) { load_mods(); mods_ready = true; }
        set_state(HostState::Running, "renderer and atlas ready");
        const victory_mod_frame frame{sizeof(victory_mod_frame), width_, height_, delta, frame_draw_text,
            frame_measure_text, frame_key_down, frame_key_pressed, frame_draw_rect};
        run_frame(frame); ImGui::Render();
        auto* draw = ImGui::GetDrawData();
        if (!draw || draw->TotalVtxCount == 0 || draw->TotalIdxCount == 0) return true;
        if (!check("Allocator.Reset", f.allocator->Reset()) || !check("List.Reset", list_->Reset(f.allocator.Get(), nullptr))) return false;
        D3D12_RESOURCE_BARRIER barrier{};
        barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        barrier.Transition.pResource = f.back_buffer.Get(); barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
        barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT; barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
        list_->ResourceBarrier(1, &barrier); s3dx::event("Overlay.Barrier.PresentToRT");
        list_->OMSetRenderTargets(1, &f.rtv, FALSE, nullptr);
        ID3D12DescriptorHeap* heaps[]{srv_heap_.Get()}; list_->SetDescriptorHeaps(1, heaps);
        ImGui_ImplDX12_RenderDrawData(draw, list_.Get());
        std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
        list_->ResourceBarrier(1, &barrier); s3dx::event("Overlay.Barrier.RTToPresent");
        const HRESULT closed = list_->Close();
        if (!check("List.Close", closed) || ImGui_ImplDX12_HasError()) return false; // NEVER retry without barriers
        ID3D12CommandList* lists[]{list_.Get()};
        uncertain_submission_ = true;
        queue_->ExecuteCommandLists(1, lists); s3dx::event("Overlay.ExecuteCommandLists");
        if (!check("Queue.Signal", queue_->Signal(fence_.Get(), fence_value_+1))) return false;
        ++fence_value_; submitted_ = true; uncertain_submission_ = false;
        return check("Device.AfterSubmit", device_->GetDeviceRemovedReason());
    }
    ID3D12Device* device() const { return device_.Get(); }
private:
    bool check(const char* op, HRESULT hr) { return s3dx::check(device_.Get(), op, hr); }
    bool backend_ = false, objects_created_ = false, submitted_ = false, uncertain_submission_ = false;
    UINT width_ = 0, height_ = 0; UINT64 fence_value_ = 0;
    ImGuiContext* context_ = nullptr;
    std::chrono::steady_clock::time_point last_frame_{};
    ComPtr<ID3D12Device> device_; ComPtr<ID3D12CommandQueue> queue_; ComPtr<IDXGISwapChain3> chain_;
    ComPtr<ID3D12DescriptorHeap> rtv_heap_, srv_heap_; ComPtr<ID3D12GraphicsCommandList> list_;
    ComPtr<ID3D12Fence> fence_; std::vector<FrameResources> frames_;
};

// Deliberately retain at most one failed overlay until process exit if work is
// still pending/unsignaled. No repeated recreation or release of live resources.
Overlay* overlay = nullptr;
void dispose_if_safe() {
    if (overlay && overlay->can_release()) { delete overlay; overlay = nullptr; }
}
ComPtr<ID3D12CommandQueue> queue_for(IDXGISwapChain* chain) {
    ComPtr<IUnknown> tagged; UINT bytes = sizeof(IUnknown*);
    if (FAILED(chain->GetPrivateData(s3_queue_key, &bytes, tagged.GetAddressOf())) || !tagged || bytes != sizeof(IUnknown*)) return nullptr;
    ComPtr<ID3D12CommandQueue> q;
    if (FAILED(tagged.As(&q)) || q->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT) return nullptr;
    return q;
}
HRESULT STDMETHODCALLTYPE hook_create_chain(IDXGIFactory2* factory, IUnknown* device, HWND window,
    const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* full, IDXGIOutput* output, IDXGISwapChain1** result) {
    const HRESULT hr = original_create_chain(factory, device, window, desc, full, output, result);
    if (SUCCEEDED(hr) && result && *result && device) {
        ComPtr<ID3D12CommandQueue> q;
        if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&q))) && q->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT)
            s3dx::check(nullptr, "SwapChain.TagExactCreationQueue", (*result)->SetPrivateDataInterface(s3_queue_key, q.Get()));
    }
    return hr;
}
void before_present(IDXGISwapChain* chain, UINT flags) {
    if (!hooks_ready || inside_present1 || (flags & DXGI_PRESENT_TEST) || renderer_latched) return;
    std::scoped_lock lock(overlay_mutex);
    if (resize_depth || renderer_latched) return;
    // Ignore auxiliary chains. Do not switch a live renderer to another chain.
    if (overlay && !overlay->matches(chain)) return;
    if (!overlay) {
        DXGI_SWAP_CHAIN_DESC candidate_desc{};
        if (FAILED(chain->GetDesc(&candidate_desc)) || !candidate_desc.OutputWindow ||
            candidate_desc.OutputWindow != GetForegroundWindow() || candidate_desc.BufferDesc.Width < 320 || candidate_desc.BufferDesc.Height < 200) return;
        auto q = queue_for(chain);
        if (!q) { static bool noted=false; if (!noted) { noted=true; sdk_log(VICTORY_MOD_LOG_WARNING,"No exact creation queue observed; no overlay submission"); } return; }
        static auto last_probe = std::chrono::steady_clock::time_point{};
        const auto now = std::chrono::steady_clock::now();
        if (now - last_probe < std::chrono::milliseconds(policy.poll_interval_ms)) return;
        last_probe = now;
        if (!sdk_title_base()) return;
        set_state(HostState::BuildVerified,"supported title mapped");
        set_state(HostState::RendererInitializing,"creation queue observed");
        auto candidate = std::make_unique<Overlay>();
        if (!candidate->initialize(chain, q.Get())) {
            if (!candidate->can_release()) overlay = candidate.release();
            latch_renderer("Overlay initialization refused or failed"); return;
        }
        overlay = candidate.release();
        set_state(HostState::RendererReady,"back-buffer checks passed; atlas not yet ready");
    }
    if (!overlay->render()) { latch_renderer("Overlay rendering failed; no retry"); dispose_if_safe(); }
}
void after_present(IDXGISwapChain* chain, HRESULT hr) {
    if (hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET && hr != DXGI_ERROR_ACCESS_DENIED) return;
    std::scoped_lock lock(overlay_mutex);
    if (overlay && overlay->matches(chain)) { s3dx::check(overlay->device(), "OriginalPresent", hr); latch_renderer("Original Present failed"); dispose_if_safe(); }
}
HRESULT STDMETHODCALLTYPE hook_present(IDXGISwapChain* chain, UINT sync, UINT flags) {
    before_present(chain, flags); const HRESULT hr = original_present(chain, sync, flags); after_present(chain, hr); return hr;
}
HRESULT STDMETHODCALLTYPE hook_present1(IDXGISwapChain1* chain, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* params) {
    // Present1 may specify dirty rectangles: do not draw into that path.
    if (!(flags & DXGI_PRESENT_TEST)) { std::scoped_lock lock(overlay_mutex); if (overlay && overlay->matches(chain)) { latch_renderer("Present1 on active overlay chain: unsupported"); dispose_if_safe(); } }
    const bool previous = inside_present1; inside_present1 = true;
    const HRESULT hr = original_present1(chain, sync, flags, params);
    inside_present1 = previous; after_present(chain, hr); return hr;
}
void before_resize(IDXGISwapChain* chain) {
    std::scoped_lock lock(overlay_mutex);
    ++resize_depth;
    if (overlay && overlay->matches(chain)) {
        // Keep resize from racing a new renderer. A short bounded drain is only
        // on resize (never Present); if not proven safe, retain and latch.
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (!overlay->can_release() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        dispose_if_safe();
        if (overlay) latch_renderer("Resize while overlay GPU work pending; retained references");
    }
}
void after_resize() { std::scoped_lock lock(overlay_mutex); if (resize_depth) --resize_depth; }
HRESULT STDMETHODCALLTYPE hook_resize_buffers(IDXGISwapChain* chain, UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags) {
    before_resize(chain); const HRESULT hr = original_resize_buffers(chain,count,w,h,format,flags); after_resize(); return hr;
}
HRESULT STDMETHODCALLTYPE hook_resize_buffers1(IDXGISwapChain3* chain, UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags, const UINT* nodes, IUnknown* const* queues) {
    before_resize(chain);
    // Per-buffer queues may change. Invalidate the previous proof regardless of outcome.
    chain->SetPrivateDataInterface(s3_queue_key, nullptr);
    const HRESULT hr = original_resize_buffers1(chain,count,w,h,format,flags,nodes,queues); after_resize(); return hr;
}

bool install_render_hooks() {
    HMODULE d3d12 = nullptr, dxgi = nullptr;
    while (!stopping && (!(d3d12=GetModuleHandleW(L"d3d12.dll")) || !(dxgi=GetModuleHandleW(L"dxgi.dll"))))
        std::this_thread::sleep_for(std::chrono::milliseconds(policy.poll_interval_ms));
    if (stopping) return false;
    const auto create_device = reinterpret_cast<D3D12CreateDeviceFn>(GetProcAddress(d3d12,"D3D12CreateDevice"));
    const auto create_factory = reinterpret_cast<CreateDXGIFactory1Fn>(GetProcAddress(dxgi,"CreateDXGIFactory1"));
    if (!create_device || !create_factory) return false;
    if (policy.dred) s3dx::enable_dred(); // may already be too late for the title device
    ComPtr<ID3D12Device> device; ComPtr<IDXGIFactory2> factory; ComPtr<ID3D12CommandQueue> queue;
    if (!s3dx::check(nullptr,"Bootstrap.CreateDevice",create_device(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device))) ||
        !s3dx::check(nullptr,"Bootstrap.CreateFactory",create_factory(IID_PPV_ARGS(&factory)))) return false;
    D3D12_COMMAND_QUEUE_DESC qd{}; qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (!s3dx::check(device.Get(),"Bootstrap.CreateQueue",device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)))) return false;
    HWND window = CreateWindowExW(0,L"STATIC",L"S3HookBootstrap",WS_OVERLAPPED,0,0,8,8,nullptr,nullptr,nullptr,nullptr);
    if (!window) return false;
    DXGI_SWAP_CHAIN_DESC1 desc{}; desc.Width=8; desc.Height=8; desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count=1; desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; desc.BufferCount=2; desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
    ComPtr<IDXGISwapChain1> chain; ComPtr<IDXGISwapChain3> chain3;
    const HRESULT hr = factory->CreateSwapChainForHwnd(queue.Get(),window,&desc,nullptr,nullptr,&chain);
    if (FAILED(hr) || FAILED(chain.As(&chain3))) { DestroyWindow(window); return false; }
    const auto fv = *reinterpret_cast<void***>(factory.Get()); const auto sv = *reinterpret_cast<void***>(chain3.Get());
    const auto init = MH_Initialize();
    if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) { chain3.Reset(); chain.Reset(); DestroyWindow(window); return false; }
    struct Hook { void* target; void* detour; void** original; };
    Hook hooks[] = {{fv[15],reinterpret_cast<void*>(&hook_create_chain),reinterpret_cast<void**>(&original_create_chain)},
        {sv[8],reinterpret_cast<void*>(&hook_present),reinterpret_cast<void**>(&original_present)},
        {sv[13],reinterpret_cast<void*>(&hook_resize_buffers),reinterpret_cast<void**>(&original_resize_buffers)},
        {sv[22],reinterpret_cast<void*>(&hook_present1),reinterpret_cast<void**>(&original_present1)},
        {sv[39],reinterpret_cast<void*>(&hook_resize_buffers1),reinterpret_cast<void**>(&original_resize_buffers1)}};
    std::vector<void*> owned;
    bool ok = true;
    for (const auto& h : hooks) {
        const auto result = MH_CreateHook(h.target,h.detour,h.original);
        if (result != MH_OK) { sdk_log(VICTORY_MOD_LOG_ERROR,MH_StatusToString(result)); ok=false; break; }
        owned.push_back(h.target);
    }
    if (ok) for (void* target : owned) {
        const auto result = MH_QueueEnableHook(target);
        if (result != MH_OK) { sdk_log(VICTORY_MOD_LOG_ERROR,MH_StatusToString(result)); ok=false; break; }
    }
    if (ok) {
        const auto result = MH_ApplyQueued();
        if (result != MH_OK) { sdk_log(VICTORY_MOD_LOG_ERROR,MH_StatusToString(result)); ok=false; }
    }
    if (!ok) { for (void* target : owned) MH_DisableHook(target); for (void* target : owned) MH_RemoveHook(target); }
    hooks_ready = ok;
    chain3.Reset(); chain.Reset(); DestroyWindow(window);
    return ok;
}

// ---------------------------------------------------------------------------
// External window mode (when external-window.txt is in the SDK's folder).
//
// The overlay above draws into the title's back buffers, which frame generation's proxy swap
// chain does not allow (the device is removed). In this mode nothing of D3D12 or DXGI is hooked:
// the mods' frames run on this DLL's own thread, and what they draw goes to a click-through,
// always-on-top window of our own placed over the title's window (GDI, color-keyed). The mods
// see the same victory_mod_frame; width and height are the title window's client size.
// ---------------------------------------------------------------------------

struct ExternalCommand {
    bool text = false;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float size = 0.0f;
    uint32_t color = 0;
    std::wstring string;
};

constexpr COLORREF external_key = RGB(0, 0, 1); // drawn as nothing
constexpr uint32_t external_key_pixel = 1;      // the same as a BGRX pixel

std::vector<ExternalCommand> external_commands;
HDC external_dc = nullptr;
std::vector<std::pair<int, HFONT>> external_fonts;
bool external_repaint = false;

HFONT external_font(float size) {
    const int height = std::max(10, static_cast<int>(std::lround(size)));
    for (const auto& [known, font] : external_fonts) {
        if (known == height) {
            return font;
        }
    }
    HFONT font = CreateFontW(height, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
        CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Segoe UI");
    external_fonts.emplace_back(height, font);
    return font;
}

std::wstring external_widen(const char* utf8) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    if (length <= 1) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(length), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, wide.data(), length)) return {};
    wide.resize(static_cast<size_t>(length - 1));
    return wide;
}

void VICTORY_MOD_CALL external_draw_text(float x, float y, float size, uint32_t color, const char* text) {
    if (!text || !*text) {
        return;
    }
    ExternalCommand command;
    command.text = true;
    command.x = x;
    command.y = y;
    command.size = size;
    command.color = color;
    command.string = external_widen(text);
    external_commands.push_back(std::move(command));
}

void VICTORY_MOD_CALL external_draw_rect(float x, float y, float width, float height, uint32_t color) {
    if (width <= 0.0f || height <= 0.0f) {
        return;
    }
    ExternalCommand command;
    command.x = x;
    command.y = y;
    command.width = width;
    command.height = height;
    command.color = color;
    external_commands.push_back(std::move(command));
}

SIZE external_text_size(float size, const std::wstring& text) {
    SIZE extent{};
    if (external_dc && !text.empty()) {
        SelectObject(external_dc, external_font(size));
        GetTextExtentPoint32W(external_dc, text.c_str(), static_cast<int>(text.size()), &extent);
    }
    return extent;
}

void VICTORY_MOD_CALL external_measure_text(float size, const char* text, float* width, float* height) {
    SIZE extent{};
    if (text) {
        extent = external_text_size(size, external_widen(text));
    }
    if (width) {
        *width = static_cast<float>(extent.cx);
    }
    if (height) {
        *height = static_cast<float>(extent.cy);
    }
}

LRESULT CALLBACK external_window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        BeginPaint(window, &paint);
        EndPaint(window, &paint);
        external_repaint = true;
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    default:
        return DefWindowProcW(window, message, wparam, lparam);
    }
}

struct ExternalSearch {
    HWND ours = nullptr;
    HWND best = nullptr;
    LONG best_area = 0;
};

BOOL CALLBACK external_enum(HWND window, LPARAM lparam) {
    auto* search = reinterpret_cast<ExternalSearch*>(lparam);
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process != GetCurrentProcessId() || window == search->ours || !IsWindowVisible(window) ||
        GetWindow(window, GW_OWNER) != nullptr) {
        return TRUE;
    }
    RECT client{};
    if (!GetClientRect(window, &client)) {
        return TRUE;
    }
    const LONG area = (client.right - client.left) * (client.bottom - client.top);
    if (area > search->best_area) {
        search->best_area = area;
        search->best = window;
    }
    return TRUE;
}

// The title's window: this process's largest visible top-level window.
HWND external_title_window(HWND ours) {
    ExternalSearch search;
    search.ours = ours;
    EnumWindows(external_enum, reinterpret_cast<LPARAM>(&search));
    return search.best_area >= 320 * 200 ? search.best : nullptr;
}

struct ExternalSurface {
    HBITMAP bitmap = nullptr;
    uint32_t* pixels = nullptr;
    int width = 0;
    int height = 0;
};

bool external_surface_fit(ExternalSurface* surface, int width, int height) {
    if (surface->bitmap && surface->width == width && surface->height == height) {
        return true;
    }
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height; // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(external_dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) {
        return false;
    }
    SelectObject(external_dc, bitmap);
    if (surface->bitmap) {
        DeleteObject(surface->bitmap);
    }
    surface->bitmap = bitmap;
    surface->pixels = static_cast<uint32_t*>(bits);
    surface->width = width;
    surface->height = height;
    return true;
}

// What the commands cover, clipped to the surface. Empty when they draw nothing in it.
RECT external_bounds(const ExternalSurface& surface) {
    RECT bounds{surface.width, surface.height, 0, 0};
    for (const auto& command : external_commands) {
        RECT box{};
        box.left = static_cast<LONG>(std::floor(command.x));
        box.top = static_cast<LONG>(std::floor(command.y));
        if (command.text) {
            const SIZE extent = external_text_size(command.size, command.string);
            box.right = box.left + extent.cx + 2;
            box.bottom = box.top + extent.cy + 2;
        } else {
            box.right = static_cast<LONG>(std::ceil(command.x + command.width));
            box.bottom = static_cast<LONG>(std::ceil(command.y + command.height));
        }
        bounds.left = std::min(bounds.left, box.left);
        bounds.top = std::min(bounds.top, box.top);
        bounds.right = std::max(bounds.right, box.right);
        bounds.bottom = std::max(bounds.bottom, box.bottom);
    }
    bounds.left = std::clamp<LONG>(bounds.left, 0, surface.width);
    bounds.top = std::clamp<LONG>(bounds.top, 0, surface.height);
    bounds.right = std::clamp<LONG>(bounds.right, 0, surface.width);
    bounds.bottom = std::clamp<LONG>(bounds.bottom, 0, surface.height);
    return bounds;
}

uint64_t external_hash() {
    uint64_t hash = 1469598103934665603ULL;
    const auto mix = [&hash](const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < size; ++i) {
            hash = (hash ^ bytes[i]) * 1099511628211ULL;
        }
    };
    for (const auto& command : external_commands) {
        mix(&command.text, sizeof(command.text));
        mix(&command.x, sizeof(float) * 5);
        mix(&command.color, sizeof(command.color));
        mix(command.string.data(), command.string.size() * sizeof(wchar_t));
    }
    return hash;
}

void external_render(const ExternalSurface& surface, const RECT& bounds) {
    GdiFlush();
    for (LONG y = bounds.top; y < bounds.bottom; ++y) {
        uint32_t* row = surface.pixels + static_cast<size_t>(y) * surface.width;
        std::fill(row + bounds.left, row + bounds.right, external_key_pixel);
    }
    SetBkMode(external_dc, TRANSPARENT);
    for (const auto& command : external_commands) {
        const uint32_t red = (command.color >> 24) & 0xff;
        const uint32_t green = (command.color >> 16) & 0xff;
        const uint32_t blue = (command.color >> 8) & 0xff;
        const uint32_t alpha = command.color & 0xff;
        if (command.text) {
            if (alpha < 24) {
                continue;
            }
            SelectObject(external_dc, external_font(command.size));
            SetTextColor(external_dc, RGB(red, green, blue));
            TextOutW(external_dc, static_cast<int>(std::lround(command.x)), static_cast<int>(std::lround(command.y)),
                command.string.c_str(), static_cast<int>(command.string.size()));
            continue;
        }
        GdiFlush();
        const LONG left = std::clamp<LONG>(static_cast<LONG>(std::floor(command.x)), 0, surface.width);
        const LONG top = std::clamp<LONG>(static_cast<LONG>(std::floor(command.y)), 0, surface.height);
        const LONG right = std::clamp<LONG>(static_cast<LONG>(std::ceil(command.x + command.width)), 0, surface.width);
        const LONG bottom = std::clamp<LONG>(static_cast<LONG>(std::ceil(command.y + command.height)), 0, surface.height);
        for (LONG y = top; y < bottom; ++y) {
            uint32_t* row = surface.pixels + static_cast<size_t>(y) * surface.width;
            for (LONG x = left; x < right; ++x) {
                const uint32_t under = row[x] == external_key_pixel ? 0 : row[x];
                const uint32_t b = (blue * alpha + (under & 0xff) * (255 - alpha)) / 255;
                const uint32_t g = (green * alpha + ((under >> 8) & 0xff) * (255 - alpha)) / 255;
                const uint32_t r = (red * alpha + ((under >> 16) & 0xff) * (255 - alpha)) / 255;
                uint32_t pixel = b | (g << 8) | (r << 16);
                if (pixel == external_key_pixel) {
                    pixel = 0; // black, not the key
                }
                row[x] = pixel;
            }
        }
    }
    GdiFlush();
}

void run_external_window() {
    WNDCLASSEXW window_class{};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = external_window_proc;
    window_class.hInstance = host_module;
    window_class.lpszClassName = L"Gta6ModSdkExternalWindow";
    RegisterClassExW(&window_class);
    HWND window = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
        window_class.lpszClassName, L"gta6-mod-sdk", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, host_module, nullptr);
    external_dc = CreateCompatibleDC(nullptr);
    if (!window || !external_dc) {
        sdk_log(VICTORY_MOD_LOG_ERROR, "External window could not be created");
        return;
    }
    SetLayeredWindowAttributes(window, external_key, 0, LWA_COLORKEY);
    sdk_log(VICTORY_MOD_LOG_INFO, "External window mode: no D3D12/DXGI hooks; the menu is drawn in a window of its own");

    ExternalSurface surface;
    HWND title = nullptr;
    bool shown = false;
    uint64_t last_hash = 0;
    RECT last_place{};
    auto last_frame = std::chrono::steady_clock::now();
    auto last_search = last_frame - std::chrono::seconds(10);
    bool announced = false;

    while (!stopping) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }

        const auto now = std::chrono::steady_clock::now();
        if ((!title || !IsWindow(title)) && now - last_search > std::chrono::seconds(1)) {
            last_search = now;
            title = external_title_window(window);
            if (title && !announced) {
                announced = true;
                sdk_log(VICTORY_MOD_LOG_INFO, "External window: found the title's window");
            }
        }

        RECT client{};
        POINT origin{0, 0};
        const bool have_title = title && IsWindow(title) && !IsIconic(title) && GetClientRect(title, &client) &&
            ClientToScreen(title, &origin);
        const int width = have_title ? client.right - client.left : 0;
        const int height = have_title ? client.bottom - client.top : 0;
        const HWND foreground = GetForegroundWindow();
        const bool active = have_title && width > 0 && height > 0 && (foreground == title || foreground == window);

        const float delta = std::clamp(std::chrono::duration<float>(now - last_frame).count(), 1.0f / 240.0f, 0.1f);
        last_frame = now;
        if (active) {
            poll_keys();
        } else {
            previous_keys = current_keys;
            current_keys.fill(0); // keys typed into other windows are not ours
        }

        external_commands.clear();
        const victory_mod_frame frame = {
            sizeof(victory_mod_frame),
            static_cast<uint32_t>(std::max(width, 0)),
            static_cast<uint32_t>(std::max(height, 0)),
            delta,
            external_draw_text,
            external_measure_text,
            frame_key_down,
            frame_key_pressed,
            external_draw_rect,
        };
        {
            std::scoped_lock lock(overlay_mutex); // nothing else takes it in this mode; run_frame expects it
            run_frame(frame);
        }

        RECT bounds{};
        const bool drawable = active && !external_commands.empty() && external_surface_fit(&surface, width, height);
        if (drawable) {
            bounds = external_bounds(surface);
        }
        if (!drawable || bounds.right <= bounds.left || bounds.bottom <= bounds.top) {
            if (shown) {
                ShowWindow(window, SW_HIDE);
                shown = false;
                last_hash = 0;
            }
        } else {
            const RECT place{origin.x + bounds.left, origin.y + bounds.top, origin.x + bounds.right, origin.y + bounds.bottom};
            const uint64_t hash = external_hash();
            const bool moved = !EqualRect(&place, &last_place);
            if (hash != last_hash || moved || !shown || external_repaint) {
                external_repaint = false;
                external_render(surface, bounds);
                SetWindowPos(window, HWND_TOPMOST, place.left, place.top, place.right - place.left, place.bottom - place.top,
                    SWP_NOACTIVATE | SWP_SHOWWINDOW);
                if (HDC target = GetDC(window)) {
                    BitBlt(target, 0, 0, place.right - place.left, place.bottom - place.top, external_dc, bounds.left,
                        bounds.top, SRCCOPY);
                    ReleaseDC(window, target);
                }
                shown = true;
                last_hash = hash;
                last_place = place;
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(active ? 16 : 100));
    }
    DestroyWindow(window);
}

bool external_window_wanted() {
    std::error_code error;
    return std::filesystem::exists(sdk_directory() / L"external-window.txt", error);
}


// S3 SandBar native presentation bridge, v1. CPU-only; the runtime owns GPU work.
std::atomic_bool native_bridge_ready{false};

bool native_bridge_requested() noexcept {
    wchar_t value[4]{};
    return GetEnvironmentVariableW(L"S3_SANDBAR_NATIVE", value, 4) == 1 && value[0] == L'1';
}

int native_bridge_frame(uint32_t width, uint32_t height, uint32_t active,
                        uint8_t* rgba, uint32_t capacity, uint32_t* rect) {
    // ABI: rect has four u32s (x, y, width, height). The caller owns rgba.
    if (!rect || !rgba) return 0;
    std::fill_n(rect, 4, 0u);
    if (!native_bridge_ready.load(std::memory_order_acquire) || stopping || renderer_latched ||
        width < 320 || height < 200 || width > 4096 || height > 2160) return 0;
    const uint64_t required = uint64_t(width) * height * 4;
    if (required > capacity) return 0;
    std::unique_lock lock(overlay_mutex, std::try_to_lock);
    if (!lock.owns_lock()) return 0;
    static auto last_probe = std::chrono::steady_clock::time_point{};
    static auto last_frame = std::chrono::steady_clock::now();
    static bool verified = false;
    static uintptr_t initial_base = 0;
    static bool was_active = false;
    static bool announced = false;
    static ExternalSurface surface;
    const auto now = std::chrono::steady_clock::now();
    const auto interval = std::chrono::milliseconds(verified ? 1000 : policy.poll_interval_ms);
    if (now - last_probe >= interval) {
        last_probe = now;
        const auto base = sdk_title_base();
        if (initial_base && base != initial_base) {
            native_clock_base.store(0, std::memory_order_release);
            latch_renderer("Native bridge: title mapping changed; restart required");
            return 0;
        }
        if (base) initial_base = base;
        verified = base != 0;
        native_clock_base.store(verified && mode_wants_clock() ? base : 0, std::memory_order_release);
    }
    if (!verified) {
        was_active = false;
        current_keys.fill(0); previous_keys.fill(0);
        return 0;
    }
    if (!mods_ready) {
        set_state(HostState::BuildVerified, "native presentation: supported title mapped");
        if (!external_dc) external_dc = CreateCompatibleDC(nullptr);
        if (!external_dc) { latch_renderer("Native bridge: CPU drawing context failed"); return 0; }
        load_mods();
        mods_ready = true;
        if (std::none_of(mods.begin(), mods.end(), [](const LoadedMod& m) { return m.enabled && m.descriptor; })) {
            latch_renderer("Native bridge: no enabled S3 module"); return 0;
        }
        set_state(HostState::RendererReady, "CPU bridge ready; SandBar owns the command list");
    }
    // The host's own F1 menu has priority. On a lost focus, discard stale key edges.
    // Overlay exposes no game API; Full exposes explicitly selected features.
    if (!active && !was_active) { last_frame = now; return 0; }
    if (!external_surface_fit(&surface, static_cast<int>(width), static_cast<int>(height))) {
        latch_renderer("Native bridge: CPU bitmap creation failed"); return 0;
    }
    const float dt = std::clamp(std::chrono::duration<float>(now - last_frame).count(), 1.f / 240.f, .1f);
    last_frame = now;
    if (active) {
        poll_keys();
        // Optional Insert alias for compact keyboards. Edge detection still belongs to S3.
        if (current_keys[VK_CONTROL] && current_keys[VK_SHIFT] && current_keys['M'])
            current_keys[VK_INSERT] = 1;
        if (!was_active) previous_keys = current_keys;
    } else {
        previous_keys = current_keys;
        current_keys.fill(0);
        previous_keys[VK_F1] = 0;
        current_keys[VK_F1] = 1; // close S3 when the native menu takes over
    }
    was_active = active != 0;
    external_commands.clear();
    const victory_mod_frame frame{sizeof(victory_mod_frame), width, height, dt,
        external_draw_text, external_measure_text, frame_key_down, frame_key_pressed, external_draw_rect};
    run_frame(frame);
    if (!active || external_commands.empty()) return 0;
    const RECT bounds = external_bounds(surface);
    if (bounds.right <= bounds.left || bounds.bottom <= bounds.top) return 0;
    const uint32_t w = static_cast<uint32_t>(bounds.right - bounds.left);
    const uint32_t h = static_cast<uint32_t>(bounds.bottom - bounds.top);
    if (uint64_t(w) * h * 4 > capacity) return 0;
    external_render(surface, bounds);
    // The existing CPU rasterizer is BGRX with a transparent colour key.
    // Convert to the RGBA8 format used by SandBar's own blend pass. Visible pixels
    // are opaque for this diagnostic; empty areas do not cover the picture.
    for (uint32_t y = 0; y < h; ++y) {
        const auto* row = surface.pixels + size_t(bounds.top + y) * width + bounds.left;
        auto* dst = rgba + size_t(y) * w * 4;
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t p = row[x] & 0x00ffffffu;
            dst[x*4+0] = static_cast<uint8_t>(p >> 16);
            dst[x*4+1] = static_cast<uint8_t>(p >> 8);
            dst[x*4+2] = static_cast<uint8_t>(p);
            dst[x*4+3] = p == external_key_pixel ? 0 : 255;
        }
    }
    rect[0] = static_cast<uint32_t>(bounds.left); rect[1] = static_cast<uint32_t>(bounds.top);
    rect[2] = w; rect[3] = h;
    if (!announced) {
        announced = true;
        sdk_log(VICTORY_MOD_LOG_INFO, "Native bridge: first CPU menu bitmap supplied (GPU draw not yet confirmed)");
        set_state(HostState::Running, "CPU interface callback active");
    }
    return 1;
}

DWORD WINAPI start(LPVOID) {
    sdk_log(VICTORY_MOD_LOG_INFO, "Victory Mod SDK host starting (S3 0.1.3 SandBar native selective gameplay stage)");
    load_runtime_policy();
    set_state(HostState::HostInitialized, "policy read");
    if (policy.mode == HostMode::Safe) { sdk_log(VICTORY_MOD_LOG_INFO,"SAFE_MODE: no mods, GPU objects or hooks"); return 0; }
    if (policy.mode == HostMode::Probe) {
        set_state(HostState::WaitingForGame,"read-only title probe");
        while (!stopping && !sdk_title_base()) std::this_thread::sleep_for(std::chrono::milliseconds(policy.poll_interval_ms));
        if (!stopping) set_state(HostState::BuildVerified,"no GPU or gameplay hooks");
        return 0;
    }
    if (policy.mode == HostMode::Gameplay) {
        // No known independent title-update callback with the correct thread/ownership
        // contract. Do not simulate gameplay on an arbitrary worker thread.
        set_state(HostState::Degraded,"GAMEPLAY_ONLY not implemented in this diagnostic candidate; no hooks installed");
        return 0;
    }
    if (native_bridge_requested()) {
        const bool overlay_only = policy.mode == HostMode::Overlay && policy.feature_mask == 0 && policy.framegen_off;
        if (!overlay_only && !full_native_policy()) {
            set_state(HostState::Degraded, "Native bridge requires Overlay/mask=0 or Full/explicit feature mask, FG OFF"); return 0;
        }
        if (external_window_wanted()) {
            set_state(HostState::Degraded, "Native bridge: remove external-window configuration first"); return 0;
        }
        if (mode_wants_gameplay() && (policy.feature_mask & (8u | 16u | 32u | 64u))) {
            const auto init = MH_Initialize();
            if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
                set_state(HostState::Degraded, "MinHook initialization failed; no gameplay hooks installed"); return 0;
            }
        }
        set_state(HostState::WaitingForGame, "native SandBar presentation callback; no DXGI hooks");
        native_bridge_ready.store(true, std::memory_order_release);
        sdk_log(VICTORY_MOD_LOG_INFO, "Native bridge enabled; no independent GPU commands; selected gameplay groups only");
        if (full_native_policy()) sdk_log(VICTORY_MOD_LOG_INFO, "Full stage: explicit feature mask; gameplay binds after local player readiness");
        return 0;
    }
    set_state(HostState::Degraded, "Native candidate requires S3_SANDBAR_NATIVE=1 and matching SandBar; independent renderer disabled");
    return 0;
}

} // namespace

// Explicit export used only by the matching SandBar source build.
VICTORY_MOD_EXPORT int VICTORY_MOD_CALL s3_sandbar_frame_v1(
    uint32_t width, uint32_t height, uint32_t active, uint8_t* rgba,
    uint32_t capacity, uint32_t* rect) {
    try { return native_bridge_frame(width, height, active, rgba, capacity, rect); }
    catch (...) { renderer_latched = true; return 0; }
}

namespace host {

void log(victory_mod_log_level level, const char* message) {
    sdk_log(level, message);
}

uintptr_t title_base() {
    return sdk_title_base();
}

size_t title_size() {
    return sdk_title_size();
}

bool read_memory(uintptr_t address, void* output, size_t size) {
    return sdk_read_memory(address, output, size) != 0;
}

bool write_memory(uintptr_t address, const void* data, size_t size) {
    return sdk_write_memory(address, data, size) != 0;
}

bool install_hook(void* target, void* detour, void** original) {
    // The SDK's own hooks belong to no mod: they stay when a mod is reloaded.
    std::vector<void*>* const sink = hook_sink;
    hook_sink = nullptr;
    const bool installed = sdk_install_hook(target, detour, original) != 0;
    hook_sink = sink;
    return installed;
}

void enter_mod(void* owner) {
    for (auto& mod : mods) {
        if (mod.module == owner) {
            hook_sink = &mod.hooks;
            menu::set_current(owner, mod.descriptor ? mod.descriptor->name : nullptr);
            return;
        }
    }
}

void leave_mod() {
    hook_sink = nullptr;
    menu::set_current(nullptr, nullptr);
}

} // namespace host

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        host_module = instance;
        DisableThreadLibraryCalls(instance);
        if (HANDLE thread = CreateThread(nullptr, 0, start, nullptr, 0, nullptr)) {
            CloseHandle(thread);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        stopping = true;
    }
    return TRUE;
}
