cmake_minimum_required(VERSION 3.21)
project(NaiwaWorkbench VERSION 1.0.0.5 LANGUAGES CXX)
enable_language(RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Gui Core Network Concurrent Sql)

qt_add_executable(NaiwaWorkbench WIN32
    app.rc
    resources.qrc
    src/main.cpp
    src/core/paths.cpp
    src/core/projector_paths.cpp
    src/core/config.cpp
    src/core/dpapi.cpp
    src/core/log.cpp
    src/core/theme.cpp
    src/core/meminfo.cpp
    src/core/cursor_theme.cpp
    src/core/cursor_update.cpp
    src/core/boost.cpp
    src/core/autostart.cpp
    src/core/clean_rules.cpp
    src/core/clean_exec.cpp
    src/core/storage_scan.cpp
    src/core/memory_monitor.cpp
    src/core/memory_monitor.h
    src/core/ignore_list.cpp
    src/core/update_checker.cpp
    src/core/update_install.cpp
    src/core/update_install.h
    src/core/campus_watch.cpp
    src/core/campus_watch.h
    src/core/clip_store.cpp
    src/core/backup.cpp
    src/core/backup.h
    src/core/clip_import.cpp
    src/core/clip_hotkey.cpp
    src/core/deep_boost.cpp
    src/core/service_host.cpp
    src/core/window_effects.cpp
    src/core/window_effects.h
    src/services/campus.cpp
    src/services/convert/format_registry.cpp
    src/services/convert/image_engine.cpp
    src/services/convert/archive_engine.cpp
    src/services/convert/ffmpeg_engine.cpp
    src/services/convert/pdf_engine.cpp
    src/services/convert/pdf_render.cpp
    src/services/convert/office_engine.cpp
    src/services/convert/plugin_manager.cpp
    src/services/convert/capability_scanner.cpp
    src/services/convert/plugin_downloader.cpp
    src/services/convert/output_naming.cpp
    src/services/convert/presets.cpp
    src/services/convert/presets.h
    src/services/convert/send_to.cpp
    src/services/projector/adb_client.cpp
    src/services/projector/projector_media_keys.cpp
    src/services/projector/projector_session.cpp
    src/services/projector/projector_types.cpp
    src/services/projector/scrcpy_engine.cpp
    src/services/projector/window_host.cpp
    src/services/deep_client.cpp
    src/services/boost_gateway.cpp
    src/services/audio_player.cpp
    src/services/junkscan.cpp
    src/services/clip_listener.cpp
    src/services/clip_ocr.cpp
    src/ui/brand.cpp
    src/ui/nav_icon.cpp
    src/ui/rounded_menu.cpp
    src/ui/background_widget.cpp
    src/ui/module_card.cpp
    src/ui/overview_page.cpp
    src/ui/ball_page.cpp
    src/ui/ball_settings_dialog.cpp
    src/ui/floating_ball.cpp
    src/ui/naiva.cpp
    src/ui/naiva_anim.cpp
    src/ui/cursor_page.cpp
    src/ui/campus_page.cpp
    src/ui/converter_page.cpp
    src/ui/page_header.cpp
    src/ui/page_header.h
    src/ui/empty_state.cpp
    src/ui/empty_state.h
    src/ui/sparkline.cpp
    src/ui/sparkline.h
    src/ui/toast.cpp
    src/ui/toast.h
    src/ui/projector_guide.cpp
    src/ui/projector_page.cpp
    src/ui/clip_window.cpp
    src/ui/clip_actions.cpp
    src/ui/clip_popup.cpp
    src/ui/clean_window.cpp
    src/ui/settings_page.cpp
    src/ui/update_dialog.cpp
    src/ui/simple_pages.cpp
    src/ui/workbench_window.cpp
)

target_include_directories(NaiwaWorkbench PRIVATE src)
target_link_libraries(NaiwaWorkbench PRIVATE
    Qt6::Widgets Qt6::Gui Qt6::Core Qt6::Network Qt6::Concurrent Qt6::Sql
    psapi advapi32 shell32 user32 winmm crypt32 iphlpapi ole32 dwmapi
)
target_compile_options(NaiwaWorkbench PRIVATE /utf-8 /W3)

# 备忘：皮肤和动画帧不走 qrc（9.8 MB、1100+ 文件），构建后原样复制到 exe 旁边。
add_custom_command(TARGET NaiwaWorkbench POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/src/resources/skin_naiva"
            "$<TARGET_FILE_DIR:NaiwaWorkbench>/resources/skin_naiva"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_SOURCE_DIR}/src/resources/清理规则.json"
            "$<TARGET_FILE_DIR:NaiwaWorkbench>/resources/清理规则.json"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/src/resources/projector/tools"
            "$<TARGET_FILE_DIR:NaiwaWorkbench>/tools"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/src/resources/convert/ffmpeg"
            "$<TARGET_FILE_DIR:NaiwaWorkbench>/tools/ffmpeg"
    COMMENT "Copying naiva skin, clean rules, projector tools and ffmpeg")

if (MSVC)
    target_compile_definitions(NaiwaWorkbench PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
