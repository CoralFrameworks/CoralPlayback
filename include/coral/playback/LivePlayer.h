/*
 * Copyright (C) 2022 The Coral Project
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
#ifndef CORAL_PLAYBACK_LIVE_PLAYER_H
#define CORAL_PLAYBACK_LIVE_PLAYER_H

#include <coral/playback/PlatformPlaybackBackend.h>
#include <coral/playback/Player.h>
#include <coral/playback/LottieOverlay.h>
#include <coral/playback/VideoFrameSink.h>

#include <coral/source/MediaItem.h>

#include <functional>
#include <memory>
#include <string>

namespace coral {

class VideoOutputNodeFactory;
class EffectEngine;
class VideoSurface;

/**
 * LivePlayer offers a playback interface for playback that's sufficient for the
 * implementation of playback controllers and playback user interfaces.
 */
class VsyncSampler;

class LivePlayer : public Player {
public:
  /**
   * The renderers a player is built with.
   *
   * <p>A video preview that does not want to open an audio device disables `audioEnabled`; the
   * player then runs the remaining renderers on its standalone clock. `create()` still builds every
   * renderer by default, so an application that wants sound does not have to configure anything.
   */
  struct Configuration {
    /** Build the audio renderer and open an output device. */
    bool audioEnabled = true;
    /** Output endpoint id from CoralAudio's enumerateAudioOutputDevices(); empty uses default. */
    std::string audioDeviceId;
    /**
     * How many audio renderers to build.
     *
     * <p>The default is one. A caller that wants a renderer per audio track can ask for more; only
     * the renderer that owns the selected track is enabled, so the extra ones are prepared but do
     * not output simultaneously.
     */
    int audioRendererCount = 1;
    /** Build the video renderer. */
    bool videoEnabled = true;
    /** Build the still-image renderer. */
    bool imageEnabled = true;
    /** Build the text renderer that delivers cues. */
    bool textEnabled = true;
    /** Build the metadata renderer. */
    bool metadataEnabled = true;
  };

  /**
   * Creates a newly LivePlayer with url
   *
   * @param url the url to playback
   * @param configuration the renderers to build
   * @return a newly LivePlayer
   */
  static std::unique_ptr<LivePlayer> create(const std::string& url);
  static std::unique_ptr<LivePlayer> create(const std::string& url,
                                            const Configuration& configuration);

  /** Creates a player for an item and side-loads the subtitle files it names. */
  static std::unique_ptr<LivePlayer> create(const std::shared_ptr<MediaItem>& mediaItem);
  static std::unique_ptr<LivePlayer> create(const std::shared_ptr<MediaItem>& mediaItem,
                                            const Configuration& configuration);

  /** Creates a player whose item is turned into a source by @p factory. */
  static std::unique_ptr<LivePlayer> create(const std::shared_ptr<MediaItem>& mediaItem,
                                            const Configuration& configuration,
                                            const std::shared_ptr<MediaSourceFactory>& factory);

  /**
   * Installs the display VSync source used by the video renderer's release helper.
   *
   * <p>A UI that has a platform display link passes its sampler here; a headless player leaves it
   * null and keeps the timestamp smoothing without VSync snapping.
   */
  void setVideoFrameReleaseSampler(std::shared_ptr<VsyncSampler> sampler);

  /** Creates a player through a platform-owned pipeline, or null when the backend declines. */
  static std::unique_ptr<LivePlayer> create(const std::shared_ptr<MediaItem>& mediaItem,
                                            const Configuration& configuration,
                                            const std::shared_ptr<PlatformPlaybackBackend>& backend);

  explicit LivePlayer(std::unique_ptr<Player> player) noexcept;

  ~LivePlayer() override;

  /**
   * Enables the EffectEngine video path.
   *
   * <p>Must be called before `prepare()`. The graph starts headless and waits for
   * `setOutputSurface`; the factory turns the platform surface into an output node. Passing null
   * keeps the graph headless (tests/readback).
   */
  void enableVideoEffectPipeline(const std::shared_ptr<VideoOutputNodeFactory>& factory = nullptr);

  /**
   * Enables the pipeline with an aggregated platform input.
   *
   * <p>The input carries the graph's input node, the decoder surface that feeds it, the
   * `VideoFrameSink` that adapts decoded frames to the platform input, and an optional platform
   * graphics context. This is the zero-copy entry point: an Android host passes a SurfaceTexture
   * node and the Java `Surface` wrapper; a future Apple/Windows sink passes its hardware surface.
   *
   * <p>A host that keeps the CPU fallback can omit the sink when `inputNode` is a
   * `VideoFrameInputNode`, or use the factory-only overload above.
   */
  void enableVideoEffectPipeline(const std::shared_ptr<VideoOutputNodeFactory>& factory,
      const VideoEffectInput& input);

