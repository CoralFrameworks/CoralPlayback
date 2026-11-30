# The media-source module: the MediaSource/MediaPeriod framework, the progressive source, the sample
# queues, the loaders and the track selection they expose. CoralPlayback's player core links this
# module; protocol modules such as media-source-hls and media-source-dash depend on it as well.
set(TARGET media-source)
set(MODULE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../src")
set(MODULE_PUBLIC_HDR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(SRCS
    ${MODULE_SRC_DIR}/source/AbstractConcatenatedTimeline.cpp
    ${MODULE_SRC_DIR}/source/BaseMediaSource.cpp
    ${MODULE_SRC_DIR}/source/ClippingMediaPeriod.cpp
    ${MODULE_SRC_DIR}/source/ClippingMediaSource.cpp
    ${MODULE_SRC_DIR}/source/DefaultProgressiveMediaExtractor.cpp
    ${MODULE_SRC_DIR}/source/DeferredMediaSource.cpp
    ${MODULE_SRC_DIR}/source/DeferredMediaSource.h
    ${MODULE_SRC_DIR}/source/EmptySampleStream.cpp
    ${MODULE_SRC_DIR}/source/MaskingMediaPeriod.cpp
    ${MODULE_SRC_DIR}/source/MaskingMediaSource.cpp
    ${MODULE_SRC_DIR}/source/MediaItem.cpp
    ${MODULE_SRC_DIR}/source/MediaSourceFactory.cpp
    ${MODULE_SRC_DIR}/source/PlatformProgressiveMediaExtractor.cpp
    ${MODULE_SRC_DIR}/source/ProgressiveMediaPeriod.cpp
    ${MODULE_SRC_DIR}/source/ProgressiveMediaSource.cpp
    ${MODULE_SRC_DIR}/source/MergingMediaPeriod.cpp
    ${MODULE_SRC_DIR}/source/MergingMediaSourceFactory.cpp
    ${MODULE_SRC_DIR}/source/MergingMediaSource.cpp
    ${MODULE_SRC_DIR}/source/SampleDataQueue.cpp
    ${MODULE_SRC_DIR}/source/SampleQueue.cpp
    ${MODULE_SRC_DIR}/source/ShuffleOrder.cpp
    ${MODULE_SRC_DIR}/source/SilenceMediaPeriod.cpp
    ${MODULE_SRC_DIR}/source/SilenceMediaSource.cpp
    ${MODULE_SRC_DIR}/source/SilenceSampleStream.cpp
    ${MODULE_SRC_DIR}/source/CompositeMediaSource.cpp
    ${MODULE_SRC_DIR}/source/chunk/BaseMediaChunk.cpp
    ${MODULE_SRC_DIR}/source/chunk/BundledChunkExtractor.cpp
    ${MODULE_SRC_DIR}/source/chunk/Chunk.cpp
    ${MODULE_SRC_DIR}/source/chunk/ChunkMediaPeriod.cpp
    ${MODULE_SRC_DIR}/source/chunk/MultiStreamChunkMediaPeriod.cpp
    ${MODULE_SRC_DIR}/source/chunk/ChunkSampleStream.cpp
    ${MODULE_SRC_DIR}/source/chunk/ContainerMediaChunk.cpp
    ${MODULE_SRC_DIR}/source/chunk/InitializationChunk.cpp
    ${MODULE_SRC_DIR}/source/chunk/SingleSampleMediaChunk.cpp
    ${MODULE_SRC_DIR}/source/chunk/TimestampAdjuster.cpp
    ${MODULE_SRC_DIR}/source/chunk/DataChunk.cpp
    ${MODULE_SRC_DIR}/source/xml/Xml.cpp
    ${MODULE_SRC_DIR}/source/MultiPeriodTimeline.cpp
    ${MODULE_SRC_DIR}/source/SinglePeriodTimeline.cpp
    ${MODULE_SRC_DIR}/source/Timeline.cpp
    ${MODULE_SRC_DIR}/selection/AdaptiveTrackSelection.cpp
    ${MODULE_SRC_DIR}/selection/BaseTrackSelection.cpp
    ${MODULE_SRC_DIR}/selection/DefaultTrackSelector.cpp
    ${MODULE_SRC_DIR}/selection/MappingTrackSelector.cpp
    ${MODULE_SRC_DIR}/selection/RandomTrackSelection.cpp
    ${MODULE_SRC_DIR}/selection/TrackGroup.cpp
    ${MODULE_SRC_DIR}/upstream/Allocation.cpp
    ${MODULE_SRC_DIR}/upstream/DefaultAllocator.cpp
    ${MODULE_SRC_DIR}/upstream/DefaultBandwidthMeter.cpp
    ${MODULE_SRC_DIR}/upstream/DefaultLoadErrorHandlingPolicy.cpp
    ${MODULE_SRC_DIR}/upstream/Loader.cpp
    ${MODULE_SRC_DIR}/upstream/SlidingPercentile.cpp
)

add_library(${TARGET} STATIC ${SRCS})
set_target_properties(${TARGET} PROPERTIES FOLDER Modules)
target_include_directories(${TARGET}
    PUBLIC ${MODULE_PUBLIC_HDR_DIR}
    PRIVATE ${MODULE_SRC_DIR}
)
target_link_libraries(${TARGET}
    PUBLIC media datasource extractor codec core
    PRIVATE minilog
)

install(TARGETS ${TARGET}
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin)
