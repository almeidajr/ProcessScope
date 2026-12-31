// Before the other headers, so that they define PROPID_ACC_NAME. No library contains it.
#include <initguid.h> // IWYU pragma: keep

// UIAutomationCore.h does not include what it needs.
#include <Windows.h>

#include <Unknwnbase.h>

#include "accessibility.h"
#include "window_helpers.h"

#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>
#include <oaidl.h>
#include <oleacc.h>
#include <oleauto.h>
#include <propvarutil.h>
#include <string_view>
#include <strsafe.h>
#include <wil/com.h>
#include <wil/resource.h>
#include <wil/result_macros.h>
#include <wrl/implements.h>
#include <wtypesbase.h>

static constexpr auto client = static_cast<DWORD>(OBJID_CLIENT);

accessibility::accessibility()
    : properties{wil::CoCreateInstance<CAccPropServices, IAccPropServices>(CLSCTX_INPROC_SERVER)}
{
}

accessibility::~accessibility()
{
    for (auto* const control : controls)
    {
        properties->ClearHwndProps(control, client, CHILDID_SELF, &PROPID_ACC_NAME, 1);
        properties->ClearHwndProps(control, client, CHILDID_SELF, &LiveSetting_Property_GUID, 1);
    }
}

void accessibility::set_name(HWND control, std::string_view name)
{
    controls.insert(control);
    THROW_IF_FAILED(properties->SetHwndPropStr(control, client, CHILDID_SELF, PROPID_ACC_NAME, to_utf16(name).c_str()));
}

void accessibility::make_live_region(HWND control)
{
    controls.insert(control);
    VARIANT polite{};
    THROW_IF_FAILED(InitVariantFromInt32(Polite, &polite));
    THROW_IF_FAILED(properties->SetHwndProp(control, client, CHILDID_SELF, LiveSetting_Property_GUID, polite));
}

void accessibility::report_new_text(HWND live_region)
{
    NotifyWinEvent(EVENT_OBJECT_LIVEREGIONCHANGED, live_region, OBJID_CLIENT, CHILDID_SELF);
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

void accessibility::announce(HWND window, std::string_view text)
{
    const auto source = Microsoft::WRL::Make<event_source>(window);
    THROW_IF_NULL_ALLOC(source);
    // The window works without the announcement.
    LOG_IF_FAILED(UiaRaiseNotificationEvent(
        source.Get(), NotificationKind_ActionCompleted, NotificationProcessing_MostRecent,
        wil::make_bstr(to_utf16(text).c_str()).get(), wil::make_bstr(L"ProcessFilter").get()));
}
