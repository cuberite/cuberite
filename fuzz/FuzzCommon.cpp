// FuzzCommon.cpp
//
// Shared silent logging stubs and helper utilities for libFuzzer targets.

#include "Globals.h"

#include <cstdlib>


namespace Logger
{

void LogFormat(std::string_view, eLogLevel, fmt::format_args)
{
}

void LogPrintf(std::string_view, eLogLevel, fmt::printf_args)
{
}

void LogSimple(std::string_view, eLogLevel)
{
}

}  // namespace Logger
