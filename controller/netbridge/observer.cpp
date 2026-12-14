#include <netbridge/core.hpp>
#include <netbridge/files.hpp>
#include "runtime_config.hpp"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <thread>

using netbridge::Json;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

static Json preview(netbridge::Client& client) {
    const auto deadline = std::chrono::steady_clock::now() + 2500ms;
    while (!client.points_online() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(50ms);
    auto sample = client.points();
    if (!client.points_online() || !netbridge::valid_points(sample))
        return {{"code", "NO_FRESH_POINT_FRAME"}};
    auto points = Json::array();
    const unsigned count = std::min(sample.count(), 2048u);
    for (unsigned i = 0; i < count; ++i) {
        const auto source = size_t(i) * sample.count() / count;
        float xyz[3];
        for (unsigned axis = 0; axis < 3; ++axis) {
            uint32_t bits = 0;
            for (unsigned b = 0; b < 4; ++b)
                bits |= uint32_t(uint8_t(sample.xyz()[source*12 + axis*4 + b])) << (8*b);
            std::memcpy(&xyz[axis], &bits, sizeof(bits));
        }
        points.push_back(xyz);
    }
    return {{"code", "OK"}, {"frame", sample.frame_id()}, {"source", sample.source_mode()},
            {"sample_id", sample.source_sample_id()}, {"source_session", sample.source_session_id()},
            {"received_points", sample.count()}, {"input_points", sample.input_count()},
            {"preview_xyz", std::move(points)}};
}

static Json read_action(const std::vector<std::string>& args, Json cfg) {
    gcs::validate_receiver_config(cfg);
    if (cfg.value("profile", "") != "full" || cfg.value("role", "") != "ground" ||
        cfg.value("auth_mode", "") != "protected" || cfg.at("endpoint")==cfg.at("cloud_endpoint"))
        throw std::runtime_error("full protected ground role with separate A/B endpoints required");
    const auto identity = cfg.at("console_identity").get<std::string>();
    auto identities = Json::parse(std::ifstream(fs::u8path(cfg.at("identities_file").get<std::string>())));
    if (identities.at(identity).at("role") != "reader" ||
        identities.at(identity).at("secret") != cfg.at("console_secret"))
        throw std::runtime_error("ground-reader role required");
    auto resolve_ca = [&](const char* key) {
        auto& service = cfg.at(key);
        const auto base = fs::u8path(cfg.at("config_origin").get<std::string>()).parent_path();
        service["ca_file"] = (base / fs::u8path(service.at("ca_file").get<std::string>())).lexically_normal().u8string();
    };
    const auto& action = args[2];
    if (action == "file_list" || action == "file_download") {
        resolve_ca("file_client");
        if (cfg.at("file_client").at("identity") != identity)
            throw std::runtime_error("file identity must match the ground reader");
        netbridge::FileClient files(cfg.at("file_client"));
        if (action == "file_list") return files.list_files();
        if (args.size()!=5 || !netbridge::valid_id(args[3])) throw std::runtime_error("file ID and destination required");
        if (fs::exists(fs::u8path(args[4]))) throw std::runtime_error("download destination already exists");
        const auto metadata = files.get_file_info(args[3]);
        if (!metadata.contains("size")) return metadata;
        auto transfer = files.download_file(args[3], args[4]);
        const auto deadline = std::chrono::steady_clock::now() + 90s;
        while (std::chrono::steady_clock::now() < deadline) {
            auto progress = files.get_transfer_progress(transfer);
            if (progress.value("code", "UNKNOWN") != "RUNNING") return progress;
            std::this_thread::sleep_for(100ms);
        }
        files.pause_download(transfer);
        auto progress = files.get_transfer_progress(transfer);
        progress["code"] = "PAUSED_TIMEOUT";
        return progress;
    }
    if (action == "video_status") {
        resolve_ca("video_client");
        netbridge::VideoClient video(cfg.at("video_client"));
        return {{"status", video.preview_status()}, {"player_url", cfg.at("video_client").at("url")}};
    }
    if (action != "preview" && action != "device" && action != "map" && action != "query")
        throw std::runtime_error("operation outside observer scope");
    netbridge::Client client(cfg, identity, cfg.at("console_secret"));
    if (action == "device") return netbridge::to_json(client.call("device"));
    if (action == "map" && args.size()==4 && netbridge::valid_id(args[3]))
        return netbridge::to_json(client.query_map(args[3]));
    if (action == "query" && args.size()==4 && netbridge::valid_id(args[3]))
        return netbridge::to_json(client.query_command(args[3]));
    if (action != "preview") throw std::runtime_error("valid ID required");
    auto cloud = preview(client);
    auto maps = Json::array();
    for (const auto& value : client.latest_maps()) {
        if (maps.size() == 64) break;
        maps.push_back(netbridge::to_json(value));
    }
    return {{"cloud", std::move(cloud)}, {"maps", std::move(maps)}};
}

int main(int argc, char** argv) {
    try {
        auto args = netbridge::arguments_utf8(argc, argv);
        if (args.size()<3 || args.size()>5) throw std::runtime_error("usage: observe ground-transport.json action [id] [destination]");
        auto cfg = netbridge::load_config(args[1]);
        auto result = read_action(args, cfg);
        std::cout << Json{{"sdk_version", GCS_NETBRIDGE_SDK_VERSION}, {"protocol_major", 1},
                          {"device_id", cfg.at("device_id")}, {"result", std::move(result)}}.dump() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
