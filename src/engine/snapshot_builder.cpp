#include "engine/snapshot_builder.h"

#include <algorithm>
#include <cmath>

#include "dsp/fx.h"
#include "dsp/stretch.h"
#include "engine/wavetables.h"

namespace phos::engine {

model::SampleRef render_stretch(const model::SampleData& source, const StretchKey& key, std::uint32_t sample_rate) {
    const double seconds = key.beats * 600.0 / std::max(1, key.bpm10);
    const auto out_frames = static_cast<std::size_t>(std::llround(seconds * sample_rate));
    const dsp::StretchInput in{source.left.data(), source.channels == 2 ? source.right.data() : nullptr,
                               source.frames, source.sample_rate};
    dsp::StretchOutput out = dsp::stretch(in, out_frames, key.shift, true);
    return model::make_sample(source.name + " STRETCH", source.source_path, sample_rate, std::move(out.left),
                              std::move(out.right));
}

SnapshotBuilder::SnapshotBuilder() = default;
SnapshotBuilder::~SnapshotBuilder() = default;

std::unique_ptr<EngineSnapshot> SnapshotBuilder::build(const model::Document& doc, std::uint32_t sample_rate) {
    auto s = std::make_unique<EngineSnapshot>();
    std::vector<PluginEntry> used;
    fill_instruments(doc, sample_rate, *s, used);
    s->song = seq::compile(doc.song);
    fill_loops(doc, *s);
    fill_fx(doc, sample_rate, *s, used);
    plugins_ = std::move(used); // instances no longer used live on in older snapshots until released
    return s;
}

PluginInstance* SnapshotBuilder::plugin_instance(std::uint32_t uid) const {
    for (const auto& e : plugins_) {
        if (e.uid == uid) {
            return e.instance.get();
        }
    }
    return nullptr;
}

void SnapshotBuilder::drop_placeholders() {
    std::erase_if(plugins_, [](const PluginEntry& e) { return !e.instance->loaded(); });
}

void SnapshotBuilder::capture_plugin_states(std::vector<model::PluginRef>& plugins) const {
    for (auto& ref : plugins) {
        for (const auto& e : plugins_) {
            if (e.uid == ref.uid && e.format == ref.format && e.id == ref.id && e.instance->loaded()) {
                auto state = e.instance->processor()->save_state();
                if (!state.empty()) {
                    ref.state = std::make_shared<const std::vector<std::uint8_t>>(std::move(state));
                }
                break;
            }
        }
    }
}

std::shared_ptr<PluginInstance> SnapshotBuilder::plugin(const model::Document& doc, std::uint32_t uid,
                                                        std::uint32_t rate, std::vector<PluginEntry>& used) {
    const model::PluginRef* ref = model::find_plugin(doc.plugins, uid);
    if (!ref || !plugin_factory_) {
        return nullptr;
    }
    const auto same = [&](const PluginEntry& e) {
        return e.uid == uid && e.rate == rate && e.format == ref->format && e.id == ref->id;
    };
    if (const auto it = std::find_if(used.begin(), used.end(), same); it != used.end()) {
        return it->instance; // one instance per uid, however many places use it
    }
    PluginEntry e;
    if (const auto it = std::find_if(plugins_.begin(), plugins_.end(), same); it != plugins_.end()) {
        e = *it; // kept from the last build: the plugin keeps its live state
    } else {
        e = PluginEntry{uid, rate, ref->format, ref->id, plugin_factory_->create(*ref, static_cast<double>(rate))};
    }
    used.push_back(e);
    return e.instance;
}

void SnapshotBuilder::fill_instruments(const model::Document& doc, std::uint32_t rate, EngineSnapshot& s,
                                       std::vector<PluginEntry>& used) {
    for (int i = 0; i < model::kInstruments; ++i) {
        const auto ii = static_cast<std::size_t>(i);
        const model::Instrument& inst = doc.instruments[ii];
        SamplerBlock& b = s.instruments[ii];
        b = sampler_block(inst.sample.get(), inst.sampler);
        b.kind = inst.kind;
        b.wave = inst.wave;
        b.synth = inst.synth;
        b.drum = inst.drum;
        b.gb = inst.gb;
        b.snes = inst.snes;
        b.epiano = inst.epiano;
        b.piano = inst.piano;
        b.brr = inst.brr.get();
        s.brr_refs[ii] = inst.brr;
        s.sample_refs[ii] = inst.sample;
        if (inst.kind == model::InstrumentKind::Plugin) {
            if (auto p = plugin(doc, inst.plugin, rate, used)) {
                b.plugin = p.get();
                s.plugin_refs.push_back(std::move(p));
            }
        }
        if (inst.kind == model::InstrumentKind::Wavetable && inst.wavetable) {
            // Band-limited tables are rebuilt only when the wavetable data changed (pointer).
            auto& cache = tables_[ii];
            if (cache.first != inst.wavetable) {
                cache = {inst.wavetable, build_tables(*inst.wavetable, cache.first.get(), cache.second.get())};
            }
            b.tables = cache.second.get();
            s.table_refs[ii] = cache.second;
        }
        if (inst.kind == model::InstrumentKind::Piano && piano_[ii].second &&
            piano_[ii].second->excitation->rate == rate) {
            b.piano_tables = piano_[ii].second.get(); // possibly for older parameters: piano_wanted()
            s.piano_refs[ii] = piano_[ii].second;
        }
    }
    s.current_instrument = doc.current;
}

void SnapshotBuilder::fill_loops(const model::Document& doc, EngineSnapshot& s) {
    for (int i = 0; i < model::kLoopSlots; ++i) {
        const auto ii = static_cast<std::size_t>(i);
        const model::LoopSlot& l = doc.song.loops[ii];
        LoopBlock& b = s.loops[ii];
        b.sample = l.sample.get();
        b.beats = l.beats();
        b.sync = l.sync;
        b.quantize = l.quantize;
        b.slices = l.slices;
        b.gain = std::pow(10.0f, l.gain_db / 20.0f);
        b.lp_hz = l.lp_hz;
        b.reverse = l.reverse;
        b.screw = l.screw;
        b.track = l.track;
        s.loop_refs[ii * 2] = l.sample;
        const auto& [key, data] = stretch_[ii];
        if (l.sync == model::LoopSync::Stretch && data && key.source == l.sample.get() && key.shift == l.shift &&
            key.beats == l.beats()) {
            b.stretched = data.get();
            b.stretch_bpm10 = key.bpm10;
            s.loop_refs[ii * 2 + 1] = data;
        }
    }
}

dsp::FxUnit* SnapshotBuilder::fx_unit(int entry, model::FxType type, std::uint32_t rate, EngineSnapshot& s,
                                      std::shared_ptr<PluginInstance> plugin) {
    FxEntry& e = fx_[static_cast<std::size_t>(entry)];
    if (type == model::FxType::Off || (type == model::FxType::Plugin && !plugin)) {
        e = FxEntry{}; // switched off (or no plugin factory): the next unit starts silent
        return nullptr;
    }
    if (!e.unit || e.type != type || e.rate != static_cast<float>(rate) || e.plugin != plugin.get()) {
        e.type = type;
        e.rate = static_cast<float>(rate);
        e.plugin = plugin.get();
        e.unit = type == model::FxType::Plugin
                     ? std::make_shared<PluginFx>(std::move(plugin), static_cast<float>(rate))
                     : std::shared_ptr<dsp::FxUnit>(dsp::make_fx_unit(type, static_cast<float>(rate)));
    }
    s.fx_refs.push_back(e.unit);
    return e.unit.get();
}

void SnapshotBuilder::fill_fx(const model::Document& doc, std::uint32_t rate, EngineSnapshot& s,
                              std::vector<PluginEntry>& used) {
    const model::Song& song = doc.song;
    auto unit = [&](int entry, const model::FxSlot& slot) {
        return fx_unit(entry, slot.type, rate, s,
                       slot.type == model::FxType::Plugin ? plugin(doc, slot.plugin, rate, used) : nullptr);
    };
    for (int t = 0; t < model::kTracks; ++t) {
        for (int k = 0; k < 2; ++k) {
            s.fx.tracks[static_cast<std::size_t>(t)][static_cast<std::size_t>(k)] =
                unit(t * 2 + k, song.tracks[static_cast<std::size_t>(t)].inserts[static_cast<std::size_t>(k)]);
        }
    }
    for (int k = 0; k < 2; ++k) {
        s.fx.returns[static_cast<std::size_t>(k)] = unit(32 + k, song.returns[static_cast<std::size_t>(k)]);
        s.fx.master[static_cast<std::size_t>(k)] = unit(34 + k, song.master_fx[static_cast<std::size_t>(k)]);
    }
    // VAPOR units exist once the macro was turned up, so moving it never reallocates.
    const bool vapor = song.vapor > 0 || fx_[36].unit;
    constexpr std::array<model::FxType, 3> kVapor = {model::FxType::Plate, model::FxType::Lofi, model::FxType::Tape};
    for (int k = 0; k < 3; ++k) {
        s.fx.vapor[static_cast<std::size_t>(k)] =
            fx_unit(36 + k, vapor ? kVapor[static_cast<std::size_t>(k)] : model::FxType::Off, rate, s);
    }
}

std::optional<StretchKey> SnapshotBuilder::stretch_wanted(const model::Document& doc, int slot, int bpm10) const {
    const model::LoopSlot& l = doc.song.loops[static_cast<std::size_t>(slot)];
    if (l.sync != model::LoopSync::Stretch || !l.sample || l.sample->frames == 0) {
        return std::nullopt;
    }
    const StretchKey key{l.sample.get(), bpm10, l.shift, l.beats()};
    const auto& cached = stretch_[static_cast<std::size_t>(slot)];
    if (cached.second && cached.first == key) {
        return std::nullopt;
    }
    return key;
}

void SnapshotBuilder::set_stretch(int slot, const StretchKey& key, model::SampleRef data) {
    stretch_[static_cast<std::size_t>(slot)] = {key, std::move(data)};
}

std::optional<PianoTableKey> SnapshotBuilder::piano_wanted(const model::Document& doc, int slot,
                                                           std::uint32_t rate) const {
    const model::Instrument& inst = doc.instruments[static_cast<std::size_t>(slot)];
    if (inst.kind != model::InstrumentKind::Piano) {
        return std::nullopt;
    }
    const PianoTableKey key = PianoTableKey::of(inst.piano, rate);
    const auto& cached = piano_[static_cast<std::size_t>(slot)];
    if (cached.second && cached.first == key) {
        return std::nullopt;
    }
    return key;
}

void SnapshotBuilder::set_piano(int slot, const PianoTableKey& key, std::shared_ptr<const PianoTables> tables,
                                PianoCache cache) {
    piano_[static_cast<std::size_t>(slot)] = {key, std::move(tables)};
    piano_cache_ = std::move(cache);
}

void SnapshotBuilder::piano_now(const model::Document& doc, std::uint32_t rate) {
    for (int i = 0; i < model::kInstruments; ++i) {
        if (const auto key = piano_wanted(doc, i, rate)) {
            auto tables = build_piano_tables(doc.instruments[static_cast<std::size_t>(i)].piano, rate, piano_cache_);
            piano_[static_cast<std::size_t>(i)] = {*key, std::move(tables)};
        }
    }
}

void SnapshotBuilder::stretch_now(const model::Document& doc, int bpm10, std::uint32_t sample_rate) {
    for (int i = 0; i < model::kLoopSlots; ++i) {
        if (const auto key = stretch_wanted(doc, i, bpm10)) {
            set_stretch(i, *key, render_stretch(*doc.song.loops[static_cast<std::size_t>(i)].sample, *key, sample_rate));
        }
    }
}

} // namespace phos::engine
