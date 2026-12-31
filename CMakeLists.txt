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
pkg_check_modules(FFMPEG libavformat libavcodec libswresample libavutil)

find_path(LAME_INCLUDE_DIR lame/lame.h PATHS /opt/homebrew/include /usr/local/include /usr/include)
find_library(LAME_LIBRARY NAMES mp3lame libmp3lame REQUIRED PATHS /opt/homebrew/lib /usr/local/lib /usr/lib)

if(UNIX AND NOT APPLE)
    pkg_check_modules(PULSE libpulse-simple)
endif()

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

function(twincast_configure_target tgt)
    target_include_directories(${tgt} PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/engine/include
        ${SNDFILE_INCLUDE_DIRS}
        ${MPG123_INCLUDE_DIRS}
        ${FFTW3F_INCLUDE_DIRS}
        ${SQLITE3_INCLUDE_DIRS}
        ${OPENSSL_INCLUDE_DIRS}
        ${OPUS_INCLUDE_DIRS}
        ${LAME_INCLUDE_DIR}
    )
    target_link_directories(${tgt} PUBLIC
        ${SNDFILE_LIBRARY_DIRS}
        ${MPG123_LIBRARY_DIRS}
        ${FFTW3F_LIBRARY_DIRS}
        ${SQLITE3_LIBRARY_DIRS}
        ${OPENSSL_LIBRARY_DIRS}
        ${OPUS_LIBRARY_DIRS}
    )
    target_link_libraries(${tgt} PUBLIC
        ${SNDFILE_LIBRARIES}
        ${MPG123_LIBRARIES}
        ${FFTW3F_LIBRARIES}
        ${SQLITE3_LIBRARIES}
        ${OPENSSL_LIBRARIES}
        ${OPUS_LIBRARIES}
        ${LAME_LIBRARY}
    )
    if(SRT_FOUND)
        target_compile_definitions(${tgt} PUBLIC TWINCAST_HAS_SRT)
        target_include_directories(${tgt} PUBLIC ${SRT_INCLUDE_DIRS})
        target_link_directories(${tgt} PUBLIC ${SRT_LIBRARY_DIRS})
        target_link_libraries(${tgt} PUBLIC ${SRT_LIBRARIES})
    endif()
    if(FFMPEG_FOUND)
        target_compile_definitions(${tgt} PUBLIC TWINCAST_HAS_FFMPEG)
        target_include_directories(${tgt} PUBLIC ${FFMPEG_INCLUDE_DIRS})
        target_link_directories(${tgt} PUBLIC ${FFMPEG_LIBRARY_DIRS})
        target_link_libraries(${tgt} PUBLIC ${FFMPEG_LIBRARIES})
    endif()
    if(WIN32)
        target_link_libraries(${tgt} PUBLIC ole32 ws2_32)
    elseif(APPLE)
        find_library(AUDIOTOOLBOX_FW AudioToolbox)
        find_library(COREAUDIO_FW CoreAudio)
        target_link_libraries(${tgt} PUBLIC ${AUDIOTOOLBOX_FW} ${COREAUDIO_FW} pthread)
    else()
        target_link_libraries(${tgt} PUBLIC pthread)
        if(PULSE_FOUND)
            target_include_directories(${tgt} PUBLIC ${PULSE_INCLUDE_DIRS})
            target_link_libraries(${tgt} PUBLIC ${PULSE_LIBRARIES})
        endif()
    endif()
endfunction()

add_library(twincast-core STATIC ${ENGINE_CORE_SRCS})
twincast_configure_target(twincast-core)

add_executable(twincast-engine engine/main.cpp)
target_link_libraries(twincast-engine PRIVATE twincast-core)

if(BUILD_DESKTOP_QT)
    add_subdirectory(desktop-qt)
endif()

if(BUILD_TESTS)
    enable_testing()
    foreach(tname test_phase2_integration test_phase3_4 test_phase5_8 test_phase9_11 test_soak_endurance test_audit_verification test_protocols_rtp_opus)
        add_executable(${tname} tests/integration/${tname}.cpp)
        target_link_libraries(${tname} PRIVATE twincast-core)
        add_test(NAME ${tname} COMMAND ${tname})
    endforeach()
endif()
