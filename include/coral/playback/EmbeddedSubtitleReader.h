/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef CORAL_PLAYBACK_EMBEDDED_SUBTITLE_READER_H
#define CORAL_PLAYBACK_EMBEDDED_SUBTITLE_READER_H

#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/** One timed text cue of an embedded subtitle track. */
struct EmbeddedSubtitleCue {
  std::int64_t startUs = 0;
  std::int64_t endUs = 0;
  std::string text;
};

/** A text track found in a container. */
struct EmbeddedSubtitleTrack {
  /** The extractor's track id, usable with {@link EmbeddedSubtitleReader::read}. */
  int id = 0;
  /** The track's MIME type (`application/x-subrip`, `text/x-ssa`, `text/vtt`, ...). */
  std::string mimeType;
  /** The language carried by the format, empty when the container did not state one. */
  std::string language;
  /** The label carried by the format, empty when the container did not state one. */
  std::string label;
};

/**
 * Reads text subtitle tracks that are embedded in a media file.
 *
 * The player renders only one text track, so the application uses this reader to load a second
 * embedded track into its secondary-subtitle layer. The reader runs the same extractor that
 * playback uses, collects the text samples of the chosen track and parses the SubRip, WebVTT and
 * ASS/SSA documents that the Matroska and MP4 extractors produce (they synthesise a complete cue
 * per sample). Image subtitles (PGS, VobSub) are not text and return no cues.
 *
 * The whole file is demuxed: this is a one-shot helper for a track the user picked, not a streaming
 * subtitle renderer. A failure returns an empty list; a malformed cue is skipped, not fatal.
 */
class EmbeddedSubtitleReader {
 public:
  /** Lists the text subtitle tracks of @p path, in container order. */
  [[nodiscard]] static std::vector<EmbeddedSubtitleTrack> listTracks(const std::string& path);

  /** Reads the cues of the text track whose extractor id is @p trackId. */
  [[nodiscard]] static std::vector<EmbeddedSubtitleCue> read(const std::string& path, int trackId);

  /** Reads the cues of the @p ordinal-th (0 based) text track of the file. */
  [[nodiscard]] static std::vector<EmbeddedSubtitleCue> readOrdinal(const std::string& path,
      int ordinal);
};

} // namespace coral

#endif // CORAL_PLAYBACK_EMBEDDED_SUBTITLE_READER_H