  [[nodiscard]] bool isVideoEffectPipelineEnabled() const;

  /** The effect engine when the pipeline is enabled, or null otherwise. */
  [[nodiscard]] std::shared_ptr<EffectEngine> getEffectEngine() const;

  /** True when the effect graph currently composites burned-in subtitles. */
  [[nodiscard]] bool isSubtitleOverlayActive() const;

  /** Adds a pre-rendered Lottie overlay to the effect graph. Requires the effect pipeline. */
  bool addLottieOverlay(const LottieOverlayConfig& config);

  /** Removes every Lottie overlay from the effect graph. */
  void clearLottieOverlays();

  /**
   * Sets the surface to be used as the sink for the video portion of the media. The platform
   * surface is translated by a `VideoOutputNodeFactory`; an Android window, a Win32 `HWND` and an
   * Apple `IOSurface` all arrive here.
   *
   * @param surface the output surface.
   */
  void setOutputSurface(const std::shared_ptr<VideoSurface>& surface) override;
  void setVideoFrameSink(const std::shared_ptr<VideoFrameSink>& sink) override;

  /**
   * Sets video scaling mode. To make the target video scaling mode effective during playback, this
   * method must be called after data source is set. If not called, the default video scaling mode
   * is VIDEO_SCALING_MODE_SCALE_TO_FIT.
   * @param mode target video scaling mode.
   */
  void setVideoScalingMode(int mode) override;

  void setVideoScaleMode(VideoScaleMode mode) override;

  [[nodiscard]] VideoScaleMode getVideoScaleMode() const override;

  void setVideoMirror(bool horizontal, bool vertical) override;

  void setVideoRotation(int degrees) override;

  [[nodiscard]] int getVideoRotation() const override;

  void setVideoColorAdjustments(const VideoColorAdjustments& adjustments) override;

  [[nodiscard]] VideoColorAdjustments getVideoColorAdjustments() const override;

  void setAudioEqualizerBandGains(const std::vector<float>& gainsDb) override;

  [[nodiscard]] std::vector<float> getAudioEqualizerBandGains() const override;

  void setLoudnessNormalizationEnabled(bool enabled) override;

  [[nodiscard]] bool isLoudnessNormalizationEnabled() const override;

  void setAudioBalance(float balance) override;

  [[nodiscard]] float getAudioBalance() const override;

  [[nodiscard]] bool isCurrentMediaItemLive() const override;

  [[nodiscard]] bool isCurrentMediaItemSeekable() const override;

  void setVideoCrop(const VideoCropRect& crop) override;

  [[nodiscard]] VideoCropRect getVideoCrop() const override;

  void setTextOutput(const std::shared_ptr<TextOutput>& output) override;

  [[nodiscard]] Tracks getCurrentTracks() const override;

  [[nodiscard]] VideoFrameOutput getVideoFrameOutput() const override;

  /**
   * Observes every frame the effect graph renders, on the graph's render thread.
   *
   * <p>The callback is the presentation-side counterpart of `getVideoFrameOutput`: a host that
   * consumes the surface on its own thread does not have to poll the single latest-frame slot and
   * lose frames when its UI tick is slower than the graph. The callback runs after the frame's GPU
   * submission; `VideoFrameOutput::fence` signals when the surface may be sampled. It must return
   * quickly and must not call back into the player's UI-facing methods.
   *
   * <p>Passing an empty callback unregisters the observer. A frame that was already being
   * dispatched when the callback was cleared may still invoke the old callback.
   */
  void setVideoFrameListener(std::function<void(const VideoFrameOutput&)> listener);

  [[nodiscard]] VideoColorInfo getVideoColorInfo() const override;

  [[nodiscard]] std::vector<Chapter> getChapters() const override;

  [[nodiscard]] std::vector<AudioRendererStats> getAudioRendererStats() const override;

  [[nodiscard]] std::vector<VideoRendererStats> getVideoRendererStats() const override;

  [[nodiscard]] uint64_t getAudioRendererSwitchCount() const override;

  void setThumbnailProvider(std::shared_ptr<ThumbnailProvider> provider) override;

  [[nodiscard]] std::shared_ptr<ThumbnailProvider> getThumbnailProvider() const override;

  void requestThumbnail(int64_t positionUs, ThumbnailProvider::Callback callback) override;

  void prefetchThumbnail(int64_t positionUs) override;

