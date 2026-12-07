#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "pluginterfaces/base/ibstream.h"

// IBStream over a byte vector, for plugin state (UI thread). Lives on the stack of the call that
// hands it to the plugin: not reference counted.
namespace phos::plugins::vst3 {

class BytesStream final : public Steinberg::IBStream {
public:
    BytesStream() = default;
    explicit BytesStream(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {}

    const std::vector<std::uint8_t>& bytes() const { return bytes_; }
    void rewind() { pos_ = 0; }

    Steinberg::tresult PLUGIN_API read(void* buffer, Steinberg::int32 n, Steinberg::int32* done) override {
        const auto avail = static_cast<Steinberg::int64>(bytes_.size()) - pos_;
        const auto count = std::max<Steinberg::int64>(0, std::min<Steinberg::int64>(n, avail));
        if (count > 0) {
            std::memcpy(buffer, bytes_.data() + pos_, static_cast<std::size_t>(count));
        }
        pos_ += count;
        if (done) {
            *done = static_cast<Steinberg::int32>(count);
        }
        return n > 0 && count == 0 ? Steinberg::kResultFalse : Steinberg::kResultTrue;
    }
    Steinberg::tresult PLUGIN_API write(void* buffer, Steinberg::int32 n, Steinberg::int32* done) override {
        if (n < 0) {
            return Steinberg::kInvalidArgument;
        }
        const auto end = static_cast<std::size_t>(pos_) + static_cast<std::size_t>(n);
        if (end > bytes_.size()) {
            bytes_.resize(end);
        }
        if (n > 0) {
            std::memcpy(bytes_.data() + pos_, buffer, static_cast<std::size_t>(n));
        }
        pos_ += n;
        if (done) {
            *done = n;
        }
        return Steinberg::kResultTrue;
    }
    Steinberg::tresult PLUGIN_API seek(Steinberg::int64 pos, Steinberg::int32 mode, Steinberg::int64* result) override {
        Steinberg::int64 base = 0;
        if (mode == kIBSeekCur) {
            base = pos_;
        } else if (mode == kIBSeekEnd) {
            base = static_cast<Steinberg::int64>(bytes_.size());
        }
        if (base + pos < 0) {
            return Steinberg::kInvalidArgument;
        }
        pos_ = base + pos;
        if (result) {
            *result = pos_;
        }
        return Steinberg::kResultTrue;
    }
    Steinberg::tresult PLUGIN_API tell(Steinberg::int64* pos) override {
        if (!pos) {
            return Steinberg::kInvalidArgument;
        }
        *pos = pos_;
        return Steinberg::kResultTrue;
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID query, void** obj) override {
        QUERY_INTERFACE(query, obj, Steinberg::FUnknown::iid, Steinberg::IBStream)
        QUERY_INTERFACE(query, obj, Steinberg::IBStream::iid, Steinberg::IBStream)
        *obj = nullptr;
        return Steinberg::kNoInterface;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return 1; }
    Steinberg::uint32 PLUGIN_API release() override { return 1; }

private:
    std::vector<std::uint8_t> bytes_;
    Steinberg::int64 pos_ = 0;
};

} // namespace phos::plugins::vst3
