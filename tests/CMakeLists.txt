cmake_minimum_required(VERSION 3.19)
set(TARGET test_playback_source)

# ==================================================================================================
# Tests
# ==================================================================================================
# The progressive source is tested against the media fixtures of the extractor module, which is where
# the builders of the container formats live. They are shared rather than duplicated: a standalone
# checkout carries CoralMedia under external/, and an application tree keeps it beside this repository.
set(EXTRACTOR_TEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../external/CoralMedia/tests/extractor")
if (NOT EXISTS "${EXTRACTOR_TEST_DIR}/TestMedia.h")
  set(EXTRACTOR_TEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../CoralMedia/tests/extractor")
endif ()

# The ruby geometry is measured by a pure function of the subtitle renderer, so the vertical ruby case
# can be checked without rasterising a frame. The private header of CoralSubtitle is not installed, so
# the tests name the checkout directly.
set(CORAL_SUBTITLE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../external/CoralSubtitle/src")
if (NOT EXISTS "${CORAL_SUBTITLE_SRC_DIR}/HorizontalTextLayout.h")
  set(CORAL_SUBTITLE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../CoralSubtitle/src")
endif ()

# The Lottie fixture and the fonts come with CoralGraphics, which the tests use through the effect
# graph; the checkout is under external/ for a standalone build and beside this repository in an
# application tree. CoralGraphics keeps its resources at the repository root as a standalone project
# and under modules/graphics in the older module layout, so both are probed.
set(CORAL_GRAPHICS_RESOURCE_DIR "")
foreach (_coral_graphics_root
    "${CMAKE_CURRENT_SOURCE_DIR}/../external/CoralGraphics"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../CoralGraphics")
  foreach (_coral_graphics_resources IN ITEMS "resources" "modules/graphics/resources")
    if (EXISTS "${_coral_graphics_root}/${_coral_graphics_resources}/apitest/lottie/gear.json")
      set(CORAL_GRAPHICS_RESOURCE_DIR "${_coral_graphics_root}/${_coral_graphics_resources}")
      break()
    endif ()
  endforeach ()
  if (CORAL_GRAPHICS_RESOURCE_DIR)
    break()
  endif ()
endforeach ()
unset(_coral_graphics_root)
unset(_coral_graphics_resources)

add_executable(${TARGET}
    TestAssets.h
    test_main.cpp
    test_AnalyticsCollector.cpp
    test_AudioPlayback.cpp
    test_Chunk.cpp
    test_DrmKeySystem.cpp
    test_AvLivePlayer.cpp
    test_ChapterThumbnailProvider.cpp
    test_DefaultLoadControl.cpp
    test_DefaultProgressiveMediaExtractor.cpp
    test_DiskThumbnailProvider.cpp
    test_MediaSourceList.cpp
    test_MergePlayer.cpp
    test_MergingMediaSource.cpp
    test_MetadataLivePlayer.cpp
    test_MetadataRenderer.cpp
    test_LottieOverlayNode.cpp
    test_TextRenderer.cpp
    test_PausedSeekScrub.cpp
    test_SeekRequestCoalescer.cpp
    test_ThumbnailCache.cpp
    test_ThumbnailProvider.cpp
    test_ProgressiveMediaSource.cpp
    test_SilenceMediaSource.cpp
    test_StreamingUrl.cpp
    test_Xml.cpp
    test_SubtitleTracks.cpp
    test_SubtitleOverlayNode.cpp
    test_MultiPeriodTimeline.cpp
    test_UpstreamAndSelection.cpp
    test_VideoEffectGraph.cpp
    test_VideoFrameConverter.cpp
    test_VideoColorInfo.cpp
    test_VideoFrameSink.cpp
    test_VideoFrameReleaseHelper.cpp
    test_VideoLayoutPass.cpp
)

target_include_directories(${TARGET} PRIVATE
    ${EXTRACTOR_TEST_DIR}
    # The playlist that the player drives is an internal type of the library, and the tests of the
    # event dispatching need to build one.
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
    ${CORAL_SUBTITLE_SRC_DIR}
)
target_link_libraries(${TARGET} PRIVATE coral-playback extractor muxer gtest)
if (TARGET media-source-hls)
  target_sources(${TARGET} PRIVATE test_HlsPlaylist.cpp test_HlsChunkCore.cpp)
  target_link_libraries(${TARGET} PRIVATE media-source-hls)
  # Relative to this file, not to the top-level project: the suite is built as a subproject of an
  # application tree as well, where CMAKE_SOURCE_DIR is not this repository.
  target_include_directories(${TARGET} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/source/hls)
endif ()
if (TARGET media-source-dash)
  # These include the module's own headers, so they only exist when it does.
  target_sources(${TARGET} PRIVATE test_DashManifest.cpp test_DashChunkSource.cpp
      test_DashLiveRefresh.cpp test_DashManifestLoader.cpp test_DashPeriodAppend.cpp)
  target_link_libraries(${TARGET} PRIVATE media-source-dash)
endif ()
if (TARGET media-source-smoothstreaming)
  target_sources(${TARGET} PRIVATE test_SmoothStreamingManifest.cpp test_SsChunkCore.cpp)
  target_link_libraries(${TARGET} PRIVATE media-source-smoothstreaming)
  target_include_directories(${TARGET} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/source/smoothstreaming)
endif ()
if (NOT CORAL_TEST_DATA_DIR)
  message(STATUS
      "CoralPlayback tests: CORAL_TEST_DATA_DIR is not set; tests that need local media fixtures "
      "will skip. Pass -DCORAL_TEST_DATA_DIR=<local-assets-dir> to run them.")
elseif (NOT IS_DIRECTORY "${CORAL_TEST_DATA_DIR}")
  message(WARNING
      "CoralPlayback tests: CORAL_TEST_DATA_DIR is not a directory (${CORAL_TEST_DATA_DIR}); "
      "tests that need local media fixtures will skip.")
endif ()
target_compile_definitions(${TARGET} PRIVATE CORAL_ASSETS_DIR="${CORAL_TEST_DATA_DIR}")
target_compile_definitions(${TARGET} PRIVATE CORAL_GRAPHICS_RESOURCE_DIR="${CORAL_GRAPHICS_RESOURCE_DIR}")

if (WIN32 AND NOT ANDROID)
  target_sources(${TARGET} PRIVATE test_WindowsOutputBinding.cpp test_LivePlayerEffect.cpp)
  target_link_libraries(${TARGET} PRIVATE effect_win d3d11 dxgi mfplat mfreadwrite mfuuid ole32 winhttp propsys)
endif ()

if (APPLE)
  # The Apple bridge: the IOSurface wrapper, the output factory and the IOSurface output node. The
  # platform headers come from `effect_apple`, which `playback` links publicly, so the executable gets
  # that one copy through the playback dylib. Linking the OBJECT library into the executable a second
  # time would duplicate its RTTI (vtable/type_info) and make `dynamic_pointer_cast` to the Apple node
  # types fail across the two copies.
  target_sources(${TARGET} PRIVATE test_AppleOutputBinding.cpp)
  # AppleIOSurfaceGL.mm uses the OpenGL entry points directly, and effect_apple records them as
  # unresolved; the executable is the one that has to bring in the framework.
  target_link_libraries(${TARGET} PRIVATE "-framework CoreVideo" "-framework OpenGL")
endif ()

set_target_properties(${TARGET} PROPERTIES FOLDER Tests)

# The FFmpeg fallback links the shared FFmpeg libraries of the prebuilt package. On Windows they have to
# sit beside the test executable so the loader finds them; the package publishes their directory as
# FFMPEG_DLL_DIR. A package that has no FFmpeg, or a build whose CoralMedia did not enable it, skips this.
if (WIN32 AND CORAL_PLAYBACK_HAS_FFMPEG AND DEFINED FFMPEG_DLL_DIR)
  file(GLOB _coral_ffmpeg_runtime_dlls "${FFMPEG_DLL_DIR}/*.dll")
  if (_coral_ffmpeg_runtime_dlls)
    add_custom_command(TARGET ${TARGET} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_coral_ffmpeg_runtime_dlls}
            "$<TARGET_FILE_DIR:${TARGET}>"
        COMMENT "Copying the FFmpeg runtime DLLs beside the test executable")
  endif ()
  unset(_coral_ffmpeg_runtime_dlls)
endif ()

# The audio path opens a real output device, so it is a separate CTest case. The regular suite
# excludes it, which keeps `check` usable on a build machine with no audio device; `check-audio` runs
# it explicitly.
add_test(NAME ${TARGET}
    COMMAND ${TARGET} --gtest_filter=-AudioPlaybackTest.*)
set_tests_properties(${TARGET} PROPERTIES LABELS playback)

add_test(NAME test_playback_audio
    COMMAND ${TARGET} --gtest_filter=AudioPlaybackTest.*)
set_tests_properties(test_playback_audio PROPERTIES LABELS audio)

# The dependency trees register their own CTest cases even when their targets are EXCLUDE_FROM_ALL and
# are not built here, so a plain `ctest` would report those as "Not Run". These targets run only this
# repository's suites.
add_custom_target(check
    COMMAND ${CMAKE_CTEST_COMMAND} -R "^${TARGET}$" --output-on-failure
    DEPENDS ${TARGET}
    USES_TERMINAL)
add_custom_target(check-audio
    COMMAND ${CMAKE_CTEST_COMMAND} -R "^test_playback_audio$" --output-on-failure
    DEPENDS ${TARGET}
    USES_TERMINAL)
