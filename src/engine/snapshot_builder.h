#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "engine/messages.h"
#include "model/workspace.h"

// Builds the document part of an engine snapshot (PLAN.md §6.3) on the UI or a worker thread:
// instruments (with cached band-limited wavetables), the compiled song, loop slots with their
// STRETCH caches, and the effect units. Effect units and wave tables are cached between builds so
// an edit that does not touch them keeps their state (reverb tails, delay lines) alive.
namespace phos::engine {

struct WaveTables;

// What a STRETCH cache was rendered from.
struct StretchKey {
    const model::SampleData* source = nullptr;
    int bpm10 = 0;
    float shift = 0.0f;
    double beats = 0.0;
    friend bool operator==(const StretchKey&, const StretchKey&) = default;
};

// Renders the STRETCH cache for `key` at `sample_rate` (worker thread; allocates).
model::SampleRef render_stretch(const model::SampleData& source, const StretchKey& key, std::uint32_t sample_rate);

class SnapshotBuilder {
public:
    SnapshotBuilder();
    ~SnapshotBuilder();

    std::unique_ptr<EngineSnapshot> build(const model::Document& doc, std::uint32_t sample_rate);
    // External plugins (M10): who makes the instances. Without a factory, plugins are left out
    // (instruments silent, effect slots bypassed).
    void set_plugin_factory(PluginFactory* factory) { plugin_factory_ = factory; }
    // UI thread, before saving: the state each loaded plugin has now, written into `plugins` (the
    // document's references). Placeholders keep the state they were made with.
    void capture_plugin_states(std::vector<model::PluginRef>& plugins) const;
    // UI thread: the instance of plugin `uid` the last build used (nullptr: none).
    PluginInstance* plugin_instance(std::uint32_t uid) const;
    // Forgets the placeholders, so the next build tries to load those plugins again (after a scan).
    void drop_placeholders();

    // STRETCH slot `slot` at tempo `bpm10`: the cache to render, or nullopt (not STRETCH, empty or
    // already cached).
    std::optional<StretchKey> stretch_wanted(const model::Document& doc, int slot, int bpm10) const;
    void set_stretch(int slot, const StretchKey& key, model::SampleRef data);
    // Renders every missing cache for `bpm10` right away (offline renders and tests).
    void stretch_now(const model::Document& doc, int bpm10, std::uint32_t sample_rate);

    // PIANO string and excitation tables (M12) are built off the UI thread the same way: what
    // instrument `slot` needs at `rate` (nullopt: not PIANO, or up to date), the caches a job starts
    // from, the result. Until then a build keeps the slot's previous tables (silent if none).
    std::optional<PianoTableKey> piano_wanted(const model::Document& doc, int slot, std::uint32_t rate) const;
    PianoCache piano_cache() const { return piano_cache_; }
    void set_piano(int slot, const PianoTableKey& key, std::shared_ptr<const PianoTables> tables, PianoCache cache);
    // Builds every missing PIANO table right away (offline renders and tests).
    void piano_now(const model::Document& doc, std::uint32_t rate);

private:
    struct FxEntry {
        model::FxType type = model::FxType::Off;
        float rate = 0.0f;
        PluginInstance* plugin = nullptr; // PLUGIN: the instance the unit wraps
        std::shared_ptr<dsp::FxUnit> unit;
    };
    // A plugin instance kept between builds while its uid, plugin and rate stay the same.
    struct PluginEntry {
        std::uint32_t uid = 0;
        std::uint32_t rate = 0;
        std::string format;
        std::string id;
        std::shared_ptr<PluginInstance> instance;
    };
    std::shared_ptr<PluginInstance> plugin(const model::Document& doc, std::uint32_t uid, std::uint32_t rate,
                                           std::vector<PluginEntry>& used);
    // Track inserts 0..31 (track * 2 + k), returns 32..33, master 34..35, VAPOR 36..38.
    static constexpr int kFxEntries = 39;
    dsp::FxUnit* fx_unit(int entry, model::FxType type, std::uint32_t rate, EngineSnapshot& s,
                         std::shared_ptr<PluginInstance> plugin = nullptr);
    void fill_instruments(const model::Document& doc, std::uint32_t rate, EngineSnapshot& s,
                          std::vector<PluginEntry>& used);
    void fill_loops(const model::Document& doc, EngineSnapshot& s);
    void fill_fx(const model::Document& doc, std::uint32_t rate, EngineSnapshot& s, std::vector<PluginEntry>& used);

    std::array<FxEntry, kFxEntries> fx_{};
    PluginFactory* plugin_factory_ = nullptr;
    std::vector<PluginEntry> plugins_;
    std::array<std::pair<model::WavetableRef, std::shared_ptr<const WaveTables>>, model::kInstruments> tables_{};
    std::array<std::pair<StretchKey, model::SampleRef>, model::kLoopSlots> stretch_{};
    // PIANO tables per instrument with the parameters they were built for; the slow parts
    // (dispersion fits, excitation) are shared through piano_cache_.
    std::array<std::pair<PianoTableKey, std::shared_ptr<const PianoTables>>, model::kInstruments> piano_{};
    PianoCache piano_cache_;
};

} // namespace phos::engine
