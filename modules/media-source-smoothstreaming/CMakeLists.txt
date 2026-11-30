# SmoothStreaming media-source module: it depends on the media-source module and is built only
# when an application asks for it (CORAL_ENABLE_SMOOTHSTREAMING=ON).
set(TARGET media-source-smoothstreaming)
set(MODULE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../src")
set(MODULE_PUBLIC_HDR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

add_library(${TARGET} STATIC
    ${MODULE_SRC_DIR}/source/smoothstreaming/SmoothStreamingManifestParser.cpp
    ${MODULE_SRC_DIR}/source/smoothstreaming/SmoothStreamingInitSegment.cpp
    ${MODULE_SRC_DIR}/source/smoothstreaming/SsChunkCoreSource.cpp
    ${MODULE_SRC_DIR}/source/smoothstreaming/SsLiveChunkSource.cpp
    ${MODULE_SRC_DIR}/source/smoothstreaming/SsLiveChunkSource.h
    ${MODULE_SRC_DIR}/source/smoothstreaming/SsChunkSource.cpp
    ${MODULE_SRC_DIR}/source/smoothstreaming/SmoothStreamingMediaSourceFactory.cpp
)
set_target_properties(${TARGET} PROPERTIES FOLDER Modules)
target_include_directories(${TARGET}
    PUBLIC ${MODULE_PUBLIC_HDR_DIR}
    PRIVATE ${MODULE_SRC_DIR}
)
target_link_libraries(${TARGET} PUBLIC media-source datasource extractor media core)
target_compile_definitions(${TARGET} PUBLIC CORAL_ENABLE_SMOOTHSTREAMING=1)

install(TARGETS ${TARGET}
    ARCHIVE DESTINATION lib
    LIBRARY DESTINATION lib
    RUNTIME DESTINATION bin)
