#pragma once

#include <string>

#include "common/config/config.h"

struct InjectorConfigState {
    AppConfig config;
    bool allowInjection = false;
};

struct OverlayVisibilityOverride {
    bool active = false;
    bool showOverlay = false;
};

InjectorConfigState BuildInjectorConfigState(const AppConfig& config);
bool ShouldRescanForConfigChange(const AppConfig& oldBaseConfig, const InjectorConfigState& oldState,
                                 const AppConfig& newBaseConfig, const InjectorConfigState& newState);
bool ShouldSuppressPseudoOverlayForInjectOverlayHandoff(bool injectOverlayPending, bool injectOverlayActive,
                                                        bool coexistWithInject = false);

bool ResolveOverlayVisibility(const OverlayVisibilityOverride& runtimeOverride, bool configuredShowOverlay);

OverlayVisibilityOverride ToggleOverlayVisibility(const OverlayVisibilityOverride& runtimeOverride,
                                                  bool configuredShowOverlay);

std::string ResolveActiveTargetProcessName(const std::string& lastPublishedTargetProcessName,
                                           const std::string& hookSourceProcessName);

AppConfig ResolveTargetConfig(const std::string& configPath, const AppConfig& baseConfig,
                              const std::string& targetProcessName, const std::string& targetProcessPath = "");

void ApplyOverlayVisibility(const OverlayVisibilityOverride& runtimeOverride, AppConfig& config);
