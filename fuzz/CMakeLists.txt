# Cuberite libFuzzer targets (enabled via -DBUILD_FUZZERS=ON with Clang)

set(FUZZ_COMMON_INCLUDE_DIRS
	"${CMAKE_BINARY_DIR}/include"
	"${PROJECT_SOURCE_DIR}/src"
)

# Extra sanitizers applied to Cuberite's own fuzz targets/sources (not third-party lib/
# crypto/compression libraries that intentionally rely on unsigned wraparound):
set(FUZZ_EXTRA_SANITIZERS "unsigned-integer-overflow" CACHE STRING
	"Extra comma-separated sanitizers enabled on Cuberite fuzz targets")
option(FUZZ_COVERAGE "Enable Clang source-based coverage instrumentation (-fprofile-instr-generate -fcoverage-mapping) on fuzz targets" OFF)

if(FUZZ_EXTRA_SANITIZERS)
	set(FUZZ_TARGET_SANITIZERS "${FUZZ_SANITIZERS},${FUZZ_EXTRA_SANITIZERS}")
else()
	set(FUZZ_TARGET_SANITIZERS "${FUZZ_SANITIZERS}")
endif()

set(FUZZ_COVERAGE_FLAGS "")
if(FUZZ_COVERAGE)
	set(FUZZ_COVERAGE_FLAGS -fprofile-instr-generate -fcoverage-mapping)
endif()

# Helper to configure a libFuzzer executable target cleanly:
function(add_cuberite_fuzzer TARGET_NAME)
	add_executable(${TARGET_NAME} ${ARGN})
	target_include_directories(${TARGET_NAME} PRIVATE ${FUZZ_COMMON_INCLUDE_DIRS})
	target_compile_options(${TARGET_NAME} PRIVATE
		-fsigned-char
		-g
		-fno-omit-frame-pointer
		-Wno-deprecated-literal-operator
		-fsanitize=fuzzer-no-link,${FUZZ_TARGET_SANITIZERS}
		-fno-sanitize=vptr
		${FUZZ_COVERAGE_FLAGS}
	)
	target_link_options(${TARGET_NAME} PRIVATE
		-fsanitize=fuzzer,${FUZZ_TARGET_SANITIZERS}
		-fno-sanitize=vptr
		${FUZZ_COVERAGE_FLAGS}
	)
endfunction()

# Shared silent logger & utilities:
add_library(FuzzCommon STATIC
	FuzzCommon.cpp
	${PROJECT_SOURCE_DIR}/src/StringUtils.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/StackTrace.cpp
)
target_include_directories(FuzzCommon PUBLIC ${FUZZ_COMMON_INCLUDE_DIRS})
target_compile_options(FuzzCommon PRIVATE
	-fsigned-char
	-Wno-deprecated-literal-operator
	-fsanitize=fuzzer-no-link,${FUZZ_TARGET_SANITIZERS}
	-fno-sanitize=vptr
	${FUZZ_COVERAGE_FLAGS}
)
target_link_libraries(FuzzCommon PUBLIC fmt::fmt)

# ==============================================================================
# Phase 1: Standalone Parser Fuzzers
# ==============================================================================

# 1. FastNBT parser & tree accessor fuzzer:
add_cuberite_fuzzer(FuzzFastNBT
	FuzzFastNBT.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/FastNBT.cpp
)
target_link_libraries(FuzzFastNBT PRIVATE FuzzCommon)

# 2. HTTP parsers & server connection fuzzer:
add_cuberite_fuzzer(FuzzHTTP
	FuzzHTTP.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/EnvelopeParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPFormParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPMessage.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPMessageParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPServerConnection.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/MultipartParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/NameValueParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/TransferEncodingParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/UrlParser.cpp
)
target_include_directories(FuzzHTTP SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/lib/mbedtls/include)
target_link_libraries(FuzzHTTP PRIVATE FuzzCommon mbedcrypto)

# 2b. StringUtils parser & encoding fuzzer:
add_cuberite_fuzzer(FuzzStringUtils
	FuzzStringUtils.cpp
)
target_link_libraries(FuzzStringUtils PRIVATE FuzzCommon)

