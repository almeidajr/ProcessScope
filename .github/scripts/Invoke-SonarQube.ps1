#Requires -Version 7.6

$ErrorActionPreference = 'Stop'
$repositoryRoot = (Resolve-Path -LiteralPath "$PSScriptRoot/../..").Path
$compilationDatabasePath = "$repositoryRoot/out/build/x64-debug/compile_commands.json"

# Headers must be in the list too, because findings in them are reported only for listed files.
$files = @(& "$PSScriptRoot/Get-WorkingFile.ps1" 'src', 'tests' | Where-Object { $_ -match '\.(c|cc|cpp|cxx|cppm|ixx|h|hh|hpp|hxx)$' } | ForEach-Object { [IO.Path]::GetFullPath($_, $repositoryRoot) })
$builtFiles = Get-Content -LiteralPath $compilationDatabasePath -Raw | ConvertFrom-Json | ForEach-Object { [IO.Path]::GetFullPath($_.file, $_.directory) }
# The analyzer guesses the settings of a source file that has no entry, which gives wrong findings.
$missingFiles = @($files | Where-Object { $_ -notmatch '\.h[^.]*$' -and $_ -notin $builtFiles })
if ($missingFiles.Count -gt 0) {
    $missingFiles
    throw 'These source files are not in the Windows x64 Debug compilation database. Add them to CMakeLists.txt and configure again.'
}

