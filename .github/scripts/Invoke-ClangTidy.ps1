#Requires -Version 7.6

param(
    [string]$ClangTidy = 'clang-tidy',
    # Skips the slow clang-analyzer-* checks.
    [switch]$Quick
)

$clangTidyPath = (Get-Command -Name $ClangTidy -CommandType Application -ErrorAction Stop).Source
Write-Information "clang-tidy $((& $clangTidyPath --version | Select-String 'version').Line.Trim())" -Tags ToolVersion -InformationAction Continue
$buildDirectory = 'out/build/x64-debug'
$compilationDatabasePath = "$buildDirectory/compile_commands.json"
$repositoryRoot = $PWD.Path
$firstPartyPattern = '(src|tests)[\\/]'
$compilationDatabase = Get-Content -LiteralPath $compilationDatabasePath -Raw -ErrorAction Stop | ConvertFrom-Json
$translationUnits = @(
    $compilationDatabase | ForEach-Object { [IO.Path]::GetFullPath($_.file, $_.directory) } |
        Where-Object { [IO.Path]::GetRelativePath($repositoryRoot, $_) -match "^$firstPartyPattern" } |
        Sort-Object -Unique |
        Sort-Object { (Get-Item -LiteralPath $_ -ErrorAction Stop).Length } -Descending
)
if ($translationUnits.Count -eq 0) {
    throw 'No ProcessScope sources in the Windows x64 Debug compilation database.'
}

$headerRootPattern = ($repositoryRoot -split '[\\/]' | ForEach-Object { [regex]::Escape($_) }) -join '[\\/]'
# This clang-cl version needs the Clang spelling to analyze in C++23 mode.
$commonArguments = '-p', $buildDirectory, '--quiet', '--removed-arg=-std:c++23', '--extra-arg=/clang:-std=c++23',
"--header-filter=^($headerRootPattern[\\/])?$firstPartyPattern"
# The analyzer ignores these settings in CheckOptions.
$analyzerSetting = '--extra-arg=-Xclang', '--extra-arg=-analyzer-config', '--extra-arg=-Xclang'
$passes = if ($Quick) {
    @{ Name = 'quick'; Arguments = @('--checks=-clang-analyzer-*') }
}
else {
    # Each analyzer setting finds bugs that the other one misses.
    @{ Name = 'all checks'; Arguments = $analyzerSetting + '--extra-arg=max-nodes=75000' }
    @{ Name = 'analyzer only'; Arguments = @('--checks=-*,clang-analyzer-*') + $analyzerSetting + '--extra-arg=c++-stdlib-inlining=false' }
}
$runs = foreach ($translationUnit in $translationUnits) {
    foreach ($pass in $passes) {
        @{ Name = "$([IO.Path]::GetRelativePath($repositoryRoot, $translationUnit)) ($($pass.Name))"; Arguments = $commonArguments + $pass.Arguments + $translationUnit }
    }
}

# Leaves some processors free on a large PC.
$processLimit = [Math]::Min(12, [Environment]::ProcessorCount)
Write-Information "Analyzing $($translationUnits.Count) translation unit(s) using $compilationDatabasePath" -InformationAction Continue
$failedRuns = @(
    $runs | ForEach-Object -ThrottleLimit $processLimit -Parallel {
        $arguments = $_.Arguments
        try {
            $output = & $using:clangTidyPath @arguments 2>&1
            $exitCode = $LASTEXITCODE
        }
        catch {
            # A clang-tidy that cannot start leaves the exit code of an earlier run in $LASTEXITCODE.
            $output = $_
            $exitCode = 'none'
        }
        @{ Name = $_.Name; ExitCode = $exitCode; Output = $output -join "`n" }
    } | ForEach-Object {
        Write-Information $_.Name -InformationAction Continue
        if ($_.ExitCode -ne 0) { $_ }
    }
)
if ($failedRuns.Count -gt 0) {
    # Both passes, and every file that includes a header, can report the same finding.
    $failedRuns.Output -split '(?m)^(?=\S.*: (?:error|warning): )' | ForEach-Object Trim | Where-Object Length | Select-Object -Unique
    $failedRuns | ForEach-Object { "clang-tidy exited with code $($_.ExitCode) for $($_.Name)" }
    throw 'clang-tidy failed. See the diagnostics above.'
}
