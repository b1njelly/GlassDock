cmake_minimum_required(VERSION 3.25)

project(GlassDock VERSION 1.3.1 LANGUAGES CXX RC)

if(NOT MSVC)
    message(FATAL_ERROR "GlassDock wird nur mit MSVC (Visual Studio 2022) gebaut.")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statische CRT, damit die EXE ohne VC-Redistributable läuft
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_executable(GlassDock WIN32
    src/main.cpp
    src/DockWindow.cpp
    src/Renderer.cpp
    src/Backdrop.cpp
    src/Tray.cpp
    src/DockModel.cpp
    src/WindowTracker.cpp
    src/IconCache.cpp
    src/Settings.cpp
    src/Launcher.cpp
    src/BlurWindow.cpp
    src/DockView.cpp
    src/TaskbarControl.cpp
    src/EdgeTrigger.cpp
    src/Widgets.cpp
    src/StatusService.cpp
    src/MediaService.cpp
    src/TrayHost.cpp
    src/Genie.cpp
    src/GlassMenu.cpp
    src/TaskbarList.cpp
    src/DropTarget.cpp
    src/JumpList.cpp
    src/WindowPreview.cpp
    src/ClaudeService.cpp
    src/SystemMonitor.cpp
    src/ClipboardHistory.cpp
    src/SettingsWindow.cpp
    src/SearchIndex.cpp
    src/SearchWindow.cpp
    src/NotesWindow.cpp
    src/CalendarWindow.cpp
    res/app.rc
    res/app.manifest
)

target_include_directories(GlassDock PRIVATE src res)

target_compile_definitions(GlassDock PRIVATE
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00
)

target_compile_options(GlassDock PRIVATE
    /W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc /bigobj
    $<$<CONFIG:Release>:/WX /O2 /GL>
)

target_link_options(GlassDock PRIVATE
    $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
)

target_link_libraries(GlassDock PRIVATE
    d3d11 dxgi d2d1 dcomp dwmapi shcore comctl32
    dwrite windowscodecs wlanapi iphlpapi windowsapp shlwapi
)
