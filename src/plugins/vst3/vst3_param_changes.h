#pragma once

#include <array>
#include <utility>

#include "pluginterfaces/vst/ivstparameterchanges.h"

// IParameterChanges with fixed capacity, filled on the audio thread (the SDK's ParameterChanges can
// allocate when a block brings more parameters or points than it reserved). Neither object is
// reference counted: both live as long as their Vst3Processor, which the plugin does not outlive.
namespace phos::plugins::vst3 {

class ParamQueue final : public Steinberg::Vst::IParamValueQueue {
public:
    static constexpr int kMaxPoints = 16;
    void reset(Steinberg::Vst::ParamID id) {
        id_ = id;
        count_ = 0;
    }
    // A change at `offset`; a later one at the same offset replaces it; past the capacity the last
    // point takes the newest value.
    void add(Steinberg::int32 offset, double value) {
        if (count_ > 0 && points_[static_cast<std::size_t>(count_ - 1)].first >= offset) {
            points_[static_cast<std::size_t>(count_ - 1)].second = value;
        } else if (count_ < kMaxPoints) {
            points_[static_cast<std::size_t>(count_++)] = {offset, value};
        } else {
            points_[kMaxPoints - 1].second = value;
        }
    }

    Steinberg::Vst::ParamID PLUGIN_API getParameterId() override { return id_; }
    Steinberg::int32 PLUGIN_API getPointCount() override { return count_; }
    Steinberg::tresult PLUGIN_API getPoint(Steinberg::int32 index, Steinberg::int32& offset,
                                           Steinberg::Vst::ParamValue& value) override {
        if (index < 0 || index >= count_) {
            return Steinberg::kResultFalse;
        }
        offset = points_[static_cast<std::size_t>(index)].first;
        value = points_[static_cast<std::size_t>(index)].second;
        return Steinberg::kResultTrue;
    }
    Steinberg::tresult PLUGIN_API addPoint(Steinberg::int32 offset, Steinberg::Vst::ParamValue value,
                                           Steinberg::int32& index) override {
        add(offset, value);
        index = count_ - 1;
        return Steinberg::kResultTrue;
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID query, void** obj) override {
        QUERY_INTERFACE(query, obj, Steinberg::FUnknown::iid, Steinberg::Vst::IParamValueQueue)
        QUERY_INTERFACE(query, obj, Steinberg::Vst::IParamValueQueue::iid, Steinberg::Vst::IParamValueQueue)
        *obj = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    Steinberg::Vst::ParamID id_ = Steinberg::Vst::kNoParamId;
    Steinberg::int32 count_ = 0;
    std::array<std::pair<Steinberg::int32, double>, kMaxPoints> points_{};
};

class ParamChanges final : public Steinberg::Vst::IParameterChanges {
public:
    static constexpr int kMaxParams = 128;
    void clear() { used_ = 0; }
    // Adds a change (dropped when kMaxParams different parameters changed in this block).
    void add(Steinberg::Vst::ParamID id, Steinberg::int32 offset, double value) {
        Steinberg::int32 index = 0;
        if (ParamQueue* q = queue(id, index)) {
            q->add(offset, value);
        }
    }

    Steinberg::int32 PLUGIN_API getParameterCount() override { return used_; }
    Steinberg::Vst::IParamValueQueue* PLUGIN_API getParameterData(Steinberg::int32 index) override {
        return index >= 0 && index < used_ ? &queues_[static_cast<std::size_t>(index)] : nullptr;
    }
    Steinberg::Vst::IParamValueQueue* PLUGIN_API addParameterData(const Steinberg::Vst::ParamID& id,
                                                                  Steinberg::int32& index) override {
        return queue(id, index);
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID query, void** obj) override {
        QUERY_INTERFACE(query, obj, Steinberg::FUnknown::iid, Steinberg::Vst::IParameterChanges)
        QUERY_INTERFACE(query, obj, Steinberg::Vst::IParameterChanges::iid, Steinberg::Vst::IParameterChanges)
        *obj = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    ParamQueue* queue(Steinberg::Vst::ParamID id, Steinberg::int32& index) {
        for (Steinberg::int32 i = 0; i < used_; ++i) {
            if (queues_[static_cast<std::size_t>(i)].getParameterId() == id) {
                index = i;
                return &queues_[static_cast<std::size_t>(i)];
            }
        }
        if (used_ >= kMaxParams) {
            return nullptr;
        }
        index = used_;
        ParamQueue& q = queues_[static_cast<std::size_t>(used_++)];
        q.reset(id);
        return &q;
    }

    std::array<ParamQueue, kMaxParams> queues_{};
    Steinberg::int32 used_ = 0;
};

} // namespace phos::plugins::vst3
