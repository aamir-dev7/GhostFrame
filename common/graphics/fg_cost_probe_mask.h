#pragma once

#include <cstdint>

namespace ce::fg_cost_probe {

enum Bit : uint32_t {
    kBridgeTailOff = 0x1,
    kBreadcrumbsOff = 0x2,
    kBridgeOverlayOff = 0x4,
    kBridgeMirrorOff = 0x8,
    kEclPassthrough = 0x10,
    kPresentPassthrough = 0x20,
    kFfxBridgeOff = 0x40,
    kEclCallerModuleLookupOff = 0x80,
    kEclStreamlineUiHooksOff = 0x100,
    kEclStartupBlockOff = 0x200,
    kEclClassificationOff = 0x400,
    kEclDiagnosticsOff = 0x800,
    kEclQueueRegistrationOff = 0x1000,
    kQueueVTableHookOff = 0x2000,
    kQueueDevicePublishOff = 0x4000,
    kQueueAdoptionOff = 0x8000,
    kSamplerDeviceHooksOff = 0x10000,
    kBridgeGeneratedFrameOverlayOff = 0x20000,
    kDisplayTimingEtwOff = 0x40000,
};

inline uint32_t ParseMask(const char* text) {
    if (!text) {
        return 0;
    }
    while (*text == ' ' || *text == '\t') {
        ++text;
    }
    uint32_t base = 10;
    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        text += 2;
    }
    if (*text == '\0') {
        return 0;
    }
    uint64_t value = 0;
    for (const char* c = text; *c != '\0'; ++c) {
        uint32_t digit = 0;
        if (*c >= '0' && *c <= '9') {
            digit = static_cast<uint32_t>(*c - '0');
        } else if (base == 16 && *c >= 'a' && *c <= 'f') {
            digit = static_cast<uint32_t>(*c - 'a') + 10;
        } else if (base == 16 && *c >= 'A' && *c <= 'F') {
            digit = static_cast<uint32_t>(*c - 'A') + 10;
        } else {
            return 0;
        }
        if (digit >= base) {
            return 0;
        }
        value = value * base + digit;
        if (value > 0xFFFFFFFFull) {
            return 0;
        }
    }
    return static_cast<uint32_t>(value);
}

}
