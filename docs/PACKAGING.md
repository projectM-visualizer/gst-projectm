## Packaging

The [release workflow](../.github/workflows/release.yml) makes these packages. Each contains projectM, linked statically and built for desktop OpenGL. They are for x86_64, and the one for macOS is for Apple processors as well.

| Package | For |
| --- | --- |
| `gstreamer1.0-projectm-static-gl_*.deb` | Ubuntu 24.04 and 26.04 |
| `gstreamer1-projectm-static-gl-*.rpm` | Fedora 44 and 45 |
| `gst-projectm-*-gl-x86_64.AppImage` | Linux with glibc 2.35 or newer, includes GStreamer |
| `gst-projectm-*-gl-x86_64.flatpak` | Linux with Flatpak, uses GStreamer of the Freedesktop runtime |
| `gstprojectm-*-macos-static-gl.tar.gz` | macOS 11 or newer, with GStreamer from its website or from Homebrew |
| `gstprojectm-*-windows-x64-static-gl.zip` | Windows |

### Making a release

1. Set the version in `project()` in `CMakeLists.txt`.
2. Push a tag like `v1.0.0`, or `v1.0.0-beta1` for a prerelease. The packages get their version from it.
3. The workflow builds and tests the packages, and adds them to a draft release. Check it and publish it.

To get packages without a release, run the workflow by hand. They are among its artifacts.

### projectM

`packaging/projectm-commit` has the commit of projectM that goes into the packages. It has to be one from after 4.1, because the plugin needs functions that will be new in 4.2. When changing it, check that `packaging/THIRD-PARTY.txt` still lists everything that projectM contains.

### Trying it locally

Linux packages are built and tested in containers, which works the same outside of the workflow:

```bash
mkdir -p dist
docker run --rm -v "$PWD:/source:ro" -v "$PWD/dist:/dist" ubuntu:26.04 /source/packaging/build-linux.sh /dist
docker run --rm -v "$PWD:/source:ro" ubuntu:26.04 /source/packaging/test-linux.sh "/source/dist/PACKAGE"
```

The AppImage is built on Ubuntu 22.04, because it doesn't work with an older glibc than it was built with. The Flatpak needs a container that can create a sandbox:

```bash
docker run --rm -v "$PWD:/source:ro" -v "$PWD/dist:/dist" ubuntu:22.04 /source/packaging/build-appimage.sh /dist
docker run --rm -v "$PWD:/source:ro" ubuntu:22.04 /source/packaging/test-bundle.sh "/source/dist/APPIMAGE"

docker run --rm --privileged -v "$PWD:/source:ro" -v "$PWD/dist:/dist" fedora:45 /source/packaging/build-flatpak.sh /dist
docker run --rm --privileged -v "$PWD:/source:ro" fedora:45 /source/packaging/test-bundle.sh "/source/dist/FLATPAK"
```

The package for macOS is built with `packaging/build-macos.sh`, and needs GStreamer and its development files from the [GStreamer website](https://gstreamer.freedesktop.org/download/).

For another version of a distribution, add its image to the workflow. The names and versions of the packages come from `cmake/Packaging.cmake`.

### Licenses in the AppImage

The AppImage contains GStreamer, FFmpeg and libraries from Ubuntu. `packaging/build-appimage.sh` lists the GStreamer plugins and leaves out everything under the GPL, such as the x264 encoder, so that the LGPL applies to the whole. Keep it that way when adding a plugin.

It also makes an archive with the sources of everything that was put into the AppImage, as the LGPL asks for. The release has to have both.

The Flatpak only contains the plugin. GStreamer is in the runtime, which comes from Flathub.
