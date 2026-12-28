#!/bin/bash
# Installs a package and renders with it. Run this in a container without the
# build dependencies, to notice if the package needs any of them.
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "Usage: $0 PACKAGE" >&2
    exit 1
fi
source_dir=$(realpath "$(dirname "$0")/..")
package=$(realpath "$1")

case "$package" in
    *.deb)
        export DEBIAN_FRONTEND=noninteractive
        apt-get update -q
        apt-get install -qy --no-install-recommends "$package"
        plugin=$(dpkg -L "$(dpkg-deb -f "$package" Package)" | grep '\.so$')
        ;;
    *.rpm)
        dnf install -qy "$package"
        plugin=$(rpm -qlp "$package" | grep '\.so$')
        ;;
    *)
        echo "Not a package: $package" >&2
        exit 1
        ;;
esac

# Before anything else gets installed
if ldd "$plugin" | grep 'not found'; then
    echo "The package lacks a dependency" >&2
    exit 1
fi

case "$package" in
    *.deb)
        apt-get install -qy --no-install-recommends \
            gstreamer1.0-tools gstreamer1.0-plugins-base gstreamer1.0-gl \
            libgl1-mesa-dri xauth xvfb
        ;;
    *.rpm)
        dnf install -qy gstreamer1-plugins-base mesa-dri-drivers xorg-x11-server-Xvfb
        ;;
esac

"$source_dir/packaging/test-render.sh" gst-inspect-1.0 gst-launch-1.0
