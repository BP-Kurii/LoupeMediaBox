#pragma once

// Layer and Layers: the layer tree of a box.
//
// A Layer shows an image, an animation, a video/audio file, a vector drawing (SVG, EPS,
// PDF), text, or is a group with children. Each has opacity, a blend mode, masks,
// adjustments, a transform, a layer style and tags. Layers is one stack (box.layers or a
// group's children); index 0 is the bottom. Layer references stay valid until removal.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "lmb/adjustments.h"
#include "lmb/blend_mode.h"
#include "lmb/color_profile.h"
#include "lmb/export.h"
#include "lmb/image.h"
#include "lmb/property.h"
#include "lmb/save_options.h"
#include "lmb/text.h"
#include "lmb/layer_style.h"
#include "lmb/transform.h"
#include "lmb/vector_path.h"

namespace lmb {

namespace detail {
struct BoxImpl;
struct LayerAccess;
struct LayerTemporal;
struct TemporalState;
struct DeepImage;
struct TextLayout;
struct StyleCache;
class SvgDocument;
struct GhostDocument;
struct TemporaryFile;
class AsyncRaster;
class MediaSource;
class ColorTransform;
}

class Layers;

// Where a layer's blend mode applies (spec: "Ebenenstile ... nur auf den
// darunterliegenden Layer, nur innerhalb der Gruppe oder generell").
enum class BlendScope : std::uint8_t {
    Global,      // with everything below it (default)
    WithinGroup, // only with the layers below it in the same group (the group is isolated)
    BelowOnly,   // only with the layer directly below it
};

// Clockwise rotation of a layer's content (layer.rotation).
enum class Rotation : std::uint8_t { None, Rotate90, Rotate180, Rotate270 };

// A layer holds an image, or (isGroup()) other layers. Groups can be nested.
class LMB_API Layer {
public:
    Layer(const Layer&) = delete;
    Layer& operator=(const Layer&) = delete;
    ~Layer();

    Property<std::string> name;
    Property<bool> visible;       // default true
    Property<double> opacity;     // 0.0 .. 1.0, default 1.0 (clamped)
    Property<BlendMode> blendMode; // default Normal
    Property<BlendScope> blendScope; // default Global
    Property<double> delay;           // media: seconds after the timeline start it begins, default 0 (>= 0)
    Property<double> volume;          // media: audio volume 0 .. 100, default 100 (mixed with controlPanel.volume)
    // Clockwise, default None. The layer stays at the image origin; size() is
    // the turned size, image() stays as decoded. Its masks turn with it; when
    // it covers the whole content, the markers and the view's center follow.
    // Groups ignore it for now. Fires onLayerRotationChange.
    Property<Rotation> rotation;

    // ---- masks (layers and groups) ----
    // Grayscale: the brighter, the more visible (brightness x alpha of the
    // mask image). The mask is placed at the image origin like the layer;
    // outside the mask image nothing is visible. A pixel mask and a vector
    // mask can be combined (multiplied).
    Property<bool> maskEnabled;   // default true (false: show the layer unmasked)
    Property<bool> maskInverted;  // default false
    // No pixel access (lockPixels / lockMaskPixels fail); default false.
    Property<bool> editLocked;
    // ---- color ----
    // false: the pixels are taken as they are (no conversion from colorProfile into
    // box.document's profile). Default true.
    Property<bool> colorManaged;
    // The profile of the layer's pixels: after load the file's embedded one (null: none,
    // taken as sRGB). The view, composite() and saving convert from it into the
    // document's profile; image() stays as decoded. A host may assign another one.
    const ColorProfile& colorProfile() const { return colorProfile_; }
    void setColorProfile(ColorProfile profile);
    // Brightness, contrast, gamma, saturation, hue, threshold (lmb/adjustments.h);
    // image() stays unadjusted, the view and saving show the adjusted pixels.
    Adjustments adjustments;
    // Position, scale, free rotation, mirroring on the document (lmb/transform.h);
    // fires onLayerTransformChange.
    LayerTransform transform;
    // ---- pixel access for editing hosts ----
    // The layer's pixels to write into (premultiplied BGRA, the size of image()), or
    // nullptr: not an image layer (group, media, vector, empty), editLocked, or
    // already locked. Tell what changed with unlockPixels: the view, mipmaps (only
    // that part) and caches follow; onLayerPixelsChange. The pixels no longer match
    // source() then (a .lmb keeps the edited pixels).
    Image* lockPixels();
    void unlockPixels(Rect changed);            // an empty rectangle: nothing changed
    bool pixelsLocked() const { return pixelsLocked_; }
    // The same for the pixel mask (gray: B = G = R = value, A = 255); nullptr without one.
    Image* lockMaskPixels();
    void unlockMaskPixels(Rect changed);
    bool pixelsModified() const { return pixelsModified_; } // edited since loaded / setImage
    // Undo snapshots for hosts: a copy of a part of the pixels (clamped to the image;
    // null when empty), and putting one back at (x, y) like an edit (fails like lockPixels).
    Image copyRegion(Rect r) const;
    bool pasteRegion(const Image& part, int x, int y);
    Image copyMaskRegion(Rect r) const;
    bool pasteMaskRegion(const Image& part, int x, int y);
    void setMask(const Image& mask);
    void clearMask();
    bool hasMask() const { return !mask_.isNull(); }
    const Image& mask() const { return mask_; } // stored as gray (B = G = R = value, A = 255)
    void setVectorMask(VectorPath path, FillRule rule = FillRule::NonZero);
    void clearVectorMask();
    bool hasVectorMask() const { return !vectorMask_.isEmpty(); }
    const VectorPath& vectorMask() const { return vectorMask_; }

