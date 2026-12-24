# SPDX-FileCopyrightText: 2026 Konsole for Windows contributors
# SPDX-License-Identifier: GPL-2.0-or-later
cmake_minimum_required(VERSION 3.21)
project(KonsoleWindowsProcessChecks LANGUAGES CXX)
if(NOT WIN32)
    message(FATAL_ERROR "These regression tests require Windows.")
endif()

set(KONSOLE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../konsole" CACHE PATH "Path to the ported Konsole source tree")
set(src "${KONSOLE_ROOT}/src")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
find_package(ECM REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
include(ECMQtDeclareLoggingCategory)
include(GenerateExportHeader)
find_package(Qt6 6.6 CONFIG REQUIRED COMPONENTS Core Gui Network Test)
find_package(KF6Config 6.12 CONFIG REQUIRED)
find_package(KF6CoreAddons 6.12 CONFIG REQUIRED)
find_package(KF6I18n 6.12 CONFIG REQUIRED)

# Build the real implementation and the same generated KDE settings and
# logging class as the main target, independently of widgets and plugins.
configure_file("${src}/config-konsole.h.cmake" config-konsole.h)
add_library(konsoleprivate STATIC
    "${src}/ProcessInfo.cpp"
    "${src}/WindowsProcessInfo.cpp"
    "${src}/ShellCommand.cpp"
    "${src}/SSHProcessInfo.cpp"
    "${src}/history/HistoryFile.cpp"
)
generate_export_header(konsoleprivate)
kconfig_add_kcfg_files(konsoleprivate "${src}/settings/KonsoleSettings.kcfgc")
ecm_qt_declare_logging_category(konsoleprivate
    HEADER konsoledebug.h
    IDENTIFIER KonsoleDebug
    CATEGORY_NAME org.kde.konsole.windowsprocesstests
)
target_compile_definitions(konsoleprivate PUBLIC KONSOLEPRIVATE_STATIC_DEFINE QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII)
target_include_directories(konsoleprivate PUBLIC "${src}" "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(konsoleprivate
    PUBLIC Qt6::Core Qt6::Gui Qt6::Network KF6::ConfigCore KF6::ConfigGui KF6::CoreAddons KF6::I18n advapi32 shell32
)
if(MINGW)
    target_compile_options(konsoleprivate PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(windows-process-checks windows-process-checks.cpp)
target_link_libraries(windows-process-checks PRIVATE konsoleprivate Qt6::Test)
enable_testing()
add_test(NAME windows-process-checks COMMAND windows-process-checks)
set_tests_properties(windows-process-checks PROPERTIES TIMEOUT 90)
