#define COBJMACROS
#define WIN32_LEAN_AND_MEAN

#include <stdio.h>
#include <time.h>

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>

#include <libavcodec/avcodec.h>
#include <libavutil/time.h>
#include <libswscale/swscale.h>
#include <libavformat/avformat.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

#define RELEASE(p) \
    do { if (p) { IUnknown_Release((IUnknown *)(p)); p = NULL; } } while (0)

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

    const byte* pixels;
    size_t pixels_count;
    int width, height;

} typedef ScreenCapture;

static ScreenCapture* screen_capture_init(int index)
{
    ScreenCapture* screen_capture = malloc(sizeof(ScreenCapture));

    HRESULT hr;

    hr = CreateDXGIFactory1(
        &IID_IDXGIFactory1,
        (void **)&screen_capture->factory
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "CreateDXGIFactory1 failed\n");
        exit(1);
    }

    hr = IDXGIFactory1_EnumAdapters1(
        screen_capture->factory,
        0,
        &screen_capture->adapter
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIFactory1_EnumAdapters1 failed\n");
        exit(1);
    }

    D3D_FEATURE_LEVEL featureLevel;

    hr = D3D11CreateDevice(
        (IDXGIAdapter *)screen_capture->adapter,
        D3D_DRIVER_TYPE_UNKNOWN,
        nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,
        0,
        D3D11_SDK_VERSION,
        &screen_capture->device,
        &featureLevel,
        &screen_capture->context
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "failed create d3d11 device\n");
        exit(1);
    }

    hr = IDXGIAdapter1_EnumOutputs(
        screen_capture->adapter,
        index,
        &screen_capture->output
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIAdapter1_EnumOutputs failed\n");
        exit(1);
    }

    hr = IDXGIOutput_QueryInterface(
        screen_capture->output,
        &IID_IDXGIOutput1,
        (void **)&screen_capture->output1
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIOutput_QueryInterface failed\n");
        exit(1);
    }

    hr = IDXGIOutput1_DuplicateOutput(
        screen_capture->output1,
        (IUnknown *)screen_capture->device,
        &screen_capture->duplication
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIOutput1_DuplicateOutput failed\n");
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
        fprintf(stderr, "ID3D11Device_CreateTexture2D failed\n");
        exit(1);
    }

    screen_capture->pixels_count = (size_t)screen_capture->width * screen_capture->height * 4;
    screen_capture->pixels = malloc(screen_capture->pixels_count);

    return screen_capture;
}

static void screen_capture_capture(const ScreenCapture* screen_capture)
{
    HRESULT hr;

    DXGI_OUTDUPL_FRAME_INFO frameInfo;
    ID3D11Texture2D *frameTexture;
    IDXGIResource *resource;

    hr = IDXGIOutputDuplication_AcquireNextFrame(
        screen_capture->duplication,
        1000,
        &frameInfo,
        &resource
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIOutputDuplication_AcquireNextFrame failed\n");
        goto cleanup;
        // return;
        // exit(1);
    }

    hr = IDXGIResource_QueryInterface(
        resource,
        &IID_ID3D11Texture2D,
        (void **)&frameTexture
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "IDXGIResource_QueryInterface failed\n");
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
        fprintf(stderr, "ID3D11DeviceContext_Map failed\n");
        goto cleanup;
        // return;
        // exit(1);
    }

    size_t rowSize = (size_t)screen_capture->width * 4;

    for (int y = 0; y < screen_capture->height; y++)
    {
        memcpy(
            (uint8_t *)screen_capture->pixels +
                (size_t)y * rowSize,

            (uint8_t *)mapped.pData +
                (size_t)y * mapped.RowPitch,

            rowSize
        );
    }

    ID3D11DeviceContext_Unmap(
        screen_capture->context,
        (ID3D11Resource *)screen_capture->stagingTexture,
        0
    );

    if (FAILED(hr))
    {
        fprintf(stderr, "ID3D11DeviceContext_Map failed\n");
        goto cleanup;
        // return;
        // exit(1);
    }

    goto cleanup;

    cleanup:
        ID3D11Texture2D_Release(frameTexture);
        IDXGIResource_Release(resource);
        IDXGIOutputDuplication_ReleaseFrame(screen_capture->duplication);
}

static const byte* screen_capture_get_pixels(const ScreenCapture* screen_capture)
{
    return screen_capture->pixels;
}

static void screen_capture_free(ScreenCapture* screen_capture)
{
    RELEASE(screen_capture->stagingTexture);
    RELEASE(screen_capture->duplication);
    RELEASE(screen_capture->output1);
    RELEASE(screen_capture->output);
    RELEASE(screen_capture->context);
    RELEASE(screen_capture->device);
    RELEASE(screen_capture->adapter);
    RELEASE(screen_capture->factory);

    free((void*)screen_capture->pixels);
    free(screen_capture);
}

