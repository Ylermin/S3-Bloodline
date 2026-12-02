#include "runtime_policy.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

int main() {
    const auto root = std::filesystem::temp_directory_path() /
        ("S3-policy-tests-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directory(root);
    const auto path = root / "runtime.ini";
    int checks = 0, failed = 0;
    const auto check = [&](bool ok, const char* name) {
        ++checks;
        if (!ok) { ++failed; std::printf("FAIL: %s\n", name); }
    };
    const auto write = [&](const std::string& text) { std::ofstream file(path, std::ios::binary); file << text; };
    const auto disabled = [](const s3policy::Policy& p) {
        return p.mode == s3policy::Mode::Safe && p.feature_mask == 0 && p.poll_interval_ms == 100 && !p.trace_dx && !p.dred && !p.framegen_off;
    };
    check(disabled(s3policy::read(path)), "missing file is Safe");
    for (const std::string content : {
        "", "mode=unknown", "mode=overlay\nmode=gameplay", "mode=overlay\nunknown=1",
        "mode=overlay\ndelay_ms=2999", "mode=overlay\ndelay_ms=60001", "mode=overlay\ndelay_ms=-1",
        "mode=overlay\ntrace_dx=2", "mode=overlay\ndred=true", "mode=overlay\nfeature_mask=1",
        "mode=gameplay", "mode=gameplay\nfeature_mask=0", "mode=gameplay\nfeature_mask=128",
        "mode=gameplay\nfeature_mask=4294967296", "mode=gameplay\nfeature_mask=0x10",
        "mode=overlay\nmalformed", "delay_ms=3000", "mode=overlay\ntrace_dx=1\ntrace_dx=0",
        "mode=overlay\ndelay_ms=3000junk" }) {
        write(content); check(disabled(s3policy::read(path)), "invalid policy fails closed");
    }
    write(std::string(4097, '#')); check(disabled(s3policy::read(path)), "oversized file fails closed");
    write("mode=overlay\ndelay_ms=3000\ntrace_dx=1\ndred=1\nfeature_mask=0\n");
    const auto overlay = s3policy::read(path);
    check(overlay.mode == s3policy::Mode::Overlay && overlay.poll_interval_ms == 100 && overlay.trace_dx && overlay.dred && overlay.feature_mask == 0,
          "overlay explicit configuration");
    write("\xEF\xBB\xBF# BOM comment\r\n mode = probe \r\ndelay_ms=60000\r\n");
    const auto probe = s3policy::read(path);
    check(probe.mode == s3policy::Mode::Probe && probe.poll_interval_ms == 100, "BOM and whitespace accepted");
    for (uint32_t mask = 1; mask <= 127; ++mask) {
        write("mode=gameplay\nfeature_mask=" + std::to_string(mask));
        const auto gameplay = s3policy::read(path);
        check(gameplay.mode == s3policy::Mode::Gameplay && gameplay.feature_mask == mask, "explicit gameplay mask retained");
    }
    write("mode=FULL\npoll_interval_ms=50\nfeature_mask=2\nframegen_off=1");
    const auto full = s3policy::read(path);
    check(full.mode == s3policy::Mode::Full && full.poll_interval_ms == 50 && full.feature_mask == 2 && full.framegen_off, "explicit WorldClock stage");
    for (uint32_t mask = 0; mask <= 127; ++mask) {
        write("mode=full\nfeature_mask=" + std::to_string(mask) + "\nframegen_off=1");
        const auto p = s3policy::read(path);
        check(mask == 0 ? disabled(p) : (p.mode == s3policy::Mode::Full && p.feature_mask == mask && p.framegen_off), "Full explicit mask only");
        write("mode=full\nfeature_mask=" + std::to_string(mask));
        check(disabled(s3policy::read(path)), "Full without FG confirmation fails closed");
    }
    write("mode=full\nfeature_mask=2"); check(disabled(s3policy::read(path)), "Full requires explicit FG off");
    for (const std::string bad : {"mode=full\nfeature_mask=1", "mode=overlay\npoll_interval_ms=0", "mode=overlay\npoll_interval_ms=1001", "mode=probe\ndelay_ms=3000\npoll_interval_ms=100"}) { write(bad); check(disabled(s3policy::read(path)), "new invalid policy fails closed"); }
    write("mode=overlay\nframegen_off=1");
    check(s3policy::read(path).mode == s3policy::Mode::Overlay && s3policy::read(path).framegen_off, "explicit FG confirmation retained");
    write("mode=overlay");
    check(!s3policy::read(path).framegen_off, "FG confirmation is off by default");
    for (const std::string bad : {"mode=overlay\nframegen_off=2", "mode=safe\nframegen_off=1", "mode=overlay\nframegen_off=1\nframegen_off=0"}) { write(bad); check(disabled(s3policy::read(path)), "invalid FG confirmation fails closed"); }
    write("mode=safe\nfeature_mask=0"); check(disabled(s3policy::read(path)), "explicit safe default");
    std::filesystem::remove(path); std::filesystem::remove(root);
    std::printf("Policy tests: %d checks, %d failures\n", checks, failed);
    return failed ? 1 : 0;
}
