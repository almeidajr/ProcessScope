#include "system_theme.h"
#include <Windows.h>
#include <cmath>
#include <memory>
// Lets WIL read the error codes of C++/WinRT exceptions.
#include <wil/cppwinrt.h> // IWYU pragma: keep
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.ViewManagement.h>

namespace view_management = winrt::Windows::UI::ViewManagement;

static auto text_percent_of(const view_management::UISettings& settings) -> unsigned
{
    constexpr auto percent = 100;
    return static_cast<unsigned>(std::lround(settings.TextScaleFactor() * percent));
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

class system_theme::listener
{
  public:
    explicit listener(HWND window)
    {
        // Runs on a thread of Windows, and can still be running after the window has closed.
        const auto report = [window](const view_management::UISettings& changed,
                                     const winrt::Windows::Foundation::IInspectable& /*arguments*/) {
            PostMessageW(window, text_size_changed, text_percent_of(changed), 0);
        };
        text_size = values.TextScaleFactorChanged(winrt::auto_revoke, report);
    }

    [[nodiscard]] auto text_percent() const -> unsigned
    {
        return text_percent_of(values);
    }

  private:
    view_management::UISettings values = open_settings();
    view_management::UISettings::TextScaleFactorChanged_revoker text_size;
};

system_theme::system_theme(HWND window) : settings{std::make_unique<listener>(window)} {}

system_theme::~system_theme() = default;

auto system_theme::text_percent() const -> unsigned
{
    return settings->text_percent();
}
