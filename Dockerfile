# syntax=docker/dockerfile:1

FROM --platform=$BUILDPLATFORM emscripten/emsdk:7.0.5 AS engine
RUN apt-get update && apt-get install -y --no-install-recommends ninja-build ccache && rm -rf /var/lib/apt/lists/* \
 && pip install --no-cache-dir --break-system-packages cmake==4.5.2
WORKDIR /src
COPY --exclude=server --exclude=assets --exclude=Dockerfile --exclude=wasm/index.html --exclude=wasm/net.js --exclude=wasm/steam_local.js --exclude=wasm/map_tool.js --exclude=wasm/next_maps.json --exclude=wasm/next_maps.mjs --exclude=wasm/favicon.ico --exclude=wasm/icon.png . .
ENV EM_COMPILER_WRAPPER=ccache CCACHE_DIR=/ccache CCACHE_MAXSIZE=5G
ARG JOBS=
RUN --mount=type=cache,target=/ccache \
    emcmake cmake -S . -B build-wasm -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
 && ninja -C build-wasm ${JOBS:+-j $JOBS} portal2_wasm_client p2vbsp p2vvis p2vrad > build.log 2>&1 || { grep -A5 -E "error:|FAILED" build.log | head -200; exit 1; }

FROM --platform=$BUILDPLATFORM alpine:3.22 AS web
RUN apk add --no-cache brotli
WORKDIR /web
COPY wasm/index.html wasm/net.js wasm/steam_local.js wasm/map_tool.js wasm/next_maps.json wasm/favicon.ico wasm/icon.png wasm/
COPY --from=engine /src/build-wasm/portal2_wasm_client.js /src/build-wasm/portal2_wasm_client.wasm \
 /src/build-wasm/p2vbsp.js /src/build-wasm/p2vbsp.wasm /src/build-wasm/p2vvis.js /src/build-wasm/p2vvis.wasm /src/build-wasm/p2vrad.js /src/build-wasm/p2vrad.wasm build-wasm/
RUN find . -type f -exec gzip -9k {} + && find . -type f ! -name '*.gz' -exec brotli -q 9 --lgwin=24 {} +

FROM --platform=$BUILDPLATFORM golang:1.27-alpine AS server
ARG TARGETOS TARGETARCH
WORKDIR /src
COPY server/go.mod server/go.sum ./
RUN go mod download
COPY server/ ./
RUN CGO_ENABLED=0 GOOS=$TARGETOS GOARCH=$TARGETARCH go build -trimpath -ldflags="-s -w" -o /portal2web .

FROM alpine:3.22
LABEL org.opencontainers.image.source=https://github.com/3kh0/portal-2-web
COPY --from=server /portal2web /usr/local/bin/portal2web
COPY --from=web /web /web
ENV WEB_DIR=/web LISTEN=0.0.0.0:8080
EXPOSE 8080
USER 1000:1000
HEALTHCHECK --interval=30s --timeout=3s CMD wget -qO- http://127.0.0.1:8080/healthz || exit 1
CMD ["portal2web"]
