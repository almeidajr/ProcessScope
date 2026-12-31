#include "message_bar.h"
#include "accessibility.h"
#include "monitoring_view.h"
#include "window_helpers.h"
#include "window_style.h"

// CommCtrl.h does not include what it needs.
#include <Windows.h>

#include <CommCtrl.h>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <wil/resource.h>

message_bar::message_bar(HWND window, accessibility& screen_readers, const window_style& initial_style)
    : bar{create_control(window, WC_STATICW, SS_OWNERDRAW | SS_NOPREFIX)}, style{initial_style}
{
    ShowWindow(bar, SW_HIDE);
    screen_readers.make_live_region(bar);
}

auto message_bar::handle() const -> HWND
{
    return bar;
}

auto message_bar::show(const std::optional<monitoring_message>& next) -> bool
{
    message = next;
    // Each message has a text, so the hidden bar has none.
    const auto text = message.has_value() ? to_utf16(message->text) : std::wstring{};
    if (text_of(bar) == text)
    {
        return false;
    }
    SetWindowTextW(bar, text.c_str());
    ShowWindow(bar, message.has_value() ? SW_SHOWNA : SW_HIDE);
    return true;
}

void message_bar::announce() const
{
    accessibility::report_new_text(bar);
}

void message_bar::apply_style(const window_style& next_style, message_fonts next_fonts)
{
    style = next_style;
    fonts = next_fonts;
}

void message_bar::apply_colors(const color_style& colors)
{
    style.colors = colors;
}

// A long word without a place to break continues on the next line too.
static constexpr UINT message_format = DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX;

static auto measure(HFONT font, std::wstring_view text, int width) -> int
{
    const auto canvas = wil::GetDC(nullptr);
    const auto selected = wil::SelectObject(canvas.get(), font);
    RECT area{.left = 0, .top = 0, .right = width, .bottom = 0};
    return DrawTextW(canvas.get(), text.data(), static_cast<int>(text.size()), &area, message_format | DT_CALCRECT);
}

auto message_bar::text_height(int client_width) const -> std::optional<int>
{
    return message.transform([this, client_width](const auto& shown) {
        return measure(fonts.text, to_utf16(shown.text), message_text_width(style, client_width));
    });
}

auto message_bar::line_height() const -> int
{
    constexpr int enough = 100;
    return measure(fonts.text, L"X", enough);
}

static auto to_rect(const control_area& area) -> RECT
{
    return {.left = area.left, .top = area.top, .right = area.left + area.width, .bottom = area.top + area.height};
}

void message_bar::draw(const DRAWITEMSTRUCT& drawing) const
{
    if (!message.has_value())
    {
        return;
    }
    const auto& look = style.colors.messages.at(std::to_underlying(message->kind));
    auto* const canvas = drawing.hDC;
    FillRect(canvas, &drawing.rcItem, brush_for(canvas, background_or_system(look.background)));
    if (style.colors.mode == color_mode::contrast)
    {
        FrameRect(canvas, &drawing.rcItem, brush_for(canvas, text_color_of(style)));
    }
    SetBkMode(canvas, TRANSPARENT);

    const auto [icon, text] =
        arrange_message(style, {.width = drawing.rcItem.right, .height = drawing.rcItem.bottom}, line_height());
    auto place = to_rect(icon);
    const auto previous = wil::SelectObject(canvas, fonts.icons);
    SetTextColor(canvas, foreground_or_system(look.icon_color));
    DrawTextW(canvas, to_utf16(look.icon).c_str(), -1, &place, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);

    place = to_rect(text);
    SelectObject(canvas, fonts.text);
    SetTextColor(canvas, text_color_of(style));
    DrawTextW(canvas, to_utf16(message->text).c_str(), -1, &place, message_format);
}