$repository = 'SonarSource/sonarlint-vscode'
# One copy serves all worktrees.
$storePath = "$env:LOCALAPPDATA/ProcessScope-SonarQube"
$runPath = "$storePath/run"
$null = New-Item -ItemType Directory -Force "$storePath/extension", "$storePath/analyzer"
$lock = [IO.FileStream]::new("$storePath/lock", 'OpenOrCreate', 'ReadWrite', 'None', 1, [IO.FileOptions]::DeleteOnClose)
$server = $null
try {
    # A run that was ended abruptly leaves its files behind.
    if (Test-Path -LiteralPath $runPath) { Remove-Item -LiteralPath $runPath -Recurse -Force }
    $null = New-Item -ItemType Directory "$runPath/temp", "$runPath/storage"

    $extension = Get-ChildItem -LiteralPath "$storePath/extension" -Directory | Sort-Object CreationTime | Select-Object -Last 1
    $tag = gh release view --repo $repository --json tagName --jq .tagName
    if ($LASTEXITCODE -eq 0 -and $tag -ne $extension.Name) {
        gh release download $tag --repo $repository --pattern 'sonarlint-vscode-win32-x64-*.vsix' --output "$runPath/extension.vsix"
        if ($LASTEXITCODE -eq 0) {
            gh release verify-asset $tag "$runPath/extension.vsix" --repo $repository
            if ($LASTEXITCODE -ne 0) { throw "The download of SonarQube for VS Code $tag did not pass verification." }
            [IO.Compression.ZipFile]::ExtractToDirectory("$runPath/extension.vsix", "$runPath/unpacked")
            $extension = Move-Item -LiteralPath "$runPath/unpacked/extension" -Destination "$storePath/extension/$tag" -PassThru
        }
    }
    $note = ''
    if ($LASTEXITCODE -ne 0) {
        if (-not $extension) { throw 'Could not get SonarQube for VS Code from GitHub, and this PC has no copy of it.' }
        $note = ' (could not get the latest release from GitHub)'
    }
    Get-ChildItem -LiteralPath "$storePath/extension" -Directory | Where-Object Name -NE $extension.Name | Remove-Item -Recurse -Force
    Write-Information "SonarQube for VS Code $($extension.Name)$note" -Tags ToolVersion -InformationAction Continue

    # The server keeps everything in one folder. Only the C++ analyzer, which it downloads and verifies itself, outlives the run.
    $null = New-Item -ItemType Junction "$runPath/storage/ondemand-plugins" -Target "$storePath/analyzer"

    # These rules follow execution paths. They take most of the time and have never found anything here. CI runs them.
    $slowRules = -split @'
        S836 S946 S1232 S1854 S2095 S2107 S2259 S2637 S2755 S3518 S3519 S3520 S3529 S3584 S3588 S3590 S3807 S3949
        S4423 S4830 S5272 S5273 S5280 S5283 S5308 S5314 S5332 S5443 S5485 S5486 S5487 S5488 S5489 S5527 S5553 S5782
        S5802 S5832 S6214 S6232 S6655
'@
    $rules = @{}
    $slowRules | ForEach-Object { $rules["cpp:$_"] = @{ level = 'off' } }
    # SonarSource's licence excludes AI use for some of its other analyzers.
    $languages = 'C', 'CPP'
    $settings = @{
        disableTelemetry           = $true
        pathToCompileCommands      = $compilationDatabasePath
        automaticAnalysis          = $false
        standaloneEnabledLanguages = $languages
        rules                      = $rules
        analyzerProperties         = @{ 'sonar.cfamily.threads' = "$([Math]::Max(1, [Environment]::ProcessorCount - 2))" }
    }

    $java = Get-Item "$($extension.FullName)/jre/*/bin/java.exe"
    $startInfo = [Diagnostics.ProcessStartInfo]::new($java.FullName, [string[]]('-Dsonarlint.telemetry.disabled=true', '-jar', "$($extension.FullName)/server/sonarlint-ls.jar", '-stdio'))
    $startInfo.WorkingDirectory = $runPath
    $startInfo.RedirectStandardInput = $startInfo.RedirectStandardOutput = $startInfo.RedirectStandardError = $true
    # Message lengths count bytes, and Latin-1 reads one character for each byte.
    $startInfo.StandardOutputEncoding = [Text.Encoding]::Latin1
    $startInfo.Environment['SONARLINT_USER_HOME'] = $runPath
    $startInfo.Environment['TEMP'] = $startInfo.Environment['TMP'] = (Get-Item "$runPath/temp").FullName
    # Claude Code sets this variable. With it, the analyzer misses the Visual Studio headers and many issues.
    $null = $startInfo.Environment.Remove('NoDefaultCurrentDirectoryInExePath')
    $server = [Diagnostics.Process]::Start($startInfo)
    $errorText = $server.StandardError.ReadToEndAsync()

    function Send-Message {
        param([hashtable]$Message)

        $body = [Text.Encoding]::UTF8.GetBytes((@{ jsonrpc = '2.0' } + $Message | ConvertTo-Json -Depth 10 -Compress))
        $stream = $server.StandardInput.BaseStream
        $stream.Write([Text.Encoding]::ASCII.GetBytes("Content-Length: $($body.Length)`r`n`r`n"))
        $stream.Write($body)
        $stream.Flush()
    }

    $folder = @{ uri = ([uri]$repositoryRoot).AbsoluteUri; name = 'ProcessScope' }
    Send-Message @{ id = 1; method = 'initialize'; params = @{
            processId             = $PID
            rootUri               = $folder.uri
            workspaceFolders      = @($folder)
            capabilities          = @{ workspace = @{ configuration = $true; workspaceFolders = $true } }
            initializationOptions = @{
                productKey                 = 'vscode'
                productName                = 'SonarLint VSCode'
                productVersion             = $extension.Name
                workspaceName              = $folder.name
                platform                   = 'windows'
                architecture               = 'x64'
                showVerboseLogs            = $true
                standaloneEnabledLanguages = $languages
                rules                      = $rules
                connections                = @{ sonarqube = @(); sonarcloud = @() }
            }
        }
    }

    $log = [Collections.Generic.List[string]]::new()
    $port = $analyzer = $analysis = $null
    # The first run also downloads the 160 MB C++ analyzer.
    $deadline = [DateTime]::Now.AddMinutes(10)
    try {
        $line = $server.StandardOutput.ReadLineAsync()
        while ($true) {
            # Ctrl+C takes effect only between these short waits.
            if (-not $line.Wait(500)) {
                # The server logs how the analysis went before it answers the request.
                if ($analysis.IsCompleted) { break }
                if ([DateTime]::Now -gt $deadline) { throw 'The SonarQube analyzer did not finish within 10 minutes.' }
                continue
            }
            if ($null -eq $line.Result) { throw 'The SonarQube server stopped.' }
            if ($line.Result -match '^Content-Length: (\d+)') { $length = [int]$Matches[1] }
            if ($line.Result) {
                $line = $server.StandardOutput.ReadLineAsync()
                continue
            }
            $body = [char[]]::new($length)
            $null = $server.StandardOutput.ReadBlock($body, 0, $length)
            $line = $server.StandardOutput.ReadLineAsync()
            $message = [Text.Encoding]::UTF8.GetString([Text.Encoding]::Latin1.GetBytes($body)) | ConvertFrom-Json -AsHashtable

            switch ($message.method) {
                'window/logMessage' { $log.Add($message.params.message) }
                'sonarlint/embeddedServerStarted' { $port = $message.params.port }
                'sonarlint/didChangePluginStatuses' { $analyzer = $message.params.pluginStatuses | Where-Object language -EQ 'CPP' }
            }
            if ($message.method -and $message.id) {
                $result = switch ($message.method) {
                    'workspace/configuration' { , @($message.params.items | ForEach-Object { $_.section -eq 'sonarlint' ? $settings : $null }) }
                    'sonarlint/listFilesInFolder' { @{ foundFiles = @($files | ForEach-Object { @{ fileName = Split-Path $_ -Leaf; filePath = $_ } }) } }
                }
                Send-Message @{ id = $message.id; result = $result }
            }
            elseif ($message.id -eq 1) {
                Send-Message @{ method = 'initialized'; params = @{} }
            }

            if ($analyzer.state -eq 'FAILED') { throw 'The SonarQube server could not load its C++ analyzer.' }
            if (-not $analysis -and $port -and $analyzer.state -in 'ACTIVE', 'SYNCED') {
                # A proxy from the environment cannot reach this PC's own server.
                $client = [Net.Http.HttpClient]::new([Net.Http.SocketsHttpHandler]@{ UseProxy = $false })
                $client.Timeout = [Threading.Timeout]::InfiniteTimeSpan
                $client.DefaultRequestHeaders.Add('Origin', 'http://localhost')
                $content = [Net.Http.StringContent]::new((@{ fileAbsolutePaths = $files } | ConvertTo-Json), [Text.Encoding]::UTF8, 'application/json')
                $analysis = $client.PostAsync("http://localhost:$port/sonarlint/api/analysis/files", $content)
            }
        }

        $reply = $analysis.GetAwaiter().GetResult()
        $answer = $reply.Content.ReadAsStringAsync().GetAwaiter().GetResult()
        if (-not $reply.IsSuccessStatusCode) { throw "The SonarQube server rejected the request: $answer" }
        # Each of these problems gives fewer findings without an error.
        $includePaths = @($log | Select-String 'MSVC INCLUDE environment variable value:(.*)' | ForEach-Object { $_.Matches.Groups[1].Value })
        foreach ($header in 'vcruntime.h', 'Windows.h') {
            if (-not $includePaths -or ($includePaths | Where-Object { -not ($_.Trim() -split ';' | Where-Object { $_ -and (Test-Path -LiteralPath "$_/$header") }) })) {
                throw "The SonarQube analyzer did not find the Visual Studio headers, such as $header."
            }
        }
        $analyzedCount = ($log | Select-String '(\d+) compilation units? analyzed' | ForEach-Object { [int]$_.Matches.Groups[1].Value } | Measure-Object -Sum).Sum
        if ($analyzedCount -ne $files.Count) { throw "The SonarQube analyzer checked $([int]$analyzedCount) of $($files.Count) files." }
        $response = $answer | ConvertFrom-Json
        if ($null -eq $response.findings) { throw 'The SonarQube server returned no list of findings.' }
    }
    catch {
        $log | Select-Object -Last 20
        $server.Kill($true)
        $errorText.Result
        throw
    }
    Write-Information "SonarQube C++ analyzer $($analyzer.actualVersion)" -Tags ToolVersion -InformationAction Continue
    Get-ChildItem -LiteralPath "$storePath/analyzer/cpp" -Directory | Where-Object Name -NE $analyzer.actualVersion | Remove-Item -Recurse -Force

    if ($response.findings) {
        $response.findings | Sort-Object filePath, { $_.textRange.startLine } | ForEach-Object {
            "$([IO.Path]::GetRelativePath($repositoryRoot, $_.filePath.TrimStart('/'))):$($_.textRange.startLine): $($_.ruleKey) $($_.message)"
        } | Select-Object -Unique
        throw 'SonarQube reported issues.'
    }
}
finally {
    if ($server) {
        $server.Kill($true)
        $server.WaitForExit()
    }
    if (Test-Path -LiteralPath $runPath) { Remove-Item -LiteralPath $runPath -Recurse -Force }
    $lock.Dispose()
}
