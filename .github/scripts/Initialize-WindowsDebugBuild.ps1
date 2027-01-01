#Requires -Version 7.6

$visualStudioPath = & "$PSScriptRoot/Get-VisualStudioPath.ps1"
# Each entry makes PATH longer, which fails after a few times in one session.
if ($env:VSCMD_ARG_TGT_ARCH -ne 'x64' -or $env:VSINSTALLDIR -ne "$visualStudioPath\") {
    Import-Module "$visualStudioPath/Common7/Tools/Microsoft.VisualStudio.DevShell.dll" -ErrorAction Stop
    Enter-VsDevShell -VsInstallPath $visualStudioPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' -ErrorAction Stop
}
if (-not $env:VCPKG_ROOT) {
    $env:VCPKG_ROOT = $env:VCPKG_INSTALLATION_ROOT ?? "$visualStudioPath/VC/vcpkg"
}

Write-Information "Visual Studio $env:VSCMD_VER, MSVC $env:VCToolsVersion, Windows SDK $($env:WindowsSDKVersion.TrimEnd('\'))" -Tags ToolVersion -InformationAction Continue
Write-Information @(cmake --version)[0] -Tags ToolVersion -InformationAction Continue
cmake --preset x64-debug
if ($LASTEXITCODE -ne 0) {
    throw 'Could not configure Windows x64 Debug.'
}
