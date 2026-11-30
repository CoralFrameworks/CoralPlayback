# CoralPlayback validation tools.
#
# The player demos were removed together with the protected-media work. These probes remain because
# the real-stream validation scripts use them to count decoded frames and to inspect DASH manifests.

set(CORALPLAYBACK_ROOT "${CMAKE_CURRENT_LIST_DIR}/..")

if (CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.19)
  project(CoralPlaybackTools LANGUAGES CXX)

  set(IS_HOST_PLATFORM TRUE)
  set(CORAL_BUILD_TESTS OFF CACHE BOOL "Build the CoralPlayback tests" FORCE)
  if (EXISTS "${CORALPLAYBACK_ROOT}/third_party/libz/coral/CMakeLists.txt")
    set(CORAL_SHARED_THIRD_PARTY_DIR "${CORALPLAYBACK_ROOT}/third_party" CACHE PATH
        "Shared libz/libyuv/libgtest tree" FORCE)
  elseif (EXISTS "${CORALPLAYBACK_ROOT}/../../third_party/libz/coral/CMakeLists.txt")
    set(CORAL_SHARED_THIRD_PARTY_DIR "${CORALPLAYBACK_ROOT}/../../third_party" CACHE PATH
        "Shared libz/libyuv/libgtest tree" FORCE)
  endif ()

  add_subdirectory("${CORALPLAYBACK_ROOT}" "${CMAKE_BINARY_DIR}/coral-playback")
  coralplayback_apply_build_settings()
endif ()

if (WIN32 AND NOT ANDROID)
  add_executable(streaming_probe streaming_probe.cpp)
  target_link_libraries(streaming_probe PRIVATE playback effect)
  if (TARGET media-source-hls)
    target_link_libraries(streaming_probe PRIVATE media-source-hls)
  endif ()
  if (TARGET media-source-dash)
    target_link_libraries(streaming_probe PRIVATE media-source-dash)
  endif ()
  if (TARGET media-source-smoothstreaming)
    target_link_libraries(streaming_probe PRIVATE media-source-smoothstreaming)
  endif ()
  if (MSVC)
    target_compile_options(streaming_probe PRIVATE /W3)
  endif ()
  set_target_properties(streaming_probe PROPERTIES FOLDER Tools)

  if (TARGET media-source-dash)
    add_executable(dash_manifest_probe dash_manifest_probe.cpp)
    target_link_libraries(dash_manifest_probe PRIVATE media-source-dash datasource)
    if (MSVC)
      target_compile_options(dash_manifest_probe PRIVATE /W3)
    endif ()
    set_target_properties(dash_manifest_probe PROPERTIES FOLDER Tools)
  endif ()
else ()
  message(STATUS "CoralPlayback: validation probes are only built on Windows")
endif ()
