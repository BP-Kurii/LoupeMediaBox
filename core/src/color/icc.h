#pragma once
// ICC profiles and color transforms, own implementation (no LittleCMS):
// matrix/TRC and gray TRC profiles both ways, lut8/lut16/lutAtoB (A2B0) as a source.
// The profile connection space is CIE XYZ relative to D50.

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "lmb/color_profile.h"
#include "lmb/image.h"

namespace lmb::detail {

using Mat3 = std::array<std::array<double, 3>, 3>;

// A tone curve ('curv' or 'para').
struct IccCurve {
    enum class Kind { Identity, Gamma, Table, Parametric } kind = Kind::Identity;
    double gamma = 1.0;
    std::vector<double> table;           // Table: values 0..1 at equal steps
    int function = 0;                    // Parametric: ICC function type 0..4
    std::array<double, 7> p{};           // g, a, b, c, d, e, f
    double eval(double x) const;
    bool isIdentity() const;
};

// A lookup-table transform (lut8 'mft1', lut16 'mft2', lutAtoB 'mAB ').
struct IccLut {
    int inputs = 0, outputs = 0;
    std::vector<IccCurve> aCurves;      // per input (mft: the input tables)
    std::vector<int> grid;              // grid points per input (empty: no CLUT)
    std::vector<double> clut;           // values 0..1, first input slowest
    std::vector<IccCurve> mCurves;      // lutAtoB only
    bool hasMatrix = false;             // lutAtoB: 3x3 + offsets after the M curves
    std::array<double, 12> matrix{};
    std::vector<IccCurve> bCurves;      // per output (mft: the output tables)
    enum class Encoding { Mft8, Mft16, V4 } encoding = Encoding::V4;
    void eval(const double* in, double* out) const; // device 0..1 -> PCS 0..1 (encoded)
    void clutStage(const double* a, double* c) const; // after the A curves: the CLUT (or a copy)
    void matrixStage(double* c) const;                // lutAtoB: after the M curves
};

struct IccProfile {
    std::vector<std::uint8_t> data;
    std::string description;
    ColorModel model = ColorModel::Unknown;
    bool pcsLab = false;
    // matrix/TRC (RGB) or gray TRC
    bool shaper = false;
    Mat3 toXyz{};                        // linear RGB -> XYZ (D50)
    std::array<IccCurve, 3> trc;         // gray: trc[0]
    // A2B0 (perceptual), when present
    std::shared_ptr<IccLut> a2b;

    static std::shared_ptr<const IccProfile> parse(const std::uint8_t* d, std::size_t n, std::string& error);
    static ColorProfile wrap(std::shared_ptr<const IccProfile> p) { return ColorProfile(std::move(p)); }
    static const IccProfile* of(const ColorProfile& p) { return p.d_.get(); }
    static std::shared_ptr<const IccProfile> shared(const ColorProfile& p) { return p.d_; }

    int channels() const;
    bool canBeOutput() const { return shaper && model == ColorModel::Rgb; }
    // Device values (0..1) -> XYZ D50.
    void toPcs(const double* device, double xyz[3]) const;
    void pcsToXyz(const double* pcs, double xyz[3]) const; // the A2B0 output (encoded) -> XYZ
};

// ICC v4 data of a matrix/TRC RGB profile (primaries and white as CIE xy; the curve
// as an ICC parametric function).
std::vector<std::uint8_t> makeMatrixProfile(const std::string& description, const double primaries[6], const double white[2],
                                            int function, const std::array<double, 7>& params);

// Converts 8-bit premultiplied BGRA images between two profiles.
class ColorTransform {
public:
    // nullptr when no conversion is needed (equivalent profiles) or possible
    // (`dst` can't be an output, or `src` doesn't describe RGB or gray).
    static std::shared_ptr<const ColorTransform> create(const ColorProfile& src, const ColorProfile& dst);
    void apply(Image& image) const;                  // in place
    void apply(const Image& src, Image& dst) const;  // dst gets src's size
    void applyRow(std::uint8_t* bgra, int count) const;

private:
    void mapRgb(int r, int g, int b, std::uint8_t out[3]) const;
    bool matrix_ = false;
    // matrix path: source curves, combined matrix, the output curve's inverse
    std::array<std::array<float, 256>, 3> lin_{};
    std::array<std::array<float, 3>, 3> m_{};
    std::array<std::vector<std::uint8_t>, 3> out_;
    // lookup-table sources (3 inputs): exact through the profile's own CLUT
    std::shared_ptr<const IccProfile> lutProfile_;
    std::array<std::array<double, 256>, 3> aTab_{};     // the A curves for every 8-bit input
    std::array<std::vector<double>, 3> mTab_, bTab_;    // M and B curves, tabulated (4096 steps)
    std::array<std::array<double, 3>, 3> fromXyz_{};
    // other sources (e.g. a gray LUT): a 33^3 grid of linear output values (0..1), then out_
    static constexpr int kGrid = 33;
    std::vector<float> grid_;
};

} // namespace lmb::detail
