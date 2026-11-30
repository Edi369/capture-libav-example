cmake_minimum_required(VERSION 4.4)
project(capture C)

set(CMAKE_C_STANDARD 23)

add_library(src STATIC
        src/thread.c
        src/thread.h

        src/screen_capture.c
        src/screen_capture.h
)

target_link_libraries(src PRIVATE
        d3d11
        dxgi

        avcodec
        avformat
        avutil
        swscale
)

add_executable(${PROJECT_NAME} audio_capture.c)

target_include_directories(${PROJECT_NAME} PRIVATE src)

target_include_directories(${PROJECT_NAME} PRIVATE vendor/ffmpeg/include)
target_link_directories(${PROJECT_NAME} PRIVATE vendor/ffmpeg/lib)

target_include_directories(src PRIVATE vendor/ffmpeg/include)
target_link_directories(src PRIVATE vendor/ffmpeg/lib)

#target_link_libraries(${PROJECT_NAME} PRIVATE avcodec avformat avutil swscale)

target_link_libraries(${PROJECT_NAME} PRIVATE
        d3d11
        dxgi
        avcodec
        avformat
        avutil
        swscale
        swresample
        winmm

        src
)