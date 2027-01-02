# PROTOTYPE. Builds Release with the presets of this PC.
. ./.github/scripts/Initialize-WindowsDebugBuild.ps1 | Out-Null
cmake --preset local-x64-release | Select-Object -Last 2
cmake --build --preset local-x64-release --target ProcessScope ProcessScopeTests
