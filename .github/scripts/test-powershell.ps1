#Requires -Version 7.6
#Requires -Modules @{ ModuleName = 'PSScriptAnalyzer'; RequiredVersion = '1.25.0' }

$scriptPaths = @(git ls-files -- '*.ps1' '*.psm1' '*.psd1')
if ($LASTEXITCODE -ne 0) {
    throw 'Could not list tracked PowerShell files.'
}

$findings = foreach ($scriptPath in $scriptPaths) {
    Invoke-ScriptAnalyzer -Path $scriptPath -Severity Warning, Error, ParseError -ErrorAction Stop
}
if ($findings) {
    $findings | Format-Table ScriptName, Line, Severity, RuleName, Message -Wrap
    throw 'PSScriptAnalyzer reported warnings or errors.'
}
