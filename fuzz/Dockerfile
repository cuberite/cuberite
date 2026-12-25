# Reproducible container for building and running Cuberite fuzzers (libFuzzer + ASan/UBSan).
# Usage:
#   docker build -f fuzz/Dockerfile -t cuberite-fuzz .
#   docker run --rm -it -v "$PWD/corpus:/corpus" cuberite-fuzz \
#     /src/build-fuzz/fuzz/FuzzProtocolPackets /corpus/protocol_packets \
#     -dict=/src/fuzz/dictionaries/minecraft_protocol.dict \
#     -rss_limit_mb=512 -timeout=2

FROM debian:trixie-slim

RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates \
    clang \
    cmake \
    git \
    lld \
    llvm \
    ninja-build \
    python3 \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY . /src

ARG FUZZ_BUILD_TYPE=RelWithDebInfo
ARG FUZZ_SANITIZERS=address,undefined

RUN cmake -B /src/build-fuzz -G Ninja \
        -DCMAKE_C_COMPILER=clang \
        -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld" \
        -DCMAKE_BUILD_TYPE="${FUZZ_BUILD_TYPE}" \
        -DBUILD_FUZZERS=ON \
        -DFUZZ_SANITIZERS="${FUZZ_SANITIZERS}" \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 && \
    ninja -C /src/build-fuzz \
        FuzzFastNBT \
        FuzzHTTP \
        FuzzStringUtils \
        FuzzByteBuffer \
        FuzzCompression \
        FuzzProtocolRecognizer \
        FuzzProtocolPackets \
        FuzzItemMetadata \
        FuzzPluginMessages \
        FuzzForgeHandshake \
        FuzzCompositeChat \
        FuzzRCON \
        FuzzBlockAreaAndHelpers \
        FuzzWorldParsers \
        FuzzMbedTLSWrappers \
        FuzzRecipesAndGeometry \
        FuzzChunkSerializerAndStats \
        FuzzSslHTTPServerConnection \
        FuzzLuaBindings \
        FuzzUrlClient \
        FuzzGeneratingAndPrefabs \
        FuzzCubesetAndGenerators \
        FuzzRoundTrip \
        FuzzInventoryConservation \
        FuzzHTTPDiff \
        FuzzProtocolDifferential \
        FuzzChunkAndPaletteDiff \
        FuzzToLuaBindings

ENV ASAN_SYMBOLIZER_PATH=/usr/bin/llvm-symbolizer
ENV UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1

CMD ["/bin/bash"]
