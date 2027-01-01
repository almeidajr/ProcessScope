#Requires -Version 7.6

$visualStudioPath = & "$PSScriptRoot/Get-VisualStudioPath.ps1"
$clangFormatPath = (Get-Command -Name "$visualStudioPath/VC/Tools/Llvm/x64/bin/clang-format.exe" -CommandType Application -ErrorAction Stop).Source
Write-Information ((& $clangFormatPath --version) -replace ' \(.*') -Tags ToolVersion -InformationAction Continue

$sourceFiles = @(& "$PSScriptRoot/Get-WorkingFile.ps1" '*.cpp', '*.c', '*.cc', '*.cxx', '*.h', '*.hpp', '*.hh', '*.hxx', '*.ixx', '*.cppm', '*.inl')
if ($sourceFiles.Count -gt 0) {
    $findings = @(& $clangFormatPath --dry-run --Werror -- @sourceFiles 2>&1 | ForEach-Object ToString)
    if ($LASTEXITCODE -ne 0) {
        $findings
        $badFiles = @($findings | ForEach-Object { if ($_ -match '^(.+?):\d+:\d+: error: ') { "'$($Matches[1])'" } } | Select-Object -Unique)
        if ($badFiles.Count -gt 0) {
            "To fix the formatting, run: & '$clangFormatPath' -i -- $badFiles"
        }
        throw 'clang-format did not pass.'
    }
}
