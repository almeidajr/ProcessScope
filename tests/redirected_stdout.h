#pragma once
#include <gtest/gtest.h>

#include <corecrt_io.h>
#include <cstdio>
#include <functional>
#include <stdio.h> // NOLINT(hicpp-deprecated-headers,modernize-deprecated-headers): declares the CRT extension _fileno.
#include <wil/resource.h>

using unique_descriptor =
    wil::unique_any<int, decltype(&_close), &_close, wil::details::pointer_access_all, int, int, -1, int>;

// Runs an action while stdout writes to the given descriptor.
inline void with_stdout(int destination, const std::function<void()>& action)
{
    const int out = _fileno(stdout);
    ASSERT_EQ(std::fflush(stdout), 0);
    const unique_descriptor saved{_dup(out)};
    ASSERT_TRUE(saved);
    ASSERT_EQ(_dup2(destination, out), 0);
    const auto restore = wil::scope_exit([&] -> void { EXPECT_EQ(_dup2(saved.get(), out), 0); });
    action();
}
