#pragma once

// Self-learning encoder capacity guard.
//
// A recording that asks the hardware encoder for more than it can sustain
// (heavy game on the same GPU, a 100 fps target on a modest card) degrades
// into duplicate-frame judder no matter how carefully the CFR engine paces
// it. The encoder settings cannot change mid-recording (the PTS grid and the
// audio timeline are immutable by design), so the guard learns instead: every
// recording remembers its measured mean encode time, and the next recording
// opens with the fastest preset that the previous measurements say can fit
// the frame budget - before anything is published, so no file is affected.
//
// The cache is a small text file shared across recording processes:
//
//   [capacity]
//   entry=hevc_nvenc,1920x1080,p6,100,1050,8123
//         encoder,widthxheight,preset,fps,encode-ms-x100,samples
//
// Everything here is pure logic so tests/ can pin the decisions without
// touching a GPU.

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace ce::capture {

struct EncoderCapacityEntry {
    std::string encoder;
    uint32_t width = 0;
    uint32_t height = 0;
    std::string preset;
    uint32_t fps = 0;
    uint32_t encodeMsX100 = 0;  // mean encode time per frame, milliseconds * 100
    uint32_t samples = 0;
};

inline constexpr uint32_t kCapacityMinSamples = 120;  // ~1.2s at 100 fps
inline constexpr uint32_t kCapacityMaxEntries = 24;

// A preset is considered "fitting" when its mean frame time stays under 80% of
// the CFR frame budget; the remaining headroom absorbs the bursts a game
// causes on the shared GPU.
inline double EncodeBudgetMs(double fps) {
    return fps > 0.0 ? 1000.0 / fps : 0.0;
}

inline bool EncodeOverrunsBudget(uint32_t encodeMsX100, double fps) {
    const double budget = EncodeBudgetMs(fps);
    if (budget <= 0.0)
        return false;
    return static_cast<double>(encodeMsX100) / 100.0 > budget * 0.80;
}

// Preset ladders, fastest (cheapest) first. A guard decision may only move
// down this order, never up: the user's configured preset is the ceiling.
inline constexpr const char* kNvencPresetLadder[] = {"p1", "p2", "p3", "p4", "p5", "p6", "p7"};
inline constexpr const char* kAmfPresetLadder[] = {"speed", "balanced", "quality", "high_quality"};
inline constexpr const char* kQsvPresetLadder[] = {"veryfast", "faster", "fast", "medium", "slow", "slower",
                                                   "veryslow"};

inline bool LadderContains(const char* const* ladder, size_t count, std::string_view preset) {
    for (size_t i = 0; i < count; ++i) {
        if (preset == ladder[i])
            return true;
    }
    return false;
}

inline bool IsNvencPreset(std::string_view preset) {
    return LadderContains(kNvencPresetLadder, std::size(kNvencPresetLadder), preset);
}

inline bool IsAmfPreset(std::string_view preset) {
    return LadderContains(kAmfPresetLadder, std::size(kAmfPresetLadder), preset);
}

inline bool IsQsvPreset(std::string_view preset) {
    return LadderContains(kQsvPresetLadder, std::size(kQsvPresetLadder), preset);
}

// Returns the preset one effort-step cheaper than `preset`, or {} when `preset`
// is already the cheapest step (or is not part of the ladder at all - custom
// values are never rewritten).
inline std::string NextFasterPreset(std::string_view encoder, std::string_view preset) {
    auto stepDown = [&](const char* const* ladder, size_t count) -> std::string {
        for (size_t i = 1; i < count; ++i) {
            if (preset == ladder[i])
                return ladder[i - 1];
        }
        return {};
    };
    const std::string encoderLower = [&] {
        std::string lower(encoder);
        for (char& c : lower)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return lower;
    }();
    if (encoderLower.find("nvenc") != std::string::npos && IsNvencPreset(preset))
        return stepDown(kNvencPresetLadder, std::size(kNvencPresetLadder));
    if (encoderLower.find("amf") != std::string::npos && IsAmfPreset(preset))
        return stepDown(kAmfPresetLadder, std::size(kAmfPresetLadder));
    if (encoderLower.find("qsv") != std::string::npos && IsQsvPreset(preset))
        return stepDown(kQsvPresetLadder, std::size(kQsvPresetLadder));
    return {};
}

// --- cache serialization ----------------------------------------------------

inline std::string SerializeCapacityCache(const std::vector<EncoderCapacityEntry>& entries) {
    std::string text = "[capacity]\n";
    for (const EncoderCapacityEntry& entry : entries) {
        char line[256];
        std::snprintf(line, sizeof(line), "entry=%s,%ux%u,%s,%u,%u,%u\n", entry.encoder.c_str(), entry.width,
                      entry.height, entry.preset.c_str(), entry.fps, entry.encodeMsX100, entry.samples);
        text += line;
    }
    return text;
}

inline bool ParseCapacityCache(std::string_view text, std::vector<EncoderCapacityEntry>& out) {
    out.clear();
    size_t start = text.find("[capacity]");
    if (start == std::string_view::npos)
        return false;
    start = text.find('\n', start);
    if (start == std::string_view::npos)
        return true;
    ++start;
    while (start < text.size()) {
        const size_t end = text.find('\n', start);
        const size_t stop = end == std::string_view::npos ? text.size() : end;
        std::string_view line = text.substr(start, stop - start);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        start = stop + 1;
        if (line.rfind("entry=", 0) != 0)
            continue;
        // entry=encoder,WxH,preset,fps,msX100,samples
        EncoderCapacityEntry entry;
        size_t field = 0;
        size_t cursor = 6;
        bool ok = true;
        while (ok) {
            const size_t comma = line.find(',', cursor);
            const std::string_view token =
                comma == std::string_view::npos ? line.substr(cursor) : line.substr(cursor, comma - cursor);
            switch (field) {
                case 0: entry.encoder = std::string(token); break;
                case 1: ok = std::sscanf(std::string(token).c_str(), "%ux%u", &entry.width, &entry.height) == 2; break;
                case 2: entry.preset = std::string(token); break;
                case 3: ok = std::sscanf(std::string(token).c_str(), "%u", &entry.fps) == 1; break;
                case 4: ok = std::sscanf(std::string(token).c_str(), "%u", &entry.encodeMsX100) == 1; break;
                case 5: ok = std::sscanf(std::string(token).c_str(), "%u", &entry.samples) == 1; break;
                default: ok = false; break;
            }
            if (comma == std::string_view::npos)
                break;
            cursor = comma + 1;
            ++field;
        }
        if (ok && field == 5 && !entry.encoder.empty() && entry.width > 0 && entry.height > 0 &&
            !entry.preset.empty() && entry.fps > 0 && entry.samples > 0 && out.size() < kCapacityMaxEntries) {
            out.push_back(std::move(entry));
        }
    }
    return true;
}

inline bool SameEntry(const EncoderCapacityEntry& entry, std::string_view encoder, uint32_t width, uint32_t height,
                      std::string_view preset, uint32_t fps) {
    return entry.encoder == encoder && entry.width == width && entry.height == height &&
           entry.preset == preset && entry.fps == fps;
}

inline void UpsertCapacityEntry(std::vector<EncoderCapacityEntry>& entries, EncoderCapacityEntry update) {
    for (EncoderCapacityEntry& existing : entries) {
        if (SameEntry(existing, update.encoder, update.width, update.height, update.preset, update.fps)) {
            // Blend rather than trust one session: the newest measurement counts
            // double against the accumulated history.
            const uint32_t samples = existing.samples + update.samples;
            const uint64_t total =
                static_cast<uint64_t>(existing.encodeMsX100) * existing.samples +
                static_cast<uint64_t>(update.encodeMsX100) * update.samples * 2u;
            existing.encodeMsX100 = static_cast<uint32_t>(std::min<uint64_t>(
                total / (samples + update.samples), 4294967295ull));
            existing.samples = std::min(samples, 4000000000u);
            return;
        }
    }
    if (entries.size() >= kCapacityMaxEntries)
        entries.erase(entries.begin());
    entries.push_back(std::move(update));
}

struct CapacityGuardDecision {
    bool applyPresetOverride = false;
    std::string preset;  // replacement preset when applyPresetOverride
    const char* reason = "ok";
};

// One-machine summary used by the "Test my PC" action: what the last
// recordings measured for the resolved encoder. `entry` points into the
// caller's vector and stays valid only while it does.
struct CapacityEstimate {
    bool hasData = false;
    const EncoderCapacityEntry* entry = nullptr;
    double meanEncodeMs = 0.0;
    double sustainableFps = 0.0;
    bool fitsConfiguredFps = true;
};

inline CapacityEstimate EstimateCapacity(const std::vector<EncoderCapacityEntry>& entries,
                                         std::string_view encoder, uint32_t fps = 0) {
    CapacityEstimate estimate;
    for (const EncoderCapacityEntry& entry : entries) {
        if (entry.encoder != encoder || (fps != 0 && entry.fps != fps))
            continue;
        const uint64_t area = static_cast<uint64_t>(entry.width) * entry.height;
        const uint64_t bestArea =
            estimate.hasData ? static_cast<uint64_t>(estimate.entry->width) * estimate.entry->height : 0;
        if (!estimate.hasData || area > bestArea ||
            (area == bestArea && entry.samples > estimate.entry->samples)) {
            estimate.hasData = true;
            estimate.entry = &entry;
        }
    }
    if (estimate.hasData) {
        estimate.meanEncodeMs = estimate.entry->encodeMsX100 / 100.0;
        estimate.sustainableFps = estimate.meanEncodeMs > 0.0 ? 1000.0 / estimate.meanEncodeMs : 0.0;
        estimate.fitsConfiguredFps =
            fps == 0 || !EncodeOverrunsBudget(estimate.entry->encodeMsX100, static_cast<double>(fps));
    }
    return estimate;
}

// Chooses the preset the encoder should open with, given what previous
// recordings measured. `configuredPreset` is what the user's settings resolved
// to this time; the cache may move it down the ladder but never up.
inline CapacityGuardDecision SelectCapacityGuard(std::string_view encoder, uint32_t width, uint32_t height,
                                                 std::string_view configuredPreset, uint32_t fps,
                                                 const std::vector<EncoderCapacityEntry>& cache) {
    CapacityGuardDecision decision;
    std::string candidate(configuredPreset);
    for (int hop = 0; hop < 8; ++hop) {
        const EncoderCapacityEntry* entry = nullptr;
        for (const EncoderCapacityEntry& cached : cache) {
            if (SameEntry(cached, encoder, width, height, candidate, fps)) {
                entry = &cached;
                break;
            }
        }
        if (!entry || entry->samples < kCapacityMinSamples || !EncodeOverrunsBudget(entry->encodeMsX100, fps)) {
            // No evidence against this preset (or it fits): use it.
            break;
        }
        const std::string faster = NextFasterPreset(encoder, candidate);
        if (faster.empty()) {
            // Already the cheapest preset and it still overran. Keep it: the
            // alternative (dropping fps) is decided above this layer, and
            // emitting fewer frames than the configured rate is worse than a
            // slower preset running over budget.
            decision.reason = "cheapest_preset_still_overruns";
            break;
        }
        decision.applyPresetOverride = true;
        decision.preset = faster;
        decision.reason = "previous_recording_overran_budget";
        candidate = faster;
    }
    return decision;
}

}  // namespace ce::capture
