#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <uiautomation.h>
#include <cstdio>
#include <thread>
#include <atomic>
#include <string>
#pragma comment(lib,"user32")
#pragma comment(lib,"gdi32")
#pragma comment(lib,"ole32")
#pragma comment(lib,"oleaut32")
#pragma comment(lib,"comctl32")
#pragma comment(lib,"uxtheme")
#pragma comment(lib,"dwmapi")
#pragma comment(lib,"gdiplus")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
bool d; HBRUSH bg; HFONT font; int S(int v){return v*3/2;}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
 if(m==WM_ERASEBKGND){RECT r;GetClientRect(h,&r);FillRect((HDC)w,&r,bg);return 1;}
 if(m==WM_CTLCOLORBTN||m==WM_CTLCOLORSTATIC){SetTextColor((HDC)w,d?RGB(255,255,255):0);SetBkMode((HDC)w,TRANSPARENT);return (LRESULT)bg;}
 return DefWindowProc(h,m,w,l);}
void pump(int n=30){MSG m;for(int i=0;i<n;i++){while(PeekMessage(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessage(&m);}Sleep(10);}}
void shot(HWND h,const wchar_t*f){RECT r;GetWindowRect(h,&r);int W=r.right-r.left,H=r.bottom-r.top;auto s=GetDC(0);auto dc=CreateCompatibleDC(s);auto b=CreateCompatibleBitmap(s,W,H);SelectObject(dc,b);PrintWindow(h,dc,2);CLSID png;CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}",&png);Gdiplus::Bitmap(b,nullptr).Save(f,&png);}
HWND btn(HWND p,const wchar_t*t,DWORD s,int x,int y,int w,const wchar_t*th){auto b=CreateWindow(L"BUTTON",t,WS_CHILD|WS_VISIBLE|WS_TABSTOP|s,S(x),S(y),S(w),S(32),p,0,0,0);SendMessage(b,WM_SETFONT,(WPARAM)font,0);SetWindowTheme(b,th,0);
 if((s&0xF)==BS_SPLITBUTTON){BUTTON_SPLITINFO i{BCSIF_STYLE};i.uSplitStyle=BCSS_NOSPLIT;SendMessage(b,BCM_SETSPLITINFO,0,(LPARAM)&i);}return b;}
void uia(HWND*b,int n,std::atomic<bool>*done){CoInitializeEx(0,COINIT_MULTITHREADED);IUIAutomation*a=0;CoCreateInstance(__uuidof(CUIAutomation8),0,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&a));
 for(int i=0;i<n;i++){IUIAutomationElement*e=0;if(FAILED(a->ElementFromHandle(b[i],&e))){puts("fail");continue;}BSTR nm=0,ak=0,ac=0;CONTROLTYPEID ct=0;e->get_CurrentName(&nm);e->get_CurrentAccessKey(&ak);e->get_CurrentAcceleratorKey(&ac);e->get_CurrentControlType(&ct);
  printf("name='%ls' type=%d accesskey='%ls' accelerator='%ls' patterns:",nm?nm:L"",ct,ak?ak:L"",ac?ac:L"");
  struct{int id;const char*n;}ps[]={{UIA_InvokePatternId,"Invoke"},{UIA_TogglePatternId,"Toggle"},{UIA_ExpandCollapsePatternId,"ExpandCollapse"},{UIA_ValuePatternId,"Value"}};for(auto&q:ps){IUnknown*u=0;e->GetCurrentPattern(q.id,&u);if(u)printf(" %s",q.n);}puts("");}
 *done=true;}
int main(){SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);ULONG_PTR tk;Gdiplus::GdiplusStartupInput gi;Gdiplus::GdiplusStartup(&tk,&gi,0);
 INITCOMMONCONTROLSEX ic{sizeof ic,ICC_STANDARD_CLASSES};InitCommonControlsEx(&ic);
 font=CreateFont(-S(14),0,0,0,400,0,0,0,1,0,0,5,0,L"Segoe UI Variable Text");
 WNDCLASS wc{};wc.lpfnWndProc=proc;wc.lpszClassName=L"bar";RegisterClass(&wc);
 for(int k=0;k<2;k++){d=k;bg=CreateSolidBrush(d?RGB(32,32,32):RGB(255,255,255));
  auto h=CreateWindowEx(WS_EX_NOACTIVATE,L"bar",L"ProcessScope",WS_OVERLAPPEDWINDOW,-6000,0,S(620),S(270),0,0,0,0);BOOL on=d;DwmSetWindowAttribute(h,20,&on,4);
  const wchar_t*th[]={d?L"DarkMode_Explorer":L"Explorer",d?L"DarkMode_DarkTheme":L"Explorer"};HWND a[8];int n=0;
  for(int r=0;r<2;r++){int y=8+r*112;
   a[n++]=btn(h,L"&Pause",BS_PUSHBUTTON,8,y,96,th[r]);a[n++]=btn(h,L"&Interval: 1 second",BS_SPLITBUTTON,112,y,180,th[r]);
   auto hot=btn(h,L"Hot",BS_PUSHBUTTON,300,y,90,th[r]);auto dn=btn(h,L"Pressed",BS_PUSHBUTTON,398,y,90,th[r]);SendMessage(dn,BM_SETSTATE,TRUE,0);(void)hot;
   a[n++]=btn(h,L"Pause",BS_AUTOCHECKBOX|BS_PUSHLIKE,8,y+44,96,th[r]);SendMessage(a[n-1],BM_SETCHECK,1,0);
   auto f=btn(h,L"&Resume",BS_PUSHBUTTON,112,y+44,96,th[r]);if(r==0)a[7]=f;else a[6]=f;}
  SendMessage(h,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS|UISF_HIDEACCEL),0);
  ShowWindow(h,SW_SHOWNOACTIVATE);pump();
  SetFocus(a[7]);pump();shot(h,d?L"dark-row1focus.png":L"light-row1focus.png");SetFocus(a[6]);pump();shot(h,d?L"dark-row2focus.png":L"light-row2focus.png");
  if(!k){std::atomic<bool> done=false;std::thread t(uia,a,3,&done);while(!done)pump(1);t.join();}
  DestroyWindow(h);}
}
