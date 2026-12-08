cmake_minimum_required(VERSION 3.25...4.4)

# Builds ffmpeg/ffprobe with vcpkg and ships them next to Mango. Linux can
# turn it off and use the system ffmpeg instead (FFmpegLocator finds it in
# PATH or ffmpegFolder). Must be decided before project(): with it off, vcpkg
# skips the manifest's default "bundled-ffmpeg" feature.
option(MANGO_BUNDLE_FFMPEG "Build ffmpeg with vcpkg and ship it next to Mango" ON)

# Off: an engine that never converts, for devices that only play what
# another Mango serves (iPhone, Apple TV). No ffmpeg, no ffprobe, no encoder
# probe, and nothing that starts a process (src/media/ffmpeg/,
# src/platform/ChildProcess*). Pairing, the peer link, forwarding and the
# HTTP server work as before.
option(MANGO_CONVERSION "Convert video with ffmpeg" ON)

if(NOT MANGO_CONVERSION)
    set(MANGO_BUNDLE_FFMPEG OFF)
endif()

if(NOT MANGO_BUNDLE_FFMPEG)
    if(MANGO_CONVERSION AND NOT CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "MANGO_BUNDLE_FFMPEG=OFF is for Linux only: macOS and Windows have no other ffmpeg.")
    endif()
    # Other default features of vcpkg.json, if any are added, must be
    # listed in VCPKG_MANIFEST_FEATURES.
    set(VCPKG_MANIFEST_NO_DEFAULT_FEATURES ON CACHE BOOL "" FORCE)
endif()

