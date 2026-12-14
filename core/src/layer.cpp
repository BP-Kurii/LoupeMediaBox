// Layer and Layers: loading (images, animations, media, vector documents, pages, text),
// the layer tree, masks, adjustments and color conversion, pixel access for editing hosts,
// mipmaps and the zoom-dependent rasters (upscaled, downscaled, vector), and the cached
// layer style effects. Anything that changes what a layer draws bumps its render version,
// so the box's caches notice.

#include "lmb/layer.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <cmath>
#include <stdexcept>

#include "adjust.h"
#include "deep_image.h"
#include "box_impl.h"
#include "color/icc.h"
#include "lmb/image_loader.h"
#include "render_pool.h"
#include "media.h"
#include "media/ffmpeg_source.h"
#include "io/file_io.h"
#include "io/process.h"
#include "codecs/ghostscript.h"
#include "async_raster.h"
#include "codecs/codecs.h"
#include "svg/svg.h"
#include "text_layout.h"
#include "layer_style_render.h"
#include "font/font_index.h"
#include "pixel_ops.h"
#include "raster.h"
#include "downscale.h"

namespace lmb {

namespace detail {
struct LayerTemporal {
    TemporalState prev, cur; // after the previous frame / after the shown one
    long frame = -1;         // the media frame `cur` belongs to
    double time = -1.0;
};
} // namespace detail

namespace detail {
PointF turnPoint(PointF p, Size s, int turns) {
    switch (((turns % 4) + 4) % 4) {
    case 1: return {s.height - p.y, p.x};
    case 2: return {s.width - p.x, s.height - p.y};
    case 3: return {p.y, s.width - p.x};
    default: return p;
    }
}
} // namespace detail

// ---- Layer -----------------------------------------------------------------

Layer::Layer(detail::BoxImpl& d, Layers* container, bool group)
    : name([this]() -> const std::string& { return name_; },
           [this](const std::string& v) { name_ = v; }),
      visible([this]() -> const bool& { return visible_; },
              [this](const bool& v) {
                  if (visible_ == v)
                      return;
                  Cancelable cancel;
                  d_.box.onBeforeLayerVisibilityChange.notify(*this, v, cancel);
                  if (cancel.canceled())
                      return;
                  visible_ = v;
                  d_.box.onLayerVisibilityChange.notify(*this);
                  d_.requestUpdate();
              }),
      opacity([this]() -> const double& { return opacity_; },
              [this](const double& v) {
                  if (!std::isfinite(v))
                      return;
                  const double c = std::clamp(v, 0.0, 1.0);
                  if (c == opacity_)
                      return;
                  opacity_ = c;
                  d_.box.onLayerStyleChange.notify(*this);
                  d_.requestUpdate();
              }),
      blendMode([this]() -> const BlendMode& { return blendMode_; },
                [this](const BlendMode& v) {
                    if (v == blendMode_ || static_cast<int>(v) >= kBlendModeCount) // the enum is unsigned
                        return;
                    blendMode_ = v;
                    d_.box.onLayerStyleChange.notify(*this);
                    d_.requestUpdate();
                }),
      blendScope([this]() -> const BlendScope& { return blendScope_; },
                 [this](const BlendScope& v) {
                     if (v == blendScope_ || static_cast<int>(v) > 2)
                         return;
                     blendScope_ = v;
                     d_.box.onLayerStyleChange.notify(*this);
                     d_.requestUpdate();
                 }),
      delay([this]() -> const double& { return delay_; },
            [this](const double& v) {
                if (!std::isfinite(v) || v < 0.0 || v == delay_)
                    return;
                delay_ = v;
                if (media_) {
                    d_.updateDuration();
                    detail::LayerAccess::showMediaFrame(*this, d_.playback.time - delay_);
                    d_.syncAudio();
                    d_.requestUpdate();
                }
            }),
      volume([this]() -> const double& { return volume_; },
             [this](const double& v) {
                 if (!std::isfinite(v))
                     return;
                 const double c = std::clamp(v, 0.0, 100.0);
                 if (c == volume_)
                     return;
                 volume_ = c;
                 if (media_)
                     d_.syncAudio();
             }),
      rotation([this]() -> const Rotation& { return rotation_; }, [this](const Rotation& r) { setRotation(r); }),
      maskEnabled([this]() -> const bool& { return maskEnabled_; },
                  [this](const bool& v) {
                      if (v == maskEnabled_)
                          return;
                      maskEnabled_ = v;
                      d_.box.onLayerStyleChange.notify(*this);
                      d_.requestUpdate();
                  }),
      maskInverted([this]() -> const bool& { return maskInverted_; },
                   [this](const bool& v) {
                       if (v == maskInverted_)
                           return;
                       maskInverted_ = v;
                       maskChanged();
                   }),
      editLocked([this]() -> const bool& { return editLocked_; }, [this](const bool& v) { editLocked_ = v; }),
      colorManaged([this]() -> const bool& { return colorManaged_; },
                   [this](const bool& v) {
                       if (colorManaged_ != v) {
                           colorManaged_ = v;
                           colorChanged();
                       }
                   }),
      adjustments(adjustmentsStorage_),
      transform(transformStorage_),
      d_(d),
      container_(container),
      children_(group ? std::unique_ptr<Layers>(new Layers(d, this)) : nullptr),
      adjustmentsStorage_(*this),
      transformStorage_(*this) {}

Layer::~Layer() = default;

// Out of line (not in the header): a program built against an older version reads them through
// the library, so the private members may change within a major version.
const ColorProfile& Layer::colorProfile() const { return colorProfile_; }
bool Layer::pixelsLocked() const { return pixelsLocked_; }
bool Layer::pixelsModified() const { return pixelsModified_; }
bool Layer::hasMask() const { return !mask_.isNull(); }
const Image& Layer::mask() const { return mask_; }
bool Layer::hasVectorMask() const { return !vectorMask_.isEmpty(); }
const VectorPath& Layer::vectorMask() const { return vectorMask_; }
const std::vector<std::string>& Layer::tags() const { return tags_; }
bool Layer::isGroup() const { return children_ != nullptr; }
int Layer::page() const { return page_; }
bool Layer::isVector() const { return vector_ != nullptr; }
const LayerStyle& Layer::style() const { return style_; }
bool Layer::isText() const { return text_ != nullptr; }
bool Layer::isMedia() const { return media_ != nullptr; }
bool Layer::isStillEnhanced() const { return stillEnhanced_; }
const Image& Layer::image() const { return image_; }
bool Layer::hasError() const { return !error_.empty(); }
const std::string& Layer::errorMessage() const { return error_; }
const std::string& Layer::source() const { return source_; }
std::size_t Layers::count() const { return items_.size(); }
bool Layers::empty() const { return items_.empty(); }
Layer* Layers::owner() const { return owner_; }

bool Layer::hasTag(const std::string& tag) const { return std::find(tags_.begin(), tags_.end(), tag) != tags_.end(); }

bool Layer::addTag(const std::string& tag) {
    if (hasTag(tag))
        return false;
    tags_.push_back(tag);
    return true;
}

bool Layer::removeTag(const std::string& tag) {
    const auto it = std::find(tags_.begin(), tags_.end(), tag);
    if (it == tags_.end())
        return false;
    tags_.erase(it);
    return true;
}

void Layer::setTags(std::vector<std::string> tags) {
    tags_.clear();
    for (std::string& t : tags)
        if (!hasTag(t))
            tags_.push_back(std::move(t));
}

// ---- adjustments -----------------------------------------------------

// ---- color ----------------------------------------------------------

void Layer::setColorProfile(ColorProfile profile) {
    if (profile == colorProfile_)
        return;
    colorProfile_ = std::move(profile);
    colorChanged();
}

const detail::ColorTransform* Layer::colorTransform() const {
    if (!colorManaged_ || children_ || image_.isNull())
        return nullptr;
    if (colorKey_ != d_.colorRevision) {
        colorXform_ = detail::ColorTransform::create(colorProfile_, d_.document.colorProfile);
        colorKey_ = d_.colorRevision;
    }
    return colorXform_.get();
}

void Layer::colorChanged() {
    colorKey_ = 0; // the transform again
    adjustedDirty_ = true;
    levelValid_.clear();
    mipmaps_.clear();
    levelsDirty_ = true;
    vectorRaster_ = Image();
    vectorFactor_ = 0.0;
    ++renderVersion_;
    d_.requestUpdate();
}

const detail::DeepImage* detail::LayerAccess::deep(const Layer& layer) { return layer.deep_.get(); }

void detail::LayerAccess::colorChanged(Layer& layer) {
    layer.colorChanged();
    if (layer.children_)
        for (std::size_t i = 0; i < layer.children_->count(); ++i)
            colorChanged((*layer.children_)[i]);
}

AdjustmentSettings Layer::applied() const {
    if (!frameSkip_ || frameSkipFrame_ != mediaFrame_)
        return adjust_;
    // filters the host left out for this frame (StillEnhanceEvent::cancel)
    AdjustmentSettings s = adjust_;
    auto off = [&](EnhanceStep st) { return (frameSkip_ & enhanceStepBit(st)) != 0; };
    if (off(EnhanceStep::Deblock)) s.deblock = 0;
    if (off(EnhanceStep::Dering)) s.dering = 0;
    if (off(EnhanceStep::Deband)) s.deband = 0;
    if (off(EnhanceStep::DenoiseSpatial)) s.denoiseLumaSpatial = s.denoiseChromaSpatial = 0;
    if (off(EnhanceStep::DenoiseTemporal)) s.denoiseLumaTemporal = s.denoiseChromaTemporal = 0;
    if (off(EnhanceStep::AntiFlicker)) s.antiFlicker = 0;
    if (off(EnhanceStep::ShadowsHighlights)) s.shadows = s.highlights = 0;
    if (off(EnhanceStep::Sharpen)) s.sharpen = 0;
    if (off(EnhanceStep::Grain)) s.grainVariance = 0;
    if (off(EnhanceStep::Tone)) {
        const AdjustmentSettings def;
        s.brightness = def.brightness;
        s.contrast = def.contrast;
        s.gamma = def.gamma;
        s.saturation = def.saturation;
        s.hue = def.hue;
        s.threshold = false;
    }
    return s;
}

void detail::LayerAccess::skipFilters(Layer& layer, std::uint32_t steps) {
    const std::uint32_t mask = steps & ~(enhanceStepBit(EnhanceStep::Merge) | enhanceStepBit(EnhanceStep::RepairBlocks) |
                                         enhanceStepBit(EnhanceStep::Deblur) | enhanceStepBit(EnhanceStep::MotionDeblur));
    if (mask == layer.frameSkip_ && layer.frameSkipFrame_ == layer.mediaFrame_)
        return;
    layer.frameSkip_ = mask;
    layer.frameSkipFrame_ = layer.mediaFrame_;
    layer.adjustedDirty_ = true;
    layer.levelsDirty_ = true;
    layer.mipmaps_.clear();
    ++layer.renderVersion_;
}

std::uint32_t detail::LayerAccess::filterSteps(const Layer& layer) {
    std::uint32_t steps = 0;
    if (!layer.adjustEnabled_)
        return steps;
    const AdjustmentSettings& a = layer.adjust_;
    const AdjustmentSettings def;
    auto on = [&](bool b, EnhanceStep st) {
        if (b)
            steps |= enhanceStepBit(st);
    };
    on(a.deblock > 0, EnhanceStep::Deblock);
    on(a.dering > 0, EnhanceStep::Dering);
    on(a.deband > 0, EnhanceStep::Deband);
    on(a.denoiseLumaSpatial > 0 || a.denoiseChromaSpatial > 0, EnhanceStep::DenoiseSpatial);
    on(a.denoiseLumaTemporal > 0 || a.denoiseChromaTemporal > 0, EnhanceStep::DenoiseTemporal);
    on(a.antiFlicker > 0, EnhanceStep::AntiFlicker);
    on(a.shadows > 0 || a.highlights > 0, EnhanceStep::ShadowsHighlights);
    on(a.sharpen > 0, EnhanceStep::Sharpen);
    on(a.grainVariance > 0, EnhanceStep::Grain);
    on(a.brightness != def.brightness || a.contrast != def.contrast || a.gamma != def.gamma || a.saturation != def.saturation ||
           a.hue != def.hue || a.threshold,
       EnhanceStep::Tone);
    return steps;
}

const Image& Layer::displayImage() const {
    const bool adjust = adjustEnabled_ && !applied().isIdentity();
    const int turns = static_cast<int>(rotation_);
    const detail::ColorTransform* xf = colorTransform();
    if ((!adjust && turns == 0 && !xf) || image_.isNull())
        return image_;
    if (adjustedDirty_) {
        // the grain follows the frame: the same frame (paused, stepped back) gets the same grain
        const auto seed = static_cast<std::uint32_t>(mediaFrame_ < 0 ? 0 : mediaFrame_);
        detail::TemporalState* prev = nullptr;
        detail::TemporalState* next = nullptr;
        temporalStates(0, prev, next);
        const detail::DeepImage* deep = adjust ? deepFor(image_) : nullptr;
        if (turns != 0) {
            detail::rotateImage(image_, rotated_, turns); // reuses rotated_'s storage (video frames)
            int gx = 0, gy = 0;
            detail::blockGridOf(image_.size(), turns, gx, gy); // the codec's blocks turned along
            if (deep) {
                if (!deepTurned_)
                    deepTurned_ = std::make_shared<detail::DeepImage>();
                detail::rotateDeep(*deep, *deepTurned_, turns);
                deep = deepTurned_.get();
            }
            if (adjust)
                detail::applyAdjustments(rotated_, applied(), seed, prev, next, gx, gy, 8, deep);
            if (xf)
                xf->apply(rotated_);
        } else if (adjust) {
            detail::applyAdjustments(image_, adjusted_, applied(), seed, prev, next, 0, 0, 8, deep);
            if (xf)
                xf->apply(adjusted_);
        } else {
            xf->apply(image_, adjusted_); // only the colors
        }
        adjustedDirty_ = false;
    }
    return turns != 0 ? rotated_ : adjusted_;
}

// Temporal filters: the state after the previous frame of the playing media, for the
// level the view uses (other levels -- saving, the minimap -- go without). A frame done
// again (paused, settings changed) starts from the same previous state; a jump (seek,
// loop, more than 0.25 s) starts again.
void Layer::temporalStates(int level, detail::TemporalState*& prev, detail::TemporalState*& next) const {
    prev = next = nullptr;
    if (!(adjustEnabled_ && applied().isTemporal() && media_)) {
        temporal_.reset(); // not needed (any more): the memory goes
        return;
    }
    if (level + frameLevel_ != viewLevel_) // (`level` counts from image_, which may be reduced)
        return;
    if (!temporal_)
        temporal_ = std::make_unique<detail::LayerTemporal>();
    detail::LayerTemporal& tm = *temporal_;
    if (mediaFrame_ != tm.frame) {
        const bool continuous = tm.frame >= 0 && mediaTime_ > tm.time && mediaTime_ - tm.time <= 0.25;
        if (continuous)
            std::swap(tm.prev, tm.cur);
        else
            tm.prev.reset();
        tm.frame = mediaFrame_;
        tm.time = mediaTime_;
    }
    prev = &tm.prev;
    next = &tm.cur;
}

namespace {
// The settings' pixel sizes are in image pixels: scaled to a reduced picture (`scale` = its
// width / the full width); `gridSize` = the compression block grid there.
AdjustmentSettings scaledSettings(AdjustmentSettings s, double scale, int& gridSize) {
    s.sharpenRadius = std::max(0.3, s.sharpenRadius * scale);
    if (s.shadowRadius > 0) // (automatic: 2 % of the image anyway)
        s.shadowRadius = std::max(1.0, s.shadowRadius * scale);
    gridSize = std::max(1, static_cast<int>(std::lround(8.0 * scale)));
    return s;
}
} // namespace

const Image& Layer::levelImage(int level) const {
    if (levelsDirty_) {
        rawMips_.clear();
        rawDeepMips_.clear();
        levelValid_.clear();
        levelsDirty_ = false;
    }
    if (static_cast<int>(levelValid_.size()) <= level) {
        levelValid_.resize(static_cast<std::size_t>(level) + 1, 0);
        levelImages_.resize(static_cast<std::size_t>(level) + 1);
    }
    if (levelValid_[static_cast<std::size_t>(level)])
        return levelImages_[static_cast<std::size_t>(level)];
    while (static_cast<int>(rawMips_.size()) < level) { // the decoded image halved (before turning: cheaper)
        const Image& from = rawMips_.empty() ? image_ : rawMips_.back();
        if (from.width() <= 1 && from.height() <= 1)
            break;
        rawMips_.push_back(detail::halveImage(from));
    }
    const Image& raw = rawMips_.empty() ? image_ : rawMips_[static_cast<std::size_t>(std::min(level, static_cast<int>(rawMips_.size()))) - 1];
    // the 16-bit copy reduced alongside
    const detail::DeepImage* deep = deepFor(image_);
    if (deep) {
        while (static_cast<int>(rawDeepMips_.size()) < static_cast<int>(rawMips_.size()))
            rawDeepMips_.push_back(std::make_shared<detail::DeepImage>(detail::halveDeep(rawDeepMips_.empty() ? *deep : *rawDeepMips_.back())));
        if (!rawDeepMips_.empty())
            deep = rawDeepMips_[static_cast<std::size_t>(std::min(level, static_cast<int>(rawDeepMips_.size()))) - 1].get();
        if (deep->size() != raw.size())
            deep = nullptr;
    }
    const int turns = static_cast<int>(rotation_);
    Image& out = levelImages_[static_cast<std::size_t>(level)];
    int gridSize = 8; // (a reduced frame: scaled from its full size)
    const AdjustmentSettings s = scaledSettings(applied(), static_cast<double>(raw.width()) / std::max(1, ownSize().width), gridSize);
    int gx = 0, gy = 0;
    detail::blockGridOf(raw.size(), turns, gx, gy, gridSize);
    detail::TemporalState* prev = nullptr;
    detail::TemporalState* next = nullptr;
    temporalStates(level, prev, next);
    const auto seed = static_cast<std::uint32_t>(mediaFrame_ < 0 ? 0 : mediaFrame_);
    detail::DeepImage turnedDeep;
    if (deep && turns != 0) {
        detail::rotateDeep(*deep, turnedDeep, turns);
        deep = &turnedDeep;
    }
    if (turns != 0) {
        detail::rotateImage(raw, out, turns);
        detail::applyAdjustments(out, s, seed, prev, next, gx, gy, gridSize, deep);
    } else {
        detail::applyAdjustments(raw, out, s, seed, prev, next, 0, 0, gridSize, deep);
    }
    if (const detail::ColorTransform* xf = colorTransform())
        xf->apply(out);
    levelValid_[static_cast<std::size_t>(level)] = 1;
    return out;
}

// 16 bits only while paused: playing 5.3K with them costs ~100 ms per frame (decoding the
// 16-bit copy, reducing and filtering it), and moving noisy footage hardly shows the gain
bool Layer::wantsDeep() const { return media_ && adjustEnabled_ && detail::usesDeep(applied()) && !d_.playback.playing; }

void Layer::updateDeepRequest() {
    if (media_)
        media_->setDeep(wantsDeep());
}

const detail::DeepImage* Layer::deepFor(const Image& base) const {
    if (!deep_ || deep_->size() != base.size() || !detail::usesDeep(applied()))
        return nullptr;
    return deep_.get();
}

Size Layer::size() const {
    const Size s = ownSize();
    return static_cast<int>(rotation_) % 2 ? Size{s.height, s.width} : s;
}

void Layer::setRotation(Rotation r) {
    if (r == rotation_ || static_cast<int>(r) > 3) // the enum is unsigned
        return;
    // only the layer turns: the document, markers and view stay (the whole picture: document.turn)
    rotation_ = r;
    adjustedDirty_ = true;
    mipmaps_.clear();
    levelsDirty_ = true;
    if (rotation_ == Rotation::None)
        rotated_ = Image();
    else
        adjusted_ = Image(); // the adjustments go into rotated_
    vectorRaster_ = Image();
    vectorFactor_ = 0.0;
    effectiveMaskDirty_ = true; // the masks turn with the layer
    maskMipmaps_.clear();
    ++renderVersion_;
    d_.box.onLayerRotationChange.notify(*this);
    d_.contentChanged();
}

void Layer::adjustmentsChanged() {
    updateDeepRequest(); // (a 16-bit source sends 16-bit frames while the adjustments use them)
    adjustedDirty_ = true;
    levelValid_.clear();
    if (!adjustEnabled_ || applied().isIdentity() || rotation_ != Rotation::None)
        adjusted_ = Image(); // not needed (any more)
    mipmaps_.clear();
    levelsDirty_ = true;
    vectorRaster_ = Image(); // rendered (and adjusted) again
    vectorFactor_ = 0.0;
    ++renderVersion_;
    d_.box.onLayerAdjustmentChange.notify(*this);
    d_.requestUpdate();
    if (media_)
        d_.box.onTickRequest.notify(); // a paused video's still may need doing again (deblurring)
}

namespace {
template <typename T>
Property<T> adjustProperty(Layer& l, AdjustmentSettings& s, T AdjustmentSettings::*member, void (*changed)(Layer&)) {
    return Property<T>([&s, member]() -> const T& { return s.*member; },
                       [&l, &s, member, changed](const T& v) {
                           AdjustmentSettings n = s;
                           n.*member = v;
                           n = detail::clampAdjustments(n);
                           if (n == s)
                               return;
                           s = n;
                           changed(l);
                       });
}
} // namespace

Adjustments::Adjustments(Layer& l)
    : enabled([&l]() -> const bool& { return l.adjustEnabled_; },
              [&l](const bool& v) {
                  if (v == l.adjustEnabled_)
                      return;
                  l.adjustEnabled_ = v;
                  l.adjustmentsChanged();
              }),
      brightness(adjustProperty(l, l.adjust_, &AdjustmentSettings::brightness, [](Layer& x) { x.adjustmentsChanged(); })),
      contrast(adjustProperty(l, l.adjust_, &AdjustmentSettings::contrast, [](Layer& x) { x.adjustmentsChanged(); })),
      gamma(adjustProperty(l, l.adjust_, &AdjustmentSettings::gamma, [](Layer& x) { x.adjustmentsChanged(); })),
      saturation(adjustProperty(l, l.adjust_, &AdjustmentSettings::saturation, [](Layer& x) { x.adjustmentsChanged(); })),
      hue(adjustProperty(l, l.adjust_, &AdjustmentSettings::hue, [](Layer& x) { x.adjustmentsChanged(); })),
      sharpen(adjustProperty(l, l.adjust_, &AdjustmentSettings::sharpen, [](Layer& x) { x.adjustmentsChanged(); })),
      sharpenRadius(adjustProperty(l, l.adjust_, &AdjustmentSettings::sharpenRadius, [](Layer& x) { x.adjustmentsChanged(); })),
      grainVariance(adjustProperty(l, l.adjust_, &AdjustmentSettings::grainVariance, [](Layer& x) { x.adjustmentsChanged(); })),
      deblock(adjustProperty(l, l.adjust_, &AdjustmentSettings::deblock, [](Layer& x) { x.adjustmentsChanged(); })),
      dering(adjustProperty(l, l.adjust_, &AdjustmentSettings::dering, [](Layer& x) { x.adjustmentsChanged(); })),
      deband(adjustProperty(l, l.adjust_, &AdjustmentSettings::deband, [](Layer& x) { x.adjustmentsChanged(); })),
      denoiseLumaSpatial(adjustProperty(l, l.adjust_, &AdjustmentSettings::denoiseLumaSpatial, [](Layer& x) { x.adjustmentsChanged(); })),
      denoiseLumaTemporal(adjustProperty(l, l.adjust_, &AdjustmentSettings::denoiseLumaTemporal, [](Layer& x) { x.adjustmentsChanged(); })),
      denoiseChromaSpatial(adjustProperty(l, l.adjust_, &AdjustmentSettings::denoiseChromaSpatial, [](Layer& x) { x.adjustmentsChanged(); })),
      denoiseChromaTemporal(adjustProperty(l, l.adjust_, &AdjustmentSettings::denoiseChromaTemporal, [](Layer& x) { x.adjustmentsChanged(); })),
      antiFlicker(adjustProperty(l, l.adjust_, &AdjustmentSettings::antiFlicker, [](Layer& x) { x.adjustmentsChanged(); })),
      shadows(adjustProperty(l, l.adjust_, &AdjustmentSettings::shadows, [](Layer& x) { x.adjustmentsChanged(); })),
      highlights(adjustProperty(l, l.adjust_, &AdjustmentSettings::highlights, [](Layer& x) { x.adjustmentsChanged(); })),
      shadowRadius(adjustProperty(l, l.adjust_, &AdjustmentSettings::shadowRadius, [](Layer& x) { x.adjustmentsChanged(); })),
      deblur(adjustProperty(l, l.adjust_, &AdjustmentSettings::deblur, [](Layer& x) { x.adjustmentsChanged(); })),
      deblurRadius(adjustProperty(l, l.adjust_, &AdjustmentSettings::deblurRadius, [](Layer& x) { x.adjustmentsChanged(); })),
      motionDeblur(adjustProperty(l, l.adjust_, &AdjustmentSettings::motionDeblur, [](Layer& x) { x.adjustmentsChanged(); })),
      motionDeblurShutter(adjustProperty(l, l.adjust_, &AdjustmentSettings::motionDeblurShutter, [](Layer& x) { x.adjustmentsChanged(); })),
      repairBlocks(adjustProperty(l, l.adjust_, &AdjustmentSettings::repairBlocks, [](Layer& x) { x.adjustmentsChanged(); })),
      threshold(adjustProperty(l, l.adjust_, &AdjustmentSettings::threshold, [](Layer& x) { x.adjustmentsChanged(); })),
      thresholdLevel(adjustProperty(l, l.adjust_, &AdjustmentSettings::thresholdLevel, [](Layer& x) { x.adjustmentsChanged(); })),
      layer_(l) {}

AdjustmentSettings Adjustments::settings() const { return layer_.adjust_; }

void Adjustments::setSettings(const AdjustmentSettings& s) {
    const AdjustmentSettings n = detail::clampAdjustments(s);
    if (n == layer_.adjust_)
        return;
    layer_.adjust_ = n;
    layer_.adjustmentsChanged();
}

void Adjustments::reset() { setSettings(AdjustmentSettings{}); }

bool Adjustments::isActive() const { return layer_.adjustEnabled_ && !layer_.adjust_.isIdentity(); }

Image Layer::composite(bool withAdjustments) const { return d_.box.compositeOf(*this, withAdjustments); }

bool Layer::save(const std::string& path, const ISaveOptions& options, std::string* error) const {
    const Image img = composite(options.withAdjustments);
    if (img.isNull()) {
        if (error)
            *error = "nothing to save: the layer is empty";
        return false;
    }
    return options.save(img, path, error);
}

bool Layer::save(const std::string& path, std::string* error) const {
    const std::unique_ptr<ISaveOptions> options = ISaveOptions::forPath(path);
    if (!options) {
        if (error)
            *error = "unknown file extension (supported: .png, .bmp, .jpg, .gif, .tif, .webp, .tga, .ico, .pnm, .qoi): " + path;
        return false;
    }
    return save(path, *options, error);
}

void Layer::maskChanged() {
    effectiveMaskDirty_ = true;
    ++renderVersion_;
    maskMipmaps_.clear();
    d_.box.onLayerStyleChange.notify(*this);
    d_.requestUpdate();
}

// ---- pixel access ----

namespace {
// dst pixels [x0, x1) x [y0, y1) again from src (one level up), like halveImage
void halveRegion(const Image& src, Image& dst, int x0, int y0, int x1, int y1) {
    auto load = [](const std::uint8_t* p) {
        std::uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    };
    for (int y = y0; y < y1; ++y) {
        const std::uint8_t* r0 = src.scanLine(std::min(2 * y, src.height() - 1));
        const std::uint8_t* r1 = src.scanLine(std::min(2 * y + 1, src.height() - 1));
        std::uint8_t* d = dst.scanLine(y) + static_cast<std::size_t>(x0) * 4u;
        for (int x = x0; x < x1; ++x, d += 4) {
            const std::size_t a0 = static_cast<std::size_t>(std::min(2 * x, src.width() - 1)) * 4u;
            const std::size_t a1 = static_cast<std::size_t>(std::min(2 * x + 1, src.width() - 1)) * 4u;
            const std::uint32_t a = load(r0 + a0), b = load(r0 + a1), cc = load(r1 + a0), e = load(r1 + a1);
            const std::uint32_t lo = (a & 0x00FF00FFu) + (b & 0x00FF00FFu) + (cc & 0x00FF00FFu) + (e & 0x00FF00FFu) + 0x00020002u;
            const std::uint32_t hi = ((a >> 8) & 0x00FF00FFu) + ((b >> 8) & 0x00FF00FFu) + ((cc >> 8) & 0x00FF00FFu) +
                                     ((e >> 8) & 0x00FF00FFu) + 0x00020002u;
            const std::uint32_t out = ((lo >> 2) & 0x00FF00FFu) | (((hi >> 2) & 0x00FF00FFu) << 8);
            std::memcpy(d, &out, 4);
        }
    }
}
} // namespace

Image* Layer::lockPixels() {
    if (isGroup() || isMedia() || isVector() || image_.isNull() || editLocked_ || pixelsLocked_)
        return nullptr;
    pixelsLocked_ = true;
    return &image_;
}

void Layer::unlockPixels(Rect changed) {
    if (!pixelsLocked_)
        return;
    pixelsLocked_ = false;
    const Rect r = changed.intersected({0, 0, image_.width(), image_.height()});
    if (r.isEmpty())
        return;
    pixelsModified_ = true;
    deep_.reset(); // (the 16-bit copy is the old picture now)
    const bool plain = (!adjustEnabled_ || applied().isIdentity()) && rotation_ == Rotation::None && !colorTransform();
    Rect grown = r;
    if (plain || adjustRegion(grown)) { // the mipmaps (from image_ / the adjusted picture): only the changed part again
        Rect cur = grown;
        const Image* from = &displayImage();
        for (Image& level : mipmaps_) {
            const int x0 = cur.x / 2, y0 = cur.y / 2;
            const int x1 = std::min(level.width(), (cur.right() + 1) / 2), y1 = std::min(level.height(), (cur.bottom() + 1) / 2);
            halveRegion(*from, level, x0, y0, x1, y1);
            cur = {x0, y0, x1 - x0, y1 - y0};
            from = &level;
        }
    } else {
        mipmaps_.clear();
    }
    if (plain)
        adjustedDirty_ = true; // (adjustRegion keeps it)
    levelsDirty_ = true;
    const std::uint64_t before = renderVersion_++;
    noteDirty(r, before);
    d_.box.onLayerPixelsChange.notify(*this, r);
    d_.requestUpdate();
}

Image* Layer::lockMaskPixels() {
    if (mask_.isNull() || editLocked_ || maskLocked_)
        return nullptr;
    maskLocked_ = true;
    return &mask_;
}

void Layer::unlockMaskPixels(Rect changed) {
    if (!maskLocked_)
        return;
    maskLocked_ = false;
    if (changed.intersected({0, 0, mask_.width(), mask_.height()}).isEmpty())
        return;
    pixelsModified_ = true;
    const std::uint64_t before = renderVersion_;
    maskChanged();
    noteDirty(changed.intersected({0, 0, mask_.width(), mask_.height()}), before);
}

// box.partialRendering: tells the box which part of the document an edit changed (the
// rectangle in image() pixels, turned and transformed like the layer is shown). Not with
// active adjustments: sharpening, denoising and the like spread beyond the rectangle.
void Layer::noteDirty(Rect r, std::uint64_t before) {
    if (r.isEmpty())
        return;
    if (style_.active()) { // the effects are made again only around the changes (LayerAccess::style)
        const std::uint64_t from = before - viewBumps_, to = renderVersion_ - viewBumps_;
        if (styleDirtyTo_ == from && !styleDirty_.isEmpty()) {
            styleDirty_ = styleDirty_.united(r);
        } else {
            styleDirty_ = r;
            styleDirtyFrom_ = from;
        }
        styleDirtyTo_ = to;
    }
    // the adjustments carry a change this far (sharpening, deblocking ...); unbounded: no note
    double spread = 0.0;
    if (adjustEnabled_ && !applied().isIdentity()) {
        spread = detail::adjustmentSpread(applied(), image_.size());
        if (spread < 0.0 || (spread > 0.0 && !transform.isIdentity()))
            return; // (a complete render)
        const int s = static_cast<int>(std::ceil(spread));
        r = {r.x - s, r.y - s, r.width + 2 * s, r.height + 2 * s};
    }
    const int turns = static_cast<int>(rotation_);
    const Size s = image_.isNull() ? mask_.size() : image_.size();
    RectF shown{static_cast<double>(r.x), static_cast<double>(r.y), static_cast<double>(r.width), static_cast<double>(r.height)};
    if (turns != 0) {
        const PointF a = detail::turnPoint({shown.x, shown.y}, s, turns), b = detail::turnPoint({shown.right(), shown.bottom()}, s, turns);
        shown = {std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)};
    }
    const RectF doc = transform.isIdentity() ? shown : transform.matrix().mapRect(shown);
    if (!style_.active()) {
        d_.noteDirty(this, doc, before, renderVersion_, spread);
    } else if (detail::styleIsLocal(style_) && transform.isIdentity() && !isVector()) {
        // the effects change as far as they reach (the frame then only there)
        const double reach = detail::styleReach(style_, 1.0);
        const RectF grownDoc{doc.x - reach, doc.y - reach, doc.width + 2 * reach, doc.height + 2 * reach};
        d_.noteDirty(this, grownDoc, before, renderVersion_, spread + reach);
    }
}

