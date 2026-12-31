#pragma once
#include "accessibility.h"
#include "monitoring_view.h"
#include "window_style.h"
#include <Windows.h>
#include <optional>

// Belong to the window.
struct message_fonts
{
    HFONT text = nullptr;
    HFONT icons = nullptr;
};

// Shows a message with its icon, or nothing. The window places it.
class message_bar
{
  public:
    // The first apply_style sets the fonts.
    message_bar(HWND window, accessibility& screen_readers, const window_style& initial_style);

    // To place it.
    [[nodiscard]] auto handle() const -> HWND;

    // Returns whether the text has changed. The window then has to lay out its controls.
    [[nodiscard]] auto show(const std::optional<monitoring_message>& next) -> bool;

    // Lets screen readers say the message.
    void announce() const;

    // Uses the fonts until the next call.
    void apply_style(const window_style& next_style, message_fonts next_fonts);
    // Leaves the drawing of the new colors to the window.
    void apply_colors(const color_style& colors);

    // In a client area of this width. Empty without a message.
    [[nodiscard]] auto text_height(int client_width) const -> std::optional<int>;
    [[nodiscard]] auto line_height() const -> int;

    void draw(const DRAWITEMSTRUCT& drawing) const;

  private:
    HWND bar;
    window_style style;
    message_fonts fonts;
    std::optional<monitoring_message> message;
};
