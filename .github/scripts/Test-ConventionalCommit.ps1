#Requires -Version 7.6

$eventPayload = Get-Content -LiteralPath $env:GITHUB_EVENT_PATH -Raw -ErrorAction Stop | ConvertFrom-Json
if ($eventPayload.pull_request.title -cnotmatch '^[a-z]+(?:\([\w.-]+\))?!?: \S.*$') {
    throw 'Use a Conventional Commit title, for example fix(ui): correct column alignment.'
}
