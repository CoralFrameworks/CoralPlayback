# HLS support

## Supported

- Media playlists and multivariant playlists.
- MPEG-TS and fragmented MP4 (CMAF) VOD.
- MPEG-TS live and fMP4 live through the chunk core.
- Master playlists with video, audio and WebVTT subtitle renditions.
- AES-128 segment encryption.
- `EXT-X-MAP`, `EXT-X-BYTERANGE`, `EXT-X-GAP`, `EXT-X-DISCONTINUITY`,
  `EXT-X-DISCONTINUITY-SEQUENCE`, `EXT-X-PROGRAM-DATE-TIME`.
- `EXT-X-DEFINE` and `EXT-X-DEFINE:IMPORT`.
- `EXT-X-START`.
- `EXT-X-DATERANGE`, `EXT-X-VERSION`, `EXT-X-I-FRAMES-ONLY` metadata.
- Low-latency tags (`EXT-X-PART-INF`, `EXT-X-PART`, `EXT-X-PRELOAD-HINT`,
  `EXT-X-SERVER-CONTROL`, `EXT-X-SKIP`, `EXT-X-RENDITION-REPORT`).
- Content steering.
- Primary, redundant and stale playlist tracker paths.
- Discontinuity timestamp adjustment.

## Not supported

- `SAMPLE-AES` / `SAMPLE-AES-CTR` decryption.
- FairPlay.
- HLS PlayReady or Widevine protected playback.
- Whole-file or legacy `HlsPeriodMediaSource` fallback; unsupported playlists fail instead.
- Unrecognized segment containers that are not TS, fMP4/MP4 or WebVTT.
