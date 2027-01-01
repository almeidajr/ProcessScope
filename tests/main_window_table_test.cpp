#include "collection.h"
#include "main_window.h"
#include "main_window_test_support.h"
#include "scripted_monitoring.h"
#include "snapshot.h"
#include "stepped_engine.h"
#include <gtest/gtest.h>

// These headers do not include what they need.
#include <Windows.h>
#include <objbase.h>

#include <CommCtrl.h>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <ranges>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <wil/resource.h>

static auto headings(HWND table) -> std::vector<std::pair<std::wstring, unsigned>>
{
    std::vector<std::pair<std::wstring, unsigned>> result;
    for (const int column : columns)
    {
        std::wstring text(longest_text, L'\0');
        LVCOLUMNW heading{};
        heading.mask = LVCF_FMT | LVCF_TEXT;
        heading.pszText = text.data();
        heading.cchTextMax = static_cast<int>(longest_text);
        SendMessageW(table, LVM_GETCOLUMNW, static_cast<WPARAM>(column), std::bit_cast<LPARAM>(&heading));
        // The list adds a flag of its own.
        result.emplace_back(text.c_str(), static_cast<unsigned>(heading.fmt) & unsigned{LVCFMT_JUSTIFYMASK});
    }
    return result;
}

TEST(main_window, aligns_names_left_and_numeric_columns_right)
{
    main_window window{quiet_api(), {}, fixed_settings()};
    run_with(window, [](HWND handle) {
        const auto expected = vector_of<std::pair<std::wstring, unsigned>>({{L"Name", LVCFMT_LEFT},
                                                                            {L"PID", LVCFMT_RIGHT},
                                                                            {L"CPU", LVCFMT_RIGHT},
                                                                            {L"Working Set (MiB)", LVCFMT_RIGHT},
                                                                            {L"Private Bytes (MiB)", LVCFMT_RIGHT}});
        EXPECT_EQ(headings(child(handle, WC_LISTVIEWW)), expected);
    });
}

static void use_table_and_status_line(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    EXPECT_EQ(cells(table), vector_of({row_of({L"caf\u{e9}.exe", L"3", L"N/A", L"1.0", L"2.0"}),
                                       row_of({L"gone.exe", L"2", L"N/A", L"1.0", L"2.0"}),
                                       row_of({L"idle.exe", L"1", L"N/A", L"1.0", L"2.0"})}));
    step(target.engine);
    wait_until_shown(target);
    EXPECT_EQ(cells(table), vector_of({row_of({L"caf\u{e9}.exe", L"3", L"25.0%", L"1.0", L"2.0"}),
                                       row_of({L"idle.exe", L"1", L"0.0%", L"1.0", L"2.0"}),
                                       row_of({L"gone.exe (ended)", L"2", L"", L"", L""})}));
    EXPECT_TRUE(window_text(child(window, STATUSCLASSNAMEW)).starts_with(L"Processes: 2  \u{2022}  Updated: "));
}

TEST(main_window, shows_each_observation_in_the_table_and_the_status_line)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    stepped_window target{
        .engine = {
            .results = vector_of<collection_result>(
                {snapshot_of({process(1, "idle.exe", 0), process(2, "gone.exe", 0), process(3, "caf\u{e9}.exe", 0)}),
                 snapshot_of({process(1, "idle.exe", 0), process(3, "caf\u{e9}.exe", quarter)})})}};
    run_with(target.window, [&target](HWND window) { use_table_and_status_line(target, window); });
}

static void draw_changed_row(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    step(target.engine);
    wait_until_shown(target);
    UpdateWindow(table);
    EXPECT_EQ(cell(table, {1, 2}), L"0.0%");
    wait_until_shown(target);
    target.draws = {};
    step(target.engine);
    wait_until_shown(target);
    UpdateWindow(table);
    wait_until_shown(target);
    EXPECT_EQ(cell(table, {1, 2}), L"25.0%");
    // The list also draws the row below a changed one.
    EXPECT_GT(target.draws.at(1), 0);
    EXPECT_EQ(target.draws.front(), 0);
    EXPECT_EQ(target.draws.back(), 0);
}