# 3. cByteBuffer ring-buffer & VarInt fuzzer:
add_cuberite_fuzzer(FuzzByteBuffer
	FuzzByteBuffer.cpp
	${PROJECT_SOURCE_DIR}/src/ByteBuffer.cpp
	${PROJECT_SOURCE_DIR}/src/UUID.cpp
)
target_include_directories(FuzzByteBuffer SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/lib/mbedtls/include)
target_link_libraries(FuzzByteBuffer PRIVATE FuzzCommon mbedcrypto)

# 4. StringCompression & CircularBufferExtractor fuzzer:
add_cuberite_fuzzer(FuzzCompression
	FuzzCompression.cpp
	${PROJECT_SOURCE_DIR}/src/ByteBuffer.cpp
	${PROJECT_SOURCE_DIR}/src/UUID.cpp
	${PROJECT_SOURCE_DIR}/src/StringCompression.cpp
	${PROJECT_SOURCE_DIR}/src/CircularBufferCompressor.cpp
)
target_include_directories(FuzzCompression SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/lib/mbedtls/include)
target_link_libraries(FuzzCompression PRIVATE FuzzCommon libdeflate mbedcrypto)

# ==============================================================================
# Phase 2: Minecraft Protocol Fuzzers (1.8 - 1.14.4)
# ==============================================================================

add_library(CuberiteProtocolFuzzLib STATIC
	ProtocolStubs.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/ForgeHandshake.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Packetizer.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Protocol_1_8.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Protocol_1_9.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Protocol_1_10.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Protocol_1_11.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Protocol_1_12.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Protocol_1_13.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Protocol_1_14.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/ProtocolRecognizer.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_13.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_13_1.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_14.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_15.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_16.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Upgrade.cpp
	${PROJECT_SOURCE_DIR}/src/BlockType.cpp
	${PROJECT_SOURCE_DIR}/src/ByteBuffer.cpp
	${PROJECT_SOURCE_DIR}/src/ChatColor.cpp
	${PROJECT_SOURCE_DIR}/src/ChunkData.cpp
	${PROJECT_SOURCE_DIR}/src/CircularBufferCompressor.cpp
	${PROJECT_SOURCE_DIR}/src/Color.cpp
	${PROJECT_SOURCE_DIR}/src/CompositeChat.cpp
	${PROJECT_SOURCE_DIR}/src/Defines.cpp
	${PROJECT_SOURCE_DIR}/src/Enchantments.cpp
	${PROJECT_SOURCE_DIR}/src/FastRandom.cpp
	${PROJECT_SOURCE_DIR}/src/IniFile.cpp
	${PROJECT_SOURCE_DIR}/src/Item.cpp
	${PROJECT_SOURCE_DIR}/src/ItemGrid.cpp
	${PROJECT_SOURCE_DIR}/src/JsonUtils.cpp
	${PROJECT_SOURCE_DIR}/src/MemorySettingsRepository.cpp
	${PROJECT_SOURCE_DIR}/src/Noise/Noise.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/CriticalSection.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/File.cpp
	${PROJECT_SOURCE_DIR}/src/RCONServer.cpp
	${PROJECT_SOURCE_DIR}/src/Registries/BlockStates.cpp
	${PROJECT_SOURCE_DIR}/src/StringCompression.cpp
	${PROJECT_SOURCE_DIR}/src/UUID.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/EnchantmentSerializer.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/FastNBT.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/FireworksSerializer.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/NamespaceSerializer.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/AesCfb128Decryptor.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/AesCfb128Encryptor.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CryptoKey.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CtrDrbgContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/EntropyContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/RsaPrivateKey.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/Sha1Checksum.cpp
)
target_include_directories(CuberiteProtocolFuzzLib PUBLIC ${FUZZ_COMMON_INCLUDE_DIRS})
target_include_directories(CuberiteProtocolFuzzLib SYSTEM PUBLIC
	${PROJECT_SOURCE_DIR}/lib/mbedtls/include
	${PROJECT_SOURCE_DIR}/lib/SQLiteCpp/include
	${PROJECT_SOURCE_DIR}/lib/sqlite
	${PROJECT_SOURCE_DIR}/lib/lua/src
	${PROJECT_SOURCE_DIR}/lib/tolua++/include
	${PROJECT_SOURCE_DIR}/lib
)
target_compile_options(CuberiteProtocolFuzzLib PRIVATE
	-fsigned-char
	-Wno-deprecated-literal-operator
	-fsanitize=fuzzer-no-link,${FUZZ_TARGET_SANITIZERS}
	-fno-sanitize=vptr
	${FUZZ_COVERAGE_FLAGS}
)
target_link_libraries(CuberiteProtocolFuzzLib PUBLIC
	FuzzCommon
	jsoncpp_static
	libdeflate
	mbedcrypto
	mbedtls
	mbedx509
)

