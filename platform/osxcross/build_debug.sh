#!/bin/bash
set -e

echo TAG_VERSION=$TAG_VERSION
echo BUILD_SHA=$BUILD_SHA

$(eval /osxcross/tools/osxcross_conf.sh)
export MACOSX_DEPLOYMENT_TARGET=11.0

dir=$(realpath .)

if [ ! -x "$dir/modules/vcpkg/vcpkg" ]; then
    "$dir/modules/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
fi

for ARCH in x86_64 arm64; do
    build_dir=$dir/build/osxcross-$ARCH/debug

    cmake -S "$dir" -B "$build_dir" \
        -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_VERBOSE_MAKEFILE=1 \
        -DCMAKE_SYSTEM_NAME=Darwin \
        -DOSXCROSS_TARGET_DIR="${OSXCROSS_TARGET_DIR}" \
        -DOSXCROSS_SDK="${OSXCROSS_SDK}" \
        -DOSXCROSS_TARGET="${OSXCROSS_TARGET}" \
        -DCMAKE_OSX_ARCHITECTURES="${ARCH}" \
        -DVCPKG_HOST_TRIPLET=x64-linux \
        -DVST3_HOST_BUILD_TESTS=ON

    cmake --build "$build_dir" -j"$(nproc)"
done

out_dir=$dir/build/macos/debug
mkdir -p "$out_dir/backends" "$out_dir/tests/simple_plugin.vst3/Contents/MacOS" "$out_dir/bin"

lipo -create \
    "$dir/build/osxcross-x86_64/debug/backends/libaudio_plugin_host_vst3.dylib" \
    "$dir/build/osxcross-arm64/debug/backends/libaudio_plugin_host_vst3.dylib" \
    -output "$out_dir/backends/libaudio_plugin_host_vst3.dylib"
chmod +x "$out_dir/backends/libaudio_plugin_host_vst3.dylib"

lipo -create \
    "$dir/build/osxcross-x86_64/debug/tests/simple_plugin.vst3/Contents/MacOS/simple_plugin" \
    "$dir/build/osxcross-arm64/debug/tests/simple_plugin.vst3/Contents/MacOS/simple_plugin" \
    -output "$out_dir/tests/simple_plugin.vst3/Contents/MacOS/simple_plugin"
chmod +x "$out_dir/tests/simple_plugin.vst3/Contents/MacOS/simple_plugin"
cp -f "$dir/build/osxcross-x86_64/debug/tests/simple_plugin.vst3/Contents/Info.plist" "$out_dir/tests/simple_plugin.vst3/Contents/"
cp -f "$dir/build/osxcross-x86_64/debug/tests/simple_plugin.vst3/Contents/PkgInfo" "$out_dir/tests/simple_plugin.vst3/Contents/"

lipo -create \
    "$dir/build/osxcross-x86_64/debug/vcpkg_installed/x64-osxcross/tools/audio-plugin-host/audio-plugin-host" \
    "$dir/build/osxcross-arm64/debug/vcpkg_installed/arm64-osxcross/tools/audio-plugin-host/audio-plugin-host" \
    -output "$out_dir/bin/audio-plugin-host"
chmod +x "$out_dir/bin/audio-plugin-host"

if command -v zsign >/dev/null 2>&1; then
    zsign -a "$out_dir/backends/libaudio_plugin_host_vst3.dylib"
    zsign -a "$out_dir/tests/simple_plugin.vst3/Contents/MacOS/simple_plugin"
    zsign -a "$out_dir/bin/audio-plugin-host"
fi
