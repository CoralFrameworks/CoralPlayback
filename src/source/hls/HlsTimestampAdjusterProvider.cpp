#include <coral/source/hls/HlsTimestampAdjusterProvider.h>

namespace coral {

std::shared_ptr<TimestampAdjuster> HlsTimestampAdjusterProvider::getAdjuster(
    const int64_t discontinuitySequence) {
  std::lock_guard<std::mutex> lock(mutex_);
  auto& adjuster = adjusters_[discontinuitySequence];
  if (adjuster == nullptr) {
    adjuster = std::make_shared<TimestampAdjuster>(TimestampAdjuster::kModeShared);
  }
  return adjuster;
}

void HlsTimestampAdjusterProvider::reset() {
  std::lock_guard<std::mutex> lock(mutex_);
  adjusters_.clear();
}

size_t HlsTimestampAdjusterProvider::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return adjusters_.size();
}

} // namespace coral
