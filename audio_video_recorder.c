#define COBJMACROS
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <mmsystem.h>
#include <d3d11.h>
#include <stdint.h>
#include <stdio.h>

#include "audio_capture.h"
#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/avutil.h"
#include "libavutil/time.h"
#include "libswscale/swscale.h"

#include "thread.h"
#include "screen_capture.h"
#include "audio_capture.h"

int fps = 60;
int duration = 30;

int width = 0;
int height = 0;

ScreenCapture *screen_capture;
AudioCapture *audio_capture;

AVFormatContext* fmt_ctx;

AVStream *video_stream;
AVCodec *video_codec;
AVCodecContext *video_codec_ctx;

AVPacket* video_pkt;

AVStream *audio_stream;
AVCodec *audio_codec;
AVCodecContext *audio_codec_ctx;
AVFrame *audio_frame;

AVPacket* audio_pkt;

int64_t started_time;

CRITICAL_SECTION cs_encode;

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

        // ret = av_interleaved_write_frame(format_ctx, pkt);
        av_write_frame(fmt_ctx, pkt);

        av_packet_unref(pkt);
    }
}

// void capture(ThreadData* data)
// {
    // double target_time = 1.0 / fps;
    // int64_t target_time_time_base = (int64_t)(target_time * AV_TIME_BASE);

    // while (!data->should_stop)
    // {
        // // timeBeginPeriod(1);
        //
        // // int64_t started_time_capture = av_gettime_relative();
        //
        // screen_capture_lock(screen_capture);
        // screen_capture_capture_vram(screen_capture);
        // screen_capture_unlock(screen_capture);
        //
        // int64_t processed_time = av_gettime_relative() - started_time_capture;
        // int64_t sleep = target_time_time_base - processed_time;
        //
        // if (sleep > 0)
        //     av_usleep(sleep);
        //
        // timeEndPeriod(1);
    // }
// }

void video_encoder(ThreadData* data)
{
    int64_t target_frame_us = av_rescale_q(1,
        (AVRational){1, fps},
        (AVRational){1, AV_TIME_BASE});

    int64_t next_frame = started_time;

    while (!data->should_stop)
    {
        screen_capture_capture_vram(screen_capture);

        screen_capture_lock(screen_capture);

        AVFrame *frame = screen_capture->frame;

        frame->pts = av_gettime_relative() - started_time;

        EnterCriticalSection(&cs_encode);
            encode(video_codec_ctx, fmt_ctx, video_stream, frame, video_pkt);
        LeaveCriticalSection(&cs_encode);

        next_frame += target_frame_us;
        int64_t sleep_time = next_frame - av_gettime_relative();

        if (sleep_time > 0)
        {
            timeBeginPeriod(1);
            av_usleep(sleep_time);
            timeEndPeriod(1);
        } else
        {
            next_frame = av_gettime_relative();
        }

    end:
        screen_capture_unlock(screen_capture);
    }
}

void audio_encoder(ThreadData* data)
{
    int64_t next_pts = 0;

    while (!data->should_stop)
    {
        unsigned int packetLength = 0;
        IAudioCaptureClient_GetNextPacketSize(audio_capture->pCaptureClient, &packetLength);

        while (packetLength > 0)
        {
            byte* pData = nullptr;
            int numFramesAvailable = 0;
            unsigned long flags = 0;

            IAudioCaptureClient_GetBuffer(audio_capture->pCaptureClient, &pData, (unsigned int*)&numFramesAvailable, &flags, nullptr, nullptr);

            int out_samples = (int)av_rescale_rnd(
                swr_get_delay(audio_capture->swr_ctx, audio_capture->pwfx->nSamplesPerSec) + numFramesAvailable,
                audio_capture->sample_rate,
                audio_capture->pwfx->nSamplesPerSec,
                AV_ROUND_UP
            );

            out_samples = swr_convert(audio_capture->swr_ctx, audio_capture->samples, out_samples, (const byte**)&pData, numFramesAvailable);

            av_audio_fifo_write(audio_capture->fifo, (void**)audio_capture->samples, out_samples);
            IAudioCaptureClient_ReleaseBuffer(audio_capture->pCaptureClient, numFramesAvailable);

            IAudioCaptureClient_GetNextPacketSize(audio_capture->pCaptureClient, &packetLength);
        }

        av_frame_make_writable(audio_frame);

        if (av_audio_fifo_size(audio_capture->fifo) >= audio_capture->frame_size)
        {
            while (av_audio_fifo_size(audio_capture->fifo) >= audio_capture->frame_size)
            {
                av_audio_fifo_read(audio_capture->fifo, (void**)audio_frame->data, audio_capture->frame_size);

                audio_frame->pts = next_pts;

                EnterCriticalSection(&cs_encode);
                    encode(audio_codec_ctx, fmt_ctx, audio_stream, audio_frame, audio_pkt);
                LeaveCriticalSection(&cs_encode);

                next_pts += audio_frame->nb_samples;
            }
        } else
        {
            av_samples_set_silence(audio_frame->data, 0, audio_capture->frame_size, audio_capture->ch_layout.nb_channels, audio_capture->sample_fmt);

            audio_frame->pts = next_pts;

            EnterCriticalSection(&cs_encode);
                encode(audio_codec_ctx, fmt_ctx, audio_stream, audio_frame, audio_pkt);
            LeaveCriticalSection(&cs_encode);

            next_pts += audio_frame->nb_samples;
        }

        int64_t due = started_time + av_rescale_q(next_pts,
            audio_codec_ctx->time_base,
            (AVRational){1, AV_TIME_BASE});
        int64_t sleep_time = due - av_gettime_relative();

        // printf("fifo size: %i, sleep time: %lli, pts: %i, next_pts: %lli\n", av_audio_fifo_size(audio_capture->fifo), sleep_time, 0, next_pts);

        if (sleep_time > 0)
        {
            timeBeginPeriod(1);
            av_usleep(sleep_time);
            timeEndPeriod(1);
        }
    }
}

