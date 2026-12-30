#include <windows.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <system_error>
#include <cstdio>
#include <string>
int main(){
  INITCOMMONCONTROLSEX i{sizeof i, ICC_LISTVIEW_CLASSES}; InitCommonControlsEx(&i);
  auto h=GetModuleHandleW(L"comctl32.dll"); auto f=(DLLGETVERSIONPROC)GetProcAddress(h,"DllGetVersion"); DLLVERSIONINFO v{sizeof v}; f(&v);
  HICON ic=nullptr; HRESULT hr=0; auto lim=(HRESULT(WINAPI*)(HINSTANCE,PCWSTR,int,int,HICON*))GetProcAddress(h,"LoadIconWithScaleDown");
  if(lim) hr=lim(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(1),20,20,&ic);
  printf("comctl32 %lu.%lu acp %u dpi-pmv2 %d icon-api %d hr %08lx\n",v.dwMajorVersion,v.dwMinorVersion,GetACP(),AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(),DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2),lim!=nullptr,hr);
  // name with a non-ASCII path: does the ANSI error text come out as UTF-8?
  char buf[64]{}; WideCharToMultiByte(CP_ACP,0,L"n\u00e3o",-1,buf,64,nullptr,nullptr);
  for(char*p=buf;*p;++p) printf("%02x ",(unsigned char)*p); puts("");
  std::string s=std::system_category().message(5); printf("%s | ui lang %x\n",s.c_str(),GetUserDefaultUILanguage());
  LANGID langs[]={0x416,0x407,0x409}; for(auto l:langs){ char m[256]{}; DWORD n=FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,5,l,m,256,nullptr); printf("lang %x: %lu bytes:",l,n); for(DWORD k=0;k<n&&k<14;++k) printf(" %02x",(unsigned char)m[k]); puts(""); }
}
