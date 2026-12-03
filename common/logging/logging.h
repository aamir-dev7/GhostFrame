#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include "common/ipc/shared_defs.h"

namespace ce::log {
class Sink;
std::shared_ptr<Sink> OpenSink(const std::string& path);
std::shared_ptr<Sink> CurrentSink();
class SinkScope {
public:
    explicit SinkScope(std::shared_ptr<Sink> sink);
    ~SinkScope();
    SinkScope(const SinkScope&) = delete;
    SinkScope& operator=(const SinkScope&) = delete;

private:
    std::shared_ptr<Sink> sink_;
    Sink* previous_;
};
}

void Log_Init(const std::string& filename, LogLevel level = LogLevel::Trace);
void Log_Shutdown();
void Log_SetLevel(LogLevel level);
LogLevel Log_GetLevel();
bool Log_IsEnabled(LogLevel level);
std::string Log_GetDirectory();

void Log(LogLevel level, const char* format, ...) __attribute__((format(printf, 2, 3)));
void LogInfo(const char* format, ...) __attribute__((format(printf, 1, 2)));
void LogError(const char* format, ...) __attribute__((format(printf, 1, 2)));
void LogDebug(const char* format, ...) __attribute__((format(printf, 1, 2)));
void LogWarn(const char* format, ...) __attribute__((format(printf, 1, 2)));

int64_t Log_GetQpcUs();