# 5. Handshake, version recognition, old-ping & HTTP redirect fuzzer:
add_cuberite_fuzzer(FuzzProtocolRecognizer
	FuzzProtocolRecognizer.cpp
)
target_link_libraries(FuzzProtocolRecognizer PRIVATE CuberiteProtocolFuzzLib)

# 6. Multi-version protocol packet & decompression fuzzer (1.8 - 1.14.4):
add_cuberite_fuzzer(FuzzProtocolPackets
	FuzzProtocolPackets.cpp
)
target_link_libraries(FuzzProtocolPackets PRIVATE CuberiteProtocolFuzzLib)

# 7. Forge Modloader Handshake (FML|HS) fuzzer:
add_cuberite_fuzzer(FuzzForgeHandshake
	FuzzForgeHandshake.cpp
)
target_link_libraries(FuzzForgeHandshake PRIVATE CuberiteProtocolFuzzLib)

# 8. CompositeChat, JSON, and UUID parser fuzzer:
add_cuberite_fuzzer(FuzzCompositeChat
	FuzzCompositeChat.cpp
)
target_link_libraries(FuzzCompositeChat PRIVATE CuberiteProtocolFuzzLib)

# 9. RCON binary protocol server fuzzer:
add_cuberite_fuzzer(FuzzRCON
	FuzzRCON.cpp
)
target_link_libraries(FuzzRCON PRIVATE CuberiteProtocolFuzzLib)

# 10. Direct Item NBT metadata, Enchantment, and Firework parser fuzzer:
add_cuberite_fuzzer(FuzzItemMetadata
	FuzzItemMetadata.cpp
)
target_link_libraries(FuzzItemMetadata PRIVATE CuberiteProtocolFuzzLib)

# 11. Vanilla & custom PluginMessage parser fuzzer:
add_cuberite_fuzzer(FuzzPluginMessages
	FuzzPluginMessages.cpp
)
target_link_libraries(FuzzPluginMessages PRIVATE CuberiteProtocolFuzzLib)

# ==============================================================================
# Phase 3: World Geometry, Lua-Exposed C++ API Helpers, and File Parser Fuzzers
# ==============================================================================

add_library(CuberiteWorldFuzzLib STATIC
	FuzzWorldStubs.cpp
	${PROJECT_SOURCE_DIR}/src/BiomeDef.cpp
	${PROJECT_SOURCE_DIR}/src/BlockArea.cpp
	${PROJECT_SOURCE_DIR}/src/ChunkData.cpp
	${PROJECT_SOURCE_DIR}/src/Cuboid.cpp
	${PROJECT_SOURCE_DIR}/src/Defines.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/ChunkDesc.cpp
	${PROJECT_SOURCE_DIR}/src/IniFile.cpp
	${PROJECT_SOURCE_DIR}/src/Noise/Noise.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/CriticalSection.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/Event.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/File.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/GZipFile.cpp
	${PROJECT_SOURCE_DIR}/src/StringCompression.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/FastNBT.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/SchematicFileSerializer.cpp
)
target_include_directories(CuberiteWorldFuzzLib PUBLIC ${FUZZ_COMMON_INCLUDE_DIRS})
target_include_directories(CuberiteWorldFuzzLib SYSTEM PUBLIC
	${PROJECT_SOURCE_DIR}/lib/lua/src
	${PROJECT_SOURCE_DIR}/lib/tolua++/include
	${PROJECT_SOURCE_DIR}/lib
)
target_compile_options(CuberiteWorldFuzzLib PRIVATE
	-fsigned-char
	-Wno-deprecated-literal-operator
	-fsanitize=fuzzer-no-link,${FUZZ_TARGET_SANITIZERS}
	-fno-sanitize=vptr
	${FUZZ_COVERAGE_FLAGS}
)
target_link_libraries(CuberiteWorldFuzzLib PUBLIC
	FuzzCommon
	libdeflate
)

# 12. BlockArea, ChunkDesc, Cuboid, and Defines API helper fuzzer:
add_cuberite_fuzzer(FuzzBlockAreaAndHelpers
	FuzzBlockAreaAndHelpers.cpp
)
target_link_libraries(FuzzBlockAreaAndHelpers PRIVATE CuberiteWorldFuzzLib)

