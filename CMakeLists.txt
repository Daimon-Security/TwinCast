cmake_minimum_required(VERSION 3.22)
project(TwinCastRadioSuitePro VERSION 4.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BUILD_DESKTOP_QT "Build Qt 6/QML Desktop Application" ON)
option(BUILD_TESTS "Build C++ unit and integration tests" ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SNDFILE REQUIRED sndfile)
pkg_check_modules(MPG123 REQUIRED libmpg123)
pkg_check_modules(FFTW3F REQUIRED fftw3f)
pkg_check_modules(SQLITE3 REQUIRED sqlite3)
pkg_check_modules(OPENSSL REQUIRED openssl)
pkg_check_modules(OPUS REQUIRED opus)

pkg_check_modules(SRT srt)
pkg_check_modules(FFMPEG libavformat libavcodec libswresample)

set(ENGINE_CORE_SRCS
    engine/src/audio/decoder.cpp
    engine/src/audio/dsp.cpp
    engine/src/audio/backend.cpp
    engine/src/audio/mixer.cpp
    engine/src/recording/recorder.cpp
    engine/src/db/database.cpp
    engine/src/automation/automation.cpp
    engine/src/gateway/http_ws_server.cpp
    engine/src/plugins/plugin_manager.cpp
    engine/src/links/stream_receiver.cpp
)

add_executable(twincast-engine engine/main.cpp ${ENGINE_CORE_SRCS})

target_include_directories(twincast-engine PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/engine/include
    ${SNDFILE_INCLUDE_DIRS}
    ${MPG123_INCLUDE_DIRS}
    ${FFTW3F_INCLUDE_DIRS}
    ${SQLITE3_INCLUDE_DIRS}
    ${OPENSSL_INCLUDE_DIRS}
    ${OPUS_INCLUDE_DIRS}
)

target_link_libraries(twincast-engine PRIVATE
    ${SNDFILE_LIBRARIES}
    ${MPG123_LIBRARIES}
    ${FFTW3F_LIBRARIES}
    ${SQLITE3_LIBRARIES}
    ${OPENSSL_LIBRARIES}
    ${OPUS_LIBRARIES}
    mp3lame
)

if(SRT_FOUND)
    target_compile_definitions(twincast-engine PRIVATE TWINCAST_HAS_SRT)
    target_include_directories(twincast-engine PRIVATE ${SRT_INCLUDE_DIRS})
    target_link_libraries(twincast-engine PRIVATE ${SRT_LIBRARIES})
endif()

if(FFMPEG_FOUND)
    target_compile_definitions(twincast-engine PRIVATE TWINCAST_HAS_FFMPEG)
    target_include_directories(twincast-engine PRIVATE ${FFMPEG_INCLUDE_DIRS})
    target_link_libraries(twincast-engine PRIVATE ${FFMPEG_LIBRARIES})
endif()

if(WIN32)
    target_link_libraries(twincast-engine PRIVATE ole32 ws2_32)
elseif(APPLE)
    find_library(AUDIOTOOLBOX_FW AudioToolbox)
    find_library(COREAUDIO_FW CoreAudio)
    target_link_libraries(twincast-engine PRIVATE ${AUDIOTOOLBOX_FW} ${COREAUDIO_FW} pthread)
else()
    target_link_libraries(twincast-engine PRIVATE pthread)
    pkg_check_modules(PULSE libpulse-simple)
    if(PULSE_FOUND)
        target_link_libraries(twincast-engine PRIVATE ${PULSE_LIBRARIES})
    endif()
endif()

if(BUILD_DESKTOP_QT)
    add_subdirectory(desktop-qt)
endif()

if(BUILD_TESTS)
    enable_testing()
    foreach(tname test_phase2_integration test_phase3_4 test_phase5_8 test_phase9_11 test_soak_endurance test_audit_verification test_protocols_rtp_opus)
        add_executable(${tname} tests/integration/${tname}.cpp ${ENGINE_CORE_SRCS})
        target_include_directories(${tname} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/engine/include ${SNDFILE_INCLUDE_DIRS} ${MPG123_INCLUDE_DIRS} ${FFTW3F_INCLUDE_DIRS} ${SQLITE3_INCLUDE_DIRS} ${OPENSSL_INCLUDE_DIRS} ${OPUS_INCLUDE_DIRS})
        target_link_libraries(${tname} PRIVATE ${SNDFILE_LIBRARIES} ${MPG123_LIBRARIES} ${FFTW3F_LIBRARIES} ${SQLITE3_LIBRARIES} ${OPENSSL_LIBRARIES} ${OPUS_LIBRARIES} mp3lame pthread)
        add_test(NAME ${tname} COMMAND ${tname})
    endforeach()
endif()
