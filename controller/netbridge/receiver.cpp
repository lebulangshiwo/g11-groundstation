#include <netbridge/telemetry.hpp>
#include "projection.hpp"
#include "runtime_config.hpp"
#include <atomic>
#include <chrono>
#include <csignal>
#include <iostream>
#include <thread>
static std::atomic<bool> stop{false};
int main(int argc,char **argv) {
    try {
        auto args=netbridge::arguments_utf8(argc,argv);
        if(args.size()<2 || args.size()>3) throw std::runtime_error("Usage: gcs-netbridge-receive transport.json [--query]");
        auto config=netbridge::load_config(args[1]);
        gcs::validate_receiver_config(config);
        if(args.size()==3) {
            if(args[2]!="--query") throw std::runtime_error("unsupported operation");
            config["telemetry_auto_query"]=false;
            // v0.8.0 loads the selected reader from the relocatable role files.
            netbridge::TelemetryClient sdk(config);
            auto result=sdk.query();
            std::cout << result.dump() << std::endl;
            return result.value("code", "UNKNOWN")=="OK" ? 0 : 1;
        }
        netbridge::TelemetryClient sdk(config);
        std::signal(SIGINT,[](int){stop=true;}); std::signal(SIGTERM,[](int){stop=true;});
        uint64_t view_sequence=0;
        while(!stop) {
            auto state=sdk.snapshot();
            auto frame=gcs::project_json(state,config.value("gcs_coordinates",netbridge::Json::object()),++view_sequence);
            frame["sdk_version"]=GCS_NETBRIDGE_SDK_VERSION;
            frame["protocol_major"]=1;
            std::cout << frame.dump() << std::endl;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << std::endl; return 1; }
}
