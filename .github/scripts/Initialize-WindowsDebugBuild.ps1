#Requires -Version 7.6

$vsWherePath = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
if (-not (Test-Path -LiteralPath $vsWherePath -PathType Leaf)) {
    throw 'Could not find vswhere.exe. Install Visual Studio with the Desktop development with C++ workload.'
}

$visualStudioPath = & $vsWherePath -latest -prerelease -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ($LASTEXITCODE -ne 0 -or -not $visualStudioPath) {
    throw 'Could not find a Visual Studio installation with the x64 C++ tools.'
}

Import-Module "$visualStudioPath/Common7/Tools/Microsoft.VisualStudio.DevShell.dll" -ErrorAction Stop
Enter-VsDevShell -VsInstallPath $visualStudioPath -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' -ErrorAction Stop
if (-not $env:VCPKG_ROOT) {
    $env:VCPKG_ROOT = $env:VCPKG_INSTALLATION_ROOT ?? "$visualStudioPath/VC/vcpkg"
}

cmake --preset x64-debug
if ($LASTEXITCODE -ne 0) {
    throw 'Could not configure Windows x64 Debug.'
}
