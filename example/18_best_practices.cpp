// The examples of docs/best-practices.md: what to put in a log line, and where.

#include <jspdlog/factories.h>

#include <chrono>
#include <exception>
#include <stdexcept>
#include <string>
#include <system_error>

namespace
{

struct request
{
    std::string id;
    std::string method;
    std::string path;
    int user_id;
};

// Stands for the database. The cart of user 13 cannot be read.
int count_items(int user_id)
{
    if (user_id == 13)
    {
        throw std::system_error(std::make_error_code(std::errc::connection_refused), "db1");
    }
    return 3;
}

// Adds what it knows to the exception, and leaves logging to the caller that handles it.
int load_cart(int user_id)
{
    try
    {
        return count_items(user_id);
    }
    catch (...)
    {
        std::throw_with_nested(std::runtime_error("cannot load the cart"));
    }
}

void handle(const jspdlog::json_logger &logger, const request &req)
{
    using namespace std::chrono;
    const auto start = steady_clock::now();
    const auto elapsed = [&] { return duration_cast<milliseconds>(steady_clock::now() - start); };

    const auto log = logger.with({"request_id", req.id});
    jspdlog::fields summary{"method", req.method, "path", req.path, "user_id", req.user_id};
    try
    {
        summary.set("items", load_cart(req.user_id));
        summary.set("status", 200);
        summary.set("duration_ms", elapsed());
        log.info(summary, "request finished");
    }
    catch (...) // whatever was thrown, the request gets its line
    {
        summary.set("status", 500);
        summary.set("duration_ms", elapsed());
        log.error(std::current_exception(), summary, "request failed");
    }
}

} // namespace

int main()
{
    // Facts about the deployment belong to the options, so every line has them.
    jspdlog::json_options options;
    options.static_fields = {"service", "checkout", "version", "2.4.1"};
    auto logger = jspdlog::make_stdout_logger("app", options);
    logger.set_level(jspdlog::level_from_env("APP_LOG_LEVEL").value_or(jspdlog::level::info));

    const int user_id = 42;
    const double amount = 120.5;
    logger.warn("payment of {} failed for user {}", amount, user_id);      // a new message for every payment
    logger.warn({"user_id", user_id, "amount", amount}, "payment failed"); // one message, and two fields

    handle(logger, {"r-1", "GET", "/cart", 42});
    handle(logger, {"r-2", "GET", "/cart", 13});

    const std::string token = "9f8b1c";
    const std::string card = "4242424242424242";
    logger.info({"token", jspdlog::redacted(token), "card", jspdlog::masked(card, 4)}, "card saved");
    return 0;
}
