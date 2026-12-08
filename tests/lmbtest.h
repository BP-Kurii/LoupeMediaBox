#pragma once

// Minimal test framework (no third-party dependency).
//
//   TEST_CASE("zoom: wheel keeps the point under the cursor") { CHECK(...); }
//
// CHECK* records a failure and continues, REQUIRE stops the current test.
// Run `lmb_tests [filter...]` to run only tests whose name contains a filter,
// `lmb_tests --list` to list them.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <exception>
#include <sstream>
#include <string>
#include <vector>

namespace lmbtest {

struct Case {
    const char* name;
    void (*fn)();
    const char* file;
    int line;
};

inline std::vector<Case>& registry() {
    static std::vector<Case> cases;
    return cases;
}

struct Registrar {
    Registrar(const char* name, void (*fn)(), const char* file, int line) { registry().push_back({name, fn, file, line}); }
};

inline int& failures() {
    static int n = 0;
    return n;
}

struct RequireFailed {};

inline void fail(const char* file, int line, const std::string& message) {
    std::printf("    FAILED %s:%d: %s\n", file, line, message.c_str());
    ++failures();
}

template <typename T>
std::string show(const T& v) {
    if constexpr (requires(std::ostream& o) { o << v; }) {
        std::ostringstream s;
        if constexpr (std::is_same_v<T, unsigned char> || std::is_same_v<T, signed char>)
            s << static_cast<int>(v);
        else
            s << v;
        return s.str();
    } else {
        return "<?>";
    }
}

// Runs the registered tests. Arguments: name filters (substring match) or --list.
inline int runAll(int argc, char** argv) {
    std::vector<const char*> filters;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--list") == 0) {
            for (const auto& c : registry())
                std::printf("%s\n", c.name);
            return 0;
        }
        filters.push_back(argv[i]);
    }

    int run = 0;
    int failedTests = 0;
    for (const auto& c : registry()) {
        if (!filters.empty()) {
            bool match = false;
            for (const char* f : filters)
                match = match || std::strstr(c.name, f) != nullptr;
            if (!match)
                continue;
        }
        ++run;
        const int before = failures();
        try {
            c.fn();
        } catch (const RequireFailed&) {
        } catch (const std::exception& e) {
            fail(c.file, c.line, std::string("unexpected exception: ") + e.what());
        } catch (...) {
            fail(c.file, c.line, "unexpected unknown exception");
        }
        const bool ok = failures() == before;
        if (!ok)
            ++failedTests;
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", c.name);
    }

    std::printf("\n%d test(s), %d failed, %d failed check(s)\n", run, failedTests, failures());
    if (run == 0) {
        std::printf("no test matched the filter\n");
        return 1;
    }
    return failedTests == 0 ? 0 : 1;
}

} // namespace lmbtest

#define LMBTEST_CAT2(a, b) a##b
#define LMBTEST_CAT(a, b) LMBTEST_CAT2(a, b)

#define TEST_CASE(name)                                                                                    \
    static void LMBTEST_CAT(lmbtest_fn_, __LINE__)();                                                      \
    static const ::lmbtest::Registrar LMBTEST_CAT(lmbtest_reg_, __LINE__)(name, &LMBTEST_CAT(lmbtest_fn_, __LINE__), \
                                                                          __FILE__, __LINE__);             \
    static void LMBTEST_CAT(lmbtest_fn_, __LINE__)()

#define CHECK(expr)                                                     \
    do {                                                                \
        if (!(expr))                                                    \
            ::lmbtest::fail(__FILE__, __LINE__, "CHECK(" #expr ")");    \
    } while (0)

#define REQUIRE(expr)                                                   \
    do {                                                                \
        if (!(expr)) {                                                  \
            ::lmbtest::fail(__FILE__, __LINE__, "REQUIRE(" #expr ")");  \
            throw ::lmbtest::RequireFailed{};                           \
        }                                                               \
    } while (0)

#define CHECK_EQ(a, b)                                                                                 \
    do {                                                                                               \
        /* copies: a reference could dangle (e.g. box.messages()[0].text) */                       \
        const auto lmbtest_a = (a);                                                                    \
        const auto lmbtest_b = (b);                                                                    \
        if (!(lmbtest_a == lmbtest_b))                                                                 \
            ::lmbtest::fail(__FILE__, __LINE__,                                                        \
                            "CHECK_EQ(" #a ", " #b "): " + ::lmbtest::show(lmbtest_a) + " != " +       \
                                ::lmbtest::show(lmbtest_b));                                           \
    } while (0)

#define CHECK_NEAR(a, b, eps)                                                                          \
    do {                                                                                               \
        const double lmbtest_a = static_cast<double>(a);                                               \
        const double lmbtest_b = static_cast<double>(b);                                               \
        if (!(std::fabs(lmbtest_a - lmbtest_b) <= (eps)))                                              \
            ::lmbtest::fail(__FILE__, __LINE__,                                                        \
                            "CHECK_NEAR(" #a ", " #b "): " + ::lmbtest::show(lmbtest_a) + " vs " +     \
                                ::lmbtest::show(lmbtest_b));                                           \
    } while (0)

#define CHECK_THROWS(expr, ExceptionType)                                                              \
    do {                                                                                               \
        bool lmbtest_thrown = false;                                                                   \
        try {                                                                                          \
            (void)(expr);                                                                              \
        } catch (const ExceptionType&) {                                                               \
            lmbtest_thrown = true;                                                                     \
        }                                                                                              \
        if (!lmbtest_thrown)                                                                           \
            ::lmbtest::fail(__FILE__, __LINE__, "CHECK_THROWS(" #expr ", " #ExceptionType ")");        \
    } while (0)
