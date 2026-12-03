#pragma once

#include <d3d11.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include "common/capture/recording_memory.h"
#include "mediaengine/engine/mediaengine_handles.h"
#include "mediaengine/video/encoder_auto_probe.h"
#include "mediaengine/video/encoder_texture_export.h"
#include "mediaengine/video/gpu_memory_breakdown.h"
#include "mediaengine/video/retained_yuv_converter.h"
#include "mediaengine/video/source_read_markers.h"

class MediaEngine;

class MediaEngineInstance {
public:
    MediaEngineInstance();
    ~MediaEngineInstance();
    MediaEngineInstance(const MediaEngineInstance&) = delete;
    MediaEngineInstance& operator=(const MediaEngineInstance&) = delete;

    ce::RecordingMemory recordingMemory;

    ce::media::EncoderTextureExport encoderTextures{recordingMemory};

    std::atomic<int64_t> lastVideoEncodeUs{0};
    std::atomic<int64_t> lastVideoFenceWaitUs{0};

    std::recursive_mutex apiMutex;

    std::recursive_mutex d3d11Mutex;

    ID3D11Device* sharedDevice = nullptr;
    ID3D11DeviceContext* sharedContext = nullptr;

    std::mutex retainedConverterMutex;
    uint64_t retainedConversionFailures = 0;
    RetainedYuvConverter retainedConverter;

    ce::gpu_memory::CaptureGpuGauges captureGauges;

    ce::media::SourceReadSequencer injectSourceReads;

    MediaEngineLogRoute logRoute;

    std::wstring roleHostPath;

    ce::media::AutoEncoderLastResolutions autoEncoderLastResolutions;

    std::unique_ptr<MediaEngine> engine;

    bool pendingAudioOnly = false;

    ID3D11Device* GetSharedDevice();

    void ReleaseSharedDevice();

    void ReleaseRetainedFrameConverter();
};