TEST(main_window, draws_only_the_rows_that_an_observation_changes)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    stepped_window target{
        .engine = {
            .results = vector_of<collection_result>(
                {snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0), process(4, "d", 0)}),
                 snapshot_of({process(1, "a", 0), process(2, "b", quarter), process(3, "c", 0), process(4, "d", 0)}),
                 snapshot_of({process(1, "a", quarter), process(2, "b", 2 * quarter), process(3, "c", 0),
                              process(4, "d", 0)})})}};
    run_with(target.window, [&target](HWND window) { draw_changed_row(target, window); });
}

// Selects a row, and returns the selected and the focused row after the next observation.
static auto position_after_move(int row) -> std::pair<int, int>
{
    constexpr std::int64_t ticks = 2'500'000;
    std::pair<int, int> result;
    stepped_window target{
        .engine = {.results = vector_of<collection_result>(
                       {snapshot_of({process(1, "calm", 0), process(2, "gone", 0), process(3, "work", 0)}),
                        snapshot_of({process(1, "calm", 0), process(3, "work", ticks)})})}};
    run_with(target.window, [&target, &result, row](HWND window) {
        auto* const table = child(window, WC_LISTVIEWW);
        ASSERT_TRUE(is_signalled(target.engine.idle));
        wait_until_shown(target);
        select(table, row);
        step(target.engine);
        wait_until_shown(target);
        EXPECT_EQ(cell(table, {0, 0}), L"work");
        EXPECT_EQ(cell(table, {1, 0}), L"calm");
        result = position(table);
    });
    return result;
}

TEST(main_window, keeps_the_selection_and_focus_on_their_process)
{
    EXPECT_EQ(position_after_move(0), (std::pair{1, 1}));
    EXPECT_EQ(position_after_move(2), (std::pair{0, 0}));
    // The selected process has ended.
    EXPECT_EQ(position_after_move(1), (std::pair{2, 2}));
}

static void wait_until_row_leaves(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    select(table, 2);
    // The process ends at the first step, and its row stays for three seconds.
    for (const std::size_t rows : {3U, 3U, 3U, 2U})
    {
        step(target.engine);
        PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
        wait_until_shown(target);
        EXPECT_EQ(cells(table).size(), rows);
    }
    // The arrow keys continue from the last row.
    EXPECT_EQ(position(table), (std::pair{-1, 1}));
}

TEST(main_window, clears_the_selection_when_an_ended_row_leaves)
{
    constexpr std::size_t observations = 5;
    clear_key_state();
    std::vector<collection_result> results;
    results.assign(observations, snapshot_of({process(1, "a", 0), process(2, "b", 0)}));
    results.front() = snapshot_of({process(1, "a", 0), process(2, "b", 0), process(3, "c", 0)});
    stepped_window target{.engine = {.results = std::move(results)}};
    run_with(target.window, [&target](HWND window) { wait_until_row_leaves(target, window); });
}

static void type_name(HWND table)
{
    for (const auto character : {L'N', L'1', L'5', L'0'})
    {
        SendMessageW(table, WM_CHAR, static_cast<WPARAM>(character), 0);
    }
    EXPECT_EQ(position(table), (std::pair{50, 50}));
    SendMessageW(table, WM_KEYDOWN, VK_DOWN, 0);
    EXPECT_EQ(position(table), (std::pair{51, 51}));
}

static void type_and_update(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    type_name(table);
    const auto top = SendMessageW(table, LVM_GETTOPINDEX, 0, 0);
    EXPECT_GT(top, 0);
    // One process joins, and the values of the others change.
    step(target.engine);
    // Typing holds the rows.
    PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
    wait_until_shown(target);
    EXPECT_EQ(SendMessageW(table, LVM_GETITEMCOUNT, 0, 0), 101);
    EXPECT_EQ(cell(table, {51, 2}), L"0.0%");
    EXPECT_EQ(position(table), (std::pair{51, 51}));
    EXPECT_EQ(SendMessageW(table, LVM_GETTOPINDEX, 0, 0), top);
}

