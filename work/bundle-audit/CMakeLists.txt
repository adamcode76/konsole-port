# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.22)
project(KonsoleBundleAudit LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(ECM 6.12 REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})
find_package(Qt6 6.6 CONFIG REQUIRED COMPONENTS Core Gui Widgets Multimedia Network Qml Quick)
find_package(KF6 6.12 REQUIRED COMPONENTS ConfigWidgets IconThemes KIO CoreAddons I18n)
add_executable(audit-probe probe.cpp ../konsole/src/windows/utf8.rc)
target_link_libraries(audit-probe PRIVATE
    Qt6::Widgets Qt6::Network Qt6::Qml Qt6::Multimedia
    KF6::ConfigWidgets KF6::IconThemes KF6::KIOCore KF6::CoreAddons KF6::I18n)
