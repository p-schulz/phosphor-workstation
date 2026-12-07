#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <lilv/lilv.h>
#include <lv2/atom/forge.h>
#include <lv2/log/log.h>
#include <lv2/options/options.h>
#include <lv2/worker/worker.h>

#include "core/spsc_ring.h"
#include "plugins/lv2/lv2_plugin.h"
#include "plugins/lv2/lv2_world.h"

// The LV2 processor behind lv2::create (internal to src/plugins/lv2/): ports and parameter mapping
// in lv2_ports.cpp, lifecycle, audio, MIDI, worker and state in lv2_processor.cpp.
namespace phos::plugins::lv2::detail {

enum class PortKind { AudioIn, AudioOut, ControlIn, ControlOut, AtomIn, AtomOut, CvIn, CvOut, Unused };
enum class PortRole { None, Latency, Freewheel, Enabled };

struct Port {
    PortKind kind = PortKind::Unused;
    PortRole role = PortRole::None;
    std::string symbol;
    std::string name;
    // Control ports: the range (already scaled for lv2:sampleRate ports), its kind and labels.
    float min = 0.0f;
    float max = 1.0f;
    float def = 0.0f;
    bool integer = false;
    bool toggled = false;
    bool logarithmic = false;
    bool hidden = false;                             // not a parameter (latency, freewheel, notOnGUI)
    std::vector<std::pair<float, std::string>> list; // lv2:enumeration with scale points, sorted
    std::vector<std::pair<float, std::string>> points;
    std::string units;
    // Atom ports: what they carry.
    bool midi = false;
    bool time = false;
    // Audio, CV and atom buffers (atom: 8-byte aligned words), sized at setup.
    std::vector<float> audio;
    std::vector<std::uint64_t> atom;
};

// Parameter mapping (lv2_ports.cpp): normalised 0..1 <-> the port's value, and its text.
float to_raw(const Port& p, double norm);
double to_norm(const Port& p, float raw);
std::string value_text(const Port& p, float raw);
// Reads the ports of `plugin` into `ports` (index = port index). False and `error` when a port is of
// a kind PHOSPHOR cannot connect and not optional.
bool read_ports(const LilvPlugin* plugin, double rate, std::vector<Port>& ports, std::string& error);
// The plugin's required features and options PHOSPHOR does not provide ("" when it has all).
std::string missing_features(const LilvPlugin* plugin);

// A worker message (LV2 worker extension): small, fixed size, so the rings never allocate.
struct WorkMsg {
    std::uint32_t size = 0;
    std::uint8_t data[252] = {};
};

class Processor final : public engine::PluginProcessor {
public:
    Processor() = default;
    ~Processor() override { shutdown(); }
    Processor(const Processor&) = delete;
    Processor& operator=(const Processor&) = delete;

    bool init(const LilvPlugin* plugin, double rate, std::span<const std::uint8_t> state, std::string& error);
    void process(const float* const* in, float* const* out, std::uint32_t frames,
                 std::span<const engine::PluginEvent> events, std::span<const engine::PluginParam> params,
                 const engine::PluginTransport& transport) noexcept override;
    std::uint32_t latency_frames() const noexcept override { return latency_.load(std::memory_order_relaxed); }
    std::vector<std::uint8_t> save_state() override;
    const std::vector<engine::PluginParamInfo>& params() const override { return params_; }
    double param_value(std::uint32_t id) const override;
    std::string param_text(std::uint32_t id, double value) const override;
    void set_param_value(std::uint32_t id, double value) override;
    void idle() override;

    // Never call the plugin's cleanup (the catalog says it does not return): the instance leaks.
    void set_skip_cleanup(bool skip) { skip_cleanup_ = skip; }
    // The scan: stops, deactivates and frees the instance, the free on a helper thread. False when it
    // did not return within `timeout` (the thread is left running; the instance is gone either way).
    bool release_within(std::chrono::milliseconds timeout);

