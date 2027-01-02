# Product

What ProcessScope is for and what it must respect. Change this file only to record a decision of the maintainer. How the window looks and behaves is in [DESIGN.md](DESIGN.md), and terms are in [GLOSSARY.md](GLOSSARY.md).

## Purpose

A small, calm process table for Windows 11 whose values you can trust. It is also a project for learning modern C++ and native Windows development.

## Users

1. A developer on their own PC who builds, runs or debugs something.
2. A normal user who opens it instead of Task Manager's process list.

When their needs differ, the developer wins. Exact names and values stay, and explanations help the normal user. Until there is a release, features made only for normal users wait.

## Main job

Show what processes are doing now: which ones use CPU and memory, and which ones just started, ended or restarted. The window often stays open beside an editor, and is sometimes opened for a quick look.

## Promise

- It says when a value is missing, and why. It never shows a guess.
- It documents how each number is measured.
- It never merges two processes that used the same PID, and says when it can't tell.
- Rows stay still while you use them.
- It looks and behaves like part of Windows 11.

## Other tools

It aims to replace Task Manager's process list. Task Manager remains the tool for the rest of the PC, and Process Explorer for more depth. Don't claim that they lack what ProcessScope has.

## Priorities

1. Correct data that says when it isn't
2. A calm and readable table
3. Windows 11 look and behavior
4. More information at once

## Always required

- Windows 11 x64, no elevation and no setup.
- Full keyboard use, screen reader support, contrast themes, display scaling and text size up to 225%.
- Text beside every color mark. Contrast of at least 4.5:1 for normal text and 3:1 for control outlines and icons.
- At most 0.25% of the machine's processor time at 1 second and 0.5% at 0.5 seconds.
- No network access and no telemetry.

## Languages

English only today. en-US and pt-BR are planned for the near future. ProcessScope will then follow the Windows display language, with English as the fallback, and the Windows regional format for numbers, dates and times. New designs must already allow longer text and avoid sentences built from pieces.

## Planned

Process details first, then hierarchy, modules, connections and command lines.

## Undecided

- Stopping or changing processes
- Charts or a performance page
- History and process data on disk
- Alerts
- Running in the tray
- Saved preferences

Until the maintainer decides, ProcessScope is read-only and saves nothing. Don't add these or reserve space for them.
