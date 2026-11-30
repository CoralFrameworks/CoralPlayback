# DASH media-source module: it depends on the media-source module and is built only when an
# application asks for it (CORAL_ENABLE_DASH=ON).
set(TARGET media-source-dash)
set(MODULE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../src")
set(MODULE_PUBLIC_HDR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(${TARGET} STATIC
    ${MODULE_SRC_DIR}/source/dash/DashChunkSource.cpp
    ${MODULE_SRC_DIR}/source/dash/DashDataSource.cpp
    ${MODULE_SRC_DIR}/source/dash/DashSegmentIndex.cpp
    ${MODULE_SRC_DIR}/source/dash/EventSampleStream.cpp
    ${MODULE_SRC_DIR}/source/dash/DashLiveMediaSource.cpp
    ${MODULE_SRC_DIR}/source/dash/DashLiveMediaSource.h
    ${MODULE_SRC_DIR}/source/dash/DashManifest.cpp
    ${MODULE_SRC_DIR}/source/dash/DashManifestLoader.cpp
    ${MODULE_SRC_DIR}/source/dash/DashMultiPeriodMediaSource.cpp
    ${MODULE_SRC_DIR}/source/dash/DashMultiPeriodMediaSource.h
    ${MODULE_SRC_DIR}/source/dash/DashPeriodMediaSource.cpp
    ${MODULE_SRC_DIR}/source/dash/DashPeriodMediaSource.h
    ${MODULE_SRC_DIR}/source/dash/DashDataSource.h
    ${MODULE_SRC_DIR}/source/dash/DashManifestParserDom.cpp
    ${MODULE_SRC_DIR}/source/dash/DashMediaSource.cpp
    ${MODULE_SRC_DIR}/source/dash/DashMediaSourceFactory.cpp
)
set_target_properties(${TARGET} PROPERTIES FOLDER Modules)
target_include_directories(${TARGET}
    PUBLIC ${MODULE_PUBLIC_HDR_DIR}
    PRIVATE ${MODULE_SRC_DIR}
)
target_link_libraries(${TARGET} PUBLIC media-source datasource extractor media core)
target_compile_definitions(${TARGET} PUBLIC CORAL_ENABLE_DASH=1)

install(TARGETS ${TARGET}
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin)
