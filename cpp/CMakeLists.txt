cmake_minimum_required(VERSION 3.16)
project(axios24_cpp VERSION 0.4.9 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_compile_definitions(
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    _WINSOCK_DEPRECATED_NO_WARNINGS
    UNICODE
    _UNICODE
)

if(MSVC)
    add_compile_options(/utf-8 /W3 /EHsc)
    add_compile_options($<$<CONFIG:Release>:/O2> $<$<CONFIG:Release>:/GL>)
    add_link_options($<$<CONFIG:Release>:/LTCG> $<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
endif()

set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
set(IMGUI_SOURCES
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/imgui_impl_win32.cpp"
    "${IMGUI_DIR}/imgui_impl_dx11.cpp"
    "${IMGUI_DIR}/imgui_stdlib.cpp"
)

set(APP_SOURCES
    src/embedded_assets.cpp
    src/dsp.cpp
    src/protocol.cpp
    src/audio_rta.cpp
    src/midi.cpp
    src/multitrack.cpp
    src/updater.cpp
    src/file_dialogs.cpp
    src/model.cpp
    src/ui_widgets.cpp
    src/ui_app.cpp
    src/tests.cpp
    src/main.cpp
    resources.rc
)

add_executable(axios24_cpp WIN32 ${IMGUI_SOURCES} ${APP_SOURCES})

target_include_directories(axios24_cpp PRIVATE
    "${IMGUI_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(axios24_cpp PRIVATE
    d3d11
    dxgi
    d3dcompiler
    dwmapi
    winmm
    ws2_32
    comdlg32
    ole32
    shell32
    uuid
    windowscodecs
    advapi32
)
