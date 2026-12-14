# Layers and the document

[← Manual](README.md)

- [The layer tree](#the-layer-tree)
- [Opacity and blend modes](#opacity-and-blend-modes)
- [Masks](#masks)
- [Transforms and rotation](#transforms-and-rotation)
- [Adjustments](#adjustments)
- [Layer styles](#layer-styles)
- [Text layers](#text-layers)
- [Tags](#tags)
- [The document](#the-document)
- [Color management](#color-management)
- [Composing and saving](#composing-and-saving)

![The image editor demo: a photo, a text layer with a layer style, the layer panel](images/editor.png)

## The layer tree

Every file the box shows is in a **layer**. Layers are stacked: `layers[0]` is at the bottom,
the last one on top. A **group** is a layer that holds more layers.

```cpp
Layer& photo = box.layers.add();          // on top
photo.load("photo.jpg");
photo.name = "Photo";

Layer& group = box.layers.addGroup("Overlays");
Layer& logo = group.children().add();
logo.load("logo.svg");

box.layers.move(0, 1);                    // reorder (also moveUp / moveDown)
logo.moveTo(box.layers, 0);               // into another stack
Layer* found = box.layers.find("Overlays/logo");   // by path of names
box.layers.remove(1);
```

```python
photo = box.layers.add()
photo.load("photo.jpg")
group = box.layers.addGroup("Overlays")
group.children.add().load("logo.svg")   # Python: children is a property
```

```csharp
var photo = Box.Layers.Add();
photo.Load("photo.jpg");
var group = Box.Layers.AddGroup("Overlays");
group.Children.Add().Load("logo.svg");
```

A layer can hold a picture, an animation, a video, an audio file, a vector drawing (SVG,
PDF, EPS) or text. You can also give it pixels directly with `layer.setImage(image)`.

| Property | Default | Meaning |
|---|---|---|
| `name` | file name | free text; used by `find` |
| `visible` | true | |
| `opacity` | 1.0 | 0 … 1 |
| `blendMode` | Normal | see below |
| `blendScope` | Global | see below |
| `rotation` | None | quarter turns: `Rotate90`, `Rotate180`, `Rotate270` |
| `delay`, `volume` | 0, 100 | media layers: start on the timeline in seconds, audio volume |
| `editLocked` | false | no pixel access for editing tools |
| `colorManaged` | true | convert from the layer's color profile |

Information: `size()`, `image()`, `isGroup()`, `isVector()`, `isText()`, `isMedia()`,
`mediaDuration()`, `hasError()`, `errorMessage()`, `source()` (the file it came from),
`parent()`, `children()`.

Every change fires an event (`onLayerAdd`, `onLayerRemove`, `onLayerReorder`,
`onLayerVisibilityChange`, `onLayerOpacityChange`, ...). The `onBefore*` events can cancel
an action, for example to ask "Delete this layer?" before it happens.

## Opacity and blend modes

The **blend mode** decides how a layer combines with what is below it. All 20 modes use the
formulas of the W3C compositing specification, the same as Photoshop and browsers:

![All 20 blend modes: colored bands over a photo](images/layers-blend-modes.png)

`Normal`, `Multiply`, `Screen`, `Overlay`, `Darken`, `Lighten`, `ColorDodge`, `ColorBurn`,
`HardLight`, `SoftLight`, `Difference`, `Exclusion`, `Hue`, `Saturation`, `Color`,
`Luminosity`, `LinearDodge`, `LinearBurn`, `Subtract`, `Divide`.

```cpp
layer.blendMode = lmb::BlendMode::Multiply;
layer.opacity = 0.6;
```

**Blend scope** decides what a layer blends with:

| `blendScope` | Blends with |
|---|---|
| `Global` | everything below it (default) |
| `WithinGroup` | only the layers below it in the same group (the group is composed on its own) |
| `BelowOnly` | only the layer directly below it |

## Masks

A mask hides parts of a layer. A layer can have a **pixel mask** (a grayscale picture:
white shows, black hides) and a **vector mask** (shapes) at the same time.

![A vector mask (an ellipse and a star) and the same mask inverted](images/layers-masks.png)

```cpp
lmb::VectorPath path;
path.addEllipse({100, 80, 400, 300});
path.moveTo(600, 100).lineTo(800, 300).lineTo(600, 300).close();
layer.setVectorMask(path, lmb::FillRule::NonZero);

layer.setMask(maskImage);        // a pixel mask (gray values are used)
layer.maskInverted = true;       // show what the mask hides
layer.maskEnabled = false;       // show the layer unmasked (the mask stays)
layer.clearMask();
```

```python
path = lmb.VectorPath().addEllipse(100, 80, 400, 300)
layer.setVectorMask(path)
```

Vector masks stay sharp at every zoom: when zoomed in they are drawn again at the zoom
factor. Pixel masks can be painted like layers (`lockMaskPixels`, see
[Editing hooks](editing.md#pixel-access)). A masked group hides all its layers together.

## Transforms and rotation

Each layer can be moved, scaled, turned and mirrored without changing its pixels:

![Two copies of a photo: scaled, turned and mirrored, with a stroke and a shadow](images/layers-transforms.png)

```cpp
auto& t = layer.transform;
t.x = 120;  t.y = 80;            // position in the document
t.scaleX = t.scaleY = 0.5;
t.angle = 15;                    // degrees, clockwise
t.flipHorizontal = true;
t.resizeTo(400, 300);            // scale to a size
t.reset();
```

Turning by multiples of 90° and mirroring are as fast as no transform. A free angle is drawn
with interpolation.

`layer.rotation` is different: it turns the layer's content (for example a photo taken
sideways) and its size, before the transform. `box.document.turn(1)` turns the whole document
with all layers, markers and the view by 90°.

## Adjustments

Every layer, also a video, has picture adjustments. They never change the original pixels:
switching them off (`adjustments.enabled = false`) or resetting them shows the original
again.

![A photo with different adjustments](images/layers-adjustments.png)

```cpp
auto& a = layer.adjustments;
a.shadows = 0.5;         // lift dark areas
a.highlights = 0.3;      // hold back bright areas
a.saturation = 1.2;
a.sharpen = 0.8;
a.reset();               // all back to neutral
```

| Adjustment | Range (neutral) | |
|---|---|---|
| `brightness` | -1 … 1 (0) | added (0.2 = +51 of 255) |
| `contrast` | 0 … 4 (1) | around middle gray |
| `gamma` | 0.1 … 10 (1) | > 1 brightens the shadows |
| `saturation` | 0 … 4 (1) | 0 = gray |
| `hue` | -180 … 180 (0) | degrees |
| `shadows`, `highlights` | 0 … 1 (0) | local tone mapping; `shadowRadius` (0 = automatic) |
| `sharpen` | 0 … 5 (0) | unsharp mask; `sharpenRadius` 0.3 … 10 |
| `grainVariance` | 0 … 1000 (0) | film grain |
| `deblock` | 0 … 1 (0) | smooths the 8×8 blocks of strongly compressed JPEG and video |
| `dering` | 0 … 1 (0) | removes the ripples next to hard edges |
| `deband` | 0 … 1 (0) | smooths steps in gradients |
| `denoiseLumaSpatial`, `denoiseChromaSpatial` | 0 … 254 (0) | noise reduction within a frame |
| `denoiseLumaTemporal`, `denoiseChromaTemporal` | 0 … 254 (0) | noise reduction over several video frames |
| `antiFlicker` | 0 … 100 (0) | evens out brightness changes between frames |
| `threshold`, `thresholdLevel` | off, 0.5 | black and white |
| `deblur`, `motionDeblur`, `repairBlocks` | 0 … 1 (0) | only for the [enhanced still frame](media.md#enhanced-still-frames) of a paused video |

The adjustments are computed in 16 bits per channel where the source has more than 8 bits.
When zoomed in on a large picture, only the visible part is computed, with exactly the same
result as for the whole picture. `layer.adjustments.setSettings(s)` changes several at once
(one event).

## Layer styles

Layer styles are the effects known from Photoshop, computed from the layer's shape (its
transparency) and drawn around or on top of it. They work on every layer: pictures, text,
vector drawings, groups and even videos.

![Text layers with one layer style each](images/layers-styles.png)

| Effect | Field |
|---|---|
| Drop shadow | `dropShadow` |
| Inner shadow | `innerShadow` |
| Outer glow / inner glow | `outerGlow`, `innerGlow` |
| Bevel and emboss (with contour and texture) | `bevel` |
| Satin | `satin` |
| Color / gradient / pattern overlay | `colorOverlay`, `gradientOverlay`, `patternOverlay` |
| Stroke (color, gradient or pattern; inside, center, outside) | `stroke` |
| More of a kind | `moreDropShadows`, `moreInnerShadows`, `moreColorOverlays`, `moreGradientOverlays`, `moreStrokes` |

```cpp
lmb::LayerStyle style;
style.dropShadow.enabled = true;
style.dropShadow.distance = 8;
style.dropShadow.size = 10;
style.stroke.enabled = true;
style.stroke.size = 3;
style.stroke.color = lmb::Color::fromRgb(30, 60, 120);
layer.setStyle(style);
```

```python
style = lmb.LayerStyle()
style.dropShadow.enabled = True
style.stroke.color = "#1e3c78ff"
layer.setStyle(style)
```

```csharp
var style = new LayerStyle();
style.DropShadow["enabled"] = true;
style.Stroke["size"] = 3.0;
layer.Style = style;
```

Other settings: `fillOpacity` (the layer's own pixels fade, the effects stay),
`layerMaskHidesEffects`, `enabled` (all effects on/off). Angles of shadows and bevels follow
the document's global light (`document.globalLightAngle`, `globalLightAltitude`) unless
`useGlobalLight` is off.

**Building a dialog:** `lmb::layerStyleSchema()` (Python `layerStyleSchema()`, .NET
`LayerStyle.Schema`) describes every field with its type, label, range and choices, so a
settings dialog can be generated instead of written by hand. The image editor demos do this.
The style is also available as JSON (`layerStyleToJson` / `layerStyleFromJson`), the format
used in `.lmb` files.

Effects of a layer that is painted on are updated only around the changed area, so painting
stays fast.

## Text layers

```cpp
lmb::TextSettings text;
text.text = "Hello\nworld";
text.fontFamily = "Noto Serif, serif";   // a CSS family list
text.size = 48;                          // pixels
text.weight = 700;
text.color = lmb::Color::fromRgb(255, 255, 255);
text.align = lmb::TextAlign::Center;
text.boxWidth = 600;                     // wrap lines at this width (0: only at '\n')
layer.setText(text);
```

| Setting | Default |
|---|---|
| `fontFamily` | "sans-serif" |
| `size` | 32 |
| `weight` | 400 (700 = bold) |
| `italic`, `underline` | false |
| `color` | black |
| `align` | Left (Center, Right) |
| `lineHeight` | 1.25 (× size) |
| `letterSpacing` | 0 |
| `boxWidth` | 0 |
| `strokeColor`, `strokeWidth` | black, 0 (an outline around the letters) |

The library lays out the text itself with the installed fonts (kerning, fallback fonts for
missing characters); `availableFontFamilies()` lists them for a font chooser. Text layers
are vector layers: they stay sharp at every zoom and take layer styles.

For a text tool, the layer gives the caret geometry: `textCaret(index)`, `textIndexAt(point)`
(hit test), `textLineStart/End(index)`, `textLength()`. See
[Editing hooks: text input](editing.md#text-input).

## Tags

Layers can carry any number of string tags, for the host's own bookkeeping:

```cpp
layer.addTag("generated");
for (Layer* l : box.layers.findByTag("generated"))   // in the whole tree
    l->visible = false;
```

## The document

The document is the canvas. Its size comes from the first layer that is loaded, unless
you set it. Fitting, the minimap and saving use the document; parts of layers outside it are
not shown (but kept).

```cpp
box.document.setSize({1920, 1080});   // or width / height
box.document.name = "Poster";
box.document.turn(1);                 // a quarter turn clockwise, with everything
box.document.reset();                 // no fixed size: the first layer sets it again
```

| Property | Default | |
|---|---|---|
| `width`, `height` | automatic | |
| `channels` | 4 | 1 gray, 3 RGB, 4 RGBA |
| `name` | empty | saved with the document |
| `globalLightAngle`, `globalLightAltitude` | 120°, 30° | for layer styles |

Saving and loading the whole document as a `.lmb` file is described in
[File formats](file-formats.md#the-lmb-document-format).

### Descriptions: layers from JSON

A description is the `.lmb` file's `manifest.json` without the pictures: the layers refer to
their files, and every setting is written by name. It builds a box from text, and it is what
the designers store (see the integration pages).

```cpp
box.document.loadDescription(R"({
    "document": {"width": 1280, "height": 720, "name": "Card"},
    "layers": [
        {"source": "images/background.jpg"},
        {"kind": "group", "name": "Title", "opacity": 0.9, "children": [
            {"name": "Text", "text": {"text": "Hello", "fontFamily": "sans-serif", "size": 72, "color": "#ffffffff"},
             "transform": {"x": 80, "y": 60},
             "style": {"dropShadow": {"enabled": true, "distance": 6, "contour": "Gaussian"},
                       "stroke": {"enabled": true, "size": 3}}}]}]
})", "/path/to/the/files", &error, &warnings);
std::string json = box.document.description("/path/to/the/files");   // the box as a description
```

- Only the parts that are there change: `"layers"` replaces the layers, `"document"` the
  document; other sections (`"display"`, `"markers"`, `"playback"`) change only the keys
  they have.
- `"source"` is a path, relative to the base directory or absolute. Network and device paths
  are never opened. A missing file gives an empty layer and a line in `warnings`.
- A layer may have `name`, `visible`, `opacity`, `blendMode`, `blendScope`, `tags`, `delay`,
  `volume`, `rotation`, `transform`, `adjustments`, `style` and, for groups
  (`"kind": "group"`), `children`. A text layer has `text` instead of `source`.
- In `style`, contours and gradients may be given by preset name (`"contour": "Gaussian"`,
  `"gradient": "Spectrum"`), patterns too (`{"pattern": "Bricks"}`).
- C: `lmb_document_load_description` / `lmb_document_description`; Python and .NET:
  `document.loadDescription(...)` / `document.description(...)` (Python also takes a dict).

The easiest way to write one: build the picture in a program (or one of the demo editors),
save it as `.lmb`, and use its description.

## Color management

Pictures with an embedded ICC profile (for example Adobe RGB photos) are converted to the
document's color space, and the view to the display's profile:

```cpp
box.document.setColorProfile(lmb::ColorProfile::displayP3());   // the working space (default sRGB)
box.setDisplayProfile(lmb::ColorProfile::load("monitor.icc"));   // the monitor
layer.setColorProfile(lmb::ColorProfile::adobeRgb());           // override a layer's profile
layer.colorManaged = false;                                      // use the numbers as they are
```

Built-in profiles: `srgb()`, `displayP3()`, `adobeRgb()`, `proPhotoRgb()`, `rec2020()`,
`linearSrgb()`. Files you save carry the document's profile.

## Composing and saving

```cpp
lmb::Image all = box.composite();          // the document at 100 %
lmb::Image one = layer.composite();        // one layer or group
box.save("out.png");
layer.save("layer.png");
```

`composite(false)` leaves out the adjustments. The formats and their settings are listed in
[File formats: saving](file-formats.md#saving).
