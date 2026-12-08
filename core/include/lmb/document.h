#pragma once

// The document (`box.document`): the canvas the layers are shown on and
// saved at. Without one (an empty box) the first layer that has a size sets it
// ("automatic"); set by the API (or loaded from a .lmb file) it stays as it is.
// Layers bigger than the document, or moved and turned, keep all their pixels:
// only the part on the document is shown and saved. Layer transforms never
// change the document; document.turn() turns the whole picture (document,
// layers and markers).

#include <string>
#include <vector>

#include "lmb/color_profile.h"
#include "lmb/export.h"
#include "lmb/property.h"
#include "lmb/types.h"

namespace lmb {

namespace detail { struct BoxImpl; }

// How box.document.save() writes a .lmb file (a ZIP: manifest.json, the layers'
// pixels as PNG, a preview).
struct LmbSaveOptions {
    bool layerImages = true;  // every layer's current pixels (the fallback for a missing source);
                              // layers without a source file are always stored
    bool preview = true;      // preview.png: the document composed
    int pngCompression = 0;   // 0: uncompressed (fast to write and read) .. 9
};

class LMB_API Document {
public:
    Document(const Document&) = delete;
    Document& operator=(const Document&) = delete;

    // box.document.width = 500; -- setting fixes the document (not automatic any more);
    // 0 for one of them: no document until both are set (or the next layer sets it)
    Property<int> width;
    Property<int> height;
    Size size() const;                // empty: no document yet
    bool isDefined() const { return !size().isEmpty(); }
    // Set by the first layer (and given up again when the box becomes empty).
    bool isAutomatic() const;
    // Fixes the size (not automatic any more); an empty size: no document, the next
    // layer sets one. onDocumentSizeChange.
    void setSize(Size size);
    void reset();                     // no document (automatic again)
    // The whole picture turned clockwise by 90 * quarterTurns degrees: the size,
    // every layer's rotation and the markers (and the view's center point).
    void turn(int quarterTurns);

    Property<int> channels;           // 1 gray, 3 RGB, 4 RGBA (default 4): what the document holds
    Property<std::string> name;       // free text, saved with the document
    // The global light of the layer styles: effects with useGlobalLight share it.
    Property<double> globalLightAngle;    // degrees, default 120 (from the upper left)
    Property<double> globalLightAltitude; // 0 .. 90, default 30
    // Counts the saves of this document (0: never saved; read back by load()).
    int revision() const;

    // ---- color ----
    // The working space: every layer is converted into it (from its own colorProfile)
    // for the view, composite() and saving; saved images carry it. Default sRGB.
    // Only profiles that canBeOutput() (matrix/TRC RGB); a null profile means sRGB.
    // reset() sets sRGB again.
    ColorProfile colorProfile() const;
    bool setColorProfile(const ColorProfile& profile, std::string* error = nullptr);

    // ---- EXIF ----
    // What composites (box.save, composite()) carry: set with setExif(), else (automatic)
    // the exif() of the first image layer that has one (bottom up, groups included).
    // The orientation reads 1. reset() makes it automatic again; setExif({}) means none.
    std::vector<std::uint8_t> exif() const;
    void setExif(std::vector<std::uint8_t> exif);
    bool exifAutomatic() const;

    // ---- the .lmb file ----
    // Everything that makes up the work: the document, the layer tree (sources by
    // absolute and relative path, all layer settings, masks, adjustments), the
    // timeline position (frame-exact), time ranges, playback settings, markers,
    // the view and the display settings. Not saved: host settings (panel/allow*,
    // hotkeys, docks, modifier keys). Increments revision().
    bool save(const std::string& path, const LmbSaveOptions& options = {}, std::string* error = nullptr);
    // Replaces the box's layers, markers, time ranges and document. A source is
    // looked for relative to the .lmb first, then at its absolute path; a missing
    // (or unloadable) one becomes an image layer with the stored pixels, its
    // source() kept, and a line in `warnings`.
    bool load(const std::string& path, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr);

private:
    friend class LoupeMediaBox;
    explicit Document(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
