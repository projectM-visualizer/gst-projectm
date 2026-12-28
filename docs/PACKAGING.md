## Packaging

The [release workflow](../.github/workflows/release.yml) makes these packages. Each contains projectM, linked statically and built for desktop OpenGL.

| Package | For |
| --- | --- |
| `gstreamer1.0-projectm-static-gl_*.deb` | Ubuntu 24.04 and 26.04 |
| `gstreamer1-projectm-static-gl-*.rpm` | Fedora 44 and 45 |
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

For another version of a distribution, add its image to the workflow. The names and versions of the packages come from `cmake/Packaging.cmake`.
