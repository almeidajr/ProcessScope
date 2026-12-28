#pragma once
#include "snapshot.h"
#include <Windows.h>

#include <TlHelp32.h>
#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
#include <winternl.h>

struct tool_help
{
    decltype(&CreateToolhelp32Snapshot) capture = &CreateToolhelp32Snapshot;
    decltype(&Process32FirstW) first = &Process32FirstW;
    decltype(&Process32NextW) next = &Process32NextW;
};

using native_query = decltype(&NtQuerySystemInformation);
auto resolve_query(HMODULE ntdll) -> native_query;

struct collection_api
{
    decltype(&GetModuleHandleW) get_module = &GetModuleHandleW;
    native_query (*resolve)(HMODULE) = &resolve_query;
    tool_help fallback{};
};

struct capture_failure
{
    std::string_view operation;
    std::optional<DWORD> error = std::nullopt;
    std::optional<NTSTATUS> status = std::nullopt;
};

struct collection_failure
{
    capture_failure native;
    capture_failure fallback;
};

struct collection_result
{
    process_snapshot snapshot;
    std::optional<capture_failure> warning = std::nullopt;
};

auto collect_processes(const collection_api& api) -> std::expected<collection_result, collection_failure>;

auto interpret_processes(std::span<const std::byte> buffer, std::size_t used)
    -> std::expected<std::vector<measured_process>, capture_failure>;
