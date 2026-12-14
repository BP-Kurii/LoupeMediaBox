# Supported file formats

[← Manual](README.md)

- [Overview](#overview)
- [Pictures](#pictures)
- [Animations](#animations)
- [Vector drawings and documents](#vector-drawings-and-documents)
- [Photoshop files](#photoshop-files)
- [Video and audio](#video-and-audio)
- [The .lmb document format](#the-lmb-document-format)
- [Saving](#saving)
- [Color profiles and EXIF](#color-profiles-and-exif)
- [Your own formats](#your-own-formats)
- [Limits for large or hostile files](#limits-for-large-or-hostile-files)

## Overview

All picture formats are decoded by the library's own code: no libpng, libjpeg or other
libraries are needed. Video and audio go through FFmpeg, EPS and PDF through Ghostscript,
when these are installed (see [Getting started](getting-started.md#optional-programs-ffmpeg-and-ghostscript)).

| Format | Extensions | Load | Save | Notes |
|---|---|:-:|:-:|---|
| JPEG | .jpg .jpeg .jpe .jfif | ✓ | ✓ | baseline, progressive, arithmetic coding, 12-bit, lossless, hierarchical; EXIF orientation applied |
| PNG / APNG | .png .apng | ✓ | ✓ | all bit depths, 16-bit kept for adjustments; animated PNG |
| GIF | .gif | ✓ | ✓ | animated; saving with a palette of up to 256 colors and dithering |
| WebP | .webp | ✓ | ✓ | lossy, lossless, alpha, animated |
| TIFF | .tif .tiff | ✓ | ✓ | multi-page, 16-bit, 32-bit float, LZW/Deflate/PackBits, YCbCr |
| BMP | .bmp .dib | ✓ | ✓ | all bit depths, RLE |
| PSD / PSB | .psd .psb | ✓ | – | merged picture, or every layer with groups, masks and layer effects |
| SVG | .svg .svgz | ✓ | – | stays sharp when zoomed; filters, text, gradients, patterns, masks |
| EPS / PostScript | .eps .epsi .epsf .ps | ✓ | – | through Ghostscript; without it the embedded preview |
| PDF / Illustrator | .pdf .ai | ✓ | – | through Ghostscript; every page; stays sharp when zoomed |
| HEIC / AVIF | .heic .heif .hif .avif | ✓ | – | through FFmpeg; grids, alpha, rotation |
| QOI | .qoi | ✓ | ✓ | |
| PNM / PAM | .pbm .pgm .ppm .pnm .pam | ✓ | ✓ | `.pam` keeps alpha |
| ICO / CUR | .ico .cur | ✓ | ✓ | every entry as a page |
| TGA | .tga .icb .vda .vst | ✓ | ✓ | RLE |
| Video | .mp4 .mkv .webm .avi .mov .mpeg .ts ... | ✓ | as GIF/WebP/APNG | everything FFmpeg can read |
| Audio | .mp3 .wav .ogg .flac .m4a .opus ... | ✓ | – | everything FFmpeg can read |
| LoupeMediaBox document | .lmb | ✓ | ✓ | layers, styles, masks, view, timeline |

**The format is recognized by the file contents**, not by the extension: a PNG named
`photo.jpg` loads as a PNG. Only TGA (which has no signature) is recognized by checking its
header. A file that is not a picture goes to FFmpeg.

```cpp
Layer& layer = box.layers.add();
if (!layer.load("picture.webp"))
    std::cerr << layer.errorMessage() << "\n";
layer.loadFromMemory(bytes.data(), bytes.size());   // from memory: the same formats
```

`Image::load(path)` (Python `Image.load`, .NET `Image.Load`) decodes a picture without a box,
for example to get pixels for your own processing.

## Pictures

- **Deep color:** 16-bit PNG/TIFF, 12-bit and lossless JPEG and 10-bit video are kept with
  more than 8 bits where it matters: adjustments like shadows/highlights and denoising run on
  the 16-bit data before it is shown with 8 bits per channel (dithered).
- **Pages:** TIFF, PDF and ICO files can have several pages:
  ```python
  n = Layer.pageCount("scan.tif")     # Python; C++ Layer::pageCount, .NET Layer.PageCount
  layer.loadPage("scan.tif", 2)       # 0-based
  ```
- **Orientation:** JPEG, TIFF, WebP and PNG pictures with an EXIF orientation are shown
  upright.

## Animations

GIF, animated WebP and APNG play like videos: the layer gets a duration, the control panel
appears, and all timeline functions (speed, repeat, time ranges, frame steps) work. FFmpeg is
not needed for them.

Very long animations do not fill the memory: beyond 256 MB the frames are kept compressed
and decoded when shown.

## Vector drawings and documents

SVG, EPS, PDF and text layers are **drawn again for the zoomed view**, so they stay sharp at
any zoom. While a new drawing is being made (on a worker thread for slow files), the view
shows the scaled previous one.

The SVG renderer supports paths, shapes, strokes with dashes, gradients, patterns,
markers, clip paths, masks, `<use>`, embedded and linked pictures, CSS styles, all filter
primitives of SVG 1.1 and text (with system fonts, kerning, `textPath`, per-character
rotation). Missing: shaping of complex scripts (Arabic, Indic), animation and scripts.

`layer.isVector()` tells whether a layer is such a drawing.

## Photoshop files

`layer.load("file.psd")` shows the merged picture that Photoshop stores in the file.
To get the layers, use `addLayered`:

```cpp
Layer* group = box.layers.addLayered("artwork.psd");   // a group with the file's layers (nullptr on failure)
```

This builds the layer tree with the names, groups, opacity, blend modes, visibility, pixel
masks, clipping and **layer effects** (drop shadow, inner shadow, glows, bevel and emboss,
satin, color/gradient/pattern overlay, stroke, also several of a kind). Effects become
[layer styles](layers.md#layer-styles) you can change. Text and smart-object layers come in
as their pixels.

## Video and audio

Everything FFmpeg can open plays: MP4, MKV, WebM, AVI, MOV, MPEG, MPEG-TS, Ogg, MP3, WAV,
FLAC and more. Details are on the [Video and audio](media.md) page:

- several media layers on one timeline, each with its own start delay and volume,
- frame-exact seeking and stepping, also with variable frame rates,
- audio files show a transparent picture; put them above a picture layer for "music with a
  cover",
- 10-bit video keeps its depth for adjustments,
- hardware decoding (off by default).

## The .lmb document format

`.lmb` saves a whole document: the layer tree with every setting (adjustments, styles,
transforms, masks, text), the view, the timeline with time ranges, and markers. It is a ZIP
file with a `manifest.json` and PNG files, readable with any ZIP tool.

```cpp
box.document.save("work.lmb");                       // C++; Python/.NET the same
std::string error; std::vector<std::string> warnings;
box.document.load("work.lmb", &error, &warnings);
```

Layers loaded from files keep a reference to the file (relative and absolute path), plus
their pixels (`LmbSaveOptions::layerImages`, default on) so the document opens even when the
file has moved. Pixels painted by the host are always kept. Missing source files become a
warning, not an error.

Settings of the host application (hotkeys, allowed actions, docks, mouse buttons) are not
part of the document.

## Saving

```cpp
box.save("result.png");                    // the composed document, format from the extension
box.layers[1].save("layer.webp");          // one layer or a group at 100 %
box.saveAnimation("clip.gif");             // the timeline as an animation (GIF, WebP, APNG)
```

The **format comes from the extension**. In C++, a `*SaveOptions` object chooses the
settings:

```cpp
lmb::JpegSaveOptions jpeg;
jpeg.quality = 85;
jpeg.progressive = true;
box.save("photo.jpg", jpeg);

lmb::WebpSaveOptions webp;
webp.lossless = true;
box.saveAnimation("loop.webp", webp, {.start = 2.0, .end = 6.0});
```

| Options class | Settings (default) |
|---|---|
| `PngSaveOptions` | `compressionLevel` 0–9 (6), `keepAlpha` (true), `writeExif`, `loops` (animations) |
| `JpegSaveOptions` | `quality` 1–100 (90), `subsampling` Yuv444/Yuv422/Yuv420 (Yuv420), `optimizeHuffman`, `progressive`, `writeExif` |
| `WebpSaveOptions` | `lossless` (false), `quality` (80), `effort`, `writeExif`, `loops` |
| `GifSaveOptions` | `colors` 2–256 (256), `dither` (true), `loops` (0 = forever, -1 = once) |
| `TiffSaveOptions` | `compression` None/Lzw/Deflate/PackBits (Deflate), `writeExif` |
| `BmpSaveOptions` | `keepAlpha` |
| `TgaSaveOptions` | `rle`, `keepAlpha` |
| `PnmSaveOptions` | `keepAlpha` (only for `.pam`) |
| `IcoSaveOptions`, `QoiSaveOptions` | – |

Every options class has `withAdjustments` (default true): false saves the pictures without
the layers' [adjustments](layers.md#adjustments).

Python, .NET and the C API save with the default settings of each format; their
`saveAnimation` takes the GIF/WebP/APNG settings as parameters:

```python
box.save("result.jpg")                                   # raises OSError on failure
box.saveAnimation("clip.gif", start=1.0, end=4.0, colors=128, loops=0)
```

```csharp
Box.Save("result.png");                                  // throws IOException on failure
Box.SaveAnimation("clip.webp", start: 0, end: -1);
```

Adding a format means adding one options class: it holds the settings and the encoding code
(`ISaveOptions::encode`, and `animationWriter` for animations).

## Color profiles and EXIF

- **ICC profiles** in JPEG, PNG, TIFF, WebP and PSD files are read and applied: every layer
  is converted to the document's color space (sRGB unless you set another) and the view to
  the display's profile (`box.setDisplayProfile`). Saved files carry the document's profile.
  See [Color management](layers.md#color-management).
- **EXIF** from JPEG, PNG, WebP and TIFF is available as `image.exif()` and
  `box.document.exif()`. Saved files get a cleaned-up copy (orientation reset to normal,
  the new size, no thumbnail), so the metadata stays correct.

## Your own formats

A host can add formats (JPEG XL, camera RAW, ...) or replace a built-in decoder. Loaders
registered by the host are asked first. A loader recognizes its data (`canLoad`) and decodes
it; animations deliver frames, documents pages.

```python
import loupemediabox as lmb
from PIL import Image as PilImage
import io

class JxlLoader(lmb.ImageLoader):
    name = "JXL"
    extensions = (".jxl",)
    def canLoad(self, data):
        return data[:2] == b"\xff\x0a" or data[:12] == b"\0\0\0\x0cJXL \r\n\x87\n"
    def load(self, data):
        img = PilImage.open(io.BytesIO(data)).convert("RGBA")
        return img.width, img.height, img.tobytes()

lmb.registerImageLoader(JxlLoader())
```

C++: derive from `lmb::IImageLoader` and call `lmb::registerImageLoader`; .NET: derive from
`Lmb.ImageLoader` and call `ImageLoaders.Register`; C: `lmb_register_image_loader` with
callbacks. Loaders may be called from worker threads.

## Limits for large or hostile files

A small file can announce a picture of 100 000 × 100 000 pixels. To keep such files from
using all memory, the decoders stop at a limit:

| Limit | Default | Meaning |
|---|---|---|
| `maxPixels` | 2^28 (268 million) | pixels of one picture |
| `maxTotalPixels` | 2^32 | all layers or frames of one file together |

```cpp
lmb::setDecodeLimits({.maxPixels = 50'000'000, .maxTotalPixels = 1'000'000'000});
```

Python `setDecodeLimits(DecodeLimits(...))`, .NET `Image.DecodeLimits = new(...)`, C
`lmb_set_decode_limits`. Lower them in applications that open files from unknown sources.
More on [Limits and limitations](limitations.md) and [Security](security.md).
