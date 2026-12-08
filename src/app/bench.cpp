// --bench: CPU of the modelled keys on this machine (PLAN.md M12, CPU acceptance on the Pi 4 /
// uConsole). Keeps N voices of one preset sounding in a VoicePool, renders one buffer at a time at
// the real-time pace (so the SoC warms up as in use, not flat out), and every 10 s prints the share
// of one core, the slowest buffer against its deadline, over buffers, and the SoC temperature and
// clock where Linux exposes them.

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "app/cli.h"
#include "content/presets.h"
#include "core/denormals.h"
#include "engine/messages.h"
#include "engine/piano_tables.h"
#include "engine/voice_pool.h"

namespace phos::app {

namespace {

using Clock = std::chrono::steady_clock;

// A sysfs number (Linux), or -1.
double sysfs(const char* path) {
    std::ifstream f(path);
    double v = -1.0;
    if (!(f >> v)) {
        return -1.0;
    }
    return v;
}

std::string soc_state() {
    const double milli_c = sysfs("/sys/class/thermal/thermal_zone0/temp");
    const double khz = sysfs("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq");
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s  %s",
                  milli_c >= 0 ? (std::to_string(static_cast<int>(milli_c / 1000.0)) + " C").c_str() : "- C",
                  khz >= 0 ? (std::to_string(static_cast<int>(khz / 1000.0)) + " MHz").c_str() : "- MHz");
    return buf;
}

std::optional<model::Instrument> preset(const std::string& name) {
    for (const char* p : {"GRAND", "GRAND SOFT", "UPRIGHT"}) {
        if (name == p) {
            return content::presets::piano(p);
        }
    }
    for (const char* p : {"TINE", "TINE BARK", "REED", "FM KEYS"}) {
        if (name == p) {
            return content::presets::epiano(p);
        }
    }
    return std::nullopt;
}

} // namespace

int bench(const CliOptions& o) {
    std::string name = o.bench;
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    const auto inst = preset(name);
    if (!inst) {
        std::fprintf(stderr,
                     "--bench: unknown preset %s (GRAND, GRAND SOFT, UPRIGHT, TINE, TINE BARK, REED, FM KEYS)\n",
                     o.bench.c_str());
        return 2;
    }
    const int voices = std::clamp(o.voices, 1, engine::VoicePool::kMaxVoices);
    const auto frames = static_cast<std::size_t>(std::clamp(o.buffer, 16, 2048));
    const double seconds = o.seconds_set ? o.seconds : 60.0;
    const auto rate = static_cast<float>(o.rate);

    engine::SamplerBlock block = engine::sampler_block(nullptr, inst->sampler);
    block.kind = inst->kind;
    block.epiano = inst->epiano;
    block.piano = inst->piano;
    std::shared_ptr<const engine::PianoTables> tables;
    if (inst->kind == model::InstrumentKind::Piano) {
        const auto t0 = Clock::now();
        engine::PianoCache cache;
        tables = engine::build_piano_tables(inst->piano, o.rate, cache);
        block.piano_tables = tables.get();
        std::printf("tables: %.0f ms\n", std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
    }
    std::vector<engine::SamplerBlock> blocks{block};
    auto pool = std::make_unique<engine::VoicePool>();
    pool->prepare(rate);
    pool->set_limit(engine::VoicePool::kMaxVoices);
    pool->set_sustain_bus(0, o.pedal);
    blocks[0].params.polyphony = engine::VoicePool::kMaxVoices;

    // Keys spread over the keyboard from E1 up; each is struck again every 1.5 s, staggered (the top
    // keys ring out in about 2 s).
    std::vector<int> notes;
    for (int i = 0; i < voices; ++i) {
        notes.push_back(28 + (i * 72) / std::max(1, voices - 1));
    }
    std::sort(notes.begin(), notes.end());
    notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
    for (const int n : notes) {
        pool->note_on_instrument(0, blocks, n, 0.7f, 0);
    }
    const double block_s = static_cast<double>(frames) / rate;
    const auto restrike_blocks = static_cast<long>(1.5 / block_s);
    const auto total_blocks = static_cast<long>(seconds / block_s);
    const auto report_blocks = static_cast<long>(10.0 / block_s);

    std::printf("bench: %s, %zu voices, %zu frames at %u Hz (%.2f ms a buffer), pedal %s, %.0f s at real-time pace\n",
                name.c_str(), notes.size(), frames, o.rate, block_s * 1000.0, o.pedal ? "down" : "up", seconds);
    std::printf("  time    cpu %%   slowest / budget   over  min voices  soc\n");
    std::vector<float> l(frames);
    std::vector<float> r(frames);
    ScopedFlushDenormals ftz;
    const auto start = Clock::now();
    const auto period = std::chrono::duration<double>(block_s);
    double busy = 0.0;
    double busy_all = 0.0;
    double slowest = 0.0;
    double slowest_all = 0.0;
    long over = 0;
    long over_all = 0;
    int min_voices = engine::VoicePool::kMaxVoices;
    auto interval_start = start;
    for (long k = 0; k < total_blocks; ++k) {
        const auto t0 = Clock::now();
        for (std::size_t i = 0; i < notes.size(); ++i) {
            if ((k + static_cast<long>(i) * restrike_blocks / static_cast<long>(notes.size())) % restrike_blocks == 0 &&
                k > 0) {
                pool->note_on_instrument(0, blocks, notes[i], 0.7f, 0);
            }
        }
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        pool->render(l.data(), r.data(), frames, blocks);
        const double took = std::chrono::duration<double>(Clock::now() - t0).count();
        busy += took;
        slowest = std::max(slowest, took);
        min_voices = std::min(min_voices, pool->active());
        // Over budget: the buffer took longer than it plays (an xrun on a device). Waking up late
        // from the sleep is the OS's doing, not the engine's, and is not counted.
        over += took > block_s ? 1 : 0;
        const auto deadline = start + std::chrono::duration_cast<Clock::duration>(period * static_cast<double>(k + 1));
        std::this_thread::sleep_until(deadline);
        if ((k + 1) % report_blocks == 0 || k + 1 == total_blocks) {
            const auto now = Clock::now();
            const double wall = std::chrono::duration<double>(now - interval_start).count();
            std::printf("  %4.0f s  %5.1f   %6.2f / %.2f ms  %5ld  %10d  %s\n",
                        std::chrono::duration<double>(now - start).count(), 100.0 * busy / wall, slowest * 1000.0,
                        block_s * 1000.0, over, min_voices, soc_state().c_str());
            std::fflush(stdout);
            busy_all += busy;
            slowest_all = std::max(slowest_all, slowest);
            over_all += over;
            busy = slowest = 0.0;
            over = 0;
            min_voices = engine::VoicePool::kMaxVoices;
            interval_start = now;
        }
    }
    const double wall = std::chrono::duration<double>(Clock::now() - start).count();
    std::printf("result: %.1f %% of one core, slowest buffer %.2f ms of %.2f, %ld of %ld over budget\n",
                100.0 * busy_all / wall, slowest_all * 1000.0, block_s * 1000.0, over_all, total_blocks);
    return over_all == 0 ? 0 : 1;
}

} // namespace phos::app
