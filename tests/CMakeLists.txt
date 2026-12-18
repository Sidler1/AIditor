find_package(Qt6 6.5 REQUIRED COMPONENTS Test)

# Each test is a QtTest executable linked against the app's static lib and run
# under the offscreen platform so it needs no display (works in CI).
function(aiditor_test name)
    qt_add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE aiditor_lib Qt6::Test)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endfunction()

aiditor_test(tst_manifest)
target_compile_definitions(tst_manifest PRIVATE
    AIDITOR_PLUGINS="${CMAKE_CURRENT_SOURCE_DIR}/../plugins")
aiditor_test(tst_encoding)
aiditor_test(tst_search)
aiditor_test(tst_findinfiles)
aiditor_test(tst_projectfileindex)
aiditor_test(tst_commandpalette)
target_compile_definitions(tst_commandpalette PRIVATE
    AIDITOR_THEME="${CMAKE_CURRENT_SOURCE_DIR}/../resources/theme/dark.qss")
aiditor_test(tst_explorerrename)
aiditor_test(tst_explorerdelete)
aiditor_test(tst_explorercontext)
aiditor_test(tst_explorerhidden)
aiditor_test(tst_navigationhistory)
aiditor_test(tst_gobackforward)
aiditor_test(tst_settings)
aiditor_test(tst_shortcutconflict)
aiditor_test(tst_settingsjson)
aiditor_test(tst_settingsplugins)
target_compile_definitions(tst_settingsjson PRIVATE
    AIDITOR_THEME="${CMAKE_CURRENT_SOURCE_DIR}/../resources/theme/dark.qss")
aiditor_test(tst_gitstatus)
aiditor_test(tst_pathconfinement)
aiditor_test(tst_plugininstaller)
aiditor_test(tst_networkproxy)
aiditor_test(tst_pluginhost)
target_compile_definitions(tst_pluginhost PRIVATE
    AIDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
aiditor_test(tst_editapproval)
aiditor_test(tst_diffpreview)
aiditor_test(tst_assistantstream)
aiditor_test(bench_editor)
aiditor_test(bench_assistant)
target_compile_definitions(bench_assistant PRIVATE
    AIDITOR_THEME="${CMAKE_CURRENT_SOURCE_DIR}/../resources/theme/dark.qss")
aiditor_test(tst_treesitter)
aiditor_test(tst_editorsyntax)
aiditor_test(tst_highlight_markup)
aiditor_test(tst_highlight_rust)
aiditor_test(tst_editorgutter)
target_compile_definitions(tst_editorgutter PRIVATE
    AIDITOR_THEME="${CMAKE_CURRENT_SOURCE_DIR}/../resources/theme/dark.qss")
aiditor_test(tst_editorindent)
aiditor_test(tst_editorreload)
aiditor_test(tst_editorexternal)
aiditor_test(tst_recoverystore)
aiditor_test(tst_recoveryrestore)
aiditor_test(tst_statusindent)
aiditor_test(tst_indentwidth)
aiditor_test(tst_linecomment)
aiditor_test(tst_linecommands)
aiditor_test(tst_mainwindowlinecommands)
aiditor_test(tst_codemarks)
aiditor_test(tst_actions)
aiditor_test(tst_memory)
aiditor_test(tst_memorymodes)
target_compile_definitions(tst_memorymodes PRIVATE
    AIDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
aiditor_test(tst_fingerprint)
aiditor_test(tst_aipackage)
target_compile_definitions(tst_aipackage PRIVATE
    AIDITOR_PLUGINS="${CMAKE_CURRENT_SOURCE_DIR}/../plugins"
    AIDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
aiditor_test(tst_refactorflow)
target_compile_definitions(tst_refactorflow PRIVATE
    AIDITOR_PLUGINS="${CMAKE_CURRENT_SOURCE_DIR}/../plugins"
    AIDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
aiditor_test(tst_contextbuilder)
add_subdirectory(eval)
aiditor_test(tst_dialogbuttons)
aiditor_test(tst_hinttext)
target_compile_definitions(tst_hinttext PRIVATE
    AIDITOR_PLUGINS="${CMAKE_CURRENT_SOURCE_DIR}/../plugins"
    AIDITOR_THEME="${CMAKE_CURRENT_SOURCE_DIR}/../resources/theme/dark.qss")
aiditor_test(tst_docktitlebar)
target_compile_definitions(tst_docktitlebar PRIVATE
    AIDITOR_THEME="${CMAKE_CURRENT_SOURCE_DIR}/../resources/theme/dark.qss")
aiditor_test(tst_tabbar)
target_compile_definitions(tst_tabbar PRIVATE
    AIDITOR_THEME="${CMAKE_CURRENT_SOURCE_DIR}/../resources/theme/dark.qss")
aiditor_test(tst_sessionplaces)
aiditor_test(tst_actionsui)
target_compile_definitions(tst_actionsui PRIVATE
    AIDITOR_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

# Tests that need a Python 3 interpreter: the app itself builds without one.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    foreach(name tst_pluginprocess tst_lspclient tst_languagefeatures tst_structuredcontext
                 tst_completion)
        aiditor_test(${name})
        target_compile_definitions(${name} PRIVATE
            PYTHON3_EXECUTABLE="${Python3_EXECUTABLE}"
            FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
    endforeach()

    # The other cases of these tests need no interpreter.
    target_compile_definitions(tst_gobackforward PRIVATE
        PYTHON3_EXECUTABLE="${Python3_EXECUTABLE}"
        FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
    target_compile_definitions(tst_contextbuilder PRIVATE
        PYTHON3_EXECUTABLE="${Python3_EXECUTABLE}"
        FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

    if(TARGET aiditor-netbridge)
        aiditor_test(tst_pluginsandbox)
        target_compile_definitions(tst_pluginsandbox PRIVATE
            PYTHON3_EXECUTABLE="${Python3_EXECUTABLE}")
        # The app looks for the program next to itself.
        add_dependencies(tst_pluginsandbox aiditor-netbridge)
        add_custom_command(TARGET tst_pluginsandbox POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E create_symlink
                $<TARGET_FILE:aiditor-netbridge>
                ${CMAKE_CURRENT_BINARY_DIR}/aiditor-netbridge)
    endif()

    add_test(NAME tst_codeclaude
        COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_CURRENT_SOURCE_DIR}/test_codeclaude.py -v)
else()
    message(WARNING "Python 3 not found: tst_pluginprocess, tst_lspclient, tst_languagefeatures, tst_structuredcontext, tst_completion and tst_codeclaude are not registered")
endif()
