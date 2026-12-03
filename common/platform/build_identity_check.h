#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace ce::build_identity {

inline constexpr size_t kTextChars = 32;

struct Record {
    uint32_t size;
    uint32_t buildNumber;
    char version[kTextChars];
    char timestamp[kTextChars];
};
static_assert(sizeof(Record) == 72, "Record is part of the package-private binary contract");

using ExportFn = bool (*)(Record*);

inline constexpr const char* kMediaEngineExportName = "MediaEngine_GetBuildIdentity";

enum class Verdict : uint8_t {
    Match,
    ExportMissing,
    ExportRejected,
    SizeMismatch,
    BuildNumberMismatch,
    VersionMismatch,
    TimestampMismatch,
};

inline Record Request() noexcept {
    Record record{};
    record.size = sizeof(Record);
    return record;
}

Record Current() noexcept;

bool Publish(Record* out) noexcept;

Verdict Compare(const Record& host, const Record& module) noexcept;

Verdict CheckExport(ExportFn exportFn, const Record& host, Record* module = nullptr) noexcept;

const char* VerdictName(Verdict verdict) noexcept;

std::string Describe(const Record& record);

}
