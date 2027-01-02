# PROTOTYPE. Does a moving pointer change pixels of the filter box?
pwsh -NoProfile -File build.ps1 2>&1 | grep -iE "error|warning C|FAILED" | head
out/build/local-x64-release/tests/ProcessScopeTests.exe --gtest_also_run_disabled_tests --gtest_filter=prototype_look.DISABLED_hover 2>&1 | grep -aE "Which is|over,|after,|  OK|FAILED  . proto"
