#define UNICODE
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#pragma comment(lib,"user32")
#pragma comment(lib,"gdi32")
// each argument is one step: 133, 135=<mode>, 136, show
HWND owner;
void CALLBACK snap(HWND,UINT,UINT_PTR id,DWORD){KillTimer(owner,id);HWND m=FindWindow(L"#32768",0);DWORD pid=0;if(m)GetWindowThreadProcessId(m,&pid);
 if(m&&pid==GetCurrentProcessId()){RECT r;GetWindowRect(m,&r);int W=r.right-r.left,H=r.bottom-r.top;HDC s=GetDC(0),dc=CreateCompatibleDC(s);auto b=CreateCompatibleBitmap(s,W,H);SelectObject(dc,b);PrintWindow(m,dc,2);auto q=GetPixel(dc,W-12,H/2);printf(" menu #%02X%02X%02X",GetRValue(q),GetGValue(q),GetBValue(q));}else printf(" menu not found");EndMenu();}
int main(int c,char**v){auto ux=LoadLibrary(L"uxtheme.dll");owner=CreateWindowEx(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,-5000,0,10,10,0,0,0,0);
 for(int i=1;i<c;i++){int n=atoi(v[i]);printf(" %s",v[i]);
  if(n==133)((BOOL(WINAPI*)(HWND,BOOL))GetProcAddress(ux,MAKEINTRESOURCEA(133)))(owner,TRUE);
  else if(n==135)((int(WINAPI*)(int))GetProcAddress(ux,MAKEINTRESOURCEA(135)))(atoi(v[i]+4));
  else if(n==136)((void(WINAPI*)())GetProcAddress(ux,MAKEINTRESOURCEA(136)))();
  else{auto m=CreatePopupMenu();AppendMenu(m,0,1,L"Pause");AppendMenu(m,0,2,L"Update order");SetTimer(owner,1,150,snap);TrackPopupMenu(m,TPM_RETURNCMD|TPM_NONOTIFY,0,0,0,owner,0);DestroyMenu(m);}}
 puts("");}
