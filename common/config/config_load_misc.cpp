#include "config_load_internal.h"

void LoadDesktopOverlayAndHotkeys(ConfigReader& reader, AppConfig& config, bool pseudoProcessListSet) {
    config.pseudoOverlay.enabled = reader.GetBoolCompat("DesktopOverlay", "enabled", "pseudo-overlay", "enabled", false);
    config.pseudoOverlay.size =
        reader.GetBoundedIntCompat("DesktopOverlay", "size", "pseudo-overlay", "size", 30, 10, 200);
    config.pseudoOverlay.pad =
        reader.GetBoundedIntCompat("DesktopOverlay", "pad", "pseudo-overlay", "pad", 20, 0, 100);
    config.pseudoOverlay.pos = reader.GetBoundedIntCompat("DesktopOverlay", "pos", "pseudo-overlay", "pos", 0, 0, 3);
    config.pseudoOverlay.mode =
        reader.GetBoundedIntCompat("DesktopOverlay", "mode", "pseudo-overlay", "mode", 0, 0, 2);
    config.pseudoOverlay.alwaysRender =
        reader.GetBoolCompat("DesktopOverlay", "always_render", "pseudo-overlay", "always_render", false);
    config.pseudoOverlay.alwaysRenderOnlyWhenGame = reader.GetBoolCompat(
        "DesktopOverlay", "always_render_only_when_game", "pseudo-overlay", "always_render_only_when_game", false);
    config.pseudoOverlay.showEncoderOverloadWarn =
        reader.GetBoolCompat("DesktopOverlay", "show_encoder_overload_warnings", "pseudo-overlay",
                      "show_encoder_overload_warnings", true);
    config.pseudoOverlay.coexistWithInject =
        reader.GetBoolCompat("DesktopOverlay", "coexist_with_inject", "pseudo-overlay",
                      "coexist_with_inject", false);
    config.pseudoOverlay.foregroundAcquireGraceMs = reader.GetBoundedIntCompat(
        "DesktopOverlay", "foreground_acquire_grace_ms", "pseudo-overlay", "foreground_acquire_grace_ms", 2000, 0,
        10000);
    {
        if (!pseudoProcessListSet) {
            std::string procList =
                reader.GetStrCompat("DesktopOverlay", "process_list", "pseudo-overlay", "process_list", "");
            if (procList.size() > 2048)
                procList.resize(2048);
            config.pseudoOverlay.processList = NormalizePseudoOverlayProcessList(procList);
        } else if (config.pseudoOverlay.processList.size() > 2048) {
            config.pseudoOverlay.processList.resize(2048);
        }
    }

    std::string startStopKey = reader.GetStr("Hotkeys", "start_stop", "F9");
    config.hotkeyStartStop = ParseHotkey(startStopKey, "start_stop", "F9");

    if (config.hotkeyStartStop.vkey == 0) {
        config.hotkeyStartStop.vkey = VK_F9;
    }

    std::string toggleOverlayKey = reader.GetStr("Hotkeys", "toggle_overlay", "");
    config.hotkeyToggleOverlay = ParseHotkey(toggleOverlayKey, "toggle_overlay", "none");

    std::string screenshotKey = reader.GetStr("Hotkeys", "screenshot", "");
    config.hotkeyScreenshot = ParseHotkey(screenshotKey, "screenshot", "none");

    std::string audioOnlyKey = reader.GetStr("Hotkeys", "audio_only", "");
    config.hotkeyAudioOnly = ParseHotkey(audioOnlyKey, "audio_only", "none");

    std::string sideOverlayKey = reader.GetStr("Hotkeys", "side_overlay", "ALT+Z");
    config.hotkeySideOverlay = ParseHotkey(sideOverlayKey, "side_overlay", "ALT+Z");

    std::string saveReplayKey = reader.GetStr("Hotkeys", "save_replay", "ALT+F10");
    config.hotkeySaveReplay = ParseHotkey(saveReplayKey, "save_replay", "ALT+F10");

    std::string pauseResumeKey = reader.GetStr("Hotkeys", "pause_resume", "CTRL+P");
    config.hotkeyPauseResume = ParseHotkey(pauseResumeKey, "pause_resume", "CTRL+P");

    std::string regionShotKey = reader.GetStr("Hotkeys", "region_screenshot", "CTRL+SHIFT+S");
    config.hotkeyRegionScreenshot = ParseHotkey(regionShotKey, "region_screenshot", "CTRL+SHIFT+S");

    (void)0;

    config.screenshotDir = reader.GetStrCompat("Output", "screenshot_dir", "Screenshot", "screenshot_dir", "");
    config.screenshotColorSpace = Lowercase(Trim(reader.GetStr("Screenshot", "color_space", "both")));
    if (config.screenshotColorSpace != "auto" && config.screenshotColorSpace != "bt709" &&
        config.screenshotColorSpace != "both") {
        LogInvalidConfigBoundary("Screenshot", "color_space", config.screenshotColorSpace, "both");
        config.screenshotColorSpace = "both";
    }
}
