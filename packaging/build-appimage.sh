#!/bin/bash
# Builds an AppImage with the plugin and GStreamer, and an archive with the
# sources of what it contains. Run it in a container with Ubuntu 22.04, see
# docs/PACKAGING.md. The AppImage works on distributions with the same or a
# newer glibc.
set -euo pipefail

GSTREAMER_VERSION=1.28.10
GSTREAMER_COMMIT=fea5694389465beb0db27ded66e40c9be4e705bf
FFMPEG_VERSION=7.1.6
FFMPEG_SHA256=d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f
MESON_VERSION=1.7.2
LINUXDEPLOY_VERSION=1-alpha-20251107-1
LINUXDEPLOY_SHA256=c20cd71e3a4e3b80c3483cef793cda3f4e990aca14014d23c544ca3ce1270b4d
RUNTIME_VERSION=20251108
RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

if [ $# -ne 1 ]; then
    echo "Usage: $0 OUTPUT_DIRECTORY" >&2
    exit 1
fi
source_dir=$(realpath "$(dirname "$0")/..")
output=$(realpath "$1")
version=${GSTPROJECTM_VERSION:-$(sed -n 's/^project(gstprojectm VERSION \(.*\))$/\1/p' "$source_dir/CMakeLists.txt")}
name=gst-projectm-$version-gl-x86_64
build=$(mktemp -d)
cd "$build"

export DEBIAN_FRONTEND=noninteractive
sed -i 's/^# deb-src/deb-src/' /etc/apt/sources.list
apt-get update -q
apt-get install -qy --no-install-recommends \
    bison bzip2 ca-certificates cmake curl desktop-file-utils dpkg-dev file flex \
    g++ git nasm ninja-build patchelf pkg-config python3-pip xz-utils \
    libasound2-dev libdrm-dev libegl-dev libflac-dev libgl-dev libgles-dev \
    libglib2.0-dev libgudev-1.0-dev libmp3lame-dev libmpg123-dev libogg-dev \
    libopus-dev libpulse-dev libva-dev libvorbis-dev libvpx-dev \
    libwayland-dev libx11-dev libx11-xcb-dev libxext-dev libxi-dev libxv-dev \
    wayland-protocols
pip3 install -q "meson==$MESON_VERSION"

prefix=$build/gstreamer-install
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
export LD_LIBRARY_PATH="$prefix/lib"

# Stops if the file isn't the one that was looked at
download() {
    curl -fsSL --retry 3 --connect-timeout 30 --max-time 900 -o "$1" "$2"
    echo "$3  $1" | sha256sum -c -
}

# Only what FFmpeg contains itself, and nothing under the GPL
download "ffmpeg-$FFMPEG_VERSION.tar.xz" \
    "https://ffmpeg.org/releases/ffmpeg-$FFMPEG_VERSION.tar.xz" "$FFMPEG_SHA256"
tar xf "ffmpeg-$FFMPEG_VERSION.tar.xz"
(
    cd "ffmpeg-$FFMPEG_VERSION"
    ./configure --prefix="$prefix" --disable-autodetect --disable-programs \
        --disable-doc --disable-static --enable-shared
    make -j"$(nproc)"
    make install
) >ffmpeg.log 2>&1 || { tail -50 ffmpeg.log; exit 1; }

# These are the plugins the AppImage has. Leave out those under the GPL.
for attempt in 1 2 3; do
    if git clone -q --depth 1 --branch "$GSTREAMER_VERSION" \
        https://gitlab.freedesktop.org/gstreamer/gstreamer.git gstreamer; then
        break
    fi
    rm -rf gstreamer
    sleep $((attempt * 5))
done
# A tag can be moved
if [ "$(git -C gstreamer rev-parse HEAD)" != "$GSTREAMER_COMMIT" ]; then
    echo "GStreamer $GSTREAMER_VERSION isn't commit $GSTREAMER_COMMIT" >&2
    exit 1
fi
# shellcheck disable=SC2054
options=(
    -Dgpl=disabled -Dtools=enabled -Dbase=enabled -Dgood=enabled -Dbad=enabled
    -Dlibav=enabled -Dorc=enabled -Dgstreamer:tools=enabled
    -Dgstreamer:check=enabled # it doesn't configure without
    -Dgst-plugins-base:gl_api=opengl,gles2
    -Dgst-plugins-base:gl_platform=glx,egl
    -Dgst-plugins-base:gl_winsys=x11,wayland,egl
)
for plugin in alsa app audioconvert audiomixer audiorate audioresample \
    audiotestsrc compositor encoding gio gl ogg opus overlaycomposition pbtypes \
    playback rawparse typefind videoconvertscale videorate videotestsrc volume \
    vorbis x11 xshm xvideo; do
    options+=("-Dgst-plugins-base:$plugin=enabled")
done
for plugin in audiofx audioparsers autodetect avi effectv flac icydemux \
    id3demux isomp4 lame level matroska mpg123 multifile pulse spectrum \
    videobox videocrop videofilter vpx wavenc wavparse; do
    options+=("-Dgst-plugins-good:$plugin=enabled")
done
for plugin in nvcodec va videoparsers; do
    options+=("-Dgst-plugins-bad:$plugin=enabled")
done
meson setup gstreamer-build gstreamer --prefix="$prefix" --libdir=lib \
    --buildtype=release --strip -Dauto_features=disabled "${options[@]}"
ninja -C gstreamer-build
meson install -C gstreamer-build --no-rebuild --quiet

"$source_dir/packaging/build-projectm.sh" "$build/projectm-install"
cmake -G Ninja -S "$source_dir" -B plugin-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_PREFIX_PATH="$build/projectm-install;$prefix" \
    -DGSTPROJECTM_VERSION="$version"
cmake --build plugin-build
cmake --install plugin-build --strip

app=$build/AppDir
plugins=$app/usr/lib/gstreamer-1.0
launcher=$source_dir/packaging/launcher
id=org.projectmvisualizer.GstLaunch
mkdir -p "$plugins" "$app/usr/bin" "$app/usr/share/metainfo" "$app/usr/share/licenses"
cp "$prefix"/lib/gstreamer-1.0/*.so "$plugins"
cp "$launcher/projectm-gst-launch" "$app/usr/bin"
sed "s/@VERSION@/$version/; s/@DATE@/$(date -u +%F)/" "$launcher/$id.metainfo.xml" \
    >"$app/usr/share/metainfo/$id.metainfo.xml"

download linuxdeploy \
    "https://github.com/linuxdeploy/linuxdeploy/releases/download/$LINUXDEPLOY_VERSION/linuxdeploy-x86_64.AppImage" \
    "$LINUXDEPLOY_SHA256"
download runtime \
    "https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME_VERSION/runtime-x86_64" \
    "$RUNTIME_SHA256"
chmod +x linuxdeploy

# Copies the libraries that these need, except for those that have to match the
# graphics driver or are on every system
export APPIMAGE_EXTRACT_AND_RUN=1 NO_STRIP=1
export LINUXDEPLOY_EXCLUDED_LIBRARIES="libva*.so*;libdrm*.so*;libgbm.so*;libwayland-*.so*"
./linuxdeploy --appdir "$app" \
    --executable "$prefix/bin/gst-launch-1.0" \
    --executable "$prefix/bin/gst-inspect-1.0" \
    --executable "$prefix/libexec/gstreamer-1.0/gst-plugin-scanner" \
    --deploy-deps-only "$plugins" \
    --desktop-file "$launcher/$id.desktop" \
    --icon-file "$launcher/$id.svg" \
    --custom-apprun "$launcher/AppRun"
# Unlike LD_LIBRARY_PATH, this doesn't affect the graphics driver
for plugin in "$plugins"/*.so; do
    # shellcheck disable=SC2016
    patchelf --set-rpath '$ORIGIN/..' "$plugin"
done

# Licenses and sources of everything in there
licenses=$app/usr/share/licenses
sources=$build/$name-sources
mkdir -p "$licenses"/{ffmpeg,gstreamer,orc} "$sources/ubuntu"
cp "$source_dir/LICENSE" "$source_dir/packaging/THIRD-PARTY.txt" "$licenses"
cp gstreamer/LICENSE "$licenses/gstreamer"
cp gstreamer/subprojects/orc/COPYING "$licenses/orc"
cp "ffmpeg-$FFMPEG_VERSION"/{LICENSE.md,COPYING.LGPLv2.1} "$licenses/ffmpeg"
cp "ffmpeg-$FFMPEG_VERSION.tar.xz" "$sources"
tar cJf "$sources/gstreamer-$GSTREAMER_VERSION.tar.xz" --exclude=.git gstreamer
for library in "$app"/usr/lib/*.so*; do
    file=$(basename "$library")
    if [ -e "$prefix/lib/$file" ]; then
        continue
    fi
    package=$(dpkg -S "*/$file" | head -1 | cut -d: -f1)
    if [ -z "$package" ]; then
        echo "Don't know where $file is from" >&2
        exit 1
    fi
    echo "$package"
done | sort -u >packages.txt
while read -r package; do
    mkdir -p "$licenses/$package"
    cp -L "/usr/share/doc/$package/copyright" "$licenses/$package"
done <packages.txt
# shellcheck disable=SC2016
xargs dpkg-query -W -f '${source:Package}=${source:Version}\n' <packages.txt | sort -u >"$sources/ubuntu/packages.txt"
(cd "$sources/ubuntu" && xargs apt-get source -q --download-only <packages.txt)

LDAI_OUTPUT="$name.AppImage" LDAI_RUNTIME_FILE="$build/runtime" \
    ./linuxdeploy --appdir "$app" --output appimage
tar cf "$name-sources.tar" -C "$build" "$name-sources"
cp "$name.AppImage" "$name-sources.tar" "$output"
