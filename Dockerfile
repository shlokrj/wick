FROM debian:bookworm-slim AS build

RUN apt-get update \
    && apt-get install --yes --no-install-recommends \
        ca-certificates \
        cmake \
        g++ \
        git \
        make \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY CMakeLists.txt CMakePresets.json ./
COPY cmake ./cmake
COPY include ./include
COPY src ./src

RUN cmake -S . -B build \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTING=OFF \
        -DWICK_BUILD_BENCHMARKS=OFF \
    && cmake --build build --parallel

FROM debian:bookworm-slim AS runtime

RUN apt-get update \
    && apt-get install --yes --no-install-recommends ca-certificates curl \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --create-home --uid 10001 wick \
    && install -d -o wick -g wick /var/lib/wick

COPY --from=build /src/build/wick /usr/local/bin/wick

USER wick
EXPOSE 8080
VOLUME ["/var/lib/wick"]
HEALTHCHECK --interval=5s --timeout=2s --retries=20 \
  CMD curl --fail --silent http://127.0.0.1:8080/v1/health >/dev/null || exit 1

ENTRYPOINT ["wick"]
CMD ["serve", "--host", "0.0.0.0", "--port", "8080", "--data-dir", "/var/lib/wick"]
