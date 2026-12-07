// A VST3 module for PHOSPHOR's tests (M10 P1), written against pluginterfaces only. Two classes:
//   PHOS TEST GAIN  effect, component and controller in one object; parameter 0 GAIN (x2 at 1.0),
//                   state: the gain.
//   PHOS TEST SINE  instrument, separate controller class; one sine voice per note (last note wins),
//                   parameter 0 LEVEL, mapped to MIDI CC 7; parameter 1 PROGRAM (kIsProgramChange,
//                   4 programs: the note's harmonic 1..4); state: the level.
// Built with PHOS_TEST_CRASH the factory aborts instead, to test the scan's block list.

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/vstspeaker.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace {

const TUID kGainId = INLINE_UID(0x50484F53, 0x47414E31, 0x00000000, 0x00000001);
const TUID kSineId = INLINE_UID(0x50484F53, 0x53494E31, 0x00000000, 0x00000002);
const TUID kSineCtrlId = INLINE_UID(0x50484F53, 0x53494E31, 0x00000000, 0x00000003);

void to_string128(String128 out, const char* s) {
    std::size_t i = 0;
    for (; s[i] && i < 127; ++i) {
        out[i] = static_cast<char16>(s[i]);
    }
    out[i] = 0;
}

// Reference counting for objects the factory hands out.
#define PHOS_REFCOUNT                                                                                                  \
    uint32 PLUGIN_API addRef() override { return ++refs_; }                                                            \
    uint32 PLUGIN_API release() override {                                                                             \
        const uint32 r = --refs_;                                                                                      \
        if (r == 0) {                                                                                                  \
            delete this;                                                                                               \
        }                                                                                                              \
        return r;                                                                                                      \
    }                                                                                                                  \
    std::atomic<uint32> refs_{1};

// The parameter both classes have: id 0, one value 0..1.
struct OneParam {
    const char* title;
    double value;
    void info(ParameterInfo& p) const {
        p = ParameterInfo{};
        p.id = 0;
        to_string128(p.title, title);
        to_string128(p.shortTitle, title);
        p.defaultNormalizedValue = 0.5;
        p.flags = ParameterInfo::kCanAutomate;
    }
};

bool read_double(IBStream* s, double& v) {
    int32 got = 0;
    return s && s->read(&v, sizeof v, &got) == kResultOk && got == sizeof v;
}

bool write_double(IBStream* s, double v) {
    int32 put = 0;
    return s && s->write(&v, sizeof v, &put) == kResultOk && put == sizeof v;
}

// The last value of every change to parameter `id` in this block.
bool last_change(ProcessData& data, double& value, ParamID id = 0) {
    if (!data.inputParameterChanges) {
        return false;
    }
    bool found = false;
    for (int32 i = 0; i < data.inputParameterChanges->getParameterCount(); ++i) {
        IParamValueQueue* q = data.inputParameterChanges->getParameterData(i);
        if (q && q->getParameterId() == id && q->getPointCount() > 0) {
            int32 offset = 0;
            q->getPoint(q->getPointCount() - 1, offset, value);
            found = true;
        }
    }
    return found;
}

// Shared IComponent / IAudioProcessor parts; `Derived` fills buses and processing.
class ComponentBase : public IComponent, public IAudioProcessor {
public:
    tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
    tresult PLUGIN_API terminate() override { return kResultOk; }
    tresult PLUGIN_API setIoMode(IoMode) override { return kResultOk; }
    tresult PLUGIN_API getRoutingInfo(RoutingInfo&, RoutingInfo&) override { return kNotImplemented; }
    tresult PLUGIN_API activateBus(MediaType, BusDirection, int32, TBool) override { return kResultOk; }
    tresult PLUGIN_API setActive(TBool) override { return kResultOk; }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement*, int32, SpeakerArrangement* out, int32 n) override {
        return n >= 1 && out[0] == SpeakerArr::kStereo ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API getBusArrangement(BusDirection, int32, SpeakerArrangement& arr) override {
        arr = SpeakerArr::kStereo;
        return kResultOk;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 size) override {
        return size == kSample32 ? kResultTrue : kResultFalse;
    }
    uint32 PLUGIN_API getLatencySamples() override { return 0; }
    tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
        rate_ = setup.sampleRate;
        return kResultOk;
    }
    tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
    uint32 PLUGIN_API getTailSamples() override { return 0; }

protected:
    virtual ~ComponentBase() = default;
    static void bus(BusInfo& b, MediaType type, BusDirection dir, const char* name) {
        b = BusInfo{};
        b.mediaType = type;
        b.direction = dir;
        b.channelCount = type == kAudio ? 2 : 16;
        to_string128(b.name, name);
        b.busType = kMain;
        b.flags = BusInfo::kDefaultActive;
    }
    double rate_ = 48000.0;
};

