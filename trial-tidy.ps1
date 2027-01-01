param([string]$Tidy, [string]$Build, [ValidateSet('today', 'two-pass')][string]$Mode, [int]$Processes)
$common = '-p', $Build, '--quiet', '--removed-arg=-std:c++23', '--extra-arg=/clang:-std=c++23', '--header-filter=.*[\\/](src|tests)[\\/].*'
$passes = if ($Mode -eq 'today') { @{ Name = 'today'; Arguments = @() } } else {
    @{ Name = 'nodes'; Arguments = '--extra-arg=-Xclang', '--extra-arg=-analyzer-config', '--extra-arg=-Xclang', '--extra-arg=max-nodes=75000' }
    @{ Name = 'inlining'; Arguments = '--checks=-*,clang-analyzer-*', '--extra-arg=-Xclang', '--extra-arg=-analyzer-config', '--extra-arg=-Xclang', '--extra-arg=c++-stdlib-inlining=false' }
}
& $Tidy --version
$files = Get-ChildItem src/*.cpp, tests/*.cpp | Sort-Object Length -Descending | ForEach-Object FullName
$work = foreach ($file in $files) { foreach ($pass in $passes) { @{ File = $file; Pass = $pass } } }
$wall = [Diagnostics.Stopwatch]::StartNew()
$rows = $work | ForEach-Object -ThrottleLimit $Processes -Parallel {
    $arguments = $using:common + $_.Pass.Arguments
    $watch = [Diagnostics.Stopwatch]::StartNew()
    $out = & $using:Tidy @arguments $_.File 2>&1
    [pscustomobject]@{ Seconds = [Math]::Round($watch.Elapsed.TotalSeconds, 1); Exit = $LASTEXITCODE; Pass = $_.Pass.Name; File = Split-Path $_.File -Leaf; Findings = @($out | Select-String ': (error|warning): ' | ForEach-Object Line) }
}
"WALL $Mode $([Math]::Round($wall.Elapsed.TotalSeconds)) s, $Processes processes, $($rows.Count) runs, sum $([Math]::Round(($rows | Measure-Object Seconds -Sum).Sum)) s, failed $(@($rows | Where-Object Exit -NE 0).Count)"
$rows | Group-Object Pass | ForEach-Object { "PASS $($_.Name) sum $([Math]::Round(($_.Group | Measure-Object Seconds -Sum).Sum)) s" }
$rows | Sort-Object Seconds -Descending | Select-Object -First 8 | ForEach-Object { "TIME $($_.Seconds) $($_.Exit) $($_.Pass) $($_.File)" }
$rows.Findings | Sort-Object -Unique | ForEach-Object { "FINDING $_" }
