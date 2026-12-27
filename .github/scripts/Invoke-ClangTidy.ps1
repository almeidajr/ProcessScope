#Requires -Version 7.6

param(
    [string]$ClangTidy = 'clang-tidy'
)

$buildDirectory = 'out/build/x64-debug'
$compilationDatabasePath = "$buildDirectory/compile_commands.json"
$repositoryRoot = $PWD.Path
$firstPartyPattern = '(src|tests)[\\/]'
$compilationDatabase = Get-Content -LiteralPath $compilationDatabasePath -Raw -ErrorAction Stop | ConvertFrom-Json
$translationUnits = @(
    $compilationDatabase | ForEach-Object { [IO.Path]::GetFullPath($_.file, $_.directory) } |
        Where-Object { [IO.Path]::GetRelativePath($repositoryRoot, $_) -match "^$firstPartyPattern" } |
        Sort-Object -Unique
)
if ($translationUnits.Count -eq 0) {
    throw 'No ProcessScope sources in the Windows x64 Debug compilation database.'
}

$headerRootPattern = ($repositoryRoot -split '[\\/]' | ForEach-Object { [regex]::Escape($_) }) -join '[\\/]'
Write-Information "Analyzing $($translationUnits.Count) translation unit(s) using $compilationDatabasePath" -InformationAction Continue
foreach ($translationUnit in $translationUnits) {
    Write-Information $translationUnit -InformationAction Continue
}

# This clang-cl version needs the Clang spelling to analyze in C++23 mode.
& $ClangTidy -p $buildDirectory '--removed-arg=-std:c++23' '--extra-arg=/clang:-std=c++23' `
    "--header-filter=^($headerRootPattern[\\/])?$firstPartyPattern" @translationUnits
if ($LASTEXITCODE -ne 0) {
    throw 'clang-tidy failed. See the diagnostics above.'
}
