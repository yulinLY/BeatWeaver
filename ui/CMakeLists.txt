cmake_minimum_required(VERSION 3.21)

# ============================================================================
#  BeatWeaver Studio —— Qt6 图形界面
#  ---------------------------------------------------------------------------
#  定位：BeatWeaver 的桌面外壳。主程序 BeatWeaverCLI.exe 是命令行工具，
#        本工程只做界面层：任务编排、模板管理、配置记录。
#
#  构建：build_ui.bat（自动探测 Qt + MSVC + Ninja）
#  依赖：Qt6 Widgets
# ============================================================================

project(BeatWeaver VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network)

qt_add_executable(BeatWeaver WIN32
    src/main.cpp
    src/MainWindow.cpp
    src/MainWindow.h
    src/ThemeManager.cpp
    src/ThemeManager.h
    src/NewTaskDialog.cpp
    src/NewTaskDialog.h
    src/TemplateDialog.cpp
    src/TemplateDialog.h
    src/TaskModel.cpp
    src/TaskModel.h
    src/AiClient.cpp
    src/AiClient.h
    src/AiFeatures.cpp
    src/AiFeatures.h
    src/AiSettingsDialog.cpp
    src/AiSettingsDialog.h
    src/AiWorker.cpp
    src/AiWorker.h
    src/GlassDialog.cpp
    src/GlassDialog.h
    src/ChartRunner.cpp
    src/ChartRunner.h
    src/RunDialog.cpp
    src/RunDialog.h
    src/BlurWindow.cpp
    src/BlurWindow.h
    src/LiveBlur.cpp
    src/LiveBlur.h
    src/GlassBackdrop.cpp
    src/GlassBackdrop.h
    resources/resources.qrc
)

target_link_libraries(BeatWeaver PRIVATE Qt6::Widgets Qt6::Network)

# 全局定义：windows.h 的 min/max 宏会和 std::min/std::max 冲突
target_compile_definitions(BeatWeaver PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)

# 可执行文件图标（资源管理器里 exe 的显示图标）。
# qt_add_executable 在 Windows 上会自动把 .rc 里的图标编进 exe。
if(WIN32)
    set(APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/beatweaver.ico")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
    target_sources(BeatWeaver PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
endif()

set_target_properties(BeatWeaver PROPERTIES
    WIN32_EXECUTABLE TRUE
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)







