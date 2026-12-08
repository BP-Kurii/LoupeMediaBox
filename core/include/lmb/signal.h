#pragma once

// Event mechanism of the core: Signal<Args...> with Connection tokens.
//
//   auto c = box.onZoomChange.connect([](double factor) { ... });
//   c.disconnect();                       // or keep a ScopedConnection
//
// Slots may connect or disconnect (themselves or others) while a signal is
// being delivered: a slot disconnected during delivery is not called anymore,
// a slot connected during delivery is called from the next notify() on.
// Not thread-safe: use a signal from one thread (the UI thread).
//
// Qt defines `emit`, `signals`, `slots` and `foreach` as macros, so the core
// headers must never use these words as identifiers (hence notify()).

#include <cstdint>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace lmb {

namespace detail {
struct SignalStateBase {
    virtual ~SignalStateBase() = default;
    virtual void disconnect(std::uint64_t id) = 0;
    virtual bool isConnected(std::uint64_t id) const = 0;
};
} // namespace detail

class Connection {
public:
    Connection() = default;

    void disconnect() {
        if (auto state = state_.lock())
            state->disconnect(id_);
        state_.reset();
    }
    bool connected() const {
        auto state = state_.lock();
        return state && state->isConnected(id_);
    }

private:
    template <typename...> friend class Signal;
    Connection(std::weak_ptr<detail::SignalStateBase> state, std::uint64_t id) : state_(std::move(state)), id_(id) {}

    std::weak_ptr<detail::SignalStateBase> state_;
    std::uint64_t id_ = 0;
};

// Disconnects automatically when it goes out of scope.
class ScopedConnection {
public:
    ScopedConnection() = default;
    ScopedConnection(Connection c) : c_(std::move(c)) {}
    ScopedConnection(const ScopedConnection&) = delete;
    ScopedConnection& operator=(const ScopedConnection&) = delete;
    ScopedConnection(ScopedConnection&& o) noexcept : c_(std::exchange(o.c_, Connection{})) {}
    ScopedConnection& operator=(ScopedConnection&& o) noexcept {
        if (this != &o) {
            c_.disconnect();
            c_ = std::exchange(o.c_, Connection{});
        }
        return *this;
    }
    ~ScopedConnection() { c_.disconnect(); }

    void disconnect() { c_.disconnect(); }
    bool connected() const { return c_.connected(); }
    Connection release() { return std::exchange(c_, Connection{}); }

private:
    Connection c_;
};

// Passed to the onBefore* events. A slot calls cancel() to stop the action;
// the remaining slots still run and can check canceled().
class Cancelable {
public:
    void cancel() { canceled_ = true; }
    bool canceled() const { return canceled_; }

private:
    bool canceled_ = false;
};

template <typename... Args>
class Signal {
public:
    using Slot = std::function<void(Args...)>;

    Signal() : state_(std::make_shared<State>()) {}
    Signal(const Signal&) = delete;
    Signal& operator=(const Signal&) = delete;

    Connection connect(Slot slot) {
        const std::uint64_t id = ++state_->nextId;
        state_->entries.push_back({id, std::make_shared<Slot>(std::move(slot))});
        return Connection(state_, id);
    }

    void disconnectAll() { state_->entries.clear(); }
    std::size_t connectionCount() const { return state_->entries.size(); }

    // Calls every connected slot in connection order.
    void notify(Args... args) const {
        if (state_->entries.empty())
            return;
        // Snapshot, so slots may modify the connection list during delivery.
        const std::vector<Entry> snapshot = state_->entries;
        const std::shared_ptr<State> keepAlive = state_;
        for (const Entry& e : snapshot) {
            if (keepAlive->isConnected(e.id))
                (*e.slot)(args...);
        }
    }

private:
    struct Entry {
        std::uint64_t id;
        std::shared_ptr<Slot> slot;
    };
    struct State final : detail::SignalStateBase {
        std::vector<Entry> entries;
        std::uint64_t nextId = 0;

        void disconnect(std::uint64_t id) override {
            std::erase_if(entries, [id](const Entry& e) { return e.id == id; });
        }
        bool isConnected(std::uint64_t id) const override {
            for (const Entry& e : entries)
                if (e.id == id)
                    return true;
            return false;
        }
    };

    std::shared_ptr<State> state_;
};

} // namespace lmb
