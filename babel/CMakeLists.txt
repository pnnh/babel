set(APP_NAME Babel)

# 查找并引用Qt库
find_package(
        Qt6
        COMPONENTS Core
        Qml
        Quick
        Gui
        QuickControls2
        Widgets
        ShaderTools
        QuickDialogs2
        Network
        REQUIRED)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

qt_policy(SET QTP0001 NEW)
qt_policy(SET QTP0004 NEW)

qt_standard_project_setup()

file(GLOB_RECURSE SOURCES
        main.cpp )

qt_add_executable(${APP_NAME} MACOSX_BUNDLE WIN32 MANUAL_FINALIZATION)
target_sources(${APP_NAME} PUBLIC ${SOURCES})

target_link_libraries(
        ${APP_NAME}
        PRIVATE Qt6::Core
        Qt6::Qml
        Qt6::Quick
        Qt6::Gui
        Qt6::QuickControls2
        Qt6::Widgets
        Qt6::QuickDialogs2
        Qt6::Network)

include_directories(${CMAKE_CURRENT_SOURCE_DIR})
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/content/sources)

file(GLOB_RECURSE ASSETS_SOURCES
        RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
        content/*.png
        content/*.svg
        content/*.jpeg
        content/*.webp)

# 020-gwoyeu-auxiliary-radical：随包分发的精简白霜（1.0.6 Top 10万）拼音词库与
# `schemes/` 辅助方案（小鹤 8105 鹤形、纯国罗 8105 与 Top 10万 + 音形分离后缀表）以及许可声明一并
# 内嵌为 Qt 资源，使用非递归 GLOB 防止根目录与 `schemes/` 子目录重复打包。
file(GLOB DICTIONARY_SOURCES
        RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
        content/dictionaries/*.dict.yaml
        content/dictionaries/LICENSE-rime-frost.txt
        content/dictionaries/NOTICE-rime-frost.txt
        content/dictionaries/NOTICE-english-wordfreq.txt
        content/dictionaries/common-english-words.txt
        content/dictionaries/schemes/xiaohe_shapes.tsv
        content/dictionaries/schemes/gwoyeu_8105.dict.yaml
        content/dictionaries/schemes/gwoyeu_top100k.dict.yaml
        content/dictionaries/schemes/gwoyeu_radicals.tsv)
list(APPEND ASSETS_SOURCES ${DICTIONARY_SOURCES})

file(GLOB_RECURSE QUICK_SOURCES
        RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}
        content/*.qml)

qt_add_qml_module(
        ${APP_NAME}
        URI
        quick
        VERSION
        1.0
        RESOURCES
        ${ASSETS_SOURCES} 
        QML_FILES
        ${QUICK_SOURCES}) 
 
# 查找并引用日志库
find_package(spdlog CONFIG REQUIRED)
target_link_libraries(${APP_NAME} PUBLIC spdlog::spdlog)

# 查找并引用Boost库
set(Boost_USE_STATIC_LIBS ON)
set(Boost_USE_MULTITHREADED ON)
find_package(Boost COMPONENTS system filesystem REQUIRED)
target_include_directories(${APP_NAME} PUBLIC ${Boost_INCLUDE_DIRS})
target_link_libraries(${APP_NAME} PUBLIC ${Boost_LIBRARIES})
 
# 查找并引用Sqlite解析库
find_package(unofficial-sqlite3 CONFIG REQUIRED)
target_link_libraries(${APP_NAME} PUBLIC unofficial::sqlite3::sqlite3)

# 引用本特性（001-floating-ime-converter）新增的 babel_core 业务逻辑静态库
add_subdirectory(src)
target_link_libraries(${APP_NAME} PUBLIC babel_core)

# 完成 Qt 目标配置
qt_finalize_target(${APP_NAME})

# 配置 macOS 应用图标与自有域名 Bundle ID，并创建便捷可执行软链接
if (APPLE)
    set(BABEL_APP_ICON_SRC "${CMAKE_SOURCE_DIR}/macos/BabelInputMethod/Resources/AppIcon.icns")
    set_target_properties(${APP_NAME} PROPERTIES
        MACOSX_BUNDLE_ICON_FILE "AppIcon"
        MACOSX_BUNDLE_GUI_IDENTIFIER "xyz.huable.babel"
        MACOSX_BUNDLE_BUNDLE_NAME "Babel"
    )
    add_custom_command(TARGET ${APP_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:${APP_NAME}>/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${BABEL_APP_ICON_SRC}"
            "$<TARGET_BUNDLE_CONTENT_DIR:${APP_NAME}>/Resources/AppIcon.icns"
        COMMAND /usr/libexec/PlistBuddy -c "Delete :CFBundleIconFile" "$<TARGET_BUNDLE_CONTENT_DIR:${APP_NAME}>/Info.plist" || true
        COMMAND /usr/libexec/PlistBuddy -c "Add :CFBundleIconFile string AppIcon" "$<TARGET_BUNDLE_CONTENT_DIR:${APP_NAME}>/Info.plist" || true
        COMMAND /usr/libexec/PlistBuddy -c "Delete :NSAppSleepDisabled" "$<TARGET_BUNDLE_CONTENT_DIR:${APP_NAME}>/Info.plist" || true
        COMMAND /usr/libexec/PlistBuddy -c "Add :NSAppSleepDisabled bool true" "$<TARGET_BUNDLE_CONTENT_DIR:${APP_NAME}>/Info.plist" || true
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin"
        COMMAND ${CMAKE_COMMAND} -E create_symlink
            "$<TARGET_FILE:${APP_NAME}>"
            "${CMAKE_BINARY_DIR}/bin/Babel"
        COMMENT "Configuring macOS AppIcon.icns and creating symlink for Babel executable in bin/ directory"
    )
endif ()

