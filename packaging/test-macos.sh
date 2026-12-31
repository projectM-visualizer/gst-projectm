#!/bin/bash
# Loads the plugin from a package with GStreamer from its website and with the
# one from Homebrew. Both have to be installed, so that this notices if one of
# them gets libraries of the other. It copies the plugin into the first one.
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "Usage: $0 PACKAGE" >&2
    exit 1
fi
dir=$(mktemp -d)
tar xf "$1" -C "$dir" --strip-components 1
plugin=$dir/lib/gstreamer-1.0/libgstprojectm.dylib
lipo "$plugin" -verify_arch arm64 x86_64
otool -L "$plugin"
codesign --verify --verbose "$plugin"

website=/Library/Frameworks/GStreamer.framework/Versions/1.0
homebrew=$(brew --prefix)
for prefix in "$website" "$homebrew"; do
    echo "GStreamer in $prefix:"
    if [ "$prefix" = "$website" ]; then
        sudo cp "$plugin" "$prefix/lib/gstreamer-1.0"
        installed=$prefix/lib/gstreamer-1.0/libgstprojectm.dylib
        other=$homebrew/
        export GST_REGISTRY=$dir/registry-website
    else
        # Homebrew deletes plugins in its own directory when it upgrades GStreamer
        installed=$plugin
        other=/Library/Frameworks/GStreamer.framework/
        export GST_REGISTRY=$dir/registry-homebrew
        export GST_PLUGIN_PATH=$dir/lib/gstreamer-1.0
    fi

    if ! info=$("$prefix/bin/gst-inspect-1.0" --no-colors projectm); then
        echo "It doesn't find the plugin:" >&2
        "$prefix/bin/gst-inspect-1.0" "$installed" >&2 || true
        exit 1
    fi
    sed -n '/Plugin Details/,/^$/p' <<<"$info"
    if [ -n "${GSTPROJECTM_VERSION:-}" ] && ! awk -v version="$GSTPROJECTM_VERSION" '$1 == "Version" && $2 == version { found = 1 } END { exit !found }' <<<"$info"; then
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
