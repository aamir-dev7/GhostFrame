#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace ce::media {

class ScopedAvOpenDebugCapture {
public:
    explicit ScopedAvOpenDebugCapture(size_t maxLines = 32);
    ~ScopedAvOpenDebugCapture();

    ScopedAvOpenDebugCapture(const ScopedAvOpenDebugCapture&) = delete;
    ScopedAvOpenDebugCapture& operator=(const ScopedAvOpenDebugCapture&) = delete;

    const std::vector<std::string>& Lines() const { return lines_; }
    size_t DroppedCount() const { return droppedCount_; }
    bool Empty() const { return lines_.empty(); }

    std::string LastLineTruncated(size_t maxChars = 160) const;

    static bool HasActiveCapture();
    static bool TryRecordForCurrentThread(const std::string& redactedLine);

private:
    ScopedAvOpenDebugCapture* previous_ = nullptr;
    size_t maxLines_ = 32;
    size_t droppedCount_ = 0;
    std::vector<std::string> lines_;
};

}
