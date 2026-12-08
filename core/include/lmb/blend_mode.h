#pragma once

#include <cstdint>

#include "lmb/export.h"

namespace lmb {

// Layer blend modes. The first 16 follow the W3C "Compositing and Blending"
// spec (the same formulas browsers use, close to Photoshop); the last four
// are Photoshop extras. German Photoshop names in the comments.
enum class BlendMode : std::uint8_t {
    Normal,      // Normal
    Multiply,    // Multiplizieren
    Screen,      // Negativ multiplizieren
    Overlay,     // Ineinanderkopieren
    Darken,      // Abdunkeln
    Lighten,     // Aufhellen
    ColorDodge,  // Farbig abwedeln
    ColorBurn,   // Farbig nachbelichten
    HardLight,   // Hartes Licht
    SoftLight,   // Weiches Licht
    Difference,  // Differenz
    Exclusion,   // Ausschluss
    Hue,         // Farbton
    Saturation,  // Sättigung
    Color,       // Farbe
    Luminosity,  // Luminanz
    LinearDodge, // Linear abwedeln (Addieren)
    LinearBurn,  // Linear nachbelichten
    Subtract,    // Subtrahieren
    Divide,      // Dividieren
};

constexpr int kBlendModeCount = 20;

// English name ("Multiply", ...), for UIs and logs.
LMB_API const char* blendModeName(BlendMode mode);

} // namespace lmb
