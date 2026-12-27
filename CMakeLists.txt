cmake_minimum_required(VERSION 3.21)
project(QuirewiseTxt VERSION 0.9.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(CTest)

option(QUIREWISE_BUILD_SHARED "Build Quirewise libraries as shared libraries" OFF)
option(QUIREWISE_TXT_BUILD_M5_ENCODING
    "Build the optional M5 plain-text encoding preprocessing target" OFF)
option(QUIREWISE_TXT_BUILD_M5_TEXT_IR
    "Build the optional M5 TXT/Markdown Flow QWIR dialect target" OFF)

if(QUIREWISE_BUILD_SHARED)
    set(QW_LIBRARY_TYPE SHARED)
else()
    set(QW_LIBRARY_TYPE STATIC)
endif()

if(QUIREWISE_TXT_BUILD_M5_TEXT_IR)
    if(NOT TARGET Quirewise::Ir)
        if(QUIREWISE_IR_SOURCE_DIR)
            add_subdirectory("${QUIREWISE_IR_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-ir")
        else()
            find_package(QuirewiseIr CONFIG REQUIRED)
        endif()
    endif()
    if(NOT TARGET Quirewise::Layout)
        if(QUIREWISE_LAYOUT_SOURCE_DIR)
            set(_QW_TXT_SAVED_BUILD_TESTING ${BUILD_TESTING})
            set(BUILD_TESTING OFF)
            add_subdirectory("${QUIREWISE_LAYOUT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-layout")
            set(BUILD_TESTING ${_QW_TXT_SAVED_BUILD_TESTING})
            unset(_QW_TXT_SAVED_BUILD_TESTING)
        else()
            find_package(QuirewiseLayout CONFIG REQUIRED)
        endif()
    endif()
    if(NOT TARGET Quirewise::Shaping)
        if(QUIREWISE_SHAPING_SOURCE_DIR)
            set(_QW_TXT_SAVED_BUILD_TESTING ${BUILD_TESTING})
            set(BUILD_TESTING OFF)
            add_subdirectory("${QUIREWISE_SHAPING_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-shaping")
            install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/quirewise-shaping/_deps/quirewise-unicode/cmake_install.cmake")
            set(BUILD_TESTING ${_QW_TXT_SAVED_BUILD_TESTING} CACHE BOOL "" FORCE)
            set(BUILD_TESTING ${_QW_TXT_SAVED_BUILD_TESTING})
            unset(_QW_TXT_SAVED_BUILD_TESTING)
        else()
            find_package(QuirewiseShaping CONFIG REQUIRED)
        endif()
    endif()
    if(NOT TARGET Quirewise::Font)
        if(QUIREWISE_FONT_SOURCE_DIR)
            set(_QW_TXT_SAVED_BUILD_TESTING ${BUILD_TESTING})
            set(BUILD_TESTING OFF)
            add_subdirectory("${QUIREWISE_FONT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-font")
            set(BUILD_TESTING ${_QW_TXT_SAVED_BUILD_TESTING} CACHE BOOL "" FORCE)
            set(BUILD_TESTING ${_QW_TXT_SAVED_BUILD_TESTING})
            unset(_QW_TXT_SAVED_BUILD_TESTING)
        else()
            find_package(QuirewiseFont CONFIG REQUIRED)
        endif()
    endif()
    add_library(quirewise_txt_m5_ir ${QW_LIBRARY_TYPE}
        src/m5_text_ir.c src/m5_reflow.c src/m5_clusters.c)
    add_library(Quirewise::TxtM5Ir ALIAS quirewise_txt_m5_ir)
    set_target_properties(quirewise_txt_m5_ir PROPERTIES
        EXPORT_NAME TxtM5Ir OUTPUT_NAME quirewise_txt_m5_ir
        POSITION_INDEPENDENT_CODE ON C_STANDARD 11 C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF)
    target_compile_features(quirewise_txt_m5_ir PUBLIC c_std_11)
    target_include_directories(quirewise_txt_m5_ir PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    target_link_libraries(quirewise_txt_m5_ir PUBLIC
        Quirewise::Txt Quirewise::Ir Quirewise::Layout Quirewise::Shaping Quirewise::Font
        Quirewise::Unicode)
    if(QUIREWISE_BUILD_SHARED)
        target_compile_definitions(quirewise_txt_m5_ir PRIVATE QUIREWISE_TXT_M5_IR_EXPORTS
            PUBLIC QUIREWISE_TXT_M5_IR_SHARED)
        if(NOT WIN32)
            set_target_properties(quirewise_txt_m5_ir PROPERTIES
                C_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
        endif()
    endif()
    if(MSVC)
        target_compile_options(quirewise_txt_m5_ir PRIVATE /W4)
    else()
        target_compile_options(quirewise_txt_m5_ir PRIVATE -Wall -Wextra -Wpedantic
            -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
    endif()
    install(TARGETS quirewise_txt_m5_ir EXPORT QuirewiseTxtM5IrTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES include/quirewise/txt/m5_text_ir.h
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/quirewise/txt")
    install(EXPORT QuirewiseTxtM5IrTargets FILE QuirewiseTxtM5IrTargets.cmake
        NAMESPACE Quirewise:: DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxtM5Ir")
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuirewiseTxtM5IrConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5IrConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxtM5Ir")
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5IrConfigVersion.cmake"
        VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMajorVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5IrConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5IrConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxtM5Ir")
    if(BUILD_TESTING)
        add_executable(quirewise_txt_m5_ir_test tests/m5_text_ir_test.c)
        target_compile_features(quirewise_txt_m5_ir_test PRIVATE c_std_11)
        target_link_libraries(quirewise_txt_m5_ir_test PRIVATE
            Quirewise::TxtM5Ir)
        if(QUIREWISE_TXT_BUILD_M5_ENCODING)
            target_link_libraries(quirewise_txt_m5_ir_test PRIVATE Quirewise::TxtM5)
        else()
            # The round-trip fixture uses the decoder even in an IR-only build.
            target_sources(quirewise_txt_m5_ir_test PRIVATE src/m5_encoding.c)
        endif()
        target_compile_definitions(quirewise_txt_m5_ir_test PRIVATE
            QWTXT_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
        add_test(NAME quirewise_txt_m5_ir COMMAND quirewise_txt_m5_ir_test)
    endif()
endif()

if(NOT TARGET Quirewise::Core)
    if(QUIREWISE_CORE_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CORE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-core")
    else()
        find_package(QuirewiseCore CONFIG REQUIRED)
    endif()
endif()

file(GLOB_RECURSE QW_TXT_ABSORBED CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/*.c")

add_library(quirewise_txt ${QW_LIBRARY_TYPE}
    src/txt.c
    src/text_common.c
    src/text_html_write.c
    src/text_md_write.c
    src/text_family.c
    src/html.c
    src/html_tokenizer.c
    src/html_elements.c
    src/markdown.c
    src/markdown_inline.c
    src/markdown_verbatim.c
    src/markdown_blocks.c
    src/text_provider.c
    src/text_reader.c
    ${QW_TXT_ABSORBED})
add_library(Quirewise::Txt ALIAS quirewise_txt)
set_target_properties(quirewise_txt PROPERTIES
    EXPORT_NAME Txt
    POSITION_INDEPENDENT_CODE ON
    C_STANDARD 11
    C_STANDARD_REQUIRED ON)
target_compile_features(quirewise_txt PUBLIC c_std_11)
target_include_directories(quirewise_txt
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/text/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/text/src/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/text/src/formats/text"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/text/src/formats/spreadsheet"
    PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
if(NOT TARGET Quirewise::Types)
    if(QUIREWISE_TYPES_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_TYPES_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-types")
    else()
        find_package(QuirewiseTypes CONFIG REQUIRED)
    endif()
endif()
if(NOT TARGET Quirewise::Charset)
    if(QUIREWISE_CHARSET_SOURCE_DIR)
        add_subdirectory("${QUIREWISE_CHARSET_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/quirewise-charset")
    else()
        find_package(QuirewiseCharset CONFIG REQUIRED)
    endif()
endif()
target_compile_definitions(quirewise_txt PRIVATE
    QUIREWISE_STANDALONE_PLAIN_TEXT_PARSER=1
    QUIREWISE_TXT_STANDALONE_PLAIN_TEXT_PARSER=1)
target_link_libraries(quirewise_txt PUBLIC Quirewise::Core PRIVATE Quirewise::Types Quirewise::Charset)

if(MSVC)
    target_compile_options(quirewise_txt PRIVATE /W4)
else()
    target_compile_options(quirewise_txt PRIVATE -Wall -Wextra -Wpedantic
        -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
endif()

install(TARGETS quirewise_txt EXPORT QuirewiseTxtTargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    PATTERN "internal" EXCLUDE
    PATTERN "m5_encoding.h" EXCLUDE
    PATTERN "m5_text_ir.h" EXCLUDE)
install(EXPORT QuirewiseTxtTargets
    FILE QuirewiseTxtTargets.cmake
    NAMESPACE Quirewise::
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxt")

configure_package_config_file(
    cmake/QuirewiseTxtConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtConfig.cmake"
    INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxt")
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtConfigVersion.cmake"
    VERSION "${PROJECT_VERSION}"
    COMPATIBILITY SameMajorVersion)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtConfigVersion.cmake"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxt")

if(BUILD_TESTING)
    add_executable(quirewise_txt_test tests/txt_test.c)
    target_compile_features(quirewise_txt_test PRIVATE c_std_11)
    target_link_libraries(quirewise_txt_test PRIVATE Quirewise::Txt)
    add_test(NAME quirewise_txt COMMAND quirewise_txt_test)

    foreach(_qw_text_test IN ITEMS html_to_markdown_test markdown_render_test text_fuzz_smoke)
        add_executable(quirewise_text_${_qw_text_test} tests/${_qw_text_test}.c)
        target_compile_features(quirewise_text_${_qw_text_test} PRIVATE c_std_11)
        target_include_directories(quirewise_text_${_qw_text_test} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/text/src"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/text/src/core"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/v03/text/src/formats/text")
        target_link_libraries(quirewise_text_${_qw_text_test} PRIVATE Quirewise::Txt)
        add_test(NAME quirewise_text_${_qw_text_test} COMMAND quirewise_text_${_qw_text_test})
    endforeach()

    add_executable(quirewise_html_test tests/html_test.c)
    target_compile_features(quirewise_html_test PRIVATE c_std_11)
    target_link_libraries(quirewise_html_test PRIVATE Quirewise::Txt)
    add_test(NAME quirewise_html COMMAND quirewise_html_test)

    add_executable(quirewise_text_write_test tests/write_test.c)
    target_compile_features(quirewise_text_write_test PRIVATE c_std_11)
    target_link_libraries(quirewise_text_write_test PRIVATE Quirewise::Txt)
    add_test(NAME quirewise_text_write COMMAND quirewise_text_write_test)

    add_executable(quirewise_markdown_test tests/markdown_test.c)
    target_compile_features(quirewise_markdown_test PRIVATE c_std_11)
    target_link_libraries(quirewise_markdown_test PRIVATE Quirewise::Txt)
    add_test(NAME quirewise_markdown COMMAND quirewise_markdown_test)
endif()

# Optional M5-B encoding preprocessing. Default build above is unchanged.
if(QUIREWISE_TXT_BUILD_M5_ENCODING)
    add_library(quirewise_txt_m5 ${QW_LIBRARY_TYPE} src/m5_encoding.c)
    add_library(Quirewise::TxtM5 ALIAS quirewise_txt_m5)
    set_target_properties(quirewise_txt_m5 PROPERTIES
        EXPORT_NAME TxtM5
        OUTPUT_NAME quirewise_txt_m5
        POSITION_INDEPENDENT_CODE ON
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF)
    target_compile_features(quirewise_txt_m5 PUBLIC c_std_11)
    target_include_directories(quirewise_txt_m5
        PUBLIC
            "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>"
            "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
    if(QUIREWISE_BUILD_SHARED)
        target_compile_definitions(quirewise_txt_m5
            PRIVATE QUIREWISE_TXT_M5_EXPORTS
            PUBLIC QUIREWISE_TXT_M5_SHARED)
        if(NOT WIN32)
            set_target_properties(quirewise_txt_m5 PROPERTIES
                C_VISIBILITY_PRESET hidden
                VISIBILITY_INLINES_HIDDEN ON)
        endif()
    endif()
    if(MSVC)
        target_compile_options(quirewise_txt_m5 PRIVATE /W4)
    else()
        target_compile_options(quirewise_txt_m5 PRIVATE
            -Wall -Wextra -Wpedantic -Wshadow
            -Wstrict-prototypes -Wmissing-prototypes)
    endif()
    install(TARGETS quirewise_txt_m5 EXPORT QuirewiseTxtM5Targets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    install(FILES include/quirewise/txt/m5_encoding.h
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/quirewise/txt")
    install(EXPORT QuirewiseTxtM5Targets
        FILE QuirewiseTxtM5Targets.cmake
        NAMESPACE Quirewise::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxtM5")
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/QuirewiseTxtM5Config.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5Config.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxtM5")
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5ConfigVersion.cmake"
        VERSION "${PROJECT_VERSION}" COMPATIBILITY SameMajorVersion)
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5Config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/QuirewiseTxtM5ConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/QuirewiseTxtM5")
    if(BUILD_TESTING)
        add_executable(quirewise_txt_m5_encoding_test tests/m5_encoding_test.c)
        target_compile_features(quirewise_txt_m5_encoding_test PRIVATE c_std_11)
        target_link_libraries(quirewise_txt_m5_encoding_test PRIVATE
            Quirewise::TxtM5 Quirewise::Txt)
        target_compile_definitions(quirewise_txt_m5_encoding_test PRIVATE
            QWTXT_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
        if(MSVC)
            target_compile_options(quirewise_txt_m5_encoding_test PRIVATE /W4)
        else()
            target_compile_options(quirewise_txt_m5_encoding_test PRIVATE
                -Wall -Wextra -Wpedantic)
        endif()
        add_test(NAME quirewise_txt_m5_encoding COMMAND quirewise_txt_m5_encoding_test)
    endif()
endif()

if(QUIREWISE_BUILD_SHARED AND WIN32)
    set_target_properties(quirewise_txt PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
endif()
