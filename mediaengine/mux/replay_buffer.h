#pragma once

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>

namespace ce::mux {

class ReplayRingBuffer {
public:
    ReplayRingBuffer() = default;
    ~ReplayRingBuffer();

    ReplayRingBuffer(const ReplayRingBuffer&) = delete;
    ReplayRingBuffer& operator=(const ReplayRingBuffer&) = delete;

    void Configure(int durationSeconds, int maxMemoryMb);
    void Clear();

    void CaptureStreams(const AVFormatContext* fmtCtx, int primaryVideoStreamIndex);
    void PushPacket(const AVPacket* packet, AVRational streamTimeBase, int videoStreamIndex);

    bool SaveToFile(const std::string& outputPath, const std::string& containerName, std::string* errorOut = nullptr) const;

    uint64_t BufferedBytes() const noexcept {
        return currentBytes_.load(std::memory_order_relaxed);
    }
    int DurationSeconds() const noexcept {
        return durationSeconds_.load(std::memory_order_relaxed);
    }

private:
    struct StreamMeta {
        AVCodecParameters* codecpar = nullptr;
        AVRational timeBase{1, 1000};
        AVMediaType mediaType = AVMEDIA_TYPE_UNKNOWN;
    };

    struct Entry {
        AVPacket* pkt = nullptr;
        int streamIndex = -1;
        int64_t ptsUs = 0;
        size_t payloadBytes = 0;
    };

    void TrimLocked(int64_t latestVideoPtsUs);
    void ClearLocked();

    mutable std::mutex mutex_;
    std::unordered_map<int, StreamMeta> streams_;
    std::deque<Entry> entries_;
    int videoStreamIndex_ = -1;
    size_t maxMemoryBytes_ = 512ull * 1024ull * 1024ull;
    std::atomic<int> durationSeconds_{30};
    std::atomic<uint64_t> currentBytes_{0};
};

}
