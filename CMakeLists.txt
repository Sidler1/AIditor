cmake_minimum_required(VERSION 3.28)
project(AIditor VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Network Widgets)
qt_standard_project_setup()

# Everything except main() lives in a static lib so the test targets can link
# the same code the app runs (no recompiling sources per test).
qt_add_library(aiditor_lib STATIC
    src/ai/Action.cpp
    src/ai/Action.h
    src/ai/ActionRegistry.cpp
    src/ai/ActionRegistry.h
    src/ai/ContextBuilder.cpp
    src/ai/ContextBuilder.h
    src/ai/Memory.cpp
    src/ai/Memory.h
    src/ai/MemoryLog.cpp
    src/ai/MemoryLog.h
    src/ai/MemoryModes.cpp
    src/ai/MemoryModes.h
    src/ai/MemoryPolicy.cpp
    src/ai/MemoryPolicy.h
    src/ai/MemoryService.cpp
    src/ai/MemoryService.h
    src/ai/MemoryStore.cpp
    src/ai/MemoryStore.h
    src/ai/PackageBuilder.cpp
    src/ai/PackageBuilder.h
    src/ai/TemplateRenderer.cpp
    src/ai/TemplateRenderer.h
    src/ai/TemplateStore.cpp
    src/ai/TemplateStore.h
    src/app/AssistantDock.cpp
    src/app/AssistantDock.h
    src/app/AssistantMessageWidget.cpp
    src/app/AssistantMessageWidget.h
    src/app/CommandPalette.cpp
    src/app/CommandPalette.h
    src/app/DialogButtonLocalizer.cpp
    src/app/DialogButtonLocalizer.h
    src/app/DockTitleBar.cpp
    src/app/DockTitleBar.h
    src/app/FileIconProvider.cpp
    src/app/FileIconProvider.h
    src/app/FileTreeDock.cpp
    src/app/FileTreeDock.h
    src/app/FindBar.cpp
    src/app/FindBar.h
    src/app/GitFileSystemModel.cpp
    src/app/GitFileSystemModel.h
    src/app/GitStatus.cpp
    src/app/GitStatus.h
    src/app/FindInFilesDock.cpp
    src/app/FindInFilesDock.h
    src/app/MainWindow.cpp
    src/app/MainWindow.h
    src/app/NavigationHistory.cpp
    src/app/NavigationHistory.h
    src/app/ProjectFileIndex.cpp
    src/app/ProjectFileIndex.h
    src/app/SettingsDialog.cpp
    src/app/SettingsDialog.h
    src/app/SettingsJson.cpp
    src/app/SettingsJson.h
    src/app/WelcomeWidget.cpp
    src/app/WelcomeWidget.h
    src/context/StructuredContext.cpp
    src/context/StructuredContext.h
    src/core/Fingerprint.cpp
    src/core/Fingerprint.h
    src/editor/CodeTooltip.cpp
    src/editor/CodeTooltip.h
    src/editor/CompletionPopup.cpp
    src/editor/CompletionPopup.h
    src/editor/DiagnosticMarks.cpp
    src/editor/DiagnosticMarks.h
    src/editor/EditorWidget.cpp
    src/editor/EditorWidget.h
    src/editor/Language.cpp
    src/editor/Language.h
    src/editor/LanguageFeatures.cpp
    src/editor/LanguageFeatures.h
    src/editor/MarkdownHtml.cpp
    src/editor/MarkdownHtml.h
    src/editor/OverlayScrollBar.cpp
    src/editor/OverlayScrollBar.h
    src/editor/RecoveryStore.cpp
    src/editor/RecoveryStore.h
    src/editor/SyntaxHighlighter.cpp
    src/editor/SyntaxHighlighter.h
    src/editor/TextPositions.cpp
    src/editor/TextPositions.h
    src/lsp/LspClient.cpp
    src/lsp/LspClient.h
    src/lsp/LspFrameParser.cpp
    src/lsp/LspFrameParser.h
    src/lsp/LspServers.cpp
    src/lsp/LspServers.h
    src/lsp/LspTypes.h
    src/plugins/AssistantTools.cpp
    src/plugins/AssistantTools.h
    src/plugins/EditApproval.cpp
    src/plugins/EditApproval.h
    src/plugins/HostServices.h
    src/plugins/LineDiff.cpp
    src/plugins/LineDiff.h
    src/plugins/NetworkProxy.cpp
    src/plugins/NetworkProxy.h
    src/plugins/PathConfinement.cpp
    src/plugins/PathConfinement.h
    src/plugins/PermissionDialog.cpp
    src/plugins/PermissionDialog.h
    src/plugins/PluginHost.cpp
    src/plugins/PluginHost.h
    src/plugins/PluginInstaller.cpp
    src/plugins/PluginInstaller.h
    src/plugins/PluginManifest.cpp
    src/plugins/PluginManifest.h
    src/plugins/PluginProcess.cpp
    src/plugins/PluginProcess.h
    src/plugins/PluginSandbox.cpp
    src/plugins/PluginSandbox.h
    src/syntax/Grammar.cpp
    src/syntax/Grammar.h
    src/syntax/SyntaxService.cpp
    src/syntax/SyntaxService.h
    src/syntax/SyntaxTree.cpp
    src/syntax/SyntaxTree.h
    src/ui/ActionCommands.cpp
    src/ui/ActionCommands.h
    src/ui/ActionImportDialog.cpp
    src/ui/ActionImportDialog.h
    src/ui/ActionsPage.cpp
    src/ui/ActionsPage.h
    src/ui/DiffPreview.cpp
    src/ui/DiffPreview.h
    src/ui/LocationsPanel.cpp
    src/ui/LocationsPanel.h
    src/ui/MemoryDialogs.cpp
    src/ui/MemoryDialogs.h
    src/ui/MemoryPage.cpp
    src/ui/MemoryPage.h
    src/ui/PageWidgets.cpp
    src/ui/PageWidgets.h
)
target_include_directories(aiditor_lib PUBLIC src)
target_link_libraries(aiditor_lib PUBLIC Qt6::Network Qt6::Widgets)
# Single source of truth for the app version: --version reads this, not a literal.
target_compile_definitions(aiditor_lib PUBLIC AIDITOR_VERSION="${PROJECT_VERSION}")
include(cmake/TreeSitter.cmake)