class Gain final : public ComponentBase, public IEditController {
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
        QUERY_INTERFACE(iid, obj, FUnknown::iid, IComponent)
        QUERY_INTERFACE(iid, obj, IPluginBase::iid, IComponent)
        QUERY_INTERFACE(iid, obj, IComponent::iid, IComponent)
        QUERY_INTERFACE(iid, obj, IAudioProcessor::iid, IAudioProcessor)
        QUERY_INTERFACE(iid, obj, IEditController::iid, IEditController)
        *obj = nullptr;
        return kNoInterface;
    }
    PHOS_REFCOUNT

    tresult PLUGIN_API getControllerClassId(TUID) override { return kNotImplemented; }
    int32 PLUGIN_API getBusCount(MediaType type, BusDirection) override { return type == kAudio ? 1 : 0; }
    tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index, BusInfo& b) override {
        if (type != kAudio || index != 0) {
            return kInvalidArgument;
        }
        bus(b, type, dir, dir == kInput ? "IN" : "OUT");
        return kResultOk;
    }
    // IComponent::setState and IEditController::setState share this one (the host sends the
    // controller no state of its own for a single-component plugin).
    tresult PLUGIN_API setState(IBStream* s) override { return read_double(s, gain_.value) ? kResultOk : kResultFalse; }
    tresult PLUGIN_API getState(IBStream* s) override {
        return write_double(s, gain_.value) ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API process(ProcessData& data) override {
        last_change(data, gain_.value);
        if (data.numInputs < 1 || data.numOutputs < 1) {
            return kResultOk;
        }
        const auto g = static_cast<float>(2.0 * gain_.value);
        for (int32 c = 0; c < 2; ++c) {
            const float* in = data.inputs[0].channelBuffers32[c];
            float* out = data.outputs[0].channelBuffers32[c];
            for (int32 i = 0; i < data.numSamples; ++i) {
                out[i] = g * in[i];
            }
        }
        return kResultOk;
    }

    // IEditController (the same object)
    tresult PLUGIN_API setComponentState(IBStream*) override { return kResultOk; }
    int32 PLUGIN_API getParameterCount() override { return 1; }
    tresult PLUGIN_API getParameterInfo(int32 index, ParameterInfo& p) override {
        if (index != 0) {
            return kInvalidArgument;
        }
        gain_.info(p);
        return kResultOk;
    }
    tresult PLUGIN_API getParamStringByValue(ParamID, ParamValue, String128) override { return kNotImplemented; }
    tresult PLUGIN_API getParamValueByString(ParamID, TChar*, ParamValue&) override { return kNotImplemented; }
    ParamValue PLUGIN_API normalizedParamToPlain(ParamID, ParamValue v) override { return v; }
    ParamValue PLUGIN_API plainParamToNormalized(ParamID, ParamValue v) override { return v; }
    ParamValue PLUGIN_API getParamNormalized(ParamID) override { return gain_.value; }
    tresult PLUGIN_API setParamNormalized(ParamID, ParamValue v) override {
        gain_.value = v;
        return kResultOk;
    }
    tresult PLUGIN_API setComponentHandler(IComponentHandler*) override { return kResultOk; }
    IPlugView* PLUGIN_API createView(FIDString) override { return nullptr; }

    // IComponent and IEditController both inherit IPluginBase.
    tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
    tresult PLUGIN_API terminate() override { return kResultOk; }

private:
    OneParam gain_{"GAIN", 0.5};
};