# 13. World/config file parsers (.schematic, cIniFile, BiomeDef):
add_cuberite_fuzzer(FuzzWorldParsers
	FuzzWorldParsers.cpp
)
target_link_libraries(FuzzWorldParsers PRIVATE CuberiteWorldFuzzLib)

# ==============================================================================
# Phase 4: Remaining Codebase Coverage Gaps (mbedTLS++, Palettes/Geometry/Grids, ChunkSerializer/Stats)
# ==============================================================================

# 14. mbedTLS++ wrappers (X509, CryptoKey, RsaPrivateKey, AesCfb128, Sha1, BufferedSslContext TLS):
add_cuberite_fuzzer(FuzzMbedTLSWrappers
	FuzzMbedTLSWrappers.cpp
	${PROJECT_SOURCE_DIR}/src/ByteBuffer.cpp
	${PROJECT_SOURCE_DIR}/src/UUID.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/AesCfb128Decryptor.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/AesCfb128Encryptor.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/BufferedSslContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CryptoKey.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CtrDrbgContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/EntropyContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/RsaPrivateKey.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/Sha1Checksum.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/SslConfig.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/SslContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/X509Cert.cpp
)
target_include_directories(FuzzMbedTLSWrappers SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/lib/mbedtls/include)
target_link_libraries(FuzzMbedTLSWrappers PRIVATE FuzzCommon mbedtls mbedx509 mbedcrypto)

# 15. BlockTypePalette (TSV/JSON), PalettedBlockArea, ProbabDistrib, BoundingBox, VoronoiMap, ItemGrid/CraftingGrid:
add_cuberite_fuzzer(FuzzRecipesAndGeometry
	FuzzRecipesAndGeometry.cpp
	${PROJECT_SOURCE_DIR}/src/Bindings/BlockState.cpp
	${PROJECT_SOURCE_DIR}/src/Bindings/BlockTypePalette.cpp
	${PROJECT_SOURCE_DIR}/src/BoundingBox.cpp
	${PROJECT_SOURCE_DIR}/src/CraftingRecipes.cpp
	${PROJECT_SOURCE_DIR}/src/Cuboid.cpp
	${PROJECT_SOURCE_DIR}/src/PalettedBlockArea.cpp
	${PROJECT_SOURCE_DIR}/src/ProbabDistrib.cpp
	${PROJECT_SOURCE_DIR}/src/VoronoiMap.cpp
)
target_link_libraries(FuzzRecipesAndGeometry PRIVATE CuberiteProtocolFuzzLib)

# 16. ChunkDataSerializer (v47-v477), StatisticsSerializer, IDCountSerializer, ScoreboardSerializer, Recipe parsers:
add_cuberite_fuzzer(FuzzChunkSerializerAndStats
	FuzzChunkSerializerAndStats.cpp
	${PROJECT_SOURCE_DIR}/src/BrewingRecipes.cpp
	${PROJECT_SOURCE_DIR}/src/CraftingRecipes.cpp
	${PROJECT_SOURCE_DIR}/src/FurnaceRecipe.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/GZipFile.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/ChunkDataSerializer.cpp
	${PROJECT_SOURCE_DIR}/src/Scoreboard.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/MapSerializer.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/ScoreboardSerializer.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/StatisticsSerializer.cpp
)
target_link_libraries(FuzzChunkSerializerAndStats PRIVATE CuberiteProtocolFuzzLib)

# 17. End-to-end HTTPS (cSslHTTPServerConnection + cBufferedSslContext + HTTP/Form parsers):
add_cuberite_fuzzer(FuzzSslHTTPServerConnection
	FuzzSslHTTPServerConnection.cpp
	${PROJECT_SOURCE_DIR}/src/ByteBuffer.cpp
	${PROJECT_SOURCE_DIR}/src/UUID.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/EnvelopeParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPFormParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPMessage.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPMessageParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPServerConnection.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/MultipartParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/NameValueParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/SslHTTPServerConnection.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/TransferEncodingParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/UrlParser.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/BufferedSslContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CryptoKey.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CtrDrbgContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/EntropyContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/SslConfig.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/SslContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/X509Cert.cpp
)
target_include_directories(FuzzSslHTTPServerConnection SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/lib/mbedtls/include)
target_link_libraries(FuzzSslHTTPServerConnection PRIVATE FuzzCommon mbedtls mbedx509 mbedcrypto)

