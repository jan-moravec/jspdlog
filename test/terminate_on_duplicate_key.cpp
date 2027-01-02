// Runs terminate_on_duplicate_key: CTest compares what it prints. The terminate handler ends the program normally,
// because CTest counts an abort as a failure whatever the output is. It uses std::exit, which also writes the coverage
// profile; std::_Exit would not.

#include <jspdlog/testing.h>

#include <cstdlib>
#include <exception>

// NOLINTNEXTLINE(bugprone-exception-escape): an exception that escapes fails the test, as it should
int main()
{
    // NOLINTNEXTLINE(concurrency-mt-unsafe): the program has one thread
    std::set_terminate([] { std::exit(EXIT_SUCCESS); });
    const auto [logger, sink] = jspdlog::testing::make_capture_logger("orders");
    logger.at(jspdlog::call_site::of("shop.cpp", 7, "pay")).info({"id", 1, "id", 2}, "paid");
    return EXIT_FAILURE;
}
