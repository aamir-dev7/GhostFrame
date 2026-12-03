#pragma once

#include "frame_submission_result.h"

namespace ce::media::detail {

template <typename Encode, typename Deferred, typename Commit>
FrameSubmissionResultV1 SubmitAndCommit(bool candidate, Encode&& encode, Deferred&& deferred, Commit&& commit) {
    if (!encode())
        return UnacceptedSubmission(deferred(), candidate);
    return commit();
}

template <typename Submit>
bool PublishSubmissionResult(FrameSubmissionResultV1* output, Submit&& submit) {
    if (!output || output->size != sizeof(FrameSubmissionResultV1))
        return false;
    *output = submit();
    return true;
}

}
