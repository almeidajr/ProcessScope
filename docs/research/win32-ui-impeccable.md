# Impeccable playbooks for the Win32 UI skill

Research for [issue 231](https://github.com/almeidajr/ProcessScope/issues/231), part of the [map for the Win32 UI skill](https://github.com/almeidajr/ProcessScope/issues/225). It read [Impeccable](https://github.com/pbakaus/impeccable) at commit `b6ac55d`. Later tickets decide the playbooks. This file only recommends.

## Answer

**Take the method, translate the checks and drop the machinery.** Impeccable has no Win32 or Windows App guidance. Its value for us is how it asks, reviews, hands over and stops.

- **Take almost as it is:** the interview rules of `init` and `shape`, the message rules of `clarify`, and the limits and triage order of `polish`. These name a stopping point or an order of work, so they change what an agent does.
- **Translate:** the review questions of `critique`, the five dimensions of `audit.native`, the stress cases of `harden`, the section list of `document` and the trust test of `operate`. The question holds, but the thresholds and examples are for the web or phones.
- **Drop:** the detector, browser overlay, helper programs, snapshot storage, health scores, trends, named personas, design worlds, motion, touch and everything in CSS. In `critique.md`, more than half of the words serve this machinery.
- **Shorten a lot:** our seven playbooks plus one shared review file should need about 3,600 words, where the matching Impeccable files have 16,770.
- **Fix one flaw while copying:** `polish` reads saved `critique` findings, but no playbook reads saved `audit` reports. Use one findings format for both reviews.
- **Write the missing part ourselves:** menus, access keys and shortcuts, contrast themes, display scaling, the live table, UI Automation events, window behavior and evidence from a native window.

## Target lengths

Lengths are in words, counted with `wc -w`. The targets are estimates from the instructions that remain after the cuts below. They are not tested. [Issue 240](https://github.com/almeidajr/ProcessScope/issues/240) can show whether a shorter text loses quality.

| Our command | Impeccable files | Their length | Target |
| --- | --- | ---: | ---: |
| `init` | `init`, `document` | 3,041 | 450 |
| `shape` | `shape` | 541 | 300 |
| `critique` | `critique`, `critique-rubric`, `layout`, `typeset`, `distill` | 8,871 | 700 |
| `audit` | `audit.native` | 1,225 | 600 |
| `clarify` | `clarify` | 694 | 350 |
| `harden` | `harden` | 1,572 | 450 |
| `polish` | `polish` | 826 | 400 |
| Shared by `critique` and `audit`: findings, severity and evidence | Repeated in `critique`, `audit` and `audit.native` | Included above | 350 |
| **Total** | | **16,770** | **3,600** |

An Impeccable `critique` without helper agents loads `SKILL`, `critique` and `critique-rubric`, 7,502 words in all. Ours would load 1,050 words plus the main file, `PRODUCT.md` and `DESIGN.md`. The main file and the platform rules belong to [issue 236](https://github.com/almeidajr/ProcessScope/issues/236).

## Which instructions change what an agent does

The test comes from our writing guidance: would a capable agent act differently without this line? Impeccable publishes no measurement for single instructions in the files read, so this is a judgment.

**These change behavior.** They set a limit, an order, a stop or a check that an agent would skip:

| Instruction | Where | What it prevents |
| --- | --- | --- |
| At most three questions in a round, then wait | `init`, `shape` | A long questionnaire, or no question at all |
| "Assert the likely reading and invite correction." | `shape` | Asking what the repository already answers |
| "Treat repository evidence as a hypothesis, not approval" | `init` | Recording a guess as a decision |
| "shape never writes code" | `shape` | Starting to build before the brief is confirmed |
| Finish the design judgment before reading measured results | `critique` | A review that only repeats the tool's findings |
| Every defect is its own finding, with place and fix, and none is left out | `critique` | A summary that hides problems |
| "Don't fix issues; document them" | `audit` | A review that quietly edits |
| "Polish is refinement, never concealed redesign." | `polish` | A redesign nobody asked for |
| Fix broken and misleading things before cosmetic ones | `polish` | A perfect corner in a broken window |
| Answer each check with evidence. "Do not substitute a bare “yes” for verification." | `layout`, `typeset` | Claims without a look at the window |
| Say what produced the evidence and what stayed untested | `harden`, `ios`, `android` | Silent gaps in a report |
| Read a setting before changing it, and restore it after | `android` | A changed system after a review |

**These are ceremony for us:**

- **Machinery.** In `critique.md`, the setup, orchestration, detector, reference block, delivery, history and snapshot sections have at least 1,726 of 3,210 words. The design review itself has 323.
- **Scores.** Ten scores of 0 to 4 with 50 descriptions, then a total, a rating and a trend. `polish` ignores the score and reads only the serious findings. Impeccable's own menu says of its signals that "there is no score to obey".
- **Personas.** About 1,000 words describe five invented people. The report must then hide their names.
- **Repeated templates.** `audit.native` spends 565 of 1,225 words on the report form, recommended actions and saving, and says it must stay in step with `audit`.
- **Attitude.** Lines such as "Work as an award-winning design director would" or "Be brutally honest" name no action.
- **Generic lists.** Much of `distill` and `harden` states what a capable agent already knows, such as "remove unused code" or "show clear error messages".
- **Said twice.** `harden` lists nearly the same cases at the start, under testing and at the end.

## How the commands share facts and hand over work

### In Impeccable

| Fact or result | Written by | Read by | Kept in |
| --- | --- | --- | --- |
| Users, purpose, limits | `init` | Every command, once per session | `PRODUCT.md` |
| Colors, type, spacing, controls | `document` or the first build | Every command, once per session | `DESIGN.md` and a generated JSON file |
| Brief | `shape` | `new-work`, from the conversation | Not saved by `shape` |
| Design findings | `critique` | `polish`, the next `critique` and the menu | A snapshot under `.impeccable/critique/` |
| Accepted exceptions | The user | `critique` | `.impeccable/critique/ignore.md` |
| Technical findings | `audit` | No other playbook | A saved report |
| The advice to run `polish` next | `clarify`, `harden`, `layout`, `typeset`, `distill` | The agent | The last line of each playbook |

What works:

- **One owner per fact.** `init` keeps visual choices out of `PRODUCT.md`. `document` says never to repeat `PRODUCT.md`.
- **Reviews don't edit, and fixes end in one place.** `critique` and `audit` name the command that fixes each finding. Every fixing command ends at `polish`.
- **Old findings can't bias a new review.** `critique` opens the last snapshot only after its own report is complete, and then marks each old finding as fixed, open or unchecked.
- **`polish` closes what it cleared**, so the next run does not repeat it.

What does not work for us:

- **Audit findings are lost.** They reach `polish` only if both run in one conversation.
- **The snapshot expires with any byte of one file.** Our window spans several source files, so check each old finding again instead.
- **Severity is defined three times**, in `critique`, `audit` and `audit.native`.

### Recommended for us

```text
init ──> PRODUCT.md, DESIGN.md ──> read once by every command

shape ──> confirmed brief ──> build with the platform rules
                                      │
                 critique (judgment), audit (rules)
                                      │
                          findings in one format
                                      │
             clarify (wording), harden (states), polish (the rest)
                                      │
                   polish checks each finding again and closes it
```

- **One findings format** for both reviews: severity, place, what the user meets, evidence, rule or decision broken, fix and the command that fixes it.
- **One line between the reviews.** `critique` answers what needs judgment, and `audit` answers what a linked rule can pass or fail. In Impeccable both check contrast, color and states, which gives double findings. Give each check one home.
- **Confirmed decisions replace the ignore file.** A finding that contradicts a confirmed decision names that decision and is reported as a disagreement, not a defect. This follows the map.
- **Severity by effect on the user**, as in `critique`: blocks the task, serious difficulty, annoyance with a workaround, no real effect.

## `init`

| Verdict | What | Source | Reason |
| --- | --- | --- | --- |
| Take | Read the repository first, treat what it says as a guess, then confirm | `init` | Our facts are spread over the README, glossary, ADRs and closed maps |
| Take | Ask only about gaps that matter, at most three questions per round | `init` | Keeps the interview short |
| Take | For an existing file, ask what is stale or missing. Never overwrite it silently | `init`, `document` | Protects confirmed decisions |
| Take | Write only confirmed facts and mark open ones as open | `init` | Later commands treat the file as truth |
| Take | Keep product facts and visual choices apart. Leave out empty sections | `init`, `document` | One owner per fact |
| Take | Resume the command that called `init` | `init` | A missing file should not end the task |
| Translate | Sections of `PRODUCT.md`: keep users, purpose, positioning, operating context, limits, principles and accessibility | `init` | They answer [issue 232](https://github.com/almeidajr/ProcessScope/issues/232). Terms stay in `GLOSSARY.md` |
| Translate | Sections of `DESIGN.md`: colors, typography, layout, shapes and components, plus behavior | `document` | The format has no place for commands, keys, messages, states or the live table. Ours needs them |
| Translate | Scan code for values: `window_style` and the decisions instead of CSS tokens | `document` | The values already live there |
| Translate | Colors by role, with light, dark and contrast values | `document` | Under a contrast theme the value is a system color, not a fixed one |
| Translate | States of each control: normal, hover, pressed, focused, disabled, selected | `document`, `operate` | Our table also needs "selected without focus" |
| Drop | Platform and stack questions, the image-first choice, live mode | `init` | ADR 0001 settles the platform |
| Drop | JSON sidecar, component snippets, tonal ramps, fingerprint | `document` | They feed Impeccable's own viewer and cost 464 words |
| Drop | Creative North Star, mood words, named rules, seed mode | `document` | The reference is Windows 11 and Task Manager |
| Drop | YAML tokens | `document` | No tool of ours reads them, and they would copy values that the code owns |

Impeccable splits this work on purpose: `init` interviews and never writes `DESIGN.md`, and `document` scans the code. Our one command should keep two parts, each finished and confirmed on its own.

## `shape`

| Verdict | What | Source | Reason |
| --- | --- | --- | --- |
| Take | Two or three related questions, one round by default, a second only for a real gap | `shape` | Short and bounded |
| Take | A precise request needs only a short confirmation | `shape` | A small change must not cost an interview |
| Take | "What must remain untouched? What would make the result feel wrong even if it looked polished?" | `shape` | Finds limits that people rarely state |
| Take | Ask for real content with minimum, typical and maximum ranges | `shape` | A table of 1 row and one of 5,000 need different answers |
| Take | Brief of three to five bullets when settled, the full form only when not | `shape` | Keeps the brief readable |
| Take | Stop after the brief is confirmed. Without a person, mark assumptions and stop | `shape` | The clear end of this command |
| Translate | States: first observation, empty, no filter match, degraded, failed, paused, stopped, ended row | `shape` | Replaces web states such as sign-in and permissions |
| Translate | Interaction: which command, where it appears, its keys, its screen reader name, and what happens during a refresh | `shape` | Impeccable asks about "affordances" but never about menus or keys |
| Translate | Direction: name the built-in control and the Windows pattern it follows | `shape`, `operate` | Replaces the choice of a visual world |
| Translate | Limits: smallest window, display scale, text size, contrast themes | `shape` | Replaces screen widths |
| Drop | Phase 2, the visitor mode and the handover to `new-work` | `shape` | These invent a look. Ours is settled |

`shape` does not save its brief. Where ours goes, and how it fits with specs and issues, is open in [issue 239](https://github.com/almeidajr/ProcessScope/issues/239).

## `critique`

| Verdict | What | Source | Reason |
| --- | --- | --- | --- |
| Take | Finish the design judgment before any measured result | `critique` | Otherwise the measured list sets the opinion |
| Take | Follow each control's failure path in the code. Never judge behavior from a picture | `critique` | A screenshot cannot show what a failed copy does |
| Take | Report all findings, grouped by severity, in plain words: problem, reason, fix, place | `critique` | A person can act on it without a code table |
| Take | Name what works, in two or three points | `critique` | Tells `polish` what to leave alone |
| Take | Compare with earlier findings only after the report is complete | `critique` | Keeps the new review honest |
| Take | One closing question that names the next work | `critique` | Hands over without starting a fix |
| Translate | The trust test: "a category-fluent user can trust the interface immediately or must pause at every subtly-off component" | `operate` | Our version: would someone who knows Task Manager and Windows 11 pause here? |
| Translate | "Earned familiarity" instead of a distinct look | `operate` | `critique` asks whether another product could use the design unchanged. For a Windows tool, a familiar look is the goal |
| Translate | Layout questions: reading order, grouping, density, adaptation, extremes | `layout` | Ask them for the command bar, table, message bar and status line, at the smallest and a large window |
| Translate | Type questions: clear roles, same role looks the same, numbers line up | `typeset` | Real risk here, because the window uses two fonts |
| Translate | Reduction: is anything repeated, decorative or in the way? | `distill` | Useful as one question, not as a command |
| Translate | The ten heuristics as a list of topics without scores | `critique-rubric` | Each topic finds different defects. The score adds none |
| Translate | The user walks: one expert with only a keyboard, one with a screen reader, one from `PRODUCT.md` | `critique-rubric` | Three tasks to try, not five biographies |
| Drop | At most four visible options or items per group | `critique-rubric` | False alarms on a dense table. Windows menu guidance allows [groups of seven](https://learn.microsoft.com/en-us/windows/win32/uxguide/cmd-menus) |
| Drop | Generous space, no sidebars, one primary action, no jargon | `distill`, `critique-rubric` | They fight the density and the terms that developers want. `operate` itself allows both |
| Drop | Body text of at least 16 px, 45 to 75 characters per line, balanced headings | `typeset`, `craft-floor` | We have no prose. The window uses 14 px text, the Windows body size recorded in [issue 101](https://github.com/almeidajr/ProcessScope/issues/101#issuecomment-8203080718) |
| Drop | Detector, overlay, alignment measurement, snapshot program, score, trend | `critique` | They read web pages or keep scores |
| Drop | Emotional journey, peak-end rule, provocative questions | `critique` | Nothing to act on in a monitoring tool |
| Open | Two independent helper agents | `critique` | Impeccable runs native apps through the design review alone. [Issue 238](https://github.com/almeidajr/ProcessScope/issues/238) decides |

## `audit`

Start from `audit.native`, not from `audit`: its fourth dimension, platform conformance, is the closest to our goal. Two things must change. It reads source code only, while ours must run the window. And its rules come from phones.

| Verdict | What | Source | Reason |
| --- | --- | --- | --- |
| Take | "Check what's measurable and verifiable in the implementation." | `audit` | Draws the line to `critique` |
| Take | Document and don't fix | `audit` | Keeps the review separate from the change |
| Take | For each issue: place, effect on users, rule broken, fix, command | `audit.native` | The rule link makes a finding checkable |
| Take | Group repeated causes. Verify before reporting. Keep trivial findings few | `audit.native` | Ten findings with one cause need one fix |
| Translate | Accessibility: names, roles and states in UI Automation, tab order, visible focus, color never alone, text at 225%, contrast of 4.5 to 1 | `audit.native` | VoiceOver and TalkBack become UI Automation. The [Windows checklist](https://learn.microsoft.com/en-us/windows/apps/design/accessibility/accessibility-checklist) has the same contrast limit |
| Translate | Performance: time to answer a message, drawing only changed rows, steady handles and GDI objects, own processor use | `audit.native` | Limits exist in the [acceptance criteria](https://github.com/almeidajr/ProcessScope/issues/103#issuecomment-8219102287) |
| Translate | Theming: light, dark and contrast themes, switched while the window runs, and the fallback without the dark theme | `audit.native` | A fixed color is correct here if it is in `DESIGN.md` and has a contrast value |
| Translate | Platform conformance: built-in controls keep their keys and screen reader support, standard menus and shortcuts, no painted replacement | `audit.native` | Our most important dimension. Its signs of a ported website become signs of a window that does not belong to Windows 11 |
| Translate | Adaptivity: display scale, text size, smallest and maximized window, a move between monitors | `audit.native` | Replaces phone, tablet and rotation |
| Drop | Scores, rating and total | `audit.native` | Same reason as in `critique` |
| Drop | Touch targets of 44 px or 48 dp, gestures, safe areas, folding screens | `audit.native` | Phone rules. Take Windows control sizes from [issue 226](https://github.com/almeidajr/ProcessScope/issues/226) |
| Drop | The RTL page rules, layout thrashing, bundle size, image loading | `audit` | Web only |
| Drop | Implementation integrity as a dimension | `audit` | It means running the detector and looking for generic design |

## `clarify`

This playbook transfers best. Nearly all of it is about language, and it is already short.

| Verdict | What | Source | Reason |
| --- | --- | --- | --- |
| Take | Read the whole path, not single strings | `clarify` | The same problem appears in the title, message bar and status line |
| Take | For each state: "the one fact the user needs now", the next action, then only support that changes the decision | `clarify` | An order, not a style wish |
| Take | An error says what failed, why if known, and how to recover. "Do not promise a cause or resolution the system cannot know." | `clarify` | Matches the [error guidance](https://learn.microsoft.com/en-us/windows/win32/uxguide/mess-error): problem, cause, solution |
| Take | Same noun and verb for the same thing. Say each idea once | `clarify` | `GLOSSARY.md` already fixes our terms |
| Take | Ask before changing a factual claim or a term that may belong to the domain | `clarify` | "Working Set" must not become "RAM" |
| Take | Separate the empty cases: nothing yet, no match, failed | `clarify` | Each needs a different next step |
| Take | The screen reader name agrees with the visible label | `clarify` | Applies to UI Automation as it stands |
| Translate | Long text: names, causes and counts at the smallest window and 225% text | `clarify` | Replaces target widths and 200% zoom |
| Translate | Labels: menu items, access keys, ellipsis, column headers, sentence case | `clarify` | Windows has its own [label rules](https://learn.microsoft.com/en-us/windows/win32/uxguide/cmd-menus) |
| Translate | Codes never stand alone as the message | `clarify` | Our readers are developers, so the technical cause stays, after the plain sentence |
| Translate | Which text a screen reader announces and which stays silent | `clarify` | It only says to announce errors. A live window must also limit it |
| Drop | Alt text, links, placeholder rules for forms, payment and privacy tone | `clarify` | No such content |
| Open | Messages that can be translated, and room for longer languages | `clarify` | See [new questions](#new-questions-for-the-map) |

## `harden`

| Verdict | What | Source | Reason |
| --- | --- | --- | --- |
| Take | "Designs that only work with perfect data aren't production-ready." | `harden` | The purpose in one line |
| Take | Provoke each case, and say what produced the evidence and what stayed untested | `harden` | Stops claims from reading code only |
| Take | Add a regression test for each confirmed fix, if the tests can drive it | `harden` | Our window tests can |
| Translate | Extreme data: very long names, one letter, escaped control and direction characters, CJK, emoji, 0, 1 and thousands of rows | `harden` | Process names replace user content |
| Translate | Failures: degraded and failed captures, stopped engine, access denied, blocked clipboard | `harden` | Replaces HTTP status codes and offline mode |
| Translate | Races: a process ends while its menu is open, a PID is reused, a refresh arrives during a click, closing during a capture | `harden` | Replaces double submission. This is where a live table breaks |
| Translate | Interruptions: sleep and resume, theme, scale or text size changed while running, lost focus during a mouse drag | `harden` | Replaces interrupted touch gestures |
| Translate | Overflow: wrap a message, shorten a cell, and say where the full text can be read | `harden` | The CSS is useless, the question is not |
| Translate | Leaks: handles, GDI objects and user objects after many changes | `harden` | Replaces event listeners and timers |
| Translate | Empty states: no observation yet, no filter match, failed before the first list | `harden`, `onboard` | We have no `onboard` command, so provoking them belongs here. `clarify` writes their text |
| Drop | All CSS and JavaScript samples, browser support, server validation, rate limits, slow networks, images | `harden` | Web only |
| Drop | Translation, RTL layout, calendars, currency and plural rules, unless `PRODUCT.md` asks for them | `harden` | They are 446 words, the longest section. Unicode in process names stays |

## `polish`

| Verdict | What | Source | Reason |
| --- | --- | --- | --- |
| Take | "Polish is refinement, never concealed redesign." If the concept is wrong, say so and stop | `polish` | The rule that the map already chose |
| Take | Name the cause before fixing: missing shared value, one-off that should use the shared one, mismatch with the rest, or local defect | `polish` | Decides where to fix it |
| Take | Triage: broken or misleading, then missing states, then flow and consistency, then visual details, then cleanup | `polish` | Stops early work on details |
| Take | Use earlier findings as one input, and still look independently | `polish` | The list may be old or incomplete |
| Take | "A detector result is defect evidence, not proof of quality." | `polish` | Applies to tests and measurements too |
| Take | Walk the whole path again at the end. Write down intentional exceptions. Leave no unrelated changes | `polish` | The clear end of this command |
| Translate | Compare with `DESIGN.md`, `window_style` and the neighboring controls | `polish` | Replaces tokens and components |
| Translate | Read findings from `audit` as well as `critique`, check each one again, then close it | `polish` | Repairs the lost handover |
| Translate | Details to look at: edges and baselines across the command bar and table, spacing in multiples of 4, icon alignment, number alignment, clipped text, focus outline | `polish`, `layout`, `typeset` | The few details that a native window can control |
| Translate | Correct optical alignment only after seeing the real window | `layout` | Calculated centers can look wrong at 125% or 150% |
| Translate | Final walk: mouse and keyboard, light, dark and contrast, two scales, large text | `polish` | Replaces browsers, widths and touch |
| Drop | Snapshot commands, design hook, image shift, font loading, motion | `polish` | Web or tooling |

`polish` may align, match and complete. It should ask before it changes wording that states a fact, moves a command, changes a shortcut or adds an element.

## Files without a command of their own

- **`SKILL`:** take two ideas. "Refinement preserves; redesign replaces" separates small from large changes, and the small craft file loads before any UI edit. Ours are the platform rules. Drop the modes, the no-argument menu, the launcher and the alias commands. With seven commands, one line each in the main file is enough.
- **`craft-floor`:** keep its form, a short list that loads before every UI edit. Of its content, contrast, states, real content and errors with recovery survive. Two rules are wrong for us: it tells agents to restyle scroll bars, carets and selection instead of leaving the defaults, and it forbids system fonts as display type.
- **`operate`:** the most useful file for our taste. Keep "The bar is earned familiarity. The tool should disappear into the task.", density as a right, and the ban on custom scroll bars and odd controls. Its accent color rule is optional, because the window uses no accent color today. Drop its motion times and loading skeletons.
- **`optimize`:** not on the ticket's list, but its first line fits `audit`: find the real bottleneck, fix it, then measure. The rest is web only.

## Gaps that Impeccable does not cover

Searches over `SKILL` and all reference files found no mention of menu bars, access keys, forced colors, title bars, a second monitor or UI Automation. "Status bar" appears only for phones. Context menus, sorting and high contrast each get a passing mention.

| Gap | What a Win32 tool needs | Commands | Starting point |
| --- | --- | --- | --- |
| Menus and commands | Every command reachable without the context menu, groups and order, bullets or check marks, disabled or removed items, ellipsis, no submenu without need | `shape`, `audit` | [Menus](https://learn.microsoft.com/en-us/windows/win32/uxguide/cmd-menus), [issue 104](https://github.com/almeidajr/ProcessScope/issues/104#issuecomment-8205509645) |
| Access keys and shortcuts | The difference between them, unique letters, standard meanings, where a user learns them, keys that another program takes | `shape`, `clarify`, `audit` | [Keyboard](https://learn.microsoft.com/en-us/windows/win32/uxguide/inter-keyboard) |
| Live table | Values that change while rows stay, when rows may move, selection that follows its process, ties, marks, scroll position, an ended row under an open menu | `shape`, `critique`, `harden` | [Issue 99](https://github.com/almeidajr/ProcessScope/issues/99#issuecomment-8201821311). The [list view guidance](https://learn.microsoft.com/en-us/windows/win32/uxguide/ctrl-list-views) says nothing about live data |
| Contrast themes | System colors in matching pairs, gray only for disabled items, borders where colors vanish, all four built-in themes, a switch while running | `audit`, `harden` | [Contrast themes](https://learn.microsoft.com/en-us/windows/apps/design/accessibility/high-contrast-themes), written for WinUI |
| Light and dark with undocumented parts | What the window does when a dark theme name disappears | `audit`, `harden` | [Issue 227](https://github.com/almeidajr/ProcessScope/issues/227) |
| Display scale and text size | Two separate settings that change while running, and a window that moves between monitors | `audit`, `harden`, `polish` | [Issue 228](https://github.com/almeidajr/ProcessScope/issues/228) |
| Screen reader noise | One announcement per problem, none for routine changes, no focus events from a refresh | `clarify`, `audit` | [Issue 103](https://github.com/almeidajr/ProcessScope/issues/103#issuecomment-8219102287) |
| Selection and focus | Selected, selected without focus, hovered and focused look different. Focus returns after a menu, message or window switch | `critique`, `audit`, `polish` | [Issue 227](https://github.com/almeidajr/ProcessScope/issues/227) |
| Where information goes | Title, message bar, status line, cell or tooltip. What is important enough for which | `shape`, `clarify` | [Issue 100](https://github.com/almeidajr/ProcessScope/issues/100#issuecomment-8202691451) |
| Window behavior | Default, smallest and maximized size, position, what is remembered, taskbar and Alt+Tab | `shape`, `harden` | [Window management](https://learn.microsoft.com/en-us/windows/win32/uxguide/win-window-mgt) |
| Cut-off text | How to read a full name or value in a narrow column | `harden`, `polish` | [Issue 226](https://github.com/almeidajr/ProcessScope/issues/226) |
| Limits of styling | Which hook to use, its status as documented or not, and when to leave a control alone | `shape`, `polish` | [Issue 227](https://github.com/almeidajr/ProcessScope/issues/227) |
| The tool's own cost | It appears in its own table, so waste distorts what it shows | `audit` | [Overhead checks](overhead.md) |
| Evidence from a native window | Screenshots, UI Automation tree, real input, scripted states, settings that are restored after a crash | `critique`, `audit`, `polish` | [Issue 230](https://github.com/almeidajr/ProcessScope/issues/230) |

The Win32 UX pages were written for Windows 7 and say so. [Issue 226](https://github.com/almeidajr/ProcessScope/issues/226) decides which of their rules still hold.

## New questions for the map

Nothing here contradicts a settled decision. Three points need an answer:

1. **Is ProcessScope English only?** No record says so. The answer decides whether `clarify` and `harden` check translation, longer languages and number formats. It belongs to [issue 232](https://github.com/almeidajr/ProcessScope/issues/232).
2. **Does `init` finish `PRODUCT.md` and `DESIGN.md` separately?** The map gives both to one command, while Impeccable splits them, because one comes from an interview and the other from code. This belongs to [issue 237](https://github.com/almeidajr/ProcessScope/issues/237).
3. **Where do findings live between commands?** Copying Impeccable would keep `critique` findings and lose those of `audit`. This belongs to [issue 238](https://github.com/almeidajr/ProcessScope/issues/238).

## Method and limits

- **Read in full:** the 16 files named in the ticket, `routing`, `mode-operate`, `adapt.native`, `ios` and `android`. `onboard` and `optimize` were only skimmed.
- **Searched:** all reference files for the gaps, and the source of Impeccable's own program, where the command for audit reports can only write them. None of its programs was run.
- **Section lengths** leave out headings and code blocks, so the share of machinery is a lower limit.
- **Checked on Microsoft Learn:** the pages for menus, keyboard, list views, window management, error messages, contrast themes and the accessibility checklist.
- **Not checked:** other platform rules, which belong to issues 226, 227 and 228. No playbook was tried on an agent, so the verdicts and lengths are judgments.
