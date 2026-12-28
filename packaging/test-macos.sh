#!/bin/bash
# Loads the plugin from a package with GStreamer from its website and with the
# one from Homebrew. Both have to be installed, so that this notices if one of
# them gets libraries of the other. It copies the plugin into both.
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "Usage: $0 PACKAGE" >&2
    exit 1
fi
dir=$(mktemp -d)
tar xf "$1" -C "$dir" --strip-components 1
plugin=$dir/lib/gstreamer-1.0/libgstprojectm.dylib
lipo "$plugin" -verify_arch arm64 x86_64
codesign --verify --verbose "$plugin"
otool -L "$plugin"

website=/Library/Frameworks/GStreamer.framework/Versions/1.0
homebrew=$(brew --prefix)
for prefix in "$website" "$homebrew"; do
    echo "GStreamer in $prefix:"
    if [ "$prefix" = "$website" ]; then
        sudo cp "$plugin" "$prefix/lib/gstreamer-1.0"
        other=$homebrew/
    else
        cp "$plugin" "$prefix/lib/gstreamer-1.0"
        other=/Library/Frameworks/GStreamer.framework/
    fi

    info=$("$prefix/bin/gst-inspect-1.0" --no-colors projectm)
    sed -n '/Plugin Details/,/^$/p' <<<"$info"
    if [ -n "${GSTPROJECTM_VERSION:-}" ] && ! grep -q "Version  *$GSTPROJECTM_VERSION$" <<<"$info"; then
        echo "Expected version $GSTPROJECTM_VERSION" >&2
        exit 1
    fi

    libraries=$(DYLD_PRINT_LIBRARIES=1 "$prefix/bin/gst-inspect-1.0" projectm 2>&1 >/dev/null)
    if ! grep -q libgstprojectm <<<"$libraries"; then
        echo "Can't tell which libraries it uses" >&2
        exit 1
    fi
    if grep -F "$other" <<<"$libraries"; then
        echo "These libraries are from the other GStreamer" >&2
        exit 1
    fi
done
