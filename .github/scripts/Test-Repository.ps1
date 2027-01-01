#Requires -Version 7.6

param(
    # Leaves out the slow clang-analyzer-* checks and SonarQube.
    [switch]$Quick
)

$ErrorActionPreference = 'Stop'

$failedSteps = [Collections.Generic.List[string]]::new()
$toolVersions = [Collections.Generic.List[string]]::new()

function Invoke-Step {
    param([string]$Name, [scriptblock]$Script)

    $stopwatch = [Diagnostics.Stopwatch]::StartNew()
    $failure = $null
    $findings = [Collections.Generic.List[object]]::new()
    try {
        & $Script *>&1 | ForEach-Object {
            if ($_ -isnot [Management.Automation.InformationRecord]) {
                $findings.Add($_)
            }
            elseif ($_.Tags -contains 'ToolVersion') {
                $toolVersions.Add($_.MessageData)
            }
        }
    }
    catch {
        $failure = $_
    }
    $time = "$([Math]::Round($stopwatch.Elapsed.TotalSeconds, 1)) s"
    if ($failure) {
        $failedSteps.Add($Name)
        "FAILED  $Name ($time)"
        $findings
        "$failure"
    }
    else {
        "passed  $Name ($time)"
    }
}

# A commit with the same files has the same ID.
function Get-WorkingTreeId {
    $index = New-TemporaryFile
    try {
        # The copy leaves the staged changes alone. It keeps the time of the original, which Git uses to find edits.
        Copy-Item -LiteralPath (git rev-parse --git-path index) -Destination $index
        $env:GIT_INDEX_FILE = $index
        git -c core.safecrlf=false add --all
        if ($LASTEXITCODE -ne 0) { throw 'Could not read the working files.' }
        git write-tree
        if ($LASTEXITCODE -ne 0) { throw 'Could not get the ID of the working files.' }
    }
    finally {
        $env:GIT_INDEX_FILE = $null
        Remove-Item -LiteralPath $index
    }
}

$lock = [Threading.Mutex]::new($false, 'Global\ProcessScope.Test-Repository')
$hasLock = $false
Push-Location -LiteralPath "$PSScriptRoot/../.."
try {
    try {
        $hasLock = $lock.WaitOne(0)
        if (-not $hasLock) {
            'Another check is running on this PC. Waiting for it to finish.'
            # Ctrl+C takes effect only between these short waits.
            while (-not $hasLock) {
                $hasLock = $lock.WaitOne(500)
            }
        }
    }
    catch [Threading.AbandonedMutexException] {
        # The other check was ended early, which hands the lock to this one.
        $hasLock = $true
    }

    # Git looks for a relative path in the worktree that pushes, so a branch without the hook can still push.
    git config core.hooksPath .githooks
    if ($LASTEXITCODE -ne 0) { throw 'Could not turn on the pre-push hook.' }
    if (-not $Quick) { $treeId = Get-WorkingTreeId }

    Invoke-Step 'C++ formatting' { ./.github/scripts/Test-CppFormat.ps1 }
    Invoke-Step 'PowerShell lint' { ./.github/scripts/Test-PowerShellScript.ps1 }
    Invoke-Step 'Configure' { . ./.github/scripts/Initialize-WindowsDebugBuild.ps1 }
    if ($failedSteps -notcontains 'Configure') {
        Invoke-Step 'Build' {
            cmake --build --preset x64-debug
            if ($LASTEXITCODE -ne 0) { throw 'The build failed.' }
        }
    }
    if ($failedSteps -contains 'Configure' -or $failedSteps -contains 'Build') {
        'The later steps did not run, because they need a build.'
    }
    else {
        Invoke-Step 'Tests' {
            # Hundreds of lines about passed tests would bury a failure.
            ctest --preset x64-debug | Where-Object { $_ -notmatch '^ *Start +\d+: |^ *\d+/\d+ Test +#\d+: .* Passed ' }
            if ($LASTEXITCODE -ne 0) { throw 'CTest did not pass.' }
        }
        Invoke-Step 'clang-tidy' {
            ./.github/scripts/Invoke-ClangTidy.ps1 "$env:VSINSTALLDIR/VC/Tools/Llvm/x64/bin/clang-tidy.exe" -Quick:$Quick
        }
        if (-not $Quick) {
            Invoke-Step 'SonarQube' { ./.github/scripts/Invoke-SonarQube.ps1 }
        }
    }

    "Tools: $($toolVersions -join ', ')"
    if ($failedSteps.Count -gt 0) {
        throw "The check failed in: $($failedSteps -join ', ')."
    }
    if (-not $Quick) {
        if ((Get-WorkingTreeId) -ne $treeId) {
            throw 'Files changed while the check ran, so it does not count. Run it again.'
        }
        # The pre-push hook reads this list. It needs LF line endings.
        Add-Content -LiteralPath "$(git rev-parse --git-common-dir)/checked-trees" -Value "$treeId`n" -NoNewline
    }
    "The $($Quick ? 'quick' : 'full') check passed."
}
finally {
    Pop-Location
    if ($hasLock) { $lock.ReleaseMutex() }
    $lock.Dispose()
}
