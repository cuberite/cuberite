function(build_dependencies)
	# Set options for SQLiteCpp, disable all their lints and other features we don't need:
	set(SQLITE_ENABLE_COLUMN_METADATA  OFF CACHE BOOL "Enable Column::getColumnOriginName(). Require support from sqlite3 library.")
	set(SQLITE_ENABLE_JSON1            OFF CACHE BOOL "Enable JSON1 extension when building internal sqlite3 library.")
	set(SQLITECPP_INCLUDE_SCRIPT       OFF CACHE BOOL "Include config & script files.")
	set(SQLITECPP_RUN_CPPCHECK         OFF CACHE BOOL "Run cppcheck C++ static analysis tool.")
	set(SQLITECPP_RUN_CPPLINT          OFF CACHE BOOL "Run cpplint.py tool for Google C++ StyleGuide.")
	set(SQLITECPP_USE_STACK_PROTECTION OFF CACHE BOOL "USE Stack Protection hardening.")
	set(SQLITECPP_USE_STATIC_RUNTIME   OFF CACHE BOOL "Use MSVC static runtime (default for internal googletest).")

	# Set options for LibEvent, disable all their tests and benchmarks:
	set(EVENT__DISABLE_OPENSSL   YES CACHE BOOL   "Disable OpenSSL in LibEvent")
	set(EVENT__DISABLE_BENCHMARK YES CACHE BOOL   "Disable LibEvent benchmarks")
	set(EVENT__DISABLE_TESTS     YES CACHE BOOL   "Disable LibEvent tests")
	set(EVENT__DISABLE_REGRESS   YES CACHE BOOL   "Disable LibEvent regression tests")
	set(EVENT__DISABLE_SAMPLES   YES CACHE BOOL   "Disable LibEvent samples")
	set(EVENT__LIBRARY_TYPE "STATIC" CACHE STRING "Use static LibEvent libraries")

	# Set options for JsonCPP, disabling all of their tests:
	set(JSONCPP_WITH_TESTS OFF CACHE BOOL "Compile and (for jsoncpp_check) run JsonCpp test executables")
	set(JSONCPP_WITH_POST_BUILD_UNITTEST OFF CACHE BOOL "Automatically run unit-tests as a post build step")
	set(JSONCPP_WITH_PKGCONFIG_SUPPORT OFF CACHE BOOL "Generate and install .pc files")
	set(JSONCPP_WITH_CMAKE_PACKAGE OFF CACHE BOOL "Generate and install cmake package files")
	set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build jsoncpp_lib as a shared library.")
	set(BUILD_OBJECT_LIBS OFF CACHE BOOL "Build jsoncpp_lib as a object library.")

	# Set options for expat:
	set(EXPAT_SHARED_LIBS      OFF CACHE BOOL "Build a shared expat library")
	set(EXPAT_MSVC_STATIC_CRT  ON  CACHE BOOL "Use /MT flag (static CRT) when compiling in MSVC")
	set(EXPAT_BUILD_DOCS       OFF CACHE BOOL "Build man page for xmlwf")
	set(EXPAT_BUILD_EXAMPLES   OFF CACHE BOOL "Build the examples for expat library")
	set(EXPAT_BUILD_TESTS      OFF CACHE BOOL "Build the tests for expat library")
	set(EXPAT_BUILD_TOOLS      OFF CACHE BOOL "Build the xmlwf tool for expat library")
	set(EXPAT_BUILD_PKGCONFIG  OFF CACHE BOOL "Build pkg-config file")
	set(EXPAT_ENABLE_INSTALL   OFF CACHE BOOL "Install expat files in cmake install target")

	# Set options for libdeflate:
	set(LIBDEFLATE_BUILD_STATIC_LIB ON  CACHE BOOL "Build libdeflate static library")
	set(LIBDEFLATE_BUILD_SHARED_LIB OFF CACHE BOOL "Build libdeflate shared library")
	set(LIBDEFLATE_BUILD_GZIP       OFF CACHE BOOL "Build libdeflate-gzip program")
	set(LIBDEFLATE_BUILD_TESTS      OFF CACHE BOOL "Build libdeflate test programs")
	set(LIBDEFLATE_USE_SHARED_LIB   OFF CACHE BOOL "Use shared libdeflate")
	set(LIBDEFLATE_INSTALL          OFF CACHE BOOL "Install libdeflate")

	# Set options for mbedtls:
	set(ENABLE_PROGRAMS OFF CACHE BOOL "Build mbed TLS programs.")
	set(ENABLE_TESTING OFF CACHE BOOL "Build mbed TLS tests.")
	set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "Compiler warnings treated as errors")
	set(MBEDTLS_USER_CONFIG_FILE "${PROJECT_SOURCE_DIR}/CMake/mbedtls_user_config.h" CACHE FILEPATH "Mbed TLS user config file")
	if (UNIX)
		set(LINK_WITH_PTHREAD ON CACHE BOOL "Explicitly link mbedTLS against pthread when MBEDTLS_THREADING_PTHREAD is enabled" FORCE)
	endif()

	# Add expat from upstream layout (lib/expat/expat/CMakeLists.txt):
	if (NOT EXISTS "${PROJECT_SOURCE_DIR}/lib/expat/expat/CMakeLists.txt")
		message(FATAL_ERROR "expat is missing in folder lib/expat/expat. Have you initialized and updated the submodules / downloaded the extra libraries?")
	endif()
	add_subdirectory("lib/expat/expat" EXCLUDE_FROM_ALL)

	# Enumerate remaining submodule libraries
	# SQLiteCpp provides the bundled sqlite3 target that lib/sqlite (lsqlite3) links against:
	set(DEPENDENCIES fmt jsoncpp libdeflate libevent lua luaexpat mbedtls SQLiteCpp sqlite tolua++)
	foreach(DEPENDENCY ${DEPENDENCIES})
		# Check that the libraries are present:
		if (NOT EXISTS "${PROJECT_SOURCE_DIR}/lib/${DEPENDENCY}/CMakeLists.txt")
			message(FATAL_ERROR "${DEPENDENCY} is missing in folder lib/${DEPENDENCY}. Have you initialized and updated the submodules / downloaded the extra libraries?")
		endif()

		# Include all the libraries
		# We use EXCLUDE_FROM_ALL so that only the explicit dependencies are compiled
		# (mbedTLS also has test and example programs in their CMakeLists.txt, we don't want those):
		add_subdirectory("lib/${DEPENDENCY}" EXCLUDE_FROM_ALL)
	endforeach()

	# Upstream libdeflate names the static target libdeflate_static; alias it for existing targets:
	if (TARGET libdeflate_static AND NOT TARGET libdeflate)
		add_library(libdeflate ALIAS libdeflate_static)
	endif()

	# Upstream SQLiteCpp's bundled sqlite3 needs threads and dlopen on POSIX:
	if (TARGET sqlite3 AND NOT WIN32)
		find_package(Threads REQUIRED)
		target_link_libraries(sqlite3 PUBLIC Threads::Threads ${CMAKE_DL_LIBS})
	endif()

	# On Windows, wire up the std::mutex-based MBEDTLS_THREADING_ALT backend for all
	# executables linking mbedcrypto/mbedx509/mbedtls so TLS 1.3 and PSA crypto are
	# thread-safe before any mbedTLS API (including RSA/DRBG/PSA init) runs:
	if (WIN32 AND TARGET mbedcrypto)
		target_include_directories(mbedcrypto PUBLIC "${PROJECT_SOURCE_DIR}/CMake")
		add_library(mbedtls_threading_alt OBJECT EXCLUDE_FROM_ALL
			"${PROJECT_SOURCE_DIR}/src/mbedTLS++/MbedTlsThreading.cpp"
		)
		set_target_properties(mbedtls_threading_alt PROPERTIES FOLDER Libraries)
		target_include_directories(mbedtls_threading_alt PRIVATE
			"${PROJECT_SOURCE_DIR}/lib/mbedtls/include"
			"${PROJECT_SOURCE_DIR}/CMake"
		)
		target_compile_definitions(mbedtls_threading_alt PRIVATE
			MBEDTLS_USER_CONFIG_FILE="${PROJECT_SOURCE_DIR}/CMake/mbedtls_user_config.h"
		)
		target_sources(mbedcrypto INTERFACE
			$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:$<TARGET_OBJECTS:mbedtls_threading_alt>>
		)
	endif()

	if (WIN32)
		add_subdirectory(lib/luaproxy)
	endif()
endfunction()

function(link_dependencies TARGET)
	# Add required includes:
	target_include_directories(
		${TARGET} SYSTEM PRIVATE
		lib/mbedtls/include
		lib/TCLAP/include
		lib # TODO fix files including zlib/x instead of x
	)

	# Link dependencies as private:
	target_link_libraries(
		${TARGET} PRIVATE
		event_core
		event_extra
		fmt::fmt
		jsoncpp_static
		libdeflate
		lsqlite
		lualib
		luaexpat
		mbedtls
		SQLiteCpp
		tolualib
	)

	# Link process information, multimedia (for sleep resolution) libraries:
	if (WIN32)
		target_link_libraries(${TARGET} PRIVATE Psapi.lib Winmm.lib)
	endif()

	# Special case handling for libevent pthreads:
	if(NOT WIN32)
		target_link_libraries(${TARGET} PRIVATE event_pthreads)
	endif()

	# Prettify jsoncpp_static name in VS solution explorer:
	set_property(TARGET jsoncpp_static PROPERTY PROJECT_LABEL "jsoncpp")
	if(${CMAKE_SYSTEM_NAME} MATCHES FreeBSD)
		target_link_libraries(${TARGET} PRIVATE kvm)
	endif()
endfunction()
