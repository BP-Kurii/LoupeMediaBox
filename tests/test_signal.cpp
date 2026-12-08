#include "lmb/signal.h"

#include "lmbtest.h"

using lmb::Connection;
using lmb::ScopedConnection;
using lmb::Signal;

TEST_CASE("signal: connected slots are called in order with the arguments") {
    Signal<int, const std::string&> s;
    std::vector<std::string> calls;
    s.connect([&](int i, const std::string& t) { calls.push_back("a" + std::to_string(i) + t); });
    s.connect([&](int i, const std::string& t) { calls.push_back("b" + std::to_string(i) + t); });
    s.notify(7, "x");
    REQUIRE(calls.size() == 2);
    CHECK_EQ(calls[0], std::string("a7x"));
    CHECK_EQ(calls[1], std::string("b7x"));
    CHECK_EQ(s.connectionCount(), std::size_t{2});
}

TEST_CASE("signal: disconnect stops delivery") {
    Signal<> s;
    int n = 0;
    Connection c = s.connect([&] { ++n; });
    CHECK(c.connected());
    s.notify();
    c.disconnect();
    CHECK(!c.connected());
    s.notify();
    CHECK_EQ(n, 1);
    c.disconnect(); // twice is harmless
}

TEST_CASE("signal: a slot disconnected during delivery is not called anymore") {
    Signal<> s;
    int second = 0;
    Connection c2;
    s.connect([&] { c2.disconnect(); });
    c2 = s.connect([&] { ++second; });
    s.notify();
    CHECK_EQ(second, 0);
}

TEST_CASE("signal: a slot may disconnect itself") {
    Signal<> s;
    int n = 0;
    Connection self;
    self = s.connect([&] {
        ++n;
        self.disconnect();
    });
    s.notify();
    s.notify();
    CHECK_EQ(n, 1);
}

TEST_CASE("signal: a slot connected during delivery runs from the next notify") {
    Signal<> s;
    int late = 0;
    bool added = false;
    s.connect([&] {
        if (!added) {
            added = true;
            s.connect([&] { ++late; });
        }
    });
    s.notify();
    CHECK_EQ(late, 0);
    s.notify();
    CHECK_EQ(late, 1);
}

TEST_CASE("signal: connections outliving the signal are safe") {
    Connection c;
    {
        Signal<> s;
        c = s.connect([] {});
        CHECK(c.connected());
    }
    CHECK(!c.connected());
    c.disconnect();
}

TEST_CASE("signal: ScopedConnection disconnects at scope end") {
    Signal<> s;
    int n = 0;
    {
        ScopedConnection sc = s.connect([&] { ++n; });
        s.notify();
    }
    s.notify();
    CHECK_EQ(n, 1);
    CHECK_EQ(s.connectionCount(), std::size_t{0});
}
