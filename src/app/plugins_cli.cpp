// Plugin scanning from the command line (M10 P1): `--scan-plugins` scans every module in a child
// process (`--scan-plugin`, this same executable) and writes plugins.json; Page X and the PLUGINS
// command (P3) read the catalog.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <thread>
#include <vector>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif

#include "app/cli.h"
#include "core/rt_guard.h"
#include "platform/paths.h"
#include "plugins/plugin_host.h"

namespace phos::app {

namespace {

// Waits until `t` while running the main thread's event loop: plugins post work to it (Arturia
// loads its presets there on macOS), as the app's window loop does.
void wait_on_main_loop(std::chrono::steady_clock::time_point t) {
#if defined(__APPLE__)
    for (auto now = std::chrono::steady_clock::now(); now < t; now = std::chrono::steady_clock::now()) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, std::chrono::duration<double>(t - now).count(), true);
    }
#else
    std::this_thread::sleep_until(t);
#endif
}

} // namespace

int scan_plugin_child(const CliOptions& o) {
    if (o.out.empty()) {
        std::fprintf(stderr, "--scan-plugin needs --out <file.json>\n");
        return 2;
    }
    return plugins::PluginHost::scan_child_main(o.format, o.scan_plugin, o.out);
}

int scan_plugins(const CliOptions& o) {
    const std::filesystem::path dir =
        o.config_dir.empty() ? platform::default_config_dir() : std::filesystem::path(o.config_dir);
#if defined(_WIN32)
    const auto exe = platform::exe_dir() / "phosphor.exe";
#else
    const auto exe = platform::exe_dir() / "phosphor";
#endif
    plugins::PluginHost host;
    host.set_catalog_file(dir / "plugins.json");
    if (host.formats().empty()) {
        std::fprintf(stderr, "this build hosts no plugin formats (PHOS_PLUGINS=OFF)\n");
        return 1;
    }
    const auto report = host.scan(plugins::child_runner(exe.string(), dir / "scan"), o.rescan,
                                  [](const std::string& path) { std::printf("scanning %s\n", path.c_str()); });
    for (const auto& m : host.catalog().modules) {
        if (m.status != plugins::ModuleStatus::Ok) {
            std::printf("%-8s %s: %s\n", m.status == plugins::ModuleStatus::Blocked ? "BLOCKED" : "FAILED",
                        m.path.c_str(), m.error.c_str());
            continue;
        }
        for (const auto& c : m.classes) {
            std::printf("%-4s %-5s %-32s %-24s %s%s\n", m.format.c_str(), c.instrument ? "INST" : "FX", c.name.c_str(),
                        c.vendor.c_str(), c.version.c_str(),
                        c.loads ? "" : ("  (does not load: " + c.error + ")").c_str());
        }
    }
    std::printf("%d scanned, %d unchanged, %d failed, %d blocked; %d plugins in %s\n", report.scanned, report.kept,
                report.failed, report.blocked, report.classes, (dir / "plugins.json").string().c_str());
    return 0;
}