  void prefetchThumbnails(int64_t startUs, int64_t endUs, int64_t stepUs) override;

  void cancelThumbnailPrefetch() override;

  void setPreferredAudioLanguage(const std::string& language) override;

  [[nodiscard]] std::string getPreferredAudioLanguage() const override;

  [[nodiscard]] std::string getPreferredTextLanguage() const override;

  void setPreferredTextRoleFlags(int roleFlags) override;

  [[nodiscard]] int getPreferredTextRoleFlags() const override;

  void setSelectUndeterminedTextLanguage(bool select) override;

  [[nodiscard]] bool getSelectUndeterminedTextLanguage() const override;

  void selectTrack(int rendererIndex, int groupIndex, int trackIndex) override;

  void clearTrackSelection(int rendererIndex) override;

  /**
   * Sets the preferred language of the selected subtitle track, or clears it with an empty string.
   *
   * <p>When @p selectUndetermined is true, a text track whose language is unknown is still a
   * candidate; that is what makes an ASS/SSA track without a language tag selectable.
   */
  void setPreferredTextLanguage(const std::string& language, bool selectUndetermined = true);

  void setSubtitleEnabled(bool enabled) override;

  [[nodiscard]] bool isSubtitleEnabled() const override;

  /**
   * Loads a standalone subtitle file (SRT, ASS/SSA or WebVTT) and shows its cues over the video.
   *
   * <p>This is the side-load path for an application that has a subtitle file next to the media.
   * The format is inferred from @p path unless @p mimeType is given.
   */
  void setSubtitleFile(const std::string& path, const std::string& mimeType = "");

  /** Shifts embedded and side-loaded subtitle cues; positive values show them later. */
  void setSubtitleDelayUs(int64_t delayUs) override;
  void setAudioDelayUs(int64_t delayUs) override;

  [[nodiscard]] std::shared_ptr<TextOutput> getTextOutput() const override;

  void setMetadataOutput(const std::shared_ptr<MetadataOutput>& output) override;

  [[nodiscard]] std::shared_ptr<MetadataOutput> getMetadataOutput() const override;

  void setSubtitleRenderMode(SubtitleRenderMode mode) override;

  [[nodiscard]] SubtitleRenderMode getSubtitleRenderMode() const override;

  /**
   * Clears the playlist, adds the specified {@link MediaItem} and resets the position to
   * the default position.
   *
   * To replace a media item (possibly seamlessly) without clearing the playlist, use {@link
   * #replaceMediaItem}.
   *
   * @param playerItem The new {@link MediaItem}.
   */
  void setMediaItem(const std::shared_ptr<MediaItem>& playerItem) override;

  /**
   * Sets the factory that turns the media items into media sources. It has to be set before the
   * item is set, because the item's source is created from the factory that is installed then.
   */
  void setMediaSourceFactory(const std::shared_ptr<MediaSourceFactory>& factory) override;

  /**
   * Prepares the player for playback
   */
  void prepare() override;

  /**
   * Returns the current playback state of the player.
   *
   * @return The current playback state.
   */
  [[nodiscard]] const State& getPlaybackState() const override;

  /**
   * Returns the message of the source error that stopped playback, or an empty string when playback
   * has not been stopped by one.
   *
   * @return The playback error message, or an empty string.
   */
  [[nodiscard]] const std::string& getPlaybackErrorMessage() const override;

  /**
   * Indicates whether the MediaPlayer is playing.
   */
  [[nodiscard]] bool isPlaying() const override;

  /**
   * Starts or resumes playback. If playback had previously been paused, playback will continue
   * from where it was paused. If playback had been stopped, or never started before, playback
   * will start at the beginning.
   */
  void play() override;

  /**
   * Pauses playback. Call start() to resume.
   */
  void pause() override;

  /**
   * Stops playback after playback has been started or paused.
   */
  void stop() override;

  /**
   * Releases the player. This method must be called when the player is no longer required. The
   * player must not be used after calling this method.
   */
  void release() override;

  [[nodiscard]] bool releaseWithTimeout(int64_t timeoutMs) override;

  /**
   * Sets whether playback should proceed when {@link getPlaybackState()} == {@link STATE_READY}.
   *
   * If the player is already in the ready state then this method pauses and resumes playback.
   *
   * @param playWhenReady Whether playback should proceed when ready.
   */
  void setPlayWhenReady(bool playWhenReady) override;

  /**
   * Whether playback will proceed when {@link getPlaybackState()} == {@link STATE_READY}.
   */
  [[nodiscard]] bool getPlayWhenReady() const override;

