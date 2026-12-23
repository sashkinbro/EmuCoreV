// This file is part of the mcl project.
// Copyright (c) 2022 merryhime
// SPDX-License-Identifier: MIT

#include "mcl/assert.hpp"

#include <cstdio>
#include <exception>

#include <fmt/format.h>

#if ECV_ORACLE && defined(__ANDROID__)
#include <android/log.h>
#endif

namespace mcl::detail {

[[noreturn]] void assert_terminate_impl(const char* expr_str, fmt::string_view msg, fmt::format_args args)
{
#if ECV_ORACLE && defined(__ANDROID__)
    // lab: an app has no stderr
    __android_log_print(ANDROID_LOG_FATAL, "ECVLAB", "assertion failed: %s: %s", expr_str, fmt::vformat(msg, args).c_str());
#endif
    fmt::print(stderr, "assertion failed: {}\nMessage:", expr_str);
    fmt::vprint(stderr, msg, args);
    std::fflush(stderr);
    std::terminate();
}

}  // namespace mcl::detail
