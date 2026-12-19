#!/bin/sh
# Always verify an offline image. Production qualification IDs never enter this script.
set -eu
cd "$(dirname "$0")/.."
export LC_ALL=C
if [ -d .local/deb/usr/bin ]; then export PATH="$PWD/.local/deb/usr/bin:$PATH"; fi
mkdir -p build
if [ -f REVISION ]; then revision=$(cat REVISION); else revision=$(git rev-parse HEAD); fi
case "$revision" in *[!0-9a-f]*|'') echo 'Missing commit SHA' >&2; exit 1;; esac
test "${#revision}" -eq 40
if [ ! -f .local/cube/Drivers/CMSIS/Include/core_cm7.h ] && [ -z "${CUBE_H7:-}" ]; then
    sh tools/fetch-cube.sh
fi
cmake --version
ninja --version
cc --version
python3 --version
arm-none-eabi-gcc --version
cmake -S . -B build/native -G Ninja -DBUILD_SHA="$revision" -DSANITIZE="${SANITIZE:-OFF}"
cmake --build build/native --parallel 4
ctest --test-dir build/native --output-on-failure
cmake -S . -B build/offline -G Ninja -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/arm.cmake" \
   -DCUBE_H7="${CUBE_H7:-$PWD/.local/cube}" -DH750_ROLE=OFFLINE -DPA0_VERIFIED=OFF \
   -DM0_RECORD= -DM1_RECORD= -DPANEL_SOURCE= -DBUILD_SHA="$revision" -DBUILD_NUMBER="${BUILD_NUMBER:-local}"
cmake --build build/offline --parallel 4
(
 cd build/offline
 sha256sum -c SHA256SUMS
 cat build.json
 arm-none-eabi-size -A h750.elf
)
