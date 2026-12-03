#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "av1_show_existing.h"
#include "encoder_rate_compensation.h"

struct AVCodec;
struct AVCodecContext;
struct AVDictionary;
struct AVFrame;
struct AVPacket;

namespace ce::media {

struct Av1ShowExistingInputs {
    std::string encoder;
    bool vfr = false;
    bool liveOutput = false;
    int fps = 0;
    int keyframeIntervalSeconds = 0;
    int maxBFrames = 0;
    bool lookaheadActive = false;
    std::vector<std::string> customOptionKeys;
};

const char* Av1ShowExistingIneligibleReason(const Av1ShowExistingInputs& inputs, const AVCodec* codec);

class Av1ShowExistingSession {
public:
    using PacketSink = std::function<void(AVPacket*)>;

    ~Av1ShowExistingSession();

    void Configure(const Av1ShowExistingInputs& inputs, const AVCodec* codec, AVDictionary** options);
    void Start(AVCodecContext* context, uint32_t pipelineDepth);
    void Stop();

    void PrepareSubmit(AVCodecContext* context, AVFrame* frame);
    void OnSubmitDropped(int64_t pts);
    void NoteRepeatCacheHoldsLastSubmit() {
        cacheHoldsLastSubmit_ = true;
    }
    bool TryRepeat(AVCodecContext* context, int64_t pts, bool pixelsDiffer, const PacketSink& sink);
    void WritePacket(AVPacket* packet, const PacketSink& sink);
    int64_t HeldSlotsInSink() const {
        return heldSlotsInSink_;
    }

    uint32_t PendingSlots() const {
        return pendingPublished_.load(std::memory_order_acquire);
    }
    double CurrentRateFactor() const {
        return rates_.Current().factor;
    }
    void LogWindow(uint64_t nowMs, bool force);
    void LogSummary();

private:
    void ApplyRates(AVCodecContext* context);
    void CheckReconfigureOutcome(AVCodecContext* context);
    void EmitUnits(const Av1PacketPlan& plan, const PacketSink& sink);
    void Publish();

    int fps_ = 0;
    const char* ineligibleReason_ = "not_configured";
    bool eligible_ = false;
    bool live_ = false;
    int64_t gop_ = 0;
    int64_t capSlots_ = 0;
    int64_t encodedAfterKey_ = 0;
    int64_t slotsAfterKey_ = 0;
    bool anySubmit_ = false;
    uint32_t pipelineDepth_ = 0;
    bool started_ = false;
    Av1ShowExistingRepeats ledger_;
    SubmittedRateCompensation rates_;
    bool cacheHoldsLastSubmit_ = false;
    bool awaitingReconfigure_ = false;
    int64_t reconfigureFailuresSeen_ = 0;
    AVPacket* unitPacket_ = nullptr;
    int64_t heldSlotsInSink_ = 0;
    std::atomic<uint32_t> pendingPublished_{0};
    bool armedLogged_ = false;
    uint64_t lastWindowLogMs_ = 0;
    Av1ShowExistingStats windowStart_;
    uint64_t forcedKeyframes_ = 0;
};

}
