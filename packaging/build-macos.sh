#!/bin/bash
# Builds the package for macOS, for Apple and Intel processors. Needs CMake,
# Ninja, pkg-config, and GStreamer from its website with the development files.
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "Usage: $0 OUTPUT_DIRECTORY" >&2
    exit 1
fi
source_dir=$(cd "$(dirname "$0")/.." && pwd)
output=$(cd "$1" && pwd)
build=$(mktemp -d)
cd "$build"

# Homebrew's GStreamer is made for one processor, and for the version of macOS
# it's installed on.
gstreamer=/Library/Frameworks/GStreamer.framework/Versions/1.0
export PKG_CONFIG_LIBDIR="$gstreamer/lib/pkgconfig"
options=(
    "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
    -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0
)

"$source_dir/packaging/build-projectm.sh" "$build/projectm-install" "${options[@]}"

cmake -G Ninja -S "$source_dir" -B plugin-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_BUILD_RPATH="$gstreamer/lib" \
    -DCMAKE_PREFIX_PATH="$build/projectm-install;$gstreamer" \
    -DGSTPROJECTM_VERSION="${GSTPROJECTM_VERSION:-}" \
    -DBUILD_TESTING=ON \
    -DTEST_RENDERING=OFF \
    "${options[@]}"
cmake --build plugin-build
ctest --test-dir plugin-build --output-on-failure

cpack --config plugin-build/CPackConfig.cmake -B packages
cp packages/*.tar.gz "$output"
