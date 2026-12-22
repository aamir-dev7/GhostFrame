#pragma once

#include <cstddef>
#include <memory>
#include <vector>

// SpeexDSP-based microphone noise suppression at 48 kHz, applied to the
// interleaved float stream just before it enters the source ring buffer.
// Frames are 20 ms and each channel is processed independently with its own
// state (the library is mono). Samples that do not fill a whole frame are
// carried to the next call, so the output can be up to one frame shorter than
// the input: a constant < 20 ms delay, never a loss.
class MicNoiseSuppressor {
public:
    MicNoiseSuppressor();
    ~MicNoiseSuppressor();
    MicNoiseSuppressor(const MicNoiseSuppressor&) = delete;
    MicNoiseSuppressor& operator=(const MicNoiseSuppressor&) = delete;

    bool Configure(int channels, int sampleRate = 48000);
    void Reset();
    bool Ready() const;

    // `out` receives the processed interleaved samples; returns its frame
    // count (0 when a whole frame is not available yet).
    size_t Process(const float* samples, size_t frames, int channels, std::vector<float>& out);

private:
    struct State;
    std::unique_ptr<State> state_;
};
