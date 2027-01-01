#Requires -Version 7.6

# Runs the real Test-Repository.ps1, with empty steps, and real pushes between throwaway repositories.

BeforeAll {
    $ErrorActionPreference = 'Stop'
    $PSNativeCommandUseErrorActionPreference = $true

    # Git sets some of these for hooks, and they would lead the tests to the real repository.
    $gitVariables = @(Get-ChildItem env:GIT_*)
    $gitVariables | Remove-Item
    $env:GIT_CONFIG_NOSYSTEM = 1
    $env:GIT_CONFIG_GLOBAL = "$TestDrive/gitconfig"
    git config --global user.name Test
    git config --global user.email test@example.com
    git config --global core.autocrlf true
    git config --global core.safecrlf false

    function Save-File {
        param([string]$Path, [string]$Content = "$(New-Guid)", [string]$Repository = $clone)
        $null = New-Item -Path "$Repository/$Path" -Value "$Content`n" -Force
    }

    function Save-Commit {
        param([string]$Repository = $clone)
        git -C $Repository add --all
        git -C $Repository commit --quiet --message test
    }

    function Invoke-Check {
        param([string]$Repository = $clone, [switch]$Quick)
        function cmake { $global:LASTEXITCODE = 0 }
        function ctest { $global:LASTEXITCODE = 0 }
        & "$Repository/.github/scripts/Test-Repository.ps1" -Quick:$Quick
    }

    function Invoke-Push {
        param([string[]]$Refspec = 'HEAD', [string]$Repository = $clone)
        $PSNativeCommandUseErrorActionPreference = $false
        $output = git -C $Repository push origin @Refspec 2>&1 | Out-String
        $LASTEXITCODE -eq 0 ? 'pushed' : $output
    }

    $clone = "$TestDrive/template/clone"
    $root = "$PSScriptRoot/../.."
    $null = New-Item -Path "$clone/.github/scripts", "$clone/.githooks" -ItemType Directory
    Copy-Item -Path "$root/.gitattributes", "$root/.gitignore" -Destination $clone
    Copy-Item -Path "$root/.githooks/pre-push" -Destination "$clone/.githooks"
    Copy-Item -Path "$PSScriptRoot/Test-Repository.ps1" -Destination "$clone/.github/scripts"
    foreach ($step in 'Test-CppFormat', 'Test-PowerShellScript', 'Test-Workflow', 'Initialize-WindowsDebugBuild', 'Invoke-ClangTidy', 'Invoke-SonarQube') {
        Save-File ".github/scripts/$step.ps1" ''
    }
    Save-File 'src/app.cpp'
    Save-File 'docs/guide.md'
    git init --quiet --bare "$TestDrive/template/remote.git"
    git init --quiet --initial-branch main $clone
    git -C $clone remote add origin ../remote.git
    Save-Commit
    git -C $clone push --quiet origin main
}

AfterAll {
    # Pester can't delete Git's read-only files.
    Remove-Item -Path "$TestDrive/*" -Recurse -Force
    Remove-Item env:GIT_*
    $gitVariables | ForEach-Object { Set-Item -Path "env:$($_.Name)" -Value $_.Value }
}