class Sine final : public ComponentBase {
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
        QUERY_INTERFACE(iid, obj, FUnknown::iid, IComponent)
        QUERY_INTERFACE(iid, obj, IPluginBase::iid, IComponent)
        QUERY_INTERFACE(iid, obj, IComponent::iid, IComponent)
        QUERY_INTERFACE(iid, obj, IAudioProcessor::iid, IAudioProcessor)
        *obj = nullptr;
        return kNoInterface;
    }
    PHOS_REFCOUNT

    tresult PLUGIN_API getControllerClassId(TUID cid) override {
        std::memcpy(cid, kSineCtrlId, sizeof(TUID));
        return kResultTrue;
    }
    int32 PLUGIN_API getBusCount(MediaType type, BusDirection dir) override {
        return dir == kOutput ? (type == kAudio ? 1 : 0) : (type == kEvent ? 1 : 0);
    }
    tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index, BusInfo& b) override {
        if (index != 0 || getBusCount(type, dir) == 0) {
            return kInvalidArgument;
        }
        bus(b, type, dir, type == kEvent ? "MIDI" : "OUT");
        return kResultOk;
    }
    tresult PLUGIN_API setState(IBStream* s) override { return read_double(s, level_) ? kResultOk : kResultFalse; }
    tresult PLUGIN_API getState(IBStream* s) override { return write_double(s, level_) ? kResultOk : kResultFalse; }
    tresult PLUGIN_API process(ProcessData& data) override {
        last_change(data, level_);
        if (double program = 0.0; last_change(data, program, 1)) {
            harmonic_ = 1 + static_cast<int>(std::lround(program * 3.0));
        }
        if (data.numOutputs < 1) {
            return kResultOk;
        }
        float* l = data.outputs[0].channelBuffers32[0];
        float* r = data.outputs[0].channelBuffers32[1];
        const int32 events = data.inputEvents ? data.inputEvents->getEventCount() : 0;
        int32 next = 0;
        for (int32 i = 0; i < data.numSamples; ++i) {
            Event e{};
            while (next < events && data.inputEvents->getEvent(next, e) == kResultOk && e.sampleOffset <= i) {
                if (e.type == Event::kNoteOnEvent) {
                    note_ = e.noteOn.pitch;
                    amp_ = e.noteOn.velocity;
                } else if (e.type == Event::kNoteOffEvent && e.noteOff.pitch == note_) {
                    amp_ = 0.0;
                }
                ++next;
            }
            const double hz = harmonic_ * 440.0 * std::pow(2.0, (note_ - 69) / 12.0);
            const auto v = static_cast<float>(amp_ * level_ * std::sin(phase_));
            phase_ = std::fmod(phase_ + 2.0 * 3.14159265358979323846 * hz / rate_, 2.0 * 3.14159265358979323846);
            l[i] = v;
            r[i] = v;
        }
        return kResultOk;
    }

private:
    double level_ = 0.5;
    int harmonic_ = 1;
    int note_ = 69;
    double amp_ = 0.0;
    double phase_ = 0.0;
};

class SineController final : public IEditController, public IMidiMapping {
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
        QUERY_INTERFACE(iid, obj, FUnknown::iid, IEditController)
        QUERY_INTERFACE(iid, obj, IPluginBase::iid, IEditController)
        QUERY_INTERFACE(iid, obj, IEditController::iid, IEditController)
        QUERY_INTERFACE(iid, obj, IMidiMapping::iid, IMidiMapping)
        *obj = nullptr;
        return kNoInterface;
    }
    PHOS_REFCOUNT

    tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
    tresult PLUGIN_API terminate() override { return kResultOk; }
    tresult PLUGIN_API setComponentState(IBStream* s) override {
        return read_double(s, level_.value) ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API setState(IBStream*) override { return kResultOk; }
    tresult PLUGIN_API getState(IBStream*) override { return kResultOk; }
    int32 PLUGIN_API getParameterCount() override { return 2; }
    tresult PLUGIN_API getParameterInfo(int32 index, ParameterInfo& p) override {
        if (index == 1) {
            p = ParameterInfo{};
            p.id = 1;
            to_string128(p.title, "PROGRAM");
            to_string128(p.shortTitle, "PROGRAM");
            p.stepCount = 3;
            p.flags = ParameterInfo::kIsProgramChange | ParameterInfo::kIsList;
            return kResultOk;
        }
        if (index != 0) {
            return kInvalidArgument;
        }
        level_.info(p);
        return kResultOk;
    }
    tresult PLUGIN_API getParamStringByValue(ParamID, ParamValue, String128) override { return kNotImplemented; }
    tresult PLUGIN_API getParamValueByString(ParamID, TChar*, ParamValue&) override { return kNotImplemented; }
    ParamValue PLUGIN_API normalizedParamToPlain(ParamID, ParamValue v) override { return v; }
    ParamValue PLUGIN_API plainParamToNormalized(ParamID, ParamValue v) override { return v; }
    ParamValue PLUGIN_API getParamNormalized(ParamID) override { return level_.value; }
    tresult PLUGIN_API setParamNormalized(ParamID, ParamValue v) override {
        level_.value = v;
        return kResultOk;
    }
    tresult PLUGIN_API setComponentHandler(IComponentHandler*) override { return kResultOk; }
    IPlugView* PLUGIN_API createView(FIDString) override { return nullptr; }
    tresult PLUGIN_API getMidiControllerAssignment(int32 bus, int16, CtrlNumber cc, ParamID& id) override {
        if (bus == 0 && cc == kCtrlVolume) {
            id = 0;
            return kResultTrue;
        }
        return kResultFalse;
    }

private:
    OneParam level_{"LEVEL", 0.5};
};

