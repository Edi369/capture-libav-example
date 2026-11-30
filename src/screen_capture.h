#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include "libavutil/buffer.h"
#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext_d3d11va.h"

#define RELEASE(p) \
    do { if (p) { IUnknown_Release((IUnknown *)(p)); p = NULL; } } while (0)

enum FrameState typedef FrameState;
struct FrameQueue typedef FrameQueue;
struct ScreenCapture typedef ScreenCapture;

enum FrameState
{
    FrameFree,
    FrameBusy,
    FrameReady
};

struct FrameQueue
{
    FrameState state;
    AVFrame *frame;
};

struct ScreenCapture
{
    ID3D11Device *device;
    ID3D11DeviceContext *context;
    IDXGIFactory1 *factory;
    IDXGIAdapter1 *adapter;
    IDXGIOutput *output;
    IDXGIOutput1 *output1;
    IDXGIOutputDuplication *duplication;

    ID3D11Texture2D *stagingTexture;

    AVBufferRef *hw_device_ref;
    AVBufferRef *hw_frames_ref;

    AVFrame *frame;
    size_t queue_size;

    HANDLE frame_ready_event;
    CRITICAL_SECTION cs;

    AVHWFramesContext *hw_frames_ctx;

    byte* pixels;
    size_t pixels_count;

    int width, height;
};

ScreenCapture* screen_capture_init(int index);

void screen_capture_link_ffmpeg(ScreenCapture* screen_capture);
void screen_capture_alloc_pixels(ScreenCapture* screen_capture);
void screen_capture_capture_vram(ScreenCapture* screen_capture);
void screen_capture_capture_ram(ScreenCapture* screen_capture);
void screen_capture_lock(ScreenCapture* screen_capture);
void screen_capture_unlock(ScreenCapture* screen_capture);
void screen_capture_release(ScreenCapture* screen_capture);