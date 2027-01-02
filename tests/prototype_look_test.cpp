// PROTOTYPE for https://github.com/almeidajr/ProcessScope/issues/233. Throw away. Run by hand with take.ps1.
#include "main_window_test_support.h"
#include "prototype_look.h"
#include <CommCtrl.h>
#include <filesystem>
#include <format>
#include <fstream>

static constexpr std::array looks{look::current, look::documented, look::themed, look::fluent};

static void save(HWND window, const std::string& name)
{
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN | RDW_UPDATENOW);
    Sleep(150);
    std::filesystem::rename(save_picture(picture_of(window, true).get()), name + ".bmp");
}

static auto describe(IUIAutomation& automation, IUIAutomationElement& element, int depth) -> std::string
{
    wil::unique_bstr name;
    CONTROLTYPEID type = 0;
    BOOL has_focus = FALSE;
    BOOL can_focus = FALSE;
    RECT area{};
    element.get_CurrentName(&name);
    element.get_CurrentControlType(&type);
    element.get_CurrentHasKeyboardFocus(&has_focus);
    element.get_CurrentIsKeyboardFocusable(&can_focus);
    element.get_CurrentBoundingRectangle(&area);
    BOOL is_offscreen = FALSE;
    element.get_CurrentIsOffscreen(&is_offscreen);
    wil::unique_variant selected;
    element.GetCurrentPropertyValue(UIA_SelectionItemIsSelectedPropertyId, &selected);
    auto text = std::format("{}{} '{}' focus {} focusable {} selected {} offscreen {}\n", std::string(depth * 2, ' '),
                            type, std::filesystem::path{name ? std::wstring{name.get()} : L""}.string(), has_focus,
                            can_focus, selected.vt == VT_BOOL && selected.boolVal != 0, is_offscreen != FALSE);
    wil::com_ptr<IUIAutomationTreeWalker> walker;
    automation.get_RawViewWalker(&walker);
    wil::com_ptr<IUIAutomationElement> next;
    walker->GetFirstChildElement(&element, &next);
    while (next)
    {
        text += describe(automation, *next, depth + 1);
        wil::com_ptr<IUIAutomationElement> following;
        walker->GetNextSiblingElement(next.get(), &following);
        next = following;
    }
    return text;
}

static auto base_rows(std::int64_t used, std::initializer_list<process_row> more) -> collected_snapshot
{
    auto rows = snapshot_of(
        {process(4, "System", used * 2), process(1204, "explorer.exe", used),
         process(8812, "a-very-long-process-name-that-does-not-fit-in-the-column-at-all.exe", used),
         process(23456, "ProcessScope.exe", used / 2), process(5120, "devenv.exe", used * 3),
         process(7344, "msedge.exe", used), process(7420, "msedge.exe", 0), process(9028, "WindowsTerminal.exe", 0)});
    rows.rows.insert(rows.rows.end(), more);
    return rows;
}

static auto row_named(HWND table, std::wstring_view name) -> int
{
    const auto rows = cells(table);
    for (int row = 0; row < std::ssize(rows); ++row)
    {
        if (rows[static_cast<std::size_t>(row)][0].starts_with(name))
        {
            return row;
        }
    }
    return -1;
}

// PROTOTYPE_PART picks a part such as "dark-4". The parts can run at the same time, and each must end within the 10 seconds
// that the stepped engine waits.
static auto is_part(const std::string& name) -> bool
{
    char chosen[16]{};
    GetEnvironmentVariableA("PROTOTYPE_PART", chosen, 16);
    return chosen[0] == '\0' || name == chosen;
}