namespace {
Image copyPart(const Image& src, Rect r) {
    r = r.intersected({0, 0, src.width(), src.height()});
    if (r.isEmpty())
        return Image();
    Image out(r.width, r.height);
    for (int y = 0; y < r.height; ++y)
        std::memcpy(out.scanLine(y), src.scanLine(r.y + y) + static_cast<std::size_t>(r.x) * 4u, static_cast<std::size_t>(r.width) * 4u);
    return out;
}
// the part of `part` at (x, y) that lies in dst; returns the changed rectangle
Rect pastePart(Image& dst, const Image& part, int x, int y) {
    const Rect r = Rect{x, y, part.width(), part.height()}.intersected({0, 0, dst.width(), dst.height()});
    for (int row = 0; row < r.height; ++row)
        std::memcpy(dst.scanLine(r.y + row) + static_cast<std::size_t>(r.x) * 4u,
                    part.scanLine(r.y - y + row) + static_cast<std::size_t>(r.x - x) * 4u, static_cast<std::size_t>(r.width) * 4u);
    return r;
}
} // namespace

Image Layer::copyRegion(Rect r) const { return copyPart(image_, r); }
Image Layer::copyMaskRegion(Rect r) const { return copyPart(mask_, r); }

bool Layer::pasteRegion(const Image& part, int x, int y) {
    if (part.isNull())
        return false;
    Image* px = lockPixels();
    if (!px)
        return false;
    unlockPixels(pastePart(*px, part, x, y));
    return true;
}

bool Layer::pasteMaskRegion(const Image& part, int x, int y) {
    if (part.isNull())
        return false;
    Image* px = lockMaskPixels();
    if (!px)
        return false;
    unlockMaskPixels(pastePart(*px, part, x, y));
    return true;
}

void Layer::setMask(const Image& mask) {
    // Store as gray: straight luminance x alpha.
    Image gray(mask.width(), mask.height());
    for (int y = 0; y < gray.height(); ++y) {
        const std::uint8_t* s = mask.scanLine(y);
        std::uint8_t* g = gray.scanLine(y);
        for (int x = 0; x < gray.width(); ++x, s += 4, g += 4) {
            // premultiplied: luminance of the premultiplied color = luminance x alpha
            const std::uint32_t v = (299u * s[2] + 587u * s[1] + 114u * s[0] + 500u) / 1000u;
            g[0] = g[1] = g[2] = static_cast<std::uint8_t>(v);
            g[3] = 255;
        }
    }
    mask_ = std::move(gray);
    maskChanged();
}

void Layer::clearMask() {
    if (mask_.isNull())
        return;
    mask_ = Image();
    maskChanged();
}

void Layer::setVectorMask(VectorPath path, FillRule rule) {
    vectorMask_ = std::move(path);
    vectorRule_ = rule;
    maskChanged();
}

void Layer::clearVectorMask() {
    if (vectorMask_.isEmpty())
        return;
    vectorMask_.clear();
    maskChanged();
}

void Layer::requireImageLayer(const char* what) const {
    if (isGroup())
        throw std::logic_error(std::string("Layer::") + what + ": a group has no image");
}

Layers& Layer::children() {
    if (!children_)
        throw std::logic_error("Layer::children: not a group");
    return *children_;
}

const Layers& Layer::children() const {
    if (!children_)
        throw std::logic_error("Layer::children: not a group");
    return *children_;
}

Layer* Layer::parent() const { return container_ ? container_->owner_ : nullptr; }

std::optional<std::size_t> Layer::index() const {
    return container_ ? container_->indexOf(*this) : std::nullopt;
}

std::string Layer::path() const {
    std::string p = name_;
    for (const Layer* g = parent(); g; g = g->parent())
        p = g->name_ + "/" + p;
    return p;
}

bool Layer::moveTo(Layers& target, std::size_t index) {
    // A group must not end up inside itself.
    for (Layer* g = target.owner_; g; g = g->parent())
        if (g == this)
            return false;
    Layers* source = container_;
    if (!source)
        return false;
    const auto from = source->indexOf(*this);
    if (!from)
        return false;
    if (&target == source) {
        const std::size_t to = std::min(index, source->count() - 1);
        return to == *from ? true : source->move(*from, to);
    }
    Cancelable cancel;
    d_.box.onBeforeLayerReorder.notify(*this, index, cancel);
    if (cancel.canceled())
        return false;
    const auto now = source->indexOf(*this); // a slot may have changed the stack
    if (!now)
        return false;
    std::unique_ptr<Layer> self = std::move(source->items_[*now]);
    source->items_.erase(source->items_.begin() + static_cast<std::ptrdiff_t>(*now));
    const std::size_t to = std::min(index, target.items_.size());
    target.items_.insert(target.items_.begin() + static_cast<std::ptrdiff_t>(to), std::move(self));
    container_ = &target;
    d_.box.onLayerReorder.notify(*this);
    d_.contentChanged();
    return true;
}

bool Layer::load(const std::string& path) { return loadPage(path, 0); }

int Layer::pageCount(const std::string& path) {
    std::vector<std::uint8_t> bytes;
    std::string error;
    if (!detail::readFile(path, bytes, error) || bytes.empty())
        return 0;
    const auto loader = detail::findImageLoader(bytes.data(), bytes.size());
    if (!loader)
        return 0;
    try {
        return std::max(0, loader->pageCount(bytes.data(), bytes.size()));
    } catch (const std::exception&) {
        return 0;
    }
}

bool Layer::loadPage(const std::string& path, int page) {
    requireImageLayer("load");
    Cancelable cancel;
    d_.box.onBeforeMediaLoad.notify(*this, path, cancel);
    if (cancel.canceled())
        return false;
    source_ = path;
    pixelsModified_ = false;
    page_ = 0;
    std::vector<std::uint8_t> bytes;
    std::string error;
    // Images are recognized from the start of the file; everything else goes to FFmpeg
    // (video files are not read into memory). TGA and SVGZ need the extension.
    if (!detail::readFileHead(path, 64 * 1024, bytes, error)) {
        finishLoad(Image(), std::move(error), nullptr);
        return false;
    }
    std::string ext = path.substr(path.find_last_of('.') == std::string::npos ? path.size() : path.find_last_of('.'));
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const bool image = detail::isImageFormat(bytes.data(), bytes.size()) || detail::isImageExtension(ext) || bytes.empty();
    if (!image) {
        if (page != 0) {
            finishLoad(Image(), "a media file has no pages", nullptr);
            return false;
        }
        return loadMedia(path, nullptr);
    }
    if (!detail::readFile(path, bytes, error)) {
        finishLoad(Image(), std::move(error), nullptr);
        return false;
    }
    const std::size_t slash = path.find_last_of("/\\");
    return loadBytes(bytes.data(), bytes.size(), slash == std::string::npos ? std::string(".") : path.substr(0, slash), page);
}

bool Layer::loadBytes(const std::uint8_t* data, std::size_t size, const std::string& baseDir, int page) {
    std::string error;
    const auto loader = detail::findImageLoader(data, size);
    const detail::BuiltinFormat format = loader ? detail::builtinFormat(*loader) : detail::BuiltinFormat::None;
    // EPS/PDF rendered by Ghostscript: kept for sharper renders when zoomed in
    auto keepGhost = [&](int pg) {
        if ((format != detail::BuiltinFormat::Eps && format != detail::BuiltinFormat::Pdf) || detail::ghostscript().empty())
            return;
        auto doc = std::make_shared<detail::GhostDocument>();
        doc->pdf = format == detail::BuiltinFormat::Pdf;
        doc->page = pg;
        if (!(doc->pdf ? detail::pdfPageBox(data, size, pg, doc->box) : detail::epsBoundingBox(data, size, doc->box)))
            return;
        // the 100 % image must be that box at 96 dpi (an EPS shown from its preview is not)
        const double w = (doc->box[2] - doc->box[0]) * 96.0 / 72.0, h = (doc->box[3] - doc->box[1]) * 96.0 / 72.0;
        if (std::abs(w - image_.width()) > 1.5 || std::abs(h - image_.height()) > 1.5)
            return;
        doc->bytes = std::make_shared<const std::vector<std::uint8_t>>(data, data + size);
        ghostDoc_ = std::move(doc);
    };
    // more than 8 bits: the decoders' 16-bit copy goes to the layer too
    auto deepCopy = std::make_shared<detail::DeepImage>();
    auto keepDeep = [&] {
        if (!deepCopy->isNull() && deepCopy->size() == image_.size())
            deep_ = std::move(deepCopy);
    };
    if (page != 0 || format == detail::BuiltinFormat::Tiff || format == detail::BuiltinFormat::Pdf) { // documents with pages
        if (!loader) {
            finishLoad(Image(), "unsupported image format", nullptr);
            return false;
        }
        Image img;
        try {
            img = format == detail::BuiltinFormat::Tiff ? detail::decodeTiffPage(data, size, page, error, deepCopy.get())
                                                        : loader->loadPage(data, size, page, error);
        } catch (const std::exception& e) {
            error = loader->name() + ": " + e.what();
        }
        if (img.isNull() && error.empty())
            error = loader->name() + ": cannot decode page " + std::to_string(page + 1);
        const bool ok = !img.isNull();
        finishLoad(std::move(img), std::move(error), nullptr);
        if (ok) {
            page_ = page;
            keepDeep();
            keepGhost(page);
        }
        return ok;
    }
    if (format == detail::BuiltinFormat::Svg) {
        auto doc = detail::SvgDocument::parse(data, size, baseDir, error);
        Image img = doc ? doc->render(1.0, 0, 0, doc->size().width, doc->size().height) : Image();
        if (doc && img.isNull())
            error = "svg: image too large";
        finishLoad(std::move(img), std::move(error), img.isNull() ? nullptr : std::move(doc));
        return !hasError();
    }
    // animated GIF/WebP/APNG become media layers on the timeline
    auto anim = std::make_unique<detail::AnimationSource>(); // (frames compressed beyond a budget: long GIFs)
    const std::size_t frames = format == detail::BuiltinFormat::Png || format == detail::BuiltinFormat::Gif || format == detail::BuiltinFormat::Webp
                                   ? detail::decodeAnimation(data, size, error, *anim)
                                   : 0;
    if (frames > 1 && anim->frameCount() > 1) {
        Image first = *anim->frame(0);
        finishLoad(std::move(first), std::string(), nullptr, std::move(anim));
        return true;
    }
    if (frames >= 1 && anim->frameCount() >= 1) {
        // a still PNG with 16 bits: decoded again with its 16-bit copy
        if (format == detail::BuiltinFormat::Png && size > 24 && data[24] == 16) {
            std::string err;
            Image img = detail::decodePng(data, size, err, deepCopy.get());
            if (!img.isNull()) {
                finishLoad(std::move(img), std::string(), nullptr);
                keepDeep();
                return true;
            }
        }
        finishLoad(Image(*anim->frame(0)), std::string(), nullptr);
        return true;
    }
    error.clear();
    Image img;
    if (loader && format == detail::BuiltinFormat::None) { // a host's loader: perhaps an animation
        std::vector<ImageFrame> hostFrames;
        try {
            hostFrames = loader->loadFrames(data, size, error);
        } catch (const std::exception& e) {
            error = loader->name() + ": " + e.what();
        }
        bool sameSize = !hostFrames.empty() && !hostFrames.front().image.isNull();
        for (const ImageFrame& f : hostFrames)
            sameSize = sameSize && f.image.size() == hostFrames.front().image.size();
        if (hostFrames.size() > 1 && sameSize) {
            anim = std::make_unique<detail::AnimationSource>();
            for (ImageFrame& f : hostFrames)
                anim->add({std::move(f.image), std::max(1, f.durationMs)});
            Image first = *anim->frame(0); // (with the first frame's profile)
            finishLoad(std::move(first), std::string(), nullptr, std::move(anim));
            return true;
        }
        if (hostFrames.size() > 1)
            error = loader->name() + ": the frames of an animation must have the same size";
        else if (hostFrames.size() == 1)
            img = std::move(hostFrames.front().image);
        if (img.isNull() && error.empty())
            img = detail::loadWith(*loader, data, size, error);
    } else if (format == detail::BuiltinFormat::Jpeg || format == detail::BuiltinFormat::Psd) { // the 16-bit copy too
        img = format == detail::BuiltinFormat::Jpeg ? detail::decodeJpeg(data, size, error, deepCopy.get())
                                                    : detail::decodePsd(data, size, error, deepCopy.get());
        if (img.isNull() && error.empty())
            error = loader->name() + ": cannot decode image";
        const bool ok = !img.isNull();
        finishLoad(std::move(img), std::move(error), nullptr);
        if (ok)
            keepDeep();
        return !hasError();
    } else if (loader)
        img = detail::loadWith(*loader, data, size, error);
    else
        error = size == 0 ? "empty data" : "unsupported image format";
    finishLoad(std::move(img), std::move(error), nullptr);
    if (!hasError())
        keepGhost(0);
    return !hasError();
}

bool Layer::loadFromMemory(const void* data, std::size_t size) {
    requireImageLayer("loadFromMemory");
    Cancelable cancel;
    d_.box.onBeforeMediaLoad.notify(*this, std::string(), cancel);
    if (cancel.canceled())
        return false;
    source_.clear();
    pixelsModified_ = false;
    page_ = 0;
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    if (size > 0 && !detail::isImageFormat(bytes, std::min<std::size_t>(size, 64 * 1024))) {
        // video/audio: FFmpeg reads files, so the bytes go to a temporary one the source keeps
        auto file = std::make_shared<const detail::TemporaryFile>(".media");
        std::string error;
        if (!detail::writeFile(file->path, std::vector<std::uint8_t>(bytes, bytes + size), error)) {
            finishLoad(Image(), std::move(error), nullptr);
            return false;
        }
        const std::string path = file->path; // (before the move: argument order is unspecified)
        return loadMedia(path, std::move(file));
    }
    return loadBytes(bytes, size, std::string()); // no base dir: no relative <image> files
}

bool Layer::loadMedia(const std::string& path, std::shared_ptr<const detail::TemporaryFile> file) {
    std::string error;
    auto media = detail::FfmpegSource::open(path, error, d_.hardwareDecoding);
    if (!media) {
        if (file) // (bytes from memory: neither an image nor media; without FFmpeg only images count)
            error = error == "ffmpeg not found" ? "unsupported image format" : "unsupported image or media format";
        finishLoad(Image(), std::move(error), nullptr);
        return false;
    }
    media->keepFile(std::move(file));
    long index = -1;
    Image first;
    media->frameInto(0.0, index, first);
    finishLoad(std::move(first), std::string(), nullptr, std::move(media));
    return true;
}

void Layer::finishLoad(Image img, std::string error, std::shared_ptr<const detail::SvgDocument> vector,
                       std::unique_ptr<detail::MediaSource> media) {
    {
        std::string err; // the file's embedded profile (an unusable one: none)
        colorProfile_ = img.iccProfile().empty() ? ColorProfile() : ColorProfile::fromIcc(img.iccProfile(), &err);
        colorKey_ = 0;
    }
    image_ = std::move(img);
    ghostDoc_.reset(); // (set again by loadBytes for EPS/PDF)
    unenhanced_ = Image();
    stillEnhanced_ = false;
    mipmaps_.clear();
    levelsDirty_ = true;
    adjustedDirty_ = true;
    ++renderVersion_;
    deep_.reset();
    unenhancedDeep_.reset();
    media_ = std::move(media);
    updateDeepRequest();
    mediaFrame_ = media_ ? 0 : -1;
    vector_ = std::move(vector);
    text_.reset();
    vectorRaster_ = Image();
    vectorFactor_ = 0.0;
    error_ = std::move(error);
    d_.contentChanged();
    if (media_) // join the timeline at its current time
        detail::LayerAccess::showMediaFrame(*this, d_.playback.time - delay_);
    if (error_.empty())
        d_.box.onMediaLoaded.notify(*this);
    else
        d_.box.onMediaError.notify(*this, error_);
    if (media_ && d_.playback.autoPlay)
        d_.play();
}

double Layer::mediaDuration() const { return media_ ? media_->duration() : 0.0; }

bool Layer::isHardwareDecoded() const { return media_ && media_->hardwareDecoded(); }

void Layer::setImage(Image image) {
    requireImageLayer("setImage");
    source_.clear();
    pixelsModified_ = false;
    {
        std::string err;
        colorProfile_ = image.iccProfile().empty() ? ColorProfile() : ColorProfile::fromIcc(image.iccProfile(), &err);
        colorKey_ = 0;
    }
    image_ = std::move(image);
    unenhanced_ = Image();
    stillEnhanced_ = false;
    mipmaps_.clear();
    levelsDirty_ = true;
    adjustedDirty_ = true;
    ++renderVersion_;
    media_.reset();
    mediaFrame_ = -1;
    vector_.reset();
    text_.reset();
    vectorRaster_ = Image();
    vectorFactor_ = 0.0;
    error_.clear();
    d_.contentChanged();
}

// ---- layer style ----

void Layer::setStyle(const LayerStyle& style) {
    if (style == style_)
        return;
    style_ = style;
    ++renderVersion_;
    d_.requestUpdate();
    d_.box.onLayerStyleChange.notify(*this);
}

namespace {
std::uint64_t styleBits(double v) {
    std::uint64_t b;
    std::memcpy(&b, &v, sizeof b);
    return b;
}
} // namespace

namespace {
// the style's cache key: what the effects depend on besides the shape (`content`)
std::uint64_t styleKey(const Layer& layer, std::uint64_t content, Size doc, double lightAngle, double lightAltitude) {
    const LayerStyle& st = layer.style();
    std::uint64_t key = 1469598103934665603ull;
    auto mix = [&key](std::uint64_t v) { key = (key ^ v) * 1099511628211ull; };
    mix(content);
    mix(styleBits(lightAngle));
    mix(styleBits(lightAltitude));
    // (where the layer is matters only for fills fixed to the document)
    bool placed = false;
    for (const GradientOverlayEffect& e : st.moreGradientOverlays)
        placed = placed || (e.enabled && !e.fill.alignWithLayer);
    for (const StrokeEffect& e : st.moreStrokes)
        placed = placed || (e.enabled && ((e.fillType == FillType::Gradient && !e.gradient.alignWithLayer) ||
                                          (e.fillType == FillType::Pattern && !e.pattern.linkWithLayer)));
    placed = placed || (st.gradientOverlay.enabled && !st.gradientOverlay.fill.alignWithLayer) ||
                        (st.patternOverlay.enabled && !st.patternOverlay.fill.linkWithLayer) ||
                        (st.stroke.enabled && ((st.stroke.fillType == FillType::Gradient && !st.stroke.gradient.alignWithLayer) ||
                                               (st.stroke.fillType == FillType::Pattern && !st.stroke.pattern.linkWithLayer))) ||
                        (st.bevel.enabled && st.bevel.textureEnabled && !st.bevel.texture.linkWithLayer);
    if (placed) {
        mix(styleBits(layer.transform.x.get()));
        mix(styleBits(layer.transform.y.get()));
        mix(static_cast<std::uint64_t>(doc.width) << 32 | static_cast<std::uint32_t>(doc.height));
    }
    return key;
}
} // namespace

detail::StyleInput detail::LayerAccess::styleInput(const Layer& layer, const Image& shape, double pixelScale) {
    const BoxImpl& d = layer.d_;
    const Size doc = d.contentSize();
    StyleInput in;
    in.shape = &shape;
    in.pixelScale = pixelScale;
    const bool moved = !layer.isGroup() && !layer.transform.isIdentity();
    in.mask = mask(layer, moved ? layer.size() : doc, 0);
    in.maskScale = 1.0 / in.pixelScale;
    in.lightAngle = d.document.lightAngle;
    in.lightAltitude = d.document.lightAltitude;
    in.documentWidth = doc.width;
    in.documentHeight = doc.height;
    in.layerX = layer.isGroup() ? 0.0 : layer.transform.x.get();
    in.layerY = layer.isGroup() ? 0.0 : layer.transform.y.get();
    return in;
}

const detail::StyleCache* detail::LayerAccess::computeStyle(const Layer& layer, std::uint64_t key, const Image& shape, double pixelScale) {
    const StyleInput in = styleInput(layer, shape, pixelScale);
    auto cache = std::make_shared<StyleCache>();
    cache->key = key;
    cache->content = layer.renderVersion_ - layer.viewBumps_;
    cache->result = renderLayerStyle(in, layer.style_);
    cache->pixelScale = in.pixelScale;
    cache->mips.resize(cache->result.images.size());
    layer.styleCache_ = cache;
    layer.styleDirty_ = {};
    return cache.get();
}

const detail::StyleCache* detail::LayerAccess::style(const Layer& layer, double zoom) {
    if (layer.isGroup() || layer.image_.isNull() || !layer.style_.active() || layer.size().isEmpty())
        return nullptr;
    const BoxImpl& d = layer.d_;
    // vector layers (SVG, text) zoomed in: the effects from the drawing at a power of two >= the
    // zoom (sharp edges like the layer itself), within a pixel budget
    int scale = 1;
    if (layer.vector_ && !layer.ghostDoc_ && zoom > 1.0) {
        const double pixels = static_cast<double>(layer.image_.width()) * layer.image_.height();
        while (scale < kMaxStyleScale && scale < zoom && pixels * (2.0 * scale) * (2.0 * scale) <= kStylePixelBudget)
            scale *= 2;
    }
    const std::uint64_t version = layer.renderVersion_ - layer.viewBumps_;
    const std::uint64_t key = styleKey(layer, version * 31 + static_cast<std::uint64_t>(scale), d.contentSize(), d.document.lightAngle, d.document.lightAltitude);
    if (layer.styleCache_ && layer.styleCache_->key == key)
        return layer.styleCache_.get();
    const std::uint64_t rest = styleKey(layer, std::uint64_t{0x9e3779b97f4a7c15u} + static_cast<std::uint64_t>(scale), d.contentSize(), d.document.lightAngle, d.document.lightAltitude);
    if (const StyleCache* c = updateStyle(layer, key, rest, version, scale))
        return c;
    Image drawn, turned;
    const Image* shape = &layer.image_;
    if (scale > 1) {
        drawn = layer.vector_->render(scale, 0.0, 0.0, layer.image_.width() * scale, layer.image_.height() * scale);
        if (!drawn.isNull())
            shape = &drawn;
    }
    if (const int turns = static_cast<int>(layer.rotation_); turns != 0) {
        rotateImage(*shape, turned, turns);
        shape = &turned;
    }
    const StyleCache* c = computeStyle(layer, key, *shape, static_cast<double>(shape->width()) / layer.size().width);
    if (c)
        layer.styleCache_->rest = rest;
    return c;
}

// painted since the effects were made: only the part the changes reach is made again (a window
// of the shape around it, see StyleInput::window); nullptr: not possible, make them all again
const detail::StyleCache* detail::LayerAccess::updateStyle(const Layer& layer, std::uint64_t key, std::uint64_t rest, std::uint64_t version, int scale) {
    StyleCache* cache = layer.styleCache_.get();
    if (!cache || cache->rest != rest || scale != 1 || cache->pixelScale != 1.0 || layer.rotation_ != Rotation::None ||
        layer.styleDirty_.isEmpty() || cache->content != layer.styleDirtyFrom_ || layer.styleDirtyTo_ != version || !styleIsLocal(layer.style_) ||
        layer.image_.size() != layer.size())
        return nullptr;
    const LayerStyle& st = layer.style_;
    const int m = cache->result.margin, reach = styleReach(st, 1.0);
    if (m != styleMargin(st, 1.0) || cache->result.images.empty())
        return nullptr;
    const Rect plane{0, 0, layer.image_.width() + 2 * m, layer.image_.height() + 2 * m};
    const Rect d = layer.styleDirty_;
    const Rect changed = Rect{d.x + m - reach, d.y + m - reach, d.width + 2 * reach, d.height + 2 * reach}.intersected(plane);
    const Rect window = Rect{changed.x - reach, changed.y - reach, changed.width + 2 * reach, changed.height + 2 * reach}.intersected(plane);
    if (changed.isEmpty() || static_cast<double>(window.width) * window.height > 0.6 * static_cast<double>(plane.width) * plane.height)
        return nullptr; // (most of it: all at once)
    StyleInput in = styleInput(layer, layer.image_, 1.0);
    in.window = window;
    StyleResult part = renderLayerStyle(in, st);
    if (part.margin != m || part.images.size() != cache->result.images.size())
        return nullptr;
    for (std::size_t i = 0; i < part.images.size(); ++i) {
        Image& dst = cache->result.images[i].image;
        const Image& src = part.images[i].image;
        if (dst.width() != plane.width || dst.height() != plane.height || src.width() != window.width || src.height() != window.height)
            return nullptr;
        for (int y = changed.y; y < changed.bottom(); ++y)
            std::memcpy(dst.scanLine(y) + static_cast<std::ptrdiff_t>(changed.x) * 4,
                        src.scanLine(y - window.y) + static_cast<std::ptrdiff_t>(changed.x - window.x) * 4, static_cast<std::size_t>(changed.width) * 4);
        cache->mips[i].clear();
    }
    cache->key = key;
    cache->content = version;
    layer.styleDirty_ = {};
    return cache;
}

const detail::StyleCache* detail::LayerAccess::groupStyle(const Layer& group, std::uint64_t contentKey, const std::function<Image()>& merge) {
    const BoxImpl& d = group.d_;
    if (!group.isGroup() || !group.style_.active() || d.contentSize().isEmpty())
        return nullptr;
    const std::uint64_t key = styleKey(group, contentKey, d.contentSize(), d.document.lightAngle, d.document.lightAltitude);
    if (group.styleCache_ && group.styleCache_->key == key)
        return group.styleCache_.get();
    const Image merged = merge();
    if (merged.isNull())
        return nullptr;
    // new effects: the frame can't be patched from the children's dirty notes (the effects reach
    // further); the content version stays, so an enclosing group's key doesn't change with it
    ++group.renderVersion_;
    ++group.viewBumps_;
    return computeStyle(group, key, merged, 1.0);
}

std::uint64_t detail::LayerAccess::contentVersion(const Layer& layer) { return layer.renderVersion_ - layer.viewBumps_; }

const Image& detail::LayerAccess::styleLevel(const Layer& layer, std::size_t index, int level) {
    StyleCache& c = *layer.styleCache_;
    std::vector<Image>& mips = c.mips[index];
    const Image* cur = &c.result.images[index].image;
    for (int l = 1; l <= level && (cur->width() > 1 || cur->height() > 1); ++l) {
        if (mips.size() < static_cast<std::size_t>(l))
            mips.push_back(halveImage(*cur));
        cur = &mips[static_cast<std::size_t>(l) - 1];
    }
    return *cur;
}

// ---- text layers ----

void Layer::setText(const TextSettings& settings) {
    requireImageLayer("setText");
    auto layout = std::make_shared<const detail::TextLayout>(detail::TextLayout::make(settings));
    const std::string svg = layout->svg();
    std::string error;
    auto doc = detail::SvgDocument::parse(reinterpret_cast<const std::uint8_t*>(svg.data()), svg.size(), "", error);
    Image img = doc ? doc->render(1.0, 0, 0, layout->width, layout->height) : Image();
    if (img.isNull()) { // (no drawing: transparent, the caret geometry still works)
        img = Image(layout->width, layout->height);
        doc.reset();
    }
    setImage(std::move(img));
    vector_ = std::move(doc);
    text_ = std::move(layout);
    asyncRaster_.reset(); // (its rasters were of the old text)
    vectorMs_ = 0.0;
}

const TextSettings& Layer::textSettings() const {
    static const TextSettings none;
    return text_ ? text_->settings : none;
}

namespace {

// unturned layer pixels <-> as shown (clockwise quarter turns of a w x h picture)
PointF turnPoint(PointF p, int turns, double w, double h) {
    switch (turns) {
    case 1: return {h - p.y, p.x};
    case 2: return {w - p.x, h - p.y};
    case 3: return {p.y, w - p.x};
    default: return p;
    }
}

PointF unturnPoint(PointF p, int turns, double w, double h) {
    switch (turns) {
    case 1: return {p.y, h - p.x};
    case 2: return {w - p.x, h - p.y};
    case 3: return {w - p.y, p.x};
    default: return p;
    }
}

RectF turnRect(const RectF& r, int turns, double w, double h) {
    const PointF a = turnPoint(r.topLeft(), turns, w, h), b = turnPoint({r.right(), r.bottom()}, turns, w, h);
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::abs(b.x - a.x), std::abs(b.y - a.y)};
}

} // namespace

int Layer::textLength() const { return text_ ? text_->length() : 0; }

RectF Layer::textCaret(int index) const {
    if (!text_)
        return {};
    return turnRect(text_->caret(index), static_cast<int>(rotation_), text_->width, text_->height);
}

int Layer::textIndexAt(PointF p) const {
    return text_ ? text_->indexAt(unturnPoint(p, static_cast<int>(rotation_), text_->width, text_->height)) : 0;
}

std::vector<RectF> Layer::textRangeRects(int from, int to) const {
    std::vector<RectF> out;
    if (text_)
        for (const RectF& r : text_->rangeRects(from, to))
            out.push_back(turnRect(r, static_cast<int>(rotation_), text_->width, text_->height));
    return out;
}

int Layer::textLineStart(int index) const { return text_ ? text_->lineStart(index) : 0; }
int Layer::textLineEnd(int index) const { return text_ ? text_->lineEnd(index) : 0; }

std::vector<std::string> availableFontFamilies() { return detail::font::families(); }

void Layer::clearImage() {
    if (!isGroup())
        setImage(Image());
}

// ---- mipmaps -----------------------------------------------------------------

