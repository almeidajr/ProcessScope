#Requires -Version 7.6

$ErrorActionPreference = 'Stop'
$repositoryRoot = (Resolve-Path -LiteralPath "$PSScriptRoot/../..").Path
$compilationDatabasePath = "$repositoryRoot/out/build/x64-debug/compile_commands.json"

$files = @(& "$PSScriptRoot/Get-WorkingFile.ps1" 'src', 'tests' | Where-Object { $_ -match '\.(c|cc|cpp|cxx|cppm|ixx|h|hh|hpp|hxx)$' } | ForEach-Object { [IO.Path]::GetFullPath($_, $repositoryRoot) })
$builtFiles = Get-Content -LiteralPath $compilationDatabasePath -Raw | ConvertFrom-Json | ForEach-Object { [IO.Path]::GetFullPath($_.file, $_.directory) }
# An analyzer guesses the settings of a source file that has no entry, which gives wrong findings.
$missingFiles = @($files | Where-Object { $_ -notmatch '\.h[^.]*$' -and $_ -notin $builtFiles })
if ($missingFiles.Count -gt 0) {
    throw "These source files are not in the Windows x64 Debug compilation database. Add them to CMakeLists.txt and configure again:`n$($missingFiles -join "`n")"
}
$files
