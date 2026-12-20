# 省メモリ版 monacoind をビルドするための Dockerfile
#
# 使い方（リポジトリのルートで実行）:
#   DOCKER_BUILDKIT=1 docker build -f contrib/lowmem-docker/Dockerfile --output type=local,dest=./out .
#
# ./out/ に monacoind・monacoin-cli・monacoin-tx・monacoin-wallet が出力されます。
# depends でライブラリを静的リンクするため、出来上がったバイナリは
# glibc 2.31 以降の Linux（x86_64）ならホスト側でそのまま動きます。

ARG UBUNTU_VERSION=20.04

FROM ubuntu:${UBUNTU_VERSION} AS build

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential libtool autotools-dev automake pkg-config bsdmainutils \
        python3 curl ca-certificates \
    && rm -rf /var/lib/apt/lists/*

ARG HOST=x86_64-pc-linux-gnu
ARG JOBS=2
# 追加の configure オプション（例: テストもビルドするなら --enable-tests）
ARG CONFIGURE_FLAGS=

# 1) 依存ライブラリ（boost・libevent・zeromq・bdb 4.8 など）を先にビルドする。
#    depends/ だけを先にコピーするので、ソースを直しても Docker のキャッシュが効き、
#    このステップは再実行されない。
COPY depends /src/depends
RUN make -C /src/depends -j${JOBS} HOST=${HOST} NO_QT=1 NO_UPNP=1

# 2) 本体をビルドする。
COPY . /src
WORKDIR /src
RUN ./autogen.sh \
    && CONFIG_SITE=/src/depends/${HOST}/share/config.site ./configure \
        --prefix=/opt/monacoin \
        --without-gui \
        --disable-bench \
        --disable-man \
        ${CONFIGURE_FLAGS} \
    && make -j${JOBS} \
    && make install-strip

# 3) バイナリだけを取り出す（--output type=local で ./out に書き出される）。
FROM scratch AS export
COPY --from=build /opt/monacoin/bin/ /
