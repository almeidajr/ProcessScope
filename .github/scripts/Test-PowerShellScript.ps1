#Requires -Version 7.6

$modules = @(
    @{ ModuleName = 'PSScriptAnalyzer'; RequiredVersion = '1.25.0' }
    @{ ModuleName = 'Pester'; RequiredVersion = '6.3.0' }
)
foreach ($module in $modules) {
    if (-not (Get-Module -ListAvailable -FullyQualifiedName $module)) {
        Install-PSResource -Name $module.ModuleName -Version $module.RequiredVersion -Repository PSGallery -TrustRepository -Scope CurrentUser -ErrorAction Stop
    }
    Import-Module -FullyQualifiedName $module -DisableNameChecking -ErrorAction Stop
    Write-Information "$($module.ModuleName) $($module.RequiredVersion)" -Tags ToolVersion -InformationAction Continue
}

$scriptPaths = @(& "$PSScriptRoot/Get-WorkingFile.ps1" '*.ps1', '*.psm1', '*.psd1')
$findings = foreach ($scriptPath in $scriptPaths) {
    Invoke-ScriptAnalyzer -Path $scriptPath -Severity Warning, Error, ParseError -ErrorAction Stop
}
if ($findings) {
    $findings | Format-Table ScriptName, Line, Severity, RuleName, Message -Wrap
}

# Pester writes its report to the information stream, which Test-Repository.ps1 leaves out.
Invoke-Pester -Configuration @{ Run = @{ Path = $PSScriptRoot; Throw = $true } } 6>&1 | ForEach-Object ToString

if ($findings) {
    throw 'PSScriptAnalyzer reported warnings or errors.'
}
