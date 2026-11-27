# Same ARM toolchain NoLongerEvil uses to build the Nest kernel/userland:
# CodeSourcery arm-2008q3 arm-none-linux-gnueabi (EABI, soft-float, old glibc).
# Binaries built with it link against the same-era glibc the Nest runs.
FROM --platform=linux/amd64 ubuntu:20.04

ENV DEBIAN_FRONTEND=noninteractive
RUN dpkg --add-architecture i386 && apt-get update && apt-get install -y \
      build-essential make curl bzip2 file ca-certificates \
      libc6:i386 libstdc++6:i386 zlib1g:i386 \
    && rm -rf /var/lib/apt/lists/*

RUN mkdir -p /opt && cd /opt && \
    curl -fL -o tc.tar.bz2 \
      "https://files.embeddedts.com/ftp/ts-socket-macrocontrollers/ts-4200-linux/cross-toolchains/arm-2008q3-72-arm-none-linux-gnueabi-i686-pc-linux-gnu.tar.bz2" && \
    tar xjf tc.tar.bz2 && rm tc.tar.bz2

ENV PATH=/opt/arm-2008q3/bin:$PATH
WORKDIR /work
CMD ["/bin/bash"]
