#pragma once

#include <windows.h>
#include <memory>
#include <vector>

#include "common/config/config.h"
#include "common/ipc/shared_defs.h"
#include "runtime/desktop/pseudo_overlay.h"

namespace ce::runtime {

std::vector<PseudoOverlayApplicationConfig> ResolveDesktopOverlayProfiles(const AppConfig& config);

bool DesktopOverlayRequired(const AppConfig& config, const std::vector<PseudoOverlayApplicationConfig>& profiles);

class DesktopOverlay {
public:
    explicit DesktopOverlay(HINSTANCE windowModule);
    ~DesktopOverlay();
    DesktopOverlay(const DesktopOverlay&) = delete;
    DesktopOverlay& operator=(const DesktopOverlay&) = delete;

    bool Apply(const AppConfig& config, const char* reason);

    void OnStartIntent(RecordingStartIntent intent);
    void OnFinalizing();
    void BeginCapture();
    void EndCapture(bool saved);

    void Stop();
    bool Active() const;

#ifdef CE_UNIT_TESTS
    PseudoOverlay* OverlayForTesting() const {
        return overlay_.get();
    }
#endif

private:
    HINSTANCE windowModule_ = nullptr;
    std::unique_ptr<PseudoOverlay> overlay_;
    RecordingStartIntent startIntent_ = RecordingStartIntent::Idle;
};

}