  /**
   * Sets the {@link RepeatMode} to be used for playback.
   *
   * @param mode The repeat mode.
   */
  void setRepeatMode(RepeatMode mode) override;

  /**
   * Returns the current {@link RepeatMode} used for playback.
   */
  [[nodiscard]] const RepeatMode& getRepeatMode() const override;

  void setShuffleModeEnabled(bool enabled) override;

  [[nodiscard]] bool getShuffleModeEnabled() const override;

  /**
   * Whether the player is currently loading the source.
   */
  [[nodiscard]] bool isLoading() const override;

  /**
   * Seeks to a position specified in microseconds in the current {@link MediaItem}.
   *
   * @param positionUs The seek position in the current {@link MediaItem}
   */
  void seekTo(int64_t positionUs) override;

  /**
   * Seeks to the default position of the current {@link MediaItem}.
   */
  void seekToDefaultPosition() override;

  /**
   * Enables or disables scrubbing mode.
   *
   * <p>While enabled and paused, a position seek may land on a close keyframe at or before the target
   * instead of decoding every group of pictures up to it, so a dragged seek bar updates the picture
   * quickly. Leave the mode and call {@link #seekTo} for the exact final position when the drag ends.
   */
  void setScrubbingModeEnabled(bool enabled) override;

  /**
   * Attempts to set the playback parameters. Passing {@link Parameters()} resets the
   * player to the default, which means there is no speed or pitch adjustment.
   *
   * @param playbackParameters The playback parameters.
   */
  void setPlaybackParameters(const Parameters& playbackParameters) override;

  /**
   * Returns the currently active playback parameters.
   */
  [[nodiscard]] const Parameters& getPlaybackParameters() const override;

  /**
   * Gets the current playback position.
   *
   * @return the current position in microseconds
   */
  [[nodiscard]] int64_t getCurrentPositionUs() const override;

  [[nodiscard]] int64_t getBufferedPositionUs() const override;

  [[nodiscard]] std::vector<BufferedRange> getBufferedRanges() const override;

  /**
   * Gets the duration of the file.
   * @return the duration in microseconds, if no duration is available (for example, if streaming
   * live content), -1 is returned.
   */
  [[nodiscard]] int64_t getDurationUs() const override;

  /**
   * Indicates whether the player is looping or non-looping.
   * 
   * @return true if the player is currently looping, false otherwise
   */
  [[nodiscard]] bool isLooping() const {
    return getRepeatMode() == RepeatMode::REPEAT_MODE_ALL;
  }

  /**
   * Sets the player to be looping or non-looping.
   *
   * @param looping whether to loop or not
   */
  void setLooping(bool looping);

  /**
   * Returns the volume of the player.
   */
  [[nodiscard]] float getVolume() const override;

  /**
   * Sets the volume on this player.
   */
  void setVolume(const Volume& volume) override;

  /**
   * Returns the height of the video.
   *
   * @return If there is no video, or the height has not been determined yet, returns 0.
   */
  [[nodiscard]] int getVideoHeight() const override;

  /**
   * Returns the width of the video
   *
   * @return If there is no video, or the width has not been determined yet, returns 0.
   */
  [[nodiscard]] int getVideoWidth() const override;

  void addListener(const std::shared_ptr<EventListener>& listener) override;

  void removeListener(const std::shared_ptr<EventListener>& listener) override;

  void addMediaSourceEventListener(const std::shared_ptr<MediaSourceEventListener>& listener) override;

  void removeMediaSourceEventListener(
      const std::shared_ptr<MediaSourceEventListener>& listener) override;

  void addAnalyticsListener(const std::shared_ptr<AnalyticsListener>& listener) override;

  void removeAnalyticsListener(const std::shared_ptr<AnalyticsListener>& listener) override;

  [[nodiscard]] int getMediaItemCount() const override;

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItemAt(int index) const override;

  [[nodiscard]] int getCurrentMediaItemIndex() const override;

  [[nodiscard]] int getNextMediaItemIndex() const override;

  [[nodiscard]] int getPreviousMediaItemIndex() const override;

  void seekToMediaItem(int index) override;

  void seekToNextMediaItem() override;

  void seekToPreviousMediaItem() override;

  void addMediaItems(int index,
      const std::vector<std::shared_ptr<MediaItem>>& mediaItems) override;

  void removeMediaItems(int fromIndex, int toIndex) override;

  void moveMediaItems(int fromIndex, int toIndex, int newIndex) override;

  void clearMediaItems() override;

private:
  std::unique_ptr<Player> mImpl;
};

} // namespace coral

#endif // CORAL_PLAYBACK_LIVE_PLAYER_H
