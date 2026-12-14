cmake_minimum_required(VERSION 3.21)
project(ObsbotClient VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(OBSBOT_WITH_SDK "Build the real camera backend against the vendor SDK" ON)
option(OBSBOT_BUILD_TESTS "Build the unit tests" ON)
option(OBSBOT_COVERAGE "Instrument core and UI code for coverage (gcov)" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Multimedia Network)

if(OBSBOT_COVERAGE)
    include(${PROJECT_SOURCE_DIR}/cmake/Coverage.cmake)
endif()

# ---- Core: camera model, worker, client. No SDK, no widgets. ---------------
add_library(obsbot_core STATIC
    src/core/CameraTypes.h src/core/CameraTypes.cpp
    src/core/ICameraBackend.h
    src/core/Command.h
    src/core/FakeBackend.h src/core/FakeBackend.cpp
    src/core/Coalescer.h src/core/Coalescer.cpp
    src/core/CameraController.h src/core/CameraController.cpp
    src/core/CameraClient.h src/core/CameraClient.cpp
    src/core/PresetStore.h src/core/PresetStore.cpp
    src/core/DeviceEventRelay.h
    src/core/UsbIdentity.h src/core/UsbIdentity.cpp
    src/core/Controls.h src/core/Controls.cpp
    src/core/V4l2Controls.h src/core/V4l2Controls.cpp
)
target_include_directories(obsbot_core PUBLIC src/core)
target_link_libraries(obsbot_core PUBLIC Qt6::Core)

# ---- UI: widgets, theme, preview. ------------------------------------------
add_library(obsbot_ui STATIC
    src/ui/Theme.h src/ui/Theme.cpp
    src/ui/SegmentedControl.h src/ui/SegmentedControl.cpp
    src/ui/AimPad.h src/ui/AimPad.cpp
    src/ui/PreviewSource.h src/ui/PreviewSource.cpp
    src/ui/FakePreviewSource.h src/ui/FakePreviewSource.cpp
    src/ui/PreviewWidget.h src/ui/PreviewWidget.cpp
    src/ui/Panels.h src/ui/Panels.cpp
    src/ui/Jog.h src/ui/Jog.cpp
    src/ui/SettingControls.h src/ui/SettingControls.cpp
    src/ui/SettingsPanel.h src/ui/SettingsPanel.cpp
    src/ui/MainWindow.h src/ui/MainWindow.cpp
    resources/resources.qrc
)
target_include_directories(obsbot_ui PUBLIC src/ui)
target_link_libraries(obsbot_ui PUBLIC obsbot_core Qt6::Widgets Qt6::Multimedia)

if(OBSBOT_COVERAGE)
    obsbot_enable_coverage(obsbot_core)
    obsbot_enable_coverage(obsbot_ui)
endif()

# ---- SDK backend -------------------------------------------------------------
if(OBSBOT_WITH_SDK)
    # The SDK is not part of this repository. Looked for in ./sdk first, then
    # beside the checkout (../obsbot-linux/sdk).
    if(EXISTS "${PROJECT_SOURCE_DIR}/sdk/include/dev/devs.hpp")
        set(_obsbot_sdk_default "${PROJECT_SOURCE_DIR}/sdk")
    else()
        set(_obsbot_sdk_default "${PROJECT_SOURCE_DIR}/../obsbot-linux/sdk")
    endif()
    set(OBSBOT_SDK_DIR "${_obsbot_sdk_default}" CACHE PATH
        "OBSBOT SDK folder (contains include/ and linux/<arch>-release/)")
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        set(OBSBOT_SDK_LIBDIR "${OBSBOT_SDK_DIR}/linux/arm64-release")
    else()
        set(OBSBOT_SDK_LIBDIR "${OBSBOT_SDK_DIR}/linux/x86_64-release")
    endif()
    if(NOT EXISTS "${OBSBOT_SDK_DIR}/include/dev/devs.hpp")
        message(FATAL_ERROR "OBSBOT SDK not found at ${OBSBOT_SDK_DIR}. "
                            "Pass -DOBSBOT_SDK_DIR=... or -DOBSBOT_WITH_SDK=OFF.")
    endif()
    find_library(OBSBOT_SDK_LIB NAMES dev PATHS "${OBSBOT_SDK_LIBDIR}" NO_DEFAULT_PATH REQUIRED)

    # Status mapping only reads SDK structs, so it needs the headers but not libdev.
    add_library(obsbot_sdkmap STATIC src/sdk/SdkStatusMapping.h src/sdk/SdkStatusMapping.cpp src/sdk/SdkCalls.h)
    target_include_directories(obsbot_sdkmap PUBLIC src/sdk "${OBSBOT_SDK_DIR}/include")
    target_link_libraries(obsbot_sdkmap PUBLIC obsbot_core)

    add_library(obsbot_sdk STATIC src/sdk/SdkBackend.h src/sdk/SdkBackend.cpp)
    target_link_libraries(obsbot_sdk PUBLIC obsbot_sdkmap "${OBSBOT_SDK_LIB}")
    target_compile_definitions(obsbot_sdk PUBLIC OBSBOT_HAVE_SDK=1)
    if(OBSBOT_COVERAGE)
        obsbot_enable_coverage(obsbot_sdkmap)
        obsbot_enable_coverage(obsbot_sdk)
    endif()
endif()

# ---- Application ----------------------------------------------------------
# Everything main() does that can be tested lives in obsbot_app.
add_library(obsbot_app STATIC src/app/AppSupport.h src/app/AppSupport.cpp)
target_include_directories(obsbot_app PUBLIC src/app)
target_link_libraries(obsbot_app PUBLIC obsbot_ui Qt6::Network)
if(OBSBOT_COVERAGE)
    obsbot_enable_coverage(obsbot_app)
endif()

add_executable(obsbot-client src/app/main.cpp)
target_link_libraries(obsbot-client PRIVATE obsbot_app)
target_compile_definitions(obsbot-client PRIVATE PROJECT_VERSION_STRING="${PROJECT_VERSION}")
include(GNUInstallDirs)
if(OBSBOT_WITH_SDK)
    target_link_libraries(obsbot-client PRIVATE obsbot_sdk)
    # Built: run against the SDK in place. Installed: libdev is installed next
    # to the app's lib directory, so the install does not depend on this tree.
    set_target_properties(obsbot-client PROPERTIES
        BUILD_RPATH "${OBSBOT_SDK_LIBDIR}" INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}/obsbot-client")
    file(GLOB OBSBOT_SDK_SHARED "${OBSBOT_SDK_LIBDIR}/libdev.so*")
    install(FILES ${OBSBOT_SDK_SHARED} DESTINATION ${CMAKE_INSTALL_LIBDIR}/obsbot-client)
endif()
if(OBSBOT_COVERAGE)
    obsbot_enable_coverage(obsbot-client)
endif()

install(TARGETS obsbot-client DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES resources/obsbot-client.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)

# ---- Tests -------------------------------------------------------------------
if(OBSBOT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
