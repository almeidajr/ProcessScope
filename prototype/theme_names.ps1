Add-Type -TypeDefinition @'
using System; using System.Runtime.InteropServices;
public static class U {
 [DllImport("uxtheme.dll",CharSet=CharSet.Unicode)] public static extern IntPtr OpenThemeData(IntPtr h,string c);
 [DllImport("uxtheme.dll")] public static extern int GetThemeColor(IntPtr t,int p,int s,int prop,out uint c);
 [DllImport("uxtheme.dll")] public static extern int CloseThemeData(IntPtr t);
 [DllImport("uxtheme.dll")] public static extern int DrawThemeBackground(IntPtr t,IntPtr dc,int p,int s,ref RECT r,IntPtr clip);
 [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc,int x,int y);
 [StructLayout(LayoutKind.Sequential)] public struct RECT{public int l,t,r,b;}
}
'@
Add-Type -AssemblyName System.Drawing
# class, part, normal state
$targets = @(@('Header',1,1),@('ListView',1,3),@('ListView',1,5),@('Status',1,0),@('Button',1,1),@('Combobox',5,1),@('Toolbar',1,2),@('ScrollBar',3,1),@('Menu',9,0),@('Tooltip',1,1))
foreach ($prefix in '', 'Explorer::','DarkMode_Explorer::','DarkMode_ItemsView::','DarkMode_CFD::','DarkMode_DarkTheme::','DarkMode_Bogus::') {
 foreach ($x in $targets) {
  $h=[U]::OpenThemeData([IntPtr]::Zero,$prefix+$x[0])
  if ($h -eq [IntPtr]::Zero) { "$prefix$($x[0]) part $($x[1]) state $($x[2]): NO HANDLE"; continue }
  $c=0; $hr=[U]::GetThemeColor($h,$x[1],$x[2],3803,[ref]$c)
  $b=New-Object Drawing.Bitmap 60,30; $g=[Drawing.Graphics]::FromImage($b); $g.Clear([Drawing.Color]::Magenta); $dc=$g.GetHdc()
  $r=New-Object U+RECT; $r.r=60;$r.b=30
  $d=[U]::DrawThemeBackground($h,$dc,$x[1],$x[2],[ref]$r,[IntPtr]::Zero); $p=[U]::GetPixel($dc,30,12); $g.ReleaseHdc($dc)
  # COLORREF is BGR
  $f={param($v) '#{0:X2}{1:X2}{2:X2}' -f ($v -band 255),(($v -shr 8) -band 255),(($v -shr 16) -band 255)}
  "$prefix$($x[0]) part $($x[1]) state $($x[2]): fill $(& $f $p) text $(if($hr -eq 0){& $f $c}else{'none'})"
  [void][U]::CloseThemeData($h)
 }
}
