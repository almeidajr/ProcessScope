#pragma once
#include "snapshot.h"
#include <string>

auto process_table(process_rows rows) -> std::string;
auto monitoring_table(const process_rows& rows, const process_changes& changes) -> std::string;
