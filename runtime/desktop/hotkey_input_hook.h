#pragma once

#include <windows.h>

#include "common/config/config.h"

#include "common/overlay/hotkey_matcher.h"
#include "common/overlay/hotkey_delivery_target.h"

bool RegisterConfiguredHotkey(int hotkeyId, const AppConfig::HotkeyConfig& hotkey, const char* name);

void PublishHotkeyBindings(const AppConfig& config, const HotkeyOwnership& ownership);

bool StartHotkeyInputHook(HotkeyDeliveryTarget target);

void StopHotkeyInputHook();

HMODULE HotkeyInputHookModule();

bool IsHotkeyInputHookActive();

uint64_t GetHotkeyInputHookDeliveredCount();

void SetHotkeyInputHookCaptureSuspended(bool suspended);

void ReportHotkeyInputHookDiagnostics();
