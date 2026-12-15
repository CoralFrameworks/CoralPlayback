# CoralPlayback

The player framework. It turns a media item into a `MediaSource`, pulls samples from the renderers,
composes the video through the effect graph, burns subtitles, and drives audio playback. It is the
counterpart of Media3/ExoPlayer's player module: the playback engine and its media/effect adapter, not
the composition or export core of CoralCompose.

CoralPlayback depends on CoralCore (`core`, `event`, `utils`, `minilog`), CoralAudio (`audio`),
CoralMedia (`codec`, `media`, `datasource`, `extractor`), CoralGraphics (`graphics`, `effect`) and
CoralSubtitle (`subtitle`). It does not depend on CoralUI or CoralCompose.

The repository is both a standalone CMake project and the source of the playback library an
application links. Supported and unsupported capabilities are documented in
[docs/HLS.md](docs/HLS.md), [docs/DASH.md](docs/DASH.md),
[docs/SMOOTHSTREAMING.md](docs/SMOOTHSTREAMING.md) and [docs/DRM.md](docs/DRM.md).

## Layout

```
coral/playback/         public player, renderer, clock and output API (<coral/playback/...>)
coral/source/           MediaSource, MediaPeriod, Timeline and the progressive source
coral/selection/        track selection
coral/upstream/         allocation, loading and bandwidth adapters
coral/analytics/        the analytics collector and listener
src/details/            AvLivePlayer, the renderers, the effect graph and the layout pass
src/source/             the media-source implementation
src/selection/          the track-selection implementation
src/upstream/           the loading implementation
src/platform/           the platform bridges (Win32 window, Android surface, Apple IOSurface)
tests/                  the unit suites
examples/               the standalone platform demos (Cocoa on macOS, Win32 on Windows)
scripts/                the bootstrap tools that fetch the dependency repositories
```

`Player` is the platform-independent interface. `LivePlayer` is the implementation an application
creates: it builds the renderers for the selected tracks, owns the playback thread and exposes the
media source, subtitle, volume and event-listener API.

Interactive seeking is optimized for a dragged seek bar. `seekTo` coalesces high-frequency requests
to the newest position, and `setScrubbingModeEnabled(true)` lets a paused seek land on the previous
keyframe instead of decoding the whole group of pictures. `DecodeVideoRenderer` presents that
keyframe first, decodes through the group without presenting it, and then presents the first frame at
or after the target. The application leaves scrubbing mode and issues one final exact seek when the
pointer is released. See the "Paused scrubbing" section of the product README for the full pipeline.

Video presentation is the effect graph:

```
ProgressiveMediaSource -> DecodeVideoRenderer -> VideoFrameInputNode
    -> VideoLayoutPass -> SubtitleOverlayNode -> EffectOutputNode
```

The last step is platform-specific, and `VideoOutputNodeFactory` is the seam: the application hands
the player a `VideoSurface`, and the factory returns the `EffectOutputNode` that receives the composed
frames. The Windows bridge returns a swap-chain output; Android returns a surface output; macOS and
iOS return an IOSurface output (`AppleIOSurfaceOutputNode`) that Core Animation, Metal or a video
encoder consumes without a CPU copy. The Apple node also has a ring mode used by CoralPlayer: it
takes the producer slots of a CoralUI `FrameTexture`, writes each composed frame directly into the
next slot, and publishes that slot after submission; there is no post-graph copy. A host without a window (tests, export) can return
`ReadbackOutputNode` or `TextureOutputNode` instead.

Frame release is paced by `VideoFrameReleaseHelper`, the C++ counterpart of ExoPlayer's helper of the
same name. `DecodeVideoRenderer` smooths the release timestamp over the source frame cadence and
snaps it to the display's VSync when a `VsyncSampler` is installed through
`LivePlayer::setVideoFrameReleaseSampler`. A host with a display link (CoralUI exposes one through
`Window::vsyncSample`) should install its sampler; a headless host leaves it null and keeps the
timestamp smoothing without VSync alignment. The helper removes 1/4-refresh outliers and phase
drift, but it does not change the source rate: 25 fps on a 60 Hz display still needs a 2/3 refresh
pattern. A 50/100 Hz display mode or frame interpolation is required to remove that cadence. A UI
host can still use `FrameTexture::setDeferredPresentation()` and `presentLatest()` when it wants to
hold an early frame instead of publishing it immediately.

## Building

CoralPlayback is a standalone CMake project. Its dependency repositories are declared in `.gitmodules`
but are not part of this checkout, so fetch them first with the bootstrap tool for the host:

macOS / Linux:

```sh
./scripts/bootstrap.sh
```

