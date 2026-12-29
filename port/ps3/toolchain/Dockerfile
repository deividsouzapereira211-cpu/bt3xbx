FROM ubuntu:24.04

ENV DEBIAN_FRONTEND=noninteractive
ENV PS3DEV=/usr/local/ps3dev
ENV PSL1GHT=$PS3DEV
ENV PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin

RUN apt-get update && apt-get install -y --no-install-recommends \
    autoconf automake bison bzip2 ca-certificates cmake file flex g++ gcc git \
    libelf-dev libgmp-dev libmpc-dev libmpfr-dev libncurses-dev libssl-dev \
    libtool libtool-bin make patch pkg-config python3 python3-dev texinfo unzip wget xz-utils zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

RUN PROTO="https:" && HOST="github.com" && PATH_REPO="ps3dev/ps3toolchain.git" && \
    git clone --depth 1 "${PROTO}//${HOST}/${PATH_REPO}" /tmp/ps3toolchain \
    && cd /tmp/ps3toolchain \
    && ./toolchain.sh \
    && rm -rf /tmp/ps3toolchain

WORKDIR /src
