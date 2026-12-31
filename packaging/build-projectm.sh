#!/bin/bash
# Builds the static projectM that goes into the packages, and installs it into a
# directory. Everything uses the same commit, whatever its master branch looks
# like today. More arguments are passed to CMake.
set -euo pipefail

if [ $# -lt 1 ]; then
    echo "Usage: $0 INSTALL_DIRECTORY [CMAKE_OPTION...]" >&2
    exit 1
fi
commit=$(cat "$(dirname "$0")/projectm-commit")
mkdir -p "$1"
install=$(cd "$1" && pwd)
shift
build=$(mktemp -d)

# Downloads fail now and then
retry() {
    for attempt in 1 2 3; do
        if "$@"; then
            return 0
        fi
        echo "Attempt $attempt failed: $*" >&2
        sleep $((attempt * 5))
    done
    return 1
}

git init -q "$build/projectm"
cd "$build/projectm"
retry git fetch -q --depth 1 https://github.com/projectM-visualizer/projectm.git "$commit"
git -c advice.detachedHead=false checkout -q FETCH_HEAD
retry git submodule -q update --init --depth 1

cmake -G Ninja -S . -B "$build/projectm-build" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$install" \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_SHARED_LIBS=OFF \
    -DENABLE_PLAYLIST=ON \
    -DENABLE_SYSTEM_GLM=OFF \
    -DENABLE_SYSTEM_PROJECTM_EVAL=OFF \
    "$@"
cmake --build "$build/projectm-build"
cmake --install "$build/projectm-build" >/dev/null
