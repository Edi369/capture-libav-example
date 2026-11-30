//
// Created by edi on 28/11/2026.
//

#define COBJMACROS
#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include "libavutil/buffer.h"
#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext.h"
#include "libavutil/hwcontext_d3d11va.h"

#include "screen_capture.h"

ScreenCapture* screen_capture_init(int index)
{
    ScreenCapture* screen_capture = malloc(sizeof(ScreenCapture));

    screen_capture->pixels = nullptr;
    screen_capture->pixels_count = 0;

    screen_capture->frame_ready_event = CreateEvent(nullptr, FALSE, FALSE, nullptr);

    InitializeCriticalSection(&screen_capture->cs);
    // screen_capture->locked = false;

    HRESULT hr;

    hr = CreateDXGIFactory1(
        &IID_IDXGIFactory1,
        (void **)&screen_capture->factory
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "CreateDXGIFactory1 failed: %08x\n", hr);
        exit(1);
    }

    hr = IDXGIFactory1_EnumAdapters1(
        screen_capture->factory,
        0,
        &screen_capture->adapter
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIFactory1_EnumAdapters1 failed: %08x\n", hr);
        exit(1);
    }

    D3D_FEATURE_LEVEL featureLevel;

    hr = D3D11CreateDevice(
        (IDXGIAdapter *)screen_capture->adapter,
        D3D_DRIVER_TYPE_UNKNOWN,
        nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
        nullptr,
        0,
        D3D11_SDK_VERSION,
        &screen_capture->device,
        &featureLevel,
        &screen_capture->context
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "failed create d3d11 device: %08x\n", hr);
        exit(1);
    }

    hr = IDXGIAdapter1_EnumOutputs(
        screen_capture->adapter,
        index,
        &screen_capture->output
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIAdapter1_EnumOutputs failed: %08x\n", hr);
        exit(1);
    }

    hr = IDXGIOutput_QueryInterface(
        screen_capture->output,
        &IID_IDXGIOutput1,
        (void **)&screen_capture->output1
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIOutput_QueryInterface failed: %08x\n", hr);
        exit(1);
    }

    hr = IDXGIOutput1_DuplicateOutput(
        screen_capture->output1,
        (IUnknown *)screen_capture->device,
        &screen_capture->duplication
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIOutput1_DuplicateOutput failed: %08x\n", hr);
        exit(1);
    }

    DXGI_OUTDUPL_DESC duplicationDesc;

    IDXGIOutputDuplication_GetDesc(
        screen_capture->duplication,
        &duplicationDesc
    );

    screen_capture->width = (int)duplicationDesc.ModeDesc.Width;
    screen_capture->height = (int)duplicationDesc.ModeDesc.Height;

    D3D11_TEXTURE2D_DESC texture_desc = {0};
    texture_desc.Width = screen_capture->width;
    texture_desc.Height = screen_capture->height;
    texture_desc.MipLevels = 1;
    texture_desc.ArraySize = 1;
    texture_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    texture_desc.SampleDesc.Count = 1;
    texture_desc.Usage = D3D11_USAGE_STAGING;
    texture_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    hr = ID3D11Device_CreateTexture2D(
        screen_capture->device,
        &texture_desc,
        nullptr,
        &screen_capture->stagingTexture
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "ID3D11Device_CreateTexture2D failed: %08x\n", hr);
        exit(1);
    }

    return screen_capture;
}

void screen_capture_alloc_pixels(ScreenCapture* screen_capture)
{
    if (screen_capture->pixels != nullptr) return;

    screen_capture->pixels_count = (size_t)screen_capture->width * screen_capture->height * 4;
    screen_capture->pixels = malloc(screen_capture->pixels_count);
}

void screen_capture_link_ffmpeg(ScreenCapture* screen_capture)
{
    screen_capture->hw_device_ref = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);

    AVHWDeviceContext *hw_dev_ctx = (AVHWDeviceContext *)screen_capture->hw_device_ref->data;
    AVD3D11VADeviceContext *d3d11_hwctx = hw_dev_ctx->hwctx;

    ID3D11Device_AddRef(screen_capture->device);
    ID3D11DeviceContext_AddRef(screen_capture->context);

    d3d11_hwctx->device = screen_capture->device;
    d3d11_hwctx->device_context = screen_capture->context;

    av_hwdevice_ctx_init(screen_capture->hw_device_ref);

    screen_capture->hw_frames_ref = av_hwframe_ctx_alloc(screen_capture->hw_device_ref);
    screen_capture->hw_frames_ctx = (AVHWFramesContext *)screen_capture->hw_frames_ref->data;

    screen_capture->hw_frames_ctx->format = AV_PIX_FMT_D3D11;
    screen_capture->hw_frames_ctx->sw_format = AV_PIX_FMT_BGRA;
    screen_capture->hw_frames_ctx->width = screen_capture->width;
    screen_capture->hw_frames_ctx->height = screen_capture->height;
    screen_capture->hw_frames_ctx->initial_pool_size = 0;

    AVD3D11VAFramesContext *d3d11_frames = screen_capture->hw_frames_ctx->hwctx;
    d3d11_frames->BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

    av_hwframe_ctx_init(screen_capture->hw_frames_ref);

    screen_capture->frame = av_frame_alloc();
    if (av_hwframe_get_buffer(screen_capture->hw_frames_ref, screen_capture->frame, 0) < 0)
    {
        printf("av_hwframe_get_buffer failed\n");
        av_frame_free(&screen_capture->frame);
    }
}

