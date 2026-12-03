#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ce::capture_output {

class InFlightJournal {
public:
    explicit InFlightJournal(std::filesystem::path directory);

    static InFlightJournal ForThisUser();

    bool Add(const std::filesystem::path& staging) const;
    void Remove(const std::filesystem::path& staging) const;
    std::vector<std::filesystem::path> Entries() const;

    const std::filesystem::path& Directory() const { return directory_; }
    explicit operator bool() const { return !directory_.empty(); }

    std::filesystem::path EntryPath(const std::filesystem::path& staging) const;

private:
    std::filesystem::path directory_;
};

}
