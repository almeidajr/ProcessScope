param([string]$ClangTidy = 'clang-tidy')

$build = 'out/build/x64-debug'
$root = $PWD.Path
$firstParty = '(src|tests)[\\/]'
$database = Get-Content -LiteralPath "$build/compile_commands.json" -Raw | ConvertFrom-Json
$files = @($database | ForEach-Object { [IO.Path]::GetFullPath($_.file, $_.directory) } |
    Where-Object { [IO.Path]::GetRelativePath($root, $_) -match "^$firstParty" } |
    Sort-Object -Unique)
if ($files.Count -eq 0) { throw 'No ProcessScope sources in the Windows x64 Debug compilation database.' }

$headerRoot = ($root -split '[\\/]' | ForEach-Object { [regex]::Escape($_) }) -join '[\\/]'
Write-Host "Analyzing $($files.Count) translation unit(s) using $build/compile_commands.json"
$files | ForEach-Object { Write-Host $_ }
& $ClangTidy -p $build "--header-filter=^($headerRoot[\\/])?$firstParty" @files
if ($LASTEXITCODE -ne 0) { throw 'clang-tidy could not complete the analysis.' }
