#ifndef PARAMETER_CONFIG_H
#define PARAMETER_CONFIG_H
#include <iostream>
#include <fstream>
#include <vector>
#include <nlohmann/json.hpp>
#include <filesystem>
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace ns3 {
using json = nlohmann::json;

// 假设你已有这些结构体（已省略定义）
inline std::string GenerateNewConfigFilename(
    const std::string& original_filename,
    int orbitNum,
    int orbitSat,
    const std::string& algo_type,
    uint32_t numBusinesses)
{
    // 找到原文件名最后一个点的位置，方便插入后缀
    size_t dot_pos = original_filename.rfind('.');
    std::string basename = (dot_pos == std::string::npos) ? original_filename : original_filename.substr(0, dot_pos);
    std::string extension = (dot_pos == std::string::npos) ? "" : original_filename.substr(dot_pos);

    // 拼接后缀
    std::string suffix = "_" + std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + "_" + algo_type + "_" + std::to_string(numBusinesses);

    // 生成新文件名
    return basename + suffix + extension;
}

inline void LoadConfigFromFile(
    const std::string& filename,
    ConstellationConfig& config,
    UserConfig& user,
    GatewayConfig& gateway,
    std::vector<Coordinate3D>& gatewayCoords,
    Vector nocc_location,
    BusinessConfig& business,
    uint32_t& numBusinesses,
    //PolicyConfig& policy,
    uint32_t& slot_duration,
    uint32_t& slot_time,
    double& simulate_end,
    std::string& algo_type,
    int& orbitNum,
    int& orbitSat
) {
    std::ifstream ifs(filename);
    if (!ifs.is_open()) {
        std::cerr << "Failed to open config file: " << filename << std::endl;
        return;
    }

    json j;
    ifs >> j;

    // 找到 domainName == "XW" 的星座
    for (const auto& c : j["constellations"]) {
        if (c["domainName"] == "DGM") {
            config.domainName = c["domainName"];
            config.tle = c["tle"];
            config.commParams.minElevation = c["commParams"]["minElevation"];
            config.commParams.beamCount = c["commParams"]["beamCount"];
            config.commParams.islRate = c["commParams"]["islRate"];
            config.commParams.beamCapacity = c["commParams"]["beamCapacity"];
            config.orbitNum = c["orbitNum"];
            config.orbitSat = c["orbitSat"];
            config.phaseFactor = c["phaseFactor"];
            config.crossGateway.positions = c["crossGateway"]["positions"].get<std::vector<int>>();
            config.crossGateway.bandwidths = c["crossGateway"]["bandwidths"].get<std::vector<int>>();
            config.ISL_Inner_Orbit = c["ISL_Inner_Orbit"];
            config.ISL_Inter_Orbit = c["ISL_Inter_Orbit"];
            config.interOrbitLinkCount = c.value("interOrbitLinkCount", 3u);
            orbitNum = c["orbitNum"];
            orbitSat = c["orbitSat"];
            break;  // 找到后立即退出
        }
    }

    // === 用户参数 ===
    user.communication.uplink = j["user"]["communication"]["uplink"];
    user.communication.downlink = j["user"]["communication"]["downlink"];
    user.communication.minElevation = j["user"]["communication"]["minElevation"];
    user.communication.maxElevation = j["user"]["communication"]["maxElevation"];
    user.communication.interferenceGEO = j["user"]["communication"]["interferenceGEO"];

    user.distribution.rangeMin = j["user"]["distribution"]["rangeMin"];
    user.distribution.rangeMax = j["user"]["distribution"]["rangeMax"];
    user.distribution.minLongitude = j["user"]["distribution"]["minLongitude"];
    user.distribution.maxLongitude = j["user"]["distribution"]["maxLongitude"];
    user.distribution.minLatitude = j["user"]["distribution"]["minLatitude"];
    user.distribution.maxLatitude = j["user"]["distribution"]["maxLatitude"];

    user.LoadUserLocations(j["user"]["userFile"]);

    // === 信关站参数 ===
    gateway.uplink = j["gateway"]["uplink"];
    gateway.downlink = j["gateway"]["downlink"];
    gateway.minElevation = j["gateway"]["minElevation"];
    gateway.maxElevation = j["gateway"]["maxElevation"];
    for (const auto& pos : j["gateway"]["positions"]) {
        gatewayCoords.push_back(Coordinate3D{pos[0], pos[1], pos[2]});
    }

    // === NOCC 位置 ===
    nocc_location = Vector{j["nocc"][0], j["nocc"][1], j["nocc"][2]};

    // === 业务参数 ===
    business.type = j["business"]["type"];
    business.ratio = j["business"]["ratio"];
    business.qos.maxDelay = j["business"]["qos"]["maxDelay"];
    business.qos.maxJitter = j["business"]["qos"]["maxJitter"];
    business.qos.lossRate = j["business"]["qos"]["lossRate"];
    numBusinesses = j["business"]["num"];

    // // === 策略参数 ===
    // policy.intraDomainRouting = j["policy"]["intraDomainRouting"];
    // policy.interDomainRouting = j["policy"]["interDomainRouting"];
    // policy.gatewayScheduling = j["policy"]["gatewayScheduling"];
    // policy.queueScheduling = j["policy"]["queueScheduling"];

    // === 时隙参数 ===
    slot_duration = j["slot"]["duration"];
    slot_time = j["slot"]["time"];

    // === 仿真结束时间 ===
    simulate_end = j["simulate_end"];

    algo_type = j["algorithm_type"];

    std::string new_filename = GenerateNewConfigFilename(filename, orbitNum, orbitSat, algo_type, numBusinesses);

    // 目标路径 + 新文件名
    fs::path target_dir = "Statistics_874/data";
    if (!fs::exists(target_dir)) {
        fs::create_directories(target_dir);
    }

    fs::path target_path = target_dir / fs::path(new_filename).filename();

    // 复制文件
    try {
        fs::copy_file(filename, target_path, fs::copy_options::overwrite_existing);
        std::cout << "Copied config file to " << target_path << std::endl;
        //  // 删除原文件
        // if (fs::remove(filename)) {
        //     std::cout << "Deleted original config file: " << filename << std::endl;
        // } else {
        //     std::cerr << "Failed to delete original config file: " << filename << std::endl;
    } catch (const fs::filesystem_error& e) {
        std::cerr << "Error copying file: " << e.what() << std::endl;
    }

    }
}// namespace ns3

#endif // PARAMETER_CONFIG_H
