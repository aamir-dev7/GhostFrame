#pragma once

#include "frame_submission.h"

namespace ce::media::submission::detail {

template <typename Promote, typename Discard>
void CompleteCandidate(const FrameSubmissionResultV1& result, bool originalAccepted,
                       Promote&& promote, Discard&& discard) {
    if (result.source == SourceDisposition::RetainForRetry)
        return;
    if (result.Accepted() && originalAccepted && result.output == SubmissionOutput::FreshSource)
        promote();
    else
        discard(result.Accepted());
}

}
