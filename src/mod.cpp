#include <Windows.h>
#include <cstddef>
#include "core/app.h"
#include "core/build_guard.h"
#include "ui/ui.h"

namespace {
s3::App app;
s3::ui::Input input;
s3::ui::Renderer renderer;
const victory_mod_host_api* host = nullptr;
bool was_blocked = true;
void report_exception() noexcept {
    if (host && host->struct_size >= offsetof(victory_mod_host_api, log) + sizeof(host->log) && host->log)
        host->log(VICTORY_MOD_LOG_ERROR, "S3: C++ exception in callback; menu disabled until reload.");
}
bool faulted = false;

bool foreground() {
    DWORD pid = 0;
    const HWND window = GetForegroundWindow();
    if (!window) return false;
    GetWindowThreadProcessId(window, &pid);
    return pid == GetCurrentProcessId();
}
void dispatch(s3::Command c) { app.command(c); }
void capture(uint32_t key) { app.capture(key); }
void VICTORY_MOD_CALL on_load(const victory_mod_host_api* api) {
    host = s3::valid_host(api) ? api : nullptr;
    input.reset(); renderer.reset(); was_blocked = true;
    faulted = false;
    try { app.load(api); }
    catch (...) { faulted = true; report_exception(); }
}
void frame_impl(const victory_mod_frame* frame) {
    if (!frame || frame->struct_size < offsetof(victory_mod_frame, delta_seconds) + sizeof(frame->delta_seconds)) return;
    app.update(frame);
    const auto* menu = victory_mod_menu(host);
    const bool other_menu = menu && menu->struct_size >= offsetof(victory_menu_api, is_open) + sizeof(menu->is_open)
        && menu->is_open && menu->is_open();
    const bool has_input = frame->struct_size >= offsetof(victory_mod_frame, key_pressed) + sizeof(frame->key_pressed)
        && frame->key_pressed;
    // F1/F5/Escape hand focus back. Native title menus cannot be queried through ABI v1.
    const bool menu_key = has_input && (frame->key_pressed(VK_F1) || frame->key_pressed(VK_F5)
        || (app.view().capture_key < 0 && frame->key_pressed(VK_ESCAPE)));
    const bool blocked = !foreground() || other_menu || menu_key;
    if (blocked) {
        if (app.view().open) app.command(s3::Command::Toggle);
        input.reset(); was_blocked = true;
        return;
    }
    if (was_blocked) { input.reset(); was_blocked = false; }
    input.poll(frame, app.config(), app.view(), dispatch, capture);
    renderer.draw(frame, app.config(), app.view());
}
void VICTORY_MOD_CALL on_frame(const victory_mod_frame* frame) {
    if (faulted) return;
    try { frame_impl(frame); }
    catch (...) { faulted = true; report_exception(); }
}
void VICTORY_MOD_CALL on_unload() {
    try { app.unload(); } catch (...) { report_exception(); }
    input.reset(); renderer.reset(); host = nullptr;
}
const victory_mod_descriptor descriptor {
    sizeof(victory_mod_descriptor), VICTORY_MOD_SDK_ABI_VERSION, "S3", "0.2.0-dev",
    on_load, on_frame, on_unload
};
}
VICTORY_MOD_EXPORT const victory_mod_descriptor* VICTORY_MOD_CALL victory_mod_query() { return &descriptor; }