    // ---- tags (free strings per layer) ----
    const std::vector<std::string>& tags() const { return tags_; }
    bool hasTag(const std::string& tag) const;
    bool addTag(const std::string& tag);      // false if it was already there
    bool removeTag(const std::string& tag);   // false if it wasn't there
    void setTags(std::vector<std::string> tags);

    // ---- output ----
    // The layer's own content at 100 %: its image (mask applied), or for a
    // group the composed group (with its children's styles and masks).
    Image composite(bool withAdjustments = true) const; // false: without layer.adjustments (turned all the same)
    bool save(const std::string& path, const ISaveOptions& options, std::string* error = nullptr) const;
    bool save(const std::string& path, std::string* error = nullptr) const; // format from the extension

    // ---- tree ----
    bool isGroup() const { return children_ != nullptr; }
    // The child layers of a group. Throws std::logic_error for a normal layer.
    Layers& children();
    const Layers& children() const;
    Layer* parent() const;                     // the group it is in (nullptr at the top level)
    std::optional<std::size_t> index() const;  // position within its parent
    // "Group/Sub/Name" (names joined with '/'; a name containing '/' can't be found by find()).
    std::string path() const;
    // Moves the layer into `target` (any group's children() or box.layers) at `index`
    // (clamped). Fires onBeforeLayerReorder/onLayerReorder. Returns false when
    // canceled, or when a group would be moved into itself.
    bool moveTo(Layers& target, std::size_t index);

    // Loads an image file (path in UTF-8). On failure the layer becomes empty,
    // errorMessage() tells why and onMediaError fires. Returns false without
    // touching the layer when onBeforeMediaLoad cancels.
    // Groups have no image: load/setImage on a group throw std::logic_error.
    bool load(const std::string& path);
    // The same from memory: images directly; video/audio (FFmpeg reads files) through a
    // temporary copy the layer keeps until it is removed or loads something else.
    bool loadFromMemory(const void* data, std::size_t size);
    // Documents with pages (PDF/AI through Ghostscript, multi-page TIFF): page 0 is the first;
    // load() shows page 0. Other files only have page 0. page() is the one shown (kept in .lmb).
    bool loadPage(const std::string& path, int page);
    int page() const { return page_; }
    // How many pages the file has (1 for other images; 0: unreadable, or a PDF without Ghostscript).
    static int pageCount(const std::string& path);
    void setImage(Image image);
    void clearImage();

    // SVG files load as vector layers: image() is the drawing at 100 % (used
    // for size, composite() and saving), and the view re-renders the vector
    // data at every zoom so it stays sharp.
    bool isVector() const { return vector_ != nullptr; }

    // ---- layer style (lmb/layer_style.h): Photoshop's layer effects ----
    // The library draws them around the layer (onLayerStyleChange); a group's effects follow
    // the shape of its children composed (the group is then drawn isolated).
    const LayerStyle& style() const { return style_; }
    void setStyle(const LayerStyle& style);

