#!/bin/bash
# Checks that the preset given with preset=... is actually rendered instead of
# projectM's built-in idle preset.
#
# Renders a few frames with test/fixtures/solid-red.milk, which draws a red
# border covering 75% of the frame, and checks the share of red pixels in the
# last frame. The idle preset never comes close.
#
# Needs an OpenGL context: run under xvfb-run on headless machines.
#
# Usage: test/check-preset-load.sh [plugin-dir]   (default: build)
set -euo pipefail

cd "$(dirname "$0")/.."

PLUGIN_DIR=$(realpath "${1:-build}")
FIXTURES=test/fixtures
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# Prints the fraction of red pixels in the last frame rendered with the given
# projectm properties.
red_fraction() {
    local out="$WORK/run$RANDOM"
    mkdir -p "$out"
    GST_PLUGIN_PATH="$PLUGIN_DIR" timeout 60 gst-launch-1.0 -q \
        audiotestsrc wave=silence num-buffers=30 ! audioconvert ! \
        projectm "$@" ! \
        video/x-raw,width=64,height=64,framerate=30/1 ! \
        videoconvert ! video/x-raw,format=RGB ! \
        multifilesink location="$out/%03d.rgb" >"$out/log" 2>&1 || {
        cat "$out/log" >&2
        return 1
    }
    python3 - "$out" <<'EOF'
import glob, sys
frame = open(sorted(glob.glob(sys.argv[1] + "/*.rgb"))[-1], "rb").read()
pixels = len(frame) // 3
red = sum(1 for i in range(pixels)
          if frame[3 * i] > 200 and frame[3 * i + 1] < 50 and frame[3 * i + 2] < 50)
print(f"{red / pixels:.2f}")
EOF
}

failed=0

expect() {
    local want=$1
    shift
    local got
    if ! got=$(red_fraction "$@"); then
        echo "FAIL pipeline error  $*"
        failed=1
        return
    fi
    if python3 -c "import sys; sys.exit(not ($got $want))"; then
        echo "ok   red=$got ($want)  $*"
    else
        echo "FAIL red=$got ($want)  $*"
        failed=1
    fi
}

# Run each case a few times: preset selection used to be random with
# shuffle enabled.
for _ in $(seq "${REPEAT:-3}"); do
    expect "< 0.1" enable-playlist=true
    expect "> 0.5" preset="$FIXTURES"
    expect "> 0.5" preset="$FIXTURES/solid-red.milk"
    expect "> 0.5" preset="$FIXTURES/solid-red.milk" enable-playlist=false
    expect "> 0.5" preset="$FIXTURES" preset-locked=true
    expect "> 0.5" preset="$FIXTURES" shuffle-presets=false preset-duration=10
done

exit $failed
