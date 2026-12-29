#define UNICODE
#include <windows.h>
#include <cstdio>
#include <initializer_list>
#pragma comment(lib,"user32")
#pragma comment(lib,"gdi32")
int CALLBACK e(const LOGFONT*f,const TEXTMETRIC*,DWORD,LPARAM){printf("  family '%ls' style '%ls'\n",f->lfFaceName,((ENUMLOGFONTEX*)f)->elfStyle);return 1;}
int main(){SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);HDC dc=CreateCompatibleDC(0);
 NONCLIENTMETRICS n{sizeof n};SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS,sizeof n,&n,0,96);printf("message font '%ls' height %ld at 96 dpi\n",n.lfMessageFont.lfFaceName,n.lfMessageFont.lfHeight);
 for(const wchar_t*f:{(const wchar_t*)L"Segoe UI",L"Segoe UI Variable",L"Segoe UI Variable Text",L"Segoe UI Variable Small",L"Cascadia Code",L"Cascadia Mono",L"Segoe Fluent Icons"}){
  LOGFONT l{};wcscpy_s(l.lfFaceName,f);l.lfCharSet=DEFAULT_CHARSET;printf("%ls\n",f);EnumFontFamiliesEx(dc,&l,(FONTENUMPROC)e,0,0);
  for(int px:{12,18,24}){l.lfHeight=-px;l.lfQuality=5;l.lfWeight=400;auto h=CreateFontIndirect(&l);SelectObject(dc,h);wchar_t g[64];GetTextFace(dc,64,g);int w[10];GetCharWidth32(dc,'0','9',w);bool same=true;for(int x:w)same&=x==w[0];TEXTMETRIC t;GetTextMetrics(dc,&t);SIZE s;GetTextExtentPoint32(dc,L"Working Set (MiB) 1,204.5",25,&s);printf("  %dpx got '%ls' digits %s (%d) line height %ld sample width %ld\n",px,g,same?"equal":"DIFFER",w[0],t.tmHeight,s.cx);}}}
