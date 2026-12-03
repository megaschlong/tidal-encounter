# Builds the simulation plugin against an old baseline so the packaged
# wallpaper loads on every Plasma 6 desktop:
#   glibc 2.39 / GCC 13 (Ubuntu 24.04, the base of KDE neon, the oldest Plasma 6 distro)
#   Qt 6.6 (the oldest Qt that Plasma 6 runs on; Qt plugins load in any newer Qt 6)
FROM ubuntu:24.04
ARG QT_VERSION=6.6.3
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential cmake ninja-build pkg-config python3 python3-venv \
        libpipewire-0.3-dev libgl-dev libegl-dev libxkbcommon-dev libfontconfig-dev \
        libglib2.0-0t64 libdbus-1-3 binutils zip unzip ca-certificates \
    && rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /opt/aqt && /opt/aqt/bin/pip install --no-cache-dir aqtinstall==3.3.0 \
    && /opt/aqt/bin/aqt install-qt linux desktop ${QT_VERSION} linux_gcc_64 -O /opt/qt -m qtshadertools \
       || /opt/aqt/bin/aqt install-qt linux desktop ${QT_VERSION} gcc_64 -O /opt/qt -m qtshadertools \
    && rm -rf /opt/qt/${QT_VERSION}/*/doc /opt/qt/${QT_VERSION}/*/examples
ENV QT_PREFIX=/opt/qt/${QT_VERSION}/gcc_64