# 18. Lua bindings (cLuaState, cLuaJson, luaexpat, lsqlite3):
add_cuberite_fuzzer(FuzzLuaBindings
	FuzzLuaBindings.cpp
	${PROJECT_SOURCE_DIR}/src/Bindings/LuaJson.cpp
	${PROJECT_SOURCE_DIR}/src/Bindings/LuaState.cpp
	${PROJECT_SOURCE_DIR}/src/JsonUtils.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/CriticalSection.cpp
	${PROJECT_SOURCE_DIR}/src/UUID.cpp
)
target_include_directories(FuzzLuaBindings SYSTEM PRIVATE
	${PROJECT_SOURCE_DIR}/lib/lua/src
	${PROJECT_SOURCE_DIR}/lib/tolua++/include
	${PROJECT_SOURCE_DIR}/lib/mbedtls/include
	${PROJECT_SOURCE_DIR}/lib/SQLiteCpp/include
	${PROJECT_SOURCE_DIR}/lib/sqlite
	${PROJECT_SOURCE_DIR}/lib
)
target_link_libraries(FuzzLuaBindings PRIVATE
	FuzzCommon
	lualib
	tolualib
	luaexpat
	lsqlite
	expat
	sqlite3
	jsoncpp_static
	mbedcrypto
)
add_dependencies(FuzzLuaBindings GenerateBindings)

# 19. HTTP/HTTPS client state machine (cUrlClient, redirects, TLS options, response parser):
add_cuberite_fuzzer(FuzzUrlClient
	FuzzUrlClient.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/EnvelopeParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPMessage.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPMessageParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/NameValueParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/TransferEncodingParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/UrlClient.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/UrlParser.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/CriticalSection.cpp
	${PROJECT_SOURCE_DIR}/src/OSSupport/Event.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CryptoKey.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/CtrDrbgContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/EntropyContext.cpp
	${PROJECT_SOURCE_DIR}/src/mbedTLS++/X509Cert.cpp
)
target_include_directories(FuzzUrlClient SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/lib/mbedtls/include)
target_link_libraries(FuzzUrlClient PRIVATE FuzzCommon mbedx509 mbedcrypto)

# 20. World generation & prefab parsers (cPrefab, VerticalStrategy, VerticalLimit, Noise, CommandOutput):
add_cuberite_fuzzer(FuzzGeneratingAndPrefabs
	FuzzGeneratingAndPrefabs.cpp
	${PROJECT_SOURCE_DIR}/src/BlockInfo.cpp
	${PROJECT_SOURCE_DIR}/src/CommandOutput.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/PieceModifier.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/PiecePool.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/Prefab.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/VerticalLimit.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/VerticalStrategy.cpp
)
target_link_libraries(FuzzGeneratingAndPrefabs PRIVATE CuberiteWorldFuzzLib)

# 21. Cubeset Lua/GZip loader, BFS piece generator, Biome/Height/Cave/Ravine generators:
add_cuberite_fuzzer(FuzzCubesetAndGenerators
	FuzzCubesetAndGenerators.cpp
	${PROJECT_SOURCE_DIR}/src/Bindings/LuaState.cpp
	${PROJECT_SOURCE_DIR}/src/BlockInfo.cpp
	${PROJECT_SOURCE_DIR}/src/FastRandom.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/BioGen.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/Caves.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/GridStructGen.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/HeiGen.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/PieceGeneratorBFSTree.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/PieceModifier.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/PiecePool.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/Prefab.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/PrefabPiecePool.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/Ravines.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/VerticalLimit.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/VerticalStrategy.cpp
	${PROJECT_SOURCE_DIR}/src/ProbabDistrib.cpp
	${PROJECT_SOURCE_DIR}/src/UUID.cpp
	${PROJECT_SOURCE_DIR}/src/VoronoiMap.cpp
)
target_include_directories(FuzzCubesetAndGenerators SYSTEM PRIVATE
	${PROJECT_SOURCE_DIR}/lib/lua/src
	${PROJECT_SOURCE_DIR}/lib/tolua++/include
	${PROJECT_SOURCE_DIR}/lib/mbedtls/include
	${PROJECT_SOURCE_DIR}/lib
)
target_link_libraries(FuzzCubesetAndGenerators PRIVATE
	CuberiteWorldFuzzLib
	lualib
	tolualib
	mbedcrypto
)
add_dependencies(FuzzCubesetAndGenerators GenerateBindings)

