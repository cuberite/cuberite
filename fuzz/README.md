# Cuberite Fuzzing Suite

This directory contains `libFuzzer` targets (with AddressSanitizer and UndefinedBehaviorSanitizer) for fuzzing Cuberite's parsers and Minecraft protocol implementations (`1.8`–`1.14.4`).

## Targets

### Phase 1: Standalone Parsers
- **`FuzzFastNBT`**: Fuzzes `cParsedNBT` (`src/WorldStorage/FastNBT.cpp`) and exercises every tree accessor (`GetName`, `GetStringView`, `GetData`, `FindChildByName`, `FindTagByPath`, etc.).
- **`FuzzHTTP`**: Fuzzes `cHTTPMessageParser`, `cMultipartParser`, `cTransferEncodingParser`, `cUrlParser`, `cNameValueParser`, `cHTTPFormParser` (URL, FormUrlEncoded, Multipart), `cHTTPIncomingRequest`, and end-to-end `cHTTPServerConnection` with variable TCP chunking.
- **`FuzzStringUtils`**: Fuzzes `URLDecode`, `URLEncode`, `Base64Decode`, `Base64Encode`, `UTF8ToRawBEUTF16`, `RawBEUTF16ToUTF8`, `CreateHexDump`, `StripColorCodes`, `EscapeString`, `StringSplit*`, `ReplaceString`, `StringToInteger`, and `StringToFloat`.
- **`FuzzByteBuffer`**: Fuzzes `cByteBuffer` ring-buffer wrap-around, VarInt/VarUTF8/position/UUID readers, `ReadToByteBuffer`, `SkipRead`, `CommitRead`, and `ResetRead`.
- **`FuzzCompression`**: Fuzzes `Compression::Extractor` (`ExtractZLib`, `ExtractGZip`), `CircularBufferExtractor`, and `Compressor`/`Extractor` round-trips.

### Phase 2: Minecraft Protocols (`1.8`–`1.14.4`)
- **`FuzzProtocolRecognizer`**: Fuzzes `cMultiVersionProtocol::HandleIncomingData` with fragmented input chunks across BungeeCord, Forge/FML, HTTP redirect, old-ping, and supported protocol transitions.
- **`FuzzProtocolPackets`**: Structure-aware multi-version fuzzer targeting all 19 protocol classes (`cProtocol_1_8_0` through `cProtocol_1_14_4`) in `Status`, `Login`, and `Game` states:
  - **Mode 0**: Feeds chunks through `DataReceived()` / `AddReceivedData()` (framing + `libdeflate` decompression).
  - **Mode 1**: Directly dispatches `(PacketID, payload)` frames into `HandlePacket()` (reaching `ReadItem`/NBT, `PluginMessage`, `ForgeHandshake`, `LoginEncryptionResponse`, etc.).
- **`FuzzForgeHandshake`**: Directly drives the Forge Modloader Handshake (`FML|HS`) state machine (`ClientHello`, `ModList`, `HandshakeAck`, ping augmentation).
- **`FuzzRCON`**: Fuzzes Cuberite's binary RCON protocol (`src/RCONServer.cpp`) with chunked TCP delivery.
- **`FuzzCompositeChat`**: Fuzzes `cCompositeChat` (`ParseText`, `UnderlineUrls`, JSON serialization), `JsonUtils::ParseString`, and `cUUID::FromString`.
- **`FuzzItemMetadata`**: Directly fuzzes `cProtocol_1_8_0`/`1_9_0::ParseItemMetadata`, `ReadItem` (1.8 / 1.13 / 1.13.2), `EnchantmentSerializer::ParseFromNBT`, `cFireworkItem::ParseFromNBT`, and string-based enchantment/firework parsers using both raw NBT and structured `cFastNBTWriter` round-trips.
- **`FuzzPluginMessages`**: Directly fuzzes `HandleVanillaPluginMessage` and `HandlePacketPluginMessage` across 1.8, 1.9, and 1.13 for all vanilla channels (`AdvCdm`, `AdvCmd`, `Beacon`, `BEdit`, `BSign`, `Brand`, `ItemName`, `TrSel`, `AutoCmd`, `PickItem`, `Struct`, `minecraft:brand`) plus `NamespaceSerializer::SplitNamespacedID`.

