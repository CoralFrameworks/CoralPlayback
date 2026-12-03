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
#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_PLAYBACK_BACKEND_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_PLAYBACK_BACKEND_H

#if defined(_WIN32)

#include <coral/playback/PlatformPlaybackBackend.h>

#include <memory>

namespace coral {

/**
 * Creates the Windows Media Foundation backend.
 *
 * <p>The backend owns a protected-media-path topology. It is intentionally separate from the
 * renderer pipeline: Media Foundation, the CDM and the PMP session stay in this module.
 */
[[nodiscard]] std::shared_ptr<PlatformPlaybackBackend> CreateWindowsPlaybackBackend();

} // namespace coral

#endif // _WIN32

#endif //CORAL_PLAYBACK_WIN32_WINDOWS_PLAYBACK_BACKEND_H