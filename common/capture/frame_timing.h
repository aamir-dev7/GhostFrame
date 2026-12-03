#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>

class FramePacer {
public:
    void Init(double fps, int64_t qpcFreq = 0) {
        this->targetFps = fps;
        if (qpcFreq == 0) {
            LARGE_INTEGER freq;
            QueryPerformanceFrequency(&freq);
            this->qpcFrequency = freq.QuadPart;
        } else {
            this->qpcFrequency = qpcFreq;
        }

        if (fps > 0) {
            targetIntervalTicks = qpcFrequency / fps;
        } else {
            targetIntervalTicks = 0;
        }

        frameCount.store(0, std::memory_order_relaxed);
        startTimeTicks.store(0, std::memory_order_relaxed);
        initialized.store(true, std::memory_order_release);
    }

    void Start() {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        startTimeTicks.store(now.QuadPart, std::memory_order_release);
        frameCount.store(0, std::memory_order_relaxed);
    }

    int64_t GetNextPtsMs(int64_t captureTimestampUs = -1) {
        if (!initialized.load(std::memory_order_acquire))
            return 0;

        int64_t pts;

        if (captureTimestampUs >= 0) {
            int64_t captureTicksRelative = (captureTimestampUs * qpcFrequency) / 1000000;
            pts = (captureTicksRelative * 1000) / qpcFrequency;
        } else if (targetFps > 0) {
            uint64_t count = frameCount.load(std::memory_order_relaxed);
            pts = static_cast<int64_t>(static_cast<double>(count) * 1000.0 / targetFps);
        } else {
            LARGE_INTEGER now;
            QueryPerformanceCounter(&now);
            int64_t start = startTimeTicks.load(std::memory_order_acquire);
            int64_t elapsed = now.QuadPart - start;
            pts = (elapsed * 1000) / qpcFrequency;
        }

        frameCount.fetch_add(1, std::memory_order_relaxed);
        return pts;
    }

    int64_t GetNextPtsInTimebase(int timebaseNum, int timebaseDen, int64_t captureTimestampUs = -1) {
        if (!initialized.load(std::memory_order_acquire) || timebaseDen == 0)
            return 0;

        int64_t ptsMs = GetNextPtsMs(captureTimestampUs);
        return (ptsMs * timebaseDen) / (1000 * timebaseNum);
    }

    uint64_t GetFrameCount() const {
        return frameCount.load(std::memory_order_relaxed);
    }

    int64_t GetElapsedMs() const {
        int64_t start = startTimeTicks.load(std::memory_order_acquire);
        if (!initialized.load(std::memory_order_acquire) || start == 0)
            return 0;
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        int64_t elapsed = now.QuadPart - start;
        return (elapsed * 1000) / qpcFrequency;
    }

    bool ShouldCaptureFrame() const {
        if (!initialized.load(std::memory_order_acquire) || targetIntervalTicks == 0)
            return true;

        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        int64_t start = startTimeTicks.load(std::memory_order_acquire);
        int64_t elapsed = now.QuadPart - start;
        int64_t expectedFrames = elapsed / targetIntervalTicks;

        return expectedFrames >= static_cast<int64_t>(frameCount.load(std::memory_order_relaxed));
    }

    double GetTargetFps() const {
        return targetFps;
    }

    void Reset() {
        frameCount.store(0, std::memory_order_relaxed);
        startTimeTicks.store(0, std::memory_order_release);
    }

private:
    double targetFps = 0;
    int64_t qpcFrequency = 0;
    int64_t targetIntervalTicks = 0;
    std::atomic<int64_t> startTimeTicks{0};
    std::atomic<uint64_t> frameCount{0};
    std::atomic<bool> initialized{false};
};

inline bool PrecisionSleep(int64_t microseconds) {
    if (microseconds <= 0)
        return true;

    struct ThreadTimer {
        HANDLE handle = INVALID_HANDLE_VALUE;
        ThreadTimer() {
            handle = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
            if (handle == INVALID_HANDLE_VALUE)
                handle = CreateWaitableTimerW(NULL, TRUE, NULL);
        }
        ~ThreadTimer() {
            if (handle != INVALID_HANDLE_VALUE)
                CloseHandle(handle);
        }
    };
    thread_local ThreadTimer s_timer;
    HANDLE timer = s_timer.handle;

    if (timer == INVALID_HANDLE_VALUE) {
        Sleep((DWORD)(microseconds / 1000));
        return true;
    }

    LARGE_INTEGER dueTime;
    dueTime.QuadPart = -(microseconds * 10);

    if (SetWaitableTimer(timer, &dueTime, 0, NULL, NULL, FALSE)) {
        WaitForSingleObject(timer, INFINITE);
    }

    return true;
}
