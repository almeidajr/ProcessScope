# GitHub Actions conventions for pull request checks

Research for [issue #174](https://github.com/almeidajr/ProcessScope/issues/174). Sources and run data were read on 31 December 2026.

## Short answer

[ci.yml](https://github.com/almeidajr/ProcessScope/blob/8ca4822bea69e4a48b2de9ba6b22c8d1b2d8eab9/.github/workflows/ci.yml) already follows the main security conventions: read-only permissions by default, actions pinned to full commits, and no saved checkout credentials. Its parallel layout also suits the goal of seeing every failure in one run.

It differs in four ways that matter:

1. **It reruns everything when only the pull request's text changes.** This explains all 32 same-commit runs. Title checks belong in a small workflow of their own.
2. **It never cancels outdated runs.** The convention is to cancel them on pull requests and let every run on `main` finish.
3. **It has no job timeouts.** A stuck job can run for six hours.
4. **Its caches do not match their use.** CodeQL adds about 450 MB per merge, vcpkg packages are not cached, and the SonarQube key can never refresh.

These changes save machine time and waiting. They do not make a pull request more likely to pass on its first push. That depends on the local checks.

## Conventions compared with ci.yml

| Topic | Convention | ci.yml now | Difference |
| --- | --- | --- | --- |
| Events | `opened`, `synchronize` and `reopened`, [GitHub's default][events] | Adds `edited` and `ready_for_review` for all seven jobs | Text edits and leaving draft repeat the full run |
| Outdated runs | A [`concurrency` group with `cancel-in-progress`][concurrency] | None | Old runs continue beside new ones |
| Runs on `main` | Do not cancel them where each result matters (our inference) | All finish | None. Keep this when adding `concurrency` |
| Required checks | [Do not require a workflow that a filter can skip][required] | No path filters | None, but documentation changes run everything |
| Single "all passed" job | Optional. If used, it needs [`always()`][required] and must check each result | Six Actions jobs and one SonarCloud check are required by name | A choice, not a fault |
| Job order | No official rule found | Parallel, except the SonarQube issue check | Fits "report every failure at once" |
| Timeouts | Set `timeout-minutes`; the [default is 360][timeout] | None | A stuck job holds a runner for hours |
| vcpkg cache | [GitHub Packages, or `actions/cache`][vcpkg-pr] | None | Three jobs build the same packages |
| SonarQube cache | [Sonar's example][sonar-gha] uses the same constant key | `Windows-sonar` | Matches Sonar, but can never refresh |
| CodeQL cache | [Turn TRAP caching off][codeql-log] if it takes too much storage | On by default | Fills the 10 GB allowance |
| CodeQL events | [Pushes, pull requests and a weekly schedule][codeql-starter] | Pushes and pull requests | No weekly scan |
| CodeQL blocking | Optional [code scanning merge protection][merge-protection] | Reports only | Alerts do not stop a merge |
| Runner image | A versioned label avoids [surprise `-latest` moves][images] | `windows-2025` | Follows the convention, but its tools still change |
| Action versions | A [lockfile][lockfile], or [full commit SHAs][secure] | Full commit SHAs | Still valid. The lockfile is newer |
| Action updates | [Dependabot with `github-actions`][dependabot] | Dependabot covers only vcpkg | Nothing proposes updates to pinned actions |
| Permissions | [Read-only by default, more per job][scorecard] | Same | None |

## Why the same commit ran twice

**All 32 runs are explained.** We compared each repeated run with the pull request's timeline and its description edit history. Every run started within 5 seconds of a matching event, and each event was used for only one run.

"Overtaken" means the earlier run was still going when the next one started on that branch. Eight more pairs had already finished, so the last column covers all 40 repeats.

| Trigger | GitHub event | Overtaken runs | All repeats |
| --- | --- | ---: | ---: |
| Description edited | `edited` | 19 | 20 |
| Marked ready for review | `ready_for_review` | 10 | 15 |
| Title changed | `edited` | 3 | 5 |
| Auto-merge enabled | Not a trigger here | 0 | 0 |
| **Total** | | **32** | **40** |

- **Description edits are the largest cause**, not title edits. No check reads the description, yet `edited` also fires for it.
- **Seven times, one action started two runs at once.** The description was edited and the pull request marked ready within about three seconds.
- **Auto-merge only looks related.** It was often enabled a second or two after "ready for review", but `ci.yml` does not listen for that event.
- **Cost.** The 40 repeats used about 1,020 job-minutes, or 19% of the 5,365 measured. This overlaps the 21% for overtaken runs, so do not add them.

GitHub does not record the exact trigger in the run list. The match is therefore by time, but the fit leaves little doubt.

## Events

**Documented.** By default a `pull_request` workflow runs on [`opened`, `synchronize` and `reopened`][events]. `synchronize` means new commits. Any other type must be listed.

**Inference: use two workflows.**

- `ci.yml` uses the default types. Drafts already run it, so `ready_for_review` adds nothing.
- A small workflow checks the title on `opened`, `synchronize`, `reopened` and `edited`. It keeps the job name `Conventional Commit`, so the ruleset still finds it. It needs `synchronize` because required checks must pass on the [latest commit][required].

**Do not solve this with an `if` that skips the heavy jobs on `edited`.** GitHub reports a skipped job as [successful][required], and required checks look at the [latest check suite for each workflow][required]. We infer that editing the description could then turn a failed clang-tidy into a pass. We did not test this.

## Cancelling outdated runs

**Documented.** `cancel-in-progress: true` stops the running workflow in the same group. Without it, a new run still replaces any run that is [waiting in the group][concurrency]. GitHub shows a fallback to `github.run_id` for events with no pull request, which gives each of those runs its own group.

**Inference: a setting that fits this repository.**

```yaml
concurrency:
  group: ${{ github.workflow }}-${{ github.event.pull_request.number || github.run_id }}
  cancel-in-progress: true
```

- On a pull request, a new push cancels the older run.
- On `main`, every run finishes. Each one supplies the SonarQube and CodeQL baseline for later pull requests. Only 4 of 48 runs on `main` overlapped the next, so cancelling there would save little.
- The pull request number is safer than the branch name, because two forks can use the same branch name.

`concurrency` alone would hide most of the 32 repeats but still restart the checks. Fix the events first.

## Required, skipped and filtered checks

**Documented.** [Three cases behave differently][required]:

| What happened | Reported as | Effect on a required check |
| --- | --- | --- |
| Path or branch filter skips the whole workflow | Pending | Blocks the merge indefinitely |
| An `if` skips a job | Success | Allows the merge |
| A job it `needs` failed | Skipped | May allow the merge |

The third case applies here. `Zero new SonarQube issues` needs `Windows x64 Debug` and has no `always()`. If the build fails, the SonarQube job is skipped and counts as passed. The merge is still blocked because the build is required too. **Both must stay required.**

**A single "all checks passed" job** lets the ruleset name one job, so jobs can be renamed or added without changing settings. It must run with `always()` and fail unless every [`needs.<job>.result`][contexts] is acceptable. The common third-party action is [alls-green][alls-green], but a short script does the same.

**Inference: it is not needed yet.** The ruleset has few names and they rarely change. The job could not cover `SonarCloud Code Analysis`, which comes from another app, or a title check in a separate workflow. It becomes useful if checks are skipped by path or split across a matrix.

**Path filters.** Do not put `paths` on the required workflow. To skip C++ work for documentation changes, decide inside the workflow and report a result in every case. If CodeQL gets its own workflow, it can use [`paths-ignore`][codeql-config] safely because it is not required.

## Fast checks first, or everything at once

We found no GitHub rule for this. The documented behaviour is that jobs run in parallel unless they use [`needs`][jobs], and a failed job skips those that need it.

**Inference: keep them parallel.** The title, formatting and PowerShell jobs take about 15 seconds each. Making slow jobs wait for them would save machine time only when they fail, and would hide the build, clang-tidy and SonarQube results. That means another push to find the next problem.

One sequence remains inside `Windows x64 Debug`: SonarQube runs only after the tests pass. A failing test therefore hides new SonarQube issues, which cause most failures here. Whether to change that is a decision for the map.

Standard runners are [free for public repositories][billing], so the cost is waiting. A Free account can run [20 standard jobs at once][limits]. Each run starts six jobs, so a fourth simultaneous run has to queue.

## Caches

### Limits and key rules

**Documented**, from GitHub's [cache reference][cache]:

- Each repository gets 10 GB free. Above that, GitHub deletes the least recently used caches. A higher limit is possible but billed.
- A cache unused for 7 days is deleted.
- A cache cannot be changed. New content needs a new key.
- A pull request can read caches from `main`. A cache saved by a pull request is visible only to that pull request.

A good key names whatever makes the content outdated, usually a hash of the lock or manifest file. `restore-keys` then finds the nearest older cache.

### CodeQL

- **Why it grows.** The CodeQL action saves a [new TRAP cache for each commit on `main`][trap-source], and only pull requests read it. TRAP files are what CodeQL extracts from each source file. The repository had 25 of them, using about 10 GB.
- **Is it harmful?** Less than it looks. GitHub deletes the oldest first, and the SonarQube cache is used in every run, so it should survive. A new vcpkg cache should too. This is an inference.
- **What it saves.** The median CodeQL job took 9.1 minutes on pull requests with the cache and 10.7 on `main` without it (36 and 21 successful runs since 30 December). Other differences may explain part of the gap.
- **What GitHub advises.** An undocumented clean-up option was removed in November 2026. The [release notes][codeql-log] recommend `trap-caching: false` to limit storage.
- **The newer option.** [Incremental analysis][incremental] is faster and [replaces TRAP caching][codeql-log], but supports only [`build-mode: none`][overlay]. This workflow uses `manual`, so it turns the feature off. Scanning without a build [may be less accurate][compiled].

### vcpkg

The old built-in backend, `x-gha`, [has been removed][vcpkg-ref]. The [vcpkg team gives two options][vcpkg-pr]:

1. **GitHub Packages through NuGet**, their recommendation. It caches each package separately but needs `packages: write` and a sign-in step.
2. **`actions/cache`**, simpler but stored as one block.

**Inference: `actions/cache` fits better here**, with only gtest and wil to store. It can save vcpkg's [local package folder][vcpkg-local], `%LOCALAPPDATA%\vcpkg\archives`. A suitable key combines `vcpkg.json`, `vcpkg-configuration.json` and the runner image version. The image matters because vcpkg [includes the compiler in its own hash][vcpkg-ref]: after a compiler update, an old cache is safe but useless. Runs on `main` would save it and all three jobs could read it. The jobs run side by side, so the wait would shrink by a minute at most, not three.

### SonarQube

- The constant key comes from [Sonar's own examples][sonar-gha]. It is not a local mistake.
- An exact match is never saved again. The log says `Cache hit occurred on the primary key Windows-sonar, not saving cache`. The content therefore dates from 28 December. When Sonar updates its analyzers, each run downloads them again until the cache is deleted.
- This cache holds scanner downloads. The results that speed up C++ analysis are kept [on Sonar's server][sonar-cfamily] by default, so changing the key does not lose them.
- A key that changes, such as one with the month, plus `restore-keys: Windows-sonar`, would refresh it. This is an inference from the cache rules.

## CodeQL on pull requests

**Convention: yes.** GitHub's [starter workflow][codeql-starter] scans pull requests, pushes and a weekly schedule. GitHub says pull request scans [prevent new problems from being introduced][codeql-config], while the schedule finds problems that newer queries recognise. OpenSSF Scorecard also [rewards static analysis][scorecard].

**But a check that does not block only informs.** [CONTRIBUTING.md](../../CONTRIBUTING.md) calls CodeQL advisory on purpose. Auto-merge does not wait for it. Today it normally finishes before clang-tidy (about 9 minutes against 20), so its results usually arrive first. That would change if clang-tidy became faster.

GitHub's way to make it count is [code scanning merge protection][merge-protection], which blocks on alerts of a chosen severity and while the scan is still running. The alternatives are to keep it as information, or to move it to `main` and a weekly schedule. The repository has no code scanning alerts, open or closed, so there is no local evidence that the pull request scan has caught anything.

CodeQL is not on the slowest path, so moving it frees a runner but does not shorten the wait.

## Timeouts, images, pins and permissions

- **Timeouts.** We found no official number. Based on successful runs since 30 December, reasonable limits would be about 5 minutes for the short jobs, 45 for the build (longest 28.6) and clang-tidy (27.0), and 30 for CodeQL (13.3). These are inferences.
- **Runner image.** `windows-2025` fixes the Windows version, not the tools. It now provides [Visual Studio 2026][images], and the job log names the image `windows-2025-vs2026`. Compiler and clang-tidy versions can change without a commit, so a local check can disagree with CI. Printing or comparing versions would show it.
- **Pinned actions.** Full commit SHAs remain valid. GitHub now [prefers a lockfile][secure], [generally available since October 2026][lockfile-ga], because it also covers the actions that your actions use.
- **Updates.** Pins go stale without help. Adding `github-actions` to `dependabot.yml` is the documented fix, and it also updates the version comment.
- **Permissions.** Nothing to change. Read-only at the top and write access per job is what OpenSSF Scorecard gives its [highest score][scorecard].
- **PSScriptAnalyzer.** The image [already includes 1.25.0][image-tools], the version CI installs. Installing it still protects against image changes.

## Suggested order

1. Move the title check to its own workflow and use the default events in `ci.yml`.
2. Add `concurrency` as shown above.
3. Add `timeout-minutes` to every job.
4. Cache vcpkg packages and turn off CodeQL's TRAP cache, or accept its size.
5. Add `github-actions` to Dependabot.
6. Decide what CodeQL is for: block, inform, or scan only `main`.

## Not confirmed

- That skipping jobs on `edited` would let a failed pull request merge. It follows from the documentation, but we did not try it.
- How much time vcpkg caching would save, or how much slower CodeQL would be without its cache. Neither was measured in an experiment.
- Whether the SonarQube cache is already out of date. We only know that it cannot refresh.
- Whether CodeQL without a build finds the same problems in this code.
- The Visual Studio name on future images. The [November announcement][vs-issue] says 2027, while the image list and our logs say 2026.

[events]: https://docs.github.com/en/actions/reference/workflows-and-actions/events-that-trigger-workflows#pull_request
[concurrency]: https://docs.github.com/en/actions/how-tos/write-workflows/choose-when-workflows-run/control-workflow-concurrency
[required]: https://docs.github.com/en/pull-requests/collaborating-with-pull-requests/collaborating-on-repositories-with-code-quality-features/troubleshooting-required-status-checks
[timeout]: https://docs.github.com/en/actions/reference/workflows-and-actions/workflow-syntax#jobsjob_idtimeout-minutes
[jobs]: https://docs.github.com/en/actions/how-tos/write-workflows/choose-what-workflows-do/use-jobs#defining-prerequisite-jobs
[contexts]: https://docs.github.com/en/actions/reference/workflows-and-actions/contexts#needs-context
[limits]: https://docs.github.com/en/actions/reference/limits
[billing]: https://docs.github.com/en/billing/concepts/product-billing/github-actions
[cache]: https://docs.github.com/en/actions/reference/workflows-and-actions/dependency-caching
[secure]: https://docs.github.com/en/actions/reference/security/secure-use
[lockfile]: https://docs.github.com/en/actions/concepts/security/workflow-dependency-lockfiles
[lockfile-ga]: https://github.blog/changelog/2026-10-28-github-actions-workflow-lockfiles-are-generally-available/
[dependabot]: https://docs.github.com/en/code-security/how-tos/secure-your-supply-chain/secure-your-dependencies/keeping-your-actions-up-to-date-with-dependabot
[scorecard]: https://github.com/ossf/scorecard/blob/main/docs/checks.md
[images]: https://github.com/actions/runner-images/blob/main/README.md
[image-tools]: https://github.com/actions/runner-images/blob/main/images/windows/Windows2025-VS2026-Readme.md
[vs-issue]: https://github.com/actions/runner-images/issues/15373
[alls-green]: https://github.com/re-actors/alls-green
[codeql-log]: https://github.com/github/codeql-action/blob/main/CHANGELOG.md#4392---03-nov-2026
[codeql-starter]: https://github.com/actions/starter-workflows/blob/main/code-scanning/codeql.yml
[codeql-config]: https://docs.github.com/en/code-security/reference/code-scanning/workflow-configuration-options
[merge-protection]: https://docs.github.com/en/code-security/how-tos/find-and-fix-code-vulnerabilities/manage-your-configuration/set-merge-protection
[trap-source]: https://github.com/github/codeql-action/blob/main/src/trap-caching.ts
[incremental]: https://github.blog/changelog/2026-06-10-incremental-analysis-for-go-c-c-and-codeql-cli/
[overlay]: https://docs.github.com/en/code-security/how-tos/find-and-fix-code-vulnerabilities/scan-from-the-command-line/incremental-analysis
[compiled]: https://docs.github.com/en/code-security/how-tos/find-and-fix-code-vulnerabilities/manage-your-configuration/codeql-code-scanning-for-compiled-languages
[vcpkg-ref]: https://learn.microsoft.com/en-us/vcpkg/reference/binarycaching
[vcpkg-pr]: https://github.com/microsoft/vcpkg-tool/pull/1662
[vcpkg-local]: https://learn.microsoft.com/en-us/vcpkg/consume/binary-caching-default
[sonar-gha]: https://docs.sonarsource.com/sonarqube-cloud/advanced-setup/ci-based-analysis/github-actions-for-sonarcloud
[sonar-cfamily]: https://docs.sonarsource.com/sonarqube-cloud/analyzing-source-code/languages/c-family/customizing-the-analysis#analysis-cache
