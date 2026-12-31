// The shared library of the cross-module test. It has its own copy of jspdlog, and so a payload token of its own.

#include "library.h"

#include <jspdlog/error_handler.h>

#include <utility>

namespace modules_test
{

void lib_log_with_clone(const jspdlog::json_logger &app)
{
    app.clone("storage").info({"rows", 3}, "done");
}

void lib_log_with_wrap(std::shared_ptr<spdlog::logger> logger)
{
    jspdlog::json_logger::wrap(std::move(logger), jspdlog::keep_formatters).info({"rows", 3}, "done");
}

void lib_report_to(spdlog::sink_ptr sink)
{
    jspdlog::error_report_options options;
    options.sink = std::move(sink);
    jspdlog::error_handler("storage", std::move(options))("disk full");
}

} // namespace modules_test