### Phase 3: World Storage, Helpers, TLS & Recipes
- **`FuzzBlockAreaAndHelpers`**: Fuzzes `cBlockArea` (`LoadFromSchematicString`, `Expand`, `Crop`, `Fill`, `Merge`, transforms), `cChunkDesc`, `Defines` string/enum converters, and `cLineBlockTracer`.
- **`FuzzWorldParsers`**: Fuzzes `.schematic` (`cSchematicFileSerializer`) and `cIniFile` parsers.
- **`FuzzMbedTLSWrappers`**: Fuzzes Cuberite's `mbedTLS++` wrappers (`cX509Cert`, `cCryptoKey`, `cSslContext` server/client handshakes, `cAesCfb128Encryptor`/`Decryptor`, `cSha1Checksum`, `cRsaPrivateKey`).
- **`FuzzRecipesAndGeometry`**: Fuzzes crafting/furnace/brewing recipe parsers, `PalettedBlockArea`, `BlockTypePalette`, `cBoundingBox`, `cProbabDistrib`, `cVoronoiMap`, `cItemGrid`, and `cCraftingGrid`.
- **`FuzzChunkSerializerAndStats`**: Fuzzes chunk network serializers (`cChunkDataSerializer`), `StatisticsSerializer`, `cIDCountSerializer`, and `cScoreboardSerializer`.

### Phase 4: TLS-HTTP, Lua Bindings, HTTP Client & World Generators
- **`FuzzSslHTTPServerConnection`**: Fuzzes end-to-end TLS client ↔ `cSslHTTPServerConnection` (including >64 KiB bodies, arbitrary TCP framing, mid-request `Terminate()`/`OnRemoteClosed()`, and raw ciphertext injection).
- **`FuzzLuaBindings`**: Fuzzes `cLuaState`, `cLuaJson` (`Parse`/`Serialize` with cycles, deep nesting, sparse arrays), `luaexpat`, in-memory `lsqlite3`, and sandboxed Lua 5.1 scripts.
- **`FuzzToLuaBindings`**: Fuzzes Cuberite's real `tolua++`-generated C++ bindings (`FuzzToLua.pkg`, 23 standalone/value-type headers) via sandboxed Lua scripts, structured adversarial method dispatch (`NaN`/`±Inf`/`1e20`/`nil`/wrong `self`/metamethod tables), and cross-type/property/GC stress.
- **`FuzzUrlClient`**: Fuzzes `cUrlClient`, `cUrlClientRequest`, and `cHttpSchemeHandler` via deterministic in-memory mock `cNetwork::Connect` (redirects, chunked TE, malformed responses, TLS PEM options).
- **`FuzzGeneratingAndPrefabs`**: Fuzzes `cPrefab` (`ParseCharMap`, `ParseBlockImage`, `ParseConnectors`, `ParseDepthWeight`, rotations, `Draw`), `VerticalStrategy`, `VerticalLimit`, `cNoise`/`cPerlinNoise`/`cRidgedMultiNoise`, and `cStringAccumCommandOutputCallback`.
- **`FuzzCubesetAndGenerators`**: Fuzzes `cPrefabPiecePool::LoadFromString` (raw + GZip Lua cubesets), `cPieceGeneratorBFSTree::PlacePieces`, `cBiomeGen` / `cTerrainHeightGen` (and caches), and cave/ravine structure generators.

### Phase 5: Differential & Semantic Invariant Fuzzers
- **`FuzzRoundTrip`**: Serialization round-trip property fuzzer (`FastNBT`, `SchematicFileSerializer`, `cEnchantments`, `cFireworkItem`, `JsonUtils`) asserting deep structural equivalence.
- **`FuzzInventoryConservation`**: Stateful UI/inventory item-conservation fuzzer driving real `src/UI/Window.cpp` (`cWindow::Clicked`, drag-painting, distribution, collection) + `cItemGrid` against an exact per-`(ItemType, ItemDamage)` ledger oracle. (Note: uses lightweight survival `cSlotArea` test subclasses rather than linking full `src/UI/SlotArea.cpp`, which pulls in World/BlockEntity/Mob/Crafting dependencies.)
- **`FuzzHTTPDiff`**: Zero-dependency differential HTTP/1.1 fuzzer comparing `cHTTPMessageParser` against an independent strict RFC 9112 parser across BOTH `HTTP_REQUEST` and `HTTP_RESPONSE` modes, plus streaming byte-fragmentation invariance checking (and optional 3-way `llhttp` comparison when `libllhttp` is installed).
- **`FuzzProtocolDifferential`**: Schema-driven bidirectional Minecraft protocol differential fuzzer across all 19 supported versions (`1.8.0` v47 – `1.14.4` v498): inbound vanilla packet schema oracle, outbound wire-format/JSON conformance oracle, `cPacketizer` 64 KiB overflow framing oracle, and cross-version packet-ID isolation check.
- **`FuzzChunkAndPaletteDiff`**: Independent spec-derived chunk wire-format decoder validating `cChunkDataSerializer` output across all 6 wire formats (`v47`, `v107`, `v110`, `v393`, `v401`, `v477`) and all 3 dimensions (Overworld, Nether, End).

