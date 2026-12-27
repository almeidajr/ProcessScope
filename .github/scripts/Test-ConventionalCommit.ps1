#Requires -Version 7.6

$eventPayload = Get-Content -LiteralPath $env:GITHUB_EVENT_PATH -Raw -ErrorAction Stop | ConvertFrom-Json
$subject = $eventPayload.pull_request.title ?? ($eventPayload.head_commit.message -split '\r?\n', 2)[0]
if ($subject -cnotmatch '^[a-z]+(?:\([\w.-]+\))?!?: \S.*$') {
    throw 'Use a Conventional Commit subject, for example fix(ui): correct column alignment.'
}
