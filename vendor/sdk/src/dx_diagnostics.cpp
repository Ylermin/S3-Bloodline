#include "dx_diagnostics.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <wrl/client.h>

namespace s3dx {
namespace {
std::atomic<void (*)(const char*)> logger{nullptr};
std::atomic<bool> verbose{false};
std::atomic<unsigned> trace_budget{4096};
bool trace_allowed() {
    if (!verbose.load(std::memory_order_acquire)) return false;
    unsigned n = trace_budget.load(std::memory_order_relaxed);
    while (n && !trace_budget.compare_exchange_weak(n,n-1,std::memory_order_relaxed)) {}
    return n != 0;
}

void emit(const char* operation, HRESULT result, const char* detail = "") {
    char text[1024]{};
    std::snprintf(text, sizeof(text), "DX12 tick=%llu thread=%lu op=%s hr=0x%08lX %s",
        static_cast<unsigned long long>(GetTickCount64()), GetCurrentThreadId(),
        operation ? operation : "unknown", static_cast<unsigned long>(result), detail);
    try {
        if (const auto write = logger.load(std::memory_order_acquire)) write(text);
        else { OutputDebugStringA(text); OutputDebugStringA("\n"); }
    } catch (...) {
        OutputDebugStringA("S3: diagnostic logger failed\n");
    }
}

// DRED outputs are owned by the runtime. Copy them defensively and never walk
// unbounded lists or print borrowed debug-name pointers directly.
bool guarded_copy(const void* source, void* destination, size_t size) {
    if (!source) return false;
    __try { std::memcpy(destination, source, size); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void guarded_name(const char* source, char (&destination)[128]) {
    destination[0] = '\0';
    if (!source) return;
    __try {
        for (size_t i = 0; i < sizeof(destination) - 1; ++i) {
            const char ch = source[i]; destination[i] = ch;
            if (!ch) return;
        }
        destination[sizeof(destination) - 1] = '\0';
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        std::snprintf(destination, sizeof(destination), "<unreadable>");
    }
}

void breadcrumbs(const D3D12_AUTO_BREADCRUMB_NODE1* node) {
    if (!node) { emit("DRED.Breadcrumbs", S_FALSE, "No breadcrumbs available"); return; }
    unsigned nodes = 0;
    for (; node && nodes < 32; ++nodes) {
        D3D12_AUTO_BREADCRUMB_NODE1 current{};
        if (!guarded_copy(node, &current, sizeof(current))) {
            emit("DRED.Breadcrumbs.ReadNode", E_FAIL, "Unreadable output; traversal stopped"); return;
        }
        char name[128]{}; guarded_name(current.pCommandListDebugNameA, name);
        UINT last = 0;
        const bool has_last = guarded_copy(current.pLastBreadcrumbValue, &last, sizeof(last));
        char detail[512]{};
        std::snprintf(detail, sizeof(detail), "node=%u list=%p queue=%p name=%s count=%u last=%u last_valid=%d",
            nodes, static_cast<void*>(current.pCommandList), static_cast<void*>(current.pCommandQueue),
            name, current.BreadcrumbCount, last, has_last ? 1 : 0);
        emit("DRED.Breadcrumbs.Node", S_OK, detail);
        if (has_last && current.pCommandHistory && last <= current.BreadcrumbCount) {
            const UINT begin = last > 4 ? last - 4 : 0;
            const UINT available = current.BreadcrumbCount - begin;
            const UINT amount = std::min(available, 8u);
            for (UINT i = 0; i < amount; ++i) {
                D3D12_AUTO_BREADCRUMB_OP operation{};
                if (!guarded_copy(current.pCommandHistory + begin + i, &operation, sizeof(operation))) break;
                std::snprintf(detail, sizeof(detail), "index=%u operation=%u", begin + i, static_cast<unsigned>(operation));
                emit("DRED.Breadcrumbs.History", S_OK, detail);
            }
        }
        if (current.pNext == node) { emit("DRED.Breadcrumbs", E_FAIL, "Self-cycle; traversal stopped"); return; }
        node = current.pNext;
    }
    if (node) emit("DRED.Breadcrumbs", S_FALSE, "Output capped at 32 nodes");
}

void allocations(const char* kind, const D3D12_DRED_ALLOCATION_NODE1* node) {
    if (!node) { emit(kind, S_FALSE, "No allocation nodes available"); return; }
    unsigned count = 0;
    for (; node && count < 32; ++count) {
        D3D12_DRED_ALLOCATION_NODE1 current{};
        if (!guarded_copy(node, &current, sizeof(current))) {
            emit(kind, E_FAIL, "Unreadable allocation; traversal stopped"); return;
        }
        char name[128]{}; guarded_name(current.ObjectNameA, name);
        char detail[256]{};
        std::snprintf(detail, sizeof(detail), "node=%u type=%u object=%p name=%s",
            count, static_cast<unsigned>(current.AllocationType), static_cast<const void*>(current.pObject), name);
        emit(kind, S_OK, detail);
        if (current.pNext == node) { emit(kind, E_FAIL, "Self-cycle; traversal stopped"); return; }
        node = current.pNext;
    }
    if (node) emit(kind, S_FALSE, "Output capped at 32 nodes");
}
}

void set_logger(void (*write)(const char*)) { logger.store(write, std::memory_order_release); }
void configure(bool enabled) { verbose.store(enabled, std::memory_order_release); }
void event(const char* operation) {
    if (trace_allowed()) emit(operation, S_OK, "void operation (no HRESULT returned)");
}

void removed(ID3D12Device* device, const char* context) {
    if (!device) { emit("GetDeviceRemovedReason", E_POINTER, context); return; }
    const HRESULT reason = device->GetDeviceRemovedReason();
    emit("GetDeviceRemovedReason", reason, context);
    if (SUCCEEDED(reason)) { emit("DRED", S_FALSE, "Device not removed; removal data not applicable"); return; }
    Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
    const HRESULT query = device->QueryInterface(IID_PPV_ARGS(&dred));
    emit("QueryInterface.ID3D12DeviceRemovedExtendedData1", query);
    if (FAILED(query)) { emit("DRED", S_FALSE, "DRED1 interface unavailable"); return; }
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 crumbs{};
    const HRESULT crumbs_result = dred->GetAutoBreadcrumbsOutput1(&crumbs);
    emit("DRED.GetAutoBreadcrumbsOutput1", crumbs_result);
    if (SUCCEEDED(crumbs_result)) breadcrumbs(crumbs.pHeadAutoBreadcrumbNode);
    else emit("DRED.Breadcrumbs", S_FALSE, "Unavailable; may not have been enabled before device creation");
    D3D12_DRED_PAGE_FAULT_OUTPUT1 fault{};
    const HRESULT fault_result = dred->GetPageFaultAllocationOutput1(&fault);
    emit("DRED.GetPageFaultAllocationOutput1", fault_result);
    if (SUCCEEDED(fault_result)) {
        char detail[96]{};
        std::snprintf(detail, sizeof(detail), "PageFaultVA=0x%llX", static_cast<unsigned long long>(fault.PageFaultVA));
        emit("DRED.PageFault", S_OK, detail);
        allocations("DRED.ExistingAllocation", fault.pHeadExistingAllocationNode);
        allocations("DRED.RecentFreedAllocation", fault.pHeadRecentFreedAllocationNode);
    } else emit("DRED.PageFault", S_FALSE, "No page-fault diagnostics available");
}

bool check(ID3D12Device* device, const char* operation, HRESULT result) {
    if (FAILED(result) || trace_allowed()) emit(operation, result);
    if (FAILED(result) && device) removed(device, operation);
    return SUCCEEDED(result);
}

void enable_dred() {
    const HMODULE module = GetModuleHandleW(L"d3d12.dll");
    if (!module) { emit("DRED.Enable", HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND), "d3d12.dll not loaded; no settings changed"); return; }
    const auto get_debug = reinterpret_cast<PFN_D3D12_GET_DEBUG_INTERFACE>(GetProcAddress(module, "D3D12GetDebugInterface"));
    if (!get_debug) { emit("DRED.Enable", E_NOINTERFACE, "D3D12GetDebugInterface unavailable"); return; }
    Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedDataSettings> settings;
    const HRESULT result = get_debug(IID_PPV_ARGS(&settings));
    emit("DRED.GetSettings", result);
    if (FAILED(result)) return;
    settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    emit("DRED.SetAutoBreadcrumbsEnablement", S_OK, "Requested before device creation; void API");
    settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
    emit("DRED.SetPageFaultEnablement", S_OK, "Requested before device creation; void API; no debug layer enabled");
}
}
