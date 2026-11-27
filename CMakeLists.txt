cmake_minimum_required(VERSION 4.4)
project(capture C)

set(CMAKE_C_STANDARD 23)

add_executable(${PROJECT_NAME} main.c)

target_include_directories(${PROJECT_NAME} PRIVATE vendor/ffmpeg/include)
target_link_directories(${PROJECT_NAME} PRIVATE vendor/ffmpeg/lib)
#target_link_libraries(${PROJECT_NAME} PRIVATE avcodec avformat avutil swscale)

target_link_libraries(${PROJECT_NAME} PRIVATE
        d3d11
        dxgi
        avcodec
        avformat
        avutil
        swscale
)