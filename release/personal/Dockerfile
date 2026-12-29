# syntax=docker/dockerfile:1
# Keep LinuxServer's init, service scripts, defaults and volume handling.
FROM linuxserver/transmission:latest@sha256:fb8fe625941cf15eb69aba4e5c0a678e035ddb11605fd85af4516a4e641f2687 AS runtime
RUN apk add --no-cache --upgrade libcurl libssl3 libcrypto3 libpsl libgcc libstdc++ libarchive

FROM runtime AS build
RUN apk add --no-cache build-base cmake ninja pkgconf curl-dev openssl-dev libpsl-dev libarchive-dev linux-headers zlib-dev
WORKDIR /src
COPY . .
ARG SOURCE_REVISION
RUN test -n "$SOURCE_REVISION" && echo "$SOURCE_REVISION" > REVISION && cmake -S . -B /build -G Ninja \
      -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
      -DENABLE_GTK=OFF -DENABLE_QT=OFF -DENABLE_MAC=OFF -DENABLE_CLI=ON \
      -DENABLE_TESTS=OFF -DENABLE_IPO=OFF -DINSTALL_DOC=OFF \
      -DINSTALL_TRANSMISSION_SYMLINKS=ON -DINSTALL_WEB=ON -DREBUILD_WEB=OFF \
      -DUSE_SYSTEM_DEFAULT=OFF -DUSE_SYSTEM_PSL=ON -DUSE_SYSTEM_ARCHIVE=ON \
      -DWITH_CRYPTO=openssl -DRUN_CLANG_TIDY=OFF && \
    cmake --build /build --parallel 3 && \
    DESTDIR=/install cmake --install /build --strip

FROM runtime
ARG SOURCE_REVISION
LABEL org.opencontainers.image.source="https://github.com/SoiledBrush/retransmission" \
      org.opencontainers.image.revision="$SOURCE_REVISION" \
      org.opencontainers.image.description="Retransmission daemon and web UI with LinuxServer init"
# LinuxServer's init scripts read hyphenated settings such as rpc-port.
ENV TR_SAVE_VERSION_FORMAT=4
COPY --from=build /install/usr/bin/ /usr/bin/
COPY --from=build /install/usr/share/retransmission/ /usr/share/retransmission/
COPY --from=build /src/COPYING /usr/share/licenses/retransmission/COPYING
RUN test /usr/bin/transmission-daemon -ef /usr/bin/retransmission-daemon && \
    test -s /usr/share/retransmission/public_html/index.html && \
    transmission-daemon --version && transmission-remote --version
