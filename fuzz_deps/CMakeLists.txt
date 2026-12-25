cmake_minimum_required(VERSION 3.17)
project(CuberiteDepFuzzers LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CUBERITE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")

# Instrument both dependency libraries and harnesses with libFuzzer coverage + ASan + UBSan:
set(DEP_FUZZ_COMPILE_FLAGS
	-fsanitize=fuzzer-no-link,address,undefined
	-fno-sanitize-recover=undefined
	-fno-omit-frame-pointer
	-g
	-O1
)
set(DEP_FUZZ_LINK_FLAGS
	-fsanitize=fuzzer,address,undefined
	-fno-sanitize-recover=undefined
)

add_compile_options(${DEP_FUZZ_COMPILE_FLAGS})
add_link_options(-fsanitize=address,undefined)

find_package(Threads REQUIRED)

# Configure dependency options identically to Cuberite:
set(EXPAT_SHARED_LIBS      OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_DOCS       OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_EXAMPLES   OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_TOOLS      OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_PKGCONFIG  OFF CACHE BOOL "" FORCE)
set(EXPAT_ENABLE_INSTALL   OFF CACHE BOOL "" FORCE)

set(JSONCPP_WITH_TESTS                OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_POST_BUILD_UNITTEST  OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_PKGCONFIG_SUPPORT    OFF CACHE BOOL "" FORCE)
set(JSONCPP_WITH_CMAKE_PACKAGE        OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS                 OFF CACHE BOOL "" FORCE)
set(BUILD_OBJECT_LIBS                 OFF CACHE BOOL "" FORCE)

set(LIBDEFLATE_BUILD_STATIC_LIB ON  CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_GZIP       OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_TESTS      OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_USE_SHARED_LIB   OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_INSTALL          OFF CACHE BOOL "" FORCE)

set(EVENT__DISABLE_OPENSSL   YES CACHE BOOL "" FORCE)
set(EVENT__DISABLE_BENCHMARK YES CACHE BOOL "" FORCE)
set(EVENT__DISABLE_TESTS     YES CACHE BOOL "" FORCE)
set(EVENT__DISABLE_REGRESS   YES CACHE BOOL "" FORCE)
set(EVENT__DISABLE_SAMPLES   YES CACHE BOOL "" FORCE)
set(EVENT__LIBRARY_TYPE "STATIC" CACHE STRING "" FORCE)

set(ENABLE_PROGRAMS        OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING         OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
set(MBEDTLS_USER_CONFIG_FILE "${CUBERITE_ROOT}/CMake/mbedtls_user_config.h" CACHE FILEPATH "" FORCE)

set(SQLITE_ENABLE_COLUMN_METADATA  OFF CACHE BOOL "" FORCE)
set(SQLITE_ENABLE_JSON1            OFF CACHE BOOL "" FORCE)
set(SQLITECPP_INCLUDE_SCRIPT       OFF CACHE BOOL "" FORCE)
set(SQLITECPP_RUN_CPPCHECK         OFF CACHE BOOL "" FORCE)
set(SQLITECPP_RUN_CPPLINT          OFF CACHE BOOL "" FORCE)
set(SQLITECPP_USE_STACK_PROTECTION OFF CACHE BOOL "" FORCE)
set(SQLITECPP_USE_STATIC_RUNTIME   OFF CACHE BOOL "" FORCE)

add_subdirectory("${CUBERITE_ROOT}/lib/expat/expat" "${CMAKE_CURRENT_BINARY_DIR}/deps/expat" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/fmt" "${CMAKE_CURRENT_BINARY_DIR}/deps/fmt" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/jsoncpp" "${CMAKE_CURRENT_BINARY_DIR}/deps/jsoncpp" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/libdeflate" "${CMAKE_CURRENT_BINARY_DIR}/deps/libdeflate" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/libevent" "${CMAKE_CURRENT_BINARY_DIR}/deps/libevent" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/lua" "${CMAKE_CURRENT_BINARY_DIR}/deps/lua" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/luaexpat" "${CMAKE_CURRENT_BINARY_DIR}/deps/luaexpat" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/mbedtls" "${CMAKE_CURRENT_BINARY_DIR}/deps/mbedtls" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/SQLiteCpp" "${CMAKE_CURRENT_BINARY_DIR}/deps/SQLiteCpp" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/sqlite" "${CMAKE_CURRENT_BINARY_DIR}/deps/sqlite" EXCLUDE_FROM_ALL)
add_subdirectory("${CUBERITE_ROOT}/lib/tolua++" "${CMAKE_CURRENT_BINARY_DIR}/deps/tolua++" EXCLUDE_FROM_ALL)

function(add_dep_fuzzer TARGET)
	add_executable(${TARGET} ${ARGN})
	target_compile_definitions(${TARGET} PRIVATE TEST_GLOBALS)
	target_include_directories(${TARGET} PRIVATE "${CUBERITE_ROOT}/src")
	target_link_options(${TARGET} PRIVATE ${DEP_FUZZ_LINK_FLAGS})
endfunction()

# 1. FuzzDepExpat
add_dep_fuzzer(FuzzDepExpat FuzzDepExpat.cpp)
target_link_libraries(FuzzDepExpat PRIVATE expat)

# 2. FuzzDepJsonCpp
add_dep_fuzzer(FuzzDepJsonCpp
	FuzzDepJsonCpp.cpp
	"${CUBERITE_ROOT}/src/JsonUtils.cpp"
	"${CUBERITE_ROOT}/src/StringUtils.cpp"
)
target_link_libraries(FuzzDepJsonCpp PRIVATE jsoncpp_static fmt::fmt)

# 3. FuzzDepMbedTLS
add_dep_fuzzer(FuzzDepMbedTLS
	FuzzDepMbedTLS.cpp
	"${CUBERITE_ROOT}/src/mbedTLS++/AesCfb128Decryptor.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/AesCfb128Encryptor.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/BufferedSslContext.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/CryptoKey.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/CtrDrbgContext.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/EntropyContext.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/RsaPrivateKey.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/Sha1Checksum.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/SslConfig.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/SslContext.cpp"
	"${CUBERITE_ROOT}/src/mbedTLS++/X509Cert.cpp"
	"${CUBERITE_ROOT}/src/ByteBuffer.cpp"
	"${CUBERITE_ROOT}/src/UUID.cpp"
	"${CUBERITE_ROOT}/src/StringUtils.cpp"
	"${CUBERITE_ROOT}/src/OSSupport/CriticalSection.cpp"
)
target_include_directories(FuzzDepMbedTLS SYSTEM PRIVATE "${CUBERITE_ROOT}/lib/mbedtls/include")
target_link_libraries(FuzzDepMbedTLS PRIVATE mbedtls mbedx509 mbedcrypto fmt::fmt Threads::Threads)

# 4. FuzzDepLibdeflate
add_dep_fuzzer(FuzzDepLibdeflate
	FuzzDepLibdeflate.cpp
	"${CUBERITE_ROOT}/src/StringCompression.cpp"
	"${CUBERITE_ROOT}/src/StringUtils.cpp"
)
target_link_libraries(FuzzDepLibdeflate PRIVATE libdeflate_static fmt::fmt)

# 5. FuzzDepSQLite
add_dep_fuzzer(FuzzDepSQLite FuzzDepSQLite.cpp)
target_link_libraries(FuzzDepSQLite PRIVATE SQLiteCpp sqlite3 Threads::Threads ${CMAKE_DL_LIBS})

# 6. FuzzDepLua
# Lua 5.1.4's lua_number2int in ltable.c intentionally casts large doubles to int
# before comparing back; disable float-cast-overflow on lualib only so all other
# UBSan/ASan checks remain active on Lua, luaexpat, and expat.
target_compile_options(lualib PRIVATE -fno-sanitize=float-cast-overflow)
add_dep_fuzzer(FuzzDepLua FuzzDepLua.cpp)
target_include_directories(FuzzDepLua PRIVATE
	"${CUBERITE_ROOT}/lib/lua/src"
	"${CUBERITE_ROOT}/lib/luaexpat"
)
target_link_libraries(FuzzDepLua PRIVATE lualib luaexpat expat lsqlite sqlite3 Threads::Threads ${CMAKE_DL_LIBS} m)

# 7. FuzzDepLibevent
add_dep_fuzzer(FuzzDepLibevent FuzzDepLibevent.cpp)
target_link_libraries(FuzzDepLibevent PRIVATE event_core_static event_extra_static event_pthreads_static Threads::Threads)

# 8. FuzzDepToLua
# tolualib keeps all DEP_FUZZ_COMPILE_FLAGS (including float-cast-overflow);
# -fno-sanitize=float-cast-overflow remains scoped to lualib PRIVATE above.
# FUZZ_TOLUA_UNSAFE_PROBES=1 enables all previously crashing lib/tolua++ runtime probes.
add_dep_fuzzer(FuzzDepToLua FuzzDepToLua.cpp)
target_compile_definitions(FuzzDepToLua PRIVATE FUZZ_TOLUA_UNSAFE_PROBES=1)
target_include_directories(FuzzDepToLua PRIVATE
	"${CUBERITE_ROOT}/lib/tolua++/include"
	"${CUBERITE_ROOT}/lib/lua/src"
	"${CUBERITE_ROOT}/lib"
)
target_link_libraries(FuzzDepToLua PRIVATE tolualib lualib m)
