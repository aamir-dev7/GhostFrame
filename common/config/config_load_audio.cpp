#include "config_load_internal.h"

void LoadAudio(ConfigReader& reader, AppConfig& config) {
    // Per-source software gain. Device-agnostic: applied to the float mix, so
    // it works identically for USB/BT/HDMI/5.1 endpoints.
    auto ReadGain = [&reader](const char* section, const char* legacySection, AudioConfig& out) {
        const int volume = legacySection
                               ? reader.GetIntCompat(section, "volume", legacySection, "volume", 100)
                               : reader.GetInt(section, "volume", 100);
        out.volume = std::max(0, std::min(200, volume));
        out.muted = legacySection ? reader.GetBoolCompat(section, "muted", legacySection, "muted", false)
                                  : reader.GetBool(section, "muted", false);
    };
    AudioConfig sysAudio;
    std::string systemAudioEnabledStr = reader.GetStrCompat("SystemAudio", "enabled", "Audio", "enabled", "");
    bool systemAudioExplicitlySet = !systemAudioEnabledStr.empty();
    sysAudio.enabled = reader.GetBoolCompat("SystemAudio", "enabled", "Audio", "enabled", true);
    sysAudio.tracks = reader.GetIntListCompat("SystemAudio", "track", "Audio", "track", 1);
    sysAudio.device = reader.GetStrCompat("SystemAudio", "device", "Audio", "device", "");
    sysAudio.codec = reader.GetStrCompat("SystemAudio", "codec", "Audio", "codec", "flac");
    sysAudio.bitrate = reader.GetIntCompat("SystemAudio", "bitrate", "Audio", "bitrate", 320);
    sysAudio.sampleRate = NormalizeSampleRate(
        reader.GetStrCompat("SystemAudio", "sample_rate", "Audio", "sample_rate", "default"), "SystemAudio");
    sysAudio.bitDepth = reader.GetStrCompat("SystemAudio", "bit_depth", "Audio", "bit_depth", "default");
    sysAudio.downmix = reader.GetBoolCompat("SystemAudio", "downmix", "Audio", "downmix", false);
    ReadGain("SystemAudio", "Audio", sysAudio);
    sysAudio.captureLatencyMs = reader.GetFloatCompat("SystemAudio", "capture_latency_ms", "Audio", "capture_latency_ms",
                                               config.audioCaptureLatencyMs);
    sysAudio.sourceType = AudioConfig::SystemAudio;

    bool hasNumberedSystemAudio = false;
    for (int idx = 1; idx <= kMaxAudioSections && !hasNumberedSystemAudio; idx++) {
        char section[32];
        char legacySection[32];
        snprintf(section, sizeof(section), "SystemAudio.%d", idx);
        snprintf(legacySection, sizeof(legacySection), "Audio.%d", idx);
        hasNumberedSystemAudio = !reader.GetStrCompat(section, "enabled", legacySection, "enabled", "").empty();
    }

    bool addMainSystemAudio = (!hasNumberedSystemAudio) || systemAudioExplicitlySet;
    if (addMainSystemAudio && sysAudio.enabled) {
        config.audioSources.push_back(sysAudio);
    }

    for (int idx = 1; idx <= kMaxAudioSections; idx++) {
        char section[32];
        char legacySection[32];
        snprintf(section, sizeof(section), "SystemAudio.%d", idx);
        snprintf(legacySection, sizeof(legacySection), "Audio.%d", idx);
        std::string enabledStr = reader.GetStrCompat(section, "enabled", legacySection, "enabled", "");
        if (enabledStr.empty())
            continue;

        AudioConfig cfg;
        cfg.enabled = reader.GetBoolCompat(section, "enabled", legacySection, "enabled", false);
        cfg.device = reader.GetStrCompat(section, "device", legacySection, "device", "");
        cfg.tracks = reader.GetIntListCompat(section, "track", legacySection, "track", idx + 10);
        cfg.codec = reader.GetStrCompat(section, "codec", legacySection, "codec", sysAudio.codec.c_str());
        cfg.bitrate = reader.GetIntCompat(section, "bitrate", legacySection, "bitrate", sysAudio.bitrate);
        cfg.sampleRate = NormalizeSampleRate(
            reader.GetStrCompat(section, "sample_rate", legacySection, "sample_rate", sysAudio.sampleRate.c_str()), section);
        cfg.bitDepth = reader.GetStrCompat(section, "bit_depth", legacySection, "bit_depth", sysAudio.bitDepth.c_str());
        cfg.downmix = reader.GetBoolCompat(section, "downmix", legacySection, "downmix", sysAudio.downmix);
        ReadGain(section, legacySection, cfg);
        cfg.captureLatencyMs =
            reader.GetFloatCompat(section, "capture_latency_ms", legacySection, "capture_latency_ms", sysAudio.captureLatencyMs);
        cfg.sourceType = AudioConfig::SystemAudio;
        if (cfg.enabled)
            config.audioSources.push_back(cfg);
    }

    AudioConfig micAudio;
    micAudio.enabled = reader.GetBool("Microphone", "enabled", false);
    micAudio.device = reader.GetStr("Microphone", "device", "");
    micAudio.tracks = reader.GetIntList("Microphone", "track", 2);
    micAudio.codec = reader.GetStr("Microphone", "codec", sysAudio.codec.c_str());
    micAudio.bitrate = reader.GetInt("Microphone", "bitrate", sysAudio.bitrate);
    micAudio.sampleRate =
        NormalizeSampleRate(reader.GetStr("Microphone", "sample_rate", sysAudio.sampleRate.c_str()), "Microphone");
    micAudio.bitDepth = reader.GetStr("Microphone", "bit_depth", sysAudio.bitDepth.c_str());
    micAudio.downmix = reader.GetBool("Microphone", "downmix", sysAudio.downmix);
    ReadGain("Microphone", nullptr, micAudio);
    micAudio.noiseSuppression = reader.GetBool("Microphone", "noise_suppression", false);
    micAudio.captureLatencyMs = reader.GetFloat("Microphone", "capture_latency_ms", config.micCaptureLatencyMs);
    micAudio.sourceType = AudioConfig::Microphone;
    if (micAudio.enabled)
        config.audioSources.push_back(micAudio);

    for (int idx = 1; idx <= kMaxAudioSections; idx++) {
        char section[32];
        snprintf(section, sizeof(section), "Microphone.%d", idx);
        std::string enabledStr = reader.GetStr(section, "enabled", "");
        if (enabledStr.empty())
            continue;

        AudioConfig cfg;
        cfg.enabled = reader.GetBool(section, "enabled", false);
        cfg.device = reader.GetStr(section, "device", "");
        cfg.tracks = reader.GetIntList(section, "track", idx + 20);
        cfg.codec = reader.GetStr(section, "codec", micAudio.codec.c_str());
        cfg.bitrate = reader.GetInt(section, "bitrate", micAudio.bitrate);
        cfg.sampleRate = NormalizeSampleRate(reader.GetStr(section, "sample_rate", micAudio.sampleRate.c_str()), section);
        cfg.bitDepth = reader.GetStr(section, "bit_depth", micAudio.bitDepth.c_str());
        cfg.downmix = reader.GetBool(section, "downmix", micAudio.downmix);
        ReadGain(section, nullptr, cfg);
        cfg.noiseSuppression = reader.GetBool(section, "noise_suppression", micAudio.noiseSuppression);
        cfg.captureLatencyMs = reader.GetFloat(section, "capture_latency_ms", config.micCaptureLatencyMs);
        cfg.sourceType = AudioConfig::Microphone;
        if (cfg.enabled)
            config.audioSources.push_back(cfg);
    }

    std::set<int> shadowedLegacyAppAudio;
    int profileAudioOrdinal = 0;
    for (size_t profileIndex = 0; profileIndex < config.applicationProfiles.size(); ++profileIndex) {
        const ApplicationProfile& profile = config.applicationProfiles[profileIndex];
        if (profile.legacy)
            continue;
        ++profileAudioOrdinal;
        const char* profileSection = profile.section.c_str();
        const std::string profileAudioEnabled = reader.GetLiteralStr(profileSection, "audio_enabled", kMissingConfigValue);
        if (profileAudioEnabled == kMissingConfigValue)
            continue;

        int numericSuffix = 0;
        const size_t dot = profile.section.find('.');
        if (dot != std::string::npos && TryParseInt(profile.section.substr(dot + 1), numericSuffix) &&
            numericSuffix >= 1 && numericSuffix <= kMaxAudioSections) {
            shadowedLegacyAppAudio.insert(numericSuffix);
        } else {
            numericSuffix = 0;
        }

        AudioConfig appAudio;
        appAudio.enabled = reader.GetLiteralBool(profileSection, "audio_enabled", false);
        appAudio.processName = profile.target.pattern;
        const int specificity = ce::config::ProcessSelectorSpecificity(
            std::wstring_view(ce::utf8::ToWide(profile.target.pattern)));
        const size_t basenameStart = profile.target.pattern.find_last_of("\\/");
        const std::string basename = basenameStart == std::string::npos
                                         ? profile.target.pattern
                                         : profile.target.pattern.substr(basenameStart + 1);
        for (size_t otherIndex = 0; otherIndex < config.applicationProfiles.size(); ++otherIndex) {
            const ApplicationProfile& other = config.applicationProfiles[otherIndex];
            if (!other.target.HasProcess() || otherIndex == profileIndex)
                continue;
            const int otherSpecificity = ce::config::ProcessSelectorSpecificity(
                std::wstring_view(ce::utf8::ToWide(other.target.pattern)));
            if (otherSpecificity > specificity || (otherSpecificity == specificity && otherIndex > profileIndex)) {
                WhitelistEntry exclusion = other.target;
                if (!other.legacy)
                    exclusion.mode = MatchMode::kExact;
                WhitelistEntry possibleName = exclusion;
                const size_t separator = possibleName.pattern.find_last_of("\\/");
                if (separator != std::string::npos)
                    possibleName.pattern.erase(0, separator + 1);
                if (!MatchesProcessTarget(possibleName, ProcessTargetIdentity{basename, {}},
                                          IsProcessPathSelector(exclusion)))
                    continue;
                appAudio.processExclusions.push_back(std::move(exclusion));
            }
        }
        const int defaultTrack = numericSuffix > 0 ? numericSuffix + 2 : std::min(profileAudioOrdinal + 2, 255);
        appAudio.tracks = ParseIntList(reader.GetLiteralStr(profileSection, "audio_track", ""), profileSection,
                                       "audio_track", defaultTrack);
        appAudio.codec = reader.GetLiteralStr(profileSection, "audio_codec", sysAudio.codec.c_str());
        appAudio.bitrate = reader.GetLiteralInt(profileSection, "audio_bitrate", sysAudio.bitrate);
        appAudio.sampleRate = NormalizeSampleRate(
            reader.GetLiteralStr(profileSection, "audio_sample_rate", sysAudio.sampleRate.c_str()), profileSection);
        appAudio.bitDepth = reader.GetLiteralStr(profileSection, "audio_bit_depth", sysAudio.bitDepth.c_str());
        appAudio.downmix = reader.GetLiteralBool(profileSection, "audio_downmix", sysAudio.downmix);
        appAudio.volume = std::max(0, std::min(200, reader.GetLiteralInt(profileSection, "audio_volume", 100)));
        appAudio.muted = reader.GetLiteralBool(profileSection, "audio_muted", false);
        appAudio.captureLatencyMs =
            reader.GetLiteralFloat(profileSection, "audio_capture_latency_ms", config.audioCaptureLatencyMs);
        appAudio.sourceType = AudioConfig::AppAudio;

        if (appAudio.enabled && !appAudio.processName.empty()) {
            std::string trackList;
            for (size_t t = 0; t < appAudio.tracks.size(); ++t) {
                if (t)
                    trackList += ",";
                trackList += std::to_string(appAudio.tracks[t]);
            }
            ConfigLogInfo("Config: [%s] app-audio source process='%s' tracks=[%s]", profileSection,
                    appAudio.processName.c_str(), trackList.c_str());
            config.audioSources.push_back(appAudio);
        } else if (appAudio.enabled) {
            LogInvalidConfigBoundary(profileSection, "process", profile.target.windowName, "executable name");
        }
    }

    for (int appIdx = 1; appIdx <= kMaxAudioSections; appIdx++) {
        if (shadowedLegacyAppAudio.find(appIdx) != shadowedLegacyAppAudio.end())
            continue;
        char section[32];
        snprintf(section, sizeof(section), "AppAudio.%d", appIdx);

        std::string enabledStr = reader.GetStr(section, "enabled", "");
        if (enabledStr.empty())
            continue;

        AudioConfig appAudio;
        appAudio.enabled = reader.GetBool(section, "enabled", false);
        appAudio.processName = reader.GetStrUtf8(section, "process", "");
        const std::string processIdText = reader.GetStr(section, "process_id", "");
        uint32_t parsedProcessId = 0;
        if (!processIdText.empty() && !TryParseUInt32(processIdText, parsedProcessId, 10)) {
            LogInvalidConfigBoundary(section, "process_id", processIdText, "0");
            parsedProcessId = 0;
        }
        appAudio.processId = static_cast<DWORD>(parsedProcessId);
        appAudio.tracks = reader.GetIntList(section, "track", appIdx + 2);
        appAudio.codec = reader.GetStr(section, "codec", sysAudio.codec.c_str());
        appAudio.bitrate = reader.GetInt(section, "bitrate", sysAudio.bitrate);
        appAudio.sampleRate = NormalizeSampleRate(reader.GetStr(section, "sample_rate", sysAudio.sampleRate.c_str()), section);
        appAudio.bitDepth = reader.GetStr(section, "bit_depth", sysAudio.bitDepth.c_str());
        appAudio.downmix = reader.GetBool(section, "downmix", sysAudio.downmix);
        ReadGain(section, nullptr, appAudio);
        appAudio.captureLatencyMs = reader.GetFloat(section, "capture_latency_ms", config.audioCaptureLatencyMs);
        appAudio.sourceType = AudioConfig::AppAudio;

        {
            std::string literalProc = Trim(reader.Source().ReadValueUtf8(section, "process", ""));
            const bool sameProcessSelector = ce::utf8::EqualsOrdinalIgnoreCase(ce::utf8::ToWide(literalProc),
                                                                               ce::utf8::ToWide(appAudio.processName));
            if (!literalProc.empty() && !appAudio.processName.empty() && !sameProcessSelector) {
                ReportConfigDiagnostic(ConfigDiagnosticKind::kNotice, section, "process",
                                       "resolved to '" + appAudio.processName + "' but the section literal is '" +
                                           literalProc + "'; a per-process override rewrote the app-audio source");
                LogWarn(
                    "Config: [%s] process resolved to '%s' but section literal is '%s' "
                    "- a per-process override rewrote the app-audio source!",
                    section, appAudio.processName.c_str(), literalProc.c_str());
            }
        }

        if (appAudio.enabled && (!appAudio.processName.empty() || appAudio.processId != 0)) {
            std::string trackList;
            for (size_t t = 0; t < appAudio.tracks.size(); ++t) {
                if (t)
                    trackList += ",";
                trackList += std::to_string(appAudio.tracks[t]);

            }
            ConfigLogInfo("Config: [%s] app-audio source process='%s' processId=%lu tracks=[%s]", section,
                    appAudio.processName.empty() ? "-" : appAudio.processName.c_str(),
                    (unsigned long)appAudio.processId, trackList.c_str());
            config.audioSources.push_back(appAudio);
        }
    }

}
