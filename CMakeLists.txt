cmake_minimum_required(VERSION 3.15)

set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)

set(VCPKG_FEATURE_FLAGS versions)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/platform/vcpkg/triplets")
    list(APPEND VCPKG_OVERLAY_TRIPLETS "${CMAKE_CURRENT_SOURCE_DIR}/platform/vcpkg/triplets")
endif()
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/platform/vcpkg/ports")
    list(APPEND VCPKG_OVERLAY_PORTS "${CMAKE_CURRENT_SOURCE_DIR}/platform/vcpkg/ports")
endif()
set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/modules/vcpkg/scripts/buildsystems/vcpkg.cmake" CACHE STRING "Vcpkg toolchain file")

if(OSXCROSS_TARGET)
    if(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
        set(VCPKG_TARGET_TRIPLET "x64-osxcross")
        set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/platform/osxcross/osx-x64.cmake")
    elseif(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        set(VCPKG_TARGET_TRIPLET "arm64-osxcross")
        set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/platform/osxcross/osx-arm64.cmake")
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "MinGW" AND UNIX)
    set(VCPKG_TARGET_TRIPLET "x64-mingw-static")
    set(VCPKG_INSTALL_OPTIONS "--allow-unsupported")
    set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/modules/vcpkg/scripts/toolchains/mingw.cmake")
    set(VCPKG_CMAKE_SYSTEM_NAME MinGW)
    set(VCPKG_TARGET_ARCHITECTURE x64)
elseif(UNIX AND NOT APPLE)
    set(VCPKG_TARGET_TRIPLET "x64-linux")
endif()

project(godot-vst3-host VERSION 0.1.0 LANGUAGES C CXX)

file(WRITE "${CMAKE_BINARY_DIR}/.gdignore" "")

message(STATUS "VCPKG_TARGET_TRIPLET: ${VCPKG_TARGET_TRIPLET}")
message(STATUS "CMAKE_TOOLCHAIN_FILE: ${CMAKE_TOOLCHAIN_FILE}")

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_VISIBILITY_INLINES_HIDDEN TRUE)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(ENABLE_ASAN "Enable AddressSanitizer (address,undefined)" OFF)
option(VST3_HOST_BUILD_TESTS "Build self-contained simple VST3 test plugin" ON)

find_package(audio-plugin-host CONFIG REQUIRED)

set(VCPKG_TRIPLET_ROOT "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}")
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(VST3SDK_LIB_ROOT "${VCPKG_TRIPLET_ROOT}/debug/lib/vst3sdk/Debug")
else()
    set(VST3SDK_LIB_ROOT "${VCPKG_TRIPLET_ROOT}/lib/vst3sdk/Release")
endif()

find_path(VST3SDK_INCLUDE_DIR
    NAMES pluginterfaces/vst/ivsthostapplication.h
    PATHS "${VCPKG_TRIPLET_ROOT}/include/vst3sdk"
    NO_DEFAULT_PATH
)

find_library(VST3SDK_SDK_HOSTING_LIB NAMES sdk_hosting PATHS "${VST3SDK_LIB_ROOT}" NO_DEFAULT_PATH)
find_library(VST3SDK_SDK_LIB NAMES sdk PATHS "${VST3SDK_LIB_ROOT}" NO_DEFAULT_PATH)
find_library(VST3SDK_SDK_COMMON_LIB NAMES sdk_common PATHS "${VST3SDK_LIB_ROOT}" NO_DEFAULT_PATH)
find_library(VST3SDK_PLUGINTERFACES_LIB NAMES pluginterfaces PATHS "${VST3SDK_LIB_ROOT}" NO_DEFAULT_PATH)
find_library(VST3SDK_BASE_LIB NAMES base PATHS "${VST3SDK_LIB_ROOT}" NO_DEFAULT_PATH)

if(NOT VST3SDK_INCLUDE_DIR OR NOT VST3SDK_SDK_LIB)
    message(FATAL_ERROR "vst3sdk not found in ${VCPKG_TRIPLET_ROOT} (lib root: ${VST3SDK_LIB_ROOT})")
endif()

set(VST3_HOST_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/vst3_host.h
    ${CMAKE_CURRENT_SOURCE_DIR}/src/vst3_host.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/vst3_backend.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/plugprovider.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/threadchecker.h
)

if(APPLE)
    list(APPEND VST3_HOST_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/module_mac.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/threadchecker_mac.mm
    )
    set_source_files_properties(
        ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/module_mac.mm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/threadchecker_mac.mm
        PROPERTIES
            LANGUAGE CXX
            COMPILE_FLAGS "-ObjC++"
    )
