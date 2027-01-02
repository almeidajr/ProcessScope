# PROTOTYPE. Builds, then takes all pictures in four parts at once.
pwsh -NoProfile -File build.ps1 2>&1 | grep -iE "error|warning|Linking.*exe"
exe="$(pwd -W)/out/build/local-x64-release/tests/ProcessScopeTests.exe"
cd out/rows/pics && rm -f *.bmp *.png
for p in light dark contrast rest; do ( PROTOTYPE_PART=$p "$exe" --gtest_also_run_disabled_tests --gtest_filter=prototype_rows.DISABLED_pictures > run-$p.log 2>&1 || { echo "FAILED $p"; grep DEATH run-$p.log; } ) & done; wait
for m in light dark; do for v in A B C; do cmp -s steps-$m-$v-1.bmp steps-$m-$v-2.bmp && echo "steps $m $v: same pixels" || echo "steps $m $v: DIFFERENT"; done; done
for s in focused unfocused; do for v in B C; do cmp -s tree-$s-A.txt tree-$s-$v.txt && echo "tree $s $v: same as A" || echo "tree $s $v: DIFFERENT"; done; done
cd ../../..; pwsh -NoProfile -File sheet.ps1
