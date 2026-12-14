#include "projection.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace gcs {
using Json = nlohmann::json;
static bool number(const Json& value) { return value.is_number() && std::isfinite(value.get<double>()); }
static bool vector(const Json& v, size_t size) {
    return v.is_array() && v.size() == size && std::all_of(v.begin(), v.end(), number);
}
static uint32_t remaining(const Json& snapshot, const std::string& stream, const Json& source) {
    const auto& streams = snapshot.at("streams");
    if (!streams.contains(stream)) return 0;
    const auto& state = streams.at(stream);
    const auto age = source.value("age_s", Json(nullptr));
    const auto message_age = state.value("message_age_s", Json(nullptr));
    const auto stale = state.value("stale_after_ms", Json(nullptr));
    if (!number(age) || !number(message_age) || !number(stale) || age < 0 || message_age < 0 || stale <= 0) return 0;
    double result = stale.get<double>() - 1000 * std::max(age.get<double>(), message_age.get<double>());
    return result > 0 ? uint32_t(std::min(60000.0, std::floor(result))) : 0;
}
static void valid(gcs_sample_t& sample, uint32_t bit, uint32_t ttl) {
    if (!ttl) return;
    sample.valid |= bit;
    for (unsigned i = 0; i < GCS_FIELD_COUNT; ++i) if (bit == (1u << i)) sample.valid_for_ms[i] = ttl;
}
gcs_sample_t project(const Json& snapshot, const Json& coordinates, uint64_t sequence) {
    gcs_sample_t out{};
    out.sequence = sequence; // local presentation revision, NOT an upstream sample sequence
    out.per_field_expiry = true;
    out.local_coordinates = true;
    out.test_source = snapshot.value("source_mode", "unknown") != "hardware";
    if (snapshot.value("transmission_mode", "") != "split" || !snapshot.value("online", false) ||
        snapshot.value("input_kind", "") != "live_snapshot") return out;
    const auto& sources = snapshot.at("sources");
    const auto source = [&](const std::string& name) {
        auto v = sources.value(name, Json::object());
        if (v.value("status", "MISSING") != "VALID" || !v.value("usable", false) ||
            !v.value("data", Json(nullptr)).is_object()) return Json::object();
        return v;
    };
    auto odom = source("odometry");
    if (!odom.empty()) {
        const auto& data = odom.at("data");
        auto ttl = remaining(snapshot, "odometry", odom);
        auto position = data.value("position_m", Json(nullptr));
        auto q = data.value("orientation_xyzw", Json(nullptr));
        const auto frame=odom.value("frame_id","");
        if (vector(position, 3)) {
            if (coordinates.value("confirmed",false) && !frame.empty() &&
                frame==coordinates.value("frame_id","") && frame.size()<sizeof(out.position_frame) &&
                frame.find('\0')==std::string::npos)
                std::memcpy(out.position_frame,frame.data(),frame.size());
            for (size_t i=0; i<3; ++i) out.position_m[i] = position[i].get<float>();
            valid(out, GCS_POSITION, ttl);
            // Until axes/origin are confirmed this is explicitly labelled local Z.
            out.altitude_m = out.position_m[2];
            valid(out, GCS_ALTITUDE, ttl);
        }
        if (vector(q, 4)) {
            double x=q[0], y=q[1], z=q[2], w=q[3];
            double norm=x*x+y*y+z*z+w*w;
            if (std::abs(norm-1.0)<.01) {
                out.heading_deg = float(std::atan2(2*(w*z+x*y), 1-2*(y*y+z*z))*180/3.14159265358979323846);
                valid(out, GCS_HEADING, ttl); // local yaw, no compass/NED/ENU inference
            }
        }
        // World-aligned linear velocity and positive-up Z must be confirmed together.
        bool axes = coordinates.value("confirmed", false) && coordinates.value("z_up", false) &&
            !coordinates.value("frame_id", "").empty() &&
            odom.value("frame_id", "") == coordinates.value("frame_id", "") &&
            data.value("linear_velocity_frame_id", "") == coordinates.value("frame_id", "");
        auto velocity = data.value("linear_velocity_mps", Json(nullptr));
        if (axes && vector(velocity, 3)) {
            out.speed_mps = float(std::hypot(velocity[0].get<double>(), velocity[1].get<double>()));
            out.vertical_mps = velocity[2].get<float>();
            valid(out, GCS_SPEED, ttl); valid(out, GCS_VERTICAL, ttl);
        }
        // A local Z coordinate is never silently promoted to relative height.
    }
    auto battery = source("battery");
    if (!battery.empty()) {
        auto voltage = battery.at("data").value("voltage_v", Json(nullptr));
        if (number(voltage) && voltage >= 0) {
            out.battery_voltage_v = voltage.get<float>();
            valid(out, GCS_VOLTAGE, remaining(snapshot, "battery", battery));
        }
    }
    auto gps = source("gps");
    if (!gps.empty()) {
        const auto& data = gps.at("data");
        auto lat=data.value("latitude_deg", Json(nullptr)), lon=data.value("longitude_deg", Json(nullptr));
        auto alt=data.value("altitude_wgs84_m", Json(nullptr)), fix=data.value("fix_status", Json(nullptr));
        if (number(lat) && number(lon) && number(alt) && fix.is_number_integer() &&
            lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 && fix >= 0 && fix <= 2) {
            out.latitude_deg=lat; out.longitude_deg=lon; out.altitude_wgs84_m=alt; out.gps_fix=fix;
            auto ttl=std::min(remaining(snapshot,"gps_status",gps),remaining(snapshot,"gps_fix",gps));
            valid(out, GCS_GPS, ttl);
        }
    }
    // Counts refer to the complete known list; UNKNOWN is kept distinct from DEAD.
    const auto& modules=snapshot.at("modules");
    if (modules.is_array() && modules.size() <= 256) {
        uint32_t ttl=60000;
        for (const auto& m:modules) {
            ++out.modules_known;
            auto health=m.value("validity", "UNKNOWN")=="VALID" ? m.value("health", "UNKNOWN") : "UNKNOWN";
            if (health=="HEALTHY") ++out.modules_healthy;
            else if (health=="DEGRADED") ++out.modules_degraded;
            else if (health=="DEAD") ++out.modules_dead;
            else ++out.modules_unknown;
            if(m.value("validity","UNKNOWN")=="VALID") {
                auto age=m.value("age_s",Json(nullptr)),stale=m.value("stale_after_ms",Json(nullptr));
                if(number(age) && number(stale) && age>=0 && stale>0)
                    ttl=std::min(ttl,uint32_t(std::max(0.0,std::floor(stale.get<double>()-age.get<double>()*1000))));
                else ttl=0;
            }
        }
        const auto& streams=snapshot.at("streams");
        if (streams.contains("modules") && streams["modules"].value("message_fresh", false)) {
            const auto& stream=streams["modules"];
            auto age=stream.value("message_age_s",Json(nullptr)),stale=stream.value("stale_after_ms",Json(nullptr));
            if(number(age) && number(stale) && age>=0 && stale>0) {
                ttl=std::min(ttl,uint32_t(std::max(0.0,std::floor(stale.get<double>()-age.get<double>()*1000))));
                valid(out, GCS_MODULES,ttl);
            }
        }
    }
    return out;
}
Json project_json(const Json& snapshot, const Json& coordinates, uint64_t sequence) {
    auto s=project(snapshot,coordinates,sequence);
    Json values=Json::object(),lifetimes=Json::object();
    auto field=[&](const char* name,uint32_t bit,double value) {
        values[name]=(s.valid & bit)?Json(value):Json(nullptr);
        for(unsigned i=0;i<GCS_FIELD_COUNT;++i) if(bit==(1u<<i)) lifetimes[name]=s.valid_for_ms[i];
    };
    field("altitude",GCS_ALTITUDE,s.altitude_m); field("heading",GCS_HEADING,s.heading_deg);
    field("groundSpeed",GCS_SPEED,s.speed_mps); field("verticalSpeed",GCS_VERTICAL,s.vertical_mps);
    field("batteryVoltage",GCS_VOLTAGE,s.battery_voltage_v);
    // These measurements/semantics are absent from this delivered state contract.
    for(auto name:{"distanceHome","battery","satellites","flightMode"}) { values[name]=nullptr; lifetimes[name]=0; }
    return {{"kind","telemetry"},{"session",snapshot.value("boot_id","")},{"sequence",sequence},
        {"source",s.test_source?"test":"device"},{"values",values},{"valid_for_ms",lifetimes},
        {"altitudeLabel","局部 Z"},{"headingLabel","局部偏航"},{"sdk",snapshot}};
}
}
