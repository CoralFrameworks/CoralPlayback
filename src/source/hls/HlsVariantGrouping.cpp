#include "HlsVariantGrouping.h"

#include <algorithm>

namespace coral {

std::vector<SegmentVariant> mergeContentSteeringPathways(
    std::vector<SegmentVariant> variants) {
  std::vector<SegmentVariant> deduped;
  deduped.reserve(variants.size());
  for (auto& variant : variants) {
    const bool canMerge = !variant.pathwayId.empty();
    const auto sameRepresentation = canMerge
        ? std::find_if(deduped.begin(), deduped.end(),
              [&variant](const SegmentVariant& candidate) {
                return !candidate.pathwayId.empty() &&
                       candidate.pathwayId != variant.pathwayId &&
                       candidate.mediaType == variant.mediaType &&
                       candidate.bandwidth == variant.bandwidth &&
                       candidate.width == variant.width &&
                       candidate.height == variant.height &&
                       candidate.codecs == variant.codecs &&
                       candidate.language == variant.language;
              })
        : deduped.end();
    if (sameRepresentation == deduped.end()) {
      deduped.push_back(std::move(variant));
      continue;
    }
    if (!variant.playlistUrl.empty() &&
        variant.playlistUrl != sameRepresentation->playlistUrl) {
      sameRepresentation->redundantPlaylistUrls.push_back(std::move(variant.playlistUrl));
    }
  }
  return deduped;
}

} // namespace coral