# 22. Serialization round-trip property fuzzer (FastNBT, Schematic, Enchantments, Fireworks, JsonUtils):
add_cuberite_fuzzer(FuzzRoundTrip
	FuzzRoundTrip.cpp
	${PROJECT_SOURCE_DIR}/src/Enchantments.cpp
	${PROJECT_SOURCE_DIR}/src/JsonUtils.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/FireworksSerializer.cpp
)
target_link_libraries(FuzzRoundTrip PRIVATE CuberiteWorldFuzzLib jsoncpp_static)

# 23. Stateful UI window & inventory item-conservation fuzzer (drives real src/UI/Window.cpp + cSlotArea + cItemGrid):
add_cuberite_fuzzer(FuzzInventoryConservation
	FuzzInventoryConservation.cpp
	${PROJECT_SOURCE_DIR}/src/UI/Window.cpp
)
target_link_libraries(FuzzInventoryConservation PRIVATE CuberiteProtocolFuzzLib)

# 24. Differential HTTP/1.1 fuzzer (cHTTPMessageParser vs built-in strict RFC 9112 oracle + streaming invariance;
#     also runs 3-way against Node.js llhttp when libllhttp is installed):
add_cuberite_fuzzer(FuzzHTTPDiff
	FuzzHTTPDiff.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/EnvelopeParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/HTTPMessageParser.cpp
	${PROJECT_SOURCE_DIR}/src/HTTP/TransferEncodingParser.cpp
)
target_link_libraries(FuzzHTTPDiff PRIVATE FuzzCommon)
find_library(LLHTTP_LIBRARY NAMES llhttp)
find_path(LLHTTP_INCLUDE_DIR NAMES llhttp.h)
if(LLHTTP_LIBRARY AND LLHTTP_INCLUDE_DIR)
	target_compile_definitions(FuzzHTTPDiff PRIVATE CUBERITE_HAVE_LLHTTP=1)
	target_include_directories(FuzzHTTPDiff SYSTEM PRIVATE ${LLHTTP_INCLUDE_DIR})
	target_link_libraries(FuzzHTTPDiff PRIVATE ${LLHTTP_LIBRARY})
endif()

# 25. Bidirectional Minecraft protocol schema differential fuzzer (all 19 versions 1.8.0-1.14.4):
add_cuberite_fuzzer(FuzzProtocolDifferential
	FuzzProtocolDifferential.cpp
	${PROJECT_SOURCE_DIR}/src/JsonUtils.cpp
)
target_link_libraries(FuzzProtocolDifferential PRIVATE CuberiteProtocolFuzzLib jsoncpp_static)

# 26. Differential ChunkDataSerializer & Palette wire-format decoder (all 6 chunk formats v47-v477 x 3 dimensions):
add_cuberite_fuzzer(FuzzChunkAndPaletteDiff
	FuzzChunkAndPaletteDiff.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/ChunkDataSerializer.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_13.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_13_1.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_14.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Upgrade.cpp
	${PROJECT_SOURCE_DIR}/src/ChunkData.cpp
	${PROJECT_SOURCE_DIR}/src/StringCompression.cpp
	${PROJECT_SOURCE_DIR}/src/WorldStorage/FastNBT.cpp
)
target_link_libraries(FuzzChunkAndPaletteDiff PRIVATE CuberiteProtocolFuzzLib libdeflate)

