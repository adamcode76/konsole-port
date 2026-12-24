include(ECMAddTests)

ecm_add_test(
    KeyboardTranslatorTest.cpp
    LINK_LIBRARIES keyboardtranslator Qt::Test
)

if(NOT ${CMAKE_SYSTEM_NAME} MATCHES "Darwin" AND NOT WIN32)
    ecm_add_test(
        PartTest.cpp
        LINK_LIBRARIES konsoleprivate KF6::Parts KF6::Pty Qt::Test
    )
endif()

ecm_add_test(
    BookMarkTest.cpp
    LINK_LIBRARIES KF6::Bookmarks Qt::Test
)

ecm_add_tests(
    CharacterColorTest.cpp
    CharacterTest.cpp
    CharacterWidthTest.cpp
    LINK_LIBRARIES konsolecharacters Qt::Test
)

ecm_add_tests(
    HistoryTest.cpp
    HotSpotFilterTest.cpp
    ScreenTest.cpp
    SessionTest.cpp
    ShellCommandTest.cpp
    TerminalTest.cpp
    LINK_LIBRARIES konsoleprivate Qt::Test
)

ecm_add_test(
    ProcessInfoTest.cpp
    LINK_LIBRARIES konsoleprivate KF6::CoreAddons Qt::Test
)

ecm_add_test(
    ProfileTest.cpp
    LINK_LIBRARIES konsoleprivate KF6::ConfigGui KF6::I18n Qt::Test
)

ecm_add_test(
    TerminalCharacterDecoderTest.cpp
    LINK_LIBRARIES konsoledecoders konsolecharacters konsolecolorscheme Qt::Test
)

ecm_add_test(
    Vt102EmulationTest.cpp
    LINK_LIBRARIES konsoleprivate Qt::Multimedia Qt::Test
)

ecm_add_test(
    ContainerDetectorParsingTest.cpp
    LINK_LIBRARIES konsolecontainers Qt::Test
)

ecm_add_test(
    ContainerRegistryTest.cpp
    LINK_LIBRARIES konsolecontainers Qt::Test
)
target_include_directories(ContainerRegistryTest PRIVATE ${CMAKE_BINARY_DIR}/src)

if(WIN32)
    # These two tests link the container library directly, not via the
    # konsoleprivate DLL. Its public classes must not be imported here.
    target_compile_definitions(ContainerRegistryTest PRIVATE KONSOLEPRIVATE_STATIC_DEFINE)
    target_compile_definitions(ContainerDetectorParsingTest PRIVATE KONSOLEPRIVATE_STATIC_DEFINE)
    ecm_add_test(
        PtyTest.cpp
        LINK_LIBRARIES konsoleprivate Qt::Test
    )
else()
    ecm_add_test(
        PtyTest.cpp
        LINK_LIBRARIES konsoleprivate KF6::Pty Qt::Test
    )
endif()

ecm_add_test(
    TerminalInterfaceTest.cpp
    LINK_LIBRARIES konsoleprivate KF6::Parts Qt::Test
)
if (CMAKE_SYSTEM_NAME MATCHES "OpenBSD")
    target_link_libraries(TerminalInterfaceTest kvm)
endif()

ecm_add_test(
    ViewManagerTest.cpp
    LINK_LIBRARIES konsoleapp konsoleprivate Qt::Test
)

ecm_add_test(
    TerminalDisplayAccessibleTest.cpp
    LINK_LIBRARIES konsoleprivate konsolecolorscheme Qt::Test
)

if(WIN32)
    ecm_add_test(
        WindowsShellTest.cpp
        LINK_LIBRARIES Qt::Core Qt::Test
    )
    target_include_directories(WindowsShellTest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)

    # Windows doesn't use XDG_* to determine the KDE config/data location.
    # Enable Qt's separate test paths before any test opens a shared config.
    get_property(konsole_test_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
    add_library(konsole_test_paths OBJECT WindowsTestPaths.cpp)
    target_link_libraries(konsole_test_paths PRIVATE Qt::Core)
    foreach(test_target IN LISTS konsole_test_targets)
        get_target_property(target_type "${test_target}" TYPE)
        if(target_type STREQUAL "EXECUTABLE")
            target_sources("${test_target}" PRIVATE $<TARGET_OBJECTS:konsole_test_paths>)
        endif()
    endforeach()

    add_executable(KonsoleProcessTestChild WindowsProcessTestChild.cpp)
    ecm_mark_nongui_executable(KonsoleProcessTestChild)
    ecm_mark_as_test(KonsoleProcessTestChild)
    add_dependencies(ProcessInfoTest KonsoleProcessTestChild)
    target_compile_definitions(ProcessInfoTest PRIVATE PROCESS_TEST_CHILD="$<TARGET_FILE:KonsoleProcessTestChild>")
    add_dependencies(TerminalInterfaceTest konsolepart)
    target_compile_definitions(TerminalInterfaceTest PRIVATE TEST_KONSOLEPART="$<TARGET_FILE:konsolepart>")
endif()
