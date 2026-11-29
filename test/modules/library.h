// What the shared library of the cross-module test exports. Each function logs with the library's copy of jspdlog.

#pragma once

#include <jspdlog/jspdlog.h>

#include <memory>

#ifdef _WIN32
#ifdef JSPDLOG_TEST_BUILDING_MODULE
#define JSPDLOG_TEST_MODULE_API __declspec(dllexport)
#else
#define JSPDLOG_TEST_MODULE_API __declspec(dllimport)
#endif
#else
#define JSPDLOG_TEST_MODULE_API __attribute__((visibility("default")))
#endif

namespace modules_test
{

// Follows the rule: logs through a clone of the program's logger, named storage.
JSPDLOG_TEST_MODULE_API void lib_log_with_clone(const jspdlog::json_logger &app);

// Breaks the rule: attaches a logger of the library to a sink of the program.
JSPDLOG_TEST_MODULE_API void lib_log_with_attach(std::shared_ptr<spdlog::logger> logger);

// Breaks the rule: makes an error handler for a sink of the program and calls it.
JSPDLOG_TEST_MODULE_API void lib_report_to(spdlog::sink_ptr sink);

} // namespace modules_test
