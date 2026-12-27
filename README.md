# ProcessScope

ProcessScope is an early-stage Windows process explorer intended to provide a lightweight, developer-focused view of running processes. It is also a project for learning modern C++ and native Windows development.

## Direction

The intended scope includes exploring process details and hierarchy, monitoring CPU and memory usage, and inspecting information such as loaded modules, connections, and command lines. These are goals, not implemented features.

## Current status

The executable currently contains only `src/main.cpp`. It prints `Hello CMake.` and exits; process enumeration, monitoring, and a user interface are not implemented yet. Tests remain placeholders.

## Build and run

ProcessScope targets Windows x64 and uses C++23. Install Visual Studio with the Desktop development with C++ workload, MSVC Build Tools 14.52 (compiler 19.52.37029) or newer, and a Windows SDK. Use CMake 4.5 or newer, Ninja, and vcpkg. If Visual Studio bundles an older CMake, install CMake separately and put it first on `PATH`. The vcpkg manifest supplies the Windows Implementation Library (WIL).

From an x64 Visual Studio developer shell, configure and build with the shared presets:

```powershell
cmake --preset x64-debug
cmake --build --preset x64-debug
```

Use `x64-release` for a Release build. In Visual Studio, select the matching preset and run the `ProcessScope` target. The IDE also needs to use CMake 4.5 or newer.

The shared `x64-debug` and `x64-release` presets require `VCPKG_ROOT` to point to a vcpkg installation. Machine-specific settings can be placed in the gitignored `CMakeUserPresets.json`; the local presets on this machine use Visual Studio's bundled vcpkg.

## Contributing

See the [contributing guide](CONTRIBUTING.md) for the issue and pull request workflow.
