#pragma once
#include "snapshot.h"
#include <Windows.h>

#include <TlHelp32.h>
#include <expected>
#include <string_view>

struct tool_help
{
    decltype(&CreateToolhelp32Snapshot) capture = &CreateToolhelp32Snapshot;
    decltype(&Process32FirstW) first = &Process32FirstW;
    decltype(&Process32NextW) next = &Process32NextW;
};

struct collection_failure
{
    std::string_view operation;
    DWORD error;
};

auto collect_processes(tool_help api) -> std::expected<process_snapshot, collection_failure>;
