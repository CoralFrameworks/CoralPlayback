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

#ifndef CORAL_PLAYBACK_DETAILS_VIDEO_LAYOUT_PASS_H
#define CORAL_PLAYBACK_DETAILS_VIDEO_LAYOUT_PASS_H

#include <coral/effect/EffectOutputNode.h>
#include <coral/effect/EffectTypes.h>

#include <memory>
#include <string_view>

namespace coral {

class EffectEngine;
class EffectPassNode;

/**
 * Maps a source-sized video frame into the engine's output-sized frame.
 *
 * <p>The graph's input textures stay at the decoded size. This pass is the one place that turns
 * them into the output composition: `Crop` is a center crop, `Fit` letterboxes, and `Stretch`
 * fills the target. Subtitles and overlays are composited after it, in output coordinates, so a
 * center crop cannot cut them off.
 *
 * <p>The pass receives `uInput0` and uses the framework's `effectSourceSize()` /
 * `effectTargetSize()` values, so no CPU-side resize is needed when the surface changes. The
 * engine is expected to have `renderWidth/renderHeight` set to the output size.
 */
class VideoLayoutPass final {
public:
  /**
   * Creates and attaches the pass on @p engine.
   *
   * @return the pass wrapper, or null when the engine is null or the shader cannot be submitted.
   */
  static std::shared_ptr<VideoLayoutPass> create(
      const std::shared_ptr<EffectEngine>& engine, std::string_view name = {});

  ~VideoLayoutPass();

  VideoLayoutPass(const VideoLayoutPass&) = delete;
  VideoLayoutPass& operator=(const VideoLayoutPass&) = delete;

  [[nodiscard]] const std::shared_ptr<EffectPassNode>& node() const noexcept {
    return mPass;
  }

  /** Sets the mapping from source to target; defaults to `Fit`. */
  EffectResult setScaleMode(EffectScaleMode mode);

  /** Rotates the image clockwise before it is fitted into the target. */
  EffectResult setRotation(EffectRotation rotation);

  /** Mirrors the image in the target; applied after rotation. */
  EffectResult setMirror(bool horizontal, bool vertical);

  /** Sets the colour written outside a `Fit` image; defaults to opaque black. */
  EffectResult setLetterboxColor(const EffectColor& color);

  /**
   * Adjusts the picture before it is composited with subtitles and overlays.
   *
   * @param brightness added to every channel, `-1` black … `0` unchanged … `1` white.
   * @param contrast scales the distance from mid grey, `-1` grey … `0` unchanged … `1` doubled.
   * @param saturation `-1` grayscale … `0` unchanged … `1` doubled.
   * @param hueDegrees hue rotation, `0` unchanged.
   */
  EffectResult setColorAdjustments(float brightness, float contrast, float saturation,
      float hueDegrees);

  /**
   * Crops the source before it is fitted into the target.
   *
   * @param left,top,right,bottom the crop rectangle in normalised source coordinates; the default
   *        `0,0,1,1` keeps the whole frame. Fit and Crop measure the cropped image, so cropping a
   *        16:9 source to a square is fitted as a square.
   */
  EffectResult setCrop(float left, float top, float right, float bottom);

  [[nodiscard]] EffectScaleMode scaleMode() const noexcept { return mScaleMode; }

private:
  explicit VideoLayoutPass(std::shared_ptr<EffectPassNode> pass) noexcept;

  std::shared_ptr<EffectPassNode> mPass;
  EffectScaleMode mScaleMode = EffectScaleMode::Fit;
  EffectRotation mRotation = EffectRotation::None;
  bool mMirrorHorizontal = false;
  bool mMirrorVertical = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DETAILS_VIDEO_LAYOUT_PASS_H
