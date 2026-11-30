#ifndef CORAL_PLAYBACK_SOURCE_HLS_HLS_VARIANT_GROUPING_H
#define CORAL_PLAYBACK_SOURCE_HLS_HLS_VARIANT_GROUPING_H

#include "HlsSampleStreamWrapper.h"

#include <vector>

namespace coral {

/**
 * Merges content-steering pathway variants that describe the same presentation into one
 * SegmentVariant and records the other pathway playlists as redundant URLs.
 *
 * <p>Variants without a PATHWAY-ID are independent ABR representations and are returned unchanged.
 */
std::vector<SegmentVariant> mergeContentSteeringPathways(
    std::vector<SegmentVariant> variants);

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_HLS_VARIANT_GROUPING_H
