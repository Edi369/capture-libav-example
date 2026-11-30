#pragma once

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

struct AudioCapture typedef AudioCapture;

// typedef void (*audio_encode)(AVCodecContext* enc_ctx, AVFormatContext* format_ctx, const AVStream* stream, AVFrame* frame, AVPacket* pkt);

struct AudioCapture
{
    SwrContext *swr_ctx;
    AVAudioFifo *fifo;

    byte **samples;

    IMMDeviceEnumerator *pEnumerator;
    IMMDevice *pDevice;
    IAudioClient *pAudioClient;
    IAudioCaptureClient *pCaptureClient;
    WAVEFORMATEX *pwfx;

    AVChannelLayout ch_layout;
    enum AVSampleFormat sample_fmt;
    int sample_rate;
    int frame_size;

    CRITICAL_SECTION cs;
};


AudioCapture* audio_capture_init(AVCodecContext *audio_codec_ctx);

void audio_capture_start(AudioCapture* audio_capture);
void audio_capture_stop(AudioCapture* audio_capture);

void audio_capture_capture(AudioCapture* audio_capture);

void audio_capture_lock(AudioCapture* audio_capture);
void audio_capture_unlock(AudioCapture* audio_capture);

void audio_capture_release(AudioCapture* audio_capture);