/**
 * @file
 * @brief Level macros for json_logger that do not evaluate the arguments of a call when its level is off.
 *
 * JSPDLOG_TRACE to JSPDLOG_CRITICAL and JSPDLOG_LOG take the same arguments as the member functions of json_logger.
 * When the level is off, they evaluate only the logger and the level. JSPDLOG_ACTIVE_LEVEL removes the macros below a
 * level at compile time. The core header jspdlog/jspdlog.h does not need these macros.
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#ifndef JSPDLOG_ACTIVE_LEVEL
/**
 * @brief The lowest level that the JSPDLOG_* macros keep, as one of the SPDLOG_LEVEL_* values from trace (0) to off
 * (6).
 *
 * A macro below this level is removed at compile time. The compiler still checks its arguments, but they never run, and
 * an optimizing compiler emits no code for it. Define it before including jspdlog/macros.h, or on the command line, for
 * example for release builds. It is independent of SPDLOG_ACTIVE_LEVEL, which jspdlog does not read. Only the macros
 * read it, so translation units with different values can be linked together without breaking the one definition rule.
 */
#define JSPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE
#endif

// Unique local names, so that a macro inside a lazy value of another macro does not shadow the locals of the outer
// macro.
// __COUNTER__ gives each macro its own names, even when both are on one line, where GCC's -Wshadow would report shared
// names. Clang versions that have -Wc2y-extensions report __COUNTER__ under -Wpedantic. A pragma in the macro cannot
// silence this for a nested macro, because its __COUNTER__ is expanded with the arguments of the outer macro. So these
// versions use __LINE__. Clang reports the shadowing of a local that the lambda does not capture only under
// -Wshadow-uncaptured-local, which -Wshadow does not include.
#if defined(__clang__) && defined(__has_warning)
#if __has_warning("-Wc2y-extensions")
#define JSPDLOG_DETAIL_UNIQUE __LINE__
#endif
#endif
#ifndef JSPDLOG_DETAIL_UNIQUE
#define JSPDLOG_DETAIL_UNIQUE __COUNTER__
#endif
#define JSPDLOG_DETAIL_CAT2(a, b) a##b
#define JSPDLOG_DETAIL_CAT(a, b) JSPDLOG_DETAIL_CAT2(a, b)

// MSVC reports a condition that is constant once the level is known (C4127), which is the purpose of these macros. It
// also reports the code behind that condition as unreachable (C4702).
#ifdef _MSC_VER
#define JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION __pragma(warning(push)) __pragma(warning(disable : 4127 4702))
#define JSPDLOG_DETAIL_END_CONSTANT_CONDITION __pragma(warning(pop))
#else
#define JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION
#define JSPDLOG_DETAIL_END_CONSTANT_CONDITION
#endif

// This is a macro, not a function. A function whose body depends on JSPDLOG_ACTIVE_LEVEL would differ between
// translation units compiled with different values, which breaks the one definition rule.
#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_TRACE
#define JSPDLOG_DETAIL_ENABLED(lvl) true
#else
#define JSPDLOG_DETAIL_ENABLED(lvl) (static_cast<int>(lvl) >= JSPDLOG_ACTIVE_LEVEL)
#endif

// The logger and the level are evaluated once. Nothing else in the call runs, unless the level is on or the spdlog v1
// backtrace stores the call. The pointer is set and used in one expression, so the temporaries in the logger argument,
// such as a holder that owns the logger, live until the call returns. Nothing is copied, and an rvalue logger is not
// moved from. The conditional operator pairs the call with void(), so every log overload must stay const and return
// void. decltype reads the logger argument without running it, and before C++20 a lambda cannot appear there, so a
// logger argument that contains a lambda does not compile in C++17.
#define JSPDLOG_DETAIL_LOG(id, logger, lvl, ...)                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION const ::jspdlog::level JSPDLOG_DETAIL_CAT(jspdlog_level_, id) = (lvl); \
        decltype(::jspdlog::detail::logger_access::pointer((logger))) JSPDLOG_DETAIL_CAT(jspdlog_logger_, id) =        \
            nullptr;                                                                                                   \
        (JSPDLOG_DETAIL_CAT(jspdlog_logger_, id) = ::jspdlog::detail::logger_access::pointer((logger)),                \
         JSPDLOG_DETAIL_ENABLED(JSPDLOG_DETAIL_CAT(jspdlog_level_, id)) &&                                             \
             ::jspdlog::detail::logger_access::processes(                                                              \
                 *JSPDLOG_DETAIL_CAT(jspdlog_logger_, id), JSPDLOG_DETAIL_CAT(jspdlog_level_, id)                      \
             ))                                                                                                        \
            ? JSPDLOG_DETAIL_CAT(jspdlog_logger_, id)->log(JSPDLOG_DETAIL_CAT(jspdlog_level_, id), __VA_ARGS__)        \
            : void();                                                                                                  \
        JSPDLOG_DETAIL_END_CONSTANT_CONDITION                                                                          \
    } while (false)

// For a level below JSPDLOG_ACTIVE_LEVEL. The call is type-checked and its arguments count as used, but it never runs.
// It is if (false) and not an empty statement, so that a variable used only for logging does not become unused.
#define JSPDLOG_DETAIL_REMOVED(logger, lvl, ...)                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION                                                                        \
        if (false)                                                                                                     \
        {                                                                                                              \
            ::jspdlog::detail::logger_access::pointer((logger))->log(lvl, __VA_ARGS__);                                \
        }                                                                                                              \
        JSPDLOG_DETAIL_END_CONSTANT_CONDITION                                                                          \
    } while (false)

/**
 * @brief Logs through a json_logger at a level that can be a variable, and evaluates nothing else when the level is
 * off.
 *
 * The logger is a json_logger, or what json_logger::at returns. The arguments after the level are the same as for
 * json_logger::log, such as a format string with its arguments, a plain string, or a braced list of fields with or
 * without a message. None of them is evaluated when the level is below JSPDLOG_ACTIVE_LEVEL or below the logger's
 * level. The exception is spdlog v1 with backtrace enabled, which stores calls below the logger's level, so their
 * arguments are evaluated. Use the macro when arguments are costly to build.
 *
 * The logger and the level are evaluated once, and the macro is a single statement. The recorded source line is the
 * line of the macro, or the call site given to at.
 *
 * @code
 * JSPDLOG_LOG(logger, level, {"plan", explain(q)}, "planned {}", describe(q));
 * JSPDLOG_INFO(logger.at(where), "called from there");
 * @endcode
 */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_LOG(logger, lvl, ...) JSPDLOG_DETAIL_LOG(JSPDLOG_DETAIL_UNIQUE, logger, lvl, __VA_ARGS__)

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_TRACE
/** @brief Like JSPDLOG_LOG at the trace level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above trace. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_TRACE(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::trace, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_TRACE(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::trace, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_DEBUG
/** @brief Like JSPDLOG_LOG at the debug level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above debug. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_DEBUG(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::debug, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_DEBUG(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::debug, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_INFO
/** @brief Like JSPDLOG_LOG at the info level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above info. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_INFO(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::info, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_INFO(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::info, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_WARN
/** @brief Like JSPDLOG_LOG at the warn level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above warn. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_WARN(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::warn, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_WARN(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::warn, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_ERROR
/** @brief Like JSPDLOG_LOG at the error level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above error. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_ERROR(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::err, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_ERROR(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::err, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_CRITICAL
/**
 * @brief Like JSPDLOG_LOG at the critical level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above
 * critical.
 */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_CRITICAL(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::critical, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_CRITICAL(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::critical, __VA_ARGS__)
#endif
