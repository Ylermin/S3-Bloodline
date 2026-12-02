#pragma once
#include <Windows.h>
#include <d3d12.h>

// Diagnostic-only helpers. They never alter resource permissions, enable the
// debug layer, or touch a title binary. Call enable_dred only on explicit opt-in
// and before creation of the device to be diagnosed.
namespace s3dx {
void set_logger(void (*logger)(const char*));
void configure(bool verbose);
bool check(ID3D12Device* device, const char* operation, HRESULT result);
void event(const char* operation);
void removed(ID3D12Device* device, const char* context);
void enable_dred();
}
