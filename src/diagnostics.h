#pragma once
#include "capture_failure.h"
#include "collection.h"
#include <string>

auto describe_capture_failure(capture_failure failure) -> std::string;
auto fallback_warning(capture_failure native) -> std::string;
auto collection_warning(collection_failure failure) -> std::string;
