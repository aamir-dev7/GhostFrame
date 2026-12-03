#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

struct AVFrame;

namespace ce::media {

bool EncoderReleasesInputOnSubmit(const char* encoderName);

class EncoderInputRetention {
public:
    static constexpr size_t kMaxRetainedFrames = 64;

    EncoderInputRetention() = default;
    ~EncoderInputRetention();
    EncoderInputRetention(const EncoderInputRetention&) = delete;
    EncoderInputRetention& operator=(const EncoderInputRetention&) = delete;

    size_t Retain(const AVFrame* frame);
    bool ReleaseForPacket(int64_t pts);
    size_t ReleaseAll();
    size_t Size() const { return frames_.size(); }

private:
    std::deque<AVFrame*> frames_;
};

}
