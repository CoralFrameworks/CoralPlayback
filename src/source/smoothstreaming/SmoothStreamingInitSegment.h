#ifndef CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_INIT_SEGMENT_H
#define CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_INIT_SEGMENT_H

#include <coral/source/smoothstreaming/SmoothStreamingManifest.h>

#include <cstdint>
#include <vector>

namespace coral {

/** Builds the ftyp+moov initialization segment for one SmoothStreaming video quality. */
std::vector<uint8_t> buildSmoothStreamingVideoInitSegment(const SmoothStreamIndex& stream,
    const SmoothStreamQuality& quality,
    int64_t presentationDurationTicks,
    int64_t presentationTimescale);

/** Builds the ftyp+moov initialization segment for one SmoothStreaming AAC quality. */
std::vector<uint8_t> buildSmoothStreamingAudioInitSegment(const SmoothStreamIndex& stream,
    const SmoothStreamQuality& quality,
    int64_t presentationDurationTicks,
    int64_t presentationTimescale);

/** Wraps a PlayReady/Widevine ProtectionHeader payload in a version-0 pssh box. */
std::vector<uint8_t> buildSmoothStreamingPssh(
    const std::string& systemId, const std::vector<uint8_t>& protectionData);

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_INIT_SEGMENT_H
