#pragma once

#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace testfw {

struct TestCase {
    const char* name;
    void (*function)();
};

struct AbortTest {};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

struct Registrar {
    Registrar(const char* name, void (*function)()) {
        registry().push_back(TestCase{name, function});
    }
};

inline int& failure_count() {
    static int count = 0;
    return count;
}

inline int& check_count() {
    static int count = 0;
    return count;
}

inline std::vector<std::string>& failure_messages() {
    static std::vector<std::string> messages;
    return messages;
}

template <typename T>
std::string to_text(const T& value) {
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    if constexpr (std::is_same_v<U, bool>) {
        return value ? "true" : "false";
    } else if constexpr (std::is_integral_v<U>) {
        if constexpr (std::is_signed_v<U>) {
            return std::to_string(static_cast<long long>(value));
        } else {
            return std::to_string(static_cast<unsigned long long>(value));
        }
    } else {
        std::ostringstream stream;
        stream << value;
        return stream.str();
    }
}

inline void fail(const std::string& message) {
    ++failure_count();
    failure_messages().push_back(message);
}

inline void check_impl(bool ok, const char* expression, const char* file, int line) {
    ++check_count();
    if (!ok) {
        fail(std::string(file) + ":" + std::to_string(line) + ": CHECK failed: " + expression);
    }
}

template <typename A, typename B>
bool equal_values(const A& actual, const B& expected) {
    if constexpr (std::is_integral_v<A> && std::is_integral_v<B>) {
        if constexpr (std::is_signed_v<A> == std::is_signed_v<B>) {
            return actual == expected;
        } else {
            return std::cmp_equal(actual, expected);
        }
    } else {
        return actual == expected;
    }
}

template <typename A, typename B>
void check_eq_impl(const A& actual, const B& expected, const char* expression, const char* file, int line) {
    ++check_count();
    if (!equal_values(actual, expected)) {
        fail(std::string(file) + ":" + std::to_string(line) + ": CHECK_EQ failed: " + expression +
             " (actual " + to_text(actual) + ", expected " + to_text(expected) + ")");
    }
}

template <typename A, typename B>
void check_ne_impl(const A& actual, const B& other, const char* expression, const char* file, int line) {
    ++check_count();
    if (equal_values(actual, other)) {
        fail(std::string(file) + ":" + std::to_string(line) + ": CHECK_NE failed: " + expression +
             " (both " + to_text(actual) + ")");
    }
}

inline int run_all(const char* suite_name) {
    int passed = 0;
    int failed = 0;
    std::cout << "== " << suite_name << " ==\n";
    for (const TestCase& test : registry()) {
        failure_count() = 0;
        check_count() = 0;
        failure_messages().clear();
        try {
            test.function();
        } catch (const AbortTest&) {
            // REQUIRE already recorded the failure.
        } catch (const std::exception& e) {
            fail(std::string("unexpected std::exception: ") + e.what());
        } catch (...) {
            fail("unexpected unknown exception");
        }

        if (failure_count() == 0) {
            ++passed;
            std::cout << "[PASS] " << test.name << " (" << check_count() << " checks)\n";
        } else {
            ++failed;
            std::cout << "[FAIL] " << test.name << " (" << failure_count() << " failed / "
                      << check_count() << " checks)\n";
            for (const std::string& message : failure_messages()) {
                std::cout << "       " << message << "\n";
            }
        }
    }
    std::cout << "----------------------------------------\n";
    std::cout << "Tests: " << (passed + failed) << ", passed: " << passed << ", failed: " << failed << "\n";
    std::cout << (failed == 0 ? "RESULT: ALL TESTS PASSED" : "RESULT: FAILURES") << "\n";
    return failed == 0 ? 0 : 1;
}

} // namespace testfw

#define TEST(name)                                                         \
    static void test_##name();                                             \
    static ::testfw::Registrar registrar_##name(#name, &test_##name);      \
    static void test_##name()

#define CHECK(expression) \
    ::testfw::check_impl(static_cast<bool>(expression), #expression, __FILE__, __LINE__)

#define CHECK_EQ(actual, expected)                                                       \
    do {                                                                                 \
        const auto& testfw_actual = (actual);                                            \
        const auto& testfw_expected = (expected);                                        \
        ::testfw::check_eq_impl(testfw_actual, testfw_expected,                          \
                                #actual " == " #expected, __FILE__, __LINE__);           \
    } while (false)

#define CHECK_NE(actual, other)                                                          \
    do {                                                                                 \
        const auto& testfw_actual = (actual);                                            \
        const auto& testfw_other = (other);                                              \
        ::testfw::check_ne_impl(testfw_actual, testfw_other,                             \
                                #actual " != " #other, __FILE__, __LINE__);              \
    } while (false)

#define REQUIRE(expression)                                                              \
    do {                                                                                 \
        if (!static_cast<bool>(expression)) {                                            \
            ::testfw::fail(std::string(__FILE__) + ":" + std::to_string(__LINE__) +      \
                           ": REQUIRE failed: " + #expression);                          \
            throw ::testfw::AbortTest{};                                                 \
        }                                                                                \
        ++::testfw::check_count();                                                       \
    } while (false)
