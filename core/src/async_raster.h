#pragma once
// A layer's sharp raster of the visible part (SVG when it renders slowly, EPS/PDF through
// Ghostscript) made on a worker thread while the view shows the blurry 100 % image. One
// thread per layer at a time; a newer request replaces the waiting one; the thread owns
// everything it uses (it may outlive the layer).

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

#include "lmb/image.h"

namespace lmb::detail {

class AsyncRaster {
public:
    struct Key {
        double factor = 0, originX = 0, originY = 0;
        int width = 0, height = 0;
        std::uint64_t version = 0; // what the layer showed (rotation, page ...)
        bool operator==(const Key&) const = default;
    };
    using Render = std::function<Image()>;

    AsyncRaster();
    ~AsyncRaster();
    // The finished result for `key` (moved out), or false.
    bool take(const Key& key, Image& out);
    // Makes `key` the wanted raster: runs `render` on the worker unless it runs for that key already.
    // true when it queued something new (the box should tick until it is there)
    bool request(const Key& key, Render render);
    // A job runs or waits, or a result waits to be taken.
    bool pending() const;
    // A result arrived since the last call (the view should redraw).
    bool arrived();

private:
    struct State;
    std::shared_ptr<State> s_;
};

} // namespace lmb::detail
