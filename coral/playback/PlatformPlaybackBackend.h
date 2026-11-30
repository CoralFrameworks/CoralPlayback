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
#ifndef CORAL_PLAYBACK_PLATFORM_PLAYBACK_BACKEND_H
#define CORAL_PLAYBACK_PLATFORM_PLAYBACK_BACKEND_H

#include <coral/playback/Player.h>
#include <coral/source/MediaItem.h>

#include <memory>

namespace coral {

/**
 * A platform-owned playback pipeline.
 *
 * <p>Most playback goes through the renderer pipeline the player builds itself. A platform whose
 * protected decode API owns the whole pipeline (for example Media Foundation's protected media path
 * on Windows) can instead supply a backend that creates the {@link Player}. The backend lives in a
 * platform module; the playback core only depends on this interface.
 *
 * <p>This mirrors ExoPlayer's platform renderers factory at the point where the platform, not the
 * sample queue, owns decoder creation. A backend may use its own demuxing, CDM and rendering, so it
 * must own the complete media item lifecycle.
 */
class PlatformPlaybackBackend {
public:
  virtual ~PlatformPlaybackBackend() = default;

  /**
   * Creates a player for @p mediaItem.
   *
   * @param mediaItem The item to play. Must not be null.
   * @param audioEnabled Whether audio output should be created.
   * @param videoEnabled Whether video output should be created.
   * @return A player, or null when this backend cannot play the item. Returning null lets the
   *         caller fall back to the regular renderer pipeline.
   */
  virtual std::unique_ptr<Player> createPlayer(const std::shared_ptr<MediaItem>& mediaItem,
      bool audioEnabled, bool videoEnabled) = 0;
};

} // namespace coral

#endif //CORAL_PLAYBACK_PLATFORM_PLAYBACK_BACKEND_H