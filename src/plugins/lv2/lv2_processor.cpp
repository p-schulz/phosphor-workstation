#include "plugins/lv2/lv2_processor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>

#if defined(__linux__)
#include <pthread.h>
#include <sched.h>
#endif

#include <lv2/atom/util.h>
#include <lv2/buf-size/buf-size.h>
#include <lv2/core/lv2.h>
#include <lv2/midi/midi.h>
#include <lv2/parameters/parameters.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>

namespace phos::plugins::lv2 {

namespace detail {

namespace {

constexpr char kStateMagic[4] = {'P', 'H', 'L', '2'}; // blob: magic + lilv's Turtle text of the state
constexpr const char* kStateUri = "urn:phosphor:lv2-state";

// The log feature drops every message: plugins log from run(), where PHOSPHOR does no I/O.
int log_vprintf(LV2_Log_Handle, LV2_URID, const char*, va_list) { return 0; }
int log_printf(LV2_Log_Handle, LV2_URID, const char*, ...) { return 0; }

} // namespace

void Processor::setup_features(double rate) {
    UridMap& urids = World::get().urids();
    auto map = [&](const char* uri) { return urids.map(uri); };
    opt_rate_ = static_cast<float>(rate);
    opt_max_block_ = static_cast<std::int32_t>(engine::kPluginMaxBlock);
    opt_sequence_size_ = 32768;
    const LV2_URID atom_int = map(LV2_ATOM__Int);
    options_ = {
        {LV2_OPTIONS_INSTANCE, 0, map(LV2_PARAMETERS__sampleRate), sizeof(float), map(LV2_ATOM__Float), &opt_rate_},
        {LV2_OPTIONS_INSTANCE, 0, map(LV2_BUF_SIZE__minBlockLength), sizeof(std::int32_t), atom_int, &opt_min_block_},
        {LV2_OPTIONS_INSTANCE, 0, map(LV2_BUF_SIZE__maxBlockLength), sizeof(std::int32_t), atom_int, &opt_max_block_},
        {LV2_OPTIONS_INSTANCE, 0, map(LV2_BUF_SIZE__nominalBlockLength), sizeof(std::int32_t), atom_int,
         &opt_nominal_block_},
        {LV2_OPTIONS_INSTANCE, 0, map(LV2_BUF_SIZE__sequenceSize), sizeof(std::int32_t), atom_int,
         &opt_sequence_size_},
        {LV2_OPTIONS_INSTANCE, 0, 0, 0, 0, nullptr}};
    schedule_ = {this, &Processor::schedule};
    log_ = {this, &log_printf, &log_vprintf};
    feature_store_ = {{LV2_URID__map, urids.map_feature()},
                      {LV2_URID__unmap, urids.unmap_feature()},
                      {LV2_OPTIONS__options, options_.data()},
                      {LV2_BUF_SIZE__boundedBlockLength, nullptr},
                      {LV2_WORKER__schedule, &schedule_},
                      {LV2_LOG__log, &log_},
                      {LV2_STATE__loadDefaultState, nullptr}};
    features_.clear();
    for (const auto& f : feature_store_) {
        features_.push_back(&f);
    }
    features_.push_back(nullptr);

    lv2_atom_forge_init(&forge_, urids.map_feature());
    urids_.atom_float = forge_.Float;
    urids_.atom_double = forge_.Double;
    urids_.atom_int = forge_.Int;
    urids_.atom_long = forge_.Long;
    urids_.atom_bool = forge_.Bool;
    urids_.atom_chunk = map(LV2_ATOM__Chunk);
    urids_.atom_sequence = forge_.Sequence;
    urids_.midi_event = map(LV2_MIDI__MidiEvent);
    urids_.time_position = map(LV2_TIME__Position);
    urids_.time_frame = map(LV2_TIME__frame);
    urids_.time_speed = map(LV2_TIME__speed);
    urids_.time_bar = map(LV2_TIME__bar);
    urids_.time_bar_beat = map(LV2_TIME__barBeat);
    urids_.time_beat = map(LV2_TIME__beat);
    urids_.time_beat_unit = map(LV2_TIME__beatUnit);
    urids_.time_beats_per_bar = map(LV2_TIME__beatsPerBar);
    urids_.time_bpm = map(LV2_TIME__beatsPerMinute);
}

bool Processor::init(const LilvPlugin* plugin, double rate, std::span<const std::uint8_t> state, std::string& error) {
    plugin_ = plugin;
    if (const std::string missing = missing_features(plugin); !missing.empty()) {
        error = "needs " + missing;
        return false;
    }
    if (!read_ports(plugin, rate, ports_, error)) {
        return false;
    }
    setup_features(rate);
    control_.assign(ports_.size(), 0.0f);
    for (std::size_t i = 0; i < ports_.size(); ++i) {
        Port& p = ports_[i];
        const int index = static_cast<int>(i);
        switch (p.kind) {
        case PortKind::AudioIn:
            audio_ins_.push_back(index);
            break;
        case PortKind::AudioOut:
            audio_outs_.push_back(index);
            break;
        case PortKind::AtomIn:
            if (p.midi && midi_in_ < 0) {
                midi_in_ = index;
            }
            break;
        case PortKind::ControlIn:
        case PortKind::ControlOut:
            control_[i] = p.def;
            if (p.role == PortRole::Latency && p.kind == PortKind::ControlOut) {
                latency_port_ = index;
            }
            if (!p.hidden) {
                engine::PluginParamInfo info;
                info.id = static_cast<std::uint32_t>(i);
                info.name = p.name;
                info.units = p.units;
                info.steps = !p.list.empty() ? static_cast<int>(p.list.size()) - 1
                             : p.toggled     ? 1
                             : p.integer     ? static_cast<int>(std::lround(p.max - p.min))
                                             : 0;
                info.default_value = to_norm(p, p.def);
                info.read_only = p.kind == PortKind::ControlOut;
                params_.push_back(std::move(info));
            }
            break;
        default:
            break;
        }
    }
    ui_raw_ = control_;
    last_out_ = control_;

    instance_ = lilv_plugin_instantiate(plugin, rate, features_.data());
    if (!instance_) {
        error = "does not instantiate";
        return false;
    }
    if (lilv_plugin_has_extension_data(plugin, World::get().nodes().worker_interface)) {
        worker_ = static_cast<const LV2_Worker_Interface*>(lilv_instance_get_extension_data(instance_, LV2_WORKER__interface));
    }
    connect_ports();
    if (!restore(state)) {
        error = "state does not restore";
        return false;
    }
    lilv_instance_activate(instance_);
    active_ = true;
    if (worker_ && worker_->work) {
        worker_sync_ = false;
        worker_run_.store(true);
        worker_thread_ = std::thread([this] { worker_loop(); });
    }
    return true;
}

void Processor::connect_ports() {
    for (std::size_t i = 0; i < ports_.size(); ++i) {
        Port& p = ports_[i];
        void* where = nullptr;
        switch (p.kind) {
        case PortKind::ControlIn:
        case PortKind::ControlOut:
            where = &control_[i];
            break;
        case PortKind::AtomIn:
        case PortKind::AtomOut: {
            auto* seq = reinterpret_cast<LV2_Atom_Sequence*>(p.atom.data());
            seq->atom.size = sizeof(LV2_Atom_Sequence_Body);
            seq->atom.type = urids_.atom_sequence;
            seq->body.unit = 0;
            seq->body.pad = 0;
            where = p.atom.data();
            break;
        }
        case PortKind::Unused:
            break;
        default:
            where = p.audio.data();
            break;
        }
        lilv_instance_connect_port(instance_, static_cast<std::uint32_t>(i), where);
    }
}

// Restores a "PHL2" blob, or (empty state) the plugin's default state when it describes one.
bool Processor::restore(std::span<const std::uint8_t> state) {
    World& world = World::get();
    LilvState* s = nullptr;
    if (state.empty()) {
        s = lilv_state_new_from_world(world.lilv(), world.urids().map_feature(), lilv_plugin_get_uri(plugin_));
        if (!s) {
            return true; // no default state: the port defaults stand
        }
    } else {
        if (state.size() < sizeof kStateMagic || std::memcmp(state.data(), kStateMagic, sizeof kStateMagic) != 0) {
            return false;
        }
        const std::string text(reinterpret_cast<const char*>(state.data()) + sizeof kStateMagic,
                               state.size() - sizeof kStateMagic);
        s = lilv_state_new_from_string(world.lilv(), world.urids().map_feature(), text.c_str());
        if (!s) {
            return false;
        }
    }
    lilv_state_restore(s, instance_, &Processor::set_port_value, this, 0, features_.data());
    lilv_state_free(s);
    return true;
}

std::vector<std::uint8_t> Processor::save_state() {
    World& world = World::get();
    LilvState* s = lilv_state_new_from_instance(plugin_, instance_, world.urids().map_feature(), nullptr, nullptr,
                                                nullptr, nullptr, &Processor::get_port_value, this,
                                                LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE, features_.data());
    if (!s) {
        return {};
    }
    char* text = lilv_state_to_string(world.lilv(), world.urids().map_feature(), world.urids().unmap_feature(), s,
                                      kStateUri, nullptr);
    lilv_state_free(s);
    if (!text) {
        return {};
    }
    std::vector<std::uint8_t> out(kStateMagic, kStateMagic + sizeof kStateMagic);
    out.insert(out.end(), text, text + std::strlen(text));
    lilv_free(text);
    return out;
}

const void* Processor::get_port_value(const char* symbol, void* self, std::uint32_t* size, std::uint32_t* type) {
    auto* p = static_cast<Processor*>(self);
    for (std::size_t i = 0; i < p->ports_.size(); ++i) {
        if (p->ports_[i].kind == PortKind::ControlIn && p->ports_[i].symbol == symbol) {
            *size = sizeof(float);
            *type = p->urids_.atom_float;
            return &p->ui_raw_[i];
        }
    }
    *size = 0;
    *type = 0;
    return nullptr;
}

// Only before activation (restore): the audio side does not run yet.
void Processor::set_port_value(const char* symbol, void* self, const void* value, std::uint32_t size,
                               std::uint32_t type) {
    auto* p = static_cast<Processor*>(self);
    float v = 0.0f;
    const auto& u = p->urids_;
    if (type == u.atom_float && size == sizeof(float)) {
        std::memcpy(&v, value, sizeof v);
    } else if (type == u.atom_double && size == sizeof(double)) {
        double d = 0.0;
        std::memcpy(&d, value, sizeof d);
        v = static_cast<float>(d);
    } else if ((type == u.atom_int || type == u.atom_bool) && size == sizeof(std::int32_t)) {
        std::int32_t i = 0;
        std::memcpy(&i, value, sizeof i);
        v = static_cast<float>(i);
    } else if (type == u.atom_long && size == sizeof(std::int64_t)) {
        std::int64_t l = 0;
        std::memcpy(&l, value, sizeof l);
        v = static_cast<float>(l);
    } else {
        return;
    }
    for (std::size_t i = 0; i < p->ports_.size(); ++i) {
        if (p->ports_[i].kind == PortKind::ControlIn && p->ports_[i].symbol == symbol) {
            p->control_[i] = v;
            p->ui_raw_[i] = v;
        }
    }
}

double Processor::param_value(std::uint32_t id) const {
    return id < ports_.size() ? to_norm(ports_[id], ui_raw_[id]) : 0.0;
}

std::string Processor::param_text(std::uint32_t id, double value) const {
    return id < ports_.size() ? value_text(ports_[id], to_raw(ports_[id], value)) : std::string();
}

void Processor::set_param_value(std::uint32_t id, double value) {
    if (id < ports_.size() && ports_[id].kind == PortKind::ControlIn) {
        ui_raw_[id] = to_raw(ports_[id], value);
    }
}

void Processor::idle() {
    engine::PluginParam p;
    while (ui_updates_.pop(p)) {
        if (p.id < ui_raw_.size()) {
            ui_raw_[p.id] = static_cast<float>(p.value);
        }
    }
}

// --- worker ----------------------------------------------------------------------------------------

LV2_Worker_Status Processor::schedule(LV2_Worker_Schedule_Handle self, std::uint32_t size, const void* data) {
    auto* p = static_cast<Processor*>(self);
    if (!p->worker_ || !p->worker_->work) {
        return LV2_WORKER_ERR_UNKNOWN;
    }
    if (p->worker_sync_) { // not running yet (restore): work at once, respond at once
        return p->worker_->work(lilv_instance_get_handle(p->instance_), &Processor::respond, p, size, data);
    }
    WorkMsg msg;
    if (size > sizeof msg.data) {
        return LV2_WORKER_ERR_NO_SPACE;
    }
    msg.size = size;
    std::memcpy(msg.data, data, size);
    return p->to_worker_.push(msg) ? LV2_WORKER_SUCCESS : LV2_WORKER_ERR_NO_SPACE;
}

LV2_Worker_Status Processor::respond(LV2_Worker_Respond_Handle self, std::uint32_t size, const void* data) {
    auto* p = static_cast<Processor*>(self);
    if (p->worker_sync_) {
        return p->worker_->work_response ? p->worker_->work_response(lilv_instance_get_handle(p->instance_), size, data)
                                         : LV2_WORKER_SUCCESS;
    }
    WorkMsg msg;
    if (size > sizeof msg.data) {
        return LV2_WORKER_ERR_NO_SPACE;
    }
    msg.size = size;
    std::memcpy(msg.data, data, size);
    return p->from_worker_.push(msg) ? LV2_WORKER_SUCCESS : LV2_WORKER_ERR_NO_SPACE;
}

// The worker thread: no wakeup from the audio thread (that would need a semaphore or a condition
// variable there); it polls the ring every millisecond instead.
void Processor::worker_loop() {
    LV2_Handle handle = lilv_instance_get_handle(instance_);
    WorkMsg msg;
    while (worker_run_.load(std::memory_order_acquire)) {
        bool any = false;
        while (true) {
            working_.store(true, std::memory_order_release);
            if (!to_worker_.pop(msg)) {
                working_.store(false, std::memory_order_release);
                break;
            }
            worker_->work(handle, &Processor::respond, this, msg.size, msg.data);
            any = true;
        }
        if (!any) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
}

// --- audio thread ----------------------------------------------------------------------------------

bool Processor::transport_changed(const engine::PluginTransport& t) noexcept {
    const bool jumped = t.position_valid && std::fabs(t.ppq - next_ppq_) > 1e-6;
    return !sent_position_ || t.playing != last_playing_ || t.bpm != last_bpm_ || t.sig_num != last_sig_num_ ||
           t.sig_den != last_sig_den_ || jumped;
}

void Processor::write_position(const engine::PluginTransport& t) noexcept {
    LV2_Atom_Forge_Frame frame;
    lv2_atom_forge_frame_time(&forge_, 0);
    lv2_atom_forge_object(&forge_, &frame, 0, urids_.time_position);
    lv2_atom_forge_key(&forge_, urids_.time_frame);
    lv2_atom_forge_long(&forge_, frame_);
    lv2_atom_forge_key(&forge_, urids_.time_speed);
    lv2_atom_forge_float(&forge_, t.playing ? 1.0f : 0.0f);
    lv2_atom_forge_key(&forge_, urids_.time_bpm);
    lv2_atom_forge_float(&forge_, static_cast<float>(t.bpm));
    if (t.position_valid) {
        const double bar_quarters = 4.0 * t.sig_num / std::max(t.sig_den, 1);
        const double beats_per_quarter = t.sig_den / 4.0;
        lv2_atom_forge_key(&forge_, urids_.time_bar);
        lv2_atom_forge_long(&forge_, static_cast<std::int64_t>(std::floor(t.bar_ppq / bar_quarters + 1e-9)));
        lv2_atom_forge_key(&forge_, urids_.time_bar_beat);
        lv2_atom_forge_float(&forge_, static_cast<float>((t.ppq - t.bar_ppq) * beats_per_quarter));
        lv2_atom_forge_key(&forge_, urids_.time_beat);
        lv2_atom_forge_double(&forge_, t.ppq * beats_per_quarter);
        lv2_atom_forge_key(&forge_, urids_.time_beat_unit);
        lv2_atom_forge_int(&forge_, t.sig_den);
        lv2_atom_forge_key(&forge_, urids_.time_beats_per_bar);
        lv2_atom_forge_float(&forge_, static_cast<float>(t.sig_num));
    }
    lv2_atom_forge_pop(&forge_, &frame);
}

void Processor::forge_input(Port& port, bool midi, bool position, std::span<const engine::PluginEvent> events,
                            const engine::PluginTransport& transport) noexcept {
    lv2_atom_forge_set_buffer(&forge_, reinterpret_cast<std::uint8_t*>(port.atom.data()),
                              port.atom.size() * sizeof(std::uint64_t));
    LV2_Atom_Forge_Frame seq;
    lv2_atom_forge_sequence_head(&forge_, &seq, 0);
    if (position && port.time) {
        write_position(transport);
    }
    if (midi) {
        for (const auto& e : events) {
            if (e.status >= 0xF0 || e.status < 0x80) {
                continue; // system messages: not passed on
            }
            const std::uint8_t kind = e.status & 0xF0;
            const std::uint8_t msg[3] = {e.status, e.data1, e.data2};
            const std::uint32_t size = kind == 0xC0 || kind == 0xD0 ? 2 : 3;
            if (!lv2_atom_forge_frame_time(&forge_, e.offset) || !lv2_atom_forge_atom(&forge_, size, urids_.midi_event) ||
                !lv2_atom_forge_write(&forge_, msg, size)) {
                break; // full: the rest is dropped
            }
        }
    }
    lv2_atom_forge_pop(&forge_, &seq);
}

void Processor::process(const float* const* in, float* const* out, std::uint32_t frames,
                        std::span<const engine::PluginEvent> events, std::span<const engine::PluginParam> params,
                        const engine::PluginTransport& transport) noexcept {
    if (frames == 0) {
        return;
    }
    // Parameter changes take effect for the whole block (LV2 control ports hold one value per run).
    for (const auto& p : params) {
        if (p.id < ports_.size() && ports_[p.id].kind == PortKind::ControlIn) {
            control_[p.id] = to_raw(ports_[p.id], p.value);
        }
    }
    // Audio in: stereo to the first two inputs, a mono mix to a single one, silence to the rest.
    for (std::size_t k = 0; k < audio_ins_.size(); ++k) {
        float* dst = ports_[static_cast<std::size_t>(audio_ins_[k])].audio.data();
        if (!in || k >= 2) {
            std::fill_n(dst, frames, 0.0f);
        } else if (audio_ins_.size() == 1) {
            for (std::uint32_t i = 0; i < frames; ++i) {
                dst[i] = 0.5f * (in[0][i] + in[1][i]);
            }
        } else {
            std::copy_n(in[k], frames, dst);
        }
    }
    const bool sending_time = std::any_of(ports_.begin(), ports_.end(), [](const Port& p) {
        return p.kind == PortKind::AtomIn && p.time;
    });
    const bool time_changed = sending_time && transport_changed(transport);
    for (std::size_t i = 0; i < ports_.size(); ++i) {
        Port& p = ports_[i];
        if (p.kind == PortKind::AtomIn) {
            forge_input(p, static_cast<int>(i) == midi_in_, time_changed, events, transport);
        } else if (p.kind == PortKind::AtomOut) {
            auto* seq = reinterpret_cast<LV2_Atom_Sequence*>(p.atom.data());
            seq->atom.size = static_cast<std::uint32_t>(p.atom.size() * sizeof(std::uint64_t) - sizeof(LV2_Atom));
            seq->atom.type = urids_.atom_chunk;
        } else if (p.kind == PortKind::CvIn) {
            std::fill_n(p.audio.data(), frames, 0.0f);
        }
    }
    if (time_changed) {
        sent_position_ = true;
        last_playing_ = transport.playing;
        last_bpm_ = transport.bpm;
        last_sig_num_ = transport.sig_num;
        last_sig_den_ = transport.sig_den;
    }

    lilv_instance_run(instance_, frames);

    if (worker_) {
        LV2_Handle handle = lilv_instance_get_handle(instance_);
        WorkMsg msg;
        while (from_worker_.pop(msg)) {
            if (worker_->work_response) {
                worker_->work_response(handle, msg.size, msg.data);
            }
        }
        if (worker_->end_run) {
            worker_->end_run(handle);
        }
    }
    for (std::size_t i = 0; i < ports_.size(); ++i) {
        if (ports_[i].kind == PortKind::ControlOut && control_[i] != last_out_[i]) {
            if (ui_updates_.push(engine::PluginParam{static_cast<std::uint32_t>(i), 0, control_[i]})) {
                last_out_[i] = control_[i];
            }
        }
    }
    if (latency_port_ >= 0) {
        const float l = control_[static_cast<std::size_t>(latency_port_)];
        latency_.store(l > 0.0f ? static_cast<std::uint32_t>(std::lround(l)) : 0u, std::memory_order_relaxed);
    }
    const double quarters = frames / transport.sample_rate * transport.bpm / 60.0;
    next_ppq_ = transport.ppq + (transport.playing ? quarters : 0.0);
    frame_ += transport.playing ? frames : 0;

    if (audio_outs_.empty()) {
        std::fill_n(out[0], frames, 0.0f);
        std::fill_n(out[1], frames, 0.0f);
        return;
    }
    std::copy_n(ports_[static_cast<std::size_t>(audio_outs_[0])].audio.data(), frames, out[0]);
    std::copy_n(ports_[static_cast<std::size_t>(audio_outs_[std::min<std::size_t>(1, audio_outs_.size() - 1)])].audio.data(),
                frames, out[1]);
}

void Processor::stop() {
    if (worker_thread_.joinable()) {
        worker_run_.store(false, std::memory_order_release);
        worker_thread_.join();
    }
    if (instance_ && worker_) {
        // The audio side no longer runs (the snapshots that used this instance have come back). Work
        // still queued is done here and answered at once, so the plugin is not freed with work it is
        // waiting for; anything scheduled from deactivate() also runs at once.
        worker_sync_ = true;
        LV2_Handle handle = lilv_instance_get_handle(instance_);
        WorkMsg msg;
        while (from_worker_.pop(msg)) {
            if (worker_->work_response) {
                worker_->work_response(handle, msg.size, msg.data);
            }
        }
        while (to_worker_.pop(msg)) {
            worker_->work(handle, &Processor::respond, this, msg.size, msg.data);
        }
    }
    if (instance_ && active_) {
        lilv_instance_deactivate(instance_);
        active_ = false;
    }
}

void Processor::shutdown() {
    stop();
    if (instance_ && !skip_cleanup_) {
        lilv_instance_free(instance_);
    }
    instance_ = nullptr; // with skip_cleanup_: leaked on purpose
}

bool Processor::release_within(std::chrono::milliseconds timeout) {
    stop();
    if (!instance_) {
        return true;
    }
    auto done = std::make_shared<std::atomic<bool>>(false);
    std::thread t([instance = instance_, done] {
        lilv_instance_free(instance);
        done->store(true, std::memory_order_release);
    });
    instance_ = nullptr;
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done->load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (done->load(std::memory_order_acquire)) {
        t.join();
        return true;
    }
#if defined(__linux__)
    // Still inside the plugin's cleanup, often a busy loop: it only gets CPU time nothing else
    // wants, so the rest of the scan runs at full speed.
    sched_param idle{};
    pthread_setschedparam(t.native_handle(), SCHED_IDLE, &idle);
#endif
    t.detach(); // the scan child exits without waiting for it
    return false;
}

} // namespace detail

std::unique_ptr<engine::PluginProcessor> create(const std::string& bundle, const std::string& uri,
                                                double sample_rate, std::span<const std::uint8_t> state,
                                                bool skip_cleanup, std::string& error) {
    const LilvPlugin* plugin = detail::World::get().plugin(uri, bundle);
    if (!plugin) {
        error = "not found: " + uri;
        return nullptr;
    }
    auto processor = std::make_unique<detail::Processor>();
    processor->set_skip_cleanup(skip_cleanup);
    if (!processor->init(plugin, sample_rate, state, error)) {
        return nullptr;
    }
    return processor;
}

} // namespace phos::plugins::lv2
