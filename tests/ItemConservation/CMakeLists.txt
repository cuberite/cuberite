find_package(Threads REQUIRED)
include_directories(${PROJECT_SOURCE_DIR}/src/)

add_executable(ItemConservationTest-exe
	ItemConservationTest.cpp
	${PROJECT_SOURCE_DIR}/src/ItemLedger.cpp
	${PROJECT_SOURCE_DIR}/src/StringUtils.cpp
)
target_compile_definitions(ItemConservationTest-exe PRIVATE CUBERITE_ENABLE_ITEM_LEDGER=1)
target_link_libraries(ItemConservationTest-exe fmt::fmt Threads::Threads)
if (WIN32)
	target_link_libraries(ItemConservationTest-exe ws2_32)
endif()
add_test(NAME ItemConservationTest-test COMMAND ItemConservationTest-exe)

set_target_properties(
	ItemConservationTest-exe
	PROPERTIES FOLDER Tests/ItemConservation
)
