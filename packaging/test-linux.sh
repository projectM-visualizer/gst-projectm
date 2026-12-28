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

info=$(gst-inspect-1.0 --no-colors projectm)
echo "$info" | sed -n '/Plugin Details/,/^$/p'
if [ -n "${GSTPROJECTM_VERSION:-}" ]; then
    if ! grep -q "Version  *$GSTPROJECTM_VERSION$" <<<"$info"; then
        echo "Expected version $GSTPROJECTM_VERSION" >&2
        exit 1
    fi
fi

# This preset covers 75% of the picture in red
video=$(mktemp)
xvfb-run -a gst-launch-1.0 -q audiotestsrc num-buffers=50 ! audioconvert ! \
    projectm preset="$source_dir/test/fixtures/solid-red.milk" ! \
    video/x-raw,width=320,height=240,framerate=30/1 ! \
    videoconvert ! video/x-raw,format=RGB ! filesink location="$video"
tail -c $((320 * 240 * 3)) "$video" | od -An -v -tu1 -w3 | awk '
    $1 > 200 && $2 < 50 && $3 < 50 { red++ }
    END {
        printf "%d%% of the last frame is red\n", red * 100 / NR
        exit NR != 320 * 240 || red < NR * 0.7
    }'
