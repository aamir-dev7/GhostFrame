#pragma once

#include <cstdint>
#include <string>

namespace ce::runtime_identity {

inline constexpr int kMaxAncestorHops = 3;

struct ProcessFacts {
    uint32_t pid = 0;
    uint64_t creationTime = 0;
    uint32_t parentPid = 0;
};

struct HostIdentity {
    uint32_t pid = 0;
    uint64_t creationTime = 0;
    std::wstring roleHostImage;
    std::wstring applicationImage;
};

enum class Relation : uint8_t {
    Unrelated,
    Host,
    Helper,
};

bool SameImage(const std::wstring& lhs, const std::wstring& rhs);

template <typename Lookup, typename ImageOf>
Relation Classify(const HostIdentity& host, uint32_t pid, Lookup&& lookup, ImageOf&& imageOf) {
    if (host.pid == 0 || pid == 0)
        return Relation::Unrelated;
    ProcessFacts current;
    const bool known = lookup(pid, &current);
    if (pid == host.pid) {
        const bool reused = known && host.creationTime != 0 && current.creationTime != 0 &&
                            current.creationTime != host.creationTime;
        return reused ? Relation::Unrelated : Relation::Host;
    }
    if (!known || host.roleHostImage.empty())
        return Relation::Unrelated;
    for (int hop = 0; hop < kMaxAncestorHops && current.parentPid != 0; ++hop) {
        if (current.parentPid == host.pid) {
            const bool hostPredates = host.creationTime == 0 || current.creationTime == 0 ||
                                      host.creationTime <= current.creationTime;
            return hostPredates && SameImage(imageOf(pid), host.roleHostImage) ? Relation::Helper
                                                                                : Relation::Unrelated;
        }
        ProcessFacts parent;
        if (!lookup(current.parentPid, &parent))
            return Relation::Unrelated;
        if (parent.creationTime != 0 && current.creationTime != 0 && parent.creationTime > current.creationTime)
            return Relation::Unrelated;
        current = parent;
    }
    return Relation::Unrelated;
}

template <typename Lookup, typename ImageOf>
bool OwnsWindows(const HostIdentity& host, uint32_t pid, Lookup&& lookup, ImageOf&& imageOf) {
    const Relation relation = Classify(host, pid, lookup, imageOf);
    if (relation == Relation::Helper)
        return true;
    if (relation != Relation::Host)
        return false;
    if (host.roleHostImage.empty())
        return true;
    const bool runsRoleHost = SameImage(imageOf(pid), host.roleHostImage);
    return runsRoleHost && (host.applicationImage.empty() || SameImage(host.roleHostImage, host.applicationImage));
}

void RegisterHost(uint32_t hostPid);
void RegisterHost(uint32_t hostPid, const std::wstring& roleHostImage);
void RegisterHost(uint32_t hostPid, const std::wstring& roleHostImage, const std::wstring& applicationImage);
HostIdentity RegisteredHost();
void ClearHostForTests();

Relation ClassifyAgainstRegisteredHost(uint32_t pid);
bool IsRegisteredRuntimeProcess(uint32_t pid);
bool OwnsRuntimeWindows(uint32_t pid);

}
