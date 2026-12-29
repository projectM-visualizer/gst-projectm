#!/bin/bash
# Builds the plugin with AddressSanitizer and UndefinedBehaviorSanitizer, and
# runs the tests with it. Needs GCC. Takes the build directory, and then any
# further options for CMake.
set -euo pipefail

SOURCE_DIR=$(cd "$(dirname "$0")/.." && pwd)
BUILD_DIR=${1:-build-sanitizers}
FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer"

CC=gcc CXX=g++ cmake -S "$SOURCE_DIR" -B "$BUILD_DIR" -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_C_FLAGS="$FLAGS" -DCMAKE_CXX_FLAGS="$FLAGS" "${@:2}"
cmake --build "$BUILD_DIR" --parallel
BUILD_DIR=$(cd "$BUILD_DIR" && pwd)

# GStreamer loads new plugins in a separate program first, which isn't built
# with ASan and would reject this one.
cat > "$BUILD_DIR/plugin-scanner" <<EOF
#!/bin/sh
export ASAN_OPTIONS=detect_leaks=0
export LD_PRELOAD="$(gcc -print-file-name=libasan.so) $(gcc -print-file-name=libubsan.so)"
exec "$(pkg-config --variable=pluginscannerdir gstreamer-1.0)/gst-plugin-scanner" "\$@"
EOF
chmod +x "$BUILD_DIR/plugin-scanner"
export GST_PLUGIN_SCANNER_1_0="$BUILD_DIR/plugin-scanner"
export XDG_DATA_HOME="$BUILD_DIR" # ignores an installed copy of the plugin
export UBSAN_OPTIONS=print_stacktrace=1

# GStreamer never frees its old list of log functions, as they may be in use.
echo "leak:gst_debug_add_log_function" > "$BUILD_DIR/lsan.supp"
export LSAN_OPTIONS="suppressions=$BUILD_DIR/lsan.supp"

# These tests leak outside of the plugin. They run without the leak check, as a
# suppression that matches would also hide leaks of the plugin.
# - Mesa's EGL driver doesn't free its display.
# - GstAudioVisualizer doesn't free the caps when setup() fails.
LEAKY=test_egl,test_egl_window,test_glimagesink_egl,test_frame_rate_above_sample_rate

GST_CHECKS_IGNORE=$LEAKY ctest --test-dir "$BUILD_DIR" --output-on-failure
GST_CHECKS=$LEAKY ASAN_OPTIONS=detect_leaks=0 ctest --test-dir "$BUILD_DIR" -R render --output-on-failure