## Building

Requires Clang (with `libFuzzer`, ASan, UBSan), CMake, and Ninja (or Make):

```bash
cmake -B build-fuzz -G Ninja \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_FUZZERS=ON \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5

ninja -C build-fuzz \
  FuzzFastNBT FuzzHTTP FuzzStringUtils FuzzByteBuffer FuzzCompression \
  FuzzProtocolRecognizer FuzzProtocolPackets FuzzItemMetadata FuzzPluginMessages \
  FuzzForgeHandshake FuzzCompositeChat FuzzRCON \
  FuzzBlockAreaAndHelpers FuzzWorldParsers FuzzMbedTLSWrappers \
  FuzzRecipesAndGeometry FuzzChunkSerializerAndStats \
  FuzzSslHTTPServerConnection FuzzLuaBindings FuzzUrlClient \
  FuzzGeneratingAndPrefabs FuzzCubesetAndGenerators \
  FuzzRoundTrip FuzzInventoryConservation \
  FuzzHTTPDiff FuzzProtocolDifferential FuzzChunkAndPaletteDiff \
  FuzzToLuaBindings
```

To also test Debug `ASSERT()` checks (recommended alongside `RelWithDebInfo`):

```bash
cmake -B build-fuzz-debug -G Ninja \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld" \
  -DCMAKE_BUILD_TYPE=Debug \
  -DBUILD_FUZZERS=ON \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
```

To customize sanitizers (e.g., add unsigned integer overflow detection):

```bash
-DFUZZ_SANITIZERS="address,undefined,unsigned-integer-overflow"
```

## Running

Create a corpus directory per target and pass `-rss_limit_mb` and `-timeout` to catch memory/CPU DoS bugs as well as crashes:

```bash
mkdir -p corpus/protocol_packets
ASAN_OPTIONS=quarantine_size_mb=64 \
UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
./build-fuzz/fuzz/FuzzProtocolPackets corpus/protocol_packets \
  -dict=fuzz/dictionaries/minecraft_protocol.dict \
  -rss_limit_mb=512 \
  -timeout=2 \
  -max_len=8192 \
  -jobs=4 -workers=4
```

Example for HTTP:

```bash
mkdir -p corpus/http
./build-fuzz/fuzz/FuzzHTTP corpus/http \
  -dict=fuzz/dictionaries/http.dict \
  -rss_limit_mb=512 \
  -timeout=2
```

## Reproducing a Crash / OOM / Timeout

```bash
./build-fuzz/fuzz/FuzzProtocolPackets crash-<hash>
```

## Generating Source-Based Coverage Reports (`llvm-cov`)

Build with `-DFUZZ_COVERAGE=ON` and replay a saved corpus directory to produce a per-file summary and HTML line-by-line report:

```bash
cmake -B build-fuzz-cov -G Ninja \
  -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DBUILD_FUZZERS=ON -DFUZZ_COVERAGE=ON \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5

ninja -C build-fuzz-cov \
  FuzzFastNBT FuzzHTTP FuzzStringUtils FuzzByteBuffer FuzzCompression \
  FuzzProtocolRecognizer FuzzProtocolPackets FuzzItemMetadata FuzzPluginMessages \
  FuzzForgeHandshake FuzzCompositeChat FuzzRCON \
  FuzzBlockAreaAndHelpers FuzzWorldParsers FuzzMbedTLSWrappers \
  FuzzRecipesAndGeometry FuzzChunkSerializerAndStats \
  FuzzSslHTTPServerConnection FuzzLuaBindings FuzzUrlClient \
  FuzzGeneratingAndPrefabs FuzzCubesetAndGenerators \
  FuzzRoundTrip FuzzInventoryConservation \
  FuzzHTTPDiff FuzzProtocolDifferential FuzzChunkAndPaletteDiff \
  FuzzToLuaBindings

./fuzz/run_coverage.sh /tmp/cuberite-fuzz-30m build-fuzz-cov /tmp/cuberite-fuzz-cov-report
```
