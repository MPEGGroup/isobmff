cmake_minimum_required(VERSION 3.16)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(TESTDATA_PATH "${PROJECT_SOURCE_DIR}/TestData")
configure_file(testdataPath.h.in testdataPath.h @ONLY)

project(Tests LANGUAGES CXX)

include_directories(.)
include_directories(../IsoLib/libisomediafile/src)
include_directories(
  # Linux
  $<$<PLATFORM_ID:Linux>:${CMAKE_CURRENT_LIST_DIR}/../IsoLib/libisomediafile/linux>
  # Windows
  $<$<PLATFORM_ID:Windows>:${CMAKE_CURRENT_LIST_DIR}/../IsoLib/libisomediafile/w32>
  # Mac
  $<$<PLATFORM_ID:Darwin>:${CMAKE_CURRENT_LIST_DIR}/../IsoLib/libisomediafile/macosx>
)

file(GLOB TEST_FILES "*.cpp" )

include_directories(${CMAKE_CURRENT_BINARY_DIR})

add_executable(
  unit_tests
  ${TEST_FILES}
)

target_link_libraries(unit_tests LINK_PUBLIC libisomediafile)

add_test(NAME unit_tests COMMAND unit_tests)
