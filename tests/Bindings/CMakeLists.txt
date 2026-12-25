
# Unit test suite for Cuberite's ToLua++ code generation and generated bindings invariants.

find_package(Threads REQUIRED)

set(GENERATED_BINDINGS_CPP "${CMAKE_CURRENT_BINARY_DIR}/TestBindings.cpp")
set(GENERATED_BINDINGS_H   "${CMAKE_CURRENT_BINARY_DIR}/TestBindings.h")

set(TEST_BINDINGS_DEPS
	"${CMAKE_CURRENT_SOURCE_DIR}/GenerateTestBindings.lua"
	"${CMAKE_CURRENT_SOURCE_DIR}/TestBindingsHook.lua"
	"${CMAKE_CURRENT_SOURCE_DIR}/TestBindings.pkg"
	"${CMAKE_CURRENT_SOURCE_DIR}/TestHierarchy.h"
	"${PROJECT_SOURCE_DIR}/src/Bindings/BindingsProcessor.lua"
	"${PROJECT_SOURCE_DIR}/src/Vector3.h"
	"${PROJECT_SOURCE_DIR}/src/StringUtils.h"
	"${PROJECT_SOURCE_DIR}/src/Defines.h"
	"${PROJECT_SOURCE_DIR}/src/ChatColor.h"
	"${PROJECT_SOURCE_DIR}/src/Color.h"
	"${PROJECT_SOURCE_DIR}/src/UUID.h"
	"${PROJECT_SOURCE_DIR}/src/Cuboid.h"
	"${PROJECT_SOURCE_DIR}/src/BoundingBox.h"
	"${PROJECT_SOURCE_DIR}/src/Enchantments.h"
	"${PROJECT_SOURCE_DIR}/src/CompositeChat.h"
	"${PROJECT_SOURCE_DIR}/src/IniFile.h"
)

# Generate Layer A live bindings at build time using Cuberite's exact lua + tolua++ + BindingsProcessor.lua:
add_custom_command(
	OUTPUT "${GENERATED_BINDINGS_CPP}" "${GENERATED_BINDINGS_H}"
	COMMAND lua
		"${CMAKE_CURRENT_SOURCE_DIR}/GenerateTestBindings.lua"
		"${PROJECT_SOURCE_DIR}"
		"${CMAKE_CURRENT_SOURCE_DIR}/TestBindings.pkg"
		"${GENERATED_BINDINGS_CPP}"
		"${GENERATED_BINDINGS_H}"
		"${CMAKE_CURRENT_SOURCE_DIR}/TestBindingsHook.lua"
	WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/src"
	DEPENDS lua ${TEST_BINDINGS_DEPS}
	COMMENT "Generating standalone ToLua++ test bindings"
)

# Generated tolua++ C++ uses old-style casts and missing prototypes (match top-level Bindings.cpp settings):
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
	set_source_files_properties("${GENERATED_BINDINGS_CPP}" PROPERTIES COMPILE_OPTIONS -Wno-everything)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	set_source_files_properties("${GENERATED_BINDINGS_CPP}" PROPERTIES COMPILE_OPTIONS -w)
elseif(MSVC)
	set_source_files_properties("${GENERATED_BINDINGS_CPP}" PROPERTIES COMPILE_OPTIONS /W0)
endif()

set(SHARED_SRCS
	"${PROJECT_SOURCE_DIR}/src/BoundingBox.cpp"
	"${PROJECT_SOURCE_DIR}/src/ChatColor.cpp"
	"${PROJECT_SOURCE_DIR}/src/Color.cpp"
	"${PROJECT_SOURCE_DIR}/src/CompositeChat.cpp"
	"${PROJECT_SOURCE_DIR}/src/Cuboid.cpp"
	"${PROJECT_SOURCE_DIR}/src/Defines.cpp"
	"${PROJECT_SOURCE_DIR}/src/Enchantments.cpp"
	"${PROJECT_SOURCE_DIR}/src/FastRandom.cpp"
	"${PROJECT_SOURCE_DIR}/src/IniFile.cpp"
	"${PROJECT_SOURCE_DIR}/src/JsonUtils.cpp"
	"${PROJECT_SOURCE_DIR}/src/Noise/Noise.cpp"
	"${PROJECT_SOURCE_DIR}/src/OSSupport/CriticalSection.cpp"
	"${PROJECT_SOURCE_DIR}/src/OSSupport/File.cpp"
	"${PROJECT_SOURCE_DIR}/src/StringUtils.cpp"
	"${PROJECT_SOURCE_DIR}/src/UUID.cpp"
	"${PROJECT_SOURCE_DIR}/src/WorldStorage/FastNBT.cpp"
)

set(TEST_SRCS
	ToLuaBindingsTest.cpp
	TestHierarchy.h
	../TestHelpers.h
	"${GENERATED_BINDINGS_CPP}"
	"${GENERATED_BINDINGS_H}"
)

add_executable(ToLuaBindingsTest ${TEST_SRCS} ${SHARED_SRCS})

target_include_directories(ToLuaBindingsTest PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}"
	"${CMAKE_CURRENT_BINARY_DIR}"
	"${PROJECT_SOURCE_DIR}/src"
	"${PROJECT_SOURCE_DIR}/src/Bindings"
)

target_include_directories(ToLuaBindingsTest SYSTEM PRIVATE
	"${PROJECT_SOURCE_DIR}/lib"
	"${PROJECT_SOURCE_DIR}/lib/jsoncpp/include"
	"${PROJECT_SOURCE_DIR}/lib/mbedtls/include"
)

target_compile_definitions(ToLuaBindingsTest PRIVATE
	CUBERITE_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

target_link_libraries(ToLuaBindingsTest PRIVATE
	tolualib
	lualib
	fmt::fmt
	jsoncpp_static
	mbedcrypto
	Threads::Threads
)

if(WIN32)
	target_link_libraries(ToLuaBindingsTest PRIVATE ws2_32)
	add_custom_command(
		TARGET ToLuaBindingsTest POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
			"$<TARGET_FILE:lualib>"
			"$<TARGET_FILE_DIR:ToLuaBindingsTest>"
	)
endif()

# Ensure Cuberite's full src/Bindings/Bindings.cpp is generated before running Layer B checks.
# Top-level CMakeLists.txt calls enable_bindings_generation() after add_subdirectory(tests),
# so defer attaching the target dependency until the end of top-level directory processing.
function(_tolua_bindings_test_attach_generate_bindings)
	if(TARGET GenerateBindings)
		add_dependencies(ToLuaBindingsTest GenerateBindings)
	endif()
endfunction()

if(TARGET GenerateBindings)
	add_dependencies(ToLuaBindingsTest GenerateBindings)
elseif(CMAKE_VERSION VERSION_GREATER_EQUAL 3.19)
	cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL _tolua_bindings_test_attach_generate_bindings)
endif()

add_test(NAME ToLuaBindings-test COMMAND ToLuaBindingsTest)

set_target_properties(
	ToLuaBindingsTest
	PROPERTIES FOLDER Tests
)
