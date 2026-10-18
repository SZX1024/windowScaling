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
file(GLOB MAGPIEFX_SOURCES CONFIGURE_DEPENDS src/core/magpiefx/*.cpp)
file(GLOB MAGPIEFX_HEADERS CONFIGURE_DEPENDS src/core/magpiefx/*.h)

add_library(magpiefx STATIC ${MAGPIEFX_SOURCES} ${MAGPIEFX_HEADERS})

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

# 源码用 GLOB 收集：新增文件无需改 CMake（CONFIGURE_DEPENDS 自动重配）。
# 注意 src/core/magpiefx 由 magpiefx 静态库编译，此处不能重复收录。
file(GLOB_RECURSE WS_SOURCES CONFIGURE_DEPENDS
    src/core/capture/*.cpp
    src/core/host/*.cpp
    src/core/settings/*.cpp
    src/ui/*.cpp)
file(GLOB_RECURSE WS_HEADERS CONFIGURE_DEPENDS
    src/core/capture/*.h
    src/core/host/*.h
    src/core/settings/*.h
    src/ui/*.h)

add_executable(ws
    src/ws/main.cpp
    src/p0/injector.h
    src/p0/injector.cpp
    src/capture.h
    src/capture.cpp
    ${WS_SOURCES}
    ${WS_HEADERS}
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

# ---- 三个离线自检注册进 CTest（shortcut / touch / screenshot，均需要 X display）----
# 三个自检都在 QApplication 构造后由 Q_COREAPP_STARTUP_FUNCTION 触发：命中 --xxx-selftest
# 就跑完整自检并 std::exit，不需要事件循环。DISPLAY / XAUTHORITY 从配置期环境继承；
# 若配置时没有 DISPLAY（例如纯 CI 容器），回落 :0；测试失败时先确认能连上该 display。
if(DEFINED ENV{DISPLAY} AND NOT "$ENV{DISPLAY}" STREQUAL "")
    set(WS_TEST_DISPLAY "$ENV{DISPLAY}")
else()
    set(WS_TEST_DISPLAY ":0")
endif()
set(WS_SELFTEST_ENV "DISPLAY=${WS_TEST_DISPLAY}")
if(DEFINED ENV{XAUTHORITY} AND NOT "$ENV{XAUTHORITY}" STREQUAL "")
    list(APPEND WS_SELFTEST_ENV "XAUTHORITY=$ENV{XAUTHORITY}")
endif()
message(STATUS "ws self-tests: DISPLAY=${WS_TEST_DISPLAY}（失败先确认能连上该 display）")

add_test(NAME shortcut COMMAND ${CMAKE_SOURCE_DIR}/bin/ws --shortcut-selftest)
set_tests_properties(shortcut PROPERTIES ENVIRONMENT "${WS_SELFTEST_ENV}" TIMEOUT 60
    SKIP_RETURN_CODE 77)
add_test(NAME touch COMMAND ${CMAKE_SOURCE_DIR}/bin/ws --touch-selftest)
set_tests_properties(touch PROPERTIES ENVIRONMENT "${WS_SELFTEST_ENV}" TIMEOUT 60
    SKIP_RETURN_CODE 77)
add_test(NAME screenshot
    COMMAND ${CMAKE_SOURCE_DIR}/bin/ws --screenshot-selftest ${CMAKE_BINARY_DIR}/test-screenshots)
set_tests_properties(screenshot PROPERTIES ENVIRONMENT "${WS_SELFTEST_ENV}" TIMEOUT 120
    SKIP_RETURN_CODE 77)
# GAP-002（窗口化几何/宽高比/切换不重开捕获）+ GAP-003（裁剪抓帧与映射）
add_test(NAME windowed_crop COMMAND ${CMAKE_SOURCE_DIR}/bin/ws --p1-selftest)
set_tests_properties(windowed_crop PROPERTIES ENVIRONMENT "${WS_SELFTEST_ENV}" TIMEOUT 180
    SKIP_RETURN_CODE 77)
