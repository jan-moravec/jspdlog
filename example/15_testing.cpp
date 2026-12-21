// jspdlog/testing.h: check what your own code logs, with a logger that keeps its lines in memory. A real test would
// use your test framework in place of the comparison in main.

#include <jspdlog/testing.h>

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace
{

// The code under test takes its logger from the caller.
void checkout(const jspdlog::json_logger &logger, int order_id)
{
    logger.info({"order_id", order_id}, "checked out");
}

} // namespace

int main()
{
    const auto [logger, sink] = jspdlog::testing::make_capture_logger();
    checkout(logger, 42);

    const std::string expected = R"({"logger":"test","level":"info","order_id":42,"message":"checked out"})";
    // The line the test saw, printed so that you see it too.
    std::puts(sink->last().c_str());
    if (sink->last() != expected)
    {
        return 1;
    }

    // Single values, without a JSON library. They are raw JSON text, so a string keeps its quotes.
    const auto order_id = jspdlog::testing::value_of(sink->last(), "order_id");
    const std::vector<std::string> keys = jspdlog::testing::keys_of(sink->last());
    const bool unique_keys = jspdlog::testing::duplicate_keys(sink->last()).empty();
    const bool found = sink->lines_with("checked out").size() == 1;
    const std::string summary = "order_id=" + order_id.value_or("") + " keys=" + std::to_string(keys.size()) +
                                " unique=" + std::to_string(unique_keys) + " found=" + std::to_string(found);
    std::cerr << summary << '\n'; // standard error, because standard output holds only JSON lines
    return order_id == "42" && unique_keys && found ? 0 : 1;
}
