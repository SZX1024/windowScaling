cmake_minimum_required(VERSION 3.20)
project(windowScaling VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets DBus)
find_package(PkgConfig REQUIRED)

pkg_check_modules(X11 REQUIRED x11 xcomposite xext xtst gl)

add_executable(windowScaling
    src/main.cpp
    src/capture.h
    src/capture.cpp
    src/input.h
    src/input.cpp
    src/profile_manager.h
    src/profile_manager.cpp
    src/shader_pipeline.h
    src/shader_pipeline.cpp
    src/overlay_window.h
    src/overlay_window.cpp
    src/main_window.h
    src/main_window.cpp
)

target_include_directories(windowScaling PRIVATE
    src
    ${X11_INCLUDE_DIRS}
)

target_link_libraries(windowScaling PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::DBus
    ${X11_LIBRARIES}
)

set_target_properties(windowScaling PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
)

add_executable(p0_scaling
    src/p0/main.cpp
    src/p0/injector.h
    src/p0/injector.cpp
    src/p0/scaling_view.h
    src/p0/scaling_view.cpp
    src/capture.h
    src/capture.cpp
)

target_include_directories(p0_scaling PRIVATE
    src
    src/p0
    ${X11_INCLUDE_DIRS}
)

target_link_libraries(p0_scaling PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    ${X11_LIBRARIES}
)

set_target_properties(p0_scaling PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    OUTPUT_NAME "p0-scaling"
)

# ---- MagpieFX-GLSL 效果引擎（v0.4 M1）----
add_library(magpiefx STATIC
    src/core/magpiefx/effect_desc.h
    src/core/magpiefx/expr.h
    src/core/magpiefx/expr.cpp
    src/core/magpiefx/parser.h
    src/core/magpiefx/parser.cpp
    src/core/magpiefx/compiler.h
    src/core/magpiefx/compiler.cpp
    src/core/magpiefx/effect_drawer.h
    src/core/magpiefx/effect_drawer.cpp
    src/core/magpiefx/pipeline.h
    src/core/magpiefx/pipeline.cpp
)

target_include_directories(magpiefx PUBLIC src/core/magpiefx)
target_compile_definitions(magpiefx PUBLIC
    WSCALING_BUILTIN_EFFECTS_DIR="${CMAKE_SOURCE_DIR}/effects"
    HAVE_GL=1
)
target_link_libraries(magpiefx PUBLIC Qt6::Core Qt6::Gui Qt6::OpenGL)

add_executable(effects_probe src/tools/effects_probe.cpp)
target_link_libraries(effects_probe PRIVATE magpiefx)
set_target_properties(effects_probe PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
    OUTPUT_NAME "effects-probe"
)

enable_testing()

add_executable(test_magpiefx tests/test_magpiefx.cpp)
target_link_libraries(test_magpiefx PRIVATE magpiefx)
add_test(NAME magpiefx COMMAND test_magpiefx)
