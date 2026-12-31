# C++ guidelines

Use ISO C++23 and the [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines). Use the repository's [build presets](../README.md#build-and-run) and vcpkg manifest. Keep headers self-contained and use `#pragma once`. Adopt precompiled headers when build measurements justify them. Defer modules until there is a concrete reason to adopt them.

## Naming and formatting

Use the standard-library style in [NL.8–NL.10](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines#nl8-use-a-consistent-naming-style). Use lowercase names with underscores for first-party identifiers such as `collected_snapshot`, `collect_processes`, and `process_id`. Reserve `ALL_CAPS` for macros. Preserve names from Windows and third-party APIs. Use the repository's `.clang-format` for layout.

Name Boolean variables, parameters and predicates so they read as affirmative statements that can be true or false. Use `is_` for state (`is_ready`), `has_` for existence (`has_children`), `can_` for capability (`can_write`), `should_` for policy (`should_retry`), and `was_` or `will_` for time (`was_processed`, `will_expire`). Prefer `is_enabled` over `is_disabled` and `is_ready` over `is_not_ready` to avoid double negatives at call sites. Follow established standard library conventions where applicable, such as `empty()`, `contains()` and `starts_with()`.

## Functional core and Windows boundaries

- Keep business logic deterministic. Collect process data at the Windows boundary, then pass ordinary C++ values to functions that filter, sort, and compute results. Keep `windows.h`, Win32 types, and WIL resource wrappers at the boundary.
- Prefer pure functions, value semantics, and immutable inputs. Use free functions for stateless operations. Pass dependencies through function or constructor parameters and keep mutable state scoped to its owner.
- Use ranges, views, algorithms, and lambdas when they make a transformation easier to read. Use local mutation or a loop when it makes the work clearer or avoids unnecessary copies. Keep borrowed data and views within the lifetime of their source.
- Use RAII. Adopt owned Windows resources into a WIL wrapper that matches the API's cleanup function and invalid value. Pass borrowed resources without transferring ownership. Use standard containers and value types for ordinary data.
- Use UTF-16 at Windows API boundaries and preserve native paths for round trips. Use UTF-8 for project-controlled text formats and convert explicitly where representations meet.

## Results and failures

- Use `std::optional<T>` when a value may be absent and the caller needs only to know whether it is present.
- Use `std::expected<T, E>` when the caller can act on a typed failure. Use `std::variant` when the operation can produce several distinct valid outcomes.
- Keep exceptions enabled for failures ordinary callers cannot handle locally, such as allocation failure. Catch and translate exceptions before they escape a Windows callback or another boundary that requires a status result.

For example, a process can appear in a list even when access to its executable path is denied. Return the path lookup failure as a typed result and retain the process and data already collected. If a refresh cannot obtain a new snapshot and the caller can retain the previous one or offer a retry, return a typed refresh failure.

Use GoogleTest and CTest for project tests. Exercise pure functions directly with fixed inputs and verify both successful results and failures that callers handle.

## SonarQube rules

CI blocks a PR on any new SonarQube issue, and SonarQube's C++ rules do not run locally. Apply these rules, which have failed earlier PRs, while writing:

- **S3574:** Let a lambda deduce its return type when the deduced type is already the one you want, also when its only `return` is a conditional such as `is_done ? std::optional{0} : std::nullopt`.
- **S7040:** Write escape sequences in delimited form, such as `\u{2026}` and `\x{1b}`.
- **S6177:** Put `using enum` in a scope that names many constants of the same enum.
- **S3806:** Match the on-disk letter case in `#include` paths, such as `<Windows.h>` and `<TlHelp32.h>`.
- **S7172:** Test presence with `has_value()` when an `std::optional` or `std::expected` holds a value that itself converts to `bool`, such as an integer.
- **S3608:** Name each captured variable in a lambda capture list.
- **S1188:** Give a lambda at most 20 lines, in tests too. Move the rest to a named function.
- **S1820:** Give a class or struct at most 20 fields. Group fields that belong together in a struct of their own.
- **S6004:** Declare a variable in the `if` or `switch` initializer when only that statement uses it.
- **S936:** Take a function's address with `&`, such as `&CreateToolhelp32Snapshot`.
- **S2738, S1181:** Catch the specific type you can handle, such as `std::system_error`. Keep `catch (...)` and `catch (const std::exception&)` for `main` and `noexcept` boundaries.
- **S112:** Throw a specific exception type, such as `std::system_error` or `std::invalid_argument`, in tests too.
- **S5008:** Give a pointer a meaningful type, such as `HANDLE`, instead of `void*`.
- **S1669:** Choose names other than context-sensitive keywords such as `module`, `import`, `final` and `override`.
- **S5213:** Take a callable that is only used during the call as a template parameter. Keep `std::function` for callables that are stored.
- **S1238:** Pass large structs, such as a table of API functions or a pair of optional indexes, by reference to `const`.
- **S5827:** Use `auto` when the initializer already names the type, also through a macro such as `RGB`.
- **S3776:** Give a function a cognitive complexity of at most 25. Each branch counts one more for every level it is nested in, so move a nested branch to a function of its own.
- **S1448:** Give a class at most 35 methods, private ones included. Count them before adding one. Make a helper that needs no private state a `static` function in the source file.
- **S3230:** Initialize a data member in the class when its initial value does not depend on a constructor parameter.
- **S1186:** Give every function and lambda a body that does something, in tests too. If one has to be empty, say why in a comment inside it.

When SonarQube reports issues on a PR, list them before pushing the fix:

```powershell
(Invoke-RestMethod 'https://sonarcloud.io/api/issues/search?componentKeys=almeidajr_ProcessScope&pullRequest=<number>&resolved=false&ps=500').issues | Format-Table rule, component, line, message -Wrap
```

In the same PR as the fix, update the list above for every `cpp:` rule reported. Add a missing rule as one line with its key and what to write instead. If the rule is already listed, sharpen its wording so it covers the new case.
