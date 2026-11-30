//
// Created by edi on 29/11/2026.
//

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <mmsystem.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <stdio.h>

#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libswresample/swresample.h"
#include "libavutil/audio_fifo.h"
#include "libavutil/time.h"

int fps = 1;
int duration = 10;

const AVCodec *codec;
AVCodecContext *ctx;
AVFormatContext *format_ctx;
AVStream* stream;
AVFrame *frame;
AVPacket *pkt;
SwrContext *swr_ctx;
AVAudioFifo *fifo;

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

int main()
{
    HRESULT hr;
    int ret;

    hr = CoInitialize(nullptr);
    if (FAILED(hr))
    {
        fprintf(stderr, "CoInitialize failed: %08x\n", hr);
        return -1;
    }

    IMMDeviceEnumerator* pEnumerator = nullptr;
    IMMDevice* pDevice = nullptr;
    IAudioClient* pAudioClient = nullptr;
    IAudioCaptureClient* pCaptureClient = nullptr;
    WAVEFORMATEX* pwfx = nullptr;

    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator , nullptr, CLSCTX_ALL,
                          &IID_IMMDeviceEnumerator, (void**)&pEnumerator);
    if (FAILED(hr))
    {
        fprintf(stderr, "CoCreateInstance failed: %08x\n", hr);
        return -1;
    }

    IMMDeviceEnumerator_GetDefaultAudioEndpoint(pEnumerator, eRender, eConsole, &pDevice);

    IMMDevice_Activate(pDevice, &IID_IAudioClient, CLSCTX_ALL, nullptr, (void**)&pAudioClient);
    IAudioClient_GetMixFormat(pAudioClient, &pwfx);

    REFERENCE_TIME hnsRequestedDuration = 1000000;
    hr = IAudioClient_Initialize(pAudioClient, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, hnsRequestedDuration, 0, pwfx, nullptr);

    if (FAILED(hr))
    {
        fprintf(stderr, "IAudioClient_Initialize failed: %08x\n", hr);
        return -1;
    }

    hr = IAudioClient_GetService(pAudioClient, &IID_IAudioCaptureClient, (void**)&pCaptureClient);

    if (FAILED(hr))
    {
        fprintf(stderr, "IAudioClient_GetService failed: %08x\n", hr);
        return -1;
    }

    codec = avcodec_find_encoder(AV_CODEC_ID_AAC);

    avformat_alloc_output_context2(
        &format_ctx,
        nullptr,
        "mp4",
        "test.mp4"
    );

    avio_open(&format_ctx->pb, "test.mp4", AVIO_FLAG_WRITE);

    ctx = avcodec_alloc_context3(codec);
    ctx->bit_rate = 128000;
    ctx->sample_rate = 48000;
    ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;

    av_channel_layout_default(&ctx->ch_layout, 2);

    ctx->time_base = (AVRational){.num = 1,   .den = ctx->sample_rate};

    avcodec_open2(ctx, codec, nullptr);

    stream = avformat_new_stream(format_ctx, codec);
    stream->time_base = ctx->time_base;
    avcodec_parameters_from_context(stream->codecpar, ctx);

    ret = avformat_write_header(format_ctx, nullptr);
    if (ret < 0)
    {
        fprintf(stderr, "failed to write header (avformat_write_header): %i\n", ret);
        return -1;
    }

    pkt = av_packet_alloc();
    frame = av_frame_alloc();

    frame->nb_samples = ctx->frame_size;
    frame->format = ctx->sample_fmt;
    av_channel_layout_copy(&frame->ch_layout, &ctx->ch_layout);

    av_frame_get_buffer(frame, 0);

    swr_alloc_set_opts2(&swr_ctx,
        &ctx->ch_layout, ctx->sample_fmt, ctx->sample_rate,
        &ctx->ch_layout, AV_SAMPLE_FMT_FLT, (int)pwfx->nSamplesPerSec,
        0, nullptr);

    swr_init(swr_ctx);

    fifo = av_audio_fifo_alloc(ctx->sample_fmt, ctx->ch_layout.nb_channels, ctx->frame_size * 2);

    byte **converted_samples = nullptr;
    av_samples_alloc_array_and_samples(&converted_samples, nullptr, ctx->ch_layout.nb_channels, ctx->sample_rate, ctx->sample_fmt, 0);

    IAudioClient_Start(pAudioClient);

    printf("[capture_audio] [WASAPI] Sample rate: %li, Hz Channels: %i, Frame Size: %i, format: %i, bits per sample: %i\n", pwfx->nSamplesPerSec, pwfx->nChannels, pwfx->nBlockAlign, pwfx->wFormatTag, pwfx->wBitsPerSample);

    int pts = 0;

    for (int i = 0; i < 10000; ++i)
    {
        timeBeginPeriod(1);
        av_usleep(1);
        timeEndPeriod(1);

        unsigned int packetLength = 0;
        IAudioCaptureClient_GetNextPacketSize(pCaptureClient, &packetLength);

        while (packetLength != 0) {
            byte* pData = nullptr;
            int numFramesAvailable = 0;
            unsigned long flags = 0;

            IAudioCaptureClient_GetBuffer(pCaptureClient, &pData, (unsigned int*)&numFramesAvailable, &flags, nullptr, nullptr);

            if (!SUCCEEDED(hr))
                goto end;

            int out_samples = (int)av_rescale_rnd(
                swr_get_delay(swr_ctx, pwfx->nSamplesPerSec) + numFramesAvailable,
                ctx->sample_rate,
                pwfx->nSamplesPerSec,
                AV_ROUND_UP
            );

            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                av_samples_set_silence(converted_samples, 0, out_samples, ctx->ch_layout.nb_channels, ctx->sample_fmt);
            } else {
                out_samples = swr_convert(swr_ctx, converted_samples, out_samples, (const byte**)&pData, numFramesAvailable);
            }

            av_audio_fifo_write(fifo, (void**)converted_samples, out_samples);
            IAudioCaptureClient_ReleaseBuffer(pCaptureClient, numFramesAvailable);

            while (av_audio_fifo_size(fifo) >= ctx->frame_size) {
                av_frame_make_writable(frame);
                av_audio_fifo_read(fifo, (void**)frame->data, ctx->frame_size);
                // frame->pts = av_gettime_relative() - started_time;
                frame->pts = pts;
                pts += frame->nb_samples;
                encode(ctx, format_ctx, stream, frame, pkt);
            }

            end:
                IAudioCaptureClient_GetNextPacketSize(pCaptureClient, &packetLength);
        }
    }

    IAudioClient_Stop(pAudioClient);
    CoTaskMemFree(pwfx);

    IAudioClient_Release(pAudioClient);
    IAudioCaptureClient_Release(pCaptureClient);
    IMMDeviceEnumerator_Release(pEnumerator);
    CoUninitialize();

    encode(ctx, format_ctx, stream, nullptr, pkt);

    av_write_trailer(format_ctx);
    avio_closep(&format_ctx->pb);
    avformat_free_context(format_ctx);
    avcodec_free_context(&ctx);
    av_frame_free(&frame);
    av_packet_free(&pkt);

    return 0;
}
