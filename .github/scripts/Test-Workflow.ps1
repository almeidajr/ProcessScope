#Requires -Version 7.6

$ErrorActionPreference = 'Stop'
$version = '1.7.12'
$hash = '6e7241b51e6817ea6a047693d8e6fed13b31819c9a0dd6c5a726e1592d22f6e9'
$toolPath = "$env:LOCALAPPDATA/ProcessScope-actionlint/$version/actionlint.exe"
if (-not (Test-Path -LiteralPath $toolPath)) {
    $archive = New-TemporaryFile
    try {
        Invoke-WebRequest -Uri "https://github.com/rhysd/actionlint/releases/download/v$version/actionlint_${version}_windows_amd64.zip" -OutFile $archive
        if ((Get-FileHash -LiteralPath $archive).Hash -ne $hash) { throw 'The actionlint download does not match its checksum.' }
        [IO.Compression.ZipFile]::ExtractToDirectory($archive, (Split-Path $toolPath), $true)
    }
    finally {
        Remove-Item -LiteralPath $archive
    }
}
Write-Information "actionlint $version" -Tags ToolVersion -InformationAction Continue

# actionlint runs these two only where they are installed, so a PC and CI could differ.
& $toolPath '-shellcheck=' '-pyflakes='
if ($LASTEXITCODE -ne 0) {
    throw 'actionlint did not pass.'
}
