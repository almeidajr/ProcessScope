#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <vssym32.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <cstdio>
#include <cmath>
#include <string>
#pragma comment(lib,"user32") 
#pragma comment(lib,"gdi32")
#pragma comment(lib,"ole32")
#pragma comment(lib,"comctl32")
#pragma comment(lib,"uxtheme")
#pragma comment(lib,"dwmapi")
#pragma comment(lib,"gdiplus")
#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
constexpr COLORREF C(unsigned v){return RGB(v>>16&255,v>>8&255,v&255);}
struct bar{COLORREF bg,icon;};
struct pal{COLORREF win,text,nbg,ebg,etext,sel,selt,usel,uselt;bar warn,err,ok;};
pal light{C(0xFFFFFF),C(0x000000),C(0xDDF4DD),C(0xFAE2E2),C(0x5F5F5F),C(0x0067C0),C(0xFFFFFF),C(0xCFCFCF),C(0x000000),{C(0xFFF4CE),C(0x9D5D00)},{C(0xFDE7E9),C(0xC42B1C)},{C(0xDFF6DD),C(0x0F7B0F)}};
pal dark {C(0x202020),C(0xFFFFFF),C(0x1E4226),C(0x4C2629),C(0xB8B8B8),C(0x0F5A9E),C(0xFFFFFF),C(0x505050),C(0xFFFFFF),{C(0x433519),C(0xFCE100)},{C(0x442726),C(0xFF99A4)},{C(0x2B3D1B),C(0x6CCB5F)}};
bool d; pal* p; int mode,foc; HFONT font,icons,mono; HWND list,status; 
double lum(COLORREF c){auto f=[](int v){double s=v/255.0;return s<=.04045?s/12.92:pow((s+.055)/1.055,2.4);};return .2126*f(GetRValue(c))+.7152*f(GetGValue(c))+.0722*f(GetBValue(c));}
double cr(COLORREF a,COLORREF b){double x=lum(a),y=lum(b);if(x<y)std::swap(x,y);return (x+.05)/(y+.05);}
LRESULT CALLBACK sub(HWND h,UINT m,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR){
 if(m==WM_NOTIFY&&d){auto n=(NMHDR*)l;if(n->code==NM_CUSTOMDRAW&&n->hwndFrom==ListView_GetHeader(h)){auto c=(NMCUSTOMDRAW*)l;if(c->dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;if(c->dwDrawStage==CDDS_ITEMPREPAINT){SetTextColor(c->hdc,C(0xFFFFFF));return CDRF_DODEFAULT;}}}
 return DefSubclassProc(h,m,w,l);}
LRESULT CALLBACK proc(HWND h,UINT m,WPARAM w,LPARAM l){
 if(m==WM_NOTIFY){auto n=(NMHDR*)l;if(n->hwndFrom==list&&n->code==NM_CUSTOMDRAW){auto c=(NMLVCUSTOMDRAW*)l;
  if(c->nmcd.dwDrawStage==CDDS_PREPAINT)return CDRF_NOTIFYITEMDRAW;
  if(c->nmcd.dwDrawStage==CDDS_ITEMPOSTPAINT){RECT r;ListView_GetItemRect(list,(int)c->nmcd.dwItemSpec,&r,LVIR_BOUNDS);auto b=CreateSolidBrush(d?C(0x9A9A9A):C(0x767676));FrameRect(c->nmcd.hdc,&r,b);DeleteObject(b);return CDRF_DODEFAULT;} if(c->nmcd.dwDrawStage==(CDDS_ITEMPREPAINT|CDDS_SUBITEM)){SelectObject(c->nmcd.hdc,c->iSubItem?mono:font);return CDRF_NEWFONT;} if(c->nmcd.dwDrawStage==CDDS_ITEMPREPAINT){int i=(int)c->nmcd.dwItemSpec;c->clrText=p->text;c->clrTextBk=p->win;
   if(i==1)c->clrTextBk=p->nbg; if(i==2){c->clrTextBk=p->ebg;c->clrText=p->etext;}
   
   if(mode==3)return CDRF_NOTIFYSUBITEMDRAW| CDRF_NEWFONT|(ListView_GetItemState(list,i,LVIS_SELECTED)&&GetFocus()!=list?CDRF_NOTIFYPOSTPAINT:0); if(mode&&ListView_GetItemState(list,i,LVIS_SELECTED)){bool f=GetFocus()==list;c->clrTextBk=f?p->sel:p->usel;c->clrText=f?p->selt:p->uselt;c->nmcd.uItemState&=~(CDIS_SELECTED|(mode>1?CDIS_FOCUS|CDIS_HOT:0));}
   return CDRF_NEWFONT;}}}
 if(m==WM_ERASEBKGND){RECT r;GetClientRect(h,&r);auto b=CreateSolidBrush(p->win);FillRect((HDC)w,&r,b);DeleteObject(b);return 1;}
 if(m==WM_PAINT){PAINTSTRUCT s;auto dc=BeginPaint(h,&s);
  struct{bar b;const wchar_t*g;const wchar_t*t;}k[]={{p->warn,L"\uE7BA",L"CPU Usage and memory are unavailable. Cause: access denied (error 5)."},{p->err,L"\uEA39",L"Could not read the process list. The table shows processes from 14:03:12. Causes: ..."},{p->ok,L"\uE930",L"Monitoring has recovered."},{p->err,L"\uEA39",L"Monitoring has stopped because of an error. Resume to try again. Cause: ..."}};
  int y=330;SetBkMode(dc,TRANSPARENT);for(auto&e:k){RECT r{0,y,1000,y+44};auto b=CreateSolidBrush(e.b.bg);FillRect(dc,&r,b);DeleteObject(b);
   SelectObject(dc,icons);SetTextColor(dc,e.b.icon);RECT ri{14,y,50,y+44};DrawText(dc,e.g,1,&ri,DT_SINGLELINE|DT_VCENTER);
   SelectObject(dc,font);SetTextColor(dc,p->text);RECT rt{52,y,1000,y+44};DrawText(dc,e.t,-1,&rt,DT_SINGLELINE|DT_VCENTER);y+=50;}
  EndPaint(h,&s);return 0;}
 return DefWindowProc(h,m,w,l);}
void pump(){MSG m;for(int i=0;i<30;i++){while(PeekMessage(&m,0,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessage(&m);}Sleep(10);}}
void shot(HWND h,const wchar_t*f){RECT r;GetWindowRect(h,&r);int W=r.right-r.left,H=r.bottom-r.top;auto s=GetDC(0);auto dc=CreateCompatibleDC(s);auto b=CreateCompatibleBitmap(s,W,H);SelectObject(dc,b);PrintWindow(h,dc,2);CLSID png;CLSIDFromString(L"{557CF406-1A04-11D3-9A73-0000F81EF32E}",&png);Gdiplus::Bitmap(b,nullptr).Save(f,&png);}
void menu(const char*t){auto th=OpenThemeData(list,L"Menu");HDC s=GetDC(0),dc=CreateCompatibleDC(s);auto b=CreateCompatibleBitmap(s,60,30);SelectObject(dc,b);RECT r{0,0,60,30};DrawThemeBackground(th,dc,MENU_POPUPBACKGROUND,0,&r,0);COLORREF c=0;HRESULT hr=GetThemeColor(th,MENU_POPUPITEM,MPI_NORMAL,TMT_TEXTCOLOR,&c);auto q=GetPixel(dc,30,15);printf("%-40s menu background #%02X%02X%02X text %s#%02X%02X%02X\n",t,GetRValue(q),GetGValue(q),GetBValue(q),hr?"none ":"",GetRValue(c),GetGValue(c),GetBValue(c));CloseThemeData(th);}
int wmain(int ac,wchar_t**av){mode=_wtoi(av[1]);foc=_wtoi(av[2]);std::wstring sfx=std::wstring(L"-")+av[1]+av[2]+L"-B.png";SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);ULONG_PTR tk;Gdiplus::GdiplusStartupInput gi;Gdiplus::GdiplusStartup(&tk,&gi,0);
 INITCOMMONCONTROLSEX ic{sizeof ic,ICC_LISTVIEW_CLASSES|ICC_BAR_CLASSES};InitCommonControlsEx(&ic);
 font=CreateFont(-20,0,0,0,400,0,0,0,1,0,0,5,0,L"Segoe UI Variable Text");mono=CreateFont(-20,0,0,0,400,0,0,0,1,0,0,5,0,L"Cascadia Code");icons=CreateFont(-24,0,0,0,400,0,0,0,1,0,0,5,0,L"Segoe Fluent Icons");
 WNDCLASS wc{};wc.lpfnWndProc=proc;wc.lpszClassName=L"look";RegisterClass(&wc);
 for(int k=0;k<2;k++){d=k;p=d?&dark:&light;
  auto h=CreateWindowEx(WS_EX_NOACTIVATE,L"look",L"ProcessScope",WS_OVERLAPPEDWINDOW,-6000,0,1000,620,0,0,0,0);BOOL on=d;DwmSetWindowAttribute(h,20,&on,4);
  list=CreateWindow(WC_LISTVIEW,L"",WS_CHILD|WS_VISIBLE|WS_VSCROLL|LVS_REPORT|LVS_SHOWSELALWAYS|LVS_SINGLESEL,0,0,980,320,h,0,0,0);SendMessage(list,WM_SETFONT,(WPARAM)font,0);
  status=CreateWindow(STATUSCLASSNAME,L"352 processes, last observation 14:03:12",WS_CHILD|WS_VISIBLE,0,0,0,0,h,0,0,0);SendMessage(status,WM_SETFONT,(WPARAM)font,0);
  SetWindowTheme(list,d?L"DarkMode_Explorer":L"Explorer",0);if(d){SetWindowTheme(ListView_GetHeader(list),L"DarkMode_DarkTheme",0);SetWindowTheme(status,L"DarkMode_DarkTheme",0);}
  SetWindowSubclass(list,sub,1,0);ListView_SetExtendedListViewStyle(list,LVS_EX_FULLROWSELECT|LVS_EX_DOUBLEBUFFER);ListView_SetBkColor(list,p->win);ListView_SetTextColor(list,p->text);ListView_SetTextBkColor(list,p->win);
  const wchar_t*cn[]={L"Name",L"PID",L"CPU",L"Working Set (MiB)",L"Private Bytes (MiB)"};int cw[]={380,90,90,190,200};for(int i=0;i<5;i++){LVCOLUMN c{LVCF_TEXT|LVCF_WIDTH|LVCF_FMT};c.pszText=(LPWSTR)cn[i];c.cx=cw[i];c.fmt=i<2?LVCFMT_LEFT:LVCFMT_RIGHT;ListView_InsertColumn(list,i,&c);}
  const wchar_t*rows[][5]={{L"devenv.exe",L"18244",L"6.2%",L"1,204.5",L"980.1"},{L"cl.exe (new)",L"9120",L"3.1%",L"212.0",L"188.4"},{L"link.exe (ended)",L"7788",L"",L"",L""},{L"explorer.exe",L"6012",L"0.4%",L"210.7",L"145.9"},{L"conhost.exe",L"5120",L"0.3%",L"88.2",L"61.0"},{L"msedge.exe",L"4400",L"0.2%",L"301.9",L"220.8"},{foc?L"selected, table focused":L"selected, table not focused",L"3300",L"0.1%",L"44.6",L"30.2"}};
  for(int i=0;i<40;i++){LVITEM it{LVIF_TEXT};it.iItem=i;auto&r=rows[i<7?i:5];it.pszText=(LPWSTR)r[0];ListView_InsertItem(list,&it);for(int j=1;j<5;j++)ListView_SetItemText(list,i,j,(LPWSTR)r[j]);}
  HDITEM hi{HDI_FORMAT};Header_GetItem(ListView_GetHeader(list),2,&hi);hi.fmt|=HDF_SORTDOWN;Header_SetItem(ListView_GetHeader(list),2,&hi);
  ListView_SetItemState(list,6,LVIS_SELECTED|LVIS_FOCUSED,LVIS_SELECTED|LVIS_FOCUSED);ShowWindow(h,SW_SHOWNOACTIVATE);pump();if(foc){SetFocus(list);pump();}else{SetFocus(h);pump();}printf("focus on list %d\n",GetFocus()==list);RedrawWindow(h,0,0,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);for(int z=0;z<5;z++){pump();DwmFlush();}shot(h,((d?L"dark":L"light")+sfx).c_str());
  auto&q=*p;printf("%s: text/win %.1f new %.1f (row vs win %.2f) ended %.1f (%.2f) sel %.1f (%.2f) unfocused %.1f (%.2f) unfocused vs new %.2f vs ended %.2f\n",d?"dark":"light",cr(q.text,q.win),cr(q.text,q.nbg),cr(q.nbg,q.win),cr(q.etext,q.ebg),cr(q.ebg,q.win),cr(q.selt,q.sel),cr(q.sel,q.win),cr(q.uselt,q.usel),cr(q.usel,q.win),cr(q.usel,q.nbg),cr(q.usel,q.ebg));
  for(auto b:{q.warn,q.err,q.ok})printf("  bar text %.1f icon %.1f vs win %.2f\n",cr(q.text,b.bg),cr(b.icon,b.bg),cr(b.bg,q.win));
  if(k)break; DestroyWindow(h);}
 auto ux=GetModuleHandle(L"uxtheme");auto f133=(BOOL(WINAPI*)(HWND,BOOL))GetProcAddress(ux,MAKEINTRESOURCEA(133));auto f135=(int(WINAPI*)(int))GetProcAddress(ux,MAKEINTRESOURCEA(135));auto f136=(void(WINAPI*)())GetProcAddress(ux,MAKEINTRESOURCEA(136));
 menu("no functions");printf("135(AllowDark) returned %d\n",f135(1));menu("135 only");f136();menu("135+136");f135(3);menu("135(ForceLight)");f136();menu("135(ForceLight)+136");f135(1);f136();menu("back to AllowDark+136");f133(list,TRUE);menu("plus 133");
}
