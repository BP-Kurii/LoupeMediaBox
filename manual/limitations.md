# Limits and limitations

[← Manual](README.md)

- [Why a picture does not open](#why-a-picture-does-not-open)
- [Size limits](#size-limits)
- [Changing the limits](#changing-the-limits)
- [Other built-in budgets](#other-built-in-budgets)
- [What the library does not do (yet)](#what-the-library-does-not-do-yet)

## Why a picture does not open

When a file cannot be opened, the layer tells why: `layer.errorMessage()` (Python the same,
.NET `layer.ErrorMessage`), the `onMediaError` event, and a message in the view. The most
common reasons:

| Message | Reason | What to do |
|---|---|---|
| `...: the picture is larger than the decode limit` / `image too large` / `canvas too large` | the picture has more pixels than allowed (see below) | raise the limit if you trust the file |
| `ffmpeg not found` | a video, audio file, HEIC or AVIF without FFmpeg | install FFmpeg |
| `unsupported image format` | neither a known picture format nor something FFmpeg can read | convert the file, or add an [image loader](file-formats.md#your-own-formats) |
| `...: cannot decode image` | the file is damaged or uses a variant the decoder does not know | |
| a coarse EPS picture, PDF fails | Ghostscript is missing | install Ghostscript |

## Size limits

A picture file is small on disk, but decoded it needs **4 bytes per pixel** in memory. A
JPEG of 30 MB can hold a picture of 40 000 × 30 000 pixels, which needs 4.8 GB decoded. And a
damaged or malicious file of a few bytes can *claim* to be 1 000 000 × 1 000 000 pixels. To
protect the application from running out of memory, the decoders check the size **before**
they reserve memory:

| Limit | Default | In memory | Applies to |
|---|---|---|---|
| `maxPixels` | 2^28 = 268 435 456 pixels | **1 GiB** (e.g. 16 384 × 16 384) | one picture: a still image, one animation frame, one PSD layer, one page |
| `maxTotalPixels` | 2^32 = 4 294 967 296 pixels | 16 GiB uncompressed | all pictures of one file together: the frames of an animation, the layers of a PSD |
| hard maximum | 2^28 pixels | 1 GiB | `maxPixels` cannot be raised above this |

So a picture up to about **268 megapixels** opens (16 384 × 16 384, 20 000 × 13 000, ...).
A picture that would need more than 1 GiB is refused with the message above, also when it
comes from an SVG drawn at a huge size, from Ghostscript or from your own loader.

Animations: frames beyond the first 256 MB are kept compressed in memory and decoded when
shown, so the total limit of a GIF or WebP does not mean that much memory is used.

Videos are not limited this way: they are decoded frame by frame, with a queue of at most
8 frames or 96 MB.

## Changing the limits

```cpp
lmb::setDecodeLimits({.maxPixels = 64'000'000, .maxTotalPixels = 1'000'000'000});   // stricter
lmb::DecodeLimits current = lmb::decodeLimits();
```

```python
import loupemediabox as lmb
lmb.setDecodeLimits(lmb.DecodeLimits(maxPixels=64_000_000, maxTotalPixels=1_000_000_000))
```

```csharp
Image.DecodeLimits = new DecodeLimits(MaxPixels: 64_000_000, MaxTotalPixels: 1_000_000_000);
```

C: `lmb_set_decode_limits(max_pixels, max_total_pixels)`.

The limits apply to the whole process. **Lower them** in applications that open files from
unknown sources (uploads, e-mail attachments, the internet), and on machines with little
memory: decoding a picture at the default limit can take several GB including temporary
buffers. Raising `maxPixels` above 2^28 is not possible; larger pictures must be split.

## Other built-in budgets

These protect against documents built to make the renderer work forever. Normal files never
reach them.

| Where | Budget | Beyond it |
|---|---|---|
| SVG nesting (groups, `<use>`) | 48 levels | deeper parts are not drawn |
| XML nesting | 256 levels | the file is rejected |
| JSON (`.lmb`, layer styles) | 512 levels | the file is rejected |
| SVG stroke outlines | 4 million points per path | the rest of the stroke is not drawn |
| SVG dashes | 200 000 dashes per path | drawn without dashes |
| SVG filter buffers | 64 megapixels per filter | the filtered element is not drawn |
| SVG offscreen images (masks, clip paths, group opacity) | 1 GiB | drawn directly without isolation |
| compressed data inside files (PNG ICC profiles, SVGZ) | 64 MB unpacked | rejected |
| HEIC/AVIF coded data | 1 GiB | rejected |
| Ghostscript (EPS, PDF) | 30 seconds per page | the page fails |
| PSD | 2^30 pixels per side | rejected |
| layer styles, "more of a kind" lists | 10 effects of a kind | the rest is kept but not drawn |
| zoom | 1 % … 25 600 % | clamped |

## What the library does not do (yet)

- **Saving:** PSD, SVG, PDF, EPS, HEIC and AVIF are read only. Videos cannot be saved as
  video files; the timeline can be saved as animated GIF, WebP or PNG.
- **Text:** no shaping of complex scripts (Arabic, Hebrew right-to-left, Indic scripts):
  their letters appear, but not joined or reordered. Latin, Greek, Cyrillic and CJK work.
- **SVG:** no animation (SMIL), no scripts, no `<foreignObject>` (by design).
- **PSD:** text and smart-object layers come in as their pixels; adjustment and fill layers
  are skipped (reported as warnings by `addLayered`).
- **Transformed layers:** a layer with a free transform (scale, angle) is drawn from its
  pixels; vector layers are not drawn again sharper at the zoom while transformed, and
  enhanced upscaling does not apply to them. Groups ignore transforms.
- **Color depth of the view:** the view and saved files have 8 bits per channel. 16-bit and
  float sources keep their precision for the adjustments only.
- **Audio:** output is stereo, 48 kHz; multi-channel audio is mixed down.
- **HEIC/AVIF** need FFmpeg, **PDF** needs Ghostscript.
- **Threads:** a box is used from one thread (see [Tips: threads](tips.md#threads)).
- **Platforms:** Windows and Linux are tested. macOS should work for the core and Avalonia
  but is not tested.
