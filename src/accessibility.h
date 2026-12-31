#pragma once
#include <Windows.h>
// WIL offers its COM types only after this header.
#include <objbase.h>

#include <oleacc.h>
#include <set>
#include <string_view>
#include <wil/com.h>
#include <wtypesbase.h>

// What the window tells screen readers in addition to the texts of its controls. Needs COM on the thread of the window.
class accessibility
{
  public:
    accessibility() = default;
    accessibility(const accessibility&) = delete;
    accessibility(accessibility&&) = delete;
    auto operator=(const accessibility&) -> accessibility& = delete;
    auto operator=(accessibility&&) -> accessibility& = delete;
    // Removes everything that it has set, so the controls must still exist.
    ~accessibility();

    // Replaces the name that screen readers take from the text of the control.
    void set_name(HWND control, std::string_view name);

    // Lets screen readers say the text of the control after each report_new_text.
    void make_live_region(HWND control);
    static void report_new_text(HWND live_region);

    // Makes screen readers say the text in place of an earlier one that they have not finished.
    static void announce(HWND window, std::string_view text);

  private:
    wil::com_ptr<IAccPropServices> properties =
        wil::CoCreateInstance<CAccPropServices, IAccPropServices>(CLSCTX_INPROC_SERVER);
    std::set<HWND> controls;
};
