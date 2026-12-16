# Optional tree-sitter parsers, see docs/features/syntax.md. For each grammar
# that is available, aiditor_lib links it and defines AIDITOR_TREE_SITTER_<NAME>.
option(AIDITOR_TREE_SITTER "Use tree-sitter if the library is installed" ON)
set(AIDITOR_GRAMMARS "") # the available ones, e.g. "cpp;python"

# Uses the installed grammar, else the bundled release archive.
function(aiditor_add_grammar name version sha256)
    string(TOUPPER ${name} upper)
    pkg_check_modules(TREE_SITTER_${upper} IMPORTED_TARGET tree-sitter-${name})
    if(TREE_SITTER_${upper}_FOUND)
        set(target PkgConfig::TREE_SITTER_${upper})
    else()
        set(release tree-sitter-${name}-${version})
        set(archive ${CMAKE_CURRENT_SOURCE_DIR}/third_party/tree-sitter/${release}.tar.gz)
        if(NOT EXISTS ${archive})
            message(WARNING "tree-sitter: no ${name} grammar, building without it")
            return()
        endif()
        file(SHA256 ${archive} actual)
        if(NOT actual STREQUAL sha256)
            message(FATAL_ERROR "${archive} does not match its SHA-256")
        endif()
        set(root ${CMAKE_CURRENT_BINARY_DIR}/third_party)
        file(ARCHIVE_EXTRACT INPUT ${archive} DESTINATION ${root}
            PATTERNS ${release}/src/* ${release}/LICENSE)
        set(target tree_sitter_${name})
        add_library(${target} STATIC
            ${root}/${release}/src/parser.c ${root}/${release}/src/scanner.c)
        target_include_directories(${target} PRIVATE ${root}/${release}/src)
        set_target_properties(${target} PROPERTIES
            AUTOMOC OFF POSITION_INDEPENDENT_CODE ON)
    endif()
    target_link_libraries(aiditor_lib PUBLIC ${target})
    target_compile_definitions(aiditor_lib PUBLIC AIDITOR_TREE_SITTER_${upper})
    set(AIDITOR_GRAMMARS ${AIDITOR_GRAMMARS} ${name} PARENT_SCOPE)
endfunction()

if(AIDITOR_TREE_SITTER)
    find_package(PkgConfig)
    if(PkgConfig_FOUND)
        pkg_check_modules(TREE_SITTER IMPORTED_TARGET tree-sitter>=0.20.8)
    endif()
    if(TREE_SITTER_FOUND)
        enable_language(C) # the bundled grammars are C
        aiditor_add_grammar(cpp 0.23.4
            7a2c55afe3028f4105f25762ea58cc16537d1f5a1dcd9cca90410b3cd5d46051)
        aiditor_add_grammar(python 0.23.6
            630a0f45eccd9b69a66a07bf47d1568e96a9c855a2f30e0921c8af7121e8af96)
        target_link_libraries(aiditor_lib PUBLIC PkgConfig::TREE_SITTER)
    else()
        message(WARNING "tree-sitter 0.20.8 or newer not found, building without it")
    endif()
endif()
message(STATUS "tree-sitter grammars: ${AIDITOR_GRAMMARS}")
