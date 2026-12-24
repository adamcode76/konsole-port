# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.21)
project(KonsoleConPtyRegression LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "The ConPTY regression suite requires Windows")
endif()
set(KONSOLE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../konsole" CACHE PATH "Konsole source root")
set(PTY "${KONSOLE_SOURCE_DIR}/src/ptyqt")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt6 6.6 REQUIRED COMPONENTS Core Test)

add_executable(conpty_fixture fixture.cpp)
if(MINGW)
    target_link_options(conpty_fixture PRIVATE -municode)
endif()
add_executable(konsole_conpty_clear "${PTY}/conptyclear.cpp")

add_executable(conpty_tests
    ConPtyTest.cpp
    "${PTY}/iptyprocess.cpp"
    "${PTY}/conptyprocess.cpp"
)
set_target_properties(conpty_tests PROPERTIES AUTOMOC ON)
target_compile_definitions(conpty_tests PRIVATE QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII QT_NO_KEYWORDS NOMINMAX)
target_include_directories(conpty_tests PRIVATE "${PTY}")
target_link_libraries(conpty_tests PRIVATE Qt6::Core Qt6::Test)
add_dependencies(conpty_tests conpty_fixture konsole_conpty_clear)
if(DEFINED CONPTY_REDIST)
    foreach(binary conpty.dll OpenConsole.exe)
        configure_file("${CONPTY_REDIST}/${binary}" "${CMAKE_CURRENT_BINARY_DIR}/${binary}" COPYONLY)
    endforeach()
    target_compile_definitions(conpty_tests PRIVATE EXPECT_OPENCONSOLE=1)
endif()
enable_testing()
add_test(NAME conpty_transport COMMAND conpty_tests)
set_tests_properties(conpty_transport PROPERTIES TIMEOUT 120)