int main()
{
    printf("starting.\n");

    InitializeCriticalSection(&cs_encode);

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

    // video
    // codec = (AVCodec*)avcodec_find_encoder_by_name("libx264");
    video_codec = (AVCodec*)avcodec_find_encoder_by_name("h264_nvenc");
    video_codec_ctx = avcodec_alloc_context3(video_codec);

    video_codec_ctx->hw_frames_ctx = screen_capture->hw_frames_ref;

    video_codec_ctx->bit_rate = width * height * 4;
    video_codec_ctx->width = width;
    video_codec_ctx->height = height;

    video_codec_ctx->time_base = (AVRational){.num = 1,   .den = AV_TIME_BASE};
    video_codec_ctx->framerate = (AVRational){.num = fps, .den = 1};

    video_codec_ctx->gop_size = fps * 5;
    video_codec_ctx->max_b_frames = 0;
    video_codec_ctx->pix_fmt = AV_PIX_FMT_D3D11;
    // ctx->pix_fmt = AV_PIX_FMT_YUV420P;
    // ctx->hw_frames_ctx = av_buffer_ref(frames);

    int ret;

    ret = avcodec_open2(video_codec_ctx, video_codec, nullptr);
    if (ret < 0)
    {
        fprintf(stderr, "Could not open video codec: %s\n", av_err2str(ret));
        exit(1);
    }

    video_stream = avformat_new_stream(fmt_ctx, nullptr);
    video_stream->time_base = video_codec_ctx->time_base;
    avcodec_parameters_from_context(video_stream->codecpar, video_codec_ctx);

    // audio
    audio_codec = (AVCodec*)avcodec_find_encoder_by_name("aac");
    audio_codec_ctx = avcodec_alloc_context3(audio_codec);

    audio_codec_ctx->bit_rate = 128000;
    audio_codec_ctx->sample_rate = 48000;
    audio_codec_ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;

    av_channel_layout_default(&audio_codec_ctx->ch_layout, 2);

    audio_codec_ctx->time_base = (AVRational){.num = 1,   .den = audio_codec_ctx->sample_rate};

    ret = avcodec_open2(audio_codec_ctx, audio_codec, nullptr);
    if (ret < 0)
    {
        fprintf(stderr, "Could not open audio codec: %s\n", av_err2str(ret));
        exit(1);
    }

    audio_stream = avformat_new_stream(fmt_ctx, nullptr);
    avcodec_parameters_from_context(audio_stream->codecpar, audio_codec_ctx);
    audio_stream->time_base = audio_codec_ctx->time_base;

    audio_frame = av_frame_alloc();
    audio_frame->nb_samples = audio_codec_ctx->frame_size;
    audio_frame->format = audio_codec_ctx->sample_fmt;
    av_channel_layout_copy(&audio_frame->ch_layout, &audio_codec_ctx->ch_layout);

    av_frame_get_buffer(audio_frame, 0);

    audio_capture = audio_capture_init(audio_codec_ctx);

    video_pkt = av_packet_alloc();
    audio_pkt = av_packet_alloc();

    avio_open(&fmt_ctx->pb, "test.mp4", AVIO_FLAG_WRITE);
    ret = avformat_write_header(fmt_ctx, nullptr);
    if (ret < 0)
    {
        fprintf(stderr, "Could not write container header\n");
        exit(1);
    }

    audio_capture_start(audio_capture);

    started_time = av_gettime_relative();

    Thread* thread_video_encoder = thread_create("video_encoder");
    thread_run(thread_video_encoder, video_encoder, nullptr);

    Thread* thread_audio_encoder = thread_create("audio_encoder");
    thread_run(thread_audio_encoder, audio_encoder, nullptr);

    Sleep(duration * 1000);

    printf("stoping.\n");

    // thread_stop(thread_capture);
    thread_stop(thread_video_encoder);
    thread_stop(thread_audio_encoder);

    // printf("waiting.\n");

    printf("[video capture] waiting.\n");
    thread_wait(thread_video_encoder);
    printf("[audio capture] waiting.\n");

    thread_wait(thread_audio_encoder);

    printf("finished.\n");

    thread_free(thread_video_encoder);
    thread_free(thread_audio_encoder);

    encode(video_codec_ctx, fmt_ctx, video_stream, nullptr, video_pkt);
    encode(audio_codec_ctx, fmt_ctx, audio_stream, nullptr, audio_pkt);

    av_write_trailer(fmt_ctx);

    avio_closep(&fmt_ctx->pb);

    avformat_free_context(fmt_ctx);

    avcodec_free_context(&video_codec_ctx);
    avcodec_free_context(&audio_codec_ctx);

    av_packet_free(&video_pkt);
    av_packet_free(&audio_pkt);

    screen_capture_release(screen_capture);
    audio_capture_release(audio_capture);

    DeleteCriticalSection(&cs_encode);

    return 0;
}
