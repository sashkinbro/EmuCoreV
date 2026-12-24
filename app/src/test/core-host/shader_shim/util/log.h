// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
#pragma once
// Host-test stub of util/log.h for the program parser: logging is dropped, names are still put together with fmt.
#include <cassert>
#include <cstdint>
#include <fmt/format.h>
#define LOG_CRITICAL(...) ((void)0)
#define LOG_ERROR(...) ((void)0)
#define LOG_WARN(...) ((void)0)
#define LOG_INFO(...) ((void)0)
#define LOG_DEBUG(...) ((void)0)
