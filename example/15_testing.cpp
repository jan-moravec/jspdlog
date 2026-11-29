// jspdlog/testing.h: check what your own code logs, with a logger that keeps its lines in memory. A real test would
// use your test framework in place of the comparison in main.

#include <jspdlog/testing.h>

#include <cstdio>
#include <string>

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
    return sink->last() == expected ? 0 : 1;
}
