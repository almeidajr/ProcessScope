#pragma once
#include "window_style.h"
#include <Windows.h>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Invalid text becomes replacement characters.
auto to_utf16(std::string_view text) -> std::wstring;
auto to_utf8(std::wstring_view text) -> std::string;

// Takes 0xRRGGBB.
auto to_colorref(std::uint32_t color) -> COLORREF;
auto background_or_system(std::optional<std::uint32_t> color) -> COLORREF;
auto foreground_or_system(std::optional<std::uint32_t> color) -> COLORREF;
auto background_of(const window_style& style) -> COLORREF;
auto text_color_of(const window_style& style) -> COLORREF;

// Belongs to Windows, and keeps the color until the next call for the canvas.
auto brush_for(HDC canvas, COLORREF color) -> HBRUSH;

// On the screen.
auto area_of(HWND window) -> RECT;

// A visible child window that keeps its place when Windows restores previous sizes.
auto create_control(HWND parent, const wchar_t* type, DWORD style) -> HWND;

auto text_of(HWND window) -> std::wstring;

// Does nothing if the window already has the text.
void show_text(HWND window, const std::wstring& text);

// Makes screen readers say the text in place of an earlier one that they have not finished.
void announce(HWND window, const std::wstring& text);
