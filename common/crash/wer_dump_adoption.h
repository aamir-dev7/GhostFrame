#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ce::wer_dump_adoption {

std::vector<std::wstring> ResolveLocalDumpSearchDirectories(const char* imageFileName);

bool TryAdoptLocalDump(const char* imageFileName, DWORD processId, const std::string& sessionDumpDirectory,
                       std::string* outAdoptedPath, std::string* outSourcePath, uint64_t* outSizeBytes);

bool SessionDirectoryHasDumpForProcess(const std::string& sessionDumpDirectory, DWORD processId);

size_t PurgeInertGhostFrameLocalDumpsRegistration(const std::string& ghostFrameLogsRoot);

}
