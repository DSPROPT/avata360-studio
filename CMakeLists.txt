cmake_minimum_required(VERSION 3.20)
project(Avata360Studio VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Network OpenGL OpenGLWidgets)
find_package(PkgConfig REQUIRED)

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavformat
    libavcodec
    libavutil
    libswscale
)

if(APPLE)
    find_package(OpenGL REQUIRED)
else()
    pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl)
    pkg_check_modules(GL REQUIRED IMPORTED_TARGET gl)
endif()

add_executable(avata360-studio
    src/main.cpp
    src/core/DjmdParser.cpp
    src/core/KeyframeTrack.cpp
    src/core/OsvMediaReader.cpp
    src/core/SpatialMetadata.cpp
    src/render/OffscreenExporter.cpp
    src/api/LocalApiServer.cpp
    src/ui/Viewport360Widget.cpp
    src/ui/TimelineWidget.cpp
    src/ui/ExportDialog.cpp
    src/ui/MainWindow.cpp
)

target_include_directories(avata360-studio PRIVATE src)

target_link_libraries(avata360-studio PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    PkgConfig::FFMPEG
    m
    pthread
)

if(APPLE)
    target_link_libraries(avata360-studio PRIVATE OpenGL::GL)
    target_compile_definitions(avata360-studio PRIVATE GL_SILENCE_DEPRECATION)
else()
    target_link_libraries(avata360-studio PRIVATE PkgConfig::EGL PkgConfig::GL)
endif()

target_compile_options(avata360-studio PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)
