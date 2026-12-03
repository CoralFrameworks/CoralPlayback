#include <coral/source/chunk/BundledChunkExtractor.h>

#include <coral/source/DefaultProgressiveMediaExtractor.h>

#include <coral/extractor/DefaultExtractorsFactory.h>
#include <coral/extractor/Extractor.h>

#include <stdexcept>

namespace coral {

BundledChunkExtractor::BundledChunkExtractor(const int fileType)
    : extractor_(std::make_unique<DefaultProgressiveMediaExtractor>(
          AVExtractorsFactory::createDefault(fileType))) {
}

BundledChunkExtractor::~BundledChunkExtractor() = default;

void BundledChunkExtractor::init(AVExtractorOutput& output,
    const int64_t startTimeUs,
    const int64_t endTimeUs) {
  static_cast<void>(startTimeUs);
  static_cast<void>(endTimeUs);
  if (initialized_ && output_ == &output) {
    // The initialization chunk and the media chunks share one extractor. Re-initializing it for
    // every media chunk would discard the moov/trex state parsed from the initialization chunk.
    return;
  }
  output_ = &output;
  extractor_->init(output);
  initialized_ = true;
}

bool BundledChunkExtractor::read(AVExtractorInput& input) {
  if (!initialized_ || output_ == nullptr) {
    throw std::runtime_error("ChunkExtractor.read() before init()");
  }
  if (!sniffed_) {
    if (extractor_->sniff(input) == AVExtractorsFactory::kSniffResultNone) {
      throw std::runtime_error("ChunkExtractor could not recognize the chunk");
    }
    sniffed_ = true;
    if (!input.resetPosition(0, false)) {
      throw std::runtime_error("ChunkExtractor could not rewind the input");
    }
  }
  return extractor_->read(input) != AVExtractor::kResultEndOfInput;
}

bool BundledChunkExtractor::seek(const long position, const int64_t timeUs) {
  if (!initialized_ || extractor_ == nullptr) {
    return false;
  }
  return extractor_->seek(position, timeUs);
}

void BundledChunkExtractor::release() {
  if (extractor_ != nullptr) {
    extractor_->release();
    extractor_.reset();
  }
  output_ = nullptr;
  initialized_ = false;
  sniffed_ = false;
}

} // namespace coral
