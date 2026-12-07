#include <algorithm>
#include <cstring>

#include "plugins/vst3/vst3_processor.h"
#include "plugins/vst3/vst3_stream.h"

namespace phos::plugins::vst3::detail {

namespace {

// The state blob in the project (plugins/<uid>.state): "PHV3", version, then the component's and
// the controller's state, each with its size. Little-endian.
constexpr std::array<std::uint8_t, 4> kStateMagic = {'P', 'H', 'V', '3'};
constexpr std::uint32_t kStateVersion = 1;

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}

bool get_u32(std::span<const std::uint8_t> in, std::size_t& pos, std::uint32_t& v) {
    if (pos + 4 > in.size()) {
        return false;
    }
    v = 0;
    for (int i = 0; i < 4; ++i) {
        v |= static_cast<std::uint32_t>(in[pos + static_cast<std::size_t>(i)]) << (8 * i);
    }
    pos += 4;
    return true;
}

} // namespace

std::string narrow(const TChar* s) {
    std::string out;
    for (int i = 0; i < 128 && s[i] != 0; ++i) {
        out.push_back(s[i] >= 32 && s[i] < 127 ? static_cast<char>(s[i]) : '?');
    }
    return out;
}

bool Processor::restore(std::span<const std::uint8_t> state) {
    std::vector<std::uint8_t> component_state;
    std::vector<std::uint8_t> controller_state;
    if (!state.empty()) {
        std::size_t pos = 4;
        std::uint32_t version = 0;
        std::uint32_t size = 0;
        if (state.size() < 4 || !std::equal(kStateMagic.begin(), kStateMagic.end(), state.begin()) ||
            !get_u32(state, pos, version) || version != kStateVersion || !get_u32(state, pos, size) ||
            pos + size > state.size()) {
            return false;
        }
        component_state.assign(state.begin() + static_cast<std::ptrdiff_t>(pos),
                               state.begin() + static_cast<std::ptrdiff_t>(pos + size));
        pos += size;
        if (!get_u32(state, pos, size) || pos + size > state.size()) {
            return false;
        }
        controller_state.assign(state.begin() + static_cast<std::ptrdiff_t>(pos),
                                state.begin() + static_cast<std::ptrdiff_t>(pos + size));
        BytesStream stream(component_state);
        if (component_->setState(&stream) != kResultOk) {
            return false;
        }
    } else {
        BytesStream stream;
        if (component_->getState(&stream) == kResultOk) {
            component_state = stream.bytes();
        }
    }
    if (controller_) {
        BytesStream stream(std::move(component_state));
        controller_->setComponentState(&stream);
        if (!controller_state.empty()) {
            BytesStream cstream(std::move(controller_state));
            controller_->setState(&cstream);
        }
    }
    return true;
}

std::vector<std::uint8_t> Processor::save_state() {
    BytesStream component_state;
    component_->getState(&component_state);
    BytesStream controller_state;
    if (controller_ && !single_) {
        controller_->getState(&controller_state);
    }
    std::vector<std::uint8_t> out(kStateMagic.begin(), kStateMagic.end());
    put_u32(out, kStateVersion);
    put_u32(out, static_cast<std::uint32_t>(component_state.bytes().size()));
    out.insert(out.end(), component_state.bytes().begin(), component_state.bytes().end());
    put_u32(out, static_cast<std::uint32_t>(controller_state.bytes().size()));
    out.insert(out.end(), controller_state.bytes().begin(), controller_state.bytes().end());
    return out;
}

std::string Processor::param_text(std::uint32_t id, double value) const {
    String128 text{};
    if (!controller_ || controller_->getParamStringByValue(id, value, text) != kResultOk) {
        return {};
    }
    return narrow(text);
}

void Processor::idle() {
    engine::PluginParam p;
    while (ui_updates_.pop(p)) {
        if (controller_) {
            controller_->setParamNormalized(p.id, p.value);
        }
    }
}

