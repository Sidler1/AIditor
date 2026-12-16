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
aiditor_test(tst_encoding)
aiditor_test(tst_search)
aiditor_test(tst_findinfiles)
aiditor_test(tst_settings)
aiditor_test(bench_editor)

# Spawns tests/fixtures/echo_plugin.py (python3); skips itself without python3.
aiditor_test(tst_pluginprocess)
target_compile_definitions(tst_pluginprocess PRIVATE
    ECHO_PLUGIN_PATH="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/echo_plugin.py")

# Python unittest for plugins/codeclaude/main.py; skipped (not registered)
# when no Python 3 interpreter is available.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME tst_codeclaude
        COMMAND ${Python3_EXECUTABLE} -m unittest discover
                -s ${CMAKE_CURRENT_SOURCE_DIR} -p test_codeclaude.py -v)
    set_tests_properties(tst_codeclaude PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
else()
    message(STATUS "Python3 not found: tst_codeclaude is not registered")
endif()
