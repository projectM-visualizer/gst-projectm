#!/bin/bash
# Builds a Flatpak with the plugin. GStreamer is part of the runtime it uses.
# Installs what it needs, so run it in a container with Fedora, see
# docs/PACKAGING.md.
set -euo pipefail

if [ $# -ne 1 ]; then
    echo "Usage: $0 OUTPUT_DIRECTORY" >&2
    exit 1
fi
source_dir=$(realpath "$(dirname "$0")/..")
output=$(realpath "$1")
version=${GSTPROJECTM_VERSION:-$(sed -n 's/^project(gstprojectm VERSION \(.*\))$/\1/p' "$source_dir/CMakeLists.txt")}
commit=$(cat "$source_dir/packaging/projectm-commit")
id=org.projectmvisualizer.GstLaunch
flathub=https://dl.flathub.org/repo/flathub.flatpakrepo
build=$(mktemp -d)
cd "$build"

dnf install -qy flatpak flatpak-builder git

mkdir source
cp -R "$source_dir"/{CMakeLists.txt,LICENSE,cmake,packaging,src} source
sed -i "s/@VERSION@/$version/; s/@DATE@/$(date -u +%F)/" "source/packaging/launcher/$id.metainfo.xml"
sed "s/@VERSION@/$version/; s/@PROJECTM_COMMIT@/$commit/" \
    "source/packaging/launcher/$id.yml.in" >"$id.yml"

flatpak remote-add --if-not-exists flathub "$flathub"
# There is no FUSE in a container
flatpak-builder --disable-rofiles-fuse --install-deps-from=flathub --repo=repo app "$id.yml"
flatpak build-bundle --runtime-repo="$flathub" repo \
    "$output/gst-projectm-$version-gl-x86_64.flatpak" "$id"
