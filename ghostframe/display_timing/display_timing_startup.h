#pragma once

#include <windows.h>
#include <evntrace.h>

namespace ce::display_timing_startup {

ULONG OpenSessionAndEnableProviders(TRACEHANDLE* session, const wchar_t* sessionName);

void LogStartupFailure(ULONG error);

}
