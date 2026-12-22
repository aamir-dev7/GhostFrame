#include "mic_noise_suppressor.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <speex/speex_preprocess.h>

#include "mediaengine/engine/mediaengine.h"

struct MicNoiseSuppressor::State {
    int channels = 0;
    int sampleRate = 48000;
    int frameSamples = 960;  // 20 ms at 48 kHz
    std::vector<SpeexPreprocessState*> preprocess;
    std::vector<std::vector<short>> pending;  // per-channel carry
    std::vector<short> scratch;
};

MicNoiseSuppressor::MicNoiseSuppressor() = default;

MicNoiseSuppressor::~MicNoiseSuppressor() {
    Reset();
}

bool MicNoiseSuppressor::Configure(int channels, int sampleRate) {
    Reset();
    if (channels <= 0 || channels > 8 || sampleRate != 48000)
        return false;
    auto state = std::make_unique<State>();
    state->channels = channels;
    state->sampleRate = sampleRate;
    state->frameSamples = sampleRate / 50;  // 20 ms
    state->preprocess.resize(static_cast<size_t>(channels), nullptr);
    state->pending.resize(static_cast<size_t>(channels));
    state->scratch.resize(static_cast<size_t>(state->frameSamples));
    for (int ch = 0; ch < channels; ++ch) {
        SpeexPreprocessState* pre = speex_preprocess_state_init(state->frameSamples, sampleRate);
        if (!pre) {
            for (auto*& created : state->preprocess) {
                if (created) {
                    speex_preprocess_state_destroy(created);
                    created = nullptr;
                }
            }
            return false;
        }
        int enabled = 1;
        speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_DENOISE, &enabled);
        int noiseSuppressionDb = -30;
        speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &noiseSuppressionDb);
        int agc = 0;  // gain is the mixer's job; AGC would fight the volume slider
        speex_preprocess_ctl(pre, SPEEX_PREPROCESS_SET_AGC, &agc);
        state->preprocess[static_cast<size_t>(ch)] = pre;
    }
    state_ = std::move(state);
    DLL_Log("[MicNS] Noise suppression configured: %d ch @ %d Hz (frame=%d samples)", channels, sampleRate,
            sampleRate / 50);
    return true;
}

void MicNoiseSuppressor::Reset() {
    if (!state_)
        return;
    for (auto*& pre : state_->preprocess) {
        if (pre) {
            speex_preprocess_state_destroy(pre);
            pre = nullptr;
        }
    }
    state_.reset();
}

bool MicNoiseSuppressor::Ready() const {
    return state_ != nullptr;
}

size_t MicNoiseSuppressor::Process(const float* samples, size_t frames, int channels, std::vector<float>& out) {
    out.clear();
    if (!state_ || !samples || frames == 0)
        return 0;
    State& state = *state_;
    if (channels != state.channels)
        return 0;

    for (int ch = 0; ch < state.channels; ++ch) {
        auto& pending = state.pending[static_cast<size_t>(ch)];
        pending.reserve(pending.size() + frames);
        for (size_t frame = 0; frame < frames; ++frame) {
            const float value = std::clamp(samples[frame * static_cast<size_t>(channels) + ch], -1.0f, 1.0f);
            pending.push_back(static_cast<short>(std::lround(value * 32767.0f)));
        }
    }

    const size_t frameSamples = static_cast<size_t>(state.frameSamples);
    const size_t wholeFrames = state.pending[0].size() / frameSamples;
    if (wholeFrames == 0)
        return 0;
    const size_t producedFrames = wholeFrames * frameSamples;
    out.resize(producedFrames * static_cast<size_t>(channels));

    for (int ch = 0; ch < state.channels; ++ch) {
        auto& pending = state.pending[static_cast<size_t>(ch)];
        for (size_t frame = 0; frame < wholeFrames; ++frame) {
            std::memcpy(state.scratch.data(), pending.data() + frame * frameSamples,
                        sizeof(short) * frameSamples);
            speex_preprocess_run(state.preprocess[static_cast<size_t>(ch)], state.scratch.data());
            for (size_t i = 0; i < frameSamples; ++i) {
                out[(frame * frameSamples + i) * static_cast<size_t>(channels) + ch] =
                    static_cast<float>(state.scratch[i]) / 32768.0f;
            }
        }
        pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(producedFrames));
    }
    return producedFrames;
}