# 27. Real tolua++-generated C++ bindings fuzzer for standalone/value-type Cuberite classes:
set(FUZZ_TOLUA_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/tolua_gen")
set(FUZZ_TOLUA_GEN_CPP "${FUZZ_TOLUA_GEN_DIR}/FuzzToLuaBindings_gen.cpp")
set(FUZZ_TOLUA_GEN_H   "${FUZZ_TOLUA_GEN_DIR}/FuzzToLuaBindings_gen.h")
set(FUZZ_TOLUA_PKG     "${CMAKE_CURRENT_SOURCE_DIR}/FuzzToLua.pkg")
set(FUZZ_TOLUA_SCRIPT  "${CMAKE_CURRENT_SOURCE_DIR}/GenerateFuzzToLuaBindings.lua")

set(FUZZ_TOLUA_HEADERS
	${PROJECT_SOURCE_DIR}/src/Vector3.h
	${PROJECT_SOURCE_DIR}/src/ChunkDef.h
	${PROJECT_SOURCE_DIR}/src/BiomeDef.h
	${PROJECT_SOURCE_DIR}/src/IniFile.h
	${PROJECT_SOURCE_DIR}/src/BlockType.h
	${PROJECT_SOURCE_DIR}/src/BlockInfo.h
	${PROJECT_SOURCE_DIR}/src/StringUtils.h
	${PROJECT_SOURCE_DIR}/src/Defines.h
	${PROJECT_SOURCE_DIR}/src/ChatColor.h
	${PROJECT_SOURCE_DIR}/src/Color.h
	${PROJECT_SOURCE_DIR}/src/EffectID.h
	${PROJECT_SOURCE_DIR}/src/Enchantments.h
	${PROJECT_SOURCE_DIR}/src/Item.h
	${PROJECT_SOURCE_DIR}/src/ItemGrid.h
	${PROJECT_SOURCE_DIR}/src/Cuboid.h
	${PROJECT_SOURCE_DIR}/src/BoundingBox.h
	${PROJECT_SOURCE_DIR}/src/BlockArea.h
	${PROJECT_SOURCE_DIR}/src/Generating/ChunkDesc.h
	${PROJECT_SOURCE_DIR}/src/CraftingRecipes.h
	${PROJECT_SOURCE_DIR}/src/CompositeChat.h
	${PROJECT_SOURCE_DIR}/src/UUID.h
	${PROJECT_SOURCE_DIR}/src/Mobs/MonsterTypes.h
	${PROJECT_SOURCE_DIR}/src/Registries/CustomStatistics.h
)

add_custom_command(
	OUTPUT ${FUZZ_TOLUA_GEN_CPP} ${FUZZ_TOLUA_GEN_H}
	COMMAND ${CMAKE_COMMAND} -E make_directory "${FUZZ_TOLUA_GEN_DIR}"
	COMMAND $<TARGET_FILE:lua> "${FUZZ_TOLUA_SCRIPT}" "${PROJECT_SOURCE_DIR}" "${FUZZ_TOLUA_PKG}" "${FUZZ_TOLUA_GEN_CPP}" "${FUZZ_TOLUA_GEN_H}"
	WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/src"
	DEPENDS
		lua
		${FUZZ_TOLUA_SCRIPT}
		${FUZZ_TOLUA_PKG}
		${PROJECT_SOURCE_DIR}/src/Bindings/BindingsProcessor.lua
		${FUZZ_TOLUA_HEADERS}
	COMMENT "Generating standalone tolua++ C++ bindings for FuzzToLuaBindings"
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
	# Generated tolua++ code contains old-style casts and unused variables; keep full sanitizers enabled:
	set_source_files_properties("${FUZZ_TOLUA_GEN_CPP}" PROPERTIES COMPILE_OPTIONS -Wno-everything)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	set_source_files_properties("${FUZZ_TOLUA_GEN_CPP}" PROPERTIES COMPILE_OPTIONS -w)
endif()

add_cuberite_fuzzer(FuzzToLuaBindings
	FuzzToLuaBindings.cpp
	${FUZZ_TOLUA_GEN_CPP}
	${PROJECT_SOURCE_DIR}/src/BiomeDef.cpp
	${PROJECT_SOURCE_DIR}/src/BlockArea.cpp
	${PROJECT_SOURCE_DIR}/src/BlockInfo.cpp
	${PROJECT_SOURCE_DIR}/src/BoundingBox.cpp
	${PROJECT_SOURCE_DIR}/src/CraftingRecipes.cpp
	${PROJECT_SOURCE_DIR}/src/Cuboid.cpp
	${PROJECT_SOURCE_DIR}/src/Generating/ChunkDesc.cpp
)
target_include_directories(FuzzToLuaBindings PRIVATE
	"${FUZZ_TOLUA_GEN_DIR}"
	"${PROJECT_SOURCE_DIR}/src/Bindings"
)
target_include_directories(FuzzToLuaBindings SYSTEM PRIVATE
	${PROJECT_SOURCE_DIR}/lib/lua/src
	${PROJECT_SOURCE_DIR}/lib/tolua++/include
	${PROJECT_SOURCE_DIR}/lib
)
target_link_libraries(FuzzToLuaBindings PRIVATE
	CuberiteProtocolFuzzLib
	lualib
	tolualib
)
