#pragma once

#include "process_ipc.h"

#include <atomic>
#include <string>

extern std::atomic<uint64_t> g_pipeNameSequence;

bool IsValidCommand(uint16_t opcode);
bool ValidateOpcodePayload(const ProcessMessage& message);
bool IsResponseAllowed(ProcessCommand command, ProcessResponse response);
bool IsIpcMode(ProcessMode mode);

const wchar_t* ModeNameWide(ProcessMode mode);
const char* ModeName(ProcessMode mode);

std::wstring Utf8ToWide(const char* text);
std::wstring QuoteCommandLineArgument(const std::wstring& argument);

std::wstring NonceToHex(const ProcessChannelNonce& nonce);
bool FillNonce(ProcessChannelNonce& nonce);

struct PipeSecurity {
    SECURITY_ATTRIBUTES attributes{};
    PSECURITY_DESCRIPTOR descriptor = nullptr;

    ~PipeSecurity() {
        if (descriptor)
            LocalFree(descriptor);
    }
};
bool BuildPipeSecurity(PipeSecurity& security);

void CancelOverlapped(HANDLE pipe, OVERLAPPED& overlapped);

ProcessMessage BuildMessage(ProcessMessageKind kind, uint16_t opcode, ProcessMode senderMode, uint64_t sequence,
                            uint32_t senderPid, const ProcessChannelNonce& nonce, const char* payload);
