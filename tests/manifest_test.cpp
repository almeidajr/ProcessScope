#include <gtest/gtest.h>

// VersionHelpers.h does not include what it needs.
#include <windows.h>

#include <VersionHelpers.h>
#include <filesystem>
#include <print>
#include <string>
#include <wil/registry.h>
#include <wil/resource.h>
#include <wil/win32_helpers.h>

// The window's controls and texts depend on these entries, so the tests must run with them too.
TEST(manifest, activates_every_entry)
{
    const wil::unique_hmodule controls{LoadLibraryW(L"comctl32.dll")};
    ASSERT_TRUE(controls);
    const std::filesystem::path controls_path{std::wstring{wil::GetModuleFileNameW(controls.get()).get()}};
    const auto system_code_page =
        wil::reg::get_value_string(HKEY_LOCAL_MACHINE, LR"(SYSTEM\CurrentControlSet\Control\Nls\CodePage)", L"ACP");
    std::println("common controls: {}\nsystem code page: {}", controls_path.string(),
                 std::stoi(system_code_page, nullptr, 0));

    // Without the entry, Windows loads version 5.82.
    EXPECT_TRUE(controls_path.string().contains("common-controls_6595b64144ccf1df_6.0"));
    // Windows reports an older version to programs without the entry.
    EXPECT_TRUE(IsWindows10OrGreater());
    EXPECT_TRUE(
        AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2));
    EXPECT_EQ(GetACP(), CP_UTF8);
}
