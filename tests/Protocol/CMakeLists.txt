include_directories(${PROJECT_SOURCE_DIR}/src/)

set (SHARED_SRCS
	${PROJECT_SOURCE_DIR}/src/Registries/BlockStates.cpp
	${PROJECT_SOURCE_DIR}/src/ByteBuffer.cpp
	${PROJECT_SOURCE_DIR}/src/StringUtils.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_13.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_13_1.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Palette_1_14.cpp
	${PROJECT_SOURCE_DIR}/src/Protocol/Palettes/Upgrade.cpp
)

set (SRCS
	ProtocolSoundnessTest.cpp
	../ByteBuffer/Stubs.cpp
)

add_executable(ProtocolSoundness-exe ${SRCS} ${SHARED_SRCS})
target_link_libraries(ProtocolSoundness-exe fmt::fmt)
if (WIN32)
	target_link_libraries(ProtocolSoundness-exe ws2_32)
endif()
add_test(NAME ProtocolSoundness-test COMMAND ProtocolSoundness-exe)

set_target_properties(
	ProtocolSoundness-exe
	PROPERTIES FOLDER Tests
)
