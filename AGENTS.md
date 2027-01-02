## Agent skills

### Issue tracker

Track issues and specs in GitHub Issues for `almeidajr/ProcessScope`. See `docs/agents/issue-tracker.md`.

### Triage labels

Use the five default triage labels. See `docs/agents/triage-labels.md`.

### Domain docs

Use the single-context layout. See `docs/agents/domain.md`.

## C++ changes

Before writing or reviewing C++ or changing the C++ toolchain, read and follow the [C++ guidelines](docs/cpp-guidelines.md).

## Window changes

Before changing anything the user sees or operates in the window, read [DESIGN.md](DESIGN.md). Update it and the README in the same pull request.

## Local check

While working, run the quick check from the repository root:

```powershell
./.github/scripts/Test-Repository.ps1 -Quick
```

Before pushing, run the full check with a command timeout of 10 minutes:

```powershell
./.github/scripts/Test-Repository.ps1
```

Fix every step that either check lists as failed. A check may first wait for one in another worktree.

Once either check has run in the clone, a pre-push hook blocks a push whose files have not passed the full check, unless the branch changes only Markdown files compared with `origin/main`. Commit exactly the files that were checked. Use `git push --no-verify` in two cases only:

- a throwaway branch that won't be merged
- a check that can't run because of a tool problem, which you state in the pull request

Findings and failed tests are never a reason to skip the check.

## Pull requests

Open a pull request against `main` for repository changes. When implementation and validation are complete, mark any draft PR ready for review with `gh pr ready`, unless the user asked to keep it in draft.

Once the PR is ready for review, enable squash auto-merge by default with `gh pr merge --auto --squash`. If the user asks to review before merging, wait for their approval before enabling auto-merge. Let GitHub enforce the required checks.
