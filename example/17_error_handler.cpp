// Logging errors: jspdlog::error_handler reports them as JSON lines on standard error and counts them.

#include <jspdlog/error_handler.h>
#include <jspdlog/factories.h>
#include <jspdlog/jspdlog.h>

#include <spdlog/sinks/base_sink.h>

#include <memory>
#include <mutex>
#include <stdexcept>

namespace
{
// A sink that fails on every line, standing in for a full disk.
class full_disk_sink final : public spdlog::sinks::base_sink<std::mutex>
{
protected:
    void sink_it_(const spdlog::details::log_msg & /*msg*/) override { throw std::runtime_error("disk full"); }
    void flush_() override {}
};
} // namespace

int main()
{
    // One handler for both loggers below, so it keeps one total. Its reports carry the name given here.
    const jspdlog::error_handler errors("app");

    // A factory takes it in factory_options. To silence reports instead:
    // factory.error_handler = [](const std::string &) {};
    jspdlog::factory_options factory;
    factory.error_handler = errors;
    const auto console = jspdlog::make_stdout_logger("app", {}, factory);

    // Any other logger takes it through its spdlog::logger.
    const jspdlog::json_logger disk("app", std::make_shared<full_disk_sink>());
    disk.spdlog_logger()->set_error_handler(errors);

    // The sink fails: the call returns, and the report goes to standard error.
    disk.info({"order", 17}, "saved");

    console.info({"errors", errors.error_count()}, "logging errors so far");
}