# Part of the library, so that the tests check the same default actions.
qt_add_resources(aiditor_lib "ai"
    PREFIX "/"
    BASE "resources"
    FILES
        resources/ai/actions.json
)

qt_add_executable(AIditor src/main.cpp)
target_link_libraries(AIditor PRIVATE aiditor_lib)

# Runs in the sandbox of plugins with a network right. It must lie next to AIditor.
# Linux only, like the sandbox.
if(LINUX)
    find_package(Threads REQUIRED)
    add_executable(aiditor-netbridge src/netbridge/main.cpp)
    set_target_properties(aiditor-netbridge PROPERTIES AUTOMOC OFF)
    target_link_libraries(aiditor-netbridge PRIVATE Threads::Threads)
endif()

qt_add_resources(AIditor "theme"
    PREFIX "/"
    BASE "resources"
    FILES
        resources/theme/dark.qss
        resources/theme/icons/arrow-down.svg
        resources/theme/icons/arrow-up.svg
        resources/theme/icons/branch.svg
        resources/theme/icons/chat.svg
        resources/theme/icons/chat-empty.svg
        resources/theme/icons/chat-on.svg
        resources/theme/icons/check.svg
        resources/theme/icons/check-disabled.svg
        resources/theme/icons/chevron-down.svg
        resources/theme/icons/chevron-left.svg
        resources/theme/icons/chevron-left-disabled.svg
        resources/theme/icons/chevron-up.svg
        resources/theme/icons/chevron-right.svg
        resources/theme/icons/chevron-right-disabled.svg
        resources/theme/icons/close.svg
        resources/theme/icons/close-dim.svg
        resources/theme/icons/copy.svg
        resources/theme/icons/copy-done.svg
        resources/theme/icons/dot.svg
        resources/theme/icons/file.svg
        resources/theme/icons/file-cmake.svg
        resources/theme/icons/file-code.svg
        resources/theme/icons/file-cpp.svg
        resources/theme/icons/file-json.svg
        resources/theme/icons/file-md.svg
        resources/theme/icons/file-py.svg
        resources/theme/icons/files.svg
        resources/theme/icons/files-on.svg
        resources/theme/icons/float-dim.svg
        resources/theme/icons/folder.svg
        resources/theme/icons/folder-open.svg
        resources/theme/icons/gear.svg
        resources/theme/icons/install.svg
        resources/theme/icons/match-case.svg
        resources/theme/icons/match-case-on.svg
        resources/theme/icons/menu.svg
        resources/theme/icons/new-file.svg
        resources/theme/icons/plugin.svg
        resources/theme/icons/plus.svg
        resources/theme/icons/radio-dot.svg
        resources/theme/icons/radio-dot-disabled.svg
        resources/theme/icons/regex.svg
        resources/theme/icons/regex-on.svg
        resources/theme/icons/save.svg
        resources/theme/icons/search.svg
        resources/theme/icons/send.svg
        resources/theme/icons/split.svg
        resources/theme/icons/stop.svg
        resources/theme/icons/whole-word.svg
        resources/theme/icons/whole-word-on.svg
)

enable_testing()
add_subdirectory(tests)