static void encode(AVCodecContext *enc_ctx, AVFormatContext *format_ctx, const AVStream *stream, const AVFrame *frame, AVPacket *pkt)
{
    int ret;

    ret = avcodec_send_frame(enc_ctx, frame);
    if (ret < 0) {
        fprintf(stderr, "Error sending a frame for encoding\n");
        exit(1);
    }

    while (ret >= 0) {
        ret = avcodec_receive_packet(enc_ctx, pkt);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
            return;
        if (ret < 0) {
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
        av_packet_unref(pkt);
    }
}

int main()
{
    ScreenCapture *screen_capture = screen_capture_init(0);

    int width = screen_capture->width;
    int height = screen_capture->height;

    int fps = 60;
    int duration = 10;

    AVFormatContext *format_ctx;
    avformat_alloc_output_context2(
        &format_ctx,
        nullptr,
        "mp4",
        "test.mp4"
    );

    AVStream *stream = avformat_new_stream(format_ctx, nullptr);

    // const AVCodec *codec = avcodec_find_encoder(AV_CODEC_ID_H264);
    // const AVCodec *codec = avcodec_find_encoder_by_name("libx264"); //cpu encoder
    const AVCodec *codec = avcodec_find_encoder_by_name("h264_nvenc"); //gpu nvidia encoder

    AVCodecContext *ctx = avcodec_alloc_context3(codec);

    AVPacket *pkt = av_packet_alloc();

    ctx->bit_rate = width * height * 4;
    ctx->width = width;
    ctx->height = height;

    ctx->time_base = (AVRational){.num = 1, .den = AV_TIME_BASE};
    ctx->framerate = (AVRational){.num = fps, .den = 1};

    ctx->gop_size = fps * 5;
    ctx->max_b_frames = 0;
    ctx->pix_fmt = AV_PIX_FMT_YUV420P;

    int ret;

    ret = avcodec_open2(ctx, codec, nullptr);
    if (ret < 0) {
        fprintf(stderr, "Could not open codec: %s\n", av_err2str(ret));
        exit(1);
    }

    avcodec_parameters_from_context(stream->codecpar, ctx);
    stream->time_base = ctx->time_base;

    avio_open(&format_ctx->pb, "test.mp4", AVIO_FLAG_WRITE);
    ret = avformat_write_header(format_ctx, nullptr);
    if (ret < 0)
    {
        fprintf(stderr, "Could not write container header\n");
        exit(1);
    }

    AVFrame *frame = av_frame_alloc();
    frame->format = ctx->pix_fmt;
    frame->width = ctx->width;
    frame->height = ctx->height;

    ret = av_frame_get_buffer(frame, 0);
    if (ret < 0)
    {
        fprintf(stderr, "Could not allocate the video frame data\n");
        exit(1);
    }

    SwsContext *ctx_sws_context = sws_getContext(width, height,AV_PIX_FMT_BGRA,
                                  ctx->width, ctx->height,AV_PIX_FMT_YUV420P,
                                  SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);

    double target_time = 1.0 / fps;
    int64_t target_time_time_base = (int64_t)(target_time * AV_TIME_BASE);

    int64_t started_time = av_gettime_relative();
    int64_t finished = started_time + (duration * AV_TIME_BASE);
    int64_t next_frame_time = started_time;

    while (av_gettime_relative() < finished)
    {
        int64_t started_capture = av_gettime_relative();

        ret = av_frame_make_writable(frame);
        if (ret < 0)
        {
            fprintf(stderr, "Could not allocate the video frame data\n");
            exit(1);
        }

        screen_capture_capture(screen_capture);

        const int linesize[1] = {4 * ctx->width};
        sws_scale(ctx_sws_context, (const byte**){&screen_capture->pixels}, linesize, 0, ctx->height, frame->data, frame->linesize);

        frame->pts = av_gettime_relative() - started_time;
        encode(ctx, format_ctx, stream, frame, pkt);

        next_frame_time += target_time_time_base;
        int64_t process_time = av_gettime_relative() - started_capture;
        int64_t remaining = next_frame_time - process_time - av_gettime_relative();

        if (remaining > 0)
            av_usleep(remaining);
        else
        {
            if (process_time > target_time_time_base)
            {
                float fps_process = 1.0f / ((float)process_time / AV_TIME_BASE);
                float fps_delta = (float)fps - fps_process;

                printf("[WARN] frame dropped: %i, delta fps: %i\n", (int)fps_process, (int)fps_delta);
                next_frame_time = av_gettime_relative();
            }
        }
    }

    encode(ctx, format_ctx, stream, nullptr, pkt);

    av_write_trailer(format_ctx);

    avio_closep(&format_ctx->pb);

    avformat_free_context(format_ctx);

    avcodec_free_context(&ctx);
    av_frame_free(&frame);
    av_packet_free(&pkt);

    screen_capture_free(screen_capture);

    return 0;
}