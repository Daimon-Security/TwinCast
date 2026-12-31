cmake_minimum_required(VERSION 3.22)
project(TwinCastDesktopQt VERSION 4.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Quick QuickControls2 Network WebSockets)

set(QT_SOURCES
    src/main.cpp
    src/EngineClient.cpp
    src/EngineClient.h
    ${CMAKE_CURRENT_SOURCE_DIR}/../assets/icons/resources.qrc
)

if(WIN32)
    list(APPEND QT_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../assets/windows/twincast.rc)
    qt_add_executable(twincast-desktop WIN32 ${QT_SOURCES})
elseif(APPLE)
    set(MACOSX_BUNDLE_ICON_FILE twincast.icns)
    set(APP_ICON_MACOSX ${CMAKE_CURRENT_SOURCE_DIR}/../assets/icons/twincast.icns)
    set_source_files_properties(${APP_ICON_MACOSX} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    qt_add_executable(twincast-desktop MACOSX_BUNDLE ${QT_SOURCES} ${APP_ICON_MACOSX})
    set_target_properties(twincast-desktop PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "TwinCast Radio Suite Pro"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.twincast.radiosuitepro"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "4.2.0"
    )
else()
    qt_add_executable(twincast-desktop ${QT_SOURCES})
endif()

qt_add_qml_module(twincast-desktop
    URI TwinCast.Console
    VERSION 1.0
    QML_FILES
        qml/Main.qml
)

target_link_libraries(twincast-desktop PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Network
    Qt6::WebSockets
)
