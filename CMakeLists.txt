cmake_minimum_required(VERSION 3.20)
project(czip VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CZIP_BUILD_TESTS "Build unit and integration tests" ON)
option(CZIP_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

# Core compression & archiving library (zero external dependencies)
add_library(czip_core STATIC
    src/crc32.cpp
    src/bit_io.cpp
    src/huffman.cpp
    src/lz77.cpp
    src/archiver.cpp
)

target_include_directories(czip_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(MSVC)
    target_compile_options(czip_core PUBLIC /W4 /permissive-)
    if(CZIP_WARNINGS_AS_ERRORS)
        target_compile_options(czip_core PUBLIC /WX)
    endif()
else()
    target_compile_options(czip_core PUBLIC -Wall -Wextra -Wpedantic)
    if(CZIP_WARNINGS_AS_ERRORS)
        target_compile_options(czip_core PUBLIC -Werror)
    endif()
endif()

# Main CLI executable
add_executable(czip src/main.cpp)
target_link_libraries(czip PRIVATE czip_core)

# Unit & integration test suite
if(CZIP_BUILD_TESTS)
    include(CTest)
    set(CZIP_TESTS
        test_bit_io_crc32
        test_huffman
        test_lz77
        test_archiver
    )

    foreach(test_name IN LISTS CZIP_TESTS)
        add_executable(${test_name} tests/${test_name}.cpp)
        target_link_libraries(${test_name} PRIVATE czip_core)
        add_test(NAME ${test_name} COMMAND ${test_name})
    endforeach()
endif()