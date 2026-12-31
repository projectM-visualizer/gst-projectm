## Testing

The tests use GStreamer's own test library, [gstcheck](https://gstreamer.freedesktop.org/documentation/check/), and run with CTest. gstcheck is part of `libgstreamer1.0-dev` on Debian and Ubuntu, and of the `gstreamer` package on Homebrew and Arch.

```bash
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The tests load the plugin from the build directory, so it doesn't need to be installed.

| Test | File | Covers |
| --- | --- | --- |
| `element` | `test/unit/test_element.c` | Properties, defaults, caps, the plugin's version and the projectM version. |
| `render` | `test/unit/test_render.c` | Runs pipelines and checks the rendered frames. Needs OpenGL. |

`render` runs under `xvfb-run` if it is installed, which works on machines without a display or GPU. Skip it with `ctest -LE gl`, or don't build it with `-DTEST_RENDERING=OFF`.

To look for memory errors, leaks and undefined behavior, run the tests with AddressSanitizer and UndefinedBehaviorSanitizer. This needs GCC and Linux:

```bash
./test/sanitizers.sh build-sanitizers
```

To run a single test case, or debug one without the per-test process:

```bash
GST_CHECKS=test_restart ctest --test-dir build -R render --output-on-failure
CK_FORK=no GST_CHECKS=test_restart GST_PLUGIN_PATH=build gdb build/test/test_render
```

CI runs the tests on Linux and, without `render`, on macOS. On Windows it only loads the plugin with `gst-inspect-1.0`, because vcpkg's GStreamer comes without gstcheck.

### Adding a test

Add a `GST_START_TEST` to one of the files above and register it in the suite at the bottom of the file. For a new file `test/unit/test_foo.c`, add `add_plugin_test(foo)` to `test/CMakeLists.txt`, or `add_plugin_test(foo GL)` if it renders.

To check which preset is on screen, render `test/fixtures/solid-red.milk`. It covers 75% of the frame in red, unlike projectM's built-in idle preset.