// One plugin in real time, outside the engine: warm-up (silence, or the input tone for an effect),
// C4 held for one second, then released. Blocks of 256 frames at 48 kHz, paced like a device.
int probe_plugin(const CliOptions& o) {
    const std::filesystem::path dir =
        o.config_dir.empty() ? platform::default_config_dir() : std::filesystem::path(o.config_dir);
    plugins::PluginHost host;
    host.set_catalog_file(dir / "plugins.json");
    model::PluginRef ref;
    bool instrument = false;
    for (const auto& m : host.catalog().modules) {
        for (const auto& c : m.classes) {
            if (ref.id.empty() && m.status == plugins::ModuleStatus::Ok && c.name == o.probe_plugin) {
                ref.format = m.format;
                ref.id = c.id;
                ref.name = c.name;
                instrument = c.instrument;
            }
        }
    }
    if (ref.id.empty()) {
        std::fprintf(stderr, "no plugin named \"%s\" in %s (run --scan-plugins)\n", o.probe_plugin.c_str(),
                     (dir / "plugins.json").string().c_str());
        return 1;
    }
    constexpr double kRate = 48000.0;
    constexpr std::uint32_t kBlock = 256;
    const auto t0 = std::chrono::steady_clock::now();
    auto plugin = host.create(ref, kRate);
    if (!plugin->loaded()) {
        std::fprintf(stderr, "%s does not load: %s\n", ref.name.c_str(), host.last_error().c_str());
        return 1;
    }
    const double load_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("%s (%s, %s): loaded in %.0f ms, latency %u frames\n", ref.name.c_str(), ref.format.c_str(),
                instrument ? "instrument" : "effect", load_ms, plugin->processor()->latency_frames());

    const double warmup_s = o.seconds_set ? o.seconds : 2.0;
    std::vector<float> in_l(kBlock), in_r(kBlock), l(kBlock), r(kBlock);
    const float* in[2] = {in_l.data(), in_r.data()};
    float* out[2] = {l.data(), r.data()};
    double phase = 0.0;
    struct Phase {
        const char* name;
        double seconds;
        float peak = 0.0f;
        double sum2 = 0.0;
        std::size_t frames = 0;
    };
    Phase phases[] = {{"warm-up", warmup_s}, {"C4 held", 1.0}, {"released", 1.0}};
    double worst_ms = 0.0;
    double total_ms = 0.0;
    std::size_t blocks = 0;
    auto next = std::chrono::steady_clock::now();
    for (int p = 0; p < 3; ++p) {
        if (p == 1) {
            plugin->add_event({0, 0x90, 60, 100});
        } else if (p == 2) {
            plugin->add_event({0, 0x80, 60, 0});
        }
        const auto n_blocks = static_cast<std::size_t>(phases[p].seconds * kRate / kBlock);
        for (std::size_t b = 0; b < n_blocks; ++b) {
            for (std::uint32_t i = 0; i < kBlock; ++i) { // the input of an effect: a 261.6 Hz tone in C4
                const float v = p == 1 ? 0.25f * static_cast<float>(std::sin(phase)) : 0.0f;
                phase += 2.0 * 3.14159265358979323846 * 261.63 / kRate;
                in_l[i] = v;
                in_r[i] = v;
            }
            const auto s = std::chrono::steady_clock::now();
            {
                rt::Scope realtime; // as on the audio thread: the plugin's allocations are counted
                plugin->process(instrument ? nullptr : in, out, kBlock, engine::PluginTransport{kRate, 120.0, false});
            }
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - s).count();
            worst_ms = std::max(worst_ms, ms);
            total_ms += ms;
            ++blocks;
            for (std::uint32_t i = 0; i < kBlock; ++i) {
                phases[p].peak = std::max({phases[p].peak, std::fabs(l[i]), std::fabs(r[i])});
                phases[p].sum2 += 0.5 * (static_cast<double>(l[i]) * l[i] + static_cast<double>(r[i]) * r[i]);
            }
            phases[p].frames += kBlock;
            next += std::chrono::microseconds(static_cast<long long>(1e6 * kBlock / kRate));
            wait_on_main_loop(next);
        }
    }
    auto db = [](double v) { return v > 1e-10 ? 20.0 * std::log10(v) : -200.0; };
    for (const auto& p : phases) {
        std::printf("%-9s peak %7.2f dBFS  rms %7.2f dBFS\n", p.name, db(p.peak),
                    db(std::sqrt(p.sum2 / static_cast<double>(std::max<std::size_t>(p.frames, 1)))));
    }
    const double block_ms = 1000.0 * kBlock / kRate;
    std::printf("process:  mean %.3f ms, worst %.3f ms per %u-frame block (%.1f%% / %.1f%% of %.2f ms)\n",
                total_ms / static_cast<double>(blocks), worst_ms, kBlock,
                100.0 * total_ms / static_cast<double>(blocks) / block_ms, 100.0 * worst_ms / block_ms, block_ms);
    std::printf("audio-thread allocations by the plugin: %u%s\n", plugin->foreign_allocations(),
                rt::guard_enabled() ? "" : " (counted in Debug builds only)");
    return 0;
}

} // namespace phos::app
