# One skill for Claude Code and Codex

How one copy of the `win32-ui` skill can serve both tools from this repository on Windows. Research for [issue 229](https://github.com/almeidajr/ProcessScope/issues/229), 1 January 2027.

Tested with Claude Code 2.1.358, Codex CLI 0.180.0 and Git for Windows 2.56.1 on Windows 11, in temporary repositories. "Test" below means one of [these tests](#tests). Documentation pages were read on the same day.

## Recommended layout

Keep the whole skill in `.agents/skills/win32-ui/` and add one small pointer file for Claude Code.

```text
.agents/skills/win32-ui/
  SKILL.md              the skill: rules, command table, links to references
  references/           one file per command, plus Win32 and ProcessScope facts
  scripts/              only if needed
.claude/skills/win32-ui/
  SKILL.md              pointer, Claude Code only
AGENTS.md               one line that tells both tools to use the skill
```

The pointer:

```markdown
---
name: win32-ui
description: <same text as in the real file>
argument-hint: "[init|shape|critique|audit|clarify|harden|polish] [target]"
---

Read `${CLAUDE_SKILL_DIR}/../../../.agents/skills/win32-ui/SKILL.md` and follow it.
Resolve the paths in it from its own folder.
Read it again if the conversation was compacted.
```

The line in `AGENTS.md`:

```markdown
Before you change or review the window, use the `win32-ui` skill.
```

Rules for the real `SKILL.md`:

- **Frontmatter:** use only `name` and `description`. Put fields that only Claude Code knows in the pointer. Add `agents/openai.yaml` only if Codex needs its own settings.
- **Arguments:** write "the first word after the skill name is the command, the rest is its target". Don't use `$ARGUMENTS` or `${CLAUDE_SKILL_DIR}`, because nothing in the Codex documentation or parser replaces them.
- **References:** give paths relative to the skill folder and say when to read each file. Never name a reference file `SKILL.md`, because Codex searches skill folders for that name [up to six levels deep](https://github.com/openai/codex/blob/rust-v0.180.0/codex-rs/ext/skills/src/loader/mod.rs) and [would list it as another skill](https://github.com/openai/codex/issues/22275).
- **Helper agents:** ask for them in plain words and keep their instructions in a reference file. Tell each helper not to load `win32-ui` and not to start helpers. In a test, a Claude Code helper loaded the skill again and started two more helpers.

Why this layout:

- It needs no symbolic link, Git setting, script or CI step. All its files are Markdown.
- Codex reads the real file directly. Claude Code needs one more file read.
- Only the name and description exist twice. A difference in the description does little harm, because Codex [leaves descriptions out of the model's list by default](https://learn.chatgpt.com/docs/build-skills#skill-descriptions-in-codex-cli).
- If Claude Code starts to read `.agents/skills` ([open request](https://github.com/anthropics/claude-code/issues/31005)), delete the pointer and nothing else changes.

Its known cost is compaction. Claude Code [keeps the first 5,000 tokens of an invoked skill](https://code.claude.com/docs/en/skills#skill-content-lifecycle) when it shortens a long conversation. Here that is the pointer, not the real text, so the pointer says to read the file again. This was not tested.

The reverse, with the real skill in `.claude/skills` and the pointer in `.agents/skills`, also worked in both tools. It avoids the compaction cost in Claude Code, but ties the skill to one tool's folder and must move if Claude Code adopts `.agents/skills`. Choose it if the reread proves unreliable.

## The three options

| | Symbolic link | Pointer file | Generated copy |
| --- | --- | --- | --- |
| Copies of the text | One | One, plus a name and description | Two |
| Claude Code | Works when the link is real (test, [documented](https://code.claude.com/docs/en/skills#where-skills-live)) | Works, with one more read (test) | Works as a normal skill |
| Codex | Works when the link is real (test, [documented](https://learn.chatgpt.com/docs/build-skills#where-codex-loads-local-skills)) | Works (test) | Works as a normal skill |
| Clone on Windows | **A text file by default on this PC.** Both tools then ignore the skill and say nothing (test) | Normal files | Normal files |
| Worktrees | Same as the clone they belong to (test) | Both tools list the skill (test) | Normal files |
| Windows CI | GitHub's image [turns links on](https://github.com/actions/runner-images/blob/main/images/windows/scripts/build/Install-Git.ps1), so CI would not show the problem | Nothing to do | Needs a check that the copies match |
| Extra work | Each developer sets Git up | Keep two short descriptions alike | A script, a check and noisy diffs |
| Main risk | The skill disappears without an error | The agent must follow the pointer. It did in every test | Someone edits the wrong copy |

### Symbolic links in Git on Windows

- The Git for Windows installer [turns links on by default only if the user can already create them](https://github.com/git-for-windows/build-extra/blob/main/installer/install.iss), for example because Developer Mode is on. Later upgrades keep the earlier choice. This PC has Developer Mode on, yet `core.symlinks` is `false` in Git's system file, and each new clone also stores `false`.
- With `false`, the clone contained a 29-byte text file with the target path, and `git status` was clean. A worktree of that clone got the same text file. Git [documents this](https://git-scm.com/docs/git-config#Documentation/git-config.txt-coresymlinks).
- With `git clone -c core.symlinks=true`, the clone and its worktree got real links without administrator rights. Creating links without those rights [needs Developer Mode](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-createsymboliclinkw).
- A directory junction needs no special rights, and both tools followed one (test). Git cannot store it: it shows the committed link as deleted and would add the files behind the junction as a second copy. Each clone and worktree would need a setup step.
- Link the skill folder, never `SKILL.md` itself. Codex [skips a linked `SKILL.md`](https://github.com/openai/codex/issues/31592) (test).

The [forum post](https://community.openai.com/t/local-skills-in-agents-skills-are-no-longer-discovered-in-new-codex-sessions/1379522) about linked user skills that disappeared is from April 2026 and concerns the Codex desktop app on macOS. It names no cause. Codex CLI 0.180.0 on Windows listed linked folders in both a project and a user skill folder, and its source [follows folder links](https://github.com/openai/codex/blob/rust-v0.180.0/codex-rs/ext/skills/src/loader/discovery.rs) for all but its bundled skills.

### How Impeccable does it

[Impeccable](https://github.com/pbakaus/impeccable/tree/b6ac55db8e4d880695f2a5f03dc39e9facf0e839) uses generated copies. The source is in `skill/`, and a build writes a full copy into about 20 tool folders, including `.agents/skills` and `.claude/skills`. The repository contains no symbolic links. The copies differ in frontmatter and in the paths of their scripts.

Its [AGENTS.md](https://github.com/pbakaus/impeccable/blob/b6ac55db8e4d880695f2a5f03dc39e9facf0e839/AGENTS.md) says that the copies stay committed so that people can install from GitHub. They change only in a release, through a workflow. ProcessScope serves only itself and two tools, so it does not need this.

## Fields and behavior

### `SKILL.md` fields

The [Agent Skills specification](https://agentskills.io/specification) defines the first six fields. Claude Code's column comes from its [field table](https://code.claude.com/docs/en/skills#frontmatter-reference), and it ignores unknown fields without an error. Codex's column comes from its [0.180.0 parser](https://github.com/openai/codex/blob/rust-v0.180.0/codex-rs/skills/src/parser.rs), which reads only the fields marked "yes" and ignores the rest.

| Field | Specification | Claude Code 2.1.358 | Codex CLI 0.180.0 |
| --- | --- | --- | --- |
| `name` | Required, up to 64 characters, same as the folder | Optional, sets the command | Yes, folder name if missing |
| `description` | Required, up to 1,024 characters | Recommended. The list shows up to 1,536 characters | Yes, the skill fails to load without it |
| `license`, `compatibility` | Optional | Accepted, no effect | Ignored |
| `metadata` | Optional | Accepted, no effect | Only `short-description` |
| `allowed-tools` | Optional, experimental | Yes | Ignored |
| `argument-hint`, `arguments`, `when_to_use` | No | Yes | Ignored |
| `disable-model-invocation`, `user-invocable` | No | Yes | Ignored. See `allow_implicit_invocation` below |
| `paths` | No | Yes, limits automatic loading to matching files | Ignored |
| `context`, `agent`, `background`, `model`, `effort`, `hooks`, `shell`, `disallowed-tools` | No | Yes | Ignored |

Codex reads its own settings from [`agents/openai.yaml`](https://learn.chatgpt.com/docs/build-skills#optional-metadata) in the skill folder: display name, icons, default prompt, tool dependencies and `policy.allow_implicit_invocation`. The Claude Code documentation does not mention this file.

### Behavior

| Question | Claude Code 2.1.358 | Codex CLI 0.180.0 |
| --- | --- | --- |
| Project folder | [`.claude/skills`](https://code.claude.com/docs/en/skills#where-skills-live), from the start folder up to the repository root | [`.agents/skills`](https://learn.chatgpt.com/docs/build-skills#where-codex-loads-local-skills), from the start folder up to the repository root. The [source](https://github.com/openai/codex/blob/rust-v0.180.0/codex-rs/ext/skills/src/host_roots.rs) also reads `skills` in the project's `.codex` folder, which the page does not mention |
| Reads the other tool's folder | No (test) | No (test) |
| Start in a subfolder or worktree | Found (test) | Found (test) |
| Call with arguments | `/win32-ui audit <target>`. Without a placeholder, the arguments are [added at the end](https://code.claude.com/docs/en/skills#pass-arguments-to-skills) (test) | [`$win32-ui audit <target>`](https://learn.chatgpt.com/docs/build-skills#how-codex-uses-skills), or choose from `/skills`. The arguments are plain text in the message (test) |
| What the model sees first | Name and description | [Name and path only](https://learn.chatgpt.com/docs/build-skills#skill-descriptions-in-codex-cli) since 0.176.0 (test). The setting that restores descriptions is documented for the user's configuration |
| Loads by itself | For an edit, 5 of 5 runs. For a question without an edit, 2 of 11 runs, and 4 of 4 with the `AGENTS.md` line (test) | For a question without an edit, 2 of 2 runs, without an `AGENTS.md` line (test) |
| Reads `AGENTS.md` | [Yes, if there is no `CLAUDE.md`](https://code.claude.com/docs/en/memory#agents-md). This repository has none | [Yes](https://learn.chatgpt.com/docs/agent-configuration/agents-md) |
| Reference files on demand | [Yes](https://code.claude.com/docs/en/skills#add-supporting-files). Only the needed file was read (test) | [Yes](https://learn.chatgpt.com/docs/build-skills). Only the needed file was read (test) |
| Helper agents from a skill | Yes, with the Agent tool (test). [`context: fork`](https://code.claude.com/docs/en/skills#run-skills-in-a-subagent) moves the whole skill into a helper, which does not suit seven commands | Yes, [when the skill asks for them](https://learn.chatgpt.com/docs/agent-configuration/subagents) (test) |
| Named helper agents | Markdown files in [`.claude/agents`](https://code.claude.com/docs/en/sub-agents) | TOML files in [`.codex/agents`](https://learn.chatgpt.com/docs/agent-configuration/subagents#custom-agents). The formats differ, so avoid both |
| Editing the skill | Writes to `.claude` [need approval](https://code.claude.com/docs/en/permission-modes#protected-paths) in the default mode | `.agents` is [read-only in the default sandbox](https://learn.chatgpt.com/docs/agent-approvals-security#protected-paths-in-writable-roots), so editing the skill needs approval |

The name matters most in Codex. Its documentation advises a name that describes the task, because the model does not see the description. `win32-ui` was enough in two runs. The `AGENTS.md` line is the safeguard for both tools.

## Tests

The skill in these tests was a small stand-in with a marker in each file, so that the output showed what had been read. Skill lists came from commands that call no model:

```powershell
codex debug prompt-input
claude -p "/context" --output-format stream-json --verbose
```

| Test | Result |
| --- | --- |
| Skill only in `.agents/skills`, only in `.claude/skills` | Each tool listed only its own |
| Linked folder and junction in each tool's folder | Both listed by both tools |
| Text file in place of the link | Ignored by both, no message in the Codex list or the Claude Code log |
| User skill folder in Codex, with a separate `CODEX_HOME` | Linked folder, and a linked `skills` folder, listed. Linked `SKILL.md` not listed |
| Clone and worktree, with `core.symlinks` at its default and at `true` | Text files, then real links |
| `audit` with a target, recommended layout | Both tools read the pointer or skill, then `audit.md` only. One run each. Claude Code read the stand-in text but chose not to follow it, because it was not a real audit |
| `audit` with a target, reverse layout | Same. One run each |
| `critique` with two helper agents, recommended layout | Both tools started both helpers and combined the answers. One run each. Claude Code started in a subfolder |
| Edit request that does not name the skill, Claude Code | Loaded in one run each with Haiku 5.5, Sonnet 5.6 and Opus 5.6, one with `paths` and one in a repository with the `AGENTS.md` line, both with Haiku. Every run followed the pointer |
| Question that does not name the skill, Claude Code with Haiku 5.5 | Without the `AGENTS.md` line 2 of 11, with it 4 of 4 |
| Question that does not name the skill, Codex | 2 of 2, one in each layout |

Claude Code does not load `AGENTS.md` inside its own scratch folders. The run counted above as "in a repository with the `AGENTS.md` line" was in one, so that line had no effect there. The 4 of 4 result comes from a normal folder.

Two practical notes:

- Git Bash rewrites an argument that starts with `/`. Use PowerShell or `MSYS_NO_PATHCONV=1` for `claude -p "/win32-ui ..."`.
- In the read-only Codex runs on this PC, the first command that used a relative path failed, because the shell had not started in the repository. Codex then used full paths and went on. The cause is unknown. If the skill gets scripts, test their paths in Codex.

## Not verified

- Whether Claude Code reads the real file again after compaction, and what Codex keeps of a skill after it.
- The Codex and Claude desktop apps, IDE extensions and cloud sessions. All tests used the command line.
- Developer Mode turned off. This PC has it on, and no setting was changed. With it off, `core.symlinks=true` cannot create links without administrator rights, according to the Windows documentation.
- A real CI run. The symbolic link setting was read from the source of GitHub's image.
- Automatic loading with the real skill and real tasks. The samples here are small, and most used a small model.
