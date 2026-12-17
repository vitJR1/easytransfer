#pragma once
// A tiny test framework: TEST(name) { CHECK(...); } registers itself; test_main runs all.
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace check {

struct TestCase {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& Registry() {
    static std::vector<TestCase> r;
    return r;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { Registry().push_back({name, std::move(fn)}); }
};

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

inline void Fail(const char* file, int line, const std::string& what) {
    std::ostringstream s;
    s << file << ":" << line << ": " << what;
    throw Failure(s.str());
}

}  // namespace check

#define TEST_CAT2(a, b) a##b
#define TEST_CAT(a, b) TEST_CAT2(a, b)
#define TEST(name)                                                                   \
    static void TEST_CAT(test_fn_, name)();                                          \
    static check::Registrar TEST_CAT(test_reg_, name)(#name, TEST_CAT(test_fn_, name)); \
    static void TEST_CAT(test_fn_, name)()

#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) check::Fail(__FILE__, __LINE__, "CHECK(" #cond ")"); \
    } while (0)

#define CHECK_MSG(cond, msg)                                                                            \
    do {                                                                                                \
        if (!(cond)) check::Fail(__FILE__, __LINE__, std::string("CHECK(" #cond ") ") + std::string(msg)); \
    } while (0)

#define CHECK_EQ(a, b)                                                                    \
    do {                                                                                  \
        const auto& va_ = (a);                                                            \
        const auto& vb_ = (b);                                                            \
        if (!(va_ == vb_)) {                                                              \
            std::ostringstream s_;                                                        \
            s_ << "CHECK_EQ(" #a ", " #b "): " << va_ << " != " << vb_;                   \
            check::Fail(__FILE__, __LINE__, s_.str());                                    \
        }                                                                                 \
    } while (0)

#define CHECK_THROWS(expr)                                                     \
    do {                                                                       \
        bool thrown_ = false;                                                  \
        try {                                                                  \
            (void)(expr);                                                      \
        } catch (const std::exception&) {                                      \
            thrown_ = true;                                                    \
        }                                                                      \
        if (!thrown_) check::Fail(__FILE__, __LINE__, "no exception: " #expr); \
    } while (0)
