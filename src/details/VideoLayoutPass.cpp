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

#include "VideoLayoutPass.h"

#include <coral/effect/EffectEngine.h>
#include <coral/effect/EffectPassNode.h>
#include <coral/effect/EffectShader.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace coral {
namespace {

/**
 * The layout body.
 *
 * `effectSourceSize()` is the input frame size and `effectTargetSize()` the engine's render
 * size. The shader computes the source rectangle that fills/letterboxes/crops the target, then
 * samples the input with it. Keeping the math on the GPU means a surface resize is a parameter
 * change, not a new frame allocation on the CPU.
 */
constexpr char kLayoutShader[] = R"(
  vec2 sourceSize = max(effectSourceSize().xy, vec2(1.0));
  vec2 targetSize = max(effectTargetSize().xy, vec2(1.0));

  int mode = int(effectParams(0).x + 0.5);
  int rotation = int(effectParams(2).x + 0.5);
  bool mirrorH = effectParams(2).y > 0.5;
  bool mirrorV = effectParams(2).z > 0.5;
  vec4 adjust = effectParams(3);
  // A crop rectangle in source coordinates (x0, y0, x1, y1). Fit/Crop measure the cropped image, so
  // a 16:9 source cropped to a square is fitted as a square instead of being letterboxed with the
  // removed pixels still counted.
  vec4 crop = effectParams(4);
  vec2 cropSpan = max(crop.zw - crop.xy, vec2(1.0e-4));
  vec2 effectiveSize = sourceSize * cropSpan;

  // The rotated image has its extent swapped for a quarter turn, which is what Fit/Crop must
  // measure; using the unrotated size would letterbox a portrait video into a landscape target.
  vec2 rotatedSize = (rotation == 1 || rotation == 3) ? effectiveSize.yx : effectiveSize;
  float scale;
  if (mode == 0) {
    scale = 1.0;
  } else if (mode == 1) {
    // Fit: preserve aspect ratio, letterbox the remainder.
    scale = min(targetSize.x / rotatedSize.x, targetSize.y / rotatedSize.y);
  } else {
    // Crop: preserve aspect ratio, fill and crop the overflow.
    scale = max(targetSize.x / rotatedSize.x, targetSize.y / rotatedSize.y);
  }

  // `rotatedUv` is in the rotated image's coordinates. Calculate the content rectangle there, then
  // inverse-rotate it to the source texture; applying rotation before Fit is what keeps the content
  // rectangle and the letterbox in the same orientation. Stretch samples the whole rotated image.
  vec2 rotatedUv = uv;
  if (mode != 0) {
    vec2 visibleSource = targetSize / max(scale, 1.0e-6);
    rotatedUv = (uv - 0.5) * visibleSource / rotatedSize + 0.5;
    if (mode == 1 &&
        (rotatedUv.x < 0.0 || rotatedUv.x > 1.0 || rotatedUv.y < 0.0 || rotatedUv.y > 1.0)) {
      return effectParams(1);
    }
  }
  if (mirrorH) rotatedUv.x = 1.0 - rotatedUv.x;
  if (mirrorV) rotatedUv.y = 1.0 - rotatedUv.y;

  vec2 sourceUv = rotatedUv;
  if (rotation == 1) {
    sourceUv = vec2(rotatedUv.y, 1.0 - rotatedUv.x);
  } else if (rotation == 2) {
    sourceUv = vec2(1.0 - rotatedUv.x, 1.0 - rotatedUv.y);
  } else if (rotation == 3) {
    sourceUv = vec2(1.0 - rotatedUv.y, rotatedUv.x);
  }
  sourceUv = crop.xy + sourceUv * cropSpan;
  vec4 sampled = texture(uInput0, sourceUv);
  if (adjust.x != 0.0 || adjust.y != 0.0 || adjust.z != 0.0 || adjust.w != 0.0) {
    // Hue first, then saturation, contrast and brightness: the usual order of a picture-adjust
    // pipeline, and the order in which the sliders are exposed. The maths run on the sampled value,
    // so a letterboxed border keeps the letterbox colour instead of being brightened.
    vec3 color = sampled.rgb;
    if (adjust.w != 0.0) {
      float angle = radians(adjust.w);
      float c = cos(angle);
      float s = sin(angle);
      mat3 hue = mat3(
        0.213 + c * 0.787 - s * 0.213, 0.213 - c * 0.213 + s * 0.143, 0.213 - c * 0.213 - s * 0.787,
        0.715 - c * 0.715 - s * 0.715, 0.715 + c * 0.285 + s * 0.140, 0.715 - c * 0.715 + s * 0.715,
        0.072 - c * 0.072 + s * 0.928, 0.072 - c * 0.072 - s * 0.283, 0.072 + c * 0.928 + s * 0.072);
      color = clamp(hue * color, 0.0, 1.0);
    }
    if (adjust.z != 0.0) {
      float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
      color = mix(vec3(luma), color, 1.0 + adjust.z);
    }
    color = (color - 0.5) * (1.0 + adjust.y) + 0.5;
    color += vec3(adjust.x);
    sampled = vec4(clamp(color, 0.0, 1.0), sampled.a);
  }
  return sampled;
)";

