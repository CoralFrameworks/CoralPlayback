# HLS media-source module: it depends on the media-source module and is built only when an
# application asks for it (CORAL_ENABLE_HLS=ON).
set(TARGET media-source-hls)
set(MODULE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../src")
set(MODULE_PUBLIC_HDR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(${TARGET} STATIC
    ${MODULE_SRC_DIR}/source/hls/HlsChunkCoreMediaSource.cpp
    ${MODULE_SRC_DIR}/source/hls/HlsChunkCoreMediaSource.h
    ${MODULE_SRC_DIR}/source/hls/HlsMediaSourceFactory.cpp
    ${MODULE_SRC_DIR}/source/hls/HlsPlaylistParser.cpp
    ${MODULE_SRC_DIR}/source/hls/HlsPlaylistTracker.cpp
    ${MODULE_SRC_DIR}/source/hls/HlsPlaylistTracker.h
    ${MODULE_SRC_DIR}/source/hls/HlsTimestampAdjusterProvider.cpp
    ${MODULE_SRC_DIR}/source/hls/HlsVariantGrouping.cpp
)
set_target_properties(${TARGET} PROPERTIES FOLDER Modules)
target_include_directories(${TARGET}
    PUBLIC ${MODULE_PUBLIC_HDR_DIR}
    PRIVATE ${MODULE_SRC_DIR}
)
target_link_libraries(${TARGET} PUBLIC media-source datasource extractor media core)
target_compile_definitions(${TARGET} PUBLIC CORAL_ENABLE_HLS=1)

install(TARGETS ${TARGET}
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin)