namespace detail {

// Halves an image with a 2x2 box filter (premultiplied, so edges with
// transparency stay correct). Odd sizes: the last row/column is reused.
Image halveImage(const Image& src) {
    const int w = std::max(1, (src.width() + 1) / 2);
    const int h = std::max(1, (src.height() + 1) / 2);
    Image dst(w, h);
    // rounded mean of 2x2 pixels, two channels per 32-bit lane pair (exact: sums stay below 2^16)
    auto load = [](const std::uint8_t* p) {
        std::uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    };
    parallelRows(h, static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u, [&](int yBegin, int yEnd) {
        for (int y = yBegin; y < yEnd; ++y) {
            const std::uint8_t* r0 = src.scanLine(std::min(2 * y, src.height() - 1));
            const std::uint8_t* r1 = src.scanLine(std::min(2 * y + 1, src.height() - 1));
            std::uint8_t* d = dst.scanLine(y);
            for (int x = 0; x < w; ++x, d += 4) {
                const std::size_t x0 = static_cast<std::size_t>(std::min(2 * x, src.width() - 1)) * 4u;
                const std::size_t x1 = static_cast<std::size_t>(std::min(2 * x + 1, src.width() - 1)) * 4u;
                const std::uint32_t a = load(r0 + x0), b = load(r0 + x1), c = load(r1 + x0), e = load(r1 + x1);
                const std::uint32_t lo = (a & 0x00FF00FFu) + (b & 0x00FF00FFu) + (c & 0x00FF00FFu) + (e & 0x00FF00FFu) + 0x00020002u;
                const std::uint32_t hi = ((a >> 8) & 0x00FF00FFu) + ((b >> 8) & 0x00FF00FFu) + ((c >> 8) & 0x00FF00FFu) +
                                         ((e >> 8) & 0x00FF00FFu) + 0x00020002u;
                const std::uint32_t out = ((lo >> 2) & 0x00FF00FFu) | (((hi >> 2) & 0x00FF00FFu) << 8);
                std::memcpy(d, &out, 4);
            }
        }
    });
    return dst;
}

const Image* LayerAccess::mask(const Layer& layer, Size content, int level) {
    if (!layer.maskEnabled_ || (layer.mask_.isNull() && layer.vectorMask_.isEmpty()) || content.isEmpty())
        return nullptr;
    Image& eff = layer.effectiveMask_;
    if (layer.effectiveMaskDirty_ || eff.size() != content) {
        eff = Image(content.width, content.height);
        // the masks are in the layer's own (unturned) coordinates: they turn with layer.rotation
        const int turns = static_cast<int>(layer.rotation_);
        const Size own = layer.ownSize();
        std::vector<std::uint8_t> vec;
        if (!layer.vectorMask_.isEmpty()) {
            if (turns == 0) {
                vec = rasterizePath(layer.vectorMask_, layer.vectorRule_, content.width, content.height);
            } else {
                VectorPath turned;
                for (const VectorPath::Element& e : layer.vectorMask_.elements()) {
                    PointF p[3];
                    for (int k = 0; k < 3; ++k)
                        p[k] = detail::turnPoint(e.p[k], own, turns);
                    switch (e.command) {
                    case VectorPath::Command::MoveTo: turned.moveTo(p[0].x, p[0].y); break;
                    case VectorPath::Command::LineTo: turned.lineTo(p[0].x, p[0].y); break;
                    case VectorPath::Command::QuadTo: turned.quadTo(p[0].x, p[0].y, p[1].x, p[1].y); break;
                    case VectorPath::Command::CubicTo: turned.cubicTo(p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y); break;
                    case VectorPath::Command::Close: turned.close(); break;
                    }
                }
                vec = rasterizePath(turned, layer.vectorRule_, content.width, content.height);
            }
        }
        auto maskAt = [&](int u, int v) -> std::uint32_t { // the pixel mask at display pixel (u, v)
            int x = u, y = v;
            switch (turns) {
            case 1: x = v; y = own.height - 1 - u; break;
            case 2: x = own.width - 1 - u; y = own.height - 1 - v; break;
            case 3: x = own.width - 1 - v; y = u; break;
            default: break;
            }
            if (x < 0 || y < 0 || x >= layer.mask_.width() || y >= layer.mask_.height())
                return 0u;
            return layer.mask_.scanLine(y)[static_cast<std::size_t>(x) * 4u];
        };
        for (int y = 0; y < content.height; ++y) {
            std::uint8_t* d = eff.scanLine(y);
            for (int x = 0; x < content.width; ++x, d += 4) {
                std::uint32_t v = 255;
                if (!layer.mask_.isNull())
                    v = maskAt(x, y);
                if (!vec.empty())
                    v = div255(v * vec[static_cast<std::size_t>(y) * static_cast<std::size_t>(content.width) + static_cast<std::size_t>(x)]);
                if (layer.maskInverted_)
                    v = 255u - v;
                d[0] = d[1] = d[2] = static_cast<std::uint8_t>(v);
                d[3] = 255;
            }
        }
        layer.effectiveMaskDirty_ = false;
        layer.maskMipmaps_.clear();
    }
    if (level <= 0)
        return &eff;
    auto& mips = layer.maskMipmaps_;
    while (static_cast<int>(mips.size()) < level) {
        const Image& from = mips.empty() ? eff : mips.back();
        if (from.width() <= 1 && from.height() <= 1)
            break;
        mips.push_back(halveImage(from));
    }
    return mips.empty() ? &eff : &mips[static_cast<std::size_t>(std::min(level, static_cast<int>(mips.size()))) - 1];
}

namespace {
bool viewRegion(Size shown, double factor, double offsetX, double offsetY, Size viewport, const Image& cached, double cachedFactor,
                double cachedX, double cachedY, bool& reuse, int& x0, int& x1, int& y0, int& y1, bool margin); // (below)

// the path with every point mapped by f
template <typename F>
VectorPath mapPath(const VectorPath& path, F&& f) {
    VectorPath out;
    for (const VectorPath::Element& e : path.elements()) {
        PointF p[3];
        for (int k = 0; k < 3; ++k)
            p[k] = f(e.p[k]);
        switch (e.command) {
        case VectorPath::Command::MoveTo: out.moveTo(p[0].x, p[0].y); break;
        case VectorPath::Command::LineTo: out.lineTo(p[0].x, p[0].y); break;
        case VectorPath::Command::QuadTo: out.quadTo(p[0].x, p[0].y, p[1].x, p[1].y); break;
        case VectorPath::Command::CubicTo: out.cubicTo(p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y); break;
        case VectorPath::Command::Close: out.close(); break;
        }
    }
    return out;
}
} // namespace

const Image* LayerAccess::maskRaster(const Layer& layer, Size content, double factor, double offsetX, double offsetY, Size viewport,
                                     bool nearest, double& originX, double& originY) {
    if (!layer.maskEnabled_ || layer.vectorMask_.isEmpty() || factor <= 1.0 + 1e-9 || viewport.isEmpty() || content.isEmpty())
        return nullptr;
    bool reuse = false;
    int x0, x1, y0, y1;
    if (!viewRegion(content, factor, offsetX, offsetY, viewport, layer.maskRaster_, layer.maskRasterFactor_, layer.maskRasterX_,
                    layer.maskRasterY_, reuse, x0, x1, y0, y1, true))
        return nullptr;
    if (reuse && layer.maskRasterVersion_ == layer.renderVersion_ && layer.maskRasterNearest_ == nearest) {
        originX = layer.maskRasterX_;
        originY = layer.maskRasterY_;
        return &layer.maskRaster_;
    }
    const int w = x1 - x0, h = y1 - y0;
    const double ox = (x0 - offsetX) / factor, oy = (y0 - offsetY) / factor;
    const int turns = static_cast<int>(layer.rotation_);
    const Size own = layer.ownSize();
    // the vector mask in content coordinates (turned with the layer), then onto the raster
    const VectorPath shown = turns == 0 ? layer.vectorMask_ : mapPath(layer.vectorMask_, [&](PointF p) { return detail::turnPoint(p, own, turns); });
    const std::vector<std::uint8_t> vec =
        rasterizePath(mapPath(shown, [&](PointF p) { return PointF{(p.x - ox) * factor, (p.y - oy) * factor}; }), layer.vectorRule_, w, h);
    auto maskAt = [&](int u, int v) -> int { // the pixel mask at content pixel (u, v), 0 outside
        int x = u, y = v;
        switch (turns) {
        case 1: x = v; y = own.height - 1 - u; break;
        case 2: x = own.width - 1 - u; y = own.height - 1 - v; break;
        case 3: x = own.width - 1 - v; y = u; break;
        default: break;
        }
        if (x < 0 || y < 0 || x >= layer.mask_.width() || y >= layer.mask_.height())
            return 0;
        return layer.mask_.scanLine(y)[static_cast<std::size_t>(x) * 4u];
    };
    Image& out = layer.maskRaster_;
    if (out.width() != w || out.height() != h)
        out = Image(w, h);
    const bool pixelMask = !layer.mask_.isNull();
    for (int j = 0; j < h; ++j) {
        std::uint8_t* d = out.scanLine(j);
        const double v = oy + (j + 0.5) / factor;
        for (int i = 0; i < w; ++i, d += 4) {
            std::uint32_t m = 255;
            if (pixelMask) {
                const double u = ox + (i + 0.5) / factor;
                if (nearest) {
                    m = static_cast<std::uint32_t>(maskAt(static_cast<int>(std::floor(u)), static_cast<int>(std::floor(v))));
                } else { // bilinear like the view, the edges clamped
                    const double px = std::clamp(u - 0.5, 0.0, content.width - 1.0), py = std::clamp(v - 0.5, 0.0, content.height - 1.0);
                    const int ax = static_cast<int>(px), ay = static_cast<int>(py);
                    const int bx = std::min(ax + 1, content.width - 1), by = std::min(ay + 1, content.height - 1);
                    const double fx = px - ax, fy = py - ay;
                    const double top = maskAt(ax, ay) * (1 - fx) + maskAt(bx, ay) * fx, bottom = maskAt(ax, by) * (1 - fx) + maskAt(bx, by) * fx;
                    m = static_cast<std::uint32_t>(std::lround(top * (1 - fy) + bottom * fy));
                }
            }
            m = div255(m * vec[static_cast<std::size_t>(j) * static_cast<std::size_t>(w) + static_cast<std::size_t>(i)]);
            if (layer.maskInverted_)
                m = 255u - m;
            d[0] = d[1] = d[2] = static_cast<std::uint8_t>(m);
            d[3] = 255;
        }
    }
    layer.d_.extendDirty(&layer, layer.renderVersion_, layer.renderVersion_ + 1, 2.0); // (bilinear mask samples)
    ++layer.renderVersion_;
    ++layer.viewBumps_;
    layer.maskRasterVersion_ = layer.renderVersion_;
    layer.maskRasterFactor_ = factor;
    layer.maskRasterNearest_ = nearest;
    layer.maskRasterX_ = originX = ox;
    layer.maskRasterY_ = originY = oy;
    return &out;
}

void LayerAccess::processFrame(const Layer& layer, const Image& frame, Image& out, bool withAdjustments, std::uint32_t seed,
                               const TemporalState* prev, TemporalState* next) {
    const int turns = static_cast<int>(layer.rotation_);
    if (turns != 0)
        rotateImage(frame, out, turns);
    else
        out = frame;
    if (withAdjustments && layer.adjustEnabled_ && !layer.applied().isIdentity()) {
        int gridSize = 8; // (a smaller frame, e.g. the timeline preview's: the settings scaled to it)
        const AdjustmentSettings s =
            scaledSettings(layer.applied(), static_cast<double>(frame.width()) / std::max(1, layer.ownSize().width), gridSize);
        int gx = 0, gy = 0;
        detail::blockGridOf(frame.size(), turns, gx, gy, gridSize);
        detail::applyAdjustments(out, s, seed, prev, next, gx, gy, gridSize);
    }
    if (const ColorTransform* xf = layer.colorTransform())
        xf->apply(out);
}

namespace {
bool regionAdjust = true; // (tests switch it off for the reference)
} // namespace

void LayerAccess::setViewWanted(const Layer& layer, Rect wanted) { layer.viewWanted_ = wanted; }
void LayerAccess::setRegionAdjustForTests(bool on) { regionAdjust = on; }

const Image& LayerAccess::viewDisplay(const Layer& layer) {
    const Rect frame{0, 0, layer.image_.width(), layer.image_.height()};
    const Rect want = layer.viewWanted_.intersected(frame);
    const bool adjust = layer.adjustEnabled_ && !layer.applied().isIdentity();
    // worth it for large frames and a clearly smaller part; turned layers and temporal or
    // unbounded steps use the whole frame
    const std::int64_t area = std::int64_t{frame.width} * frame.height;
    if (!regionAdjust || !adjust || want.isEmpty() || layer.rotation_ != Rotation::None || area < 2'000'000 ||
        std::int64_t{want.width} * want.height > area * 6 / 10 || adjustmentSpread(layer.applied(), frame.size()) < 0.0)
        return layer.displayImage();
    // the part made so far still covers it (same content and settings)
    if (layer.viewAdjustedStamp_ == layer.adjustedDirty_.stamp && layer.viewAdjustedRect_.intersected(want) == want &&
        layer.viewAdjusted_.size() == frame.size())
        return layer.viewAdjusted_;
    // a bit more than needed, so small pans reuse it
    const int mx = want.width / 4 + 16, my = want.height / 4 + 16;
    const Rect r = Rect{want.x - mx, want.y - my, want.width + 2 * mx, want.height + 2 * my}.intersected(frame);
    const auto seed = static_cast<std::uint32_t>(layer.mediaFrame_ < 0 ? 0 : layer.mediaFrame_);
    Image part;
    applyAdjustmentsRegion(layer.image_, r, part, layer.applied(), seed, 0, 0, layer.applied().isIdentity() ? nullptr : layer.deepFor(layer.image_));
    if (part.isNull())
        return layer.displayImage();
    if (const ColorTransform* xf = layer.colorTransform())
        xf->apply(part);
    if (layer.viewAdjusted_.size() != frame.size())
        layer.viewAdjusted_ = Image(frame.width, frame.height);
    for (int y = 0; y < r.height; ++y)
        std::memcpy(layer.viewAdjusted_.scanLine(r.y + y) + static_cast<std::size_t>(r.x) * 4u, part.scanLine(y), static_cast<std::size_t>(r.width) * 4u);
    layer.viewAdjustedRect_ = r;
    layer.viewAdjustedStamp_ = layer.adjustedDirty_.stamp;
    return layer.viewAdjusted_;
}

} // namespace detail

bool Layer::adjustRegion(Rect& r) const {
    const bool adjust = adjustEnabled_ && !applied().isIdentity();
    const detail::ColorTransform* xf = colorTransform();
    // what was current before the edit: the whole adjusted picture, the view's part of it
    const bool whole = !adjustedDirty_ && adjusted_.size() == image_.size();
    const bool view = viewAdjustedStamp_ == adjustedDirty_.stamp && viewAdjusted_.size() == image_.size();
    adjustedDirty_ = true; // (a new content key in any case)
    const double spread = adjust ? detail::adjustmentSpread(applied(), image_.size()) : 0.0;
    if (!detail::regionAdjust || rotation_ != Rotation::None || (!whole && !view) || spread < 0.0)
        return false; // (made again whole: turned, temporal or unbounded steps)
    const int m = static_cast<int>(std::ceil(spread)); // (the change shows this far)
    r = Rect{r.x - m, r.y - m, r.width + 2 * m, r.height + 2 * m}.intersected({0, 0, image_.width(), image_.height()});
    const auto seed = static_cast<std::uint32_t>(mediaFrame_ < 0 ? 0 : mediaFrame_);
    auto redo = [&](Image& target, Rect area) { // the same pixels as the whole frame would get
        const Rect a = r.intersected(area);
        if (a.isEmpty())
            return true;
        Image part;
        if (adjust) {
            detail::applyAdjustmentsRegion(image_, a, part, applied(), seed);
            if (part.isNull())
                return false;
        } else { // only the colors
            part = Image(a.width, a.height);
            for (int y = 0; y < a.height; ++y)
                std::memcpy(part.scanLine(y), image_.scanLine(a.y + y) + static_cast<std::size_t>(a.x) * 4u, static_cast<std::size_t>(a.width) * 4u);
        }
        if (xf)
            xf->apply(part);
        for (int y = 0; y < a.height; ++y)
            std::memcpy(target.scanLine(a.y + y) + static_cast<std::size_t>(a.x) * 4u, part.scanLine(y), static_cast<std::size_t>(a.width) * 4u);
        return true;
    };
    if (view && redo(viewAdjusted_, viewAdjustedRect_))
        viewAdjustedStamp_ = adjustedDirty_.stamp;
    if (!whole || !redo(adjusted_, {0, 0, image_.width(), image_.height()}))
        return false;
    adjustedDirty_ = false;
    return true;
}

