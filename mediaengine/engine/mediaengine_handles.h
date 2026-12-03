#pragma once

#include <memory>
#include <utility>

#include "mediaengine/engine/mediaengine_abi.h"

class MediaEngineInstance;
struct PipelineSlot;

struct MediaEngineLogRoute {
    MediaEngineLogFn callback = nullptr;
    void* context = nullptr;
};

MediaEngineLogRoute CurrentMediaEngineLogRoute();

class MediaEngineLogRouteScope {
public:
    explicit MediaEngineLogRouteScope(MediaEngineLogRoute route);
    ~MediaEngineLogRouteScope();
    MediaEngineLogRouteScope(const MediaEngineLogRouteScope&) = delete;
    MediaEngineLogRouteScope& operator=(const MediaEngineLogRouteScope&) = delete;

private:
    MediaEngineLogRoute previous_;
};

class MediaEngineLease {
public:
    explicit MediaEngineLease(MediaEngineHandle handle);
    ~MediaEngineLease();
    MediaEngineLease(const MediaEngineLease&) = delete;
    MediaEngineLease& operator=(const MediaEngineLease&) = delete;

    explicit operator bool() const { return instance_ != nullptr; }
    MediaEngineInstance* get() const { return instance_; }
    MediaEngineInstance* operator->() const { return instance_; }
    MediaEngineInstance& operator*() const { return *instance_; }

private:
    MediaEngineInstance* instance_ = nullptr;
    PipelineSlot* slot_ = nullptr;
    MediaEngineLogRoute previousRoute_;
};

MediaEngineInstance* HoldPipeline(MediaEngineHandle handle);
MediaEngineInstance* HeldPipeline(MediaEngineHandle handle);
void ReleasePipelineHold(MediaEngineHandle handle);

MediaEngineHandle RegisterMediaEngineInstance(std::unique_ptr<MediaEngineInstance> instance);

std::unique_ptr<MediaEngineInstance> RetireMediaEngineInstance(MediaEngineHandle handle);

template <typename Body>
auto WithInheritedLogRoute(Body&& body) {
    return [route = CurrentMediaEngineLogRoute(), body = std::forward<Body>(body)]() mutable -> decltype(auto) {
        MediaEngineLogRouteScope scope(route);
        return body();
    };
}
