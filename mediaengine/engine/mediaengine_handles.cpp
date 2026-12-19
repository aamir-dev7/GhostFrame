#include "mediaengine_handles.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <iterator>
#include <mutex>
#include <vector>

#include "mediaengine.h"
#include "mediaengine_instance.h"

static_assert(sizeof(MediaEngineHandle) == 8, "a handle carries a 32-bit generation and a 32-bit slot number");

struct PipelineSlot {
    std::atomic<uint32_t> generation{0};
    std::atomic<uint32_t> pins{0};
    std::atomic<bool> retiring{false};
    MediaEngineInstance* instance = nullptr;
};

namespace {

constexpr uint32_t kMaxPipelines = 16;

PipelineSlot g_slots[kMaxPipelines];
std::mutex g_registryMutex;
std::condition_variable g_pinsReleased;
uint32_t g_lastGeneration[kMaxPipelines] = {};

thread_local MediaEngineLogRoute t_currentRoute;

struct ThreadHold {
    MediaEngineHandle handle;
    PipelineSlot* slot;
};
thread_local std::vector<ThreadHold> t_holds;

uint32_t SlotNumberOf(MediaEngineHandle handle) {
    return static_cast<uint32_t>(handle & 0xffffffffu);
}

uint32_t GenerationOf(MediaEngineHandle handle) {
    return static_cast<uint32_t>(handle >> 32);
}

MediaEngineHandle HandleOf(uint32_t slotNumber, uint32_t generation) {
    return (static_cast<MediaEngineHandle>(generation) << 32) | slotNumber;
}

void Unpin(PipelineSlot& slot) {
    if (slot.pins.fetch_sub(1) == 1 && slot.retiring.load()) {
        std::lock_guard<std::mutex> lock(g_registryMutex);
        g_pinsReleased.notify_all();
    }
}

PipelineSlot* PinPipeline(MediaEngineHandle handle) {
    const uint32_t slotNumber = SlotNumberOf(handle);
    const uint32_t generation = GenerationOf(handle);
    if (slotNumber == 0 || slotNumber > kMaxPipelines || generation == 0)
        return nullptr;
    PipelineSlot& slot = g_slots[slotNumber - 1];
    slot.pins.fetch_add(1);
    if (slot.generation.load() == generation)
        return &slot;
    Unpin(slot);
    return nullptr;
}

void LogRefusalOnce(MediaEngineHandle handle) {
    static std::atomic<bool> s_logged{false};
    if (s_logged.exchange(true))
        return;
    DLL_Log("[MediaEngine] Call refused: handle 0x%llx is zero, unknown or destroyed (later refusals are not logged)",
            static_cast<unsigned long long>(handle));
}

}

MediaEngineLogRoute CurrentMediaEngineLogRoute() {
    return t_currentRoute;
}

MediaEngineLogRouteScope::MediaEngineLogRouteScope(MediaEngineLogRoute route) : previous_(t_currentRoute) {
    t_currentRoute = route;
}

MediaEngineLogRouteScope::~MediaEngineLogRouteScope() {
    t_currentRoute = previous_;
}

MediaEngineLease::MediaEngineLease(MediaEngineHandle handle) : previousRoute_(t_currentRoute) {
    t_currentRoute = {};
    slot_ = PinPipeline(handle);
    if (slot_) {
        instance_ = slot_->instance;
        t_currentRoute = instance_->logRoute;
    } else {
        LogRefusalOnce(handle);
    }
}

MediaEngineLease::~MediaEngineLease() {
    t_currentRoute = previousRoute_;
    if (slot_)
        Unpin(*slot_);
}

MediaEngineInstance* HoldPipeline(MediaEngineHandle handle) {
    PipelineSlot* slot = PinPipeline(handle);
    if (!slot) {
        LogRefusalOnce(handle);
        return nullptr;
    }
    t_holds.push_back({handle, slot});
    return slot->instance;
}

MediaEngineInstance* HeldPipeline(MediaEngineHandle handle) {
    for (auto hold = t_holds.rbegin(); hold != t_holds.rend(); ++hold) {
        if (hold->handle == handle)
            return hold->slot->instance;
    }
    return nullptr;
}

void ReleasePipelineHold(MediaEngineHandle handle) {
    for (auto hold = t_holds.rbegin(); hold != t_holds.rend(); ++hold) {
        if (hold->handle != handle)
            continue;
        PipelineSlot* slot = hold->slot;
        t_holds.erase(std::next(hold).base());
        Unpin(*slot);
        return;
    }
}

MediaEngineHandle RegisterMediaEngineInstance(std::unique_ptr<MediaEngineInstance> instance) {
    std::lock_guard<std::mutex> lock(g_registryMutex);
    for (uint32_t index = 0; index < kMaxPipelines; ++index) {
        PipelineSlot& slot = g_slots[index];
        if (slot.generation.load() != 0 || slot.retiring.load())
            continue;
        if (++g_lastGeneration[index] == 0)
            ++g_lastGeneration[index];
        const uint32_t generation = g_lastGeneration[index];
        slot.instance = instance.release();
        slot.generation.store(generation);
        return HandleOf(index + 1, generation);
    }
    DLL_Log("[MediaEngine] Cannot create a pipeline: all %u handle slots are in use", kMaxPipelines);
    return 0;
}

std::unique_ptr<MediaEngineInstance> RetireMediaEngineInstance(MediaEngineHandle handle) {
    const uint32_t slotNumber = SlotNumberOf(handle);
    if (slotNumber == 0 || slotNumber > kMaxPipelines)
        return nullptr;
    PipelineSlot& slot = g_slots[slotNumber - 1];
    std::unique_lock<std::mutex> lock(g_registryMutex);
    uint32_t expected = GenerationOf(handle);
    if (expected == 0 || !slot.generation.compare_exchange_strong(expected, 0))
        return nullptr;
    slot.retiring.store(true);
    // Bounded: a pin that can never be released (e.g. HoldPipeline on one
    // thread, ReleasePipelineHold on another, or a thread that exited while
    // holding it) must not hang MediaEngine_Destroy forever. On timeout the
    // slot stays dead (generation was cleared) and the instance is leaked
    // rather than freed under a live user.
    const bool released = g_pinsReleased.wait_for(lock, std::chrono::seconds(10),
                                                  [&slot] { return slot.pins.load() == 0; });
    slot.retiring.store(false);
    if (!released) {
        DLL_Log("[MediaEngine] Retiring handle 0x%llX timed out with %u pin(s) still held; leaking the instance "
                "instead of waiting forever",
                static_cast<unsigned long long>(handle), slot.pins.load());
        return nullptr;
    }
    MediaEngineInstance* instance = slot.instance;
    slot.instance = nullptr;
    return std::unique_ptr<MediaEngineInstance>(instance);
}
