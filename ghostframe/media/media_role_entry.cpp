#include "media_main_internal.h"

#include <memory>

#include "ghostframe/roles/role_entries.h"
#include "media_role_context.h"

namespace ce::role {
namespace {

int RunBoundSession(RoleContext& context, const AppConfig& config, MediaSessionState& session) {
    session.recordingId = context.recordingId;
    session.logSink = context.logSink;
    session.ownsProcess = context.ownsProcess;
    session.processTuning = context.processTuning;
    MediaSessionBinding binding(session);
    return MediaProcessSession(context).Run(config);
}

}

int RunMediaRole(RoleContext& context, const AppConfig& config) {
    if (!context.channel) {
        LogError("[Media] No command channel; the media role cannot run");
        ce::media_role::ReleaseRoleOwnedHandles(context.resultSlotHandle, context.latencyChannelHandle);
        return 1;
    }
    if (context.packageDir.empty()) {
        LogError("[Media] No package directory; refusing to run the media role");
        ce::media_role::ReleaseRoleOwnedHandles(context.resultSlotHandle, context.latencyChannelHandle);
        return 1;
    }
    if (context.ownsProcess) {
        static MediaSessionState processSession;
        static MediaProcessDefaultScope processDefault(processSession);
        return RunBoundSession(context, config, processSession);
    }
    auto session = std::make_unique<MediaSessionState>();
    return RunBoundSession(context, config, *session);
}

}
