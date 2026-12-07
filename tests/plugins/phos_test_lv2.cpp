// LV2 test plugins for the host tests (M10 P4), built against the LV2 headers only (ISC):
//  - urn:phosphor:test:gain — stereo gain effect; reports a latency of 12 frames and its output peak.
//  - urn:phosphor:test:sine — sine instrument (MIDI in): plays the last held note at `level`, wave
//    SINE / SQUARE (an enumeration). CC 20 = v transposes by v - 64 semitones through the worker; the
//    transposition is saved and restored with the state extension. Reports the tempo it received in
//    time:Position as an output port.
// With PHOS_TEST_CRASH, the gain is urn:phosphor:test:crash and instantiate() aborts: the scan must
// block the bundle. With PHOS_TEST_HANG, it is urn:phosphor:test:hang and cleanup() never returns.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <thread>

#include <lv2/atom/atom.h>
#include <lv2/atom/util.h>
#include <lv2/core/lv2.h>
#include <lv2/midi/midi.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>

namespace {

constexpr const char* kTransposeUri = "urn:phosphor:test#transpose";

// --- gain ------------------------------------------------------------------------------------------

struct Gain {
    const float* in[2] = {};
    float* out[2] = {};
    const float* gain = nullptr;
    float* latency = nullptr;
    float* peak = nullptr;
};

LV2_Handle gain_instantiate(const LV2_Descriptor*, double, const char*, const LV2_Feature* const*) {
#if defined(PHOS_TEST_CRASH)
    std::abort();
#endif
    return new Gain;
}

void gain_connect(LV2_Handle h, uint32_t port, void* data) {
    auto* g = static_cast<Gain*>(h);
    switch (port) {
    case 0:
    case 1:
        g->in[port] = static_cast<const float*>(data);
        break;
    case 2:
    case 3:
        g->out[port - 2] = static_cast<float*>(data);
        break;
    case 4:
        g->gain = static_cast<const float*>(data);
        break;
    case 5:
        g->latency = static_cast<float*>(data);
        break;
    case 6:
        g->peak = static_cast<float*>(data);
        break;
    default:
        break;
    }
}

void gain_run(LV2_Handle h, uint32_t frames) {
    auto* g = static_cast<Gain*>(h);
    float peak = 0.0f;
    for (int c = 0; c < 2; ++c) {
        for (uint32_t i = 0; i < frames; ++i) {
            g->out[c][i] = g->in[c][i] * *g->gain;
            peak = std::fmax(peak, std::fabs(g->out[c][i]));
        }
    }
    *g->latency = 12.0f;
    *g->peak = peak;
}

void gain_cleanup(LV2_Handle h) {
#if defined(PHOS_TEST_HANG)
    for (;;) { // a cleanup that never returns (LSP 1.2.5 on aarch64): the scan must flag it
        std::this_thread::sleep_for(std::chrono::seconds(1));
    }
#endif
    delete static_cast<Gain*>(h);
}

// --- sine ------------------------------------------------------------------------------------------

struct Sine {
    const LV2_Atom_Sequence* midi = nullptr;
    float* out[2] = {};
    const float* level = nullptr;
    const float* wave = nullptr;
    float* bpm = nullptr;
    double rate = 48000.0;
    double phase = 0.0;
    int note = -1;
    int transpose = 0;
    float last_bpm = 0.0f;
    LV2_URID midi_event = 0, atom_object = 0, atom_blank = 0, atom_float = 0, atom_int = 0;
    LV2_URID time_position = 0, time_bpm = 0, transpose_key = 0;
    LV2_Worker_Schedule* schedule = nullptr;
};

LV2_Handle sine_instantiate(const LV2_Descriptor*, double rate, const char*, const LV2_Feature* const* features) {
    LV2_URID_Map* map = nullptr;
    LV2_Worker_Schedule* schedule = nullptr;
    for (int i = 0; features && features[i]; ++i) {
        if (!std::strcmp(features[i]->URI, LV2_URID__map)) {
            map = static_cast<LV2_URID_Map*>(features[i]->data);
        } else if (!std::strcmp(features[i]->URI, LV2_WORKER__schedule)) {
            schedule = static_cast<LV2_Worker_Schedule*>(features[i]->data);
        }
    }
    if (!map || !schedule) {
        return nullptr;
    }
    auto* s = new Sine;
    s->rate = rate;
    s->schedule = schedule;
    s->midi_event = map->map(map->handle, LV2_MIDI__MidiEvent);
    s->atom_object = map->map(map->handle, LV2_ATOM__Object);
    s->atom_blank = map->map(map->handle, LV2_ATOM__Blank);
    s->atom_float = map->map(map->handle, LV2_ATOM__Float);
    s->atom_int = map->map(map->handle, LV2_ATOM__Int);
    s->time_position = map->map(map->handle, LV2_TIME__Position);
    s->time_bpm = map->map(map->handle, LV2_TIME__beatsPerMinute);
    s->transpose_key = map->map(map->handle, kTransposeUri);
    return s;
}

void sine_connect(LV2_Handle h, uint32_t port, void* data) {
    auto* s = static_cast<Sine*>(h);
    switch (port) {
    case 0:
        s->midi = static_cast<const LV2_Atom_Sequence*>(data);
        break;
    case 1:
    case 2:
        s->out[port - 1] = static_cast<float*>(data);
        break;
    case 3:
        s->level = static_cast<const float*>(data);
        break;
    case 4:
        s->wave = static_cast<const float*>(data);
        break;
    case 5:
        s->bpm = static_cast<float*>(data);
        break;
    default:
        break;
    }
}

void sine_render(Sine* s, uint32_t from, uint32_t to) {
    const double hz = 440.0 * std::pow(2.0, (s->note + s->transpose - 69) / 12.0);
    for (uint32_t i = from; i < to; ++i) {
        float v = 0.0f;
        if (s->note >= 0) {
            const double x = std::sin(2.0 * M_PI * s->phase);
            v = *s->level * static_cast<float>(*s->wave >= 0.5f ? (x >= 0.0 ? 1.0 : -1.0) : x);
            s->phase += hz / s->rate;
            s->phase -= std::floor(s->phase);
        }
        s->out[0][i] = v;
        s->out[1][i] = v;
    }
}

void sine_run(LV2_Handle h, uint32_t frames) {
    auto* s = static_cast<Sine*>(h);
    uint32_t done = 0;
    LV2_ATOM_SEQUENCE_FOREACH (s->midi, ev) {
        const auto at = static_cast<uint32_t>(ev->time.frames);
        if (ev->body.type == s->midi_event) {
            sine_render(s, done, at);
            done = at;
            const auto* m = reinterpret_cast<const uint8_t*>(ev + 1);
            const uint8_t kind = m[0] & 0xF0;
            if (kind == 0x90 && m[2] > 0) {
                s->note = m[1];
            } else if ((kind == 0x80 || kind == 0x90) && m[1] == s->note) {
                s->note = -1;
            } else if (kind == 0xB0 && m[1] == 20) {
                const int32_t value = m[2];
                s->schedule->schedule_work(s->schedule->handle, sizeof value, &value);
            }
        } else if (ev->body.type == s->atom_object || ev->body.type == s->atom_blank) {
            const auto* obj = reinterpret_cast<const LV2_Atom_Object*>(&ev->body);
            if (obj->body.otype == s->time_position) {
                const LV2_Atom* bpm = nullptr;
                lv2_atom_object_get(obj, s->time_bpm, &bpm, 0);
                if (bpm && bpm->type == s->atom_float) {
                    s->last_bpm = reinterpret_cast<const LV2_Atom_Float*>(bpm)->body;
                }
            }
        }
    }
    sine_render(s, done, frames);
    *s->bpm = s->last_bpm;
}

void sine_cleanup(LV2_Handle h) { delete static_cast<Sine*>(h); }

LV2_Worker_Status sine_work(LV2_Handle, LV2_Worker_Respond_Function respond, LV2_Worker_Respond_Handle handle,
                            uint32_t size, const void* data) {
    return respond(handle, size, data); // the "work": hand the value back
}

LV2_Worker_Status sine_work_response(LV2_Handle h, uint32_t size, const void* data) {
    auto* s = static_cast<Sine*>(h);
    if (size == sizeof(int32_t)) {
        int32_t v = 0;
        std::memcpy(&v, data, sizeof v);
        s->transpose = v - 64;
    }
    return LV2_WORKER_SUCCESS;
}

LV2_State_Status sine_save(LV2_Handle h, LV2_State_Store_Function store, LV2_State_Handle handle, uint32_t,
                           const LV2_Feature* const*) {
    auto* s = static_cast<Sine*>(h);
    const int32_t t = s->transpose;
    return store(handle, s->transpose_key, &t, sizeof t, s->atom_int, LV2_STATE_IS_POD | LV2_STATE_IS_PORTABLE);
}

LV2_State_Status sine_restore(LV2_Handle h, LV2_State_Retrieve_Function retrieve, LV2_State_Handle handle, uint32_t,
                              const LV2_Feature* const*) {
    auto* s = static_cast<Sine*>(h);
    size_t size = 0;
    uint32_t type = 0, flags = 0;
    const void* v = retrieve(handle, s->transpose_key, &size, &type, &flags);
    if (v && type == s->atom_int && size == sizeof(int32_t)) {
        int32_t t = 0;
        std::memcpy(&t, v, sizeof t);
        s->transpose = t;
    }
    return LV2_STATE_SUCCESS;
}

const void* sine_extension(const char* uri) {
    static const LV2_Worker_Interface worker = {sine_work, sine_work_response, nullptr};
    static const LV2_State_Interface state = {sine_save, sine_restore};
    if (!std::strcmp(uri, LV2_WORKER__interface)) {
        return &worker;
    }
    if (!std::strcmp(uri, LV2_STATE__interface)) {
        return &state;
    }
    return nullptr;
}

#if defined(PHOS_TEST_CRASH)
constexpr const char* kGainUri = "urn:phosphor:test:crash";
#elif defined(PHOS_TEST_HANG)
constexpr const char* kGainUri = "urn:phosphor:test:hang";
#else
constexpr const char* kGainUri = "urn:phosphor:test:gain";
#endif
const LV2_Descriptor kGain = {kGainUri, gain_instantiate, gain_connect, nullptr, gain_run,
                              nullptr, gain_cleanup, nullptr};
const LV2_Descriptor kSine = {"urn:phosphor:test:sine", sine_instantiate, sine_connect, nullptr, sine_run,
                              nullptr, sine_cleanup, sine_extension};

} // namespace

extern "C" LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t index) {
    return index == 0 ? &kGain : index == 1 ? &kSine : nullptr;
}
