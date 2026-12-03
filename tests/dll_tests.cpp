#include <Windows.h>
#include <victory_mod_sdk.h>
#include <cstdio>
#include <cstring>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    HMODULE dll = LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll) { std::printf("LoadLibrary failed: %lu\n", GetLastError()); return 1; }
    auto query = reinterpret_cast<victory_mod_query_fn>(GetProcAddress(dll, "victory_mod_query"));
    if (!query) { FreeLibrary(dll); return 1; }
    const auto* descriptor = query();
    if (!descriptor || descriptor->struct_size != sizeof(*descriptor) || descriptor->abi_version != 1
        || std::strcmp(descriptor->name, "S3") || !descriptor->version || std::strcmp(descriptor->version, "0.2.0-dev") || !descriptor->on_load || !descriptor->on_frame || !descriptor->on_unload) {
        FreeLibrary(dll); return 1;
    }
    // Put genuinely truncated ABI structs immediately before inaccessible memory.
    // A missing size guard faults the process, so CTest fails rather than hiding it.
    SYSTEM_INFO system{}; GetSystemInfo(&system);
    const size_t page = system.dwPageSize;
    auto* storage = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    if (!storage) { FreeLibrary(dll); return 1; }
    DWORD old{};
    if (!VirtualProtect(storage + page, page, PAGE_NOACCESS, &old)) {
        VirtualFree(storage, 0, MEM_RELEASE); FreeLibrary(dll); return 1;
    }
    auto* short_host = reinterpret_cast<victory_mod_host_api*>(storage + page - 8);
    short_host->struct_size = 8; short_host->abi_version = 1;
    descriptor->on_load(short_host);
    descriptor->on_frame(nullptr);
    victory_mod_frame frame{}; frame.struct_size = sizeof(frame); frame.delta_seconds = .016f;
    descriptor->on_frame(&frame);
    descriptor->on_unload();
    auto* short_frame = reinterpret_cast<victory_mod_frame*>(storage + page - 16);
    short_frame->struct_size = 16; short_frame->width = 1920; short_frame->height = 1080; short_frame->delta_seconds = .016f;
    descriptor->on_load(nullptr);
    descriptor->on_frame(short_frame);
    descriptor->on_unload();
    VirtualFree(storage, 0, MEM_RELEASE);
    FreeLibrary(dll);
    std::puts("S3 DLL: actual export/load/callback/unload and guard-page ABI tests passed (no game involved)");
    return 0;
}
