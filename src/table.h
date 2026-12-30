#pragma once
#include "snapshot.h"
#include <span>
#include <string>

auto process_table(process_rows rows) -> std::string;
auto monitoring_table(std::span<const observed_process> processes, std::span<const process_info> departures)
    -> std::string;