Windows PowerShell:

```powershell
.\scripts\bootstrap.ps1
```

If the PowerShell execution policy blocks local scripts, run it through
`powershell -ExecutionPolicy Bypass -File .\scripts\bootstrap.ps1`.

The tool reads `.gitmodules` and, for every entry, clones the repository from its default remote branch
into the declared path. An existing checkout is updated with a fast-forward pull, and a detached
submodule checkout is switched back to the remote default branch. When a parent repository needs nested
repositories, the tool initializes those too (Minilog for CoralCore, zlib for libz and GoogleTest for
libgtest). Nested repositories that the dependencies mark as `update = none` are skipped by their own
recursive update, because this project supplies those targets itself. The tool is idempotent and stops
with an error instead of discarding local changes.

Because the checkouts follow the remote branches rather than the commits recorded by this repository,
the dependency directories are untracked; `.gitignore` excludes them.

The repositories it manages are:

| Path | Contents |
| --- | --- |
| `external/CoralCore` | `utils`, `core`, `event` and Minilog |
| `external/CoralAudio` | the audio graph and the platform audio stream |
| `external/CoralMedia` | codec, media, datasource, extractor and muxer |
| `external/CoralGraphics` | graphics, the RHI backends and the effect render graph |
| `external/CoralSubtitle` | the subtitle model and renderer |
| `third_party/libz` | zlib, used by the CoralMedia codec |
| `third_party/libyuv` | YUV conversion for the effect input |
| `third_party/libgtest` | GoogleTest for the test suites |

Requirements: Git, CMake 3.19 or newer and a C++20 compiler. macOS needs the Xcode command line tools
(Objective-C++ and the Metal/OpenGL SDKs), Linux needs the usual graphics/ALSA development packages
for the frameworks it links, and Windows needs Visual Studio with the C++ workload.

The standalone build is three steps:

```sh
# 1. Configure the project
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release

# 2. Build the library, the tests and the demo
cmake --build build

# 3. Run the tests
cmake --build build --target check
# or select the suite in CTest
ctest --test-dir build -R test_playback_source --output-on-failure
```

On macOS, with the Xcode command line tools, the default generator works:

```sh
cmake -S . -B build -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j8
cmake --build build --target check
```

The CMake target is `playback` and the artifact is `coral-playback`: the default build produces
`libcoral-playback.a`, and `-DBUILD_SHARED_LIBS=ON` produces `libcoral-playback.dylib` (`.so` on Linux,
`coral-playback.dll` with an import library on Windows). `cmake --install` writes the library to `lib/`
(the DLL to `bin/`) and the public headers to `include/coral/...`, so a client compiles against
`<coral/playback/...>` with `include/` on its header path.

The configure locates the shared third-party tree itself, in this order, and uses the first candidate
that has the wrapper it needs:

1. `third_party/` — a standalone checkout (and what CLion sees first);
2. `../../third_party` — the application tree, two levels above `frameworks/CoralPlayback`;
3. `external/CoralMedia/third_party`, `external/CoralCore/third_party` and
   `external/CoralGraphics/third_party` — the copies the framework submodules carry.

`-DCORAL_SHARED_THIRD_PARTY_DIR=<directory>` overrides the search; the directory has to contain
`libgtest/coral`, `libz/coral` and `libyuv`.

When CoralPlayback is added to an application as a subproject, the application provides CoralCore,
CoralAudio, CoralMedia, CoralGraphics, CoralSubtitle and the third-party targets first; the
`NOT TARGET` guards in the root `CMakeLists.txt` then skip the submodules and no dependency is
configured twice. The tests and the demo are built only when CoralPlayback is the top-level project.

### CLion and other IDEs

Run `scripts/bootstrap.sh` (or `scripts/bootstrap.ps1` on Windows) once, then open the repository root
in CLion as a CMake project. The configure reports the tree it picked:

```
-- CoralPlayback third-party tree: /path/to/CoralPlayback/third_party
```

If GoogleTest is missing, the configure does not stop: it prints a warning and builds the library
without the tests, so an incomplete IDE checkout can still be used. Use `-DCORAL_BUILD_TESTS=OFF` in
the CLion CMake profile when the tests are not wanted at all.

## Thumbnails

`ThumbnailProvider::create(url, maxWidth, maxHeight)` is the portable entry point for a seek-preview
thumbnail. On Windows it is backed by the Media Foundation source reader and on macOS/iOS by
AVFoundation's `AVAssetImageGenerator`; the caller includes no platform header and has no
`#if defined(_WIN32)` branch. The platform provider answers files its decoder handles.