// MIDI CC, channel pressure and pitch bend reach a VST3 plugin only as parameters it assigns to
// them (IMidiMapping); the table is read once here.
void Processor::build_midi_map() {
    for (auto& channel : midi_map_) {
        channel.fill(kNoParamId);
    }
    if (controller_) { // the parameter list for Page X; the program list for MIDI program change
        for (int32 i = 0; i < controller_->getParameterCount(); ++i) {
            ParameterInfo info{};
            if (controller_->getParameterInfo(i, info) != kResultOk || (info.flags & ParameterInfo::kIsHidden)) {
                continue;
            }
            engine::PluginParamInfo p;
            p.id = info.id;
            p.name = narrow(info.title);
            p.units = narrow(info.units);
            p.steps = info.stepCount;
            p.default_value = info.defaultNormalizedValue;
            p.read_only = (info.flags & ParameterInfo::kIsReadOnly) != 0;
            p.program = (info.flags & ParameterInfo::kIsProgramChange) != 0;
            if (p.program && program_param_ == kNoParamId) {
                program_param_ = info.id;
                program_steps_ = info.stepCount;
            }
            params_.push_back(std::move(p));
        }
    }
    FUnknownPtr<IMidiMapping> mapping(controller_);
    if (!mapping) {
        return;
    }
    for (int16 ch = 0; ch < kMidiChannels; ++ch) {
        for (int c = 0; c < kMappedControllers; ++c) {
            ParamID id = kNoParamId;
            if (mapping->getMidiControllerAssignment(0, ch, static_cast<CtrlNumber>(c), id) == kResultTrue) {
                midi_map_[static_cast<std::size_t>(ch)][static_cast<std::size_t>(c)] = id;
            }
        }
    }
}

void Processor::midi_event(const engine::PluginEvent& e) noexcept {
    const int kind = e.status & 0xF0;
    const auto ch = static_cast<std::size_t>(e.status & 0x0F);
    const auto offset = static_cast<int32>(e.offset);
    auto note = [&](bool on, std::uint8_t pitch, float velocity) {
        Event ev{};
        ev.busIndex = 0;
        ev.sampleOffset = offset;
        ev.flags = Event::kIsLive;
        if (on) {
            ev.type = Event::kNoteOnEvent;
            ev.noteOn = NoteOnEvent{static_cast<int16>(ch), static_cast<int16>(pitch), 0.0f, velocity, 0, -1};
        } else {
            ev.type = Event::kNoteOffEvent;
            ev.noteOff = NoteOffEvent{static_cast<int16>(ch), static_cast<int16>(pitch), velocity, -1, 0.0f};
        }
        held_[ch].set(pitch & 0x7F, on);
        events_.addEvent(ev);
    };
    auto mapped = [&](int controller, double value) {
        const ParamID id = midi_map_[ch][static_cast<std::size_t>(controller)];
        if (id != kNoParamId) {
            in_params_.add(id, offset, value);
        }
    };
    switch (kind) {
    case 0x90:
        note(e.data2 > 0, e.data1, static_cast<float>(e.data2) / 127.0f);
        break;
    case 0x80:
        note(false, e.data1, static_cast<float>(e.data2) / 127.0f);
        break;
    case 0xA0: {
        Event ev{};
        ev.sampleOffset = offset;
        ev.flags = Event::kIsLive;
        ev.type = Event::kPolyPressureEvent;
        ev.polyPressure = PolyPressureEvent{static_cast<int16>(ch), static_cast<int16>(e.data1),
                                            static_cast<float>(e.data2) / 127.0f, -1};
        events_.addEvent(ev);
        break;
    }
    case 0xB0:
        mapped(e.data1 & 0x7F, e.data2 / 127.0);
        if (e.data1 == 120 || e.data1 == 123) { // all sound / all notes off: end every held note
            for (std::uint8_t p = 0; p < 128; ++p) {
                if (held_[ch].test(p)) {
                    note(false, p, 0.0f);
                }
            }
        }
        break;
    case 0xD0:
        mapped(kAfterTouch, e.data1 / 127.0);
        break;
    case 0xE0:
        mapped(kPitchBend, ((e.data2 & 0x7F) << 7 | (e.data1 & 0x7F)) / 16383.0);
        break;
    case 0xC0:
        if (program_param_ != kNoParamId && program_steps_ > 0) {
            in_params_.add(program_param_, offset,
                           static_cast<double>(std::min<int32>(e.data1 & 0x7F, program_steps_)) / program_steps_);
        }
        break;
    default:
        break;
    }
}

} // namespace phos::plugins::vst3::detail
