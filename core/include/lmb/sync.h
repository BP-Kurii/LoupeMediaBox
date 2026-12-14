#pragma once

// Synchronized boxes (`box.syncWith(other)`, settings in `box.sync`): zoom,
// pan and markers of one box follow the others in its group, e.g. for a
// comparison row (original | prediction | ground truth).
//
// Relative mode (default) works independently of the image sizes: the image
// point in the viewport center is passed as a fraction of the image size and
// the zoom relative to "fit", so a 4x larger image shows the same spot at the
// same relative size (markers likewise as fractions). Absolute mode passes
// image pixels and the zoom factor as they are.
//
// A change is passed from box A to box B when both have that part enabled.
// The receiving box fires its normal events (onZoomChange, onPan,
// onMarkerAdd, ...); mirrored marker changes skip its onBefore* events, so
// the marker lists stay the same in every box.

#include <cstdint>

#include "lmb/export.h"
#include "lmb/property.h"

namespace lmb {

namespace detail { struct BoxImpl; struct BoxMembers; }

enum class SyncMode : std::uint8_t { Relative, Absolute };

class LMB_API Sync {
public:
    Sync(const Sync&) = delete;
    Sync& operator=(const Sync&) = delete;

    Property<bool> zoom;      // default true
    Property<bool> pan;       // default true
    Property<bool> markers;   // default true
    Property<SyncMode> mode;  // how this box follows the others, default Relative

private:
    friend class LoupeMediaBox;
    friend struct detail::BoxMembers;
    explicit Sync(detail::BoxImpl& d);
    detail::BoxImpl& d_;
};

} // namespace lmb
