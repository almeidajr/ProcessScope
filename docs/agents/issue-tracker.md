# GitHub Issues

Issues and specs live in `almeidajr/ProcessScope`. Confirm the target with
`gh repo view --json nameWithOwner` before publishing. Use
`--repo almeidajr/ProcessScope` when the current clone could resolve to another repo.

- Publish with `gh issue create --title "..." --body-file <file>`.
- Read a ticket with `gh issue view <number> --json number,title,body,labels,comments`.
- Find tickets with `gh issue list --state open` and the relevant `--label` filters.
- Comment with `gh issue comment <number> --body-file <file>`.
- Apply or remove labels with `gh issue edit <number> --add-label <label>`
  or `--remove-label <label>`.
- Post the explanation before closing with `gh issue close <number>`.
- Link child issues with `gh issue create --parent <parent>` or
  `gh issue edit <parent> --add-sub-issue <child>`. If sub-issues are
  unavailable, add `Part of #<parent>` to the child body.
- Record dependencies with `gh issue create --blocked-by <blocker>` or
  `gh issue edit <child> --add-blocked-by <blocker>`. If dependencies are
  unavailable, add `Blocked by: #<blocker>` to the issue body. A ticket is
  ready to start when all its blockers are closed.

**PRs as a request surface: no.**

## Wayfinding

Use one issue labelled `wayfinder:map` for notes, decisions, and open
questions. Link its tickets as sub-issues and label them `wayfinder:research`,
`wayfinder:prototype`, `wayfinder:grilling`, or `wayfinder:task`. If sub-issues
are unavailable, list the tickets in a task list on the map.

Work through open, unblocked tickets in map order. Claim a ticket with
`gh issue edit <number> --add-assignee @me`. Post the resolution on the ticket
and link it from the map's Decisions so far section.
