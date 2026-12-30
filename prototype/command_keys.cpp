#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <uiautomation.h>
#include <cstdio>
#include <thread>
#include <atomic>
#pragma comment(lib,"user32")
#pragma comment(lib,"ole32")
#pragma comment(lib,"comctl32")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
HWND h,pauseb,iv,list;
LRESULT CALLBACK proc(HWND w,UINT m,WPARAM p,LPARAM l){
 if(m==WM_COMMAND)printf("   WM_COMMAND id=%d code=%d\n",LOWORD(p),HIWORD(p));
 if(m==WM_CONTEXTMENU)printf("   WM_CONTEXTMENU from %s pos=%d,%d\n",(HWND)p==list?"list":"other",(short)LOWORD(l),(short)HIWORD(l));
 if(m==WM_NOTIFY){auto n=(NMHDR*)l;if(n->code==BCN_DROPDOWN)puts("   BCN_DROPDOWN");
  if(n->code==LVN_ODFINDITEMW){printf("   LVN_ODFINDITEM '%ls'\n",((NMLVFINDITEMW*)l)->lvfi.psz);return 3;}
  if(n->code==LVN_GETDISPINFOW){auto d=(NMLVDISPINFOW*)l;if(d->item.mask&LVIF_TEXT)d->item.pszText=(LPWSTR)L"x";return 0;}}
 return DefWindowProc(w,m,p,l);}
void pump(){MSG m;for(int i=0;i<15;i++){while(PeekMessage(&m,0,0,0,PM_REMOVE)){if(!IsDialogMessage(h,&m)){TranslateMessage(&m);DispatchMessage(&m);}}Sleep(10);}}
void key(const char*t,HWND f,WPARAM vk,bool alt=false){printf("%s\n",t);SetFocus(f);pump();LPARAM a=alt?1<<29:0;
 a|=MapVirtualKey((UINT)vk,0)<<16; PostMessage(f,alt?WM_SYSKEYDOWN:WM_KEYDOWN,vk,a|1);pump();PostMessage(f,alt?WM_SYSKEYUP:WM_KEYUP,vk,a|0xC0000001);pump();}
int main(){INITCOMMONCONTROLSEX ic{sizeof ic,ICC_STANDARD_CLASSES|ICC_LISTVIEW_CLASSES};InitCommonControlsEx(&ic);WNDCLASS wc{};wc.lpfnWndProc=proc;wc.lpszClassName=L"k";RegisterClass(&wc);
 h=CreateWindowEx(WS_EX_NOACTIVATE,L"k",L"",WS_OVERLAPPEDWINDOW,-6000,0,600,400,0,0,0,0);
 pauseb=CreateWindow(L"BUTTON",L"&Pause",WS_CHILD|WS_VISIBLE|WS_TABSTOP,0,0,90,32,h,(HMENU)10,0,0);
 iv=CreateWindow(L"BUTTON",L"&Interval: 1 second",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_SPLITBUTTON,100,0,180,32,h,(HMENU)11,0,0);
 BUTTON_SPLITINFO si{BCSIF_STYLE};si.uSplitStyle=BCSS_NOSPLIT;SendMessage(iv,BCM_SETSPLITINFO,0,(LPARAM)&si);
 list=CreateWindow(WC_LISTVIEW,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|LVS_REPORT|LVS_OWNERDATA|LVS_SINGLESEL|LVS_SHOWSELALWAYS,0,40,500,300,h,(HMENU)12,0,0);
 LVCOLUMN c{LVCF_TEXT|LVCF_WIDTH};c.cx=100;c.pszText=(LPWSTR)L"Name";ListView_InsertColumn(list,0,&c);ListView_SetItemCount(list,9);ShowWindow(h,SW_SHOWNOACTIVATE);pump();
 printf("focus works: %d  list dlgcode %#llx\n",(SetFocus(list),GetFocus()==list),(long long)SendMessage(list,WM_GETDLGCODE,0,0));
 key("p in list",list,'P');Sleep(1200);key("space in list",list,VK_SPACE);
 Sleep(1200);key("Alt+P in list",list,'P',true);key("Alt+I in list",list,'I',true);
 key("p on interval button",iv,'P');key("space on interval",iv,VK_SPACE);key("down on interval",iv,VK_DOWN);key("F4 on interval",iv,VK_F4);key("enter on interval",iv,VK_RETURN);
 key("esc in list",list,VK_ESCAPE);key("enter in list",list,VK_RETURN);
 key("Menu key in list",list,VK_APPS);key("tab from list",list,VK_TAB);printf("   focus now %s\n",GetFocus()==pauseb?"pause":GetFocus()==iv?"interval":"other");
 puts("mouse click on interval");PostMessage(iv,WM_LBUTTONDOWN,1,MAKELPARAM(20,10));PostMessage(iv,WM_LBUTTONUP,0,MAKELPARAM(20,10));pump();
 std::atomic<int> st=0;std::thread t([&]{CoInitializeEx(0,COINIT_MULTITHREADED);IUIAutomation*a=0;CoCreateInstance(__uuidof(CUIAutomation8),0,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&a));IUIAutomationElement*e=0;a->ElementFromHandle(iv,&e);
  IUIAutomationExpandCollapsePattern*x=0;e->GetCurrentPatternAs(UIA_ExpandCollapsePatternId,IID_PPV_ARGS(&x));puts("UIA Expand");printf("   hr %#lx\n",x?x->Expand():-1L);Sleep(300);
  IUIAutomationInvokePattern*v=0;e->GetCurrentPatternAs(UIA_InvokePatternId,IID_PPV_ARGS(&v));puts("UIA Invoke");printf("   hr %#lx\n",v?v->Invoke():-1L);Sleep(300);st=1;});
 while(!st)pump();t.join();}
