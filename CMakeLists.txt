cmake_minimum_required(VERSION 3.20)
project(NetChaos LANGUAGES CXX)

add_library(netchaos_core STATIC
    src/application/Application.cpp
    src/cli/CliParser.cpp
    src/cli/HelpFormatter.cpp
    src/domain/Validation.cpp
)
target_include_directories(netchaos_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

add_executable(netchaos src/main.cpp)
target_link_libraries(netchaos PRIVATE netchaos_core)

set(netchaos_targets netchaos_core netchaos)
include(CTest)
if(BUILD_TESTING)
    include(FetchContent)
    FetchContent_Declare(Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.16.1
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(Catch2)

    add_executable(netchaos_unit_tests
        tests/unit/ApplicationTests.cpp
        tests/unit/CliParserTests.cpp
        tests/unit/ValidationTests.cpp
    )
    target_link_libraries(netchaos_unit_tests PRIVATE netchaos_core Catch2::Catch2WithMain)
    list(APPEND netchaos_targets netchaos_unit_tests)

    list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
    include(Catch)
    catch_discover_tests(netchaos_unit_tests)

    add_test(NAME netchaos.cli
        COMMAND "${CMAKE_COMMAND}" "-DNETCHAOS=$<TARGET_FILE:netchaos>"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/CheckCli.cmake"
    )
endif()

foreach(target IN LISTS netchaos_targets)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED YES
        CXX_EXTENSIONS NO
    )
    if(CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()