#!/bin/bash
# Renders and saves a video with an AppImage or a Flatpak. Run this in a
# container that has no GStreamer, see docs/PACKAGING.md.
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "Usage: $0 BUNDLE" >&2
    exit 1
fi
source_dir=$(realpath "$(dirname "$0")/..")
bundle=$(realpath "$1")

# What a desktop has. GTK brings most of it.
if command -v apt-get >/dev/null; then
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -q
    apt-get install -qy --no-install-recommends \
        libasound2 libegl1 libgl1 libgl1-mesa-dri libgtk-3-0 libva-drm2 libva2 \
        xauth xvfb
else
    dnf install -qy --setopt=install_weak_deps=False \
        alsa-lib gtk3 libva mesa-dri-drivers mesa-libEGL mesa-libGL xorg-x11-server-Xvfb
fi

case "$bundle" in
    *.AppImage)
        # There is no FUSE in a container
        export APPIMAGE_EXTRACT_AND_RUN=1
        inspect=("$bundle" gst-inspect-1.0)
        launch=("$bundle")
        ;;
    *.flatpak)
        dnf install -qy --setopt=install_weak_deps=False dbus-daemon flatpak
        flatpak install -y --noninteractive "$bundle"
        id=org.projectmvisualizer.GstLaunch
        inspect=(dbus-run-session flatpak run --command=gst-inspect-1.0 "$id")
        launch=(dbus-run-session flatpak run "$id")
        ;;
    *)
        echo "Not a bundle: $bundle" >&2
        exit 1
        ;;
esac

plugins=$("${inspect[@]}" --no-colors -b)
if ! grep -q '^Total count: 0 ' <<<"$plugins"; then
    echo "Some plugins can't be loaded:" >&2
    echo "$plugins" >&2
    exit 1
fi
"$source_dir/packaging/test-render.sh" "${inspect[*]}" "${launch[*]}"

# The example in docs/LINUX.md
# Root can't write to its home directory itself in the Flatpak
video=$(mktemp -d -p "$HOME")/video.webm
xvfb-run -a "${launch[@]}" -q webmmux name=mux ! filesink location="$video" \
    audiotestsrc num-buffers=50 ! audio/x-raw,channels=2 ! tee name=audio ! queue ! audioconvert ! audioresample ! projectm ! \
    video/x-raw,width=320,height=240,framerate=30/1 ! videoconvert ! vp8enc deadline=1 ! mux. \
    audio. ! queue ! audioconvert ! audioresample ! opusenc ! mux.
if [ "$(head -c 4 "$video" | od -An -tx1 | tr -d ' ')" != 1a45dfa3 ]; then
    echo "The video isn't a WebM file" >&2
    exit 1
fi
echo "Saved a video of $(stat -c %s "$video") bytes"
