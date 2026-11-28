# SPDX-License-Identifier: GPL-3.0-only
#
# The Qt Quick mirroring window. Skipped, not failed, when Qt is absent so a
# headless build of Core and its tools keeps working.

find_package(Qt6 6.6 QUIET COMPONENTS Gui Qml Quick QuickControls2)
find_package(Vulkan QUIET)
if(NOT Qt6_FOUND OR NOT Vulkan_FOUND)
    message(STATUS "LinuxApp: Qt 6.6+ or Vulkan not found; skipping the window")
    return()
endif()

include(GNUInstallDirs)
qt_standard_project_setup()

qt_add_executable(iPhoneMirror.LinuxApp
    main.cpp
    CaptureController.cpp
    CaptureController.h
    InputController.cpp
    InputController.h
    MirrorItem.cpp
    MirrorItem.h
    VulkanFrame.cpp
    VulkanFrame.h
    WirelessMedia.cpp
    WirelessMedia.h)
qt_add_resources(iPhoneMirror.LinuxApp "ui" PREFIX "/ui" FILES Main.qml)
set_target_properties(iPhoneMirror.LinuxApp PROPERTIES
    OUTPUT_NAME iphonemirror
    AUTOMOC ON
    INSTALL_RPATH "$ORIGIN/../lib")
set(IPHONEMIRROR_BRIDGE_DIR "${PROJECT_SOURCE_DIR}/tools/bridge")
set(IPHONEMIRROR_WIRELESS_DIR "${PROJECT_SOURCE_DIR}/tools/linux_wireless")
target_compile_definitions(iPhoneMirror.LinuxApp PRIVATE
    IPHONEMIRROR_BRIDGE_SOURCE="${IPHONEMIRROR_BRIDGE_DIR}/usb_touch_bridge.py"
    IPHONEMIRROR_WIRELESS_SOURCE="${IPHONEMIRROR_WIRELESS_DIR}/wireless_bridge.py")
target_link_libraries(iPhoneMirror.LinuxApp PRIVATE
    iPhoneMirror.CompileOptions
    iPhoneMirror.Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Vulkan::Vulkan)

set(IPHONEMIRROR_APP_BINARY "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}/iphonemirror")
set(IPHONEMIRROR_APP_ICON "${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/pixmaps/iphonemirror.png")
configure_file(iphonemirror.desktop.in
    "${CMAKE_CURRENT_BINARY_DIR}/iphonemirror.desktop" @ONLY)

install(TARGETS iPhoneMirror.LinuxApp RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/iphonemirror.desktop"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES "${PROJECT_SOURCE_DIR}/src/App/Assets/iPhoneMirror.png"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/pixmaps
    RENAME iphonemirror.png)
install(DIRECTORY "${IPHONEMIRROR_BRIDGE_DIR}/"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/iphonemirror/bridge
    PATTERN "__pycache__" EXCLUDE)

install(FILES "${IPHONEMIRROR_WIRELESS_DIR}/wireless_bridge.py"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/iphonemirror/linux_wireless)

# Controls and notices, run headless against stand-ins for session and picture.
find_package(Qt6 6.6 QUIET COMPONENTS Test)
if(IPHONEMIRROR_BUILD_TESTS AND Qt6Test_FOUND)
    qt_add_executable(iPhoneMirror.LinuxApp.UiTests tests/UiTests.cpp)
    qt_add_resources(iPhoneMirror.LinuxApp.UiTests "ui_under_test" PREFIX "/ui"
        FILES Main.qml)
    set_target_properties(iPhoneMirror.LinuxApp.UiTests PROPERTIES AUTOMOC ON)
    target_link_libraries(iPhoneMirror.LinuxApp.UiTests PRIVATE
        iPhoneMirror.CompileOptions
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::Test)
    add_test(NAME LinuxAppUiTests COMMAND iPhoneMirror.LinuxApp.UiTests)
    set_tests_properties(LinuxAppUiTests PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Fusion")
endif()

# The messages sent to the bridge, checked against a stand-in process.
if(IPHONEMIRROR_BUILD_TESTS AND Qt6Test_FOUND)
    qt_add_executable(iPhoneMirror.LinuxApp.InputTests
        tests/InputTests.cpp InputController.cpp InputController.h)
    set_target_properties(iPhoneMirror.LinuxApp.InputTests PROPERTIES AUTOMOC ON)
    target_include_directories(iPhoneMirror.LinuxApp.InputTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(iPhoneMirror.LinuxApp.InputTests PRIVATE
        IPHONEMIRROR_FAKE_BRIDGE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fake_bridge.py"
        IPHONEMIRROR_BRIDGE_DIR="${IPHONEMIRROR_BRIDGE_DIR}")
    target_link_libraries(iPhoneMirror.LinuxApp.InputTests PRIVATE
        iPhoneMirror.CompileOptions Qt6::Gui Qt6::Test)
    add_test(NAME LinuxAppInputTests COMMAND iPhoneMirror.LinuxApp.InputTests)
    set_tests_properties(LinuxAppInputTests PROPERTIES ENVIRONMENT
        "QT_QPA_PLATFORM=offscreen")
endif()