    // ---- text layers (lmb/text.h) ----
    // Makes it a text layer (laid out and drawn by the library, sharp at any zoom); the
    // layer's size follows the text. Again with new settings to change it. Not on groups.
    void setText(const TextSettings& settings);
    bool isText() const { return text_ != nullptr; }
    const TextSettings& textSettings() const; // (defaults when it isn't a text layer)
    // The caret geometry for host text editing, in layer pixels as shown (rotation
    // applied, before layer.transform). Indexes are code points, 0..textLength().
    int textLength() const;
    RectF textCaret(int index) const;                         // zero width, the line's height
    int textIndexAt(PointF p) const;                          // the caret position nearest to p
    std::vector<RectF> textRangeRects(int from, int to) const; // one per line (selection highlight)
    int textLineStart(int index) const;                       // Home / End
    int textLineEnd(int index) const;
    // Media layers (animated GIF/WebP/APNG; later video/audio) play on the box's timeline.
    bool isMedia() const { return media_ != nullptr; }
    double mediaDuration() const; // seconds, 0 for still images
    // The video is decoded on the GPU right now (box.hardwareDecoding; false
    // after a fallback to software, and always false for the ffmpeg program
    // backend, which doesn't report it).
    bool isHardwareDecoded() const;
    // The shown video frame is the enhanced still (controlPanel.stillEnhancement).
    bool isStillEnhanced() const { return stillEnhanced_; }

    // The decoded pixels. A video playing while zoomed out is decoded at the view's level
    // (halved one or more times, LMB_REDUCED_DECODING=0 turns it off); paused, zoomed in
    // or not shown it is the full frame. size() is always the full size.
    const Image& image() const { return image_; }
    Size size() const; // as shown: turned by `rotation` (image().size() is the decoded one, maybe reduced)
    bool hasError() const { return !error_.empty(); }
    const std::string& errorMessage() const { return error_; }
    // The file the layer was loaded from ("" after loadFromMemory/setImage).
    const std::string& source() const { return source_; }

private:
    friend class Layers;
    friend struct detail::LayerAccess;
    friend class Adjustments;
    friend class LayerTransform;
    Layer(detail::BoxImpl& d, Layers* container, bool group);
    void finishLoad(Image img, std::string error, std::shared_ptr<const detail::SvgDocument> vector,
                    std::unique_ptr<detail::MediaSource> media = nullptr);
    bool loadBytes(const std::uint8_t* data, std::size_t size, const std::string& baseDir, int page = 0);
    // a video/audio file through FFmpeg; `file`: a temporary one the source owns (loadFromMemory)
    bool loadMedia(const std::string& path, std::shared_ptr<const detail::TemporaryFile> file);
    void requireImageLayer(const char* what) const;

