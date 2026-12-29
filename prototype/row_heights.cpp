#define UNICODE
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <cstdio>
#pragma comment(lib,"user32")
#pragma comment(lib,"gdi32")
#pragma comment(lib,"comctl32")
#pragma comment(lib,"uxtheme")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
int main(){SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);printf("system dpi %u\n",GetDpiForSystem());
 INITCOMMONCONTROLSEX ic{sizeof ic,ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&ic);
 struct{const wchar_t*f;int px;}k[]={{L"Segoe UI",12},{L"Segoe UI Variable Small",12},{L"Segoe UI Variable Text",14},{L"Cascadia Code",12},{L"Cascadia Code",13},{L"Cascadia Code",14}};
 for(auto&x:k){auto h=CreateWindowEx(0,WC_LISTVIEW,L"",WS_POPUP|LVS_REPORT,-9000,0,900,700,0,0,0,0);SetWindowTheme(h,L"Explorer",0);
  auto f=CreateFont(-x.px,0,0,0,400,0,0,0,1,0,0,5,0,x.f);SendMessage(h,WM_SETFONT,(WPARAM)f,0);LVCOLUMN c{LVCF_WIDTH};c.cx=100;ListView_InsertColumn(h,0,&c);LVITEM i{LVIF_TEXT};wchar_t t[]=L"x";i.pszText=t;ListView_InsertItem(h,&i);RECT r;ListView_GetItemRect(h,0,&r,LVIR_BOUNDS);RECT hr;GetClientRect(ListView_GetHeader(h),&hr);
  printf("%-26ls %dpx row %ld header %ld\n",x.f,x.px,r.bottom-r.top,hr.bottom);DestroyWindow(h);}}
