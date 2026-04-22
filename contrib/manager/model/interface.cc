#include "interface.h"

#include "ns3/log.h"
#include "nlohmann/json.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("MultiDomainInterface");
using json = nlohmann::json;

namespace
{

struct TleRecord
{
    std::string line1;
    std::string line2;
};

inline void
WriteU32(std::ofstream& out, uint32_t value)
{
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

inline void
WriteI64(std::ofstream& out, int64_t value)
{
    out.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

inline void
WriteString(std::ofstream& out, const std::string& value)
{
    WriteU32(out, static_cast<uint32_t>(value.size()));
    if (!value.empty())
    {
        out.write(value.data(), static_cast<std::streamsize>(value.size()));
    }
}

inline std::string
Trim(const std::string& in)
{
    size_t left = 0;
    while (left < in.size() && std::isspace(static_cast<unsigned char>(in[left])))
    {
        ++left;
    }
    size_t right = in.size();
    while (right > left && std::isspace(static_cast<unsigned char>(in[right - 1])))
    {
        --right;
    }
    return in.substr(left, right - left);
}

std::vector<TleRecord>
ReadTleRecords(const std::string& tlePath)
{
    std::vector<TleRecord> records;
    std::ifstream in(tlePath);
    if (!in.is_open())
    {
        NS_LOG_WARN("Open TLE failed: " << tlePath);
        return records;
    }

    std::vector<std::string> lines;
    std::string line;
    while (std::getline(in, line))
    {
        std::string cleaned = Trim(line);
        if (!cleaned.empty())
        {
            lines.push_back(cleaned);
        }
    }

    for (size_t i = 0; i + 1 < lines.size();)
    {
        if (lines[i].size() > 2 && lines[i][0] == '1' && lines[i][1] == ' ')
        {
            if (i + 1 < lines.size() && lines[i + 1].size() > 2 && lines[i + 1][0] == '2' &&
                lines[i + 1][1] == ' ')
            {
                records.push_back({lines[i], lines[i + 1]});
                i += 2;
                continue;
            }
        }

        ++i;
    }

    return records;
}

} // namespace

bool
MultiDomainInterface::ExportInitialization(
    const std::vector<ConstellationConfig>& constellations,
    const std::vector<NodeContainer>& constellationSatellites,
    const std::string& outputPath)
{
    if (constellations.size() != constellationSatellites.size())
    {
        NS_LOG_ERROR("Constellation count mismatch with satellites containers");
        return false;
    }

    fs::path outPath(outputPath);
    if (outPath.has_parent_path())
    {
        fs::create_directories(outPath.parent_path());
    }

    std::ofstream out(outputPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        NS_LOG_ERROR("Open init output failed: " << outputPath);
        return false;
    }

    const char kMagic[8] = {'M', 'D', 'I', 'N', 'I', 'T', '0', '1'};
    out.write(kMagic, sizeof(kMagic));
    WriteU32(out, 4); // version: add per-constellation orbit metadata

    uint32_t totalSatellites = 0;
    uint32_t totalGateways = 0;
    for (size_t c = 0; c < constellations.size(); ++c)
    {
        totalSatellites += constellationSatellites[c].GetN();
        totalGateways +=
            std::min(constellations[c].crossGateway.positions.size(),
                     constellations[c].crossGateway.bandwidths.size());
    }

    WriteU32(out, static_cast<uint32_t>(constellations.size()));
    WriteU32(out, totalSatellites);
    WriteU32(out, totalGateways);

    for (size_t c = 0; c < constellations.size(); ++c)
    {
        const auto& constellation = constellations[c];
        const auto& satContainer = constellationSatellites[c];
        const auto tleRecords = ReadTleRecords(constellation.tle);
        std::vector<uint8_t> isGateway(satContainer.GetN(), 0);
        std::vector<int64_t> gatewayBandwidthBps(satContainer.GetN(), 0);
        uint32_t gwCount =
            std::min(constellation.crossGateway.positions.size(),
                     constellation.crossGateway.bandwidths.size());
        for (uint32_t i = 0; i < gwCount; ++i)
        {
            int localPos = constellation.crossGateway.positions[i];
            if (localPos < 0 || static_cast<uint32_t>(localPos) >= satContainer.GetN())
            {
                continue;
            }
            isGateway[static_cast<uint32_t>(localPos)] = 1;
            gatewayBandwidthBps[static_cast<uint32_t>(localPos)] =
                static_cast<int64_t>(constellation.crossGateway.bandwidths[i]);
        }

        WriteU32(out, static_cast<uint32_t>(c));
        WriteString(out, constellation.domainName);
        WriteString(out, constellation.tle);
        WriteU32(out, constellation.orbitSat);
        WriteU32(out, constellation.orbitNum); // orbit_plane_count
        WriteU32(out, constellation.orbitSat); // satellites_per_plane

        for (uint32_t localIdx = 0; localIdx < satContainer.GetN(); ++localIdx)
        {
            uint32_t globalSatId = satContainer.Get(localIdx)->GetId();
            WriteU32(out, globalSatId);
            WriteU32(out, localIdx);
            WriteU32(out, static_cast<uint32_t>(c));

            if (localIdx < tleRecords.size())
            {
                WriteString(out, tleRecords[localIdx].line1);
                WriteString(out, tleRecords[localIdx].line2);
            }
            else
            {
                WriteString(out, "");
                WriteString(out, "");
            }
            WriteU32(out, static_cast<uint32_t>(isGateway[localIdx]));
            WriteI64(out, gatewayBandwidthBps[localIdx]);
        }
    }

    // 预留区：链路负载接口（未实现，当前写0条）
    WriteU32(out, 0);
    // 预留区：业务接口（未实现，当前写0条）
    WriteU32(out, 0);

    out.flush();
    return out.good();
}

bool
MultiDomainInterface::InitializeTimeStream(const std::string& outputPath)
{
    (void)outputPath;
    m_timeStreamPath.clear();
    m_timeStreamInitialized = true;
    return true;
}

bool
MultiDomainInterface::ExportInitializationJson(
    const std::vector<ConstellationConfig>& constellations,
    const std::vector<NodeContainer>& constellationSatellites,
    const std::string& outputPath)
{
    if (constellations.size() != constellationSatellites.size())
    {
        NS_LOG_ERROR("Constellation count mismatch with satellites containers");
        return false;
    }

    fs::path outPath(outputPath);
    if (outPath.has_parent_path())
    {
        fs::create_directories(outPath.parent_path());
    }

    json root;
    root["magic"] = "MDINIT01";
    root["version"] = 4;
    root["constellation_count"] = static_cast<uint32_t>(constellations.size());

    uint32_t totalSatellites = 0;
    uint32_t totalGateways = 0;
    for (size_t c = 0; c < constellations.size(); ++c)
    {
        totalSatellites += constellationSatellites[c].GetN();
        totalGateways +=
            std::min(constellations[c].crossGateway.positions.size(),
                     constellations[c].crossGateway.bandwidths.size());
    }
    root["total_satellite_count"] = totalSatellites;
    root["total_gateway_count"] = totalGateways;

    json constellationsJson = json::array();
    for (size_t c = 0; c < constellations.size(); ++c)
    {
        const auto& constellation = constellations[c];
        const auto& satContainer = constellationSatellites[c];
        const auto tleRecords = ReadTleRecords(constellation.tle);
        std::vector<uint8_t> isGateway(satContainer.GetN(), 0);
        std::vector<int64_t> gatewayBandwidthBps(satContainer.GetN(), 0);
        const uint32_t gwCount =
            std::min(constellation.crossGateway.positions.size(),
                     constellation.crossGateway.bandwidths.size());
        for (uint32_t i = 0; i < gwCount; ++i)
        {
            const int localPos = constellation.crossGateway.positions[i];
            if (localPos < 0 || static_cast<uint32_t>(localPos) >= satContainer.GetN())
            {
                continue;
            }
            isGateway[static_cast<uint32_t>(localPos)] = 1;
            gatewayBandwidthBps[static_cast<uint32_t>(localPos)] =
                static_cast<int64_t>(constellation.crossGateway.bandwidths[i]);
        }

        json cobj;
        cobj["constellation_index"] = static_cast<uint32_t>(c);
        cobj["domain_name"] = constellation.domainName;
        cobj["tle_file"] = constellation.tle;
        cobj["satellite_count"] = constellation.orbitSat;
        cobj["orbit_plane_count"] = constellation.orbitNum;
        cobj["satellites_per_plane"] = constellation.orbitSat;
        cobj["satellites"] = json::array();

        for (uint32_t localIdx = 0; localIdx < satContainer.GetN(); ++localIdx)
        {
            json sat;
            sat["global_sat_id"] = satContainer.Get(localIdx)->GetId();
            sat["local_sat_index"] = localIdx;
            sat["constellation_index"] = static_cast<uint32_t>(c);
            if (localIdx < tleRecords.size())
            {
                sat["tle_line1"] = tleRecords[localIdx].line1;
                sat["tle_line2"] = tleRecords[localIdx].line2;
            }
            else
            {
                sat["tle_line1"] = "";
                sat["tle_line2"] = "";
            }
            sat["is_gateway"] = static_cast<bool>(isGateway[localIdx] != 0);
            sat["gateway_bandwidth_bps"] = gatewayBandwidthBps[localIdx];
            cobj["satellites"].push_back(sat);
        }
        constellationsJson.push_back(cobj);
    }

    root["constellations"] = constellationsJson;
    root["link_load_records"] = json::array();
    root["business_records"] = json::array();

    std::ofstream out(outputPath, std::ios::trunc);
    if (!out.is_open())
    {
        NS_LOG_ERROR("Open init json output failed: " << outputPath);
        return false;
    }
    out << root.dump(2) << std::endl;
    return out.good();
}

bool
MultiDomainInterface::InitializeTimeStreamJson(const std::string& outputPath)
{
    (void)outputPath;
    m_timeStreamJsonPath.clear();
    m_timeStreamJsonInitialized = true;
    return true;
}

bool
MultiDomainInterface::PublishSimulationTime(Time now)
{
    if (!m_timeStreamInitialized)
    {
        NS_LOG_WARN("Time stream is not initialized");
        return false;
    }

    std::cout << "Time " << now.GetSeconds() << " s (" << now.GetNanoSeconds() << " ns)" << std::endl;
    return true;
}

bool
MultiDomainInterface::PublishSimulationTimeJson(Time now)
{
    (void)now;
    return true;
}

void
MultiDomainInterface::ExportLinkLoadSnapshot()
{
    NS_LOG_WARN("ExportLinkLoadSnapshot is reserved and not implemented in this version");
}

void
MultiDomainInterface::ExportBusinessSnapshot()
{
    NS_LOG_WARN("ExportBusinessSnapshot is reserved and not implemented in this version");
}

} // namespace ns3
