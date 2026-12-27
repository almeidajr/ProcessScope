# ProcessScope

ProcessScope is an early-stage Windows process explorer intended to provide a lightweight, developer-focused view of running processes. It is also a project for learning modern C++ and native Windows development.

## Direction

The intended scope includes exploring process details and hierarchy, monitoring CPU and memory usage, and inspecting information such as loaded modules, connections, and command lines. These are goals, not implemented features.

## Current status

The executable currently contains only `src/main.cpp`. It prints `Hello CMake.` and exits; process enumeration, monitoring, and a user interface are not implemented yet. Tests remain placeholders.

## Build and run

ProcessScope targets Windows x64 and uses C++20, CMake, Ninja, MSVC, and the Windows Implementation Library (WIL) through vcpkg. Install Visual Studio with the Desktop development with C++ workload and Windows SDK, CMake 3.25 or newer, Ninja, and vcpkg.

Open the project folder in Visual Studio, select an x64 Debug or Release CMake preset, and choose Build All. Run the `ProcessScope` target from Visual Studio.

The shared `x64-debug` and `x64-release` presets require `VCPKG_ROOT` to point to a vcpkg installation. Machine-specific settings can be placed in the gitignored `CMakeUserPresets.json`; the local presets on this machine use Visual Studio's bundled vcpkg.

## Contributing

See the [contributing guide](CONTRIBUTING.md) for the issue and pull request workflow.
