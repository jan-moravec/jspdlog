// Exceptions in a translation unit built without run-time type information (-fno-rtti, /GR-). The dynamic type of an
// exception cannot be named then, so the type is std::exception and nested causes are not inspected, but the message
// and the call forms work. It has its own main, because Catch2 is built with RTTI.

#include <jspdlog/jspdlog.h>

#include "test_support.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>

#if JSPDLOG_DETAIL_HAS_RTTI
#error "this unit must be built without RTTI"
#endif

namespace
{

int failures = 0; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables): counted by check

void check(const std::string &actual, const std::string &expected, const char *what)
{
    if (actual != expected)
    {
        ++failures;
        std::cerr << "FAILED: " << what << "\n  actual:   " << actual << "\n  expected: " << expected << '\n';
    }
}

class test_category final : public std::error_category
{
public:
    [[nodiscard]] const char *name() const noexcept override { return "test"; }
    [[nodiscard]] std::string message(int code) const override { return "failure " + std::to_string(code); }
};

} // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): an exception that escapes fails the test, as it should
int main()
{
    const test_support::fixture f;
    const std::runtime_error ex("boom");
    const std::string start = R"({"logger":"t","level":"error",)";
    const std::string error = R"("error":{"type":"std::exception","message":"boom"})";

    f.logger.error(ex);
    check(f.last(), start + error + "}", "no message");
    f.logger.error(ex, {"k", 1}, "connect {}", "failed");
    check(f.last(), start + R"("k":1,)" + error + R"(,"message":"connect failed"})", "fields and a format string");
    f.logger.info({"e", ex});
    check(f.last(), R"({"logger":"t","level":"info","e":{"type":"std::exception","message":"boom"}})", "value form");

    // The nesting of an exception is not inspected without RTTI.
    try
    {
        try
        {
            throw std::runtime_error("inner");
        }
        catch (...)
        {
            std::throw_with_nested(std::logic_error("outer"));
        }
    }
    catch (const std::exception &nested)
    {
        f.logger.error(nested);
        check(
            f.last(), R"({"logger":"t","level":"error","error":{"type":"std::exception","message":"outer"}})", "nested"
        );
    }

    // A std::error_code is an argument, so its code and category need no RTTI. A std::system_error is found only
    // through RTTI, so it has none here.
    const test_category category;
    const std::error_code ec(5, category);
    f.logger.error(ec, "failed");
    check(
        f.last(),
        start + R"("error":{"type":"std::error_code","message":"failure 5","code":5,"category":"test"},)"
                R"("message":"failed"})",
        "error code"
    );
    const std::system_error system(ec, "context");
    f.logger.error(system);
    check(
        f.last(),
        start + R"("error":{"type":"std::exception","message":")" + system.what() + R"("}})",
        "system_error without code"
    );

    if (failures == 0)
    {
        std::cout << "ok\n";
    }
    return failures == 0 ? 0 : 1;
}
