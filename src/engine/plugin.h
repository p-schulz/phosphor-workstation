#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "core/spsc_ring.h"
#include "dsp/fx.h"
#include "model/plugin.h"

// External plugins on the engine side (M10, ADR 0002, docs/plugins.md). The formats (VST3, LV2, AU,
// CLAP) implement PluginProcessor in phosphor_plugins; the engine only sees this header. Instances
// are created and destroyed on the UI thread by a PluginFactory, held by the snapshots that use them
// (shared_ptr, released on the UI thread like every snapshot) and processed on the audio thread.
namespace phos::engine {

inline constexpr std::uint32_t kPluginMaxBlock = 2048; // = the engine's largest block
inline constexpr std::size_t kPluginMaxEvents = 512;   // MIDI events per block and instance
inline constexpr std::size_t kPluginMaxParams = 256;   // parameter changes per block and instance

// A MIDI message at a frame offset within the block.
struct PluginEvent {
    std::uint32_t offset = 0;
    std::uint8_t status = 0;
    std::uint8_t data1 = 0;
    std::uint8_t data2 = 0;
};

// A parameter change: the plugin's parameter id, a frame offset, the normalised value 0..1.
struct PluginParam {
    std::uint32_t id = 0;
    std::uint32_t offset = 0;
    double value = 0.0;
};

// Tempo and position for the block's first frame. The position is the sequencer's: quarter notes
// from the start of the current pattern pass (stopped: where it stopped), so tempo-synced plugins
// line up with PHOSPHOR's bars.
struct PluginTransport {
    double sample_rate = 48000.0;
    double bpm = 120.0;
    bool playing = false;
    bool position_valid = false; // ppq, bar_ppq and the signature below are set
    double ppq = 0.0;            // position in quarter notes
    double bar_ppq = 0.0;        // start of the bar that holds it
    int sig_num = 4;
    int sig_den = 4;
};

// A parameter as the plugin describes it (UI thread, Page X).
struct PluginParamInfo {
    std::uint32_t id = 0;
    std::string name;
    std::string units;
    int steps = 0;            // 0: continuous; n: n + 1 values (switches, lists)
    double default_value = 0; // normalised 0..1
    bool read_only = false;   // a meter or display: shown, not edited
    bool program = false;     // the program list (MIDI program change sets it)
};

// A plugin the catalog offers (Page X browser, PLUGIN / FX ... PLUGIN).
struct PluginChoice {
    std::string format; // "VST3"
    std::string id;
    std::string name;
    std::string vendor;
    std::string version;
    std::string categories;
    bool instrument = false;
};

// One plugin as a format implements it. Real-time contract: process() on the audio thread only;
// everything else (construction, setup, state, destruction) on the UI thread.
class PluginProcessor {
public:
    virtual ~PluginProcessor() = default;
    // `frames` (<= kPluginMaxBlock) of stereo: `in` is nullptr for an instrument, `out` never
    // aliases `in`. Events and parameter changes are sorted by offset.
    virtual void process(const float* const* in, float* const* out, std::uint32_t frames,
                         std::span<const PluginEvent> events, std::span<const PluginParam> params,
                         const PluginTransport& transport) noexcept = 0;
    virtual std::uint32_t latency_frames() const noexcept { return 0; }
    // UI thread: the plugin's current state, to save with the project (empty: nothing to save).
    // Allowed while the audio thread processes (the formats require plugins to handle that).
    virtual std::vector<std::uint8_t> save_state() { return {}; }

    // UI thread: the parameters, read once after setup (empty: the plugin exposes none).
    virtual const std::vector<PluginParamInfo>& params() const {
        static const std::vector<PluginParamInfo> none;
        return none;
    }
    // UI thread: a parameter's current normalised value, the plugin's text for a value ("440 Hz",
    // "Saw"; empty: none), and setting the value on the plugin's UI side (PluginInstance::set_param
    // also queues it for the audio thread).
    virtual double param_value(std::uint32_t /*id*/) const { return 0.0; }
    virtual std::string param_text(std::uint32_t /*id*/, double /*value*/) const { return {}; }
    virtual void set_param_value(std::uint32_t /*id*/, double /*value*/) {}
    // UI thread, every frame: brings the plugin's UI side up to date with changes the audio thread
    // made (MIDI-mapped controllers, the plugin's own output parameters).
    virtual void idle() {}
};

// A plugin as the engine uses it: the processor and the queues and counters around it. Without a
// processor it is a placeholder (the plugin is not installed): an instrument stays silent, an
// effect passes its input through, and the reference with its state stays as it was.
class PluginInstance {
public:
    PluginInstance(model::PluginRef ref, std::unique_ptr<PluginProcessor> processor);
    PluginInstance(const PluginInstance&) = delete;
    PluginInstance& operator=(const PluginInstance&) = delete;

    const model::PluginRef& ref() const { return ref_; }
    bool loaded() const { return processor_ != nullptr; }
    PluginProcessor* processor() const { return processor_.get(); }

    // UI thread: a parameter change for the next block. False when the queue is full.
    bool post_param(std::uint32_t id, double value);
    // UI thread: sets a parameter (Page X, PLUGIN PARAM, MIDI learn): on the plugin's UI side and,
    // through post_param, on the audio side. False for a placeholder or a full queue.
    bool set_param(std::uint32_t id, double value);

    // Audio thread: a MIDI event for the next process() (dropped when kPluginMaxEvents are waiting).
    void add_event(const PluginEvent& e) noexcept;
    // Audio thread: one block from stereo `in` (nullptr: instrument) into stereo `out`, with the
    // parameter changes posted and the events collected since the last call. The plugin runs in an
    // rt::ForeignScope: its allocations are counted (foreign_allocations), not guard violations.
    void process(const float* const* in, float* const* out, std::uint32_t frames,
                 const PluginTransport& transport) noexcept;

    // Instrument plugins: the track bus the output goes to (the track that played it last).
    int bus = 0;

    // Any thread: allocations the plugin made on the audio thread (debug builds count them).
    std::uint32_t foreign_allocations() const { return allocations_.load(std::memory_order_relaxed); }

private:
    model::PluginRef ref_;
    std::unique_ptr<PluginProcessor> processor_;
    SpscRing<PluginParam, kPluginMaxParams> params_;
    std::array<PluginParam, kPluginMaxParams> param_block_{};
    std::array<PluginEvent, kPluginMaxEvents> events_{};
    std::size_t event_count_ = 0;
    std::atomic<std::uint32_t> allocations_{0};
};

// Makes plugin instances (the app's PluginHost, or a test factory). UI thread.
class PluginFactory {
public:
    virtual ~PluginFactory() = default;
    // A set-up, active instance of `ref` at `sample_rate` with ref.state restored; a placeholder
    // (loaded() false) when the plugin is missing or fails to load. Never nullptr.
    virtual std::shared_ptr<PluginInstance> create(const model::PluginRef& ref, double sample_rate) = 0;
};

// An effect slot of type PLUGIN: adapts a PluginInstance to the engine's effect units (in place,
// stereo). Keeps its instance alive for as long as a snapshot uses the unit.
class PluginFx final : public dsp::FxUnit {
public:
    PluginFx(std::shared_ptr<PluginInstance> instance, float sample_rate);
    void process(float* l, float* r, std::size_t frames, const dsp::FxContext& ctx) noexcept override;
    void reset() noexcept override {}
    PluginInstance* instance() const { return instance_.get(); }

private:
    std::shared_ptr<PluginInstance> instance_;
    std::vector<float> in_l_;
    std::vector<float> in_r_;
};

} // namespace phos::engine