namespace detail {

bool LayerAccess::rasterPending(const Layer& layer) { return layer.asyncRaster_ && layer.asyncRaster_->pending(); }
bool LayerAccess::rasterArrived(const Layer& layer) { return layer.asyncRaster_ && layer.asyncRaster_->arrived(); }
void LayerAccess::setVectorRenderMsForTests(const Layer& layer, double ms) { layer.vectorMs_ = ms; }

void LayerAccess::unadjusted(const Layer& layer, Image& out) {
    if (layer.rotation_ == Rotation::None)
        out = layer.image_;
    else
        rotateImage(layer.image_, out, static_cast<int>(layer.rotation_));
    if (const ColorTransform* xf = layer.colorTransform()) // (the colors still go into the document's space)
        xf->apply(out);
}

void LayerAccess::setViewLevel(const Layer& layer, int level) {
    if (level == layer.viewLevel_)
        return;
    layer.viewLevel_ = level;
    // the temporal filters' state moves to this level (it starts again: other size); without
    // them the adjusted pictures don't depend on it
    if (layer.adjustEnabled_ && layer.applied().isTemporal() && layer.media_) {
        layer.adjustedDirty_ = true;
        layer.levelValid_.clear();
    }
}

const Image& LayerAccess::mipmap(const Layer& layer, int level, bool view) {
    if (view)
        setViewLevel(layer, level);
    // a reduced video frame is that many levels down already
    const bool reduced = layer.frameLevel_ > 0;
    level = std::max(0, level - layer.frameLevel_);
    if ((level > 0 || reduced) && layer.adjustEnabled_ && !layer.applied().isIdentity() && !layer.image_.isNull())
        return layer.levelImage(level); // reduced first, then adjusted (radii from the full size)
    if (level <= 0 && view && !reduced)
        return viewDisplay(layer); // (zoomed in on a large frame: maybe only the visible part)
    const Image& base = layer.displayImage(); // adjusted
    if (level <= 0)
        return base;
    auto& mips = layer.mipmaps_;
    while (static_cast<int>(mips.size()) < level) {
        const Image& from = mips.empty() ? base : mips.back();
        if (from.width() <= 1 && from.height() <= 1)
            break;
        mips.push_back(halveImage(from));
    }
    return mips.empty() ? base : mips[static_cast<std::size_t>(std::min(level, static_cast<int>(mips.size()))) - 1];
}

namespace {
// The part of a layer (`shown` big at 100 %) to raster for the view at `factor`, in
// widget pixels [x0, x1) x [y0, y1); a raster pixel sits on the widget grid: widget x
// = offset + origin * factor + i. False: nothing visible. `reuse`: the cached raster
// (made at cachedFactor with that origin) still covers the visible part.
bool viewRegion(Size shown, double factor, double offsetX, double offsetY, Size viewport, const Image& cached, double cachedFactor,
                double cachedX, double cachedY, bool& reuse, int& x0, int& x1, int& y0, int& y1, bool margin = true) {
    const double fullW = shown.width * factor, fullH = shown.height * factor;
    const double imgX0 = offsetX, imgX1 = offsetX + fullW, imgY0 = offsetY, imgY1 = offsetY + fullH;
    auto range = [](double lo, double hi, double from, double to, int& a, int& b) {
        a = static_cast<int>(std::floor(std::max(lo, from)));
        b = static_cast<int>(std::ceil(std::min(hi, to)));
    };
    int needX0, needX1, needY0, needY1; // visible part, in widget pixels
    range(imgX0, imgX1, 0.0, viewport.width, needX0, needX1);
    range(imgY0, imgY1, 0.0, viewport.height, needY0, needY1);
    if (needX1 <= needX0 || needY1 <= needY0)
        return false;
    reuse = false;
    if (cachedFactor == factor && !cached.isNull()) {
        const double cx0 = offsetX + cachedX * factor, cy0 = offsetY + cachedY * factor;
        reuse = cx0 <= needX0 + 0.5 && cy0 <= needY0 + 0.5 && cx0 + cached.width() >= needX1 - 0.5 && cy0 + cached.height() >= needY1 - 0.5;
    }
    // small enough: the whole layer (panning never re-renders); else the visible part plus
    // half a view around it (`margin`; without: just the visible part, e.g. for video frames)
    if (!margin) {
        x0 = needX0;
        x1 = needX1;
        y0 = needY0;
        y1 = needY1;
    } else if (fullW * fullH <= 4.0 * 1024 * 1024) {
        range(imgX0, imgX1, imgX0, imgX1, x0, x1);
        range(imgY0, imgY1, imgY0, imgY1, y0, y1);
    } else {
        range(imgX0, imgX1, needX0 - viewport.width / 2.0, needX1 + viewport.width / 2.0, x0, x1);
        range(imgY0, imgY1, needY0 - viewport.height / 2.0, needY1 + viewport.height / 2.0, y0, y1);
    }
    return true;
}
} // namespace

const Image* LayerAccess::upscaledRaster(const Layer& layer, double factor, double offsetX, double offsetY, Size viewport, double& originX,
                                         double& originY) {
    if (layer.vector_ || factor <= 1.0 + 1e-9 || viewport.isEmpty() || layer.image_.isNull() || layer.isGroup() || layer.frameLevel_ > 0)
        return nullptr;
    setViewLevel(layer, 0); // the view works on the full image now
    bool reuse = false;
    int x0, x1, y0, y1;
    // (media: every frame makes a new raster anyway, so no margin for panning)
    if (!viewRegion(layer.size(), factor, offsetX, offsetY, viewport, layer.upscaled_, layer.upFactor_, layer.upOriginX_, layer.upOriginY_,
                    reuse, x0, x1, y0, y1, !layer.media_))
        return nullptr;
    if (reuse && layer.upVersion_ == layer.renderVersion_) {
        originX = layer.upOriginX_;
        originY = layer.upOriginY_;
        return &layer.upscaled_;
    }
    const double ox = (x0 - offsetX) / factor, oy = (y0 - offsetY) / factor;
    setViewWanted(layer, Rect{static_cast<int>(std::floor(ox)) - 3, static_cast<int>(std::floor(oy)) - 3,
                              static_cast<int>(std::ceil((x1 - x0) / factor)) + 7, static_cast<int>(std::ceil((y1 - y0) / factor)) + 7});
    upscaleBicubic(viewDisplay(layer), factor, ox, oy, x1 - x0, y1 - y0, layer.upscaled_);
    layer.d_.extendDirty(&layer, layer.renderVersion_, layer.renderVersion_ + 1, 3.0); // (the bicubic kernel's reach, and rounding)
    ++layer.renderVersion_;
    ++layer.viewBumps_;
    layer.upVersion_ = layer.renderVersion_;
    layer.upFactor_ = factor;
    layer.upOriginX_ = originX = ox;
    layer.upOriginY_ = originY = oy;
    return layer.upscaled_.isNull() ? nullptr : &layer.upscaled_;
}

const Image* LayerAccess::downscaledRaster(const Layer& layer, DownscaleFilter filter, double factor, double offsetX, double offsetY,
                                           Size viewport, double& originX, double& originY) {
    if (layer.vector_ || !(factor > 0.0) || factor >= 1.0 || viewport.isEmpty() || layer.image_.isNull() || layer.isGroup() || layer.frameLevel_ > 0)
        return nullptr;
    bool reuse = false;
    int x0, x1, y0, y1;
    if (!viewRegion(layer.size(), factor, offsetX, offsetY, viewport, layer.downscaled_, layer.downFactor_, layer.downOriginX_,
                    layer.downOriginY_, reuse, x0, x1, y0, y1, !layer.media_))
        return nullptr;
    // the levels around the factor (they may change the render version: compared after them)
    const double lod = std::log2(1.0 / factor);
    const int level = static_cast<int>(std::floor(lod));
    const bool trilinear = filter == DownscaleFilter::Trilinear;
    if (trilinear)
        (void)mipmap(layer, level + 1, false); // (both levels exist before references to them are kept)
    const Image& fine = mipmap(layer, level, true);
    const double fineScale = static_cast<double>(fine.width()) / layer.size().width;
    if (reuse && layer.downVersion_ == layer.renderVersion_ && layer.downFilter_ == static_cast<int>(filter)) {
        originX = layer.downOriginX_;
        originY = layer.downOriginY_;
        return &layer.downscaled_;
    }
    const double ox = (x0 - offsetX) / factor, oy = (y0 - offsetY) / factor;
    if (filter == DownscaleFilter::Lanczos) {
        downscaleLanczos(fine, fineScale, factor, ox, oy, x1 - x0, y1 - y0, layer.downscaled_);
    } else {
        const Image& coarse = mipmap(layer, level + 1, false);
        const double coarseScale = static_cast<double>(coarse.width()) / layer.size().width;
        const double t = coarse.width() < fine.width() ? lod - level : 0.0; // (the smallest level: no further one)
        downscaleTrilinear(fine, fineScale, coarse, coarseScale, t, factor, ox, oy, x1 - x0, y1 - y0, layer.downscaled_);
    }
    layer.d_.extendDirty(&layer, layer.renderVersion_, layer.renderVersion_ + 1, 4.0 / std::max(factor, 1e-3) + 2.0); // (Lanczos-3 at the factor)
    ++layer.renderVersion_;
    ++layer.viewBumps_;
    layer.downVersion_ = layer.renderVersion_;
    layer.downFactor_ = factor;
    layer.downFilter_ = static_cast<int>(filter);
    layer.downOriginX_ = originX = ox;
    layer.downOriginY_ = originY = oy;
    return layer.downscaled_.isNull() ? nullptr : &layer.downscaled_;
}

const Image* LayerAccess::vectorRaster(const Layer& layer, double factor, double offsetX, double offsetY, Size viewport,
                                       double& originX, double& originY) {
    if (layer.image_.isNull() || viewport.isEmpty())
        return nullptr;
    // SVG at any zoom but 100 %; EPS/PDF only zoomed in (below, the 96 dpi image's mipmaps do)
    if (layer.vector_ ? std::abs(factor - 1.0) < 1e-9 : !(layer.ghostDoc_ && factor > 1.0 + 1e-9))
        return nullptr;
    bool reuse = false;
    int x0, x1, y0, y1;
    if (!viewRegion(layer.size(), factor, offsetX, offsetY, viewport, layer.vectorRaster_, layer.vectorFactor_, layer.vectorOriginX_,
                    layer.vectorOriginY_, reuse, x0, x1, y0, y1))
        return nullptr;
    if (reuse) {
        originX = layer.vectorOriginX_;
        originY = layer.vectorOriginY_;
        return &layer.vectorRaster_;
    }
    const double ox = (x0 - offsetX) / factor, oy = (y0 - offsetY) / factor;
    const int turns = static_cast<int>(layer.rotation_);
    // Ghostscript (EPS/PDF), and SVG drawings that render slowly, on a worker: until the
    // raster is there the view shows the 100 % image
    if (layer.ghostDoc_ || layer.vectorMs_ > 40.0) {
        if (!layer.asyncRaster_)
            layer.asyncRaster_ = std::make_shared<AsyncRaster>();
        const AsyncRaster::Key key{factor, ox, oy, x1 - x0, y1 - y0,
                                   static_cast<std::uint64_t>(turns) | static_cast<std::uint64_t>(layer.page_) << 8};
        Image got;
        if (!layer.asyncRaster_->take(key, got)) {
            // the region in the unturned drawing's raster pixels at this factor
            const double du0 = x0 - offsetX, du1 = x1 - offsetX, dv0 = y0 - offsetY, dv1 = y1 - offsetY;
            const double ws = layer.image_.width() * factor, hs = layer.image_.height() * factor;
            double sx0 = du0, sy0 = dv0;
            if (turns == 1) {
                sx0 = dv0;
                sy0 = hs - du1;
            } else if (turns == 2) {
                sx0 = ws - du1;
                sy0 = hs - dv1;
            } else if (turns == 3) {
                sx0 = ws - dv1;
                sy0 = du0;
            }
            const int w = turns % 2 ? y1 - y0 : x1 - x0, h = turns % 2 ? x1 - x0 : y1 - y0;
            AsyncRaster::Render job;
            if (layer.ghostDoc_) {
                job = [doc = layer.ghostDoc_, f = factor, sx0, sy0, w, h, turns]() {
                    const std::string gs = ghostscript();
                    if (gs.empty())
                        return Image();
                    // raster pixels -> points: 96 dpi at 100 %; PostScript's y grows upwards
                    const double pt = 72.0 / (96.0 * f);
                    const double left = doc->box[0] + sx0 * pt, bottom = doc->box[3] - (sy0 + h) * pt;
                    std::vector<std::string> options;
                    if (doc->pdf)
                        options = {"-dUseCropBox", "-dFirstPage=" + std::to_string(doc->page + 1), "-dLastPage=" + std::to_string(doc->page + 1)};
                    std::string error;
                    Image part = renderRegionWithGhostscript(gs, doc->bytes->data(), doc->bytes->size(), doc->pdf ? ".pdf" : ".eps", options, 96.0 * f,
                                                             left, bottom, w, h, error);
                    if (turns == 0 || part.isNull())
                        return part;
                    Image turned;
                    rotateImage(part, turned, turns);
                    return turned;
                };
            } else {
                job = [doc = layer.vector_, f = factor, sx0, sy0, w, h, turns]() {
                    Image part = doc->render(f, sx0 / f, sy0 / f, w, h);
                    if (turns == 0)
                        return part;
                    Image turned;
                    rotateImage(part, turned, turns);
                    return turned;
                };
            }
            if (layer.asyncRaster_->request(key, std::move(job)))
                layer.d_.box.onTickRequest.notify(); // (tick until it is there)
            return nullptr;
        }
        if (got.width() != x1 - x0 || got.height() != y1 - y0)
            return nullptr; // (Ghostscript failed)
        layer.vectorRaster_ = std::move(got);
    } else if (turns == 0) {
        const auto t0 = std::chrono::steady_clock::now();
        layer.vectorRaster_ = layer.vector_->render(factor, ox, oy, x1 - x0, y1 - y0);
        layer.vectorMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    } else { // render the matching part of the unturned drawing, then turn it
        const double du0 = x0 - offsetX, du1 = x1 - offsetX, dv0 = y0 - offsetY, dv1 = y1 - offsetY;
        const double ws = layer.image_.width() * factor, hs = layer.image_.height() * factor;
        double sx0 = du0, sy0 = dv0;
        if (turns == 1) {
            sx0 = dv0;
            sy0 = hs - du1;
        } else if (turns == 2) {
            sx0 = ws - du1;
            sy0 = hs - dv1;
        } else {
            sx0 = ws - dv1;
            sy0 = du0;
        }
        const int w = turns % 2 ? y1 - y0 : x1 - x0, h = turns % 2 ? x1 - x0 : y1 - y0;
        const auto t0 = std::chrono::steady_clock::now();
        const Image part = layer.vector_->render(factor, sx0 / factor, sy0 / factor, w, h);
        layer.vectorMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        rotateImage(part, layer.vectorRaster_, turns);
    }
    if (layer.adjustEnabled_ && !layer.applied().isIdentity()) {
        AdjustmentSettings s = layer.applied();
        s.deblock = s.dering = s.deband = 0.0; // a drawing has no compression artifacts
        // the local tone's area in raster pixels (the raster is only the visible part)
        s.shadowRadius = (s.shadowRadius > 0 ? s.shadowRadius : std::max(8.0, 0.02 * std::max(layer.image_.width(), layer.image_.height()))) * factor;
        if (!s.isIdentity())
            applyAdjustments(layer.vectorRaster_, s);
    }
    if (const ColorTransform* xf = layer.colorTransform())
        xf->apply(layer.vectorRaster_);
    ++layer.renderVersion_;
    ++layer.viewBumps_;
    layer.vectorFactor_ = factor;
    layer.vectorOriginX_ = originX = ox;
    layer.vectorOriginY_ = originY = oy;
    return layer.vectorRaster_.isNull() ? nullptr : &layer.vectorRaster_;
}

bool LayerAccess::showMediaFrame(Layer& layer, double t) {
    if (!layer.media_)
        return false;
    long index = layer.mediaFrame_;
    if (!layer.media_->frameInto(std::clamp(t, 0.0, layer.media_->duration()), index, layer.image_))
        return false;
    layer.mediaFrame_ = index;
    layer.mediaTime_ = t;
    layer.frameLevel_ = 0;
    if (const Size full = layer.media_->frameSize(); !full.isEmpty() && layer.image_.width() < full.width) {
        for (int w = full.width; w > layer.image_.width() && layer.frameLevel_ < 8; w = std::max(1, (w + 1) / 2))
            ++layer.frameLevel_;
        layer.fullSize_ = full;
    }
    layer.deep_ = layer.media_->deepFrame(); // its 16-bit copy, if the source sends one
    if (layer.stillEnhanced_) { // a new frame: the enhanced still (now recycled by the source) is gone
        layer.unenhanced_ = Image();
        layer.unenhancedDeep_.reset();
        layer.stillEnhanced_ = false;
    }
    layer.mipmaps_.clear();
    layer.levelsDirty_ = true;
    layer.adjustedDirty_ = true;
    const std::uint64_t before = layer.renderVersion_++;
    const Size own = layer.ownSize();
    layer.noteDirty({0, 0, own.width, own.height}, before); // (the frame covers the layer, not the view)
    return true;
}

double LayerAccess::delay(const Layer& layer) { return layer.delay_; }

bool LayerAccess::mediaPending(const Layer& layer) { return layer.media_ && layer.media_->pending(); }

std::uint64_t LayerAccess::renderVersion(const Layer& layer) { return layer.renderVersion_; }
long LayerAccess::mediaFrame(const Layer& layer) { return layer.mediaFrame_; }
void LayerAccess::setSource(Layer& layer, std::string source) { layer.source_ = std::move(source); }

void LayerAccess::setStillFrame(Layer& layer, Image enhanced, std::shared_ptr<const DeepImage> deep) {
    if (enhanced.isNull() || enhanced.size() != layer.image_.size())
        return;
    if (!layer.stillEnhanced_) {
        layer.unenhanced_ = std::move(layer.image_);
        layer.unenhancedDeep_ = std::move(layer.deep_);
    }
    layer.image_ = std::move(enhanced);
    layer.deep_ = deep && deep->size() == layer.image_.size() ? std::move(deep) : nullptr;
    layer.stillEnhanced_ = true;
    layer.mipmaps_.clear();
    layer.levelsDirty_ = true;
    layer.adjustedDirty_ = true;
    ++layer.renderVersion_;
}

void LayerAccess::restoreStillFrame(Layer& layer) {
    if (!layer.stillEnhanced_)
        return;
    layer.image_ = std::move(layer.unenhanced_);
    layer.unenhanced_ = Image();
    layer.deep_ = std::move(layer.unenhancedDeep_);
    layer.unenhancedDeep_.reset();
    layer.stillEnhanced_ = false;
    layer.mipmaps_.clear();
    layer.levelsDirty_ = true;
    layer.adjustedDirty_ = true;
    ++layer.renderVersion_;
}
MediaSource* LayerAccess::media(const Layer& layer) { return layer.media_.get(); }

void LayerAccess::updateDeepRequest(Layer& layer) { layer.updateDeepRequest(); }

namespace {
bool reducedDecoding = true; // (LMB_REDUCED_DECODING=0 turns it off: a comparison)
} // namespace

void LayerAccess::updateFrameLevel(Layer& layer, bool playing) {
    if (!layer.media_)
        return;
    static const bool off = [] {
        const char* e = std::getenv("LMB_REDUCED_DECODING");
        return e && std::string(e) == "0";
    }();
    // not for layers whose full frame something else needs: masks drawn at full size are
    // fine (the program scales), an enhanced still or pixel edits are not playing anyway
    const int level = playing && reducedDecoding && !off ? std::max(0, layer.viewLevel_) : 0;
    layer.media_->setOutputLevel(level, !playing);
}

int LayerAccess::frameLevel(const Layer& layer) { return layer.frameLevel_; }

std::shared_ptr<AudioStream> LayerAccess::audio(const Layer& layer) { return layer.media_ ? layer.media_->audio() : nullptr; }

double LayerAccess::volume(const Layer& layer) { return layer.volume_; }

double LayerAccess::nextFrameTime(const Layer& layer, double t) { return layer.media_ ? layer.media_->nextFrameTime(t) : -1.0; }

double LayerAccess::prevFrameTime(const Layer& layer, double t) { return layer.media_ ? layer.media_->prevFrameTime(t) : -1.0; }

} // namespace detail

