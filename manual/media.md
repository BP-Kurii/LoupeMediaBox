# Video and audio

[← Manual](README.md)

- [Playing media](#playing-media)
- [The timeline: several media layers](#the-timeline-several-media-layers)
- [The control panel](#the-control-panel)
- [Time ranges](#time-ranges)
- [Speed, volume and repeat](#speed-volume-and-repeat)
- [Timeline preview](#timeline-preview)
- [Enhanced still frames](#enhanced-still-frames)
- [Hardware decoding](#hardware-decoding)
- [Your own control panel](#your-own-control-panel)
- [Saving animations](#saving-animations)
- [Playback events](#playback-events)

Video and audio need FFmpeg (see
[Getting started](getting-started.md#optional-programs-ffmpeg-and-ghostscript)). Animated
GIF, WebP and PNG play the same way without it.

![The media player demo with the built-in control panel](images/mediaplayer.png)

## Playing media

```cpp
box.layers.add().load("movie.mp4");
box.controlPanel.play();
box.controlPanel.currentTime = 42.5;      // seek (seconds)
box.controlPanel.nextFrame();             // pauses, one frame on
box.controlPanel.togglePlay();
```

```python
box.layers.add().load("movie.mp4")
box.controlPanel.play()
```

```csharp
Box.Layers.Add().Load("movie.mp4");
Box.ControlPanel.Play();
```

| Function | |
|---|---|
| `play()`, `pause()`, `togglePlay()` | |
| `stop()` | pause and go back to the start (of the first time range) |
| `nextFrame()`, `prevFrame()` | pause and step one frame, frame-exact |
| `isPlaying()`, `duration()` | |
| `currentTime` | the position in seconds; setting it seeks to that exact frame |

`controlPanel.autoPlay = true` starts playback when media is loaded.

Video frames are decoded on a worker thread. A 4K video plays in 4K: when the view shows it
smaller, the decoder already delivers smaller frames (saving CPU time); zooming in brings
back the full resolution at once, also while paused.

## The timeline: several media layers

All media layers of a box share **one timeline**. Each layer can start later:

```cpp
Layer& video = box.layers.add();
video.load("scene.mp4");
Layer& music = box.layers.add();
music.load("music.mp3");
music.delay = 2.0;       // starts 2 s after the timeline start
music.volume = 60;       // this layer's volume (0..100), mixed with controlPanel.volume
```

The duration is the latest end over all layers (delay + length). Seeking, time ranges and
repeat use this timeline. An audio-only layer has a transparent picture, so it can sit above
a picture (music with a cover picture). Videos with transparency (WebM VP9 with alpha, ProRes
4444, ...) show what is below them.

The media player demos have a "Layers" mode that loads several files at once, each with its
own delay.

## The control panel

The built-in control panel appears at the bottom when media is loaded. It fades in when the
mouse moves and fades out while playing.

![The control panel](images/controlpanel.png)

From left to right: play/pause, frame steps, the time range buttons, the timeline (click or
drag to seek, the wheel steps), the time, speed, repeat, volume and fullscreen.

| Setting | Default | Meaning |
|---|---|---|
| `enabled` | true | false: no built-in panel (the API still works) |
| `opacity` | 1.0 | |
| `autoHide` | true | fade out while playing when the mouse rests |
| `autoHideDelay` | 2.0 | seconds |

**Restricting the user:** the `allow*` settings hide controls but never restrict your code,
so an application can offer "play only" while it seeks itself:

| Setting (all default true) | Hides |
|---|---|
| `allowSeek` | seeking on the timeline (it still shows the progress) |
| `allowFrameStep` | the frame step buttons |
| `allowSpeedChange` | the speed button |
| `allowVolumeChange` | mute and the volume slider |
| `allowRepeatChange` | the repeat button |
| `allowTimeRangeEdit` | the time range controls |
| `box.allowFullscreen` | the fullscreen button |

Without sound in any layer the volume controls are hidden (`hasAudio()`). The panel can be
operated with the keyboard (Tab walks its buttons) and follows the screen's scaling.

## Time ranges

Time ranges play parts of the timeline one after the other, in the order of the list (they
may overlap). With repeat, the first range follows the last one.

```cpp
auto& cp = box.controlPanel;
cp.addTimeRange(10.0, 15.0);           // seconds
cp.addTimeRange(42.0, std::nullopt);   // to the end
cp.selectedTimeRange = 0;
cp.playSelectedTimeRangeOnly = true;   // loop only this one (with repeat)
cp.timeRangesEnabled = false;          // play everything, the ranges stay
```

```python
cp.addTimeRange(10.0, 15.0)
cp.addTimeRange(42.0, None)
```

The user creates ranges with `I` and `O` (in and out points, like a video editor), Shift+drag
on the timeline, or the panel's buttons; drags their edges; selects them with PageUp/PageDown
and removes them with Delete or a right click. In code: `markTimeRangeStart()`,
`markTimeRangeEnd()`, `selectNextTimeRange()`, `removeSelectedTimeRange()`, `setTimeRange()`,
`timeRange(i)`, `timeRangeCount()`, `clearTimeRanges()`.

## Speed, volume and repeat

| Setting | Default | Range |
|---|---|---|
| `speed` | 1.0 | 0.1 … 5.0; audio keeps its pitch |
| `volume` | 100 | 0 … 100 |
| `muted` | false | |
| `repeat` | false | loop at the end |

Audio and video stay in sync: the timeline is the clock, and the audio follows it. Audio goes
to PulseAudio/PipeWire or ALSA on Linux and WASAPI on Windows.

## Timeline preview

When the mouse is over the timeline, a small picture of that moment appears above it, like
on video websites:

| Setting | Default | |
|---|---|---|
| `hoverPreview` | true | |
| `hoverPreviewWidth` | 160 | logical pixels, 48 … 480 |
| `hoverPreviewExact` | false | false: the nearest keyframe (fast); true: the exact frame |

The previews are decoded on their own thread and never slow down playback.

## Enhanced still frames

When a video is **paused**, the box replaces the shown frame after a moment with an improved
one: the neighboring frames are aligned to it and combined, which removes noise and
compression artifacts while keeping detail. Where the neighbors don't match (a scene cut,
fast motion) the original pixels stay. This runs on the CPU in the background and is
interrupted as soon as playback goes on.

| Setting | Default | |
|---|---|---|
| `stillEnhancement` | true | |
| `stillEnhancementRadius` | 0 | neighbor frames per side (1 … 8); 0 = automatic (3, more for noisy video) |

`layer.isStillEnhanced()` and the `onStillEnhanced` event tell when it is shown. The
adjustments `deblur`, `motionDeblur` and `repairBlocks` are applied to this still only.

**Your own model:** an application with its own image enhancement (for example a neural
network) can take part. `onBeforeStillEnhance` offers the frame and the planned steps: cancel
single steps or all of them, and deliver your result with `controlPanel.provideStill(id,
image)`, or let the box do its part and change the result in `onStillEnhance`.

## Hardware decoding

`box.hardwareDecoding` is **off by default**: a hardware decoder takes GPU memory, which other
programs on the machine (games, machine learning) may need. Turn it on for large videos on
weak CPUs:

```cpp
box.hardwareDecoding = lmb::HardwareDecoding::Auto;   // or Cuda, Vaapi, Vdpau, D3d11va, Dxva2
```

If the hardware cannot decode a video, the box falls back to software decoding by itself.
`layer.isHardwareDecoded()` tells what is used. The environment variable `LMB_HWDEC` overrides
the setting (for example `LMB_HWDEC=off`).

## Your own control panel

There are two ways to replace the built-in panel:

1. **A widget of your toolkit** (buttons, sliders) docked at the bottom edge:
   `widget.setCustomControlPanel(myPanel)` (Qt, PySide6, Tk, .NET; Win32 with an HWND). It
   fades in and out like the built-in one. Drive playback through `box.controlPanel` and
   update it from the playback events.
2. **A panel drawn by the core:** implement `lmb::IControlPanel` (C++), derive from
   `CustomControlPanel` (Python) or pass `lmb_panel_callbacks` (C), and set it with
   `controlPanel.setImplementation(panel)`. You draw with the `Painter` the box hands you
   and get the mouse and keyboard input first.

## Saving animations

The timeline can be saved as an animated GIF, WebP or PNG, with all layers composed:

```cpp
box.saveAnimation("clip.gif", {.start = 5.0, .end = 8.0});            // C++
box.saveAnimation("clip.webp", webpOptions, {.frameRate = 15});
```

```python
box.saveAnimation("clip.gif", start=5.0, end=8.0, colors=128)
```

A frame is written at every change of an animation layer and for every video frame (at most
50 per second), or at a fixed `frameRate`. Unchanged parts of frames are stored only once.
The box's own playback is not disturbed.

## Playback events

| Event | Arguments |
|---|---|
| `onPlay`, `onPause` | |
| `onTimeUpdate` | the current time while playing and after a change |
| `onTimeSkip` | from, to (a seek) |
| `onFrameSkip` | +1 / -1 |
| `onMediaEnd`, `onRepeat` | |
| `onDurationChange` | seconds |
| `onVolumeChange`, `onMuteChange`, `onSpeedChange`, `onRepeatChange` | the new value |
| `onTimeRangeEnter`, `onTimeRangeLeave`, `onTimeRangeSelect`, `onTimeRangesChange` | index |
| `onMediaError` | the layer and the message |
| `onBeforeMediaLoad` | can cancel loading |

The complete list is in [docs/events.md](../docs/events.md).
