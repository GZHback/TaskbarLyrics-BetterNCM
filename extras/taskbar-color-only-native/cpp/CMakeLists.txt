cmake_minimum_required(VERSION 3.20)
project(TaskbarLyricsColorOverlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(TaskbarLyricsColorOverlay WIN32 main.cpp)

target_compile_definitions(TaskbarLyricsColorOverlay PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_compile_options(TaskbarLyricsColorOverlay PRIVATE
    /W4
    /permissive-
    /utf-8
    /EHsc
)

target_link_libraries(TaskbarLyricsColorOverlay PRIVATE
    user32
    gdi32
    ole32
    d2d1
    dwrite
    windowscodecs
    ws2_32
    dwmapi
)

set_property(TARGET TaskbarLyricsColorOverlay PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
