#pragma once
#include <netbridge/telemetry.hpp>

namespace gcs {
inline void validate_receiver_config(const netbridge::Json& config) {
    if (config.value("transmission_mode", "split") != "split")
        throw std::runtime_error("requires five split state streams");
    const auto profile = config.value("profile", "");
    if ((profile == "readonly" || profile == "full") && config.value("role", "") != "ground")
        throw std::runtime_error("read-only state receiver requires the ground role");
}
}
