cmake_minimum_required(VERSION 3.20)
project(windowScaling VERSION 0.4.0 LANGUAGES CXX)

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
# ---- v0.4 M2：ws（XDamage 门控捕获 + magpiefx 效果链 + 热键宿主）----
pkg_check_modules(XDAMAGE QUIET xdamage)

add_executable(ws
    src/ws/main.cpp
    src/core/capture/x11_source.h
    src/core/capture/x11_source.cpp
    src/core/host/config.h
    src/core/host/config.cpp
    src/core/host/hotkeys.h
    src/core/host/hotkeys.cpp
    src/core/host/render_view.h
    src/core/host/render_view.cpp
    src/core/host/host_session.h
    src/core/host/host_session.cpp
    src/core/host/host_app.h
    src/core/host/host_app.cpp
    src/p0/injector.h
    src/p0/injector.cpp
    src/capture.h
    src/capture.cpp
    # v0.4 M5/M6：Magpie 风格配置模型 + Qt6 Widgets 界面
    src/core/settings/settings.h
    src/core/settings/settings.cpp
    src/core/settings/profile_matcher.h
    src/core/settings/profile_matcher.cpp
    src/ui/ui_strings.h
    src/ui/ui_strings.cpp
    src/ui/theme.h
    src/ui/theme.cpp
    src/ui/widgets.h
    src/ui/widgets.cpp
    src/ui/effect_catalog.h
    src/ui/effect_catalog.cpp
    src/ui/pages.h
    src/ui/home_page.cpp
    src/ui/scaling_modes_page.cpp
    src/ui/profile_page.cpp
    src/ui/settings_page.cpp
    src/ui/about_page.cpp
    src/ui/scaling_controller.h
    src/ui/scaling_controller.cpp
    src/ui/main_window.h
    src/ui/main_window.cpp
    src/ui/ui_smoke.h
    src/ui/ui_smoke.cpp
)

target_include_directories(ws PRIVATE
    src
    src/p0
    src/core/host
    src/core/capture
    src/core/settings
    src/ui
    ${X11_INCLUDE_DIRS}
)

target_compile_options(ws PRIVATE -Wall -Wextra)
target_compile_definitions(ws PRIVATE WSCALING_VERSION="${PROJECT_VERSION}")

target_link_libraries(ws PRIVATE
    magpiefx
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::OpenGL
    Qt6::OpenGLWidgets
    ${X11_LIBRARIES}
)

if(XDAMAGE_FOUND AND NOT WS_NO_XDAMAGE)
    message(STATUS "ws: 链接 libXdamage（脏区门控）")
    target_compile_definitions(ws PRIVATE WS_HAVE_XDAMAGE=1)
    target_include_directories(ws PRIVATE ${XDAMAGE_INCLUDE_DIRS})
    target_link_libraries(ws PRIVATE ${XDAMAGE_LIBRARIES})
else()
    message(STATUS "ws: 未找到 pkg-config xdamage，运行时 dlopen 探测并回退定时抓取")
endif()

set_target_properties(ws PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/bin"
)
