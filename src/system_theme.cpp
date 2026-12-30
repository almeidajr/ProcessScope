#include "system_theme.h"
#include "window_style.h"
#include <Windows.h>

// These headers do not include what they need.
#include <Uxtheme.h>
#include <vsstyle.h>
#include <vssym32.h>

#include <cmath>
#include <memory>
// Lets WIL read the error codes of C++/WinRT exceptions.
#include <wil/cppwinrt.h> // IWYU pragma: keep
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <winrt/windows.foundation.h>
#include <winrt/windows.ui.viewmanagement.h>

namespace view_management = winrt::Windows::UI::ViewManagement;

static auto text_percent_of(const view_management::UISettings& settings) -> unsigned
{
    constexpr auto percent = 100;
    return static_cast<unsigned>(std::lround(settings.TextScaleFactor() * percent));
}

// The way that Microsoft documents: the text is light when the setting is dark.
static auto is_dark_in(const view_management::UISettings& settings) -> bool
{
    const auto text = settings.GetColorValue(view_management::UIColorType::Foreground);
    constexpr int green_weight = 5;
    constexpr int red_weight = 2;
    constexpr int middle = 8 * 128;
    return (green_weight * text.G) + (red_weight * text.R) + text.B > middle;
}

// The default constructor hides the same call behind a cache, where clang-tidy wrongly expects a null pointer.
static auto open_settings() -> view_management::UISettings
{
    const auto name = winrt::name_of<view_management::UISettings>();
    return winrt::get_activation_factory(name).ActivateInstance<view_management::UISettings>();
}

auto is_screen_reader_flag_set() -> bool
{
    BOOL is_set = FALSE;
    return SystemParametersInfoW(SPI_GETSCREENREADER, 0, &is_set, 0) != FALSE && is_set != FALSE;
}

static auto has_contrast_theme() -> bool
{
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) != FALSE &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

auto has_dark_theme() -> bool
{
    // Windows accepts any name, but gives no color for one that it does not know.
    const wil::unique_htheme header{OpenThemeData(nullptr, L"DarkMode_DarkTheme::Header")};
    COLORREF text = 0;
    // Failures are negative.
    return header && GetThemeColor(header.get(), HP_HEADERITEM, HIS_NORMAL, TMT_TEXTCOLOR, &text) >= 0;
}

void set_control_theme(HWND control, color_mode mode)
{
    using enum color_mode;
    // The default theme ignores the text color of a selected row, but the others color the row under the pointer.
    const auto* const theme = mode == dark ? L"DarkMode_Explorer" : L"Explorer";
    THROW_IF_FAILED(SetWindowTheme(control, mode == contrast ? nullptr : theme, nullptr));
}

void set_bar_theme(HWND bar, bool is_dark)
{
    THROW_IF_FAILED(SetWindowTheme(bar, is_dark ? L"DarkMode_DarkTheme" : nullptr, nullptr));
}

// Null if Windows does not have it.
template <typename function> static auto find_unnamed_function(WORD number) -> function*
{
    auto* const found = GetProcAddress(GetModuleHandleW(L"uxtheme.dll"), MAKEINTRESOURCEA(number));
    // Windows gives every function the same type, and only this cast can restore the real one.
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
    return reinterpret_cast<function*>(found);
}

void set_menu_theme(bool is_dark)
{
    // Other programs call them SetPreferredAppMode and FlushMenuThemes.
    constexpr WORD set_mode_number = 135;
    constexpr WORD update_menus_number = 136;
    auto* const set_mode = find_unnamed_function<int WINAPI(int)>(set_mode_number);
    auto* const update_menus = find_unnamed_function<void WINAPI()>(update_menus_number);
    if (set_mode != nullptr && update_menus != nullptr)
    {
        constexpr int default_mode = 0;
        constexpr int always_dark = 2;
        set_mode(is_dark ? always_dark : default_mode);
        update_menus();
    }
}

class system_theme::listener
{
  public:
    explicit listener(HWND window)
    {
        // Runs on a thread of Windows, and can still be running after the window has closed.
        const auto report_text_size = [window](const view_management::UISettings& changed,
                                               const winrt::Windows::Foundation::IInspectable& /*arguments*/) {
            PostMessageW(window, text_size_changed, text_percent_of(changed), 0);
        };
        text_size = values.TextScaleFactorChanged(winrt::auto_revoke, report_text_size);
        const auto report_colors = [window](const view_management::UISettings& /*changed*/,
                                            const winrt::Windows::Foundation::IInspectable& /*arguments*/) {
            PostMessageW(window, colors_outdated, 0, 0);
        };
        colors = values.ColorValuesChanged(winrt::auto_revoke, report_colors);
    }

    [[nodiscard]] auto text_percent() const -> unsigned
    {
        return text_percent_of(values);
    }

    [[nodiscard]] auto mode() const -> color_mode
    {
        using enum color_mode;
        if (has_contrast_theme())
        {
            return contrast;
        }
        return is_dark_in(values) ? dark : light;
    }

  private:
    view_management::UISettings values = open_settings();
    view_management::UISettings::TextScaleFactorChanged_revoker text_size;
    view_management::UISettings::ColorValuesChanged_revoker colors;
};

system_theme::system_theme(HWND window) : settings{std::make_unique<listener>(window)} {}

system_theme::~system_theme() = default;

auto system_theme::text_percent() const -> unsigned
{
    return settings->text_percent();
}

auto system_theme::mode() const -> color_mode
{
    return settings->mode();
}
