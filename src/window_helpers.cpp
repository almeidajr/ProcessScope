#include "window_helpers.h"
#include "window_style.h"

// CommCtrl.h does not include what it needs.
#include <Windows.h>
// UIAutomationCore.h does not include it either.
#include <Unknwnbase.h>

#include <CommCtrl.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <oaidl.h>
#include <oleauto.h>
#include <optional>
#include <string>
#include <string_view>
#include <strsafe.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wil/win32_helpers.h>
#include <wrl/implements.h>

static constexpr UINT_PTR place_keeper = 3;

auto to_utf16(std::string_view text) -> std::wstring
{
    if (text.empty())
    {
        return {};
    }
    // No character needs more units in UTF-16 than in UTF-8.
    std::wstring result(text.size(), L'\0');
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                                         static_cast<int>(result.size()));
    THROW_LAST_ERROR_IF(size == 0);
    result.resize(static_cast<std::size_t>(size), L'\0');
    return result;
}

auto to_utf8(std::wstring_view text) -> std::string
{
    if (text.empty())
    {
        return {};
    }
    constexpr std::size_t max_bytes_per_unit = 3;
    std::string result(text.size() * max_bytes_per_unit, '\0');
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(),
                                         static_cast<int>(result.size()), nullptr, nullptr);
    THROW_LAST_ERROR_IF(size == 0);
    result.resize(static_cast<std::size_t>(size), '\0');
    return result;
}

auto to_colorref(std::uint32_t color) -> COLORREF
{
    constexpr unsigned unused_bits = 8;
    return std::byteswap(color) >> unused_bits;
}

auto background_or_system(std::optional<std::uint32_t> color) -> COLORREF
{
    return color.has_value() ? to_colorref(*color) : GetSysColor(COLOR_WINDOW);
}

auto foreground_or_system(std::optional<std::uint32_t> color) -> COLORREF
{
    return color.has_value() ? to_colorref(*color) : GetSysColor(COLOR_WINDOWTEXT);
}

auto background_of(const window_style& style) -> COLORREF
{
    return background_or_system(style.colors.background);
}

auto text_color_of(const window_style& style) -> COLORREF
{
    return foreground_or_system(style.colors.foreground);
}

auto brush_for(HDC canvas, COLORREF color) -> HBRUSH
{
    SetDCBrushColor(canvas, color);
    return static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
}

auto area_of(HWND window) -> RECT
{
    RECT area{};
    THROW_IF_WIN32_BOOL_FALSE(GetWindowRect(window, &area));
    return area;
}

// After a text size change, Windows moves every control back to its previous size, at any time after the new layout.
// Only these moves are asynchronous.
static auto CALLBACK keep_place(HWND control, UINT message, WPARAM wparam, LPARAM lparam, UINT_PTR /*id*/,
                                DWORD_PTR /*data*/) noexcept -> LRESULT
{
    if (message == WM_WINDOWPOSCHANGING)
    {
        if (auto& change = *std::bit_cast<WINDOWPOS*>(lparam); (change.flags & SWP_ASYNCWINDOWPOS) != 0)
        {
            change.flags |= SWP_NOMOVE | SWP_NOSIZE;
        }
    }
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, &keep_place, place_keeper);
    }
    return DefSubclassProc(control, message, wparam, lparam);
}

auto create_control(HWND parent, const wchar_t* type, DWORD style) -> HWND
{
    auto* const control =
        THROW_LAST_ERROR_IF_NULL(CreateWindowExW(0, type, nullptr, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, parent,
                                                 nullptr, wil::GetModuleInstanceHandle(), nullptr));
    THROW_IF_WIN32_BOOL_FALSE(SetWindowSubclass(control, &keep_place, place_keeper, 0));
    return control;
}

auto text_of(HWND window) -> std::wstring
{
    std::wstring text(static_cast<std::size_t>(GetWindowTextLengthW(window)), L'\0');
    const int length = GetWindowTextW(window, text.data(), static_cast<int>(text.size()) + 1);
    text.resize(static_cast<std::size_t>(length), L'\0');
    return text;
}

// Even the same text would raise an event for screen readers.
void show_text(HWND window, const std::wstring& text)
{
    if (text_of(window) != text)
    {
        SetWindowTextW(window, text.c_str());
    }
}

namespace
{
// Stands for the window in an event, because the provider that Windows has for it cannot raise one. The window does not
// return it from WM_GETOBJECT, so nothing has to disconnect it when the window closes.
class event_source : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                                         IRawElementProviderSimple>
{
  public:
    explicit event_source(HWND window) : host{window} {}

    auto STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* options) noexcept -> HRESULT override
    {
        *options = ProviderOptions_ServerSideProvider;
        return S_OK;
    }

    auto STDMETHODCALLTYPE GetPatternProvider(PATTERNID /*pattern*/, IUnknown** provider) noexcept -> HRESULT override
    {
        *provider = nullptr;
        return S_OK;
    }

    auto STDMETHODCALLTYPE GetPropertyValue(PROPERTYID /*property*/, VARIANT* property) noexcept -> HRESULT override
    {
        VariantInit(property);
        return S_OK;
    }

    auto STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** provider) noexcept -> HRESULT override
    {
        return UiaHostProviderFromHwnd(host, provider);
    }

  private:
    HWND host;
};
} // namespace

void announce(HWND window, const std::wstring& text)
{
    const auto source = Microsoft::WRL::Make<event_source>(window);
    THROW_IF_NULL_ALLOC(source);
    // The window works without the announcement.
    LOG_IF_FAILED(UiaRaiseNotificationEvent(source.Get(), NotificationKind_ActionCompleted,
                                            NotificationProcessing_MostRecent, wil::make_bstr(text.c_str()).get(),
                                            wil::make_bstr(L"ProcessFilter").get()));
}