Describe 'pre-push hook' {
    BeforeEach {
        $sandbox = "$TestDrive/$(New-Guid)"
        Copy-Item -Path "$TestDrive/template" -Destination $sandbox -Recurse
        $clone = "$sandbox/clone"
        git -C $clone switch --quiet --create topic
    }

    It 'blocks files that only passed the quick check' {
        Save-File 'src/app.cpp'
        Save-Commit
        Invoke-Check -Quick
        Invoke-Push | Should -Match 'full check'
    }

    It 'allows files that passed the full check before they were committed' {
        Save-File 'src/app.cpp'
        Save-File 'src/new.cpp'
        Invoke-Check
        Save-Commit
        Invoke-Push | Should -Be 'pushed'
    }

    It 'blocks a file that changed after the full check' {
        Save-File 'src/app.cpp'
        Invoke-Check
        Save-File 'src/app.cpp'
        Save-Commit
        Invoke-Push | Should -Match 'full check'
    }

    It 'blocks files that failed the full check' {
        Save-File '.github/scripts/Invoke-SonarQube.ps1' "throw 'finding'"
        { Invoke-Check } | Should -Throw '*failed in: SonarQube*'
        Save-Commit
        Invoke-Push | Should -Match 'full check'
    }

    It 'does not count a full check when a file changes while it runs' {
        Save-File '.github/scripts/Invoke-SonarQube.ps1' 'Set-Content src/app.cpp edited'
        { Invoke-Check } | Should -Throw '*changed while the check ran*'
        Save-Commit
        Invoke-Push | Should -Match 'full check'
    }

    It 'allows a push that changes only Markdown' {
        Save-File 'docs/guide.md'
        Save-File 'docs/new.md'
        Save-Commit
        Invoke-Check -Quick
        Invoke-Push | Should -Be 'pushed'
    }

    It 'blocks a Markdown commit on top of unchecked code' {
        Save-File 'src/app.cpp'
        Save-Commit
        Save-File 'docs/guide.md'
        Save-Commit
        Invoke-Check -Quick
        Invoke-Push | Should -Match 'full check'
    }

    It 'blocks code that was renamed to Markdown' {
        git -C $clone mv src/app.cpp docs/app.md
        Save-Commit
        Invoke-Check -Quick
        Invoke-Push | Should -Match 'full check'
    }

    It 'allows a Markdown branch that is behind main' {
        Save-File 'src/app.cpp'
        Save-Commit
        git -C $clone push --quiet origin HEAD:main
        git -C $clone switch --quiet --create behind main
        Save-File 'docs/guide.md'
        Save-Commit
        Invoke-Check -Quick
        Invoke-Push | Should -Be 'pushed'
    }

    It 'blocks a Markdown push when origin/main is missing' {
        Save-File 'docs/guide.md'
        Save-Commit
        Invoke-Check -Quick
        git -C $clone update-ref -d refs/remotes/origin/main
        Invoke-Push | Should -Match 'full check'
    }

    It 'checks the pushed commits and not the current files' {
        Save-File 'src/app.cpp'
        Invoke-Check
        Save-Commit
        git -C $clone tag --annotate --message test checked
        Save-File 'src/app.cpp'
        Save-Commit
        Invoke-Push 'HEAD~:refs/heads/topic', 'checked' | Should -Be 'pushed'
        Invoke-Push 'HEAD:refs/heads/other', 'checked~0:refs/heads/topic' | Should -Match 'refs/heads/other.*full check'
    }

    It 'works from a second worktree' {
        $worktree = "$sandbox/worktree"
        git -C $clone worktree add --quiet -b second $worktree
        Save-File 'src/app.cpp' -Repository $worktree
        Invoke-Check $worktree -Quick
        Save-Commit $worktree
        Invoke-Push -Repository $worktree | Should -Match 'full check'
        Invoke-Check $worktree
        Invoke-Push -Repository $worktree | Should -Be 'pushed'
    }

    It 'works from a worktree when the main checkout has no hook' {
        $worktree = "$sandbox/worktree"
        git -C $clone worktree add --quiet -b second $worktree
        git -C $clone rm --quiet -r .githooks
        Save-File 'src/app.cpp' -Repository $worktree
        Invoke-Check $worktree -Quick
        Save-Commit $worktree
        Invoke-Push -Repository $worktree | Should -Match 'full check'
    }

    It 'keeps a hook that the check did not install' {
        $hook = "$clone/.git/hooks/pre-push"
        $null = New-Item -Path $hook -Value 'own hook' -Force
        { Invoke-Check -Quick } | Should -Throw '*Move your own hook*'
        Get-Content -LiteralPath $hook | Should -Be 'own hook'
    }

    It 'allows a push from a branch that has no hook' {
        Invoke-Check -Quick
        git -C $clone rm --quiet -r .githooks
        Save-Commit
        Invoke-Push | Should -Be 'pushed'
    }

    It 'allows deleting a remote branch' {
        git -C $clone push --quiet origin main:old
        Invoke-Check -Quick
        Invoke-Push ':old' | Should -Be 'pushed'
    }
}