// ---- Layers ----------------------------------------------------------------

Layers::Layers(detail::BoxImpl& d, Layer* owner) : d_(d), owner_(owner) {}
Layers::~Layers() = default;

Layer& Layers::add() { return insertNew(items_.size(), false, std::string()); }
Layer& Layers::insert(std::size_t index) { return insertNew(index, false, std::string()); }
Layer& Layers::addGroup(const std::string& name) { return insertNew(items_.size(), true, name); }

namespace {
// a PSD layer mask (gray at its own place, the default color outside) at the size and place of an area
Image psdMaskFor(const detail::PsdLayer& p, int left, int top, int width, int height) {
    Image m(width, height);
    m.fill(Color::fromRgb(p.maskDefault, p.maskDefault, p.maskDefault));
    for (int y = 0; y < height; ++y) {
        const int my = top + y - p.maskTop;
        if (my < 0 || my >= p.mask.height())
            continue;
        for (int x = 0; x < width; ++x) {
            const int mx = left + x - p.maskLeft;
            if (mx >= 0 && mx < p.mask.width())
                std::memcpy(m.scanLine(y) + static_cast<std::size_t>(x) * 4u, p.mask.scanLine(my) + static_cast<std::size_t>(mx) * 4u, 4);
        }
    }
    return m;
}
} // namespace

Layer* Layers::addLayered(const std::string& path, std::string* error, std::vector<std::string>* warnings) {
    auto fail = [&](const std::string& m) -> Layer* {
        if (error)
            *error = m;
        return nullptr;
    };
    std::vector<std::uint8_t> bytes;
    std::string err;
    if (!detail::readFileHead(path, 64, bytes, err))
        return fail(err);
    if (!detail::isPsd(bytes.data(), bytes.size())) {
        Layer& l = add();
        if (!l.load(path)) {
            const std::string why = l.errorMessage();
            remove(count() - 1);
            return fail(why.empty() ? "could not load " + path : why);
        }
        return &l;
    }
    if (!detail::readFile(path, bytes, err))
        return fail(err);
    Size canvas;
    std::vector<std::string> notes;
    detail::PsdLight light;
    std::vector<detail::PsdLayer> psd = detail::decodePsdLayers(bytes.data(), bytes.size(), err, &notes, &canvas, &light);
    if (psd.empty()) { // no layers (or unreadable): the composite
        if (!err.empty())
            notes.push_back(err + " (the merged image is shown)");
        Layer& l = add();
        if (!l.load(path)) {
            const std::string why = l.errorMessage();
            remove(count() - 1);
            return fail(why.empty() ? "could not load " + path : why);
        }
        if (warnings)
            warnings->insert(warnings->end(), notes.begin(), notes.end());
        return &l;
    }
    if (d_.document.size.isEmpty()) { // (a defined document stays, with its light)
        d_.setDocumentSize(canvas, true);
        d_.box.document.globalLightAngle = light.angle;
        d_.box.document.globalLightAltitude = light.altitude;
    }
    std::string stem = path;
    if (const auto slash = stem.find_last_of("/\\"); slash != std::string::npos)
        stem = stem.substr(slash + 1);
    if (const auto dot = stem.find_last_of('.'); dot != std::string::npos && dot > 0)
        stem = stem.substr(0, dot);
    Layer& root = addGroup(stem);
    // bottom to top: a divider opens a group, the group record closes it
    std::vector<Layer*> stack = {&root};
    struct Base {
        const detail::PsdLayer* psd = nullptr;
        Layer* layer = nullptr;
    };
    std::vector<Base> clipBase = {{}}; // per open stack: the last unclipped image layer
    auto apply = [&](Layer& l, const detail::PsdLayer& p, bool group) {
        l.name = p.name;
        l.visible = p.visible;
        l.opacity = p.opacity;
        BlendMode m;
        if (!detail::psdBlendMode(p.blendKey, m))
            notes.push_back("psd: layer \"" + p.name + "\": blend mode \"" + p.blendKey + "\" shown as Normal");
        l.blendMode = m;
        if (group && p.blendKey == "norm") // an isolated group: its children blend only inside it
            for (std::size_t i = 0; i < l.children().count(); ++i)
                if (l.children()[i].blendMode.get() != BlendMode::Normal)
                    l.children()[i].blendScope = BlendScope::WithinGroup;
        if (p.hasStyle)
            l.setStyle(p.style);
        else if (p.effects) // (only the old lrFX form)
            notes.push_back("psd: layer \"" + p.name + "\": layer effects are not shown");
    };
    for (const detail::PsdLayer& p : psd) {
        if (p.kind == detail::PsdLayer::Kind::GroupStart) {
            Layer& g = stack.back()->children().addGroup();
            stack.push_back(&g);
            clipBase.push_back({});
            continue;
        }
        if (p.kind == detail::PsdLayer::Kind::GroupEnd) {
            if (stack.size() < 2) { // (a group without its divider: ignored)
                notes.push_back("psd: unbalanced layer groups");
                continue;
            }
            Layer& g = *stack.back();
            stack.pop_back();
            clipBase.pop_back();
            apply(g, p, true);
            if (p.hasMask) {
                g.setMask(psdMaskFor(p, 0, 0, canvas.width, canvas.height));
                g.maskEnabled = !p.maskDisabled;
            }
            clipBase.back() = {};
            continue;
        }
        if (!p.special.empty()) {
            notes.push_back("psd: layer \"" + p.name + "\": adjustment / fill layer (" + p.special + ") left out");
            continue;
        }
        Layer& l = stack.back()->children().add();
        if (!p.image.isNull())
            l.setImage(p.image);
        apply(l, p, false);
        l.transform.x = p.left;
        l.transform.y = p.top;
        const int w = p.image.width(), h = p.image.height();
        Image mask;
        if (p.hasMask && !p.image.isNull() && !p.maskDisabled)
            mask = psdMaskFor(p, p.left, p.top, w, h);
        if (p.clipping && !p.image.isNull()) {
            // a clipping mask: visible where the base layer below is (its alpha as part of the mask)
            const Base& b = clipBase.back();
            if (!b.psd || b.psd->image.isNull()) {
                notes.push_back("psd: layer \"" + p.name + "\": clipping onto a group is not supported");
            } else {
                if (mask.isNull()) {
                    mask = Image(w, h);
                    mask.fill(Color::fromRgb(255, 255, 255));
                }
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x) {
                        const int bx = p.left + x - b.psd->left, by = p.top + y - b.psd->top;
                        const std::uint32_t a = b.psd->image.pixelColor(bx, by).a; // (outside: 0)
                        std::uint8_t* q = mask.scanLine(y) + static_cast<std::size_t>(x) * 4u;
                        const auto v = static_cast<std::uint8_t>((q[0] * a + 127u) / 255u);
                        q[0] = q[1] = q[2] = v;
                    }
            }
        } else if (!p.clipping) {
            clipBase.back() = {&p, &l};
        }
        if (!mask.isNull())
            l.setMask(mask);
        else if (p.hasMask && p.maskDisabled) {
            l.setMask(psdMaskFor(p, p.left, p.top, w, h));
            l.maskEnabled = false;
        }
    }
    if (stack.size() > 1)
        notes.push_back("psd: unbalanced layer groups");
    if (warnings)
        warnings->insert(warnings->end(), notes.begin(), notes.end());
    return &root;
}
Layer& Layers::insertGroup(std::size_t index, const std::string& name) { return insertNew(index, true, name); }

Layer& Layers::insertNew(std::size_t index, bool group, const std::string& name) {
    if (index > items_.size())
        throw std::out_of_range("Layers::insert: index out of range");
    auto it = items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(index),
                            std::unique_ptr<Layer>(new Layer(d_, this, group)));
    Layer& layer = **it;
    layer.name_ = name;
    d_.box.onLayerAdd.notify(layer);
    d_.requestUpdate();
    return layer;
}

void Layers::notifyRemoved(Layer& layer) {
    if (layer.children_)
        for (std::size_t i = layer.children_->items_.size(); i-- > 0;)
            notifyRemoved(*layer.children_->items_[i]);
    d_.box.onLayerRemove.notify(layer);
}

std::vector<Layer*> Layers::findByTag(const std::string& tag) {
    std::vector<Layer*> out;
    for (const auto& item : items_) {
        if (item->hasTag(tag))
            out.push_back(item.get());
        if (item->children_) {
            std::vector<Layer*> sub = item->children_->findByTag(tag);
            out.insert(out.end(), sub.begin(), sub.end());
        }
    }
    return out;
}

Layer* Layers::find(const std::string& path) {
    const auto slash = path.find('/');
    const std::string head = path.substr(0, slash);
    for (std::size_t i = items_.size(); i-- > 0;) { // topmost first
        Layer& l = *items_[i];
        if (l.name_ != head)
            continue;
        if (slash == std::string::npos)
            return &l;
        if (l.children_)
            if (Layer* found = l.children_->find(path.substr(slash + 1)))
                return found;
    }
    return nullptr;
}

bool Layers::remove(std::size_t index) {
    if (index >= items_.size())
        throw std::out_of_range("Layers::remove: index out of range");
    Layer* layer = items_[index].get();
    Cancelable cancel;
    d_.box.onBeforeLayerRemove.notify(*layer, cancel);
    if (cancel.canceled())
        return false;
    // A slot may have changed the stack.
    if (!indexOf(*layer))
        return false;
    notifyRemoved(*layer);
    // A slot may have changed the stack, so look the layer up again.
    auto it = std::find_if(items_.begin(), items_.end(), [layer](const auto& p) { return p.get() == layer; });
    if (it != items_.end())
        items_.erase(it);
    d_.contentChanged();
    return true;
}

bool Layers::moveUp(std::size_t index) {
    if (index >= items_.size())
        throw std::out_of_range("Layers::moveUp: index out of range");
    return index + 1 < items_.size() && move(index, index + 1);
}

bool Layers::moveDown(std::size_t index) {
    if (index >= items_.size())
        throw std::out_of_range("Layers::moveDown: index out of range");
    return index > 0 && move(index, index - 1);
}

bool Layers::move(std::size_t from, std::size_t to) {
    if (from >= items_.size() || to >= items_.size())
        throw std::out_of_range("Layers::move: index out of range");
    if (from == to)
        return true;
    Cancelable cancel;
    Layer* layer = items_[from].get();
    d_.box.onBeforeLayerReorder.notify(*layer, to, cancel);
    if (cancel.canceled())
        return false;
    // A slot may have changed the stack: work with the layer's current position.
    const auto now = indexOf(*layer);
    if (!now || to >= items_.size())
        return false;
    from = *now;
    std::unique_ptr<Layer> tmp = std::move(items_[from]);
    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(from));
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(to), std::move(tmp));
    d_.box.onLayerReorder.notify(*items_[to]);
    d_.requestUpdate();
    return true;
}

void Layers::clear() {
    // Top to bottom; a canceled removal leaves that layer in place.
    for (std::size_t i = items_.size(); i-- > 0;)
        if (i < items_.size())
            remove(i);
}

Layer& Layers::operator[](std::size_t index) {
    if (index >= items_.size())
        throw std::out_of_range("Layers: index out of range");
    return *items_[index];
}

const Layer& Layers::operator[](std::size_t index) const {
    if (index >= items_.size())
        throw std::out_of_range("Layers: index out of range");
    return *items_[index];
}

std::optional<std::size_t> Layers::indexOf(const Layer& layer) const {
    for (std::size_t i = 0; i < items_.size(); ++i)
        if (items_[i].get() == &layer)
            return i;
    return std::nullopt;
}

} // namespace lmb