class Factory final : public IPluginFactory2 {
public:
    tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
        QUERY_INTERFACE(iid, obj, FUnknown::iid, IPluginFactory2)
        QUERY_INTERFACE(iid, obj, IPluginFactory::iid, IPluginFactory2)
        QUERY_INTERFACE(iid, obj, IPluginFactory2::iid, IPluginFactory2)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; } // static
    uint32 PLUGIN_API release() override { return 1; }

    tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override {
        *info = PFactoryInfo("PHOSPHOR TESTS", "", "", PFactoryInfo::kUnicode);
        return kResultOk;
    }
    int32 PLUGIN_API countClasses() override { return 3; }
    tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override {
        PClassInfo2 i2;
        if (getClassInfo2(index, &i2) != kResultOk) {
            return kInvalidArgument;
        }
        *info = PClassInfo(i2.cid, i2.cardinality, i2.category, i2.name);
        return kResultOk;
    }
    tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) override {
        switch (index) {
        case 0:
            *info = PClassInfo2(kGainId, PClassInfo::kManyInstances, kVstAudioEffectClass, "PHOS TEST GAIN", 0,
                                "Fx|Dynamics", "", "1.0.0", kVstVersionString);
            return kResultOk;
        case 1:
            *info = PClassInfo2(kSineId, PClassInfo::kManyInstances, kVstAudioEffectClass, "PHOS TEST SINE", 0,
                                "Instrument|Synth", "", "1.0.0", kVstVersionString);
            return kResultOk;
        case 2:
            *info = PClassInfo2(kSineCtrlId, PClassInfo::kManyInstances, kVstComponentControllerClass,
                                "PHOS TEST SINE CTRL", 0, "", "", "1.0.0", kVstVersionString);
            return kResultOk;
        default:
            return kInvalidArgument;
        }
    }
    tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void** obj) override {
        FUnknown* made = nullptr;
        if (FUnknownPrivate::iidEqual(cid, kGainId)) {
            made = static_cast<IComponent*>(new Gain);
        } else if (FUnknownPrivate::iidEqual(cid, kSineId)) {
            made = static_cast<IComponent*>(new Sine);
        } else if (FUnknownPrivate::iidEqual(cid, kSineCtrlId)) {
            made = static_cast<IEditController*>(new SineController);
        }
        if (!made) {
            *obj = nullptr;
            return kResultFalse;
        }
        const tresult r = made->queryInterface(iid, obj);
        made->release();
        return r;
    }
};

} // namespace

extern "C" {
SMTG_EXPORT_SYMBOL IPluginFactory* PLUGIN_API GetPluginFactory() {
#if defined(PHOS_TEST_CRASH)
    std::abort(); // a broken plugin: the scan must survive this and block the module
#else
    static Factory factory;
    return &factory;
#endif
}
SMTG_EXPORT_SYMBOL bool bundleEntry(void*) { return true; }
SMTG_EXPORT_SYMBOL bool bundleExit() { return true; }
SMTG_EXPORT_SYMBOL bool ModuleEntry(void*) { return true; }
SMTG_EXPORT_SYMBOL bool ModuleExit() { return true; }
}
