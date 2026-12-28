#!/bin/bash
# Builds the package for the distribution this runs on. Installs what it needs,
# so run it in a container, see docs/PACKAGING.md.
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "Usage: $0 OUTPUT_DIRECTORY" >&2
    exit 1
fi
source_dir=$(realpath "$(dirname "$0")/..")
output=$(realpath "$1")
build=$(mktemp -d)

. /etc/os-release
case "$ID" in
    debian | ubuntu)
        export DEBIAN_FRONTEND=noninteractive
        apt-get update -q
        apt-get install -qy --no-install-recommends \
            ca-certificates cmake dpkg-dev file g++ git ninja-build pkg-config \
            libgl-dev libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
            gstreamer1.0-plugins-base gstreamer1.0-gl libgl1-mesa-dri xauth xvfb
        ;;
    fedora)
        dnf install -qy \
            cmake gcc-c++ git ninja-build pkgconf-pkg-config rpm-build \
            libglvnd-devel gstreamer1-devel gstreamer1-plugins-base-devel \
            mesa-dri-drivers xorg-x11-server-Xvfb
        ;;
    *)
        echo "Don't know how to make a package for $ID" >&2
        exit 1
        ;;
esac

# Everything uses the same projectM, whatever its master branch looks like today
git init -q "$build/projectm"
cd "$build/projectm"
git fetch -q --depth 1 https://github.com/projectM-visualizer/projectm.git \
    "$(cat "$source_dir/packaging/projectm-commit")"
git -c advice.detachedHead=false checkout -q FETCH_HEAD
git submodule -q update --init --depth 1
cd "$build"

cmake -G Ninja -S projectm -B projectm-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$build/projectm-install" \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_SHARED_LIBS=OFF \
    -DENABLE_PLAYLIST=ON \
    -DENABLE_SYSTEM_GLM=OFF \
    -DENABLE_SYSTEM_PROJECTM_EVAL=OFF
cmake --build projectm-build
cmake --install projectm-build >/dev/null

cmake -G Ninja -S "$source_dir" -B plugin-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DCMAKE_PREFIX_PATH="$build/projectm-install" \
    -DGSTPROJECTM_VERSION="${GSTPROJECTM_VERSION:-}" \
    -DBUILD_TESTING=ON
cmake --build plugin-build
ctest --test-dir plugin-build --output-on-failure

cpack --config plugin-build/CPackConfig.cmake -B packages
cp "$(find packages -maxdepth 1 -type f)" "$output"