    detail::BoxImpl& d_;
    Layers* container_;                // the collection that owns this layer
    std::unique_ptr<Layers> children_; // set for groups
    BlendScope blendScope_ = BlendScope::Global;
    std::vector<std::string> tags_;
    bool maskEnabled_ = true;
    bool maskInverted_ = false;
    Image mask_;
    VectorPath vectorMask_;
    FillRule vectorRule_ = FillRule::NonZero;
    // pixel x vector (x inverted), at content size; rebuilt on demand
    mutable Image effectiveMask_;
    mutable bool effectiveMaskDirty_ = true;
    mutable std::vector<Image> maskMipmaps_;
    void maskChanged();
    // adjustments: the settings and the adjusted image (rebuilt on demand from image_)
    Rotation rotation_ = Rotation::None;
    mutable Image rotated_; // image_ turned (when rotation_ != None and there are no adjustments on top)
    void setRotation(Rotation r);
    AdjustmentSettings adjust_;
    TransformSettings transform_;
    bool editLocked_ = false;
    bool pixelsLocked_ = false, maskLocked_ = false;
    bool pixelsModified_ = false;
    void transformChanged();
    bool adjustEnabled_ = true;
    mutable Image adjusted_;
    ColorProfile colorProfile_;
    bool colorManaged_ = true;
    mutable std::shared_ptr<const detail::ColorTransform> colorXform_; // colorProfile_ -> the document's
    mutable std::uint64_t colorKey_ = 0;                                  // the document's color revision it is for
    const detail::ColorTransform* colorTransform() const;                 // nullptr: no conversion
    void colorChanged();                                                  // drops everything converted
    mutable std::unique_ptr<detail::LayerTemporal> temporal_; // the temporal filters' state (layer.cpp)
    double mediaTime_ = 0.0; // the layer time the shown media frame was taken for
    // displayImage() must be made again; `stamp` counts how often it was set (a content key)
    struct DirtyFlag {
        bool value = true;
        std::uint64_t stamp = 0;
        DirtyFlag& operator=(bool v) {
            if (v)
                ++stamp;
            value = v;
            return *this;
        }
        operator bool() const { return value; }
    };
    mutable DirtyFlag adjustedDirty_;
    // zoomed in on a large frame: only the visible part adjusted (equal to the whole frame's pixels there)
    mutable Rect viewWanted_;        // the part the view needs (image pixels; empty: the whole)
    mutable Image viewAdjusted_;     // frame-sized, valid in viewAdjustedRect_
    mutable Rect viewAdjustedRect_;
    mutable std::uint64_t viewAdjustedStamp_ = ~std::uint64_t{0};
    void adjustmentsChanged();
    void noteDirty(Rect imageRect, std::uint64_t versionBefore); // box.partialRendering
    // Pixels edited in `r` on a layer with adjustments/colors: the adjusted pictures made again
    // only around it (`r` grows by the adjustments' reach); true when displayImage() is current
    // again (its mipmaps can follow in `r`).
    bool adjustRegion(Rect& r) const;
    const Image& displayImage() const; // image_ or adjusted_ (full size)
    // Below 100 % with adjustments: the image reduced to mipmap `level` first, then
    // turned and adjusted there (much less work for big sources)
    const Image& levelImage(int level) const;
    void temporalStates(int level, detail::TemporalState*& prev, detail::TemporalState*& next) const;
    mutable std::vector<Image> rawMips_;      // image_ halved (unturned), level 1..
    mutable std::vector<Image> levelImages_;  // adjusted, index = level
    mutable std::vector<char> levelValid_;
    mutable bool levelsDirty_ = true;         // the raw image changed: rawMips_ too
    mutable int viewLevel_ = 0;               // the level the view used last: it owns the temporal state
    // a video frame decoded reduced (zoomed out while playing): image_ is `frameLevel_`
    // times halved, fullSize_ the video's size, which stays the layer's size
    int frameLevel_ = 0;
    Size fullSize_;
    Size ownSize() const { return frameLevel_ > 0 ? fullSize_ : image_.size(); } // unturned, in layer pixels
    // 16-bit copy of image_: a deep video frame, or the enhanced still's
    std::shared_ptr<const detail::DeepImage> deep_, unenhancedDeep_;
    mutable std::shared_ptr<detail::DeepImage> deepTurned_;                 // deep_ turned (rotation)
    mutable std::vector<std::shared_ptr<detail::DeepImage>> rawDeepMips_;   // deep_ halved, level 1..
    bool wantsDeep() const;   // the adjustments need the precision (16-bit frames are asked for)
    void updateDeepRequest(); // tells the media source
    // deep_ when it belongs to image_ and the adjustments use it, else null
    const detail::DeepImage* deepFor(const Image& base) const;
    std::string name_;
    bool visible_ = true;
    double opacity_ = 1.0;
    BlendMode blendMode_ = BlendMode::Normal;
    Image image_;
    std::string error_;
    int page_ = 0;
    std::string source_;
    // Downscaled copies for rendering below 100 % (level i = 1/2^(i+1)),
    // built on demand by the renderer, dropped whenever the image changes.
    mutable std::vector<Image> mipmaps_;
    // Increases whenever what this layer draws changes (image, frame, mask,
    // vector raster); the renderer's layer cache compares it.
    mutable std::uint64_t renderVersion_ = 0;
    // vector content and its cached raster for the current zoom
    std::shared_ptr<const detail::SvgDocument> vector_;
    std::shared_ptr<const detail::TextLayout> text_; // a text layer: its layout (vector_ draws it)
    LayerStyle style_;
    mutable std::shared_ptr<detail::StyleCache> styleCache_;
    // renderVersion_ bumps for view rasters and transforms (the effects don't change with them)
    mutable std::uint64_t viewBumps_ = 0;
    // what painting changed since the style's effects were made (shape pixels, content versions)
    mutable Rect styleDirty_;
    std::uint64_t styleDirtyFrom_ = 0, styleDirtyTo_ = 0;
    // media and the frame currently in image_
    std::unique_ptr<detail::MediaSource> media_;
    long mediaFrame_ = -1;
    Image unenhanced_;          // the decoded frame while image_ is its enhanced still
    // filters the host left out for one frame (StillEnhanceEvent::cancel): EnhanceStep bits
    std::uint32_t frameSkip_ = 0;
    long frameSkipFrame_ = -1;
    AdjustmentSettings applied() const; // adjust_ without them (what the pictures use)
    bool stillEnhanced_ = false;
    double delay_ = 0.0;
    double volume_ = 100.0;
    mutable Image upscaled_; // zoom.enhancedUpscaling: the visible part at the zoom factor
    mutable Image downscaled_; // zoom.downscaleFilter below 100 %
    mutable Image maskRaster_; // above 100 % with a vector mask: the effective mask of the visible part at the zoom
    mutable double maskRasterFactor_ = 0.0, maskRasterX_ = 0.0, maskRasterY_ = 0.0;
    mutable std::uint64_t maskRasterVersion_ = 0;
    mutable bool maskRasterNearest_ = false;
    mutable double downFactor_ = 0.0, downOriginX_ = 0.0, downOriginY_ = 0.0;
    mutable std::uint64_t downVersion_ = 0;
    mutable int downFilter_ = 0;
    mutable double upFactor_ = 0.0, upOriginX_ = 0.0, upOriginY_ = 0.0;
    mutable std::uint64_t upVersion_ = 0; // renderVersion_ it was made for
    mutable Image vectorRaster_;
    mutable double vectorFactor_ = 0.0;
    std::shared_ptr<const detail::GhostDocument> ghostDoc_; // EPS/PDF: re-rendered sharper when zoomed in
    mutable std::shared_ptr<detail::AsyncRaster> asyncRaster_;
    mutable double vectorMs_ = 0.0; // how long the last SVG raster took (slow ones go to a worker)
    mutable double vectorOriginX_ = 0.0, vectorOriginY_ = 0.0;
};

// A layer stack: box.layers (top level) or a group's children().
// Index 0 is the bottom layer (drawn first), the last index is on top.
class LMB_API Layers {
public:
    Layers(const Layers&) = delete;
    Layers& operator=(const Layers&) = delete;
    ~Layers();

