#pragma once
#include "snapshot.h"
#include <Windows.h>

#include <TlHelp32.h>
#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <variant>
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

struct measured_snapshot
{
    measured_processes rows;
};

class fallback_snapshot
{
  public:
    fallback_snapshot(listed_processes processes, capture_failure cause) : entries(std::move(processes)), failure(cause)
    {
    }

    [[nodiscard]] auto rows() const& -> const listed_processes&
    {
        return entries;
    }
    [[nodiscard]] auto rows() && -> listed_processes
    {
        return std::move(entries);
    }
    [[nodiscard]] auto native() const -> capture_failure
    {
        return failure;
    }

  private:
    listed_processes entries;
    capture_failure failure;
};

using collected_snapshot = std::variant<measured_snapshot, fallback_snapshot>;
using collection_result = std::expected<collected_snapshot, collection_failure>;

auto collect_processes(const collection_api& api) -> collection_result;

auto interpret_processes(std::span<const std::byte> buffer, std::size_t used)
    -> std::expected<measured_processes, capture_failure>;
