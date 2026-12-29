#pragma once
#include <gtest/gtest.h>

#include <corecrt_io.h>
#include <cstdio>
#include <wil/resource.h>

using unique_descriptor =
    wil::unique_any<int, decltype(&_close), &_close, wil::details::pointer_access_all, int, int, -1, int>;

inline void with_stdout(int destination, const auto& action)
{
    // The CRT always gives stdout this descriptor.
    constexpr int out = 1;
    ASSERT_EQ(std::fflush(stdout), 0);
    const unique_descriptor saved{_dup(out)};
    ASSERT_TRUE(saved);
    ASSERT_EQ(_dup2(destination, out), 0);
    const auto restore = wil::scope_exit([&saved] { EXPECT_EQ(_dup2(saved.get(), out), 0); });
    action();
}
