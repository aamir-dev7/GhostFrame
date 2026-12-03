#pragma once

#include <string>

struct PseudoOverlayConfig {
    bool enabled = false;
    int size = 30;
    int pad = 20;
    int pos = 0;
    int mode = 0;
    bool alwaysRender = false;
    bool alwaysRenderOnlyWhenGame = false;
    bool showEncoderOverloadWarn = true;
    bool coexistWithInject = false;
    int foregroundAcquireGraceMs = 2000;
    std::string processList;
};
