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

#include "audio_capture.h"

AudioCapture* audio_capture_init(AVCodecContext *ctx)
{
    AudioCapture* audio_capture = malloc(sizeof(AudioCapture));

    InitializeCriticalSection(&audio_capture->cs);

    HRESULT hr;

    hr = CoInitialize(nullptr);
    if (FAILED(hr))
    {
        fprintf(stderr, "CoInitialize failed: %08x\n", hr);
        return nullptr;
    }

    // IMMDeviceEnumerator* pEnumerator = nullptr;
    // IMMDevice* pDevice = nullptr;
    // IAudioClient* pAudioClient = nullptr;
    // IAudioCaptureClient* pCaptureClient = nullptr;
    // WAVEFORMATEX* pwfx = nullptr;

    hr = CoCreateInstance(&CLSID_MMDeviceEnumerator , nullptr, CLSCTX_ALL,
                          &IID_IMMDeviceEnumerator, (void**)&audio_capture->pEnumerator);
    if (FAILED(hr))
    {
        fprintf(stderr, "CoCreateInstance failed: %08x\n", hr);
        return nullptr;
    }

    IMMDeviceEnumerator_GetDefaultAudioEndpoint(audio_capture->pEnumerator, eRender, eConsole, &audio_capture->pDevice);

    IMMDevice_Activate(audio_capture->pDevice, &IID_IAudioClient, CLSCTX_ALL, nullptr, (void**)&audio_capture->pAudioClient);
    IAudioClient_GetMixFormat(audio_capture->pAudioClient, &audio_capture->pwfx);

    REFERENCE_TIME hnsRequestedDuration = 1000000;
    hr = IAudioClient_Initialize(audio_capture->pAudioClient, AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, hnsRequestedDuration, 0, audio_capture->pwfx, nullptr);

    if (FAILED(hr))
    {
        fprintf(stderr, "IAudioClient_Initialize failed: %08x\n", hr);
        return nullptr;
    }

    hr = IAudioClient_GetService(audio_capture->pAudioClient, &IID_IAudioCaptureClient, (void**)&audio_capture->pCaptureClient);

    if (FAILED(hr))
    {
        fprintf(stderr, "IAudioClient_GetService failed: %08x\n", hr);
        return nullptr;
    }

    audio_capture->ch_layout = ctx->ch_layout;
    audio_capture->sample_fmt = ctx->sample_fmt;
    audio_capture->sample_rate = ctx->sample_rate;
    audio_capture->frame_size = ctx->frame_size;

    AVChannelLayout in_ch_layout = AV_CHANNEL_LAYOUT_STEREO;

    audio_capture->swr_ctx = nullptr;

    swr_alloc_set_opts2(&audio_capture->swr_ctx,
        &audio_capture->ch_layout, audio_capture->sample_fmt, audio_capture->sample_rate,
        &in_ch_layout, AV_SAMPLE_FMT_FLT, (int)audio_capture->pwfx->nSamplesPerSec,
        0, nullptr);

    swr_init(audio_capture->swr_ctx);

    audio_capture->fifo = av_audio_fifo_alloc(audio_capture->sample_fmt, audio_capture->ch_layout.nb_channels, audio_capture->frame_size * 2);
    av_samples_alloc_array_and_samples(&audio_capture->samples, nullptr, ctx->ch_layout.nb_channels, ctx->sample_rate, ctx->sample_fmt, 0);

    return audio_capture;
}

void audio_capture_start(AudioCapture* audio_capture)
{
    IAudioClient_Start(audio_capture->pAudioClient);
}

void audio_capture_stop(AudioCapture* audio_capture)
{
    IAudioClient_Stop(audio_capture->pAudioClient);
}

// void audio_capture_capture(AudioCapture* audio_capture, AVFrame* frame, AVCodecContext* ctx, AVPacket* pkt)
void audio_capture_capture(AudioCapture* audio_capture)
{
    unsigned int packetLength = 0;
    IAudioCaptureClient_GetNextPacketSize(audio_capture->pCaptureClient, &packetLength);

    while (packetLength != 0) {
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

        // if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
            // av_samples_set_silence(audio_capture->samples, 0, out_samples, audio_capture->ch_layout.nb_channels, audio_capture->sample_fmt);
        // } else {
        out_samples = swr_convert(audio_capture->swr_ctx, audio_capture->samples, out_samples, (const byte**)&pData, numFramesAvailable);
        // }

        av_audio_fifo_write(audio_capture->fifo, (void**)audio_capture->samples, out_samples);
        IAudioCaptureClient_ReleaseBuffer(audio_capture->pCaptureClient, numFramesAvailable);
        // while (av_audio_fifo_size(audio_capture->fifo) >= audio_capture->frame_size) {
        // {
            // printf("test3\n");
        // }
        //
        // while (av_audio_fifo_size(audio_capture->fifo) >= audio_capture->frame_size)
        // {
        //     av_frame_make_writable(frame);
        //     av_audio_fifo_read(audio_capture->fifo, (void**)frame->data, audio_capture->frame_size);
        //     // frame->pts = av_gettime_relative() - started_time;
        //     frame->pts = pts;
        //     pts += frame->nb_samples;
        //     encode(ctx, format_ctx, stream, frame, pkt);
        // }

        end:
            IAudioCaptureClient_GetNextPacketSize(audio_capture->pCaptureClient, &packetLength);
    }
}

void audio_capture_lock(AudioCapture* audio_capture)
{
    EnterCriticalSection(&audio_capture->cs);
}

void audio_capture_unlock(AudioCapture* audio_capture)
{
    LeaveCriticalSection(&audio_capture->cs);
}

void audio_capture_release(AudioCapture* audio_capture)
{
    CoTaskMemFree(audio_capture->pwfx);

    IAudioClient_Release(audio_capture->pAudioClient);
    IAudioCaptureClient_Release(audio_capture->pCaptureClient);
    IMMDeviceEnumerator_Release(audio_capture->pEnumerator);
    CoUninitialize();

    DeleteCriticalSection(&audio_capture->cs);
    free(audio_capture);
}
