#Requires -Version 7.6

Describe 'Get-FirstPartyFile' {
    BeforeEach {
        $ErrorActionPreference = 'Stop'
        $repository = "$TestDrive/$(New-Guid)"
        $null = New-Item -Path "$repository/.github/scripts", "$repository/src", "$repository/tests", "$repository/out/build/x64-debug" -ItemType Directory
        Copy-Item -Path "$PSScriptRoot/Get-FirstPartyFile.ps1", "$PSScriptRoot/Get-WorkingFile.ps1" -Destination "$repository/.github/scripts"
        $null = New-Item -Path "$repository/src/app.cpp", "$repository/src/app.h", "$repository/src/app.ico" -ItemType File
        ConvertTo-Json @(@{ directory = $repository; file = 'src/app.cpp' }) | Set-Content -LiteralPath "$repository/out/build/x64-debug/compile_commands.json"
        git init --quiet $repository
        Push-Location -LiteralPath $repository
    }

    AfterEach {
        Pop-Location
        # Pester can't delete Git's read-only files.
        Remove-Item -LiteralPath $repository -Recurse -Force
    }

    It 'lists C++ files and headers' {
        $files = ./.github/scripts/Get-FirstPartyFile.ps1
        $files | Split-Path -Leaf | Should -Be 'app.cpp', 'app.h'
    }

    It 'names every source file that is missing from the compilation database' {
        $null = New-Item -Path 'src/orphan.cpp', 'tests/orphan_test.cpp' -ItemType File
        { ./.github/scripts/Get-FirstPartyFile.ps1 } | Should -Throw '*src*orphan.cpp*tests*orphan_test.cpp*'
    }
}
