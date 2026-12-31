include(FetchContent)

# Catch2 v3.16.1, pinned by full commit SHA and archive hash.
FetchContent_Declare(Catch2
  URL https://github.com/catchorg/Catch2/archive/08092139210881f01a34e60c5f2fd6afa0ea4024.tar.gz
  URL_HASH SHA256=c66daf9f31712f673ebdffb074c90b5d7e61ea50adc6a1d2db95e798af027940
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  SYSTEM)
FetchContent_MakeAvailable(Catch2)
list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
include(Catch)

add_executable(ringway_tests
  test_ring.cpp
  test_ring_threads.cpp
  test_shm.cpp)
target_link_libraries(ringway_tests PRIVATE
  ringway_core ringway_warnings Threads::Threads Catch2::Catch2WithMain)
catch_discover_tests(ringway_tests)

# The program itself, run as separate processes.
find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
add_test(NAME cli.python COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/test_cli.py -v)
set_tests_properties(cli.python PROPERTIES ENVIRONMENT "RINGWAY_CLI=$<TARGET_FILE:ringway>" TIMEOUT 120)
