#include "native.h"
#include "projection.hpp"
#include "runtime_config.hpp"
#include <netbridge/telemetry.hpp>
#include <cstdio>
#include <memory>
#ifdef GCS_NETBRIDGE_HAS_CLOUD
#include <netbridge/core.hpp>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#endif
namespace {
struct Client {
    netbridge::Json config;
    netbridge::TelemetryClient sdk;
    uint64_t sequence=0;
#ifdef GCS_NETBRIDGE_HAS_CLOUD
    std::unique_ptr<netbridge::Client> cloud;
    std::string cloud_sample, cloud_session, cloud_boot;
    uint64_t cloud_sequence=0;
#endif
    explicit Client(netbridge::Json cfg):config(std::move(cfg)),sdk(config) {
#ifdef GCS_NETBRIDGE_HAS_CLOUD
        if (config.value("profile","")!="full" || !config.value("gcs_live_cloud",true)) return;
        try {
            const auto id=config.at("console_identity").get<std::string>();
            const auto identities=netbridge::Json::parse(std::ifstream(
                std::filesystem::u8path(config.at("identities_file").get<std::string>())));
            const auto& identity=identities.at(id);
            if (config.value("auth_mode","")!="protected" || config.at("endpoint")==config.at("cloud_endpoint") ||
                identity.at("role")!="reader" || identity.at("secret")!=config.at("console_secret")) return;
            auto bounded=config;
            bounded["max_points"]=std::min(8192, config.at("max_points").get<int>());
            bounded["point_decode_queue"]=1;
            cloud=std::make_unique<netbridge::Client>(std::move(bounded),id,config.at("console_secret"));
        } catch(const std::exception&) {
            // A can still be used if the optional B service or its configuration is unavailable.
        }
#endif
    }
};
}
extern "C" unsigned gcs_netbridge_abi(void) { return 2; }
extern "C" unsigned gcs_netbridge_sample_size(void) { return sizeof(gcs_sample_t); }
extern "C" const char *gcs_netbridge_sdk_version(void) { return GCS_NETBRIDGE_SDK_VERSION; }
extern "C" unsigned gcs_netbridge_cloud_size(void) { return sizeof(gcs_live_cloud_frame_t); }
extern "C" void *gcs_netbridge_open(const char *path, char *error, unsigned size) {
    try {
        if (!path || !*path) throw std::runtime_error("transport config is required");
        auto config=netbridge::load_config(path);
        gcs::validate_receiver_config(config);
        const auto profile=config.value("profile","");
        if ((profile!="readonly" && profile!="full") || config.value("role","")!="ground" ||
            config.value("auth_mode","")!="protected")
            throw std::runtime_error("protected readonly/full ground role required");
        return new Client(std::move(config));
    } catch(const std::exception& e) { if(error && size) std::snprintf(error,size,"%s",e.what()); return nullptr; }
}
extern "C" int gcs_netbridge_poll(void *handle, gcs_sample_t *sample, bool *router) {
    if (!handle || !sample || !router) return -1;
    try {
        auto& client=*static_cast<Client*>(handle);
        auto state=client.sdk.snapshot();
        *router=state.value("router_connected",false);
        *sample=gcs::project(state,client.config.value("gcs_coordinates",netbridge::Json::object()),++client.sequence);
        return 0;
    } catch(const std::exception&) { return -1; }
}
extern "C" void gcs_netbridge_close(void *client) { delete static_cast<Client*>(client); }
extern "C" int gcs_netbridge_poll_cloud(void *handle, gcs_live_cloud_frame_t *out) {
#ifdef GCS_NETBRIDGE_HAS_CLOUD
    if (!handle || !out) return -1;
    try {
        auto& state=*static_cast<Client*>(handle);
        if (!state.cloud) return -1;
        if (!state.cloud->points_online()) return 0;
        auto sample=state.cloud->points();
        if (!netbridge::valid_points(sample,8192)) return 0;
        if (sample.boot_id()==state.cloud_boot && sample.source_session_id()==state.cloud_session &&
            (sample.source_sample_id().empty() ? sample.seq()==state.cloud_sequence :
             sample.source_sample_id()==state.cloud_sample)) return 1;
        out->source_points=sample.count();
        out->count=std::min(unsigned(GCS_LIVE_MAX_POINTS),sample.count());
        out->simulated=sample.source_mode()=="simulated";
        std::snprintf(out->frame,sizeof(out->frame),"%s",sample.frame_id().c_str());
        for (unsigned i=0;i<out->count;++i) {
            const size_t source=size_t(i)*sample.count()/out->count;
            for (unsigned axis=0;axis<3;++axis) {
                uint32_t bits=0;
                for (unsigned b=0;b<4;++b) bits|=uint32_t(uint8_t(sample.xyz()[source*12+axis*4+b]))<<(8*b);
                std::memcpy(&out->xyz[i][axis],&bits,sizeof(bits));
            }
        }
        state.cloud_boot=sample.boot_id();
        state.cloud_session=sample.source_session_id();
        state.cloud_sample=sample.source_sample_id();
        state.cloud_sequence=sample.seq();
        return 2;
    } catch(const std::exception&) { return 0; }
#else
    (void)handle;
    (void)out;
    return -1;
#endif
}