The fallback is FFmpeg. When the CoralMedia checkout this repository links was configured with
`-DCORAL_SUPPORTS_FFMPEG=ON`, its `ffcodec` module and the prebuilt FFmpeg package are part of the
`coral-media` library, and CoralPlayback compiles `FfmpegThumbnailProvider` against them and composes
it with the platform provider through `FallbackThumbnailProvider`: a container, codec or file the
platform cannot decode is answered by FFmpeg instead. A CoralMedia without FFmpeg gets the empty
implementation of `FfmpegThumbnailProvider`; on a host that also has no platform service the factory
returns `NullThumbnailProvider`, which completes each request without a frame. The callback therefore
always runs, and a host can install the returned provider directly or wrap it in
`CachingThumbnailProvider`.

```cmake
# The FFmpeg fallback, when the CoralMedia tree has the prebuilt package under third_party/ffmpeg.
cmake -S . -B build -DCORAL_SUPPORTS_FFMPEG=ON
```

## macOS

The playback core is portable; the pieces that differ are the output node, the audio stream and the
decoder, each supplied by the framework below CoralPlayback:

- **Decoder and demuxer** — CoralMedia uses VideoToolbox and AudioToolbox through its Darwin codec and
  extractor, so H.264/AAC in MP4 plays with the platform decoders.
- **Audio output** — CoralAudio's Core Audio (AUHAL) backend opens the default output device. It
  converts between the media format and the device format, so a 44.1 kHz track plays on a 48 kHz
  device. `CORAL_COREAUDIO_DEVICE=<name or UID>` selects a device. The player builds the audio
  renderer by default; `LivePlayer::Configuration::audioEnabled` lets a video-only host leave the
  device alone instead. The demo's headless `--output` mode does that unless `--audio` is passed.

  The macOS audio decoder returns the queued remainder of an AAC track in one buffer. The audio sink
  holds one second, so a renderer that wrote that buffer whole had it rejected and retried forever:
  playback stayed in `BUFFERING` and the position never moved. `DecodeAudioRenderer` now splits an
  output buffer into sink-sized chunks, which is also what makes it independent of the output
  granularity of any decoder. `check-audio` exercises this path end to end.
- **Video output** — the library provides the platform bridges for Win32, Android and Apple. On macOS
  and iOS an `AppleIOSurface` is the output target: `AppleVideoOutputNodeFactory` turns it into the
  graph's `AppleIOSurfaceOutputNode`, which copies the composed frame into the surface on the GPU.
  The host then presents that surface without a readback.
- **Video input** — `DecodeVideoRenderer` never inspects a platform frame. It hands each decoded
  `AVPixelBuffer` to a `VideoFrameSink`, and the platform implementation converts or publishes it.
  A `VideoEffectInput` aggregates the graph's input node, the decoder surface and the sink (plus an
  optional platform graphics context) so the host has one entry point. The default CPU sink
  (`CpuVideoFrameSink`) converts I420/NV12 planes and uploads them through `VideoFrameInputNode`;
  Android adds a pull-model SurfaceTexture sink that only releases the codec buffer while
  `AndroidSurfaceTextureInputNode` samples the texture on the render thread. Apple's
  `AppleVideoInput::createZeroCopyInput` aggregates `AppleHardwareVideoSurface`,
  `AppleVideoFrameSink` and `AppleIOSurfaceInputNode`. On Metal the sink asks the decoder for NV12
  through `MediaFormat::processFormat`; the input node imports the two planes and converts them in
  one GPU pass, so the decoder's own IOSurface is submitted without a CPU copy. On OpenGL/ES the
  sink asks for BGRA and the decoder performs the YUV-to-RGB conversion. The conversion ring remains
  only for a decoder that ignores the request, or for HDR NV12.

The standalone configure enables Objective-C++ before the dependencies are added, which is what the
Darwin sources of CoralCore, CoralMedia and CoralSubtitle need. CoralGraphics' Metal frame clock uses
`CADisplayLink`, declared from macOS 14, so pass `-DCMAKE_OSX_DEPLOYMENT_TARGET=14.0` if the configure
warns about an older target.

## Windows

The playback core is the same; the platform pieces below it are the WMF, WASAPI and D3D/RHI ones:

