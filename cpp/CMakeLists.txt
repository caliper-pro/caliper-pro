cmake_minimum_required(VERSION 3.21)
project(CaliperPRONative LANGUAGES C CXX)

include(CTest)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Source files are UTF-8.  Without this flag MSVC decodes Cyrillic string
# literals using the active ANSI code page, producing mojibake such as "Рџ..."
# in native dialogs.
if (MSVC)
    add_compile_options(/utf-8)
endif()

# Unicorn supplies a real CPU execution engine for safe, isolated analysis.
# Prefer a package already installed by the user; the pinned source build is
# opt-in so offline/default builds remain reproducible.
option(CALIPER_FETCH_UNICORN "Fetch and build Unicorn Engine 2.1.4" OFF)
set(CALIPER_UNICORN_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/unicorn" CACHE PATH "Unicorn Engine package root")
find_package(unicorn CONFIG QUIET)
set(CALIPER_UNICORN_TARGET "")
if (TARGET unicorn::unicorn)
    set(CALIPER_UNICORN_TARGET unicorn::unicorn)
elseif (TARGET unicorn)
    set(CALIPER_UNICORN_TARGET unicorn)
elseif (EXISTS "${CALIPER_UNICORN_ROOT}/include/unicorn/unicorn.h")
    find_library(CALIPER_UNICORN_LIBRARY NAMES unicorn PATHS "${CALIPER_UNICORN_ROOT}/lib" NO_DEFAULT_PATH)
    if (CALIPER_UNICORN_LIBRARY)
        add_library(caliper_unicorn UNKNOWN IMPORTED)
        set_target_properties(caliper_unicorn PROPERTIES
            IMPORTED_LOCATION "${CALIPER_UNICORN_LIBRARY}"
            INTERFACE_INCLUDE_DIRECTORIES "${CALIPER_UNICORN_ROOT}/include")
        set(CALIPER_UNICORN_TARGET caliper_unicorn)
    endif()
endif()

if (NOT CALIPER_UNICORN_TARGET AND CALIPER_FETCH_UNICORN)
    include(FetchContent)
    # Keep x86 emulation and include AArch64 so ARM64 images can use the same
    # in-process Unicorn execution backend when the bundled engine is built.
    set(UNICORN_ARCH "x86;aarch64" CACHE STRING "" FORCE)
    set(UNICORN_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(UNICORN_INSTALL OFF CACHE BOOL "" FORCE)
    set(UNICORN_LEGACY_STATIC_ARCHIVE OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    if (WIN32)
        find_program(CALIPER_GIT_SH sh.exe HINTS "$ENV{ProgramFiles}/Git/bin" "$ENV{ProgramFiles}/Git/usr/bin")
        if (CALIPER_GIT_SH)
            get_filename_component(CALIPER_GIT_SH_DIR "${CALIPER_GIT_SH}" DIRECTORY)
            set(ENV{PATH} "${CALIPER_GIT_SH_DIR};$ENV{PATH}")
        endif()
    endif()
    FetchContent_Declare(caliper_unicorn_source
        URL https://github.com/unicorn-engine/unicorn/archive/refs/tags/2.1.4.tar.gz
        URL_HASH SHA256=EA8863F095A0136388694E5A6063AFD9BB7650E30243DD6251AF59C5CE5601F4
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(caliper_unicorn_source)
    if (TARGET unicorn)
        set(CALIPER_UNICORN_TARGET unicorn)
        target_include_directories(unicorn PUBLIC "${caliper_unicorn_source_SOURCE_DIR}/include")
    endif()
endif()

add_library(caliper_core STATIC
    src/core.cpp
    src/decoder.cpp
    src/microcode.cpp
    src/decompiler.cpp
    src/image_tables.cpp
    src/ida_views.cpp
    src/stack_frame.cpp
    src/pe_dump.cpp
    src/vm_analysis.cpp
    src/dotnet.cpp
    src/rtti.cpp
    src/driver.cpp
    src/live_process.cpp
    src/live_process_windows.cpp
    src/types.cpp
    src/binary_diff.cpp
    src/auto_analysis.cpp
    src/emulator.cpp
    src/il_emulator.cpp
    src/il_lifter.cpp
    src/plugin_host.cpp
    src/pdb_loader.cpp
)
target_include_directories(caliper_core PUBLIC include)
target_compile_definitions(caliper_core PRIVATE CALIPER_CORE_BUILD)
if (CALIPER_UNICORN_TARGET)
    target_compile_definitions(caliper_core PUBLIC CALIPER_HAS_UNICORN=1)
    target_link_libraries(caliper_core PUBLIC ${CALIPER_UNICORN_TARGET})
endif()

if (WIN32)
    target_link_libraries(caliper_core PRIVATE dbghelp)
endif()

# Capstone is optional during the migration. When installed through vcpkg,
# the full x86/x64 decoder is enabled; otherwise the small built-in decoder
# keeps the core usable and makes the dependency explicit at configure time.
find_package(capstone CONFIG QUIET)
set(CALIPER_CAPSTONE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/capstone" CACHE PATH "Capstone package root")
if (NOT capstone_FOUND AND EXISTS "${CALIPER_CAPSTONE_ROOT}/include/capstone/capstone.h")
    find_library(CALIPER_CAPSTONE_LIBRARY NAMES capstone PATHS "${CALIPER_CAPSTONE_ROOT}/lib" NO_DEFAULT_PATH)
    if (CALIPER_CAPSTONE_LIBRARY)
        target_include_directories(caliper_core PRIVATE "${CALIPER_CAPSTONE_ROOT}/include")
        target_link_libraries(caliper_core PRIVATE "${CALIPER_CAPSTONE_LIBRARY}")
        target_compile_definitions(caliper_core PRIVATE CALIPER_HAS_CAPSTONE=1)
    endif()
endif()
if (capstone_FOUND OR TARGET capstone::capstone OR TARGET capstone)
    target_compile_definitions(caliper_core PRIVATE CALIPER_HAS_CAPSTONE=1)
    if (TARGET capstone::capstone)
        target_link_libraries(caliper_core PRIVATE capstone::capstone)
    else()
        target_link_libraries(caliper_core PRIVATE capstone)
    endif()
endif()

add_executable(caliper_cli src/main.cpp)
target_link_libraries(caliper_cli PRIVATE caliper_core)
add_executable(caliper_decompile src/decompile_cli.cpp)
add_executable(caliper_auto src/auto_cli.cpp)
target_link_libraries(caliper_auto PRIVATE caliper_core)
add_executable(caliper_diff src/diff_cli.cpp)
target_link_libraries(caliper_diff PRIVATE caliper_core)
add_executable(caliper_types_tests tests/types_tests.cpp)
target_link_libraries(caliper_types_tests PRIVATE caliper_core)
add_executable(caliper_ida_views tests/ida_views_tests.cpp)
target_link_libraries(caliper_ida_views PRIVATE caliper_core)
target_link_libraries(caliper_decompile PRIVATE caliper_core)
add_executable(caliper_mcp_backend src/mcp_backend.cpp)
target_link_libraries(caliper_mcp_backend PRIVATE caliper_core)

if (BUILD_TESTING)
    add_executable(caliper_list_search_tests tests/list_search_tests.cpp)
    target_link_libraries(caliper_list_search_tests PRIVATE caliper_core)
    if (MSVC)
        target_compile_options(caliper_list_search_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(caliper_list_search_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME caliper_list_search_tests COMMAND caliper_list_search_tests)
    add_executable(caliper_live_process_tests tests/live_process_tests.cpp)
    target_link_libraries(caliper_live_process_tests PRIVATE caliper_core)
    if (MSVC)
        target_compile_options(caliper_live_process_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(caliper_live_process_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME caliper_live_process_tests COMMAND caliper_live_process_tests)
    add_executable(caliper_core_tests tests/core_tests.cpp)
    target_link_libraries(caliper_core_tests PRIVATE caliper_core)
    if (CALIPER_CAPSTONE_LIBRARY OR capstone_FOUND OR TARGET capstone::capstone OR TARGET capstone)
        target_compile_definitions(caliper_core_tests PRIVATE CALIPER_TEST_HAS_CAPSTONE=1)
    endif()
    if (MSVC)
        target_compile_options(caliper_core_tests PRIVATE /UNDEBUG)
    else()
        target_compile_options(caliper_core_tests PRIVATE -UNDEBUG)
    endif()
    add_test(NAME caliper_core_tests COMMAND caliper_core_tests)
    add_executable(caliper_decompiler_tests tests/decompiler_tests.cpp)
    target_include_directories(caliper_decompiler_tests PRIVATE tests)
    target_link_libraries(caliper_decompiler_tests PRIVATE caliper_core)
    if (NOT MSVC)
        target_compile_options(caliper_decompiler_tests PRIVATE -UNDEBUG)
    else()
        target_compile_options(caliper_decompiler_tests PRIVATE /UNDEBUG)
    endif()
    add_test(NAME caliper_decompiler_tests COMMAND caliper_decompiler_tests)
    add_executable(caliper_unpack_tests tests/unpack_tests.cpp)
    target_link_libraries(caliper_unpack_tests PRIVATE caliper_core)
    if (NOT MSVC)
        target_compile_options(caliper_unpack_tests PRIVATE -UNDEBUG)
    else()
        target_compile_options(caliper_unpack_tests PRIVATE /UNDEBUG)
    endif()
    add_test(NAME caliper_unpack_tests COMMAND caliper_unpack_tests)
    if (EXISTS "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll")
        add_custom_command(TARGET caliper_core_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll"
                "$<TARGET_FILE_DIR:caliper_core_tests>/capstone.dll")
    endif()
    if (WIN32)
        add_executable(caliper_mcp_tests tests/mcp_server_tests.cpp src/mcp_server.cpp)
        target_include_directories(caliper_mcp_tests PRIVATE include)
        target_link_libraries(caliper_mcp_tests PRIVATE ws2_32)
        if (MSVC)
            target_compile_options(caliper_mcp_tests PRIVATE /UNDEBUG)
        else()
            target_compile_options(caliper_mcp_tests PRIVATE -UNDEBUG)
        endif()
        add_test(NAME caliper_mcp_tests COMMAND caliper_mcp_tests)
    endif()
endif()

if (WIN32)
    enable_language(RC)
    add_executable(caliper_gui WIN32 src/gui_main.cpp src/mcp_server.cpp src/caliper_gui.rc src/driver_setup.cpp src/caliper_gui.manifest)
    target_link_libraries(caliper_gui PRIVATE caliper_core comctl32 comdlg32 user32 gdi32 msimg32 dwmapi dbghelp advapi32 wintrust ws2_32 ole32 windowscodecs)
    if (MSVC)
        # Resource 1 already embeds the UAC manifest. Avoid a second generated one.
        target_link_options(caliper_gui PRIVATE /MANIFEST:NO)
    endif()
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/kernel/out/CaliperMemory.sys")
        add_custom_command(TARGET caliper_gui POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:caliper_gui>/drivers"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/kernel/out/CaliperMemory.sys"
                "$<TARGET_FILE_DIR:caliper_gui>/drivers/CaliperMemory.sys")
    endif()
    target_compile_definitions(caliper_gui PRIVATE UNICODE _UNICODE)
    if (MINGW)
        target_link_options(caliper_gui PRIVATE -municode)
        target_link_libraries(caliper_gui PRIVATE ole32 windowscodecs uuid shlwapi)
    endif()
    if (EXISTS "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll")
        add_custom_command(TARGET caliper_gui POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll"
                "$<TARGET_FILE_DIR:caliper_gui>/capstone.dll")
    endif()
endif()

if (WIN32 AND EXISTS "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll")
    add_custom_command(TARGET caliper_cli POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll"
            "$<TARGET_FILE_DIR:caliper_cli>/capstone.dll")
endif()

if (WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/font_legacy.py")
    add_custom_command(TARGET caliper_gui POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:caliper_gui>/plugins/python"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/font_legacy.py"
            "$<TARGET_FILE_DIR:caliper_gui>/plugins/python/font_legacy.py")
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/binary_summary.py")
        add_custom_command(TARGET caliper_gui POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/binary_summary.py"
                "$<TARGET_FILE_DIR:caliper_gui>/plugins/python/binary_summary.py")
    endif()
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/plugin_window_host.py")
        add_custom_command(TARGET caliper_gui POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/plugin_window_host.py"
                "$<TARGET_FILE_DIR:caliper_gui>/plugins/python/plugin_window_host.py")
    endif()
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/scyllahide_loader.py")
        add_custom_command(TARGET caliper_gui POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/plugins/python/scyllahide_loader.py"
                "$<TARGET_FILE_DIR:caliper_gui>/plugins/python/scyllahide_loader.py")
    endif()
endif()

find_package(Qt6 COMPONENTS Widgets QUIET)
if (Qt6_FOUND)
    qt_add_executable(caliper_qt src/qt_main.cpp)
    target_link_libraries(caliper_qt PRIVATE caliper_core Qt6::Widgets)
    target_compile_definitions(caliper_qt PRIVATE QT_NO_KEYWORDS)
    if (WIN32 AND EXISTS "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll")
        add_custom_command(TARGET caliper_qt POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CALIPER_CAPSTONE_ROOT}/lib/capstone.dll"
                "$<TARGET_FILE_DIR:caliper_qt>/capstone.dll")
    endif()
endif()

option(CALIPER_BUILD_EXAMPLE_PLUGIN "Build the native example plugin" ON)
if (CALIPER_BUILD_EXAMPLE_PLUGIN)
    add_library(caliper_example_plugin SHARED plugins/example_plugin.cpp)
    target_include_directories(caliper_example_plugin PRIVATE include)
    set_target_properties(caliper_example_plugin PROPERTIES PREFIX "")
endif()

option(CALIPER_BUILD_MCP_PLUGIN "Build legacy MCP plugin DLL (MCP is now built directly into caliper_gui)" OFF)
if (CALIPER_BUILD_MCP_PLUGIN AND WIN32)
    add_library(caliper_mcp_plugin SHARED plugins/mcp_plugin.cpp)
    target_include_directories(caliper_mcp_plugin PRIVATE include)
    target_link_libraries(caliper_mcp_plugin PRIVATE ws2_32)
    set_target_properties(caliper_mcp_plugin PROPERTIES PREFIX "")
endif()