int32_t scaleModeValue(const EffectScaleMode mode) noexcept {
  switch (mode) {
    case EffectScaleMode::Stretch:
      return 0;
    case EffectScaleMode::Fit:
      return 1;
    case EffectScaleMode::Crop:
    default:
      return 2;
  }
}

} // namespace

VideoLayoutPass::VideoLayoutPass(std::shared_ptr<EffectPassNode> pass) noexcept
    : mPass(std::move(pass)) {
}

std::shared_ptr<VideoLayoutPass> VideoLayoutPass::create(
    const std::shared_ptr<EffectEngine>& engine, const std::string_view name) {
  if (engine == nullptr) {
    return nullptr;
  }

  const std::string passName = name.empty() ? "video-layout" : std::string(name);
  const std::shared_ptr<EffectPassNode> pass = engine->createEffectNode(passName);
  if (pass == nullptr) {
    return nullptr;
  }

  EffectShaderDesc shader;
  shader.name = "playback/video-layout";
  shader.fragmentSource = kLayoutShader;
  shader.parameters = {
      { "mode", EffectValueType::Int },
      { "letterbox", EffectValueType::Color },
      { "transform", EffectValueType::Vec4 },
      { "colorAdjust", EffectValueType::Vec4 },
      { "crop", EffectValueType::Vec4 },
  };
  if (pass->setShader(shader) != EffectResult::Success) {
    return nullptr;
  }

  auto layout = std::shared_ptr<VideoLayoutPass>(new VideoLayoutPass(pass));
  if (layout->setScaleMode(EffectScaleMode::Fit) != EffectResult::Success ||
      layout->setLetterboxColor(EffectColor{ 0.0f, 0.0f, 0.0f, 1.0f }) != EffectResult::Success ||
      layout->setRotation(EffectRotation::None) != EffectResult::Success ||
      layout->setMirror(false, false) != EffectResult::Success ||
      layout->setCrop(0.0f, 0.0f, 1.0f, 1.0f) != EffectResult::Success) {
    return nullptr;
  }
  return layout;
}

VideoLayoutPass::~VideoLayoutPass() = default;

EffectResult VideoLayoutPass::setScaleMode(const EffectScaleMode mode) {
  if (mPass == nullptr) {
    return EffectResult::NotAttached;
  }
  const EffectResult result = mPass->setParameter("mode", scaleModeValue(mode));
  if (result == EffectResult::Success) {
    mScaleMode = mode;
  }
  return result;
}

EffectResult VideoLayoutPass::setRotation(const EffectRotation rotation) {
  if (mPass == nullptr) {
    return EffectResult::NotAttached;
  }
  int value = 0;
  switch (rotation) {
    case EffectRotation::Clockwise90:
      value = 1;
      break;
    case EffectRotation::Clockwise180:
      value = 2;
      break;
    case EffectRotation::Clockwise270:
      value = 3;
      break;
    case EffectRotation::None:
    default:
      value = 0;
      break;
  }
  const EffectResult result = mPass->setParameter("transform",
    EffectVec4{ static_cast<float>(value), mMirrorHorizontal ? 1.0f : 0.0f,
                mMirrorVertical ? 1.0f : 0.0f, 0.0f });
  if (result == EffectResult::Success) {
    mRotation = rotation;
  }
  return result;
}

EffectResult VideoLayoutPass::setMirror(const bool horizontal, const bool vertical) {
  if (mPass == nullptr) {
    return EffectResult::NotAttached;
  }
  int rotation = 0;
  switch (mRotation) {
    case EffectRotation::Clockwise90:
      rotation = 1;
      break;
    case EffectRotation::Clockwise180:
      rotation = 2;
      break;
    case EffectRotation::Clockwise270:
      rotation = 3;
      break;
    case EffectRotation::None:
    default:
      rotation = 0;
      break;
  }
  const EffectResult result = mPass->setParameter("transform",
    EffectVec4{ static_cast<float>(rotation), horizontal ? 1.0f : 0.0f,
                vertical ? 1.0f : 0.0f, 0.0f });
  if (result == EffectResult::Success) {
    mMirrorHorizontal = horizontal;
    mMirrorVertical = vertical;
  }
  return result;
}

EffectResult VideoLayoutPass::setLetterboxColor(const EffectColor& color) {
  if (mPass == nullptr) {
    return EffectResult::NotAttached;
  }
  return mPass->setParameter("letterbox", color);
}

EffectResult VideoLayoutPass::setColorAdjustments(const float brightness, const float contrast,
    const float saturation, const float hueDegrees) {
  if (mPass == nullptr) {
    return EffectResult::NotAttached;
  }
  return mPass->setParameter("colorAdjust",
    EffectVec4{ .x = brightness, .y = contrast, .z = saturation, .w = hueDegrees });
}

EffectResult VideoLayoutPass::setCrop(const float left, const float top, const float right,
    const float bottom) {
  if (mPass == nullptr) {
    return EffectResult::NotAttached;
  }
  const float x0 = std::clamp(left, 0.0f, 0.999f);
  const float y0 = std::clamp(top, 0.0f, 0.999f);
  const float x1 = std::clamp(right, x0 + 0.001f, 1.0f);
  const float y1 = std::clamp(bottom, y0 + 0.001f, 1.0f);
  return mPass->setParameter("crop", EffectVec4{ .x = x0, .y = y0, .z = x1, .w = y1 });
}

} // namespace coral