void screen_capture_capture_vram(ScreenCapture* screen_capture)
{
    HRESULT hr;

    DXGI_OUTDUPL_FRAME_INFO frameInfo;
    ID3D11Texture2D *frameTexture = nullptr;
    IDXGIResource *resource = nullptr;

    hr = IDXGIOutputDuplication_AcquireNextFrame(
        screen_capture->duplication,
        0, // force get exactly current frame
        &frameInfo,
        &resource
    );

    if (FAILED(hr))
    {
        if (hr == DXGI_ERROR_WAIT_TIMEOUT)
            goto cleanup; // just ignore if timeout. screen not update/change for the time.

        fprintf(stderr, "IDXGIOutputDuplication_AcquireNextFrame failed: %08x\n", hr);
        goto cleanup;
    }

    hr = IDXGIResource_QueryInterface(
        resource,
        &IID_ID3D11Texture2D,
        (void **)&frameTexture
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIResource_QueryInterface failed: %08x\n", hr);
        goto cleanup;
    }

    if (screen_capture->frame == nullptr)
    {
        fprintf(stderr, "capture frame failed. nullptr/NULL\n");
        goto cleanup;
    }

    // if (screen_capture->frame_queue.state != FrameFree)
        // goto cleanup;

    // screen_capture->frame_queue.frame = av_frame_alloc();
    // if (av_hwframe_get_buffer(screen_capture->hw_frames_ref, screen_capture->frame_queue.frame, 0) < 0)
    // {
    //     printf("av_hwframe_get_buffer failed\n");
    //     av_frame_unref(screen_capture->frame_queue.frame);
    //     goto cleanup;
    // }

    ID3D11Texture2D* dst_tex = (ID3D11Texture2D*)screen_capture->frame->data[0];
    UINT dst_subresource = (UINT)(intptr_t)screen_capture->frame->data[1];

    ID3D11DeviceContext_CopySubresourceRegion(
        screen_capture->context,
        (ID3D11Resource*)dst_tex,
        dst_subresource,
        0, 0, 0,
        (ID3D11Resource *)frameTexture,
        0,
        nullptr
    );

    SetEvent(screen_capture->frame_ready_event);

    cleanup:
        if (screen_capture->duplication) IDXGIOutputDuplication_ReleaseFrame(screen_capture->duplication);
        if (frameTexture) ID3D11Texture2D_Release(frameTexture);
        if (resource) IDXGIResource_Release(resource);
}

// i not sure if this work
//todo: change byte *pixels to AVFrame *frame
void screen_capture_capture_ram(ScreenCapture* screen_capture)
{
    HRESULT hr;

    DXGI_OUTDUPL_FRAME_INFO frameInfo;
    ID3D11Texture2D *frameTexture;
    IDXGIResource *resource;

    hr = IDXGIOutputDuplication_AcquireNextFrame(
        screen_capture->duplication,
        0,
        &frameInfo,
        &resource
    );

    if (FAILED(hr))
    {
        if (hr == DXGI_ERROR_WAIT_TIMEOUT)
            goto cleanup; // just ignore if timeout. screen not update/change for the time.

        fprintf(stderr, "IDXGIOutputDuplication_AcquireNextFrame failed: %08x\n", hr);
        goto cleanup;
    }

    hr = IDXGIResource_QueryInterface(
        resource,
        &IID_ID3D11Texture2D,
        (void **)&frameTexture
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIResource_QueryInterface failed: %08x\n", hr);
        goto cleanup;
        // return;
        // exit(1);
    }

    ID3D11DeviceContext_CopyResource(
        screen_capture->context,
        (ID3D11Resource *)screen_capture->stagingTexture,
        (ID3D11Resource *)frameTexture
    );

    D3D11_MAPPED_SUBRESOURCE mapped;

    hr = ID3D11DeviceContext_Map(
        screen_capture->context,
        (ID3D11Resource *)screen_capture->stagingTexture,
        0,
        D3D11_MAP_READ,
        0,
        &mapped
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "ID3D11DeviceContext_Map failed: %08x\n", hr);
        goto cleanup;
        // return;
        // exit(1);
    }

    size_t rowSize = (size_t)screen_capture->width * 4;

    EnterCriticalSection(&screen_capture->cs);

    screen_capture_alloc_pixels(screen_capture);

    for (int y = 0; y < screen_capture->height; y++)
    {
        memcpy(
            (byte*)screen_capture->pixels +
                (size_t)y * rowSize,

            (byte*)mapped.pData +
                (size_t)y * mapped.RowPitch,

            rowSize
        );
    }

    LeaveCriticalSection(&screen_capture->cs);

    ID3D11DeviceContext_Unmap(
        screen_capture->context,
        (ID3D11Resource *)screen_capture->stagingTexture,
        0
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "ID3D11DeviceContext_Map failed: %08x\n", hr);
        goto cleanup;
        // return;
        // exit(1);
    }

    cleanup:
        ID3D11Texture2D_Release(frameTexture);
        IDXGIResource_Release(resource);
        IDXGIOutputDuplication_ReleaseFrame(screen_capture->duplication);
}

void screen_capture_lock(ScreenCapture* screen_capture)
{
    EnterCriticalSection(&screen_capture->cs);
}

void screen_capture_unlock(ScreenCapture* screen_capture)
{
    LeaveCriticalSection(&screen_capture->cs);
}

void screen_capture_release(ScreenCapture* screen_capture)
{
    RELEASE(screen_capture->stagingTexture);
    RELEASE(screen_capture->duplication);
    RELEASE(screen_capture->output1);
    RELEASE(screen_capture->output);
    RELEASE(screen_capture->context);
    RELEASE(screen_capture->device);
    RELEASE(screen_capture->adapter);
    RELEASE(screen_capture->factory);

    DeleteObject(screen_capture->frame_ready_event);
    DeleteCriticalSection(&screen_capture->cs);

    // free(screen_capture->queue_frames);
    free(screen_capture);
}