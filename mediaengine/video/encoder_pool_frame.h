#pragma once

extern "C" {
#include <libavutil/buffer.h>
#include <libavutil/frame.h>
#include <libavutil/hwcontext.h>
}

namespace ce::media {

inline int GetEncoderPoolFrame(AVBufferRef* framesCtx, AVFrame* frame) {
    av_buffer_unref(&frame->hw_frames_ctx);
    return av_hwframe_get_buffer(framesCtx, frame, 0);
}

}
