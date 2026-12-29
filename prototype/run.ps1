#Requires -Version 7.6
# PROTOTYPE. Builds the release configuration and opens the live table: ./prototype/run.ps1 [--variant=B]
$root = Split-Path $PSScriptRoot
Push-Location $root
try {
    $vsWhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
    $visualStudio = & $vsWhere -latest -prerelease -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    Import-Module "$visualStudio/Common7/Tools/Microsoft.VisualStudio.DevShell.dll"
    Enter-VsDevShell -VsInstallPath $visualStudio -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null
    $env:VCPKG_ROOT ??= "$visualStudio/VC/vcpkg"
    # Visual Studio can ship an older CMake than the project needs.
    $localCMake = "$env:LOCALAPPDATA/Programs/ProcessScope-CMake-4.5.0/bin"
    if (Test-Path $localCMake) { $env:PATH = "$localCMake;$env:PATH" }
    cmake --preset x64-release | Out-Null
    cmake --build --preset x64-release --target LiveTablePrototype
    if ($LASTEXITCODE -ne 0) { throw 'The prototype did not build.' }
    & "$root/out/build/x64-release/LiveTablePrototype.exe" @args
}
finally { Pop-Location }
