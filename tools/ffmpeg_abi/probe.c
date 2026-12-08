#include <stddef.h>
#include <stdio.h>
#include "libavformat/avformat.h"
#include "libavcodec/avcodec.h"
#include "libavutil/frame.h"
#include "libswscale/swscale.h"
#include "libswresample/swresample.h"
#include "libavutil/pixdesc.h"
#include "libavutil/hwcontext.h"
#define O(T, f) printf("  %-28s %zu\n", #T "." #f, offsetof(T, f))
int main(void) {
    printf("versions lavf %d lavc %d lavu %d sws %d swr %d\n", LIBAVFORMAT_VERSION_MAJOR, LIBAVCODEC_VERSION_MAJOR, LIBAVUTIL_VERSION_MAJOR,
           LIBSWSCALE_VERSION_MAJOR, LIBSWRESAMPLE_VERSION_MAJOR);
    O(AVFormatContext, nb_streams); O(AVFormatContext, streams); O(AVFormatContext, start_time); O(AVFormatContext, duration);
    O(AVStream, time_base); O(AVStream, start_time); O(AVStream, duration); O(AVStream, nb_frames); O(AVStream, avg_frame_rate);
    O(AVStream, r_frame_rate); O(AVStream, codecpar);
    O(AVCodecParameters, codec_type); O(AVCodecParameters, codec_id); O(AVCodecParameters, width); O(AVCodecParameters, height);
    O(AVCodecParameters, sample_rate); O(AVCodecParameters, ch_layout);
    O(AVPacket, pts); O(AVPacket, dts); O(AVPacket, stream_index); O(AVPacket, flags);
    O(AVFrame, data); O(AVFrame, linesize); O(AVFrame, width); O(AVFrame, height); O(AVFrame, nb_samples); O(AVFrame, format);
    O(AVFrame, pts); O(AVFrame, best_effort_timestamp); O(AVFrame, sample_rate); O(AVFrame, ch_layout);
    O(AVPixFmtDescriptor, flags);
    O(AVCodecContext, hw_device_ctx);
    O(AVCodecHWConfig, pix_fmt); O(AVCodecHWConfig, methods); O(AVCodecHWConfig, device_type);
    printf("  const AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX %d AV_HWDEVICE_TYPE_NONE %d\n", AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX,
           AV_HWDEVICE_TYPE_NONE);
    printf("  sizeof.AVChannelLayout %zu\n", sizeof(AVChannelLayout));
    printf("  const AV_PIX_FMT_FLAG_ALPHA %d\n", (int)AV_PIX_FMT_FLAG_ALPHA);
    printf("  const AV_PIX_FMT_BGRA %d AV_PIX_FMT_NONE %d AVMEDIA_TYPE_VIDEO %d AVMEDIA_TYPE_AUDIO %d AV_SAMPLE_FMT_FLT %d\n", AV_PIX_FMT_BGRA,
           AV_PIX_FMT_NONE, AVMEDIA_TYPE_VIDEO, AVMEDIA_TYPE_AUDIO, AV_SAMPLE_FMT_FLT);
    printf("  const AVSEEK_FLAG_BACKWARD %d AVERROR_EOF %d EAGAIN %d SWS_BILINEAR %d AV_TIME_BASE %d AV_NOPTS_VALUE %lld\n", AVSEEK_FLAG_BACKWARD,
           AVERROR_EOF, AVERROR(EAGAIN), SWS_BILINEAR, AV_TIME_BASE, (long long)AV_NOPTS_VALUE);
    return 0;
}
