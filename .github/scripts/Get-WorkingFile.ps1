#Requires -Version 7.6

param([Parameter(Mandatory)][string[]]$Pattern)

# A new file that is not added to Git yet must not pass unchecked.
$files = @(git ls-files --cached --others --exclude-standard --deduplicate -- @Pattern)
if ($LASTEXITCODE -ne 0) {
    throw 'Could not list the working files.'
}
$deletedFiles = @(git ls-files --deleted -- @Pattern)
if ($LASTEXITCODE -ne 0) {
    throw 'Could not list the deleted files.'
}
$files | Where-Object { $_ -notin $deletedFiles }