static void save_pictures(stepped_window& target, HWND window)
{
    using enum color_mode;
    auto* const table = child(window, WC_LISTVIEWW);
    auto* const box = filter_box(window);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    SetWindowPos(window, nullptr, 20, 20, 900, 500, SWP_NOZORDER | SWP_NOACTIVATE);
    show_next(target);
    show_next(target);
    SendMessageW(window, WM_COMMAND, update_row_order, 0);
    wait_until_shown(target);
    target.appearance = windows_appearance{.has_dark_theme = true};
    const auto cues = [&](bool is_shown) {
        SendMessageW(window, WM_CHANGEUISTATE, MAKEWPARAM(is_shown ? UIS_CLEAR : UIS_SET, UISF_HIDEFOCUS | UISF_HIDEACCEL),
                     0);
    };
    const auto filter = [&](const wchar_t* text) {
        SendMessageW(box, WM_SETTEXT, 0, std::bit_cast<LPARAM>(text));
        wait_until_shown(target);
    };
    const auto apply = [&] { SendMessageW(window, apply_prototype, 0, 0); };
    const auto tab = [&] {
        const auto input = GetWindowThreadProcessId(window, nullptr);
        AttachThreadInput(GetCurrentThreadId(), input, TRUE);
        SetFocus(pause_button(window));
        AttachThreadInput(GetCurrentThreadId(), input, FALSE);
    };
    for (const auto& [mode, name] : {std::pair{light, "light"}, std::pair{dark, "dark"}, std::pair{contrast, "contrast"}})
    {
        proto.mode = mode;
        for (const auto shown : looks)
        {
            if (!is_part(std::format("{}-{}", name, std::to_underlying(shown))))
            {
                continue;
            }
            proto.shown = shown;
            proto.row_height = 32;
            apply();
            const auto file = [&, name](const char* state) {
                return std::format("{}-{}-{}", state, name, std::to_underlying(shown));
            };
            cues(false);
            SendMessageW(window, WM_COMMAND, go_to_table, 0);
            select(table, row_named(table, L"devenv.exe"));
            SendMessageW(table, LVM_SETHOTITEM, static_cast<WPARAM>(row_named(table, L"System")), 0);
            save(window, file("main"));
            SendMessageW(table, LVM_SETHOTITEM, static_cast<WPARAM>(-1), 0);
            cues(true);
            save(window, file("keys"));
            tab();
            save(window, file("button"));
            cues(false);
            SendMessageW(window, WM_COMMAND, go_to_filter_box, 0);
            filter(L"e");
            SendMessageW(box, EM_SETSEL, 1, 1);
            save(window, file("filter"));
            filter(L"zzz");
            SendMessageW(box, EM_SETSEL, 3, 3);
            save(window, file("empty"));
            filter(L"e");
            if (mode != contrast)
            {
                const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
                const auto automation = wil::CoCreateInstance<CUIAutomation8, IUIAutomation>(CLSCTX_INPROC_SERVER);
                std::ofstream{file("tree") + ".txt"} << describe(*automation, *element_of(window), 0);
            }
            filter(L"");
            proto.row_height = 24;
            apply();
            SendMessageW(window, WM_COMMAND, go_to_table, 0);
            save(window, file("low"));
            proto.row_height = 32;
            filter(L"e");
            proto.text_percent = 225;
            apply();
            SetWindowPos(window, nullptr, 0, 0, 1700, 800, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            save(window, file("text225"));
            filter(L"zzz");
            save(window, file("empty225"));
            filter(L"e");
            proto.text_percent = std::nullopt;
            apply();
            change_display_scale(window, 144, {.left = 20, .top = 20, .right = 1370, .bottom = 770});
            save(window, file("scale150"));
            change_display_scale(window, 96, {.left = 20, .top = 20, .right = 920, .bottom = 520});
            filter(L"");
        }
    }
}

static void save_pictures_on_own_desktop()
{
    clear_key_state();
    const auto desktop = use_own_desktop();
    stepped_window target{.engine = {.results = vector_of<collection_result>(
                                         {base_rows(0, {process(6001, "link.exe", 0)}),
                                          base_rows(900'000, {process(6001, "link.exe", 0)}),
                                          base_rows(1'800'000, {process(6002, "cl.exe", 0)})})}};
    run_on_own_desktop(target, desktop, save_pictures);
}

TEST(prototype_look, DISABLED_pictures)
{
    EXPECT_EXIT(exit_after(save_pictures_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}

static auto pixels_now(HWND control) -> std::vector<COLORREF>
{
    const auto area = window_area(control);
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    const wil::unique_hdc_window source{GetWindowDC(control)};
    const wil::unique_hdc canvas{CreateCompatibleDC(source.get())};
    const wil::unique_hbitmap bitmap{CreateCompatibleBitmap(source.get(), width, height)};
    const auto selected = wil::SelectObject(canvas.get(), bitmap.get());
    // In one step, because the control soon notices that the real pointer is somewhere else.
    BitBlt(canvas.get(), 0, 0, width, height, source.get(), 0, 0, SRCCOPY);
    std::vector<COLORREF> pixels;
    for (int y = 0; y < area.bottom - area.top; ++y)
    {
        for (int x = 0; x < area.right - area.left; x += 3)
        {
            pixels.push_back(GetPixel(canvas.get(), x, y));
        }
    }
    return pixels;
}

static auto differences(const std::vector<COLORREF>& one, const std::vector<COLORREF>& other) -> int
{
    int count = 0;
    for (std::size_t index = 0; index < one.size(); ++index)
    {
        count += one[index] != other[index] ? 1 : 0;
    }
    return count;
}

// The box has no hover state of its own, so a moving pointer must change no pixel.
static void hover_box(stepped_window& target, HWND window)
{
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    target.appearance = windows_appearance{.has_dark_theme = true};
    auto* const box = filter_box(window);
    for (const auto shown : {look::documented, look::themed, look::fluent})
    {
        for (const auto mode : {color_mode::light, color_mode::dark, color_mode::contrast})
        {
            proto.shown = shown;
            proto.mode = mode;
            SendMessageW(window, apply_prototype, 0, 0);
            SendMessageW(window, WM_COMMAND, go_to_table, 0);
            Sleep(50);
            wait_until_shown(target);
            const auto before = pixels_now(box);
            SendMessageW(box, WM_MOUSEMOVE, 0, MAKELPARAM(5, 5));
            const auto over = differences(before, pixels_now(box));
            Sleep(50);
            wait_until_shown(target);
            EXPECT_EQ(over, 0) << "over, look " << std::to_underlying(shown) << " mode " << std::to_underlying(mode);
            EXPECT_EQ(differences(before, pixels_now(box)), 0)
                << "after, look " << std::to_underlying(shown) << " mode " << std::to_underlying(mode);
            SendMessageW(window, WM_COMMAND, go_to_filter_box, 0);
            SendMessageW(box, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
            Sleep(50);
            wait_until_shown(target);
            const auto pressed = pixels_now(box);
            SendMessageW(box, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(60, 5));
            // The caret can blink in between.
            EXPECT_LE(differences(pressed, pixels_now(box)), 20)
                << "over, dragging, look " << std::to_underlying(shown) << " mode " << std::to_underlying(mode);
            SendMessageW(box, WM_LBUTTONUP, 0, MAKELPARAM(60, 5));
        }
    }
}

static void hover_box_on_own_desktop()
{
    const auto desktop = use_own_desktop();
    stepped_window target{.engine = {.results = vector_of<collection_result>({base_rows(0, {})})}};
    run_on_own_desktop(target, desktop, hover_box);
}

TEST(prototype_look, DISABLED_hover)
{
    EXPECT_EXIT(exit_after(hover_box_on_own_desktop), testing::ExitedWithCode(EXIT_SUCCESS), "");
}
