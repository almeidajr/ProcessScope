#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

auto memory_text(std::optional<std::uint64_t> bytes) -> std::string;
auto cpu_usage_text(std::optional<double> percentage) -> std::string;
// Escapes characters that would break the row or change the text direction. For display only, not for matching.
auto escaped_name(std::string_view name) -> std::string;