project(Mango
    VERSION 1.0.0
    LANGUAGES CXX
)
# MANGO_APP_VERSION and AppVersion.hpp; on Linux 1.0.<commit count>.
include(${PROJECT_SOURCE_DIR}/cmake/AppVersion.cmake)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# compile_commands.json for clangd and IntelliSense (Makefile and Ninja generators).
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Dependencies
find_package(glaze CONFIG REQUIRED)
find_package(blake3 CONFIG REQUIRED)
find_package(MbedTLS CONFIG REQUIRED)
find_package(httplib CONFIG REQUIRED)
# DLNA (src/dlna/): UPnP device descriptions, SOAP and DIDL-Lite.
find_package(pugixml CONFIG REQUIRED)
# Remote streaming (src/remote/): WebRTC data channels and the signaling
# WebSocket. OpenSSL is its TLS backend and also gives src/remote/identity/Crypto
# Ed25519.
find_package(LibDataChannel CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(Threads REQUIRED)
# mango-fingerprint's audio fingerprints (see MangoFingerprint below).
if(MANGO_CONVERSION)
    find_package(Chromaprint CONFIG REQUIRED)
endif()

# mdns is header-only and has no CMake config package.
find_path(MDNS_INCLUDE_DIRS "mdns.h" REQUIRED)

# Compiler warnings, for every target built from our own sources.
# Select by command-line style, not compiler ID: clang-cl reports ID "Clang"
# but treats -Wall like MSVC's /Wall (= -Weverything).
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # MSVC and clang-cl: /W4 maps to -Wall -Wextra on clang-cl
    set(MANGO_WARNING_FLAGS /W4)
else()
    set(MANGO_WARNING_FLAGS -Wall -Wextra -Wpedantic)
endif()

function(mango_set_warnings target)
    target_compile_options(${target} PRIVATE ${MANGO_WARNING_FLAGS})
endfunction()

# Linux: links the C++ runtime in (a few MB), so a build with GCC 14's
# libstdc++ (for <print>) also runs on distributions with an older one
# (Debian 12, Ubuntu 22.04). On by default on Linux. Off: the .deb requires
# libstdc++ 14, which Ubuntu 24.04+ and Debian 13+ have.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(MANGO_STATIC_CXX_RUNTIME_DEFAULT ON)
else()
    set(MANGO_STATIC_CXX_RUNTIME_DEFAULT OFF)
endif()
option(MANGO_STATIC_CXX_RUNTIME "Linux: link the C++ runtime statically" ${MANGO_STATIC_CXX_RUNTIME_DEFAULT})

# For each program the Linux packages ship.
function(mango_apply_runtime_options target)
    if(MANGO_STATIC_CXX_RUNTIME AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(${target} PRIVATE -static-libstdc++ -static-libgcc)
    endif()
endfunction()

# Sources
file(GLOB_RECURSE CORE_SOURCES
    CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
)

# Platform-specific backends are named by suffix (see src/platform/):
#   *_Windows.cpp  Windows
#   *_Posix.cpp    macOS and Linux (code that is truly shared)
#   *_Apple.cpp    macOS, iOS and tvOS (TARGET_OS_* inside, where they differ)
#   *_Linux.cpp    Linux
# Only the files for the target OS are compiled in. app/ uses the same.
function(mango_keep_platform_sources sources)
    set(kept ${${sources}})
    if(WIN32)
        list(FILTER kept EXCLUDE REGEX ".*_(Posix|Apple|Linux)\\.cpp$")
    elseif(APPLE)
        list(FILTER kept EXCLUDE REGEX ".*_(Windows|Linux)\\.cpp$")
    else()
        list(FILTER kept EXCLUDE REGEX ".*_(Windows|Apple)\\.cpp$")
    endif()
    set(${sources} ${kept} PARENT_SCOPE)
endfunction()

mango_keep_platform_sources(CORE_SOURCES)

if(NOT MANGO_CONVERSION)
    list(FILTER CORE_SOURCES EXCLUDE REGEX "/src/media/ffmpeg/")
    list(FILTER CORE_SOURCES EXCLUDE REGEX "/src/platform/(ChildProcess|ExecutablePath)[^/]*\\.cpp$")
endif()

# Everything behind Engine (configuration/, file/, pipeline/, server/, …)
add_library(MangoCore STATIC ${CORE_SOURCES})
mango_set_warnings(MangoCore)

target_include_directories(MangoCore PUBLIC
    ${PROJECT_SOURCE_DIR}/src
)

target_include_directories(MangoCore SYSTEM PUBLIC
    ${MDNS_INCLUDE_DIRS}
)

target_link_libraries(MangoCore PUBLIC
    glaze::glaze
    BLAKE3::blake3
    MbedTLS::mbedtls
    httplib::httplib
    pugixml::pugixml
    LibDataChannel::LibDataChannel
    OpenSSL::Crypto
    Threads::Threads
)

# Shown in each stream log's header (see src/log/Log.cpp).
target_compile_definitions(MangoCore PRIVATE MANGO_ENGINE_VERSION="${PROJECT_VERSION}")

# Only MediaBackend.cpp picks the backend.
if(NOT MANGO_CONVERSION)
    set_source_files_properties(src/media/MediaBackend.cpp PROPERTIES COMPILE_DEFINITIONS "MANGO_NO_CONVERSION=1")
endif()

# Remote streaming's default signaling service (wss://…/v1), used when
# settings.json has no "remoteSignalingUrl". Empty: none, so remote streaming
# stays off until one is configured. Our own builds set it in
# private/MangoPrivate.cmake, which the public repository doesn't have.
if(EXISTS "${PROJECT_SOURCE_DIR}/private/MangoPrivate.cmake")
    include("${PROJECT_SOURCE_DIR}/private/MangoPrivate.cmake")
endif()
set(MANGO_SIGNALING_URL "" CACHE STRING "Default signaling service URL")
# Only RemoteCore.cpp reads it, so changing it rebuilds one file.
set_source_files_properties(src/remote/RemoteCore.cpp PROPERTIES
    COMPILE_DEFINITIONS "MANGO_SIGNALING_URL=\"${MANGO_SIGNALING_URL}\"")

# Executable
# Console server: the engine with terminal commands (see app/console/Console.hpp).
# On Linux also the control socket the service and later terminals share
# (app/control/, see app/LinuxMain.hpp).
file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/app/*.cpp)
mango_keep_platform_sources(APP_SOURCES)
add_executable(Mango ${APP_SOURCES})

target_link_libraries(Mango PRIVATE MangoCore)
# Includes are relative to app/ (console/…, commands/…, control/…), like src/.
# AppVersion.hpp: the version sent to attached terminals, which warn when
# theirs differs.
target_include_directories(Mango PRIVATE
    ${PROJECT_SOURCE_DIR}/app
    ${MANGO_GENERATED_DIR}
)
mango_set_warnings(Mango)
mango_apply_runtime_options(Mango)

# mango-fingerprint: the Chromaprint fingerprint of the PCM ffmpeg decodes,
# for finding intros and end credits (see src/pipeline/skip/). Its
# own program, like ffmpeg, so Chromaprint (LGPL) isn't linked into the
# engine or the apps. Built next to Mango, where ResolveBundledTool finds it.
if(MANGO_CONVERSION)
    add_executable(MangoFingerprint tools/fingerprint/FingerprintMain.cpp)
    set_target_properties(MangoFingerprint PROPERTIES
        OUTPUT_NAME mango-fingerprint
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(MangoFingerprint PRIVATE Chromaprint::chromaprint)
    mango_set_warnings(MangoFingerprint)
    mango_apply_runtime_options(MangoFingerprint)
    add_dependencies(Mango MangoFingerprint)
endif()

#
# macOS app: the Xcode project links the engine through a generated response
# file (see cmake/XcodeLinkSettings.cmake).
#
if(APPLE)
    include(${PROJECT_SOURCE_DIR}/cmake/XcodeLinkSettings.cmake)
    mango_write_xcode_link_settings()
endif()

#
# Linux desktop app (Qt 6), off by default. Linux builds two ways from the
# same sources:
#   headless (default)          the mango console and systemd service, the
#                               "mango" package (cmake/LinuxPackage.cmake)
#   MANGO_BUILD_LINUX_APP=ON    also the desktop app, packaged on its own as
#                               "mango-desktop" (cmake/LinuxDesktopPackage.cmake)
# On macOS it builds the app for UI work only (the macos-desktop-dev preset).
#
option(MANGO_BUILD_LINUX_APP "Build the Linux desktop app (needs Qt 6.4+)" OFF)

if(MANGO_BUILD_LINUX_APP)
    if(WIN32)
        message(FATAL_ERROR "MANGO_BUILD_LINUX_APP is for Linux (and macOS UI work), not Windows.")
    endif()
    # The public engine repository leaves the apps out (scripts/export-public.sh).
    if(NOT EXISTS "${PROJECT_SOURCE_DIR}/Mango Streaming Server Linux/CMakeLists.txt")
        message(FATAL_ERROR "MANGO_BUILD_LINUX_APP: this repository has no desktop app; build headless.")
    endif()
    add_subdirectory("Mango Streaming Server Linux")
endif()

#
# Tests (off by default): cmake -DMANGO_BUILD_TESTS=ON, then ctest (see
# tests/CMakeLists.txt).
#
option(MANGO_BUILD_TESTS "Build the engine tests" OFF)

if(MANGO_BUILD_TESTS AND NOT MANGO_CONVERSION)
    message(FATAL_ERROR "MANGO_BUILD_TESTS needs MANGO_CONVERSION: the tests cover the ffmpeg backend too.")
endif()

if(MANGO_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

#
# MangoCoreInterop: flat C API DLL wrapping MangoCore for the C# app
# (Mango Streaming Server Win), which can't link a C++ static lib directly.
# See "Mango Streaming Server Win/MangoCoreInterop/MangoCoreInterop.h".
# Only where that folder exists: the public engine repository leaves the
# apps out (see scripts/export-public.sh).
#
if(WIN32 AND EXISTS "${PROJECT_SOURCE_DIR}/Mango Streaming Server Win/MangoCoreInterop/MangoCoreInterop.cpp")
    add_library(MangoCoreInterop SHARED
        "Mango Streaming Server Win/MangoCoreInterop/MangoCoreInterop.cpp"
        "Mango Streaming Server Win/MangoCoreInterop/CredentialStore.cpp"
    )

    target_include_directories(MangoCoreInterop PRIVATE
        "Mango Streaming Server Win/MangoCoreInterop"
    )

    target_compile_definitions(MangoCoreInterop PRIVATE MANGOCOREINTEROP_EXPORTS)

    # Advapi32: the Credential Manager (CredReadW / CredWriteW).
    target_link_libraries(MangoCoreInterop PRIVATE MangoCore Advapi32)
    mango_set_warnings(MangoCoreInterop)
endif()


# ffmpeg and ffprobe next to Mango (cmake/BundleFFmpeg.cmake). Sets
# MANGO_BUNDLED_FFMPEG_LIBS for the Linux packages below.
if(MANGO_BUNDLE_FFMPEG)
    include(${PROJECT_SOURCE_DIR}/cmake/BundleFFmpeg.cmake)
endif()

#
# Linux: install layout and .deb, headless (cmake/LinuxPackage.cmake) or
# desktop (cmake/LinuxDesktopPackage.cmake)
#
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(MANGO_BUILD_LINUX_APP)
        include(${PROJECT_SOURCE_DIR}/cmake/LinuxDesktopPackage.cmake)
    else()
        include(${PROJECT_SOURCE_DIR}/cmake/LinuxPackage.cmake)
    endif()
endif()
