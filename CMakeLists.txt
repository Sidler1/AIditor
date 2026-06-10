cmake_minimum_required(VERSION 3.28)
project(AIditor VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()

qt_add_executable(AIditor
    src/main.cpp
    src/app/AssistantDock.cpp
    src/app/AssistantDock.h
    src/app/FileTreeDock.cpp
    src/app/FileTreeDock.h
    src/app/FindBar.cpp
    src/app/FindBar.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/app/SettingsDialog.cpp
    src/app/SettingsDialog.h
    src/editor/EditorWidget.cpp
    src/editor/EditorWidget.h
    src/editor/Language.cpp
    src/editor/Language.h
    src/editor/SyntaxHighlighter.cpp
    src/editor/SyntaxHighlighter.h
    src/plugins/HostServices.h
    src/plugins/PluginHost.cpp
    src/plugins/PluginHost.h
    src/plugins/PluginManifest.cpp
    src/plugins/PluginManifest.h
    src/plugins/PluginProcess.cpp
    src/plugins/PluginProcess.h
    src/plugins/PluginSandbox.cpp
    src/plugins/PluginSandbox.h
)

qt_add_resources(AIditor "theme"
    PREFIX "/"
    BASE "resources"
    FILES
        resources/theme/dark.qss
        resources/theme/icons/arrow-down.svg
        resources/theme/icons/arrow-up.svg
        resources/theme/icons/chat.svg
        resources/theme/icons/chevron-down.svg
        resources/theme/icons/chevron-up.svg
        resources/theme/icons/chevron-right.svg
        resources/theme/icons/close.svg
        resources/theme/icons/close-dim.svg
        resources/theme/icons/files.svg
        resources/theme/icons/float-dim.svg
        resources/theme/icons/folder.svg
        resources/theme/icons/folder-open.svg
        resources/theme/icons/gear.svg
        resources/theme/icons/install.svg
        resources/theme/icons/new-file.svg
        resources/theme/icons/save.svg
)

target_include_directories(AIditor PRIVATE src)
target_link_libraries(AIditor PRIVATE Qt6::Widgets)

# Single source of truth for the app version: --version reads this, not a literal.
target_compile_definitions(AIditor PRIVATE AIDITOR_VERSION="${PROJECT_VERSION}")
