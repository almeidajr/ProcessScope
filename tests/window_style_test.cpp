#include "window_style.h"
#include <gtest/gtest.h>

#include <array>

TEST(window_style, uses_the_chosen_fonts_and_sizes_at_100_percent)
{
    const auto style = choose_style({});
    EXPECT_EQ(style.text.family, "Segoe UI Variable Text");
    EXPECT_EQ(style.text.size, 14);
    EXPECT_EQ(style.numbers.family, "Cascadia Code");
    EXPECT_EQ(style.numbers.size, 14);
    EXPECT_EQ(style.button_height, 32);
    EXPECT_EQ(style.button_margin, 4);
    EXPECT_EQ(style.pause_button_width, 96);
    EXPECT_EQ(style.interval_button_width, 180);
    EXPECT_EQ(style.status_line_height, 21);
    EXPECT_EQ(style.column_widths, (std::array{400, 96, 80, 140, 140}));
    EXPECT_EQ(style.window_width, 900);
    EXPECT_EQ(style.window_height, 760);
}

TEST(window_style, uses_the_chosen_light_colors)
{
    const auto style = choose_style({});
    EXPECT_EQ(style.arrived_background, 0xDDF4DDU);
    EXPECT_EQ(style.ended_background, 0xFAE2E2U);
    EXPECT_EQ(style.ended_text, 0x5F5F5FU);
}

TEST(window_style, grows_everything_with_the_display_scale)
{
    const auto style = choose_style({.display_dpi = 144});
    EXPECT_EQ(style.text.size, 21);
    EXPECT_EQ(style.numbers.size, 21);
    EXPECT_EQ(style.button_height, 48);
    EXPECT_EQ(style.button_margin, 6);
    EXPECT_EQ(style.pause_button_width, 144);
    EXPECT_EQ(style.interval_button_width, 270);
    EXPECT_EQ(style.status_line_height, 32);
    EXPECT_EQ(style.column_widths, (std::array{600, 144, 120, 210, 210}));
    EXPECT_EQ(style.window_width, 1350);
    EXPECT_EQ(style.window_height, 1140);
}

TEST(window_style, grows_text_but_not_the_window_with_the_text_size)
{
    const auto style = choose_style({.display_dpi = 192, .text_percent = 225});
    EXPECT_EQ(style.text.size, 63);
    EXPECT_EQ(style.numbers.size, 63);
    EXPECT_EQ(style.button_height, 144);
    EXPECT_EQ(style.button_margin, 18);
    EXPECT_EQ(style.pause_button_width, 432);
    EXPECT_EQ(style.interval_button_width, 810);
    EXPECT_EQ(style.status_line_height, 95);
    EXPECT_EQ(style.column_widths, (std::array{1800, 432, 360, 630, 630}));
    EXPECT_EQ(style.window_width, 1800);
    EXPECT_EQ(style.window_height, 1520);
}
