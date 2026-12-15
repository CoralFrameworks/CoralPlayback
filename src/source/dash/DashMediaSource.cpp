#include <coral/source/dash/DashMediaSource.h>

#include "DashDataSource.h"

#include <utility>

namespace coral {

DashMediaSource::DashMediaSource(const std::shared_ptr<MediaItem>& mediaItem,
    AVDataSourceFactory dataSourceFactory,
    const int64_t preferredBandwidth) noexcept
    : ProgressiveMediaSource(
          mediaItem,
          [mpdUrl = mediaItem->getUrl(),
              dataSourceFactory = std::move(dataSourceFactory),
              preferredBandwidth](const std::string&) {
            return std::make_shared<DashDataSource>(mpdUrl, dataSourceFactory, preferredBandwidth);
          }) {
}

} // namespace coral
