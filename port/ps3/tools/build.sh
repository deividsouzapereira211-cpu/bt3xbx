#!/bin/sh
set -e
cd "$(dirname "$0")/../../.."
if ! docker image inspect bt3-ps3-toolchain >/dev/null 2>&1; then
    echo "Construindo imagem Docker do toolchain PS3 (primeira vez)..."
    docker build -t bt3-ps3-toolchain port/ps3/toolchain
fi
mkdir -p port/build/ps3
docker run --rm -v "$PWD":/src -w /src/port/ps3 bt3-ps3-toolchain make "$@"
ls -lh port/build/ps3/EBOOT.BIN
