cmake_minimum_required(VERSION 3.21)
project(Sixteen04 VERSION 0.4.0 LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN ON)

# Paths (overridable via -D...)
get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(SDK_DIR "${PROJECT_ROOT}/sdk" CACHE PATH "inMusic MPC SDK root")
set(EXT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external" CACHE PATH "Sixteen04 external dir (clap, sst-*)")
set(SIBLING_EXT "${PROJECT_ROOT}/../ExciteBBD/external" CACHE PATH "Fallback sibling vendored SDKs (clap-wrapper, vst3sdk, fmt)")

if (EXISTS "${EXT_DIR}/clap-wrapper/CMakeLists.txt")
    set(_DEFAULT_CLAP_WRAPPER "${EXT_DIR}/clap-wrapper")
else()
    set(_DEFAULT_CLAP_WRAPPER "${SIBLING_EXT}/clap-wrapper")
endif()
if (EXISTS "${EXT_DIR}/vst3sdk/CMakeLists.txt")
    set(_DEFAULT_VST3_SDK "${EXT_DIR}/vst3sdk")
else()
    set(_DEFAULT_VST3_SDK "${SIBLING_EXT}/vst3sdk")
endif()
if (EXISTS "${EXT_DIR}/fmt/include/fmt/format.h")
    set(_DEFAULT_FMT_INC "${EXT_DIR}/fmt/include")
else()
    set(_DEFAULT_FMT_INC "${SIBLING_EXT}/fmt/include")
endif()

set(CLAP_SDK_ROOT "${EXT_DIR}/clap" CACHE PATH "CLAP SDK root")
set(CLAP_WRAPPER_ROOT "${_DEFAULT_CLAP_WRAPPER}" CACHE PATH "clap-wrapper root")
set(VST3_SDK_ROOT "${_DEFAULT_VST3_SDK}" CACHE PATH "Steinberg VST3 SDK root")
set(FMT_INCLUDE_DIR "${_DEFAULT_FMT_INC}" CACHE PATH "fmt header-only include dir")
set(WIN_DEPS_PREFIX "${CMAKE_CURRENT_SOURCE_DIR}/build-win-deps" CACHE PATH "Static Windows Cairo + FreeType prefix (include/, lib/)")
set(ASSET_OUT_DIR "${CMAKE_BINARY_DIR}/out" CACHE PATH "Output directory for built plugins")

set(CLAP_WRAPPER_DOWNLOAD_DEPENDENCIES OFF CACHE BOOL "" FORCE)
set(CLAP_WRAPPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(CLAP_WRAPPER_COPY_AFTER_BUILD OFF CACHE BOOL "" FORCE)
set(CLAP_SUPPORTS_ALL_NOTE_EXPRESSIONS ON CACHE BOOL "" FORCE)

add_subdirectory("${CLAP_WRAPPER_ROOT}" "${CMAKE_BINARY_DIR}/clap-wrapper" EXCLUDE_FROM_ALL)

# ---- Pack embedded MPC skin + bundled fonts into skin_blob.S (ELF on Linux, COFF on Windows) ----
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(SKIN_BIN "${CMAKE_CURRENT_BINARY_DIR}/skin.bin")
set(SKIN_ASM "${CMAKE_CURRENT_BINARY_DIR}/skin_blob.S")
set(_PACK_ARGS "${SKIN_BIN}" --asm "${SKIN_ASM}")
if (WIN32)
    list(APPEND _PACK_ARGS --coff)
endif()

add_custom_command(
    OUTPUT "${SKIN_BIN}" "${SKIN_ASM}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/pack_skin.py" ${_PACK_ARGS}
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/pack_skin.py"
        "${PROJECT_ROOT}/plugins/Sixteen04/skins/TUI.json"
        "${PROJECT_ROOT}/plugins/Sixteen04/skins/Q-Links.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/skin_desktop/TUI.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/skin_desktop/Q-Links.json"
    COMMENT "Packing Sixteen04 skin + fonts into ${SKIN_ASM}"
    VERBATIM
)

# ---- Core CLAP implementation static library (single source of truth: desktop/clap_entry.cpp) ----
add_library(sixteen04-impl STATIC
    "${CMAKE_CURRENT_SOURCE_DIR}/clap_entry.cpp"
    "${SKIN_ASM}"
)

target_compile_definitions(sixteen04-impl PRIVATE
    SIXTEEN04_DESKTOP=1
    SIXTEEN04_HQ=1
    SIXTEEN04_NO_CLAP_EXPORT=1
    FMT_HEADER_ONLY=1
    SIMDE_UNAVAILABLE=1
    NDEBUG
)

target_include_directories(sixteen04-impl PRIVATE
    "${SDK_DIR}/framework"
    "${PROJECT_ROOT}/plugins/Sixteen04/src"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_include_directories(sixteen04-impl SYSTEM PRIVATE
    "${EXT_DIR}/sst-basic-blocks/include"
    "${EXT_DIR}/sst-filters/include"
    "${EXT_DIR}/sst-waveshapers/include"
    "${EXT_DIR}/sst-effects/include"
    "${FMT_INCLUDE_DIR}"
)

target_link_libraries(sixteen04-impl PUBLIC
    clap
    clap-wrapper-extensions
)

if (MSVC)
    target_compile_options(sixteen04-impl PRIVATE /O2 /Zc:__cplusplus /bigobj /wd4244 /wd4267 /wd4305 /wd4996)
    target_compile_definitions(sixteen04-impl PRIVATE _USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_compile_options(sixteen04-impl PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-O2 -fno-math-errno -fno-trapping-math -march=x86-64-v2 -Wall -Wextra -Wno-unused-parameter>
    )
    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU")
        target_compile_options(sixteen04-impl PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-char8_t>)
    endif()
    if (WIN32)
        target_compile_definitions(sixteen04-impl PRIVATE _USE_MATH_DEFINES NOMINMAX WIN32_LEAN_AND_MEAN)
    endif()
endif()

# ---- Platform GUI, Cairo & FreeType linking ----
if (WIN32)
    if (EXISTS "${WIN_DEPS_PREFIX}/include/cairo/cairo.h" AND EXISTS "${WIN_DEPS_PREFIX}/lib/libfreetype.a")
        message(STATUS "Sixteen04: linking static Windows Cairo + FreeType from ${WIN_DEPS_PREFIX}")
        target_compile_definitions(sixteen04-impl PRIVATE CAIRO_WIN32_STATIC_BUILD=1)
        target_include_directories(sixteen04-impl SYSTEM PRIVATE
            "${WIN_DEPS_PREFIX}/include"
            "${WIN_DEPS_PREFIX}/include/freetype2"
        )
        target_link_libraries(sixteen04-impl PUBLIC
            "${WIN_DEPS_PREFIX}/lib/libcairo.a"
            "${WIN_DEPS_PREFIX}/lib/libfreetype.a"
            "${WIN_DEPS_PREFIX}/lib/libpixman-1.a"
            "${WIN_DEPS_PREFIX}/lib/libpng16.a"
            "${WIN_DEPS_PREFIX}/lib/libz.a"
            gdi32 msimg32 user32 ole32 shell32 uuid shlwapi
        )
    else()
        message(FATAL_ERROR "Static Windows Cairo + FreeType not found in ${WIN_DEPS_PREFIX}. Run sh desktop/build_win_cairo.sh first.")
    endif()
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(CAIRO REQUIRED IMPORTED_TARGET cairo)
    pkg_check_modules(FREETYPE2 REQUIRED IMPORTED_TARGET freetype2)
    pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
    target_link_libraries(sixteen04-impl PUBLIC PkgConfig::CAIRO PkgConfig::FREETYPE2 PkgConfig::X11 pthread dl)
endif()

# Helper to enforce self-contained static C++/GCC/winpthread runtime on MinGW / Linux
function(sixteen04_apply_link_flags tgt)
    if (MINGW)
        target_link_options(${tgt} PRIVATE
            -static
            -static-libgcc
            -static-libstdc++
        )
        set_target_properties(${tgt} PROPERTIES PREFIX "")
    elseif (UNIX AND NOT APPLE)
        target_link_options(${tgt} PRIVATE -static-libstdc++ -static-libgcc)
    endif()
endfunction()

# ---- 1. CLAP target ----
add_library(sixteen04_clap MODULE "${CMAKE_CURRENT_SOURCE_DIR}/clap_export.cpp")
target_link_libraries(sixteen04_clap PRIVATE sixteen04-impl)
target_add_clap_configuration(
    TARGET sixteen04_clap
    OUTPUT_NAME "Sixteen04"
    BUNDLE_IDENTIFIER "org.sixteen04.sixteen04.clap"
    BUNDLE_VERSION "${PROJECT_VERSION}"
)
set_target_properties(sixteen04_clap PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${ASSET_OUT_DIR}/CLAP"
    RUNTIME_OUTPUT_DIRECTORY "${ASSET_OUT_DIR}/CLAP"
)
sixteen04_apply_link_flags(sixteen04_clap)

# ---- 2. VST3 target (via clap-wrapper) ----
add_library(sixteen04_vst3 MODULE "${CMAKE_CURRENT_SOURCE_DIR}/clap_export.cpp")
target_link_libraries(sixteen04_vst3 PRIVATE sixteen04-impl)
target_add_vst3_wrapper(
    TARGET sixteen04_vst3
    OUTPUT_NAME "Sixteen04"
    BUNDLE_IDENTIFIER "org.sixteen04.sixteen04.vst3"
    BUNDLE_VERSION "${PROJECT_VERSION}"
    SUPPORTS_ALL_NOTE_EXPRESSIONS TRUE
    WINDOWS_FOLDER_VST3 TRUE
    ASSET_OUTPUT_DIRECTORY "${ASSET_OUT_DIR}/VST3"
)
sixteen04_apply_link_flags(sixteen04_vst3)

add_custom_target(sixteen04_all DEPENDS sixteen04_clap sixteen04_vst3)
