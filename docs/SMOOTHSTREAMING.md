# SmoothStreaming support

## Supported

- Clear VOD.
- Clear live playback through the stable live path.
- Per-fragment VOD chunks with initialization data and per-chunk extractor seek.
- Multiple quality levels and quality switching.
- Multiple stream groups (video, audio, text) in one period.
- TTML text.
- Live fragment queue and manifest refresh.

## Not supported

- PlayReady or any protected SmoothStreaming content.
- The removed legacy `SsMediaPeriod`.
- Experimental multi-stream live mode.
