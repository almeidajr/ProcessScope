#pragma once
#include "snapshot.h"
#include <string>

auto process_table(process_snapshot snapshot) -> std::string;
auto monitoring_table(process_snapshot snapshot) -> std::string;
