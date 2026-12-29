vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO nonameentername/godot-audio-plugin-host
    REF "v${VERSION}"
    SHA512 c0b7639454020d3b224f3093d371b7b69454e553dd7d6df59b1f441c0b361e29cbf6990dd00e06d85bf92047eb65a1447813f5f5901d4457faae8ad8d8dd2da9
    HEAD_REF main
)

string(COMPARE EQUAL "${VCPKG_LIBRARY_LINKAGE}" "dynamic" BUILD_SHARED)
string(COMPARE EQUAL "${VCPKG_LIBRARY_LINKAGE}" "static" BUILD_STATIC)

vcpkg_check_features(OUT_FEATURE_OPTIONS FEATURE_OPTIONS
    FEATURES
        cli AUDIO_PLUGIN_HOST_BUILD_CLI
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DAUDIO_PLUGIN_HOST_BUILD_STATIC=${BUILD_STATIC}
        -DAUDIO_PLUGIN_HOST_BUILD_SHARED=${BUILD_SHARED}
        -DAUDIO_PLUGIN_HOST_BUILD_TESTS=OFF
        -DAUDIO_PLUGIN_HOST_INSTALL=ON
        ${FEATURE_OPTIONS}
)

vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH "share/audio-plugin-host")

if("cli" IN_LIST FEATURES)
    vcpkg_copy_tools(TOOL_NAMES audio-plugin-host AUTO_CLEAN)
endif()

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share"
)

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