elseif(WIN32 OR MINGW)
    list(APPEND VST3_HOST_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/module_win32.cpp
    )
else()
    list(APPEND VST3_HOST_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/thirdparty/vst3/hosting/module_linux.cpp
    )
endif()

add_library(audio_plugin_host_vst3 SHARED ${VST3_HOST_SOURCES})

set_target_properties(audio_plugin_host_vst3 PROPERTIES
    OUTPUT_NAME "audio_plugin_host_vst3"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/backends"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/backends"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)

target_include_directories(audio_plugin_host_vst3 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${VST3SDK_INCLUDE_DIR}
)

target_link_libraries(audio_plugin_host_vst3 PRIVATE
    audio-plugin-host::backend-headers
    "${VST3SDK_SDK_HOSTING_LIB}"
    "${VST3SDK_SDK_LIB}"
    "${VST3SDK_SDK_COMMON_LIB}"
    "${VST3SDK_BASE_LIB}"
    "${VST3SDK_PLUGINTERFACES_LIB}"
)

if(APPLE)
    target_link_libraries(audio_plugin_host_vst3 PRIVATE
        "-framework CoreFoundation"
        "-framework Foundation"
        "-framework Cocoa"
    )
elseif(WIN32 OR MINGW)
    target_link_libraries(audio_plugin_host_vst3 PRIVATE uuid ole32)
else()
    target_link_libraries(audio_plugin_host_vst3 PRIVATE ${CMAKE_DL_LIBS})
endif()

if(MINGW)
    set_target_properties(audio_plugin_host_vst3 PROPERTIES PREFIX "")
    target_link_options(audio_plugin_host_vst3 PRIVATE -static -static-libgcc -static-libstdc++)
endif()

if(VST3_HOST_BUILD_TESTS)
    set(SIMPLE_VST3_BUNDLE_DIR "${CMAKE_BINARY_DIR}/tests/simple_plugin.vst3")
    if(WIN32 OR MINGW)
        set(SIMPLE_VST3_OUT_DIR "${SIMPLE_VST3_BUNDLE_DIR}/Contents/x86_64-win")
        set(SIMPLE_VST3_SUFFIX ".vst3")
    elseif(APPLE)
        set(SIMPLE_VST3_OUT_DIR "${SIMPLE_VST3_BUNDLE_DIR}/Contents/MacOS")
        set(SIMPLE_VST3_SUFFIX "")
    else()
        set(SIMPLE_VST3_OUT_DIR "${SIMPLE_VST3_BUNDLE_DIR}/Contents/x86_64-linux")
        set(SIMPLE_VST3_SUFFIX ".so")
    endif()

    add_library(simple_plugin MODULE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/simple_plugin/simple_plugin.cpp
    )
    target_include_directories(simple_plugin PRIVATE "${VST3SDK_INCLUDE_DIR}")
    target_link_libraries(simple_plugin PRIVATE
        "${VST3SDK_PLUGINTERFACES_LIB}"
    )
    if(WIN32 OR MINGW)
        target_link_libraries(simple_plugin PRIVATE uuid ole32)
    elseif(APPLE)
        target_link_libraries(simple_plugin PRIVATE "-framework CoreFoundation")
    endif()
    set_target_properties(simple_plugin PROPERTIES
        PREFIX ""
        OUTPUT_NAME "simple_plugin"
        SUFFIX "${SIMPLE_VST3_SUFFIX}"
        LIBRARY_OUTPUT_DIRECTORY "${SIMPLE_VST3_OUT_DIR}"
        RUNTIME_OUTPUT_DIRECTORY "${SIMPLE_VST3_OUT_DIR}"
    )
    if(MINGW)
        target_link_options(simple_plugin PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
    if(APPLE)
        configure_file(
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/simple_plugin/Info.plist
            ${SIMPLE_VST3_BUNDLE_DIR}/Contents/Info.plist
            COPYONLY
        )
        configure_file(
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/simple_plugin/PkgInfo
            ${SIMPLE_VST3_BUNDLE_DIR}/Contents/PkgInfo
            COPYONLY
        )
    endif()
endif()

if(ENABLE_ASAN AND UNIX)
    message(STATUS "Building with AddressSanitizer instrumentation")
    target_compile_options(audio_plugin_host_vst3 PRIVATE -fsanitize=address -fno-omit-frame-pointer -g)
    target_link_options(audio_plugin_host_vst3 PRIVATE -fsanitize=address)
endif()
