#!/bin/bash
# Checks the version of the plugin and renders with it. The arguments are the
# command that inspects, and the one that launches a pipeline.
set -euo pipefail

if [ $# -ne 2 ]; then
    echo "Usage: $0 INSPECT_COMMAND LAUNCH_COMMAND" >&2
    exit 1
fi
read -ra inspect <<<"$1"
read -ra launch <<<"$2"

info=$("${inspect[@]}" --no-colors projectm)
echo "$info" | sed -n '/Plugin Details/,/^$/p'
if [ -n "${GSTPROJECTM_VERSION:-}" ]; then
    if ! awk -v version="$GSTPROJECTM_VERSION" '$1 == "Version" && $2 == version { found = 1 } END { exit !found }' <<<"$info"; then
        echo "Expected version $GSTPROJECTM_VERSION" >&2
        exit 1
    fi
fi

# This preset covers 75% of the picture in red. Everything is in the home
# directory, because that is what the Flatpak can access.
dir=$(mktemp -d -p "$HOME")
cp "$(dirname "$0")/../test/fixtures/solid-red.milk" "$dir"
xvfb-run -a "${launch[@]}" -q audiotestsrc num-buffers=50 ! audioconvert ! \
    projectm preset="$dir/solid-red.milk" ! \
    video/x-raw,width=320,height=240,framerate=30/1 ! \
    videoconvert ! video/x-raw,format=RGB ! filesink location="$dir/video"
tail -c $((320 * 240 * 3)) "$dir/video" | od -An -v -tu1 -w3 | awk '
    $1 > 200 && $2 < 50 && $3 < 50 { red++ }
    END {
        printf "%d%% of the last frame is red\n", red * 100 / NR
        exit NR != 320 * 240 || red < NR * 0.7
    }'