- **Decoder and demuxer** — CoralMedia reads the container with its built-in extractors and decodes
  H.264/AAC with the Windows Media Foundation transforms. Given a `WindowsHardwareVideoSurface`, the
  decoder opens a Media Foundation DXGI device manager on the application's `ID3D11Device` and returns
  D3D11 textures instead of copying the planes to system memory. HEVC Main10 HDR10/HLG clips decode
  through the platform HEVC transform, but the output is already 8-bit NV12 and CoralPlayback has no
  HDR tone mapping on Windows yet: the picture is the raw HDR-to-8-bit conversion (flat colours)
  rather than an SDR tone map. The zero-copy input refuses HDR sources for now: the hardware
  transform renegotiates its output to P010, which the D3D11 sink does not sample yet, so the demo
  starts those on the CPU input. Tone mapping and P010 zero-copy are follow-ups.
- **Audio output** — CoralAudio's WASAPI backend opens the default output device and converts between
  the media and device formats. `LivePlayer::Configuration::audioEnabled` lets a video-only host leave
  the device alone; the demo's headless `--output` mode does that unless `--audio` is passed.
- **Video output** — `Win32WindowSurface` wraps the application's `HWND` and
  `WindowsVideoOutputNodeFactory` turns it into the graph's `WindowsSwapChainOutputNode`, which
  presents into the window through the RHI (OpenGL through the window's WGL context, Vulkan through
  `VK_KHR_win32_surface`). A host that composites the video itself uses `Win32TextureSurface` +
  `WindowsTextureOutputNodeFactory` instead: the node renders into a ring of shared D3D11 textures and
  `Win32VideoFrameSource` imports the current one into the UI device.
- **Video input** — `WindowsVideoInput::createCpuInput` is the default: `CpuVideoFrameSink` over
  `VideoFrameInputNode`, the same upload input the macOS `--cpu` demo uses. Media Foundation still
  decodes in hardware when the machine has a hardware transform; without a `HardwareVideoSurface` it
  copies the picture into system memory. `WindowsVideoInput::createZeroCopyInput` is the experimental
  GPU path: the decoder's NV12 textures are converted to BGRA on the GPU with a `ID3D11VideoProcessor`
  and `WindowsD3D11InputNode` imports the shared texture into the engine's Vulkan device (the OpenGL
  backend falls back to a staging upload inside the node). No decoded pixel visits the CPU, and the
  frame carries its media timestamp through the graph. It is not the default yet because the Media
  Foundation transform can deliver a frame before the driver's GPU write into its surface has
  completed, and it exposes no fence for that write; roughly one frame in ten can arrive torn.

