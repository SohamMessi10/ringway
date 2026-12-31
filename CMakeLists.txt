cmake_minimum_required(VERSION 3.25)

project(ringway VERSION 0.0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(RINGWAY_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" ON)
option(RINGWAY_BUILD_TESTS "Build the test suite" ON)
set(RINGWAY_SANITIZE "" CACHE STRING "Sanitizers to build with, such as address,undefined or thread")

# Warnings apply to our own targets only, never to fetched dependencies.
add_library(ringway_warnings INTERFACE)
target_compile_options(ringway_warnings INTERFACE
  -Wall -Wextra -Wpedantic
  -Wconversion -Wsign-conversion -Wshadow
  -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual
  -Wnull-dereference -Wdouble-promotion -Wimplicit-fallthrough)
if(RINGWAY_WARNINGS_AS_ERRORS)
  target_compile_options(ringway_warnings INTERFACE -Werror)
endif()

# Sanitizers are global so every translation unit, including Catch2, is
# instrumented consistently.
if(RINGWAY_SANITIZE)
  add_compile_options(-fsanitize=${RINGWAY_SANITIZE} -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=${RINGWAY_SANITIZE})
endif()

find_package(Threads REQUIRED)

add_library(ringway_core src/shm.cpp)
target_include_directories(ringway_core PUBLIC include)
target_link_libraries(ringway_core PRIVATE ringway_warnings)

add_executable(ringway src/main.cpp)
target_link_libraries(ringway PRIVATE ringway_core ringway_warnings Threads::Threads)

if(RINGWAY_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
