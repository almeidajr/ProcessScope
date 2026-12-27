## Agent skills

### Issue tracker

Track issues and specs in GitHub Issues for `almeidajr/ProcessScope`. See `docs/agents/issue-tracker.md`.

### Triage labels

Use the five default triage labels. See `docs/agents/triage-labels.md`.

### Domain docs

Use the single-context layout. See `docs/agents/domain.md`.

## C++ changes

Before writing or reviewing C++ or changing the C++ toolchain, read and follow the [C++ guidelines](docs/cpp-guidelines.md).

## Pull requests

Open a pull request against `main` for repository changes. When implementation and validation are complete, mark any draft PR ready for review with `gh pr ready`, unless the user asked to keep it in draft.

Once the PR is ready for review, enable squash auto-merge by default with `gh pr merge --auto --squash`. If the user asks to review before merging, wait for their approval before enabling auto-merge. Let GitHub enforce the required checks.
