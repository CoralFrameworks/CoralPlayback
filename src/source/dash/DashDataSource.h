#ifndef CORAL_PLAYBACK_SOURCE_DASH_DATA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DASH_DATA_SOURCE_H

#include <coral/source/dash/DashManifest.h>

#include <coral/datasource/DataSource.h>

#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/** Presents one DASH representation, its initialization segment and media segments, as a stream. */
class DashDataSource final : public AVDataSource {
public:
  DashDataSource(std::string mpdUrl,
      AVDataSourceFactory dataSourceFactory,
      int64_t preferredBandwidth);

  DashDataSource(DashRepresentation representation,
      AVDataSourceFactory dataSourceFactory);
  ~DashDataSource() override = default;

  bool open(const std::string& uri) override;
  int readAt(long position, uint8_t* buffer, size_t offset, size_t length) override;
  [[nodiscard]] long getLength() const override;
  [[nodiscard]] const std::string& getUri() const override { return mpdUrl_; }
  void close() override { open_ = false; }
  [[nodiscard]] bool isOpen() const override { return open_; }

private:
  [[nodiscard]] std::vector<uint8_t> readAll(const std::string& url) const;
  [[nodiscard]] std::vector<uint8_t> readPlaylist() const;
  void ensureLoaded(size_t required);

  std::string mpdUrl_;
  AVDataSourceFactory dataSourceFactory_;
  int64_t preferredBandwidth_;
  DashManifest manifest_;
  DashRepresentation representation_;
  std::vector<uint8_t> buffer_;
  size_t loadedSegments_ = 0;
  bool open_ = false;
  bool representationProvided_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_DATA_SOURCE_H
