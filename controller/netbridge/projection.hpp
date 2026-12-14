#pragma once
#include <nlohmann/json.hpp>
extern "C" {
#include "gcs_model.h"
}

namespace gcs {
// Consumes the supplied TelemetryClient::snapshot(), never wire bytes.
// The SDK owns sequence ordering, source/check ages, GPS pairing and cache reads.
gcs_sample_t project(const nlohmann::json& snapshot, const nlohmann::json& coordinates,
                     uint64_t view_sequence);
nlohmann::json project_json(const nlohmann::json& snapshot, const nlohmann::json& coordinates,
                           uint64_t view_sequence);
}
