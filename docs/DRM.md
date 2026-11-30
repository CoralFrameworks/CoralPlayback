# DRM support

## Supported

- HLS AES-128 segment encryption.
- DASH ClearKey.
- Clear DASH, HLS and SmoothStreaming playback.
- `DrmSessionManagerProvider` as the platform integration point for future DRM backends.

## Not supported

- PlayReady protected DASH.
- PlayReady protected SmoothStreaming.
- Widevine on any protocol.
- HLS `SAMPLE-AES` / `SAMPLE-AES-CTR`.
- HLS FairPlay (not supported by ExoPlayer either).
- Protected playback through the Windows CDM / Media Engine path.

## Why protected playback is disabled

The clear paths are verified by unit tests and real-stream gates. Protected playback is disabled
because the Windows protected-media path is not reliable in this codebase yet:

- Protected MP4 through the Windows Media Engine backend worked in local experiments, but protected
  DASH crashed in the Windows PlayReady/CDM path.
- Media Engine and `AdaptiveMediaSource` could identify a Smooth manifest and its video/duration,
  but playback position stayed at zero in the Win32/console host.
- `MediaPlayerElement` is a UWP XAML control; WinUI 3 protected-media support is incomplete, and
  hosting it in the custom CoralUI layer tree would require a separate XAML Island or platform
  video layer.
- Supporting protected video would require a platform-owned secure video surface; it cannot be
  treated as a normal CoralUI texture.

Until a platform secure video path is implemented and gated, unsupported protected content fails
instead of falling back to legacy adapters. Clear and ClearKey playback remain the supported scope.