    Layer& add();                        // on top
    Layer& insert(std::size_t index);    // index == count() adds on top
    Layer& addGroup(const std::string& name = std::string());
    // A file with layers (PSD/PSB) as a group (named after the file) holding its layer tree:
    // positions, visibility, opacity, blend modes, pass-through and isolated groups, layer
    // masks, clipping masks (applied as masks). Other files: an image layer as load() makes.
    // On top; nullptr (and `error`) when the file can't be loaded. `warnings`: what was left
    // out (adjustment / fill layers, layer effects, blend modes without an equivalent).
    // An undefined document takes the file's canvas size.
    Layer* addLayered(const std::string& path, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr);
    Layer& insertGroup(std::size_t index, const std::string& name = std::string());
    // remove/move return false when an onBefore* slot canceled.
    bool remove(std::size_t index);
    bool move(std::size_t from, std::size_t to);
    // One step toward the top (moveUp) or the bottom; false when the layer is already
    // there or an onBeforeLayerReorder slot canceled.
    bool moveUp(std::size_t index);
    bool moveDown(std::size_t index);
    void clear();                        // layers whose removal is canceled stay

    std::size_t count() const { return items_.size(); }
    bool empty() const { return items_.empty(); }

    // Throw std::out_of_range for invalid indexes.
    Layer& operator[](std::size_t index);
    const Layer& operator[](std::size_t index) const;

    std::optional<std::size_t> indexOf(const Layer& layer) const;

    // Finds a layer by path ("Group/Sub/Name") below this stack; nullptr if
    // there is none. With equal names the topmost one wins.
    Layer* find(const std::string& path);
    // All layers below this stack (recursively) that have `tag`, bottom to top.
    std::vector<Layer*> findByTag(const std::string& tag);

    Layer* owner() const { return owner_; } // the group these layers belong to (nullptr: box.layers)

private:
    friend class LoupeMediaBox;
    friend class Layer;
    Layers(detail::BoxImpl& d, Layer* owner);
    Layer& insertNew(std::size_t index, bool group, const std::string& name);
    void notifyRemoved(Layer& layer); // onLayerRemove for the layer and (first) all its descendants

    detail::BoxImpl& d_;
    Layer* owner_;
    std::vector<std::unique_ptr<Layer>> items_;
};

} // namespace lmb
