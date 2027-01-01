// The short examples of the README. scripts/check-docs.py checks that the README shows them as they are here.

#include <jspdlog/factories.h>
#include <jspdlog/presets.h>

#include <exception>
#include <stdexcept>
#include <string>

namespace
{

struct request
{
    std::string id;
    int user;
    int cart_id;
};

// Stands for a database that cannot be reached.
struct database
{
    void connect() const { throw std::runtime_error(host + " refused the connection"); }
    std::string host;
};

void load_cart(const jspdlog::json_logger &log, int cart_id)
{
    log.info({"cart_id", cart_id}, "cart loaded");
}

void handle(const jspdlog::json_logger &logger, const request &req)
{
    const auto log = logger.with({"request_id", req.id, "user_id", req.user});
    log.info("request started");
    load_cart(log, req.cart_id); // its lines carry request_id and user_id too
}

void connect(const jspdlog::json_logger &logger, const database &db)
{
    try
    {
        db.connect();
    }
    catch (const std::exception &ex)
    {
        logger.error(ex, {"host", db.host}, "connect failed");
    }
    // {...,"level":"error","host":"db1",
    //  "error":{"type":"std::runtime_error","message":"db1 refused the connection"},"message":"connect failed"}
}

void log_as_ecs()
{
    auto options = jspdlog::presets::ecs();
    options.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
    const auto logger = jspdlog::make_stdout_logger("app", options);
    logger.info("ready");
    // {"@timestamp":"...","log.logger":"app","log.level":"info",...,"service.name":"checkout","message":"ready"}
}

} // namespace

int main()
{
    const auto logger = jspdlog::make_stdout_logger("app");

    logger.info({"user_id", 42}, "hello {}", "world");

    logger.info({"user_id", 42, "admin", false, "ratio", 0.25}, "login");
    // {...,"user_id":42,"admin":false,"ratio":0.25,"message":"login"}

    handle(logger, {"r-17", 42, 5});
    connect(logger, {"db1"});
    log_as_ecs();
    return 0;
}