    // The worker has work queued or in progress (the scan waits for it before destroying).
    bool worker_busy() const {
        return !to_worker_.empty() || !from_worker_.empty() || working_.load(std::memory_order_acquire);
    }

private:
    void setup_features(double rate);
    void connect_ports();
    bool restore(std::span<const std::uint8_t> state);
    void stop(); // worker stopped, queued work done, deactivated
    void shutdown();
    // Fills an atom input: time:Position first when `position`, then the MIDI events when `midi`.
    void forge_input(Port& port, bool midi, bool position, std::span<const engine::PluginEvent> events,
                     const engine::PluginTransport& transport) noexcept;
    bool transport_changed(const engine::PluginTransport& t) noexcept;
    void write_position(const engine::PluginTransport& t) noexcept;
    void worker_loop();

    // Port value callbacks for lilv state.
    static const void* get_port_value(const char* symbol, void* self, std::uint32_t* size, std::uint32_t* type);
    static void set_port_value(const char* symbol, void* self, const void* value, std::uint32_t size,
                               std::uint32_t type);
    // Worker callbacks.
    static LV2_Worker_Status schedule(LV2_Worker_Schedule_Handle self, std::uint32_t size, const void* data);
    static LV2_Worker_Status respond(LV2_Worker_Respond_Handle self, std::uint32_t size, const void* data);

    const LilvPlugin* plugin_ = nullptr;
    LilvInstance* instance_ = nullptr;
    bool active_ = false;
    bool skip_cleanup_ = false;
    std::vector<Port> ports_;
    std::vector<float> control_;  // audio side: every port's control value (inputs and outputs)
    std::vector<float> ui_raw_;   // UI side: the control values Page X and save_state see
    std::vector<float> last_out_; // audio side: control outputs last reported to the UI
    std::vector<int> audio_ins_;
    std::vector<int> audio_outs_;
    int midi_in_ = -1;   // the atom input that gets MIDI
    int latency_port_ = -1;
    std::vector<engine::PluginParamInfo> params_;

    // Features (they live as long as the instance).
    std::vector<LV2_Options_Option> options_;
    float opt_rate_ = 48000.0f;
    std::int32_t opt_min_block_ = 1;
    std::int32_t opt_max_block_ = 0;
    std::int32_t opt_nominal_block_ = 256;
    std::int32_t opt_sequence_size_ = 0;
    LV2_Worker_Schedule schedule_{};
    LV2_Log_Log log_{};
    std::vector<LV2_Feature> feature_store_;
    std::vector<const LV2_Feature*> features_; // nullptr-terminated

    LV2_Atom_Forge forge_{};
    struct {
        LV2_URID atom_float = 0, atom_double = 0, atom_int = 0, atom_long = 0, atom_bool = 0, atom_chunk = 0;
        LV2_URID atom_sequence = 0, midi_event = 0;
        LV2_URID time_position = 0, time_frame = 0, time_speed = 0, time_bar = 0, time_bar_beat = 0;
        LV2_URID time_beat = 0, time_beat_unit = 0, time_beats_per_bar = 0, time_bpm = 0;
    } urids_;

    // Transport as last sent (time:Position goes out only when it changes or jumps).
    bool sent_position_ = false;
    bool last_playing_ = false;
    double last_bpm_ = 0.0;
    double next_ppq_ = 0.0;
    int last_sig_num_ = 0;
    int last_sig_den_ = 0;
    std::int64_t frame_ = 0;

    // Worker: audio -> worker thread -> audio (responses delivered after run()).
    const LV2_Worker_Interface* worker_ = nullptr;
    bool worker_sync_ = true; // during setup and restore: work runs at once on the UI thread
    SpscRing<WorkMsg, 32> to_worker_;
    SpscRing<WorkMsg, 32> from_worker_;
    std::thread worker_thread_;
    std::atomic<bool> worker_run_{false};
    std::atomic<bool> working_{false};

    // Audio -> UI: control values the audio side changed (outputs), drained by idle().
    SpscRing<engine::PluginParam, 512> ui_updates_;
    std::atomic<std::uint32_t> latency_{0};
};

} // namespace phos::plugins::lv2::detail