TEST(main_window, finds_a_typed_name_and_keeps_the_scroll_position)
{
    constexpr std::uint32_t first = 100;
    constexpr std::uint32_t last = 200;
    collected_snapshot before;
    for (const auto pid : std::views::iota(first, last))
    {
        before.rows.push_back(process(pid, std::format("n{}", pid), 0));
    }
    auto after = before;
    after.rows.push_back(process(last, "n200", 0));
    stepped_window target{.engine = {.results = vector_of<collection_result>({before, after})}};
    clear_key_state();
    run_with(target.window, [&target](HWND window) { type_and_update(target, window); });
}

// The name of the table for screen readers, the arrows and the order of the rows.
static auto sorting_of(HWND table) -> std::tuple<std::wstring, std::vector<int>, std::vector<std::wstring>>
{
    const auto com = wil::CoInitializeEx(COINIT_MULTITHREADED);
    return {accessible_name(table).get(), sort_arrows(table), pids(table)};
}

static void sort_by_header(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    EXPECT_EQ(sorting_of(table), (std::tuple{L"Processes, sorted by CPU, descending", vector_of({0, 0, -1, 0, 0}),
                                             vector_of<std::wstring>({L"2", L"3", L"1"})}));
    select(table, 0);
    click_first_header(table);
    EXPECT_TRUE(is_order_held(window));
    EXPECT_EQ(sorting_of(table), (std::tuple{L"Processes, sorted by Name, ascending", vector_of({1, 0, 0, 0, 0}),
                                             vector_of<std::wstring>({L"2", L"3", L"1"})}));
    click_first_header(table);
    EXPECT_EQ(position(table), (std::pair{2, 2}));
    EXPECT_EQ(sorting_of(table), (std::tuple{L"Processes, sorted by Name, descending", vector_of({-1, 0, 0, 0, 0}),
                                             vector_of<std::wstring>({L"1", L"3", L"2"})}));
}

TEST(main_window, sorts_by_a_clicked_header_and_names_the_table_after_it)
{
    stepped_window target{.engine = {.results = vector_of<collection_result>(
                                         {snapshot_of({process(1, "c", 0), process(2, "a", 0), process(3, "b", 0)})})}};
    run_with(target.window, [&target](HWND window) { sort_by_header(target, window); });
}

static void hold_and_update_order(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    // Windows repeats this message for a pointer at rest.
    constexpr auto pointer = MAKELPARAM(5, 50);
    SendMessageW(table, WM_MOUSEMOVE, 0, pointer);
    SendMessageW(table, WM_MOUSEMOVE, 0, pointer);
    EXPECT_FALSE(is_order_held(window));
    SendMessageW(table, WM_MOUSEMOVE, 0, pointer + 1);
    EXPECT_TRUE(is_order_held(window));
    step(target.engine);
    wait_until_shown(target);
    EXPECT_EQ(shown_and_waiting(window), (std::pair{vector_of<std::wstring>({L"1", L"2"}), true}));
    PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
    wait_until_shown(target);
    EXPECT_EQ(shown_and_waiting(window), (std::pair{vector_of<std::wstring>({L"2", L"1", L"3"}), false}));
    EXPECT_EQ(target.engine.captures, 2U);
}

TEST(main_window, holds_the_rows_while_the_table_is_in_use_until_f5)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    clear_key_state();
    stepped_window target{
        .engine = {.results = vector_of<collection_result>(
                       {snapshot_of({process(1, "a", 0), process(2, "b", 0)}),
                        snapshot_of({process(1, "a", 0), process(2, "b", quarter), process(3, "c", 0)})})}};
    run_with(target.window, [&target](HWND window) { hold_and_update_order(target, window); });
}

