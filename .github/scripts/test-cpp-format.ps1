#Requires -Version 7.6

$sourceFiles = @(git ls-files -- '*.cpp' '*.c' '*.cc' '*.cxx' '*.h' '*.hpp' '*.hh' '*.hxx' '*.ixx' '*.cppm' '*.inl')
if ($LASTEXITCODE -ne 0) {
    throw 'Could not list tracked C and C++ files.'
}
if ($sourceFiles.Count -gt 0) {
    & "$env:ProgramFiles/LLVM/bin/clang-format.exe" --dry-run --Werror -- @sourceFiles
    if ($LASTEXITCODE -ne 0) {
        throw 'clang-format did not pass.'
    }
}
