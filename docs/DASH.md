# DASH support

## Supported

- `MPD` parsing with `Period`, `AdaptationSet` and `Representation` hierarchy.
- Multi-period playback.
- Clear and ClearKey protected content.
- `SegmentTemplate`, `SegmentList` and `SegmentBase`.
- `SegmentTimeline`, `$Number$`, `$Time$`, `$Bandwidth$`, `$RepresentationID$`.
- Byte ranges and ranged CMAF chunks.
- Multi-representation ABR selection.
- Live manifests and per-AdaptationSet live append.
- `BaseURL` alternatives and exclusion after load failures.
- `Location` following on refreshes.
- `ProgramInformation`.
- `EventStream` / `EventSampleStream` text tracks and EMSG dispatch.
- Multi-stream periods containing video, audio and text.

## Not supported

- PlayReady or Widevine protected DASH.
- Any non-ClearKey DRM scheme.
- Legacy `HlsSampleStreamWrapper` fallback; unsupported DRM fails instead.