TEST(main_window, counts_keys_and_scrolling_as_use_of_the_table)
{
    clear_key_state();
    const auto inputs = {std::pair{WM_KEYDOWN, WPARAM{VK_DOWN}}, std::pair{WM_MOUSEWHEEL, WPARAM{0}},
                         std::pair{WM_VSCROLL, WPARAM{SB_LINEDOWN}}};
    for (const auto& [message, value] : inputs)
    {
        stepped_window target{.engine = {.results = vector_of<collection_result>({snapshot_of({})})}};
        run_with(target.window, [&target, message, value](HWND window) {
            ASSERT_TRUE(is_signalled(target.engine.idle));
            wait_until_shown(target);
            EXPECT_FALSE(is_order_held(window));
            SendMessageW(child(window, WC_LISTVIEWW), message, value, 0);
            EXPECT_TRUE(is_order_held(window));
        });
    }
}

static void hold_and_wait(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    // The rows move at the first of these, and would move again five seconds later.
    show_seconds(target, 4);
    SendMessageW(table, WM_KEYDOWN, VK_DOWN, 0);
    show_seconds(target, 2);
    EXPECT_TRUE(is_order_held(window));
    EXPECT_EQ(shown_and_waiting(window), (std::pair{row_of({L"1", L"2"}), true}));
    // Three seconds after the key.
    show_seconds(target, 1);
    EXPECT_FALSE(is_order_held(window));
    EXPECT_EQ(shown_and_waiting(window), (std::pair{row_of({L"2", L"1", L"3"}), false}));
    show_seconds(target, 2);
    EXPECT_EQ(cell(table, {2, 0}), L"c (new)");
    show_seconds(target, 1);
    EXPECT_EQ(cell(table, {2, 0}), L"c");
}

TEST(main_window, releases_held_rows_and_removes_marks_three_seconds_later)
{
    // In 100 ns ticks: a quarter of one processor for a second.
    constexpr std::int64_t quarter = 2'500'000;
    clear_key_state();
    std::vector<collection_result> results;
    // Then the second process starts to work, and the third one joins, while the rows are held.
    constexpr std::size_t idle_seconds = 5;
    results.assign(idle_seconds, snapshot_of({process(1, "a", 0), process(2, "b", 0)}));
    constexpr int busy_seconds = 6;
    for (const int second : std::views::iota(1, busy_seconds + 1))
    {
        results.emplace_back(snapshot_of({process(1, "a", 0), process(2, "b", second * quarter), process(3, "c", 0)}));
    }
    stepped_window target{.engine = {.results = std::move(results)}};
    run_with(target.window, [&target](HWND window) {
        ASSERT_TRUE(is_signalled(target.engine.idle));
        wait_until_shown(target);
        hold_and_wait(target, window);
    });
}

static void use_paused_table(stepped_window& target, HWND window)
{
    auto* const table = child(window, WC_LISTVIEWW);
    ASSERT_TRUE(is_signalled(target.engine.idle));
    wait_until_shown(target);
    step(target.engine);
    wait_until_shown(target);
    step(target.engine);
    wait_until_shown(target);
    click(pause_button(window));
    EXPECT_EQ(cell(table, {0, 1}), L"1");
    SendMessageW(table, WM_VSCROLL, SB_BOTTOM, 0);
    EXPECT_GT(SendMessageW(table, LVM_GETTOPINDEX, 0, 0), 0);
    EXPECT_FALSE(is_order_held(window));
    PostMessageW(table, WM_KEYDOWN, VK_F5, 0);
    wait_until_shown(target);
    EXPECT_EQ(cell(table, {0, 1}), L"100");
    EXPECT_EQ(target.engine.captures, 3U);
}

TEST(main_window, scrolls_and_updates_the_row_order_while_paused)
{
    constexpr std::uint32_t last = 100;
    constexpr std::int64_t ticks = 2'500'000;
    collected_snapshot before;
    for (const auto pid : std::views::iota(1U, last + 1))
    {
        before.rows.push_back(process(pid, "a", 0));
    }
    auto after = before;
    after.rows.back().user_time = ticks;
    stepped_window target{.engine = {.results = vector_of<collection_result>({before, before, after})}};
    clear_key_state();
    run_with(target.window, [&target](HWND window) { use_paused_table(target, window); });
}
