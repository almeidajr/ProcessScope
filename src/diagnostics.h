#pragma once
#include "capture_failure.h"
#include "collection.h"
#include <string>

auto describe_capture_failure(capture_failure failure) -> std::string;
auto warning_for(capture_failure native) -> std::string;
auto warning_for(collection_failure failure) -> std::string;
