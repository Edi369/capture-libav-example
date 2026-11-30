#define COBJMACROS
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <mmsystem.h>
#include <d3d11.h>
#include <stdint.h>
#include <stdio.h>

#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/avutil.h"
#include "libavutil/time.h"
#include "libswscale/swscale.h"

#include "thread.h"
#include "screen_capture.h"

int fps = 60;
int duration = 10;

int width = 0;
int height = 0;

ScreenCapture* screen_capture;

AVFormatContext* fmt_ctx;
AVStream* stream;
AVCodec* codec;
AVCodecContext* ctx;
AVPacket* pkt;
// AVFrame *frame;
SwsContext* ctx_sws_context;

int64_t started_time;

static void encode(AVCodecContext* enc_ctx, AVFormatContext* format_ctx, const AVStream* stream, AVFrame* frame,
                   AVPacket* pkt)
{
    int ret;

    ret = avcodec_send_frame(enc_ctx, frame);

    if (ret < 0)
    {
        fprintf(stderr, "Error sending a frame for encoding\n");
        exit(1);
    }

    while (ret >= 0)
    {
        ret = avcodec_receive_packet(enc_ctx, pkt);

        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
            return;
        if (ret < 0)
        {
            fprintf(stderr, "Error during encoding\n");
            exit(1);
        }

        av_packet_rescale_ts(
            pkt,
            enc_ctx->time_base,
            stream->time_base
        );

        pkt->stream_index = stream->index;

        ret = av_interleaved_write_frame(format_ctx, pkt);
    }
}

void capture(ThreadData* data)
{
    double target_time = 1.0 / fps;
    int64_t target_time_time_base = (int64_t)(target_time * AV_TIME_BASE);

    while (!data->should_stop)
    {
        timeBeginPeriod(1);

        int64_t started_time_capture = av_gettime_relative();

        screen_capture_lock(screen_capture);
        screen_capture_capture_vram(screen_capture);
        screen_capture_unlock(screen_capture);

        int64_t processed_time = av_gettime_relative() - started_time_capture;
        int64_t sleep = target_time_time_base - processed_time;

        if (sleep > 0)
            av_usleep(sleep);

        timeEndPeriod(1);
    }
}

void encoder(ThreadData* data)
{
    while (!data->should_stop)
    {
        WaitForSingleObject(screen_capture->frame_ready_event, 16);

        screen_capture_lock(screen_capture);

        FrameQueue* frame_queue = &screen_capture->frame_queue;
        if (frame_queue->state != FrameReady)
            goto finishe;

        frame_queue->state = FrameBusy;

        int ret = av_frame_make_writable(frame_queue->frame);
        if (ret < 0)
        {
            fprintf(stderr, "Could not allocate the video frame data\n");
            goto finishe;
        }

        frame_queue->frame->pts = av_gettime_relative() - started_time;

        encode(ctx, fmt_ctx, stream, frame_queue->frame, pkt);

        frame_queue->state = FrameFree;
        if (frame_queue->frame)
            av_frame_free(&frame_queue->frame);

    finishe:
        screen_capture_unlock(screen_capture);
    }
}

void writer(ThreadData* data)
{
    // while (!data->should_stop)
    // {
    // }
}

int main()
{
    printf("starting.\n");

    screen_capture = screen_capture_init(0);
    screen_capture_link_ffmpeg(screen_capture);

    width = screen_capture->width;
    height = screen_capture->height;

    avformat_alloc_output_context2(
        &fmt_ctx,
        nullptr,
        "mp4",
        "test.mp4"
    );

    stream = avformat_new_stream(fmt_ctx, nullptr);

    // codec = (AVCodec*)avcodec_find_encoder_by_name("libx264");
    codec = (AVCodec*)avcodec_find_encoder_by_name("h264_nvenc");

    ctx = avcodec_alloc_context3(codec);

    pkt = av_packet_alloc();

    ctx->hw_frames_ctx = screen_capture->hw_frames_ref;

    ctx->bit_rate = width * height * 4;
    ctx->width = width;
    ctx->height = height;

    ctx->time_base = (AVRational){.num = 1,   .den = AV_TIME_BASE};
    ctx->framerate = (AVRational){.num = fps, .den = 1};

    ctx->gop_size = fps * 5;
    ctx->max_b_frames = 0;
    ctx->pix_fmt = AV_PIX_FMT_D3D11;
    // ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    // ctx->hw_frames_ctx = av_buffer_ref(frames);

    int ret;

    ret = avcodec_open2(ctx, codec, nullptr);
    if (ret < 0)
    {
        fprintf(stderr, "Could not open codec: %s\n", av_err2str(ret));
        exit(1);
    }

    avcodec_parameters_from_context(stream->codecpar, ctx);
    stream->time_base = ctx->time_base;

    avio_open(&fmt_ctx->pb, "test.mp4", AVIO_FLAG_WRITE);
    ret = avformat_write_header(fmt_ctx, nullptr);
    if (ret < 0)
    {
        fprintf(stderr, "Could not write container header\n");
        exit(1);
    }

    // frame = av_frame_alloc();
    // frame->format = ctx->pix_fmt;
    // frame->width = ctx->width;
    // frame->height = ctx->height;

    // ret = av_frame_get_buffer(frame, 0);
    if (ret < 0)
    {
        fprintf(stderr, "Could not allocate the video frame data\n");
        exit(1);
    }

    ctx_sws_context = sws_getContext(width, height, AV_PIX_FMT_BGRA,
                                     ctx->width, ctx->height, AV_PIX_FMT_YUV420P,
                                     SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);

    started_time = av_gettime_relative();

    Thread* thread_capture = thread_create("capture");
    thread_run(thread_capture, capture, nullptr);

    Thread* thread_encoder = thread_create("encoder");
    thread_run(thread_encoder, encoder, nullptr);

    // Thread* thread_writer = thread_create("writer");
    // thread_run(thread_writer, writer, nullptr);

    Sleep(duration * 1000);

    printf("stoping.\n");

    thread_stop(thread_capture);
    thread_stop(thread_encoder);
    // thread_stop(thread_writer);

    // printf("waiting.\n");

    printf("[capture] waiting.\n");
    thread_wait(thread_capture);
    printf("[encoder] waiting.\n");
    thread_wait(thread_encoder);
    // thread_wait(thread_writer);

    printf("finished.\n");

    thread_free(thread_capture);
    thread_free(thread_encoder);
    // thread_free(thread_writer);

    encode(ctx, fmt_ctx, stream, nullptr, pkt);

    av_write_trailer(fmt_ctx);

    avio_closep(&fmt_ctx->pb);

    avformat_free_context(fmt_ctx);

    avcodec_free_context(&ctx);
    av_packet_free(&pkt);

    screen_capture_free(screen_capture);

    return 0;
}
