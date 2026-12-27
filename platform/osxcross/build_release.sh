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
    build_dir=$dir/build/osxcross-$ARCH/release

    cmake -S "$dir" -B "$build_dir" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_VERBOSE_MAKEFILE=1 \
        -DCMAKE_SYSTEM_NAME=Darwin \
        -DOSXCROSS_TARGET_DIR="${OSXCROSS_TARGET_DIR}" \
        -DOSXCROSS_SDK="${OSXCROSS_SDK}" \
        -DOSXCROSS_TARGET="${OSXCROSS_TARGET}" \
        -DCMAKE_OSX_ARCHITECTURES="${ARCH}" \
        -DVCPKG_HOST_TRIPLET=x64-linux \
        -DVST3_HOST_BUILD_TESTS=OFF

    cmake --build "$build_dir" -j"$(nproc)"
done

out_dir=$dir/addons/audio-plugin-host/bin/macos/backends
mkdir -p "$out_dir"

lipo -create \
    "$dir/build/osxcross-x86_64/release/backends/libaudio_plugin_host_vst3.dylib" \
    "$dir/build/osxcross-arm64/release/backends/libaudio_plugin_host_vst3.dylib" \
    -output "$out_dir/libaudio_plugin_host_vst3.dylib"
chmod +x "$out_dir/libaudio_plugin_host_vst3.dylib"

if command -v zsign >/dev/null 2>&1; then
    zsign -a "$out_dir/libaudio_plugin_host_vst3.dylib"
fi
