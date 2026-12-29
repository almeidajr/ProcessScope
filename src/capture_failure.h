#pragma once
#include <cstdint>
#include <variant>

enum class windows_operation : std::uint8_t
{
    lookup_module,
    resolve_export,
    convert_name,
    create_snapshot,
    first_entry,
    next_entry
};

enum class native_operation : std::uint8_t
{
    query,
    capacity_limit,
    retry_exhaustion
};

enum class validation_error : std::uint8_t
{
    invalid_result_length,
    truncated_record,
    invalid_offset,
    invalid_thread_count,
    pid_out_of_range,
    invalid_name_range
};

struct windows_failure
{
    windows_operation operation;
    std::uint32_t error;
    // NOLINTNEXTLINE(fuchsia-overloaded-operator): a defaulted comparison always covers every member.
    friend auto operator==(const windows_failure&, const windows_failure&) -> bool = default;
};

struct native_failure
{
    native_operation operation;
    std::int32_t status;
    // NOLINTNEXTLINE(fuchsia-overloaded-operator): a defaulted comparison always covers every member.
    friend auto operator==(const native_failure&, const native_failure&) -> bool = default;
};

using capture_failure = std::variant<windows_failure, native_failure, validation_error>;