A host that uses the zero-copy path owns the `ID3D11Device`: it must be created with
`D3D11_CREATE_DEVICE_VIDEO_SUPPORT` (Media Foundation's device manager requires it) and with
multi-thread protection, and it has to outlive the player. `WindowsVideoDevice::create()` creates such
a device for a host that has none; a host that already renders with Direct3D 11 passes its own device
to `WindowsVideoInput::createZeroCopyInput`.

## Tests

The suites live in `tests/` and are built only for a top-level configure. The repository no longer
ships the media fixtures the tests decode: `assets/` was removed to avoid redistributing copyrighted
media. Running the tests that decode media therefore requires a local fixture directory: point
`CORAL_TEST_DATA_DIR` at a directory with the same layout at configure time. Tests that need a media
file skip when the directory is missing:

```sh
cmake -S . -B build -DCORAL_TEST_DATA_DIR=/absolute/path/to/local/assets
cmake --build build --target check
```

That directory must contain the fixture names the suites look for:

```
video/video720p_5s.mp4          source playback, seeks, merge and subtitle side-loading
subtitle/sample.srt             English side-loaded cues
subtitle/sample_zho.srt         Chinese side-loaded cues
video/multi_audio_5s.mp4        switching between audio tracks and audio renderers
video/android-screens-lavf-56.36.100-aac-avc-main-1280x720.mkv  H.264/AAC effect playback
image/image.png                 image playback
subtitle/srt.mkv                embedded SubRip text
subtitle/ass.mkv                embedded ASS
subtitle/pgs.mkv                embedded PGS
video/forced_subtitle_5s.mkv    forced-subtitle flag
video/pgs_subtitle_5s.mkv       PGS bitmap cues
video/vobsub_subtitle_5s.mkv    VobSub bitmap cues
video/hls_ts_segment.ts         HLS MPEG-TS chunk
video/pgs_multi_window_5s.mkv   PGS compositing cases
video/pgs_overlap_5s.mkv
video/pgs_alpha_5s.mkv
video/pgs_alpha_layers_5s.mkv
video/pgs_alpha_three.mkv
video/pgs_alpha_crop.mkv
video/pgs_alpha_four.mkv
video/pgs_alpha_palette_5s.mkv
video/pgs_alpha_crop_palette_5s.mkv
video/pgs_six_crops.mkv
video/pgs_multi_palette_5s.mkv
```

A test whose fixture is not present skips rather than fails, and its skip message names the missing
file and the variable. Without `CORAL_TEST_DATA_DIR` the suites still build and run the cases that
need no media. The tests that need CoralGraphics' Lottie and font resources still compile in the
CoralGraphics checkout path. A few cases can take a file directly at run time instead of the tree:
`CORAL_SCRUB_TEST_MEDIA` names a seekable video for the paused-seek suite, `CORAL_MULTI_AUDIO` a
two-audio-track MP4, and `CORAL_HDR_ASSET` an HDR10/PQ file.

```sh
cmake --build build --target check
# the audio path opens an output device, so it is a separate check
cmake --build build --target check-audio
# or select the suites in CTest
ctest --test-dir build -R test_playback_source --output-on-failure
ctest --test-dir build -R test_playback_audio --output-on-failure
# or one binary with GoogleTest's filters
./build/tests/test_playback_source --gtest_filter='MergePlayer.*'
./build/tests/test_playback_source --gtest_filter='AudioPlaybackTest.*'
./build/tests/test_playback_source --gtest_filter='Apple*'
```

`check` runs the suites that do not need an audio device. `check-audio` runs the two
`AudioPlaybackTest` cases: one drives the progressive source, the Darwin audio decoder and the Core
Audio sink through the whole five-second track; the other seeks inside it and verifies the audio
clock follows.

A plain `ctest` also lists the test cases the dependency trees register. Their executables are
`EXCLUDE_FROM_ALL` and are not built by this project, so CTest reports them as "Not Run"; the `check`
targets and the `-R` filters run only CoralPlayback's suites.

The GPU-backed cases (the effect graph and the layout pass) start a real device. On a host where the
Metal device cannot be created they skip with the engine's diagnostics instead of failing. The Apple
cases (`Apple*`) create a real `IOSurface`, bind it through `AppleVideoOutputNodeFactory`, render a
frame into it and play the fixture through it; they take the same skip when the device is missing.

## Examples

`examples/` is a separate project that links the framework through its public API. It is configured on
its own, or added by a top-level configure of this repository:

```sh
cmake -S examples -B build-demo -DCMAKE_BUILD_TYPE=Release
cmake --build build-demo
./build-demo/video_player_demo clip.mp4
```

The top-level configure builds the same target at `build/examples/video_player_demo`; the standalone
project above keeps it in `build-demo/`. The repository does not ship a media file, so the demo
requires a local video on the command line. It is built on macOS, where the window is Cocoa, and on
Windows, where it is Win32:

```sh
./build-demo/video_player_demo clip.mp4                     # windowed, plays to the end
./build-demo/video_player_demo clip.mp4 --size 1280x720
./build-demo/video_player_demo clip.mp4 --frames 120        # stop after 120 presented frames
./build-demo/video_player_demo clip.mp4 --cpu               # CPU plane fallback
./build-demo/video_player_demo clip.mp4 --output frames --frames 30   # headless PNGs
./build-demo/video_player_demo clip.mp4 --no-audio          # video only, no output device
./build-demo/video_player_demo clip.mp4 --mute              # keep the device, at zero volume
```

On Windows the executable is `video_player_demo.exe` and the same options apply; `--size` is the
window's client area. The demo uploads the decoder's planes by default; `--zero-copy` selects the
experimental shared-texture path (subject to the Media Foundation completion caveat above), and the
demo falls back to the upload automatically when the decoder cannot produce textures on the host.

The windowed demo plays the sound track by default; `--no-audio` builds no audio renderer, so it
also runs on a machine without an output device. On macOS it uses the zero-copy Apple sink unless
`--cpu` asks for the plane upload; on Windows it uses the plane upload unless `--zero-copy` asks for
the shared D3D11 texture path. `--output` is headless and leaves the audio off unless `--audio` is
passed. The macOS window presents the output IOSurface through a layer-backed view and updates it on
every frame the effect graph commits; the Windows window is the target of the effect graph's swapchain
and the picture is presented there directly. Esc/Q or closing the window ends either form. With
`--output <dir>` the demo writes `frame_00001.png` per sampled presentation position, without opening
a window, so a build machine can verify that decoding, composition and the video output produced
pixels (macOS reads the IOSurface back; Windows uses `ReadbackOutputNode` for that run):

```sh
./build-demo/video_player_demo clip.mp4 --output /tmp/coral-frames --frames 5
```

A project that consumes CoralPlayback as a submodule does not get the example executable: the root
`CMakeLists.txt` adds `examples/` only when it is the top-level project. See
[examples/README.md](examples/README.md) for what the demo verifies.

## License

Apache License 2.0; see [LICENSE](LICENSE).
