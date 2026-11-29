// A program that owns a sink and a shared library with a payload token of its own: see CMakeLists.txt. The program's
// JSPDLOG_ASSERT records instead of aborting, so the reports of its formatter can be checked. It is not a Catch2 test,
// whose own inline code would be one more thing the two modules have.

#include <iostream>
#include <string>
#include <vector>

namespace
{

std::vector<std::string> &failures()
{
    static std::vector<std::string> list;
    return list;
}

} // namespace

#define JSPDLOG_ASSERT(cond, msg)                                                                                      \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            failures().emplace_back(msg);                                                                              \
        }                                                                                                              \
    } while (false)

#include <jspdlog/testing.h>

#include "library.h"

#ifdef JSPDLOG_TEST_NLOHMANN
#include <nlohmann/json.hpp>
#endif

namespace
{

int errors = 0; // NOLINT(cppcoreguidelines-avoid-non-const-global-variables): counted by check

void check(bool condition, const char *what, const std::string &line)
{
    if (!condition)
    {
        ++errors;
        std::cerr << "modules: " << what << "\n  line: " << line << '\n';
    }
}

// Whether the line is one object whose message holds the payload, escaped, with the given text of the payload in it.
void check_escaped(const std::string &line, const std::string &head, const std::string &part)
{
    const std::string start = head + R"("message":"jspdlog:)";
    check(line.compare(0, start.size(), start) == 0, "the payload is not the message", line);
    check(line.find(part) != std::string::npos, "the fields are not inside the message", line);
#ifdef JSPDLOG_TEST_NLOHMANN
    const auto parsed = nlohmann::json::parse(line, nullptr, false);
    check(parsed.is_object() && !parsed.contains("rows"), "the line is not valid JSON without rows", line);
#endif
}

bool is_mismatch_report()
{
    const std::string start = "jspdlog: a payload with another module's token";
    return failures().size() == 1 && failures().front().compare(0, start.size(), start) == 0;
}

} // namespace

// NOLINTNEXTLINE(bugprone-exception-escape): an exception that escapes fails the test, as it should
int main()
{
    const auto capture = jspdlog::testing::make_capture_logger("app");

    // The library follows the rule: its line has its name and its field.
    modules_test::lib_log_with_clone(capture.logger);
    check(
        capture.sink->last() == R"({"logger":"storage","level":"info","rows":3,"message":"done"})",
        "the cloned logger did not write its field",
        capture.sink->last()
    );
    check(failures().empty(), "the cloned logger was reported", capture.sink->last());

    // The library attaches a logger to the program's sink: the program's formatter does not know its token.
    modules_test::lib_log_with_attach(std::make_shared<spdlog::logger>("storage", capture.sink));
    check_escaped(capture.sink->last(), R"({"logger":"storage","level":"info",)", R"(,\"rows\":3)");
    check(is_mismatch_report(), "the attached logger was not reported", capture.sink->last());
    failures().clear();

    // The library makes an error handler that reports to the program's sink.
    modules_test::lib_report_to(capture.sink);
    check_escaped(capture.sink->last(), R"({"logger":"storage","level":"error",)", R"(\"disk full\")");
    check(is_mismatch_report(), "the error handler was not reported", capture.sink->last());

    if (errors == 0)
    {
        std::cout << "modules: ok\n";
    }
    return errors == 0 ? 0 : 1;
}
