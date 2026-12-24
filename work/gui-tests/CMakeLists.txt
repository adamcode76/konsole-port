# SPDX-License-Identifier: GPL-2.0-or-later
# Add after Konsole's src directory. This target is deliberately not installed.
if(NOT WIN32)
    return()
endif()

find_package(Qt6 REQUIRED COMPONENTS Test Widgets)
find_package(KF6 REQUIRED COMPONENTS ColorScheme GuiAddons IconThemes Config ConfigWidgets WidgetsAddons XmlGui I18n CoreAddons)
include(ECMMarkNonGuiExecutable)

get_target_property(konsole_source konsoleprivate SOURCE_DIR)
get_target_property(konsole_binary konsoleprivate BINARY_DIR)
add_executable(KonsoleWindowsGuiTest EXCLUDE_FROM_ALL
    KonsoleWindowsGuiTest.cpp
    "${konsole_source}/WindowsAppearance.cpp"
)
ecm_mark_nongui_executable(KonsoleWindowsGuiTest)
if(MINGW)
    target_sources(KonsoleWindowsGuiTest PRIVATE "${konsole_source}/windows/utf8.rc")
endif()
target_include_directories(KonsoleWindowsGuiTest PRIVATE "${konsole_source}" "${konsole_binary}")
target_link_libraries(KonsoleWindowsGuiTest PRIVATE
    konsoleapp konsoleprivate Qt6::Test Qt6::Widgets
    KF6::ColorScheme KF6::GuiAddons KF6::ConfigCore KF6::CoreAddons
    KF6::IconThemes KF6::ConfigWidgets KF6::WidgetsAddons KF6::XmlGui KF6::I18n dwmapi
)
