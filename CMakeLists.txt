cmake_minimum_required(VERSION 3.21)
project(AccelBallQt LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Gui Core Concurrent Network Sql)

qt_add_executable(AccelBallQt WIN32
    src/main.cpp
    src/core/paths.cpp
    src/core/log.cpp
    src/core/config.cpp
    src/core/ball_geometry.cpp
    src/core/dpapi.cpp
    src/core/meminfo.cpp
    src/core/boost.cpp
    src/core/deep_boost.cpp
    src/core/service_host.cpp
    src/core/autostart.cpp
    src/core/clean_rules.cpp
    src/core/clean_exec.cpp
    src/core/storage_scan.cpp
    src/core/ignore_list.cpp
    src/core/clip_store.cpp
    src/ui/theme.cpp
    src/ui/ball.cpp
    src/ui/menus.cpp
    src/ui/toast.cpp
    src/ui/brand.cpp
    src/ui/tray.cpp
    src/ui/settings_window.cpp
    src/ui/clean_window.cpp
    src/ui/clip_window.cpp
    src/ui/campus_window.cpp
    src/ui/update_dialog.cpp
    src/ui/naiva.cpp
    src/ui/ball_naiva.cpp
    src/ui/naiva_anim.cpp
    src/services/audio_player.cpp
    src/services/deep_client.cpp
    src/services/boost_gateway.cpp
    src/services/updater.cpp
    src/services/campus.cpp
    src/services/junkscan.cpp
    src/services/clip_listener.cpp
)

# 素材（奶娃皮肤）：构建后同步到 exe 旁边，绿色版/安装包都从这里取
add_custom_command(TARGET AccelBallQt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/src/resources
            $<TARGET_FILE_DIR:AccelBallQt>/resources)

target_include_directories(AccelBallQt PRIVATE src)
target_link_libraries(AccelBallQt PRIVATE Qt6::Widgets Qt6::Gui Qt6::Core Qt6::Concurrent Qt6::Network Qt6::Sql psapi advapi32 shell32 user32 winmm crypt32 iphlpapi)
target_compile_options(AccelBallQt PRIVATE /utf-8 /W3)

if (MSVC)
    target_compile_definitions(AccelBallQt PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# 备忘：J 阶段单元测试。测试只链纯逻辑库，不把整个 UI 拖进来。
option(ACCELBALL_BUILD_TESTS "构建 Qt Test 单元测试" ON)
if (ACCELBALL_BUILD_TESTS)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    enable_testing()

    add_library(accelball_testcore STATIC
        src/core/ball_geometry.cpp
        src/core/config.cpp
        src/core/paths.cpp
        src/core/log.cpp
        src/core/meminfo.cpp
        src/core/clip_store.cpp
        src/core/deep_boost.cpp
        src/services/updater.cpp
        src/ui/theme.cpp
    )
    target_include_directories(accelball_testcore PUBLIC src)
    target_link_libraries(accelball_testcore PUBLIC Qt6::Core Qt6::Gui Qt6::Sql Qt6::Network advapi32)
    target_compile_options(accelball_testcore PRIVATE /utf-8 /W3)
    target_compile_definitions(accelball_testcore PUBLIC
        ACCELBALL_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

    foreach(test_name tst_ball tst_theme tst_boost tst_clipboard tst_config tst_paths)
        add_executable(${test_name} tests/${test_name}.cpp)
        target_link_libraries(${test_name} PRIVATE accelball_testcore Qt6::Test)
        add_test(NAME ${test_name} COMMAND ${test_name})
        set_tests_properties(${test_name} PROPERTIES TIMEOUT 30)
        add_custom_command(TARGET ${test_name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    $<TARGET_FILE:Qt6::Test> $<TARGET_FILE_DIR:${test_name}>)
    endforeach()
endif()
