#include "config_load_internal.h"

void LoadWhitelist(ConfigReader& reader, AppConfig& config, bool& pseudoProcessListSet) {
    config.manualWhitelist.clear();
    config.gameWhitelist.clear();
    config.overlayWhitelist.clear();
    config.wgcWindowTitles.clear();
    config.profileWgcTargets.clear();
    config.profileDxgiDupTargets.clear();
    config.hasProcessPathSelectors = false;
    const ConfigSource& source = reader.Source();
    for (const char* key : {"startup_creator_hosts", "whitelist", "overlay_whitelist", "overlay-whitelist"})
        source.Declare("Injection", key);
    source.Declare("DesktopOverlay", "process_list");
    source.Declare("pseudo-overlay", "process_list");
    source.DeclareAnySection("wgc-window-detection");
    source.DeclareAnySection("wgc_window_detection");
    source.DeclareAnySection("streamline_dll_path");
    std::string cfgText;
    if (reader.Source().RawText(&cfgText)) {
        config.graphics.streamlineDllPathConfigured = false;
        std::stringstream mentionScan(cfgText);
        std::string mentionLine;
        while (std::getline(mentionScan, mentionLine)) {
            std::string trimmedMention = Trim(mentionLine);
            if (trimmedMention.empty() || trimmedMention[0] == ';' || trimmedMention[0] == '#' ||
                trimmedMention[0] == '[')
                continue;
            const size_t equals = trimmedMention.find('=');
            if (equals == std::string::npos)
                continue;
            std::string key = Trim(trimmedMention.substr(0, equals));
            std::transform(key.begin(), key.end(), key.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (key != "streamline_dll_path")
                continue;
            if (!Trim(trimmedMention.substr(equals + 1)).empty()) {
                config.graphics.streamlineDllPathConfigured = true;
                break;
            }
        }
        std::stringstream cfgFile(cfgText);
        std::string line;
        bool inInjection = false;
        bool inWhitelist = false;
        bool inOverlayWhitelist = false;
        bool inWgcWindowDetection = false;
        bool inPseudoOverlay = false;
        bool inPseudoProcessList = false;
        std::string pseudoProcessList;

        auto AddEntry = [&](const std::string& raw, std::vector<WhitelistEntry>& targetList) {
            WhitelistEntry entry = ParseEntry(raw);
            if (!entry.pattern.empty() || !entry.windowName.empty()) {
                if (std::find(targetList.begin(), targetList.end(), entry) == targetList.end()) {
                    targetList.push_back(entry);
                }
            }
        };

        while (std::getline(cfgFile, line)) {
            std::string trimmed = line;
            trimmed.erase(0, trimmed.find_first_not_of(" \t\r\n"));
            trimmed.erase(trimmed.find_last_not_of(" \t\r\n") + 1);

            if (trimmed.empty()) {
                if (inWhitelist)
                    inWhitelist = false;
                continue;
            }

            if (trimmed[0] == ';')
                continue;

            if (trimmed[0] == '[') {
                std::string sectionName = trimmed;
                std::transform(sectionName.begin(), sectionName.end(), sectionName.begin(),
                               [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                inInjection = (sectionName == "[injection]");
                inPseudoOverlay = (sectionName == "[desktopoverlay]" || sectionName == "[pseudo-overlay]");
                inWhitelist = false;
                inOverlayWhitelist = false;
                inWgcWindowDetection = false;
                inPseudoProcessList = false;
                continue;
            }

            if (trimmed.find("wgc-window-detection=") == 0 || trimmed.find("wgc_window_detection=") == 0) {
                size_t eqPos = trimmed.find('=');
                std::string rest = trimmed.substr(eqPos + 1);
                rest = Trim(rest);
                if (!rest.empty() && rest != "(" && rest != ")") {
                    std::stringstream ss(rest);
                    std::string item;
                    while (std::getline(ss, item, ',')) {
                        AddEntry(item, config.wgcWindowTitles);
                    }
                }
                inWhitelist = false;
                inOverlayWhitelist = false;
                inWgcWindowDetection = true;
            } else if (inWgcWindowDetection) {
                if (trimmed.find('=') != std::string::npos || trimmed == ")") {
                    inWgcWindowDetection = false;
                } else if (trimmed != "(") {
                    AddEntry(trimmed, config.wgcWindowTitles);
                }
            }

            if (inPseudoOverlay && trimmed.find("process_list=") == 0) {
                std::string rest = trimmed.substr(trimmed.find('=') + 1);
                rest = Trim(rest, " \t\r\n\"");
                if (rest == "(") {
                    inPseudoProcessList = true;
                    pseudoProcessList.clear();
                    pseudoProcessListSet = true;
                } else if (!rest.empty() && rest != ")") {
                    config.pseudoOverlay.processList = NormalizePseudoOverlayProcessList(rest);
                    pseudoProcessListSet = true;
                }
            } else if (inPseudoProcessList) {
                if (trimmed == ")" || trimmed.empty()) {
                    inPseudoProcessList = false;
                    if (!pseudoProcessList.empty()) {
                        config.pseudoOverlay.processList = NormalizePseudoOverlayProcessList(pseudoProcessList);
                    }

                } else if (trimmed.find('=') != std::string::npos) {
                    inPseudoProcessList = false;
                } else if (trimmed != "(") {
                    if (!pseudoProcessList.empty())
                        pseudoProcessList += "|";
                    pseudoProcessList += trimmed;
                }
            }

            if (inInjection) {
                if (trimmed.find("startup_creator_hosts=") == 0) {
                    config.startupCreatorHosts = Trim(trimmed.substr(22));
                } else if (trimmed.find("whitelist=") == 0) {
                    std::string rest = trimmed.substr(10);
                    rest = Trim(rest);
                    if (!rest.empty() && rest != "(" && rest != ")") {
                        std::stringstream ss(rest);
                        std::string item;
                        while (std::getline(ss, item, ',')) {
                            AddEntry(item, config.gameWhitelist);
                        }
                    }
                    inWhitelist = true;
                    inOverlayWhitelist = false;
                } else if (trimmed.find("overlay_whitelist=") == 0 || trimmed.find("overlay-whitelist=") == 0) {
                    size_t eqPos = trimmed.find('=');
                    std::string rest = trimmed.substr(eqPos + 1);
                    rest = Trim(rest);
                    if (!rest.empty() && rest != "(" && rest != ")") {
                        std::stringstream ss(rest);
                        std::string item;
                        while (std::getline(ss, item, ',')) {
                            AddEntry(item, config.overlayWhitelist);
                        }
                    }
                    inWhitelist = false;
                    inOverlayWhitelist = true;
                    inWgcWindowDetection = false;
                } else if (inWhitelist) {
                    if (trimmed.find('=') != std::string::npos || trimmed == ")") {
                        inWhitelist = false;
                    } else if (trimmed != "(") {
                        AddEntry(trimmed, config.gameWhitelist);
                    }
                } else if (inOverlayWhitelist) {
                    if (trimmed.find('=') != std::string::npos || trimmed == ")") {
                        inOverlayWhitelist = false;
                    } else if (trimmed != "(") {
                        AddEntry(trimmed, config.overlayWhitelist);
                    }
                }
            }
        }
    }

    config.manualWhitelist = config.gameWhitelist;

    for (const ApplicationProfile& profile : config.applicationProfiles) {
        if (profile.legacy)
            continue;
        RemoveOverlappingLegacyEntry(profile.target, config.gameWhitelist);
        RemoveOverlappingLegacyEntry(profile.target, config.overlayWhitelist);
        RemoveOverlappingLegacyEntry(profile.target, config.wgcWindowTitles);
    }

    for (const ApplicationProfile& profile : config.applicationProfiles) {
        WhitelistEntry injectionTarget = profile.target;
        if (!profile.legacy)
            injectionTarget.mode = MatchMode::kExact;
        if (profile.injectionMode == ApplicationInjectionMode::kCapture) {
            AddUniqueEntry(injectionTarget, config.gameWhitelist);
        } else if (profile.injectionMode == ApplicationInjectionMode::kOverlay) {
            AddUniqueEntry(injectionTarget, config.overlayWhitelist);
        }

        if (profile.videoCaptureExplicit && profile.resolvedVideoCapture == ApplicationVideoCapture::kWgc) {
            AddUniqueEntry(profile.target, config.profileWgcTargets);
            AddUniqueEntry(profile.target, config.wgcWindowTitles);
        } else if (profile.videoCaptureExplicit &&
                   profile.resolvedVideoCapture == ApplicationVideoCapture::kDxgiDup) {
            AddUniqueEntry(profile.target, config.profileDxgiDupTargets);
        }
    }

    if (config.captureMode == "game" && !config.captureTargetProcess.empty()) {
        WhitelistEntry targetEntry = ParseEntry(config.captureTargetProcess);
        if (!targetEntry.HasProcess())
            targetEntry.pattern = config.captureTargetProcess;
        targetEntry.mode = MatchMode::kExact;
        const ProcessTargetIdentity targetIdentity{targetEntry.pattern, {}};
        const ApplicationProfile* profile =
            FindApplicationProfileForProcessIdentity(config.applicationProfiles, targetIdentity, true);
        if (!profile || profile->injectionMode == ApplicationInjectionMode::kCapture) {
            AddUniqueEntry(targetEntry, config.gameWhitelist);
        }
    }

    const auto hasPathSelector = [](const std::vector<WhitelistEntry>& entries) {
        return std::any_of(entries.begin(), entries.end(),
                           [](const WhitelistEntry& entry) { return IsProcessPathSelector(entry); });
    };
    config.hasProcessPathSelectors =
        std::any_of(config.applicationProfiles.begin(), config.applicationProfiles.end(),
                    [](const ApplicationProfile& profile) { return IsProcessPathSelector(profile.target); }) ||
        hasPathSelector(config.gameWhitelist) || hasPathSelector(config.overlayWhitelist) ||
        hasPathSelector(config.profileWgcTargets) || hasPathSelector(config.profileDxgiDupTargets);
}
