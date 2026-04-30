#include "ns3/algorithm-data-structs.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/dynamic-module.h"
#include "ns3/evaluation-module.h"
#include "ns3/internet-module.h"
#include "ns3/manager-module.h"
#include "ns3/mpi-interface.h"
#include "ns3/network-module.h"
#include "ns3/nrm-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-probe-helper.h"
#include "ns3/ospf-readonly-bridge-helper.h"
#include "ns3/satellite-network-module.h"
#include "ns3/simulator-parameter-module.h"
#include "ns3/parameter-config.h"
#include "ns3/mobility-module.h"
#include "ns3/ipv4-static-routing-helper.h"

#include <iostream>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <queue>
#include <sstream>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <mpi.h>
using namespace ns3;
std::unordered_map<int, int> GatewayToSatelliteMap;
std::unordered_map<int, int> UserToSatelliteMap;
AlgorithmInputData inputdata;
std::string algo_type;
std::string algo_type_internal; // FlowTrace 归一化为 LBBD 的内部算法标识
uint32_t numBusinesses = 0;
int orbitNum = 0;
int orbitSat = 0;
int phaseFactor = 0;
int interOrbitLinkCount = 3;

namespace
{

struct StaticRoutingProbe
{
    uint32_t totalSatellites{0};
    uint32_t satellitesWithStatic{0};
    std::vector<uint32_t> missingSatIds;
};

struct SatelliteFlowTableDumpStats
{
    uint32_t totalSatellites{0};
    uint32_t nonEmptyFlowtableSatellites{0};
    uint32_t emptyFlowtableSatellites{0};
    uint32_t satellitesOnAnyBusinessPath{0};
    uint32_t satellitesOnBusinessPathButEmpty{0};
    uint32_t noFlowtableDeviceSatellites{0};
    uint32_t dumpFailedSatellites{0};
};

struct BoundarySatelliteUsage
{
    uint32_t totalBusinesses{0};
    uint32_t atPathStart{0};
    uint32_t atPathEnd{0};
    uint32_t inPathMiddle{0};
    uint32_t adjacentGroundBefore{0};
    uint32_t adjacentGroundAfter{0};
    std::vector<int> businessIds;
    std::vector<std::string> samplePaths;
};

struct GatewayAttachmentInfo
{
    uint32_t gatewayNodeId{0};
    uint32_t satelliteNodeId{0};
    Ipv4Address gatewayIp;
    int outputPort{-1};
};

struct FullSatelliteFibBuildResult
{
    std::vector<std::vector<std::string>> satelliteFlowtables;
    uint32_t totalSatellites{0};
    uint32_t reachableSatellitePairs{0};
    uint32_t unresolvedSatellitePairs{0};
    uint32_t satelliteDestinationEntries{0};
    uint32_t gatewayProjectionEntries{0};
    uint32_t gatewayProjectionSkipped{0};
};

std::string
TrimLocal(const std::string& input)
{
    const size_t start = input.find_first_not_of(" \t\r\n");
    if (start == std::string::npos)
    {
        return "";
    }
    const size_t end = input.find_last_not_of(" \t\r\n");
    return input.substr(start, end - start + 1);
}

std::vector<std::string>
SplitLocal(const std::string& input, char delimiter)
{
    std::vector<std::string> parts;
    std::stringstream ss(input);
    std::string part;
    while (std::getline(ss, part, delimiter))
    {
        parts.push_back(TrimLocal(part));
    }
    return parts;
}

bool
ParseSizedTokenLocal(const std::string& token, const std::string& expectedUnit, double& value)
{
    std::string trimmed = TrimLocal(token);
    if (trimmed.empty())
    {
        return false;
    }

    size_t splitPos = 0;
    while (splitPos < trimmed.size() &&
           (std::isdigit(static_cast<unsigned char>(trimmed[splitPos])) || trimmed[splitPos] == '.'))
    {
        ++splitPos;
    }
    if (splitPos == 0 || splitPos == trimmed.size())
    {
        return false;
    }

    try
    {
        value = std::stod(trimmed.substr(0, splitPos));
    }
    catch (const std::exception&)
    {
        return false;
    }

    std::string unit = trimmed.substr(splitPos);
    std::transform(unit.begin(),
                   unit.end(),
                   unit.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return unit == expectedUnit;
}

std::unordered_map<int, std::pair<double, double>>
LoadRoutingBusinessWindows(const std::string& routingFilePath)
{
    std::unordered_map<int, std::pair<double, double>> businessWindows;
    std::ifstream in(routingFilePath);
    if (!in.is_open())
    {
        return businessWindows;
    }

    std::string line;
    while (std::getline(in, line))
    {
        line = TrimLocal(line);
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        const auto columns = SplitLocal(line, ';');
        if (columns.size() < 6)
        {
            continue;
        }

        int businessId = -1;
        double dataAmountMbit = 0.0;
        double startTime = 0.0;
        double rateMbps = 0.0;
        try
        {
            businessId = std::stoi(columns[0]);
            startTime = std::stod(columns[3]);
        }
        catch (const std::exception&)
        {
            continue;
        }

        if (businessId < 0 ||
            !ParseSizedTokenLocal(columns[2], "mbit", dataAmountMbit) ||
            !ParseSizedTokenLocal(columns[4], "mbps", rateMbps) ||
            dataAmountMbit <= 0.0 || rateMbps <= 0.0)
        {
            continue;
        }

        businessWindows[businessId] = std::make_pair(startTime, startTime + dataAmountMbit / rateMbps);
    }
    return businessWindows;
}

bool
ShiftClientApplicationWindows(const ApplicationContainer& clientApps,
                              double offsetSeconds,
                              const std::unordered_map<int, std::pair<double, double>>& businessWindows)
{
    for (uint32_t i = 0; i < clientApps.GetN(); ++i)
    {
        Ptr<MyUdpClient> client = DynamicCast<MyUdpClient>(clientApps.Get(i));
        if (!client)
        {
            continue;
        }

        const int flowId = static_cast<int>(client->GetFlowId());
        auto windowIt = businessWindows.find(flowId);
        if (windowIt == businessWindows.end())
        {
            std::cerr << "未找到业务时间窗，flowId=" << flowId << std::endl;
            return false;
        }

        client->SetStartTime(Seconds(windowIt->second.first + offsetSeconds));
        client->SetStopTime(Seconds(windowIt->second.second + offsetSeconds));
    }
    return true;
}

Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
{
    if (!node)
    {
        return nullptr;
    }
    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        Ptr<OspfApp> app = DynamicCast<OspfApp>(node->GetApplication(i));
        if (app)
        {
            return app;
        }
    }
    return nullptr;
}

StaticRoutingProbe
ProbeStaticRoutingAvailability(const NodeContainer& satellites)
{
    StaticRoutingProbe result;
    result.totalSatellites = satellites.GetN();

    Ipv4StaticRoutingHelper helper;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<Ipv4> ipv4 = sat ? sat->GetObject<Ipv4>() : nullptr;
        Ptr<Ipv4StaticRouting> routing = ipv4 ? helper.GetStaticRouting(ipv4) : nullptr;
        if (routing)
        {
            ++result.satellitesWithStatic;
        }
        else if (sat)
        {
            result.missingSatIds.push_back(sat->GetId());
        }
    }
    return result;
}

uint64_t
HashRouteEntries(const std::vector<OspfApp::ExportedRouteEntry>& routes)
{
    std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool, bool>> normalized;
    normalized.reserve(routes.size());
    for (const auto& route : routes)
    {
        normalized.emplace_back(route.dest.Get(),
                                route.mask.Get(),
                                route.gateway.Get(),
                                route.interfaceIndex,
                                route.metric,
                                route.isHost,
                                route.isGateway);
    }
    std::sort(normalized.begin(), normalized.end());

    uint64_t hash = 1469598103934665603ULL;
    for (const auto& item : normalized)
    {
        const uint64_t values[] = {
            static_cast<uint64_t>(std::get<0>(item)),
            static_cast<uint64_t>(std::get<1>(item)),
            static_cast<uint64_t>(std::get<2>(item)),
            static_cast<uint64_t>(std::get<3>(item)),
            static_cast<uint64_t>(std::get<4>(item)),
            static_cast<uint64_t>(std::get<5>(item)),
            static_cast<uint64_t>(std::get<6>(item))};
        for (uint64_t value : values)
        {
            hash ^= value;
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}

void
CaptureRouteSignatures(const NodeContainer& satellites,
                       std::unordered_map<uint32_t, uint64_t>* out)
{
    if (!out)
    {
        return;
    }
    out->clear();
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        (*out)[sat->GetId()] = HashRouteEntries(app->ExportRoutes());
    }
}

std::vector<std::vector<uint32_t>>
BuildParticipatingIslInterfaces(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe)
{
    std::vector<std::vector<uint32_t>> participatingIfs(satellites.GetN());
    std::unordered_set<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (sat)
        {
            satelliteNodeIds.insert(sat->GetId());
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        std::unordered_set<uint32_t> effectiveSatNeighbors;
        for (const auto& [neighborId, weight] : graph.getNeighbors(static_cast<int>(satId)))
        {
            (void)weight;
            if (satelliteNodeIds.find(static_cast<uint32_t>(neighborId)) != satelliteNodeIds.end())
            {
                effectiveSatNeighbors.insert(static_cast<uint32_t>(neighborId));
            }
        }

        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            if (effectiveSatNeighbors.find(neighborSatId) != effectiveSatNeighbors.end())
            {
                participatingIfs[i].push_back(ifIndex);
            }
        }
        std::sort(participatingIfs[i].begin(), participatingIfs[i].end());
    }

    return participatingIfs;
}

OspfApp::MetricsAdjList
BuildSatelliteMetricsFromRealTopology(const NodeContainer& satellites,
                                      uint32_t islMetric,
                                      uint32_t nonSatMetric)
{
    OspfApp::MetricsAdjList metrics(satellites.GetN());
    std::unordered_set<uint32_t> satelliteNodeIds;
    satelliteNodeIds.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (sat)
        {
            satelliteNodeIds.insert(sat->GetId());
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        if (satId >= metrics.size())
        {
            NS_FATAL_ERROR("Satellite nodeId out of metrics range: nodeId="
                           << satId << " metrics.size=" << metrics.size());
        }

        std::unordered_set<uint32_t> insertedNeighbors;
        metrics[satId].push_back(std::make_pair(satId, nonSatMetric));
        insertedNeighbors.insert(satId);

        for (uint32_t d = 0; d < sat->GetNDevices(); ++d)
        {
            Ptr<NetDevice> localDev = sat->GetDevice(d);
            if (!localDev || !localDev->IsPointToPoint())
            {
                continue;
            }

            Ptr<Channel> ch = localDev->GetChannel();
            if (!ch)
            {
                continue;
            }
            for (uint32_t c = 0; c < ch->GetNDevices(); ++c)
            {
                Ptr<NetDevice> remoteDev = ch->GetDevice(c);
                if (!remoteDev || remoteDev == localDev)
                {
                    continue;
                }

                Ptr<Node> remoteNode = remoteDev->GetNode();
                if (!remoteNode)
                {
                    continue;
                }

                const uint32_t remoteId = remoteNode->GetId();
                if (insertedNeighbors.find(remoteId) != insertedNeighbors.end())
                {
                    continue;
                }

                const bool isSatelliteNeighbor =
                    satelliteNodeIds.find(remoteId) != satelliteNodeIds.end();
                const uint32_t metric = isSatelliteNeighbor ? islMetric : nonSatMetric;
                metrics[satId].push_back(std::make_pair(remoteId, metric));
                insertedNeighbors.insert(remoteId);
            }
        }
    }

    return metrics;
}

void
DumpSat0FlowTableSnapshot(const NodeContainer& satellites,
                          const std::string& outputPath,
                          double timeSeconds,
                          bool& firstWriteFlag)
{
    try
    {
        std::filesystem::create_directories(std::filesystem::path(outputPath).parent_path());
        if (satellites.GetN() == 0)
        {
            return;
        }

        Ptr<Node> sat0 = satellites.Get(0);
        Ptr<NetDevice> satDev;
        for (uint32_t d = 0; d < sat0->GetNDevices(); ++d)
        {
            Ptr<NetDevice> dev = sat0->GetDevice(d);
            if (DynamicCast<satelliteNetDevice>(dev))
            {
                satDev = dev;
                break;
            }
        }
        if (!satDev)
        {
            return;
        }

        std::ios_base::openmode mode = firstWriteFlag ? std::ios::trunc : std::ios::app;
        std::ofstream ofs(outputPath, mode);
        if (!ofs.is_open())
        {
            return;
        }
        ofs << "=== 时间 " << timeSeconds << "s 的0号卫星流表 ===\n";
        std::streambuf* oldBuf = std::cout.rdbuf(ofs.rdbuf());
        DynamicCast<satelliteNetDevice>(satDev)->GetFlowtable();
        std::cout.rdbuf(oldBuf);
        ofs << "=== 结束 ===\n";
        firstWriteFlag = false;
    }
    catch (const std::exception&)
    {
    }
}

uint32_t
CountFlowtableEntriesInText(const std::string& flowtableText)
{
    uint32_t count = 0;
    size_t pos = 0;
    while ((pos = flowtableText.find("key=", pos)) != std::string::npos)
    {
        ++count;
        pos += 4;
    }
    return count;
}

std::unordered_set<uint32_t>
BuildSatellitesOnBusinessPaths(const NodeContainer& satellites,
                               const std::unordered_map<int, std::vector<int>>& businessPaths)
{
    std::unordered_set<uint32_t> satelliteNodeIds;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> node = satellites.Get(i);
        if (node)
        {
            satelliteNodeIds.insert(node->GetId());
        }
    }

    std::unordered_set<uint32_t> usedSatelliteIds;
    for (const auto& [businessId, path] : businessPaths)
    {
        (void)businessId;
        for (int nodeId : path)
        {
            if (nodeId < 0)
            {
                continue;
            }
            const uint32_t normalizedNodeId = static_cast<uint32_t>(nodeId);
            if (satelliteNodeIds.find(normalizedNodeId) != satelliteNodeIds.end())
            {
                usedSatelliteIds.insert(normalizedNodeId);
            }
        }
    }

    return usedSatelliteIds;
}

std::string
JoinPathForReport(const std::vector<int>& path)
{
    std::ostringstream oss;
    for (size_t i = 0; i < path.size(); ++i)
    {
        if (i != 0)
        {
            oss << "->";
        }
        oss << path[i];
    }
    return oss.str();
}

std::unordered_map<int, BoundarySatelliteUsage>
AnalyzeBoundarySatelliteUsages(const std::unordered_map<int, std::vector<int>>& businessPaths,
                               const std::vector<int>& targetSatellites,
                               uint32_t satelliteCount)
{
    std::unordered_map<int, BoundarySatelliteUsage> usageBySatellite;
    for (int satelliteId : targetSatellites)
    {
        usageBySatellite.emplace(satelliteId, BoundarySatelliteUsage{});
    }

    for (const auto& [businessId, path] : businessPaths)
    {
        for (size_t idx = 0; idx < path.size(); ++idx)
        {
            int nodeId = path[idx];
            auto it = usageBySatellite.find(nodeId);
            if (it == usageBySatellite.end())
            {
                continue;
            }

            BoundarySatelliteUsage& usage = it->second;
            ++usage.totalBusinesses;
            usage.businessIds.push_back(businessId);

            if (idx == 0)
            {
                ++usage.atPathStart;
            }
            else if (idx + 1 == path.size())
            {
                ++usage.atPathEnd;
            }
            else
            {
                ++usage.inPathMiddle;
            }

            if (idx > 0 && path[idx - 1] >= static_cast<int>(satelliteCount))
            {
                ++usage.adjacentGroundBefore;
            }
            if (idx + 1 < path.size() && path[idx + 1] >= static_cast<int>(satelliteCount))
            {
                ++usage.adjacentGroundAfter;
            }

            if (usage.samplePaths.size() < 8)
            {
                std::ostringstream oss;
                oss << "business=" << businessId << " position=" << idx
                    << " path=" << JoinPathForReport(path);
                usage.samplePaths.push_back(oss.str());
            }
        }
    }

    return usageBySatellite;
}

void
WriteBoundaryEmptySatelliteExplanation(
    const std::filesystem::path& outputPath,
    const std::unordered_map<int, BoundarySatelliteUsage>& usageBySatellite)
{
    std::ofstream ofs(outputPath, std::ios::trunc);
    if (!ofs.is_open())
    {
        return;
    }

    ofs << "[BoundaryEmptySatelliteExplanation]\n";
    ofs << "installationRule=UpdateFlowTableFromExplicitRoutes installs entries only for path[i], "
           "i in [0, path.size()-2]; path.back() receives no forwarding entry.\n";
    ofs << "----\n";

    std::vector<int> orderedIds;
    orderedIds.reserve(usageBySatellite.size());
    for (const auto& [satId, usage] : usageBySatellite)
    {
        (void)usage;
        orderedIds.push_back(satId);
    }
    std::sort(orderedIds.begin(), orderedIds.end());

    for (int satId : orderedIds)
    {
        const auto& usage = usageBySatellite.at(satId);
        ofs << "satellite=" << satId << '\n';
        ofs << "totalBusinesses=" << usage.totalBusinesses << '\n';
        ofs << "atPathStart=" << usage.atPathStart << '\n';
        ofs << "atPathEnd=" << usage.atPathEnd << '\n';
        ofs << "inPathMiddle=" << usage.inPathMiddle << '\n';
        ofs << "adjacentGroundBefore=" << usage.adjacentGroundBefore << '\n';
        ofs << "adjacentGroundAfter=" << usage.adjacentGroundAfter << '\n';
        ofs << "businessIds=";
        for (size_t i = 0; i < usage.businessIds.size(); ++i)
        {
            if (i != 0)
            {
                ofs << ",";
            }
            ofs << usage.businessIds[i];
        }
        ofs << '\n';
        for (const auto& sample : usage.samplePaths)
        {
            ofs << "  " << sample << '\n';
        }
        ofs << "----\n";
    }
}

bool
GetNodePrimaryIpv4(Ptr<Node> node, Ipv4Address& address)
{
    if (!node)
    {
        return false;
    }
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4 || ipv4->GetNInterfaces() <= 1 || ipv4->GetNAddresses(1) == 0)
    {
        return false;
    }
    address = ipv4->GetAddress(1, 0).GetLocal();
    return true;
}

std::unordered_map<uint32_t, GatewayAttachmentInfo>
BuildGatewayAttachmentInfo(const NodeContainer& gateways,
                           const std::unordered_map<int, int>& gatewayToSatelliteMap)
{
    std::unordered_map<uint32_t, GatewayAttachmentInfo> attachments;

    int nextGatewayPort = 4;
    for (uint32_t i = 0; i < gateways.GetN(); ++i)
    {
        Ptr<Node> gateway = gateways.Get(i);
        if (!gateway)
        {
            continue;
        }

        const uint32_t gatewayNodeId = gateway->GetId();
        auto egressIt = gatewayToSatelliteMap.find(static_cast<int>(gatewayNodeId));
        if (egressIt == gatewayToSatelliteMap.end())
        {
            continue;
        }

        Ipv4Address gatewayIp;
        if (!GetNodePrimaryIpv4(gateway, gatewayIp))
        {
            continue;
        }

        GatewayAttachmentInfo info;
        info.gatewayNodeId = gatewayNodeId;
        info.satelliteNodeId = static_cast<uint32_t>(egressIt->second);
        info.gatewayIp = gatewayIp;
        info.outputPort = nextGatewayPort;
        attachments[gatewayNodeId] = info;

        nextGatewayPort = (nextGatewayPort == 4) ? 5 : 4;
    }

    return attachments;
}

FullSatelliteFibBuildResult
BuildFullSatelliteFibFromBridgeTable(
    const NodeContainer& satellites,
    const NodeContainer& gateways,
    const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
    const std::unordered_map<int, int>& gatewayToSatelliteMap,
    const std::unordered_map<uint32_t, GatewayAttachmentInfo>& gatewayAttachments)
{
    FullSatelliteFibBuildResult result;
    result.totalSatellites = satellites.GetN();
    result.satelliteFlowtables.resize(satellites.GetN());

    std::unordered_map<uint32_t, Ipv4Address> satellitePrimaryIps;
    satellitePrimaryIps.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> satellite = satellites.Get(i);
        Ipv4Address primaryIp;
        if (satellite && GetNodePrimaryIpv4(satellite, primaryIp))
        {
            satellitePrimaryIps[satellite->GetId()] = primaryIp;
        }
    }

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sourceSat = satellites.Get(i);
        if (!sourceSat)
        {
            continue;
        }
        const uint32_t sourceSatId = sourceSat->GetId();
        auto srcIt = bridgeTable.byCurrentSatAndTargetRouter.find(sourceSatId);
        if (srcIt == bridgeTable.byCurrentSatAndTargetRouter.end())
        {
            continue;
        }

        for (uint32_t j = 0; j < satellites.GetN(); ++j)
        {
            Ptr<Node> targetSat = satellites.Get(j);
            if (!targetSat)
            {
                continue;
            }
            const uint32_t targetSatId = targetSat->GetId();
            if (sourceSatId == targetSatId)
            {
                continue;
            }

            auto routerIt = bridgeTable.satIdToRouterId.find(targetSatId);
            auto primaryIpIt = satellitePrimaryIps.find(targetSatId);
            if (routerIt == bridgeTable.satIdToRouterId.end() ||
                primaryIpIt == satellitePrimaryIps.end())
            {
                ++result.unresolvedSatellitePairs;
                continue;
            }

            auto hopIt = srcIt->second.find(routerIt->second.Get());
            if (hopIt == srcIt->second.end() || hopIt->second.outPort < 0)
            {
                ++result.unresolvedSatellitePairs;
                continue;
            }

            const auto& hop = hopIt->second;
            std::ostringstream oss;
            oss << primaryIpIt->second << "," << hop.nextHopIp << ",0,forward," << hop.outPort
                << "," << hop.nextHopNeighborSatId;
            result.satelliteFlowtables[sourceSatId].push_back(oss.str());
            ++result.reachableSatellitePairs;
            ++result.satelliteDestinationEntries;
        }

        for (uint32_t g = 0; g < gateways.GetN(); ++g)
        {
            Ptr<Node> gateway = gateways.Get(g);
            if (!gateway)
            {
                continue;
            }

            const uint32_t gatewayNodeId = gateway->GetId();
            auto attachIt = gatewayAttachments.find(gatewayNodeId);
            auto egressIt = gatewayToSatelliteMap.find(static_cast<int>(gatewayNodeId));
            if (attachIt == gatewayAttachments.end() || egressIt == gatewayToSatelliteMap.end())
            {
                ++result.gatewayProjectionSkipped;
                continue;
            }

            const GatewayAttachmentInfo& attachment = attachIt->second;
            const uint32_t egressSatId = static_cast<uint32_t>(egressIt->second);

            if (attachment.satelliteNodeId != egressSatId)
            {
                ++result.gatewayProjectionSkipped;
                continue;
            }

            Ipv4Address gatewayIp = attachment.gatewayIp;
            Ipv4Address nextHopIp;
            int outPort = -1;
            uint32_t outNodeIndex = gatewayNodeId;

            if (sourceSatId == egressSatId)
            {
                nextHopIp = gatewayIp;
                outPort = attachment.outputPort;
            }
            else
            {
                auto egressRouterIt = bridgeTable.satIdToRouterId.find(egressSatId);
                if (egressRouterIt == bridgeTable.satIdToRouterId.end())
                {
                    ++result.gatewayProjectionSkipped;
                    continue;
                }

                auto hopIt = srcIt->second.find(egressRouterIt->second.Get());
                if (hopIt == srcIt->second.end() || hopIt->second.outPort < 0)
                {
                    ++result.gatewayProjectionSkipped;
                    continue;
                }

                const auto& hop = hopIt->second;
                nextHopIp = hop.nextHopIp;
                outPort = hop.outPort;
                outNodeIndex = hop.nextHopNeighborSatId;
            }

            std::ostringstream oss;
            oss << gatewayIp << "," << nextHopIp << ",0,forward," << outPort << ","
                << outNodeIndex;
            result.satelliteFlowtables[sourceSatId].push_back(oss.str());
            ++result.gatewayProjectionEntries;
        }
    }

    return result;
}

void
InstallFullSatelliteFib(const NetDeviceContainer& switches,
                        uint32_t satelliteCount,
                        const std::vector<std::vector<std::string>>& satelliteFlowtables)
{
    const uint32_t installCount =
        std::min<uint32_t>(satelliteCount, static_cast<uint32_t>(satelliteFlowtables.size()));
    for (uint32_t i = 0; i < installCount && i < switches.GetN(); ++i)
    {
        Ptr<satelliteNetDevice> switchDev = DynamicCast<satelliteNetDevice>(switches.Get(i));
        if (!switchDev)
        {
            continue;
        }
        switchDev->SetFlowTable(satelliteFlowtables[i]);
    }
}

SatelliteFlowTableDumpStats
DumpSatelliteFlowTablesWithIndex(const NodeContainer& satellites,
                                 const std::filesystem::path& dirName,
                                 const std::unordered_map<int, std::vector<int>>& businessPaths,
                                 double timeSeconds)
{
    SatelliteFlowTableDumpStats stats;
    stats.totalSatellites = satellites.GetN();

    try
    {
        const std::filesystem::path flowtableDir = dirName / "satellite_flowtables";
        std::filesystem::create_directories(flowtableDir);
        const std::filesystem::path indexPath = dirName / "satellite_flowtable_index.txt";
        std::ofstream indexOut(indexPath, std::ios::trunc);
        const std::unordered_set<uint32_t> satellitesOnBusinessPaths =
            BuildSatellitesOnBusinessPaths(satellites, businessPaths);
        stats.satellitesOnAnyBusinessPath = satellitesOnBusinessPaths.size();

        if (indexOut.is_open())
        {
            indexOut << "[SatelliteFlowTableIndex]\n";
            indexOut << "timeSeconds=" << timeSeconds << '\n';
            indexOut << "totalSatellites=" << stats.totalSatellites << '\n';
            indexOut << "satellitesOnAnyBusinessPath=" << stats.satellitesOnAnyBusinessPath
                     << '\n';
            indexOut << "----\n";
        }

        for (uint32_t i = 0; i < satellites.GetN(); ++i)
        {
            Ptr<Node> node = satellites.Get(i);
            if (!node)
            {
                ++stats.dumpFailedSatellites;
                continue;
            }

            const uint32_t nodeId = node->GetId();
            const bool onBusinessPath = satellitesOnBusinessPaths.find(nodeId) !=
                                        satellitesOnBusinessPaths.end();
            std::ofstream ofs(flowtableDir / ("sat_" + std::to_string(nodeId) + "_flowtable.txt"),
                              std::ios::trunc);
            if (!ofs.is_open())
            {
                ++stats.dumpFailedSatellites;
                if (indexOut.is_open())
                {
                    indexOut << "nodeId=" << nodeId
                             << " empty=false entryCount=unknown onAnyBusinessPath="
                             << (onBusinessPath ? "true" : "false")
                             << " reason=dump_failed\n";
                }
                continue;
            }

            ofs << "nodeId: " << nodeId << "\n";
            ofs << "timeSeconds: " << timeSeconds << "\n";
            ofs << "onAnyBusinessPath: " << (onBusinessPath ? "true" : "false") << "\n";
            ofs << "deviceCount: " << node->GetNDevices() << "\n";

            bool hasFlowtableDevice = false;
            uint32_t totalEntryCount = 0;
            for (uint32_t d = 0; d < node->GetNDevices(); ++d)
            {
                Ptr<NetDevice> dev = node->GetDevice(d);
                std::string deviceType;
                if (DynamicCast<satelliteNetDevice>(dev))
                {
                    deviceType = "satelliteNetDevice";
                }
                else if (DynamicCast<groundNetDevice>(dev))
                {
                    deviceType = "groundNetDevice";
                }
                else
                {
                    continue;
                }

                hasFlowtableDevice = true;
                ofs << "=== deviceIndex: " << d << " type: " << deviceType << " ===\n";

                std::ostringstream capture;
                std::streambuf* oldBuf = std::cout.rdbuf(capture.rdbuf());
                if (deviceType == "satelliteNetDevice")
                {
                    DynamicCast<satelliteNetDevice>(dev)->GetFlowtable();
                }
                else
                {
                    DynamicCast<groundNetDevice>(dev)->GetFlowtable();
                }
                std::cout.rdbuf(oldBuf);

                const std::string flowtableText = capture.str();
                const uint32_t entryCount = CountFlowtableEntriesInText(flowtableText);
                totalEntryCount += entryCount;
                ofs << "entryCount: " << entryCount << "\n";
                if (TrimLocal(flowtableText).empty())
                {
                    ofs << "Flowtable empty\n";
                }
                else
                {
                    ofs << flowtableText;
                    if (flowtableText.back() != '\n')
                    {
                        ofs << '\n';
                    }
                    if (entryCount == 0)
                    {
                        ofs << "Flowtable contains no entries\n";
                    }
                }
                ofs << "=== end device ===\n";
            }

            std::string reason;
            if (!hasFlowtableDevice)
            {
                ofs << "No flowtable-capable device on this node\n";
                ++stats.noFlowtableDeviceSatellites;
                ++stats.emptyFlowtableSatellites;
                reason = "has_no_flowtable_capable_device";
            }
            else if (totalEntryCount == 0)
            {
                ++stats.emptyFlowtableSatellites;
                if (onBusinessPath)
                {
                    ++stats.satellitesOnBusinessPathButEmpty;
                    reason = "empty_but_on_business_path";
                }
                else
                {
                    reason = "empty_because_not_on_any_business_path";
                }
            }
            else
            {
                ++stats.nonEmptyFlowtableSatellites;
                reason = "non_empty";
            }

            ofs << "summaryEntryCount: " << totalEntryCount << "\n";
            ofs << "reason: " << reason << "\n";

            if (indexOut.is_open())
            {
                indexOut << "nodeId=" << nodeId
                         << " empty=" << (totalEntryCount == 0 ? "true" : "false")
                         << " entryCount=" << totalEntryCount
                         << " onAnyBusinessPath=" << (onBusinessPath ? "true" : "false")
                         << " reason=" << reason << "\n";
            }
        }
    }
    catch (const std::exception&)
    {
    }

    return stats;
}

struct StaticFlowValidationResult
{
    bool allPassed{true};
    uint32_t businessCount{0};
    uint32_t passedBusinesses{0};
    uint32_t failedBusinesses{0};
};

struct ForwardTraceRecord
{
    double timeSeconds{0.0};
    uint32_t flowId{0};
    uint32_t observedFlowId{9999999};
    bool missingFlowTag{false};
    uint32_t sequence{0};
    bool hasSequence{false};
    uint64_t packetUid{0};
    uint32_t currentNodeId{UINT32_MAX};
    Ipv4Address srcIp;
    Ipv4Address dstIp;
    uint32_t matchedKey{0};
    bool matched{false};
    bool matchedByFlowId{false};
    bool matchedFromOldTable{false};
    bool blockedOldSatelliteDownlink{false};
    std::string deviceType;
    std::string action;
    int outputPort{-100};
    int outNodeIndex{-1};
    Ipv4Address nextHopIp;
    std::string reason;
    std::string packetKey;
};

struct DynamicPathValidationResult
{
    bool allPassed{true};
    uint32_t businessCount{0};
    uint32_t validatedFlows{0};
    uint32_t passedFlows{0};
    uint32_t failedFlows{0};
};

struct OspfPathValidationRuntime
{
    bool enabled{false};
    uint32_t maxPacketsPerFlow{20};
    bool verbose{false};
    std::unordered_set<uint32_t> monitoredFlowIds;
    std::unordered_map<uint32_t, Ipv4Address> flowToDstIp;
    std::unordered_map<uint32_t, std::vector<uint32_t>> dstIpToFlows;
    std::unordered_map<uint32_t, std::unordered_set<std::string>> selectedPacketKeysByFlow;
    std::unordered_map<uint32_t, uint32_t> selectedPacketCountByFlow;
    std::vector<ForwardTraceRecord> records;
};

std::shared_ptr<OspfPathValidationRuntime> g_ospfValidationRuntime;

std::string
JoinPath(const std::vector<uint32_t>& path)
{
    std::ostringstream oss;
    for (size_t i = 0; i < path.size(); ++i)
    {
        if (i != 0)
        {
            oss << "->";
        }
        oss << path[i];
    }
    return oss.str();
}

std::string
CsvEscape(const std::string& raw)
{
    if (raw.find_first_of(",\"\n\r") == std::string::npos)
    {
        return raw;
    }
    std::string escaped = "\"";
    for (char c : raw)
    {
        if (c == '"')
        {
            escaped += "\"\"";
        }
        else
        {
            escaped.push_back(c);
        }
    }
    escaped.push_back('"');
    return escaped;
}

std::unordered_map<uint32_t, Ptr<satelliteNetDevice>>
BuildSatelliteDeviceMap(const NodeContainer& satellites)
{
    std::unordered_map<uint32_t, Ptr<satelliteNetDevice>> deviceMap;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> node = satellites.Get(i);
        if (!node)
        {
            continue;
        }
        for (uint32_t d = 0; d < node->GetNDevices(); ++d)
        {
            Ptr<satelliteNetDevice> satDev = DynamicCast<satelliteNetDevice>(node->GetDevice(d));
            if (satDev)
            {
                deviceMap[node->GetId()] = satDev;
                break;
            }
        }
    }
    return deviceMap;
}

std::unordered_map<int, Ipv4Address>
BuildNodePrimaryIpMap(const NodeContainer& allNodes)
{
    std::unordered_map<int, Ipv4Address> nodePrimaryIps;
    for (uint32_t i = 0; i < allNodes.GetN(); ++i)
    {
        Ptr<Node> node = allNodes.Get(i);
        if (!node)
        {
            continue;
        }
        Ipv4Address ip;
        if (GetNodePrimaryIpv4(node, ip))
        {
            nodePrimaryIps[static_cast<int>(node->GetId())] = ip;
        }
    }
    return nodePrimaryIps;
}

void
WriteOspfExpectedPaths(
    const std::filesystem::path& outputPath,
    const std::unordered_map<int, std::vector<int>>& ospfBusinessPaths,
    const std::vector<BusinessExt>& businessesExt,
    const std::unordered_map<int, int>& gatewayToSatelliteMap,
    const std::unordered_map<int, int>& userToSatelliteMap)
{
    std::ofstream ofs(outputPath, std::ios::trunc);
    if (!ofs.is_open())
    {
        return;
    }

    ofs << "[OspfExpectedPaths]\n";
    ofs << "businessCount=" << businessesExt.size() << '\n';
    ofs << "----\n";

    for (const auto& business : businessesExt)
    {
        const int businessId = business.BusinessID;
        auto pathIt = ospfBusinessPaths.find(businessId);
        const std::vector<int> emptyPath;
        const std::vector<int>& path = (pathIt != ospfBusinessPaths.end()) ? pathIt->second : emptyPath;

        const auto srcSatIt = userToSatelliteMap.find(business.SourceUserID);
        const auto dstSatIt = gatewayToSatelliteMap.find(business.DestinationUserID);

        ofs << "businessId=" << businessId << '\n';
        ofs << "sourceNodeId=" << business.SourceUserID << '\n';
        ofs << "destinationNodeId=" << business.DestinationUserID << '\n';
        if (srcSatIt != userToSatelliteMap.end())
        {
            ofs << "ingressSatellite=" << srcSatIt->second << '\n';
        }
        if (dstSatIt != gatewayToSatelliteMap.end())
        {
            ofs << "egressSatellite=" << dstSatIt->second << '\n';
        }
        ofs << "expectedPath=" << JoinPathForReport(path) << '\n';
        ofs << "hopCount=" << path.size() << '\n';
        ofs << "----\n";
    }
}

const FlowEntry*
FindFlowEntryByDestinationIp(const std::vector<std::pair<uint32_t, FlowEntry>>& entries,
                             Ipv4Address dstIp,
                             uint32_t* matchedKey)
{
    const uint32_t dstKey = dstIp.Get();
    for (const auto& [key, entry] : entries)
    {
        if (key == dstKey)
        {
            if (matchedKey)
            {
                *matchedKey = key;
            }
            return &entry;
        }
    }
    for (const auto& [key, entry] : entries)
    {
        if (entry.dstIp == dstIp)
        {
            if (matchedKey)
            {
                *matchedKey = key;
            }
            return &entry;
        }
    }
    return nullptr;
}

StaticFlowValidationResult
ValidateInstalledFlowTablesAgainstOspfPaths(
    const std::filesystem::path& outputPath,
    const std::unordered_map<int, std::vector<int>>& ospfBusinessPaths,
    const std::vector<BusinessExt>& businessesExt,
    const std::unordered_map<int, Ipv4Address>& nodePrimaryIps,
    const NodeContainer& satellites,
    const OspfReadonlyBridgeHelper::BridgeTable& bridgeTable,
    const std::unordered_map<uint32_t, GatewayAttachmentInfo>& gatewayAttachments)
{
    StaticFlowValidationResult summary;
    summary.businessCount = businessesExt.size();
    std::ofstream ofs(outputPath, std::ios::trunc);
    if (!ofs.is_open())
    {
        summary.allPassed = false;
        return summary;
    }

    const auto satDevices = BuildSatelliteDeviceMap(satellites);
    const std::unordered_set<uint32_t> satelliteNodeIds = [&satellites]() {
        std::unordered_set<uint32_t> ids;
        ids.reserve(satellites.GetN());
        for (uint32_t i = 0; i < satellites.GetN(); ++i)
        {
            Ptr<Node> node = satellites.Get(i);
            if (node)
            {
                ids.insert(node->GetId());
            }
        }
        return ids;
    }();

    ofs << "[FlowTableVsOspfValidation]\n";
    ofs << "businessCount=" << businessesExt.size() << '\n';

    for (const auto& business : businessesExt)
    {
        const int businessId = business.BusinessID;
        bool businessPass = true;
        std::string reason = "ok";
        std::vector<std::string> hopReports;

        auto pathIt = ospfBusinessPaths.find(businessId);
        if (pathIt == ospfBusinessPaths.end() || pathIt->second.size() < 2)
        {
            businessPass = false;
            reason = "missing_or_too_short_expected_path";
        }

        Ipv4Address dstIp;
        if (businessPass)
        {
            auto dstIpIt = nodePrimaryIps.find(business.DestinationUserID);
            if (dstIpIt == nodePrimaryIps.end())
            {
                businessPass = false;
                reason = "destination_primary_ip_missing";
            }
            else
            {
                dstIp = dstIpIt->second;
            }
        }

        if (businessPass)
        {
            const std::vector<int>& path = pathIt->second;
            for (size_t i = 0; i + 1 < path.size(); ++i)
            {
                const int current = path[i];
                const int expectedNext = path[i + 1];
                if (current < 0)
                {
                    businessPass = false;
                    reason = "negative_node_in_expected_path";
                    break;
                }

                const uint32_t currentNodeId = static_cast<uint32_t>(current);
                if (satelliteNodeIds.find(currentNodeId) == satelliteNodeIds.end())
                {
                    continue;
                }

                std::ostringstream hopLine;
                hopLine << "hop[" << i << "] current=" << currentNodeId
                        << " expectedNext=" << expectedNext;

                auto devIt = satDevices.find(currentNodeId);
                if (devIt == satDevices.end() || !devIt->second)
                {
                    hopLine << " matchedEntry=false reason=missing_satellite_device";
                    hopReports.push_back(hopLine.str());
                    businessPass = false;
                    reason = "missing_satellite_device";
                    continue;
                }

                const auto entries = devIt->second->ExportFlowTableEntries();
                uint32_t matchedKey = 0;
                const FlowEntry* entry = FindFlowEntryByDestinationIp(entries, dstIp, &matchedKey);
                if (!entry)
                {
                    hopLine << " matchedEntry=false reason=destination_ip_not_found";
                    hopReports.push_back(hopLine.str());
                    businessPass = false;
                    reason = "destination_ip_not_found";
                    continue;
                }

                bool nextHopOk = true;
                bool outputPortOk = true;
                std::string bridgeReason = "ok";
                if (entry->action != "forward")
                {
                    nextHopOk = false;
                    bridgeReason = "action_is_not_forward";
                }
                else if (entry->outNodeIndex != expectedNext)
                {
                    nextHopOk = false;
                    bridgeReason = "outNodeIndex_mismatch";
                }

                if (expectedNext >= 0 &&
                    satelliteNodeIds.find(static_cast<uint32_t>(expectedNext)) != satelliteNodeIds.end())
                {
                    auto routerIt = bridgeTable.satIdToRouterId.find(static_cast<uint32_t>(expectedNext));
                    auto byCurrentIt = bridgeTable.byCurrentSatAndTargetRouter.find(currentNodeId);
                    if (routerIt != bridgeTable.satIdToRouterId.end() &&
                        byCurrentIt != bridgeTable.byCurrentSatAndTargetRouter.end())
                    {
                        auto hopIt = byCurrentIt->second.find(routerIt->second.Get());
                        if (hopIt != byCurrentIt->second.end())
                        {
                            if (entry->outputPort != hopIt->second.outPort)
                            {
                                outputPortOk = false;
                                bridgeReason = "outputPort_mismatch_with_bridgeTable";
                            }
                        }
                    }
                }
                else
                {
                    auto gatewayAttachIt = gatewayAttachments.find(static_cast<uint32_t>(expectedNext));
                    if (gatewayAttachIt != gatewayAttachments.end())
                    {
                        if (entry->outputPort != gatewayAttachIt->second.outputPort)
                        {
                            outputPortOk = false;
                            bridgeReason = "gateway_outputPort_mismatch";
                        }
                        if (entry->gwIp != gatewayAttachIt->second.gatewayIp)
                        {
                            nextHopOk = false;
                            bridgeReason = "gateway_nextHopIp_mismatch";
                        }
                    }
                }

                hopLine << " matchedEntry=true"
                        << " matchedKey=" << matchedKey
                        << " actualOutNodeIndex=" << entry->outNodeIndex
                        << " actualOutputPort=" << entry->outputPort
                        << " actualNextHopIp=" << entry->gwIp
                        << " matchedAction=" << entry->action
                        << " nextHopOk=" << (nextHopOk ? "true" : "false")
                        << " outputPortOk=" << (outputPortOk ? "true" : "false");
                if (!nextHopOk || !outputPortOk)
                {
                    hopLine << " mismatchReason=" << bridgeReason;
                    businessPass = false;
                    if (reason == "ok")
                    {
                        reason = bridgeReason;
                    }
                }
                hopReports.push_back(hopLine.str());
            }
        }

        ofs << "----\n";
        ofs << "businessId=" << businessId << '\n';
        ofs << "expectedPath=";
        if (pathIt != ospfBusinessPaths.end())
        {
            ofs << JoinPathForReport(pathIt->second);
        }
        ofs << '\n';
        ofs << "result=" << (businessPass ? "PASS" : "FAIL") << '\n';
        for (const auto& line : hopReports)
        {
            ofs << line << '\n';
        }
        ofs << "reason=" << reason << '\n';

        if (businessPass)
        {
            ++summary.passedBusinesses;
        }
        else
        {
            ++summary.failedBusinesses;
            summary.allPassed = false;
        }
    }

    ofs.seekp(0, std::ios::end);
    ofs << "----\n";
    ofs << "passedBusinesses=" << summary.passedBusinesses << '\n';
    ofs << "failedBusinesses=" << summary.failedBusinesses << '\n';
    return summary;
}

bool
InferFlowIdByDestination(const OspfPathValidationRuntime& runtime, Ipv4Address dstIp, uint32_t& flowId)
{
    auto dstIt = runtime.dstIpToFlows.find(dstIp.Get());
    if (dstIt == runtime.dstIpToFlows.end() || dstIt->second.size() != 1)
    {
        return false;
    }
    flowId = dstIt->second.front();
    return true;
}

template <typename TraceType>
void
RecordForwardTraceCommon(const TraceType& trace, const std::string& deviceType)
{
    if (!g_ospfValidationRuntime || !g_ospfValidationRuntime->enabled)
    {
        return;
    }

    auto& runtime = *g_ospfValidationRuntime;
    uint32_t groupedFlowId = trace.flowId;
    bool missingFlowTag = !trace.hasFlowTag;
    if (missingFlowTag)
    {
        if (!InferFlowIdByDestination(runtime, trace.dstIp, groupedFlowId))
        {
            return;
        }
    }

    if (runtime.monitoredFlowIds.find(groupedFlowId) == runtime.monitoredFlowIds.end())
    {
        return;
    }

    const std::string packetKey = trace.hasSequence
                                      ? ("s:" + std::to_string(trace.sequence))
                                      : ("u:" + std::to_string(trace.packetUid));
    auto& selectedPacketKeys = runtime.selectedPacketKeysByFlow[groupedFlowId];
    bool alreadySelected = selectedPacketKeys.find(packetKey) != selectedPacketKeys.end();
    if (!alreadySelected)
    {
        uint32_t& selectedCount = runtime.selectedPacketCountByFlow[groupedFlowId];
        if (selectedCount >= runtime.maxPacketsPerFlow)
        {
            return;
        }
        selectedPacketKeys.insert(packetKey);
        ++selectedCount;
    }

    ForwardTraceRecord record;
    record.timeSeconds = trace.timeSeconds;
    record.flowId = groupedFlowId;
    record.observedFlowId = trace.flowId;
    record.missingFlowTag = missingFlowTag;
    record.sequence = trace.sequence;
    record.hasSequence = trace.hasSequence;
    record.packetUid = trace.packetUid;
    record.currentNodeId = trace.currentNodeId;
    record.srcIp = trace.srcIp;
    record.dstIp = trace.dstIp;
    record.matchedKey = trace.matchedKey;
    record.matched = trace.matched;
    record.matchedByFlowId = trace.matchedByFlowId;
    record.matchedFromOldTable = trace.matchedFromOldTable;
    record.blockedOldSatelliteDownlink = trace.blockedOldSatelliteDownlink;
    record.deviceType = deviceType;
    record.action = trace.action;
    record.outputPort = trace.outputPort;
    record.outNodeIndex = trace.outNodeIndex;
    record.nextHopIp = trace.nextHopIp;
    record.reason = trace.reason;
    record.packetKey = packetKey;
    runtime.records.push_back(record);

    if (runtime.verbose)
    {
        std::cout << "[OSPFValidationTrace] t=" << record.timeSeconds
                  << " flowId=" << record.flowId
                  << " packetKey=" << record.packetKey
                  << " node=" << record.currentNodeId
                  << " dst=" << record.dstIp
                  << " action=" << record.action
                  << " outPort=" << record.outputPort
                  << " outNodeIndex=" << record.outNodeIndex
                  << " reason=" << record.reason << std::endl;
    }
}

void
RecordSatelliteForwardTrace(const satelliteNetDevice::ForwardDecisionTrace& trace)
{
    RecordForwardTraceCommon(trace, "satelliteNetDevice");
}

void
RecordGroundForwardTrace(const groundNetDevice::ForwardDecisionTrace& trace)
{
    RecordForwardTraceCommon(trace, "groundNetDevice");
}

void
WriteActualForwardTraceCsv(const std::filesystem::path& outputPath,
                           const std::vector<ForwardTraceRecord>& records)
{
    std::ofstream ofs(outputPath, std::ios::trunc);
    if (!ofs.is_open())
    {
        return;
    }

    ofs << "time,flowId,sequence,packetUid,currentNodeId,srcIp,dstIp,matchedKey,action,outputPort,"
           "outNodeIndex,nextHopIp,reason,missingFlowTag,deviceType\n";
    for (const auto& r : records)
    {
        ofs << std::fixed << std::setprecision(9) << r.timeSeconds << ','
            << r.flowId << ','
            << (r.hasSequence ? std::to_string(r.sequence) : "") << ','
            << r.packetUid << ','
            << r.currentNodeId << ','
            << r.srcIp << ','
            << r.dstIp << ','
            << (r.matched ? std::to_string(r.matchedKey) : "") << ','
            << CsvEscape(r.action) << ','
            << r.outputPort << ','
            << r.outNodeIndex << ','
            << r.nextHopIp << ','
            << CsvEscape(r.reason) << ','
            << (r.missingFlowTag ? "true" : "false") << ','
            << CsvEscape(r.deviceType) << '\n';
    }
}

std::vector<uint32_t>
BuildRawPathFromTrace(const std::vector<const ForwardTraceRecord*>& packetRecords)
{
    std::vector<uint32_t> path;
    for (const auto* record : packetRecords)
    {
        if (!record)
        {
            continue;
        }
        if (path.empty() || path.back() != record->currentNodeId)
        {
            path.push_back(record->currentNodeId);
        }
    }
    return path;
}

struct PathNormalizationResult
{
    std::vector<uint32_t> normalizedPath;
    bool sourceNodeInferred{false};
    bool destinationNodeInferred{false};
    int inferredSourceNode{-1};
    std::string sourceInferenceReason;
    std::string destinationInferenceReason;
};

PathNormalizationResult
NormalizeActualPath(const std::vector<uint32_t>& rawPath,
                    const std::vector<const ForwardTraceRecord*>& packetRecords,
                    const std::vector<uint32_t>& expectedPath)
{
    PathNormalizationResult result;
    std::unordered_set<uint32_t> expectedNodes(expectedPath.begin(), expectedPath.end());
    for (uint32_t nodeId : rawPath)
    {
        if (expectedNodes.find(nodeId) == expectedNodes.end())
        {
            continue;
        }
        if (result.normalizedPath.empty() || result.normalizedPath.back() != nodeId)
        {
            result.normalizedPath.push_back(nodeId);
        }
    }

    if (expectedPath.size() >= 2 && !result.normalizedPath.empty() &&
        result.normalizedPath.front() != expectedPath.front() &&
        result.normalizedPath.front() == expectedPath[1])
    {
        result.normalizedPath.insert(result.normalizedPath.begin(), expectedPath.front());
        result.sourceNodeInferred = true;
        result.inferredSourceNode = static_cast<int>(expectedPath.front());
        result.sourceInferenceReason =
            "actual trace starts from first forwarding/receiving satellite, "
            "source node inferred from expected path and static first-hop validation";
    }

    if (!expectedPath.empty() && !result.normalizedPath.empty() &&
        result.normalizedPath.back() != expectedPath.back())
    {
        const bool destinationAbsentInTrace =
            std::find(result.normalizedPath.begin(),
                      result.normalizedPath.end(),
                      expectedPath.back()) == result.normalizedPath.end();

        if (expectedPath.size() >= 2 &&
            result.normalizedPath.back() == expectedPath[expectedPath.size() - 2] &&
            destinationAbsentInTrace)
        {
            result.normalizedPath.push_back(expectedPath.back());
            result.destinationNodeInferred = true;
            result.destinationInferenceReason =
                "gateway destination inferred because trace usually ends at last forwarding "
                "satellite before gateway delivery";
        }
    }

    if (!packetRecords.empty() && !expectedPath.empty())
    {
        const auto* last = packetRecords.back();
        if (last && !result.destinationNodeInferred && !result.normalizedPath.empty() &&
            result.normalizedPath.back() != expectedPath.back() && last->outNodeIndex >= 0 &&
            static_cast<uint32_t>(last->outNodeIndex) == expectedPath.back())
        {
            result.normalizedPath.push_back(expectedPath.back());
            result.destinationNodeInferred = true;
            result.destinationInferenceReason =
                "gateway destination inferred from last forwarding outNodeIndex";
        }
    }

    return result;
}

int
FindFirstMismatchIndex(const std::vector<uint32_t>& expected, const std::vector<uint32_t>& actual)
{
    const size_t minLen = std::min(expected.size(), actual.size());
    for (size_t i = 0; i < minLen; ++i)
    {
        if (expected[i] != actual[i])
        {
            return static_cast<int>(i);
        }
    }
    if (expected.size() != actual.size())
    {
        return static_cast<int>(minLen);
    }
    return -1;
}

bool
HasLoop(const std::vector<uint32_t>& path)
{
    std::unordered_set<uint32_t> seen;
    for (uint32_t node : path)
    {
        if (seen.find(node) != seen.end())
        {
            return true;
        }
        seen.insert(node);
    }
    return false;
}

DynamicPathValidationResult
CompareActualForwardTraceWithOspfPaths(
    const std::filesystem::path& outputPath,
    const std::unordered_map<int, std::vector<int>>& ospfBusinessPaths,
    const std::vector<BusinessExt>& businessesExt,
    const OspfPathValidationRuntime& runtime)
{
    DynamicPathValidationResult summary;
    summary.businessCount = businessesExt.size();

    std::ofstream ofs(outputPath, std::ios::trunc);
    if (!ofs.is_open())
    {
        summary.allPassed = false;
        return summary;
    }

    std::unordered_map<uint32_t, std::unordered_map<std::string, std::vector<const ForwardTraceRecord*>>>
        grouped;
    for (const auto& record : runtime.records)
    {
        grouped[record.flowId][record.packetKey].push_back(&record);
    }

    ofs << "[ActualVsOspfValidation]\n";
    ofs << "businessCount=" << businessesExt.size() << '\n';

    for (const auto& business : businessesExt)
    {
        const uint32_t flowId = static_cast<uint32_t>(business.BusinessID);
        auto expectedIt = ospfBusinessPaths.find(static_cast<int>(flowId));
        std::vector<uint32_t> expectedPath;
        if (expectedIt != ospfBusinessPaths.end())
        {
            expectedPath.reserve(expectedIt->second.size());
            for (int node : expectedIt->second)
            {
                if (node >= 0)
                {
                    expectedPath.push_back(static_cast<uint32_t>(node));
                }
            }
        }

        bool flowPass = true;
        std::string flowReason = "ok";
        uint64_t sampleUid = 0;
        std::string rawActualPathText;
        std::string normalizedActualPathText;
        bool sourceNodeInferred = false;
        bool destinationNodeInferred = false;
        int inferredSourceNode = -1;
        std::string sourceInferenceReason;
        std::string destinationInferenceReason;
        int firstMismatchIndex = -1;
        uint32_t packetCountChecked = 0;

        auto flowGroupIt = grouped.find(flowId);
        if (expectedPath.empty())
        {
            flowPass = false;
            flowReason = "missing_expected_path";
        }
        else if (flowGroupIt == grouped.end() || flowGroupIt->second.empty())
        {
            flowPass = false;
            flowReason = "no_trace_records_for_flow";
        }
        else
        {
            std::vector<std::pair<std::string, std::vector<const ForwardTraceRecord*>>> packets;
            packets.reserve(flowGroupIt->second.size());
            for (const auto& [packetKey, packetRecords] : flowGroupIt->second)
            {
                packets.emplace_back(packetKey, packetRecords);
            }
            std::sort(packets.begin(),
                      packets.end(),
                      [](const auto& lhs, const auto& rhs) {
                          const double lts = lhs.second.empty() ? 0.0 : lhs.second.front()->timeSeconds;
                          const double rts = rhs.second.empty() ? 0.0 : rhs.second.front()->timeSeconds;
                          if (lts == rts)
                          {
                              return lhs.first < rhs.first;
                          }
                          return lts < rts;
                      });

            for (auto& packet : packets)
            {
                auto& packetRecords = packet.second;
                std::sort(packetRecords.begin(),
                          packetRecords.end(),
                          [](const ForwardTraceRecord* lhs, const ForwardTraceRecord* rhs) {
                              if (lhs->timeSeconds == rhs->timeSeconds)
                              {
                                  return lhs->currentNodeId < rhs->currentNodeId;
                              }
                              return lhs->timeSeconds < rhs->timeSeconds;
                          });

                ++packetCountChecked;
                const auto rawPath = BuildRawPathFromTrace(packetRecords);
                const auto normalization =
                    NormalizeActualPath(rawPath, packetRecords, expectedPath);
                const auto& normalizedPath = normalization.normalizedPath;
                const int mismatch = FindFirstMismatchIndex(expectedPath, normalizedPath);
                bool packetPass = true;
                std::string packetReason = "ok";

                for (const auto* rec : packetRecords)
                {
                    if (!rec->matched)
                    {
                        packetPass = false;
                        packetReason = "flowtable_miss_detected";
                        break;
                    }
                    if (rec->action != "forward")
                    {
                        packetPass = false;
                        packetReason = "non_forward_action_detected";
                        break;
                    }
                }

                if (packetPass && HasLoop(normalizedPath))
                {
                    packetPass = false;
                    packetReason = "loop_detected";
                }
                if (packetPass && mismatch != -1)
                {
                    packetPass = false;
                    packetReason = "path_mismatch";
                }

                if (sampleUid == 0 && !packetRecords.empty())
                {
                    sampleUid = packetRecords.front()->packetUid;
                    rawActualPathText = JoinPath(rawPath);
                    normalizedActualPathText = JoinPath(normalizedPath);
                    sourceNodeInferred = normalization.sourceNodeInferred;
                    destinationNodeInferred = normalization.destinationNodeInferred;
                    inferredSourceNode = normalization.inferredSourceNode;
                    sourceInferenceReason = normalization.sourceInferenceReason;
                    destinationInferenceReason = normalization.destinationInferenceReason;
                    firstMismatchIndex = mismatch;
                }

                if (!packetPass)
                {
                    flowPass = false;
                    flowReason = packetReason;
                    rawActualPathText = JoinPath(rawPath);
                    normalizedActualPathText = JoinPath(normalizedPath);
                    sourceNodeInferred = normalization.sourceNodeInferred;
                    destinationNodeInferred = normalization.destinationNodeInferred;
                    inferredSourceNode = normalization.inferredSourceNode;
                    sourceInferenceReason = normalization.sourceInferenceReason;
                    destinationInferenceReason = normalization.destinationInferenceReason;
                    firstMismatchIndex = mismatch;
                    sampleUid = packetRecords.empty() ? 0 : packetRecords.front()->packetUid;
                    break;
                }
            }
        }

        ofs << "----\n";
        ofs << "flowId=" << flowId << '\n';
        ofs << "expectedPath=" << JoinPath(expectedPath) << '\n';
        ofs << "packetCountChecked=" << packetCountChecked << '\n';
        ofs << "result=" << (flowPass ? "PASS" : "FAIL") << '\n';
        ofs << "samplePacketUid=" << sampleUid << '\n';
        ofs << "rawActualPath=" << rawActualPathText << '\n';
        ofs << "normalizedActualPath=" << normalizedActualPathText << '\n';
        ofs << "sourceNodeInferred=" << (sourceNodeInferred ? "true" : "false") << '\n';
        ofs << "destinationNodeInferred=" << (destinationNodeInferred ? "true" : "false")
            << '\n';
        if (sourceNodeInferred)
        {
            ofs << "inferredSourceNode=" << inferredSourceNode << '\n';
            ofs << "sourceInferenceReason=" << sourceInferenceReason << '\n';
        }
        if (destinationNodeInferred)
        {
            ofs << "destinationInferenceReason=" << destinationInferenceReason << '\n';
        }
        ofs << "firstMismatchIndex=" << firstMismatchIndex << '\n';
        if (flowPass)
        {
            flowReason = "ok";
        }
        ofs << "reason=" << flowReason << '\n';

        ++summary.validatedFlows;
        if (flowPass)
        {
            ++summary.passedFlows;
        }
        else
        {
            ++summary.failedFlows;
            summary.allPassed = false;
        }
    }

    ofs << "----\n";
    ofs << "validatedFlows=" << summary.validatedFlows << '\n';
    ofs << "passedFlows=" << summary.passedFlows << '\n';
    ofs << "failedFlows=" << summary.failedFlows << '\n';
    return summary;
}

std::shared_ptr<OspfPathValidationRuntime>
CreateValidationRuntime(const std::vector<BusinessExt>& businessesExt,
                        const std::unordered_map<int, Ipv4Address>& nodePrimaryIps,
                        uint32_t maxPacketsPerFlow,
                        bool verbose)
{
    auto runtime = std::make_shared<OspfPathValidationRuntime>();
    runtime->enabled = true;
    runtime->maxPacketsPerFlow = maxPacketsPerFlow;
    runtime->verbose = verbose;
    for (const auto& business : businessesExt)
    {
        const uint32_t flowId = static_cast<uint32_t>(business.BusinessID);
        runtime->monitoredFlowIds.insert(flowId);
        auto dstIt = nodePrimaryIps.find(business.DestinationUserID);
        if (dstIt != nodePrimaryIps.end())
        {
            runtime->flowToDstIp[flowId] = dstIt->second;
            runtime->dstIpToFlows[dstIt->second.Get()].push_back(flowId);
        }
    }
    return runtime;
}

} // namespace

// 前向声明
void UpdateState(NoccManagerHelper* noccMgr,
                 AlgorithmInputData inputdata,
                 BusinessManagerHelper& bm,
                 NodeContainer& allNodes,
                 UserManagerHelper& userMgr,
                 std::vector<NodeContainer>& allNodes_vector);

void UpdateStatistics(StatisticsCollector& collector, BusinessManagerHelper& bm);
void UpdateStatistics_NoneZero(StatisticsCollector& collector,
                               BusinessManagerHelper& bm,
                               std::vector<uint32_t>& droppacketcount);

void printtime();
// 下面这组参数只控制“评估如何统计”，不影响业务转发本身。
static double g_printTimeIntervalSeconds = 30.0;
// ISL 负载均衡评估：按固定时间窗统计每条星间链路的发送字节数。
static double g_islLoadBalanceSamplingIntervalSeconds = 1.0;
static double g_islLoadBalanceThreshold = 0.8;
// 网络性能恢复比率评估：当前 single_DGM300 里先保留参数入口，
// 后续接入“故障前/故障后”两次容量结果时直接复用。
static double g_faultProbability = 0.0;
static double g_recoveryDelaySeconds = 60.0;
static double g_recoveryWindowSeconds = 10.0;
static double g_recoveryBoundaryThreshold = -1.0;
// 结构韧性评估：对应文档中的 alpha / beta / gamma 组合参数。
static double g_structAlpha = 1.0;
static double g_structBeta = 1.0;
static double g_structGamma = 0.0;
static uint32_t g_structTopK = 10;
// 单域网络效费比中每星馈电波束数，当前配置文件未单独给出，先保留为可调参数。
static uint32_t g_singleFeederBeamCount = 1;
uint32_t BusinessCount = 0;
std::vector<uint32_t> p2p_drop_count;
static bool firstFlowTableWrite = true; // 用于标记是否是第一次写入流表文件
static bool firstSatPosWrite = true; // 用于标记是否第一次写入卫星位置

void
DumpSatelliteConnectionsToFile(const Graph& graph,
                               const NodeContainer& satellites,
                               const std::string& outputPath)
{
    std::filesystem::create_directories(std::filesystem::path(outputPath).parent_path());
    std::ofstream out(outputPath, std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入卫星连接关系文件: " << outputPath << std::endl;
        return;
    }

    std::unordered_set<uint32_t> satIds;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        satIds.insert(satellites.Get(i)->GetId());
    }

    std::set<std::pair<uint32_t, uint32_t>> uniqueLinks;
    uint64_t linkCount = 0;

    out << "# DGM 卫星连接关系（去重后无向边）" << std::endl;
    out << "# 格式: satA satB distance_m" << std::endl;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        uint32_t satId = satellites.Get(i)->GetId();
        const auto& neighbors = graph.getNeighbors(static_cast<int>(satId));
        for (const auto& neighbor : neighbors)
        {
            uint32_t neighborId = static_cast<uint32_t>(neighbor.first);
            if (satIds.find(neighborId) == satIds.end())
            {
                continue;
            }
            uint32_t a = std::min(satId, neighborId);
            uint32_t b = std::max(satId, neighborId);
            auto key = std::make_pair(a, b);
            if (a == b || uniqueLinks.find(key) != uniqueLinks.end())
            {
                continue;
            }
            uniqueLinks.insert(key);
            out << a << " " << b << " " << neighbor.second << std::endl;
            ++linkCount;
        }
    }

    out << "# total_links " << linkCount << std::endl;
    out.close();
    std::cout << "卫星连接关系已写入: " << outputPath << "，链路数: " << linkCount << std::endl;
}

void
DumpFullGraphToFile(const Graph& graph, const std::string& outputPath)
{
    std::filesystem::create_directories(std::filesystem::path(outputPath).parent_path());
    std::ofstream out(outputPath, std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入完整图文件: " << outputPath << std::endl;
        return;
    }

    out << "# 完整图邻接表（不去重）" << std::endl;
    out << "# 格式: Node <src>: <dst>(<weight>) ..." << std::endl;
    for (int i = 0; i < graph.size(); ++i)
    {
        out << "Node " << i << ":";
        const auto& neighbors = graph.getNeighbors(i);
        for (const auto& neighbor : neighbors)
        {
            out << " " << neighbor.first << "(" << neighbor.second << ")";
        }
        out << std::endl;
    }
    out.close();
    std::cout << "完整图已写入: " << outputPath << std::endl;
}

// 每5秒打印0号卫星位置
void PrintSat0Position(NodeContainer& satellites)
{
    try
    {
        std::filesystem::create_directories("Statistics_874/output");
        std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
        std::string posFile = "Statistics_874/output/sat0_position_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";

        if (satellites.GetN() > 0)
        {
            Ptr<Node> sat0 = satellites.Get(0);
            Ptr<MobilityModel> mob = sat0->GetObject<MobilityModel>();
            if (mob)
            {
                Vector p = mob->GetPosition();
                std::ios_base::openmode mode = firstSatPosWrite ? std::ios::trunc : std::ios::app;
                std::ofstream ofs(posFile, mode);
                if (ofs.is_open())
                {
                    ofs << "time " << Simulator::Now().GetSeconds() << "s: "
                        << "x=" << p.x << ", y=" << p.y << ", z=" << p.z << "\n";
                    ofs.close();
                    firstSatPosWrite = false;
                }
            }
        }
    }
    catch (const std::exception&)
    {
    }
    Simulator::Schedule(Seconds(5.0), &PrintSat0Position, satellites);
}

// void MacTxDropCallback(Ptr<const Packet> packet)
// {
//     p2p_drop_count.push_back(packet->GetUid());
// }
int
main(int argc, char* argv[])
{
    // GlobalValue::Bind("SimulatorImplementationType", StringValue("ns3::RealtimeSimulatorImpl"));
    //记录开始时间
    auto start_time = std::chrono::high_resolution_clock::now();
    GlobalValue::Bind("ChecksumEnabled", BooleanValue(true));
    // LogComponentEnable("UserManager", LOG_LEVEL_INFO);
    LogComponentEnable("NoccManagerHelper", LOG_LEVEL_INFO);
    double unifiedUpdateDelay = 0.5;

    bool enableOspfPathValidation = true;
    uint32_t ospfValidationMaxPacketsPerFlow = 20;
    bool ospfValidationVerbose = false;
    bool ospfValidationFastExit = false;
    double ospfValidationExtraRunSeconds = 5.0;

    CommandLine cmd;
    cmd.AddValue("enableOspfPathValidation",
                 "Enable OSPF expected-vs-actual forwarding path validation",
                 enableOspfPathValidation);
    cmd.AddValue("ospfValidationMaxPacketsPerFlow",
                 "Max sampled packets per business flow for dynamic path validation",
                 ospfValidationMaxPacketsPerFlow);
    cmd.AddValue("ospfValidationVerbose",
                 "Enable verbose per-hop OSPF validation tracing",
                 ospfValidationVerbose);
    cmd.AddValue("ospfValidationFastExit",
                 "Enable fast-exit mode for OSPF path validation business phase",
                 ospfValidationFastExit);
    cmd.AddValue("ospfValidationExtraRunSeconds",
                 "Business-phase run duration in fast-exit mode",
                 ospfValidationExtraRunSeconds);
    cmd.Parse(argc, argv);

    // Create results folder
    std::filesystem::path dirName = "results/single_DGM300-ospf";

    try
        {
        std::filesystem::create_directories (dirName);
        }
    catch (const std::filesystem::filesystem_error &e)
        {
        std::cerr << "Error: " << e.what () << std::endl;
        }

    const std::filesystem::path ospfExpectedPathFile = dirName / "ospf_expected_paths.txt";
    const std::filesystem::path flowtableVsOspfReportFile =
        dirName / "flowtable_vs_ospf_report.txt";
    const std::filesystem::path actualForwardTraceFile = dirName / "actual_forward_trace.csv";
    const std::filesystem::path actualVsOspfReportFile = dirName / "actual_vs_ospf_report.txt";
    StaticFlowValidationResult staticFlowValidationSummary;
    DynamicPathValidationResult dynamicPathValidationSummary;

    // 1. 参数设置
    ConstellationConfig DGM;
    UserConfig user;
    GatewayConfig gateway;
    std::vector<Coordinate3D> gatewayCoords;
    Vector nocc_location;
    BusinessConfig business;

    //PolicyConfig policy;
    uint32_t slot_duration = 0;
    uint32_t     slot_time = 0;
    double simulate_end = 0;

    // LoadConfigFromFile("Statistics_874/data/config.json",
    //                    XW, user, gateway, gatewayCoords,
    //                    nocc_location, business, numBusinesses ,policy,
    //                    slot_duration, slot_time, simulate_end, algo_type,
    //                    orbitNum, orbitSat);
    
    LoadConfigFromFile("scratch/config_DGM300.json",
    DGM, user, gateway, gatewayCoords,
    nocc_location, business, numBusinesses ,
    slot_duration, slot_time, simulate_end, algo_type,
    orbitNum, orbitSat);

    phaseFactor = DGM.phaseFactor;
    interOrbitLinkCount = static_cast<int>(DGM.interOrbitLinkCount);
    // 将星座参数添加到vector中
    std::vector<ConstellationConfig> constellations;
    constellations.push_back(DGM);

    // 转换为PosList格式
    PosList gatewayPosList;
    for (const auto& coord : gatewayCoords)
    {
        gatewayPosList.emplace_back(coord.lon, coord.lat, coord.height);
    }

    std::cout << "开始创建仿真节点..." << std::endl;
    // 若外部配置为 FlowTrace，则内部逻辑视为 LBBD（仅影响算法交互，不影响文件命名）
    algo_type_internal = (algo_type == "FlowTrace") ? std::string("LBBD") : algo_type;


    //***********************  3. 创建仿真节点  ***********************
    // 生成卫星节点
    SatelliteManagerHelper satMgr;
    NodeContainer satellites_DGM = satMgr.GenerateSat(DGM.tle);
    satMgr.AssignSystemId(satellites_DGM, DGM.orbitNum, DGM.orbitSat, 1);

    NodeContainer satellites_have_gsl;
    satellites_have_gsl.Add(satellites_DGM);

    NodeContainer satellites;
    satellites.Add(satellites_DGM);

    //信关站、NOCC节点
    UserManagerHelper userMgr;
    NoccManagerHelper noccMgr;
    noccMgr.SetUnifiedUpdateDelay(Seconds(unifiedUpdateDelay));
    userMgr.SetUserDistribution(user.totalUser, uniform);
    userMgr.SetUserPosList(user.userPositions);
    userMgr.SetGate(6, gatewayPosList);
    userMgr.SetGatewayBps(DataRate(gateway.uplink), DataRate(gateway.downlink));
    userMgr.SetUserLinkRate(DataRate("500Mbps"));
    NodeContainer users = userMgr.GenerateUser();
    NodeContainer gateways = userMgr.GenerateGateway();
    NodeContainer nocc = userMgr.GenerateNOCC(nocc_location.x, nocc_location.y, nocc_location.z);

    // 将所有节点添加到allNodes容器中
    NodeContainer allNodes;
    allNodes.Add(satellites_DGM);
    allNodes.Add(users);
    allNodes.Add(gateways);
    allNodes.Add(nocc);

    //***********************  3. end  ***********************

    // DGM星座初始化完成（实际调度时会在UpdateState中按GenerateGraphDGM建图）
    std::cout << "DGM星座初始化完成，包含 " << satellites_DGM.GetN() << " 颗卫星" << std::endl;


    // 4. 创建仿真链路并分配IP
    NetDeviceContainer gsl = userMgr.GenerateGSLLink(satellites_have_gsl, users, gateways);
    NetDeviceContainer gnl = userMgr.GenerateGNLink(gateways, nocc);
    NetDeviceContainer isl_DGM = satMgr.GenerateLink(satellites_DGM, DGM);

    std::vector<std::map<Direction, uint32_t>> portMaps = satMgr.GetPortMaps();
    std::vector<std::unordered_map<uint32_t, uint32_t>> neighborPortMaps =
        satMgr.GetNeighborPortMaps();
    std::ofstream file1("portMaps.txt");
    size_t portDumpCount = portMaps.size();
    for (size_t nodeId = 0; nodeId < portDumpCount; ++nodeId)
    {
        const auto& portMap = portMaps[nodeId];
        file1 << "Node " << nodeId << " PortMaps: ";
        for (const auto& [direction, port] : portMap)
        {
            file1 << direction << ":" << port << " ";
        }
        file1 << std::endl;
    }
    file1.close();
    NetDeviceContainer isl;
    isl.Add(isl_DGM);
    // isl.Add(isl_DGM);
    // 星间链路增加portmaps返回

    NetDeviceContainer sgw_DGM = satMgr.GenerateSGW(satellites_DGM, DGM.crossGateway);
    NetDeviceContainer sgw;
    sgw.Add(sgw_DGM);

    Ipv4AddressHelper address;
    address.SetBase("10.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gslIf = userMgr.AssignGSLIp(gsl, address);
    address.SetBase("100.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer gnlIf = userMgr.AssignGNLIp(gnl, address);
    address.SetBase("192.2.0.0", "255.255.0.0");
    Ipv4InterfaceContainer islIf_DGM = satMgr.AssignISLIP(isl_DGM, address);
    address.SetBase("200.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer sgwIf = satMgr.AssignISLIP(sgw, address);

    std::vector<std::pair<Ipv4Address, Mac48Address>> ip2mac = userMgr.PopulateArpCaches(allNodes);

    // 5. 初始化NOCC控制器
    noccMgr.SetMembers(constellations, ip2mac, slot_duration, slot_time);
    noccMgr.SetMembers(DGM.orbitNum, DGM.orbitSat, DGM.phaseFactor, ip2mac, slot_duration, slot_time);

    // 创建交互信息输出文件（LBBD 在文件名中替换为 FlowTrace）
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
    std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" + 
                                  std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + 
                                  "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    
    // 设置NOCC管理器的输出文件
    noccMgr.SetInteractionOutputFile(interactionFile);
    
    // 写入文件头信息
    std::ofstream interactionOut(interactionFile);
    if (interactionOut.is_open()) {
        interactionOut << "=== 仿真与算法交互信息记录 ===" << std::endl;
        interactionOut << "仿真参数: 轨道数=" << orbitNum << ", 每轨卫星数=" << orbitSat << std::endl;
        interactionOut << "算法类型: " << algo_type << std::endl;
        interactionOut << "业务数量: " << numBusinesses << std::endl;
        interactionOut << "仿真总时长: " << simulate_end << "秒" << std::endl;
        interactionOut << "=================================" << std::endl;
        interactionOut.close();
        std::cout << "交互信息将保存到: " << interactionFile << std::endl;
    }

    // 设置轨道参数（为了兼容旧的 InitializeFlowtable 函数）
    // 使用第一个星座的参数作为默认值

    noccMgr.SetNumbers(satellites.GetN(), users.GetN());
    noccMgr.SetportMaps(&portMaps);
    noccMgr.SetNeighborPortMaps(&neighborPortMaps);
    noccMgr.m_droppacketcount.resize(10000);
    noccMgr.SetAllNodes(allNodes);

    // OSPF先运行30s完成初始收敛，业务从31s开始发送。
    const double ospfWarmupSeconds = 30.0;
    const double businessStartOffsetSeconds = ospfWarmupSeconds + 1.0;

    /******* 创建业务 *******/
    BusinessManagerHelper bm;
    std::vector<BusinessExt> businessesExt;
    std::unordered_map<int, std::vector<int>> routingFilePaths;

    const uint32_t highPriorityBusinessCount = 1;
    const uint16_t businessPort = 9;
    const uint32_t satelliteCount = satellites.GetN();
    const uint32_t userCount = users.GetN();
    const uint32_t gatewayCount = gateways.GetN();

    if (satelliteCount == 0 || gatewayCount == 0)
    {
        std::cerr << "无法创建高优先级业务: satelliteCount=" << satelliteCount
                  << " gatewayCount=" << gatewayCount << std::endl;
        return 1;
    }

    businessesExt.reserve(highPriorityBusinessCount);
    std::vector<std::pair<double, double>> businessWindows;
    businessWindows.reserve(highPriorityBusinessCount);

    const uint32_t gatewayStartIndex = satelliteCount + userCount;
    const double highPriorityWeight = 20.0;
    const double businessStopTime = businessStartOffsetSeconds + std::max(1.0, simulate_end);

    for (uint32_t i = 0; i < highPriorityBusinessCount; ++i)
    {
        const int sourceSatelliteIndex = static_cast<int>(i % satelliteCount);
        const int destinationGatewayIndex =
            static_cast<int>(gatewayStartIndex + (i % gatewayCount));

        // 高优先级业务带宽使用50Mbps的确定性分布，便于复现实验。
        const double requiredBandwidthMbps = 50;

        BusinessExt businessItem = {static_cast<int>(i),
                                    static_cast<int>(i),
                                    sourceSatelliteIndex,
                                    destinationGatewayIndex,
                                    requiredBandwidthMbps,
                                    highPriorityWeight,
                                    0.0,
                                    0.0,
                                    UserToGateway,
                                    HighPriority,
                                    0,
                                    Command,
                                    -1};
        businessesExt.push_back(businessItem);
        businessWindows.emplace_back(businessStartOffsetSeconds, businessStopTime);
    }

    bm.InstallApplicationsWithTimeRanges(businessesExt, businessWindows, allNodes, businessPort);
    ApplicationContainer serverApps = bm.GetServerApps();
    ApplicationContainer clientApps = bm.GetClientApps();

    if (clientApps.GetN() != businessesExt.size())
    {
        std::cerr << "客户端应用数量与业务数量不一致: clientApps=" << clientApps.GetN()
                  << " businesses=" << businessesExt.size() << std::endl;
        return 1;
    }

    std::cout << "已创建高优先级业务: " << businessesExt.size()
              << " 条，业务发送窗口: " << businessStartOffsetSeconds << "s - "
              << businessStopTime << "s" << std::endl;

    noccMgr.SetAllBusinesses(businessesExt);
    numBusinesses = businessesExt.size();
    BusinessCount = businessesExt.size();
    inputdata.Businesses = ConvertBusinessExtToSimple(businessesExt);
    inputdata.CurrentTime = static_cast<int>(Simulator::Now().GetSeconds());

    std::map<uint32_t, uint32_t> dropbusiness_map;
    for (const auto& business : businessesExt)
    {
        dropbusiness_map.insert({static_cast<uint32_t>(business.BusinessID), 0});
    }
    noccMgr.m_dropbusiness_map = &dropbusiness_map;
    for (uint32_t i = 0; i < clientApps.GetN(); i++)
    {
        DynamicCast<MyUdpClient>(clientApps.Get(i))->m_dropbusiness_map = &dropbusiness_map;
    }

    /***********************/

    std::vector<NodeContainer> allNodes_vector;
    allNodes_vector.push_back(satellites);
    allNodes_vector.push_back(users);
    allNodes_vector.push_back(gateways);
    allNodes_vector.push_back(nocc);

    Graph graph_init = GenerateGraphDGM(allNodes_vector[0],
                                        allNodes_vector[1],
                                        allNodes_vector[2],
                                        allNodes_vector[3],
                                        orbitNum,
                                        orbitSat,
                                        phaseFactor,
                                        interOrbitLinkCount);
    DumpFullGraphToFile(graph_init, "Statistics_874/output/dgm_full_graph_init.txt");
    UserToSatelliteMap = graph_init.GetUserToSatelliteMap();
    GatewayToSatelliteMap = graph_init.GetGatewayToSatelliteMap();

    const auto physicalNeighborProbe = OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
    const auto participatingIfs =
        BuildParticipatingIslInterfaces(satellites, graph_init, physicalNeighborProbe);

    StaticRoutingProbe staticBeforeMyRouting = ProbeStaticRoutingAvailability(satellites);
    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(1.0)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(4.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(1.0)));

    const uint32_t islMetric = 10;
    const uint32_t nonSatMetric = 1000;
    OspfApp::MetricsAdjList metrics =
        BuildSatelliteMetricsFromRealTopology(satellites, islMetric, nonSatMetric);
    ApplicationContainer ospfApps;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        ospfApps.Add(ospfHelper.Install(satellites.Get(i), participatingIfs[i]));
    }
    OspfApp::UpdateAllNodesMetrices(ospfApps, satellites, &metrics);
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(i));
        if (!app)
        {
            continue;
        }
        const uint32_t areaId = static_cast<uint32_t>(i / static_cast<uint32_t>(orbitSat)) + 1;
        app->SetArea(areaId);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(satellites);
    ospfApps.Start(Seconds(1.0));
    ospfApps.Stop(Seconds(ospfWarmupSeconds));

    std::unordered_map<uint32_t, uint64_t> routeSigSnapshot1;
    std::unordered_map<uint32_t, uint64_t> routeSigSnapshot2;
    const double snap1 = std::max(2.0, ospfWarmupSeconds - 6.0);
    const double snap2 = std::max(3.0, ospfWarmupSeconds - 1.0);
    Simulator::Schedule(Seconds(snap1), &CaptureRouteSignatures, satellites, &routeSigSnapshot1);
    Simulator::Schedule(Seconds(snap2), &CaptureRouteSignatures, satellites, &routeSigSnapshot2);

    // 在仿真开始前把 ISL 采样挂到 p2p 设备上。
    // 后面负载均衡能力评估直接使用这里累计的每窗口发送字节。
    auto islTrace = NetworkCapacityHelper::TrackIsl(
        isl_DGM,
        graph_init,
        satellites,
        orbitNum,
        orbitSat,
        DGM.ISL_Inner_Orbit,
        DGM.ISL_Inter_Orbit,
        g_islLoadBalanceSamplingIntervalSeconds,
        std::max(1.0, simulate_end));



    // 创建统计收集器
    StatisticsCollector collector = StatisticsCollector(uint32_t(0),
                                                        std::string("874_v4_NoneZero"),
                                                        &businessesExt,
                                                        allNodes,
                                                        satellites,
                                                        bm.GetClientApps(),
                                                        serverApps);
    collector.m_droppacketcount = &noccMgr.m_droppacketcount;
    collector.businessCount = BusinessCount;
    collector.ClearStatistics();
    Simulator::Schedule(Seconds(businessStartOffsetSeconds + 1.1),
                        &UpdateStatistics_NoneZero,
                        collector,
                        bm,
                        noccMgr.m_droppacketcount);
    // // 启动0号卫星位置定时输出（每5秒）
    // Simulator::Schedule(Seconds(1.0), &PrintSat0Position, satellites);

    printtime();

    Simulator::Schedule(Seconds(businessStartOffsetSeconds), []() {
        std::cout << "开始发包" << std::endl;
    });
    Simulator::Schedule(Seconds(businessStartOffsetSeconds + simulate_end), []() {
        std::cout << "结束发包" << std::endl;
    });

    Simulator::Stop(Seconds(ospfWarmupSeconds));
    Simulator::Run();

    bool routeSignaturesStable = true;
    if (routeSigSnapshot1.size() != routeSigSnapshot2.size() || routeSigSnapshot1.empty())
    {
        routeSignaturesStable = false;
    }
    else
    {
        for (const auto& [satId, sig1] : routeSigSnapshot1)
        {
            auto it = routeSigSnapshot2.find(satId);
            if (it == routeSigSnapshot2.end() || it->second != sig1)
            {
                routeSignaturesStable = false;
                break;
            }
        }
    }
    if (!routeSignaturesStable)
    {
        std::cerr << "OSPF 初始收敛窗口内路由签名未稳定，停止主链接线。" << std::endl;
        return 1;
    }

    const auto neighborProbe = OspfProbeHelper::ProbeSatelliteNeighborMappings(satellites);
    const auto bridgeTable =
        OspfReadonlyBridgeHelper::BuildBridgeTable(satellites, neighborProbe, neighborPortMaps);
    std::unordered_map<int, std::vector<int>> ospfBusinessPaths;
    const auto candidateSummary = OspfReadonlyBridgeHelper::BuildCandidateBusinessPaths(
        businessesExt,
        routingFilePaths,
        bridgeTable,
        UserToSatelliteMap,
        GatewayToSatelliteMap,
        satellites.GetN(),
        users.GetN(),
        gateways.GetN(),
        &ospfBusinessPaths,
        businessesExt.size());
    if (candidateSummary.candidatePathCount != businessesExt.size() ||
        ospfBusinessPaths.size() != businessesExt.size())
    {
        std::cerr << "OSPF 桥接路径数量不完整: candidatePathCount="
                  << candidateSummary.candidatePathCount << " pathMap=" << ospfBusinessPaths.size()
                  << " businesses=" << businessesExt.size() << std::endl;
        return 1;
    }

    uint32_t unsupportedUserDestinations = 0;
    uint32_t unsupportedGroundSources = 0;
    for (const auto& business : businessesExt)
    {
        if (business.SourceUserID >= static_cast<int>(satellites.GetN()))
        {
            ++unsupportedGroundSources;
        }
        if (business.DestinationUserID >= static_cast<int>(satellites.GetN()) &&
            business.DestinationUserID <
                static_cast<int>(satellites.GetN() + users.GetN()))
        {
            ++unsupportedUserDestinations;
        }
    }
    if (unsupportedUserDestinations != 0)
    {
        std::cerr << "当前 full satellite FIB 初始版本不覆盖用户目的节点，检测到 "
                  << unsupportedUserDestinations << " 条用户目的业务。" << std::endl;
        return 1;
    }
    if (unsupportedGroundSources != 0)
    {
        std::cerr << "当前 full satellite FIB 初始版本仅覆盖卫星源业务，检测到 "
                  << unsupportedGroundSources << " 条地面源业务。" << std::endl;
        return 1;
    }

    NetDeviceContainer switches =
        noccMgr.InitializeSwitch(gsl, isl, gnl, satellites, users, gateways, nocc);
    const auto gatewayAttachments = BuildGatewayAttachmentInfo(gateways, GatewayToSatelliteMap);
    const auto fullFibResult = BuildFullSatelliteFibFromBridgeTable(
        satellites, gateways, bridgeTable, GatewayToSatelliteMap, gatewayAttachments);
    InstallFullSatelliteFib(switches, satellites.GetN(), fullFibResult.satelliteFlowtables);

    const auto nodePrimaryIps = BuildNodePrimaryIpMap(allNodes);
    if (enableOspfPathValidation)
    {
        WriteOspfExpectedPaths(ospfExpectedPathFile,
                               ospfBusinessPaths,
                               businessesExt,
                               GatewayToSatelliteMap,
                               UserToSatelliteMap);
        staticFlowValidationSummary = ValidateInstalledFlowTablesAgainstOspfPaths(
            flowtableVsOspfReportFile,
            ospfBusinessPaths,
            businessesExt,
            nodePrimaryIps,
            satellites,
            bridgeTable,
            gatewayAttachments);
        g_ospfValidationRuntime = CreateValidationRuntime(businessesExt,
                                                          nodePrimaryIps,
                                                          ospfValidationMaxPacketsPerFlow,
                                                          ospfValidationVerbose);
        satelliteNetDevice::SetForwardTraceCallback(&RecordSatelliteForwardTrace);
        groundNetDevice::SetForwardTraceCallback(&RecordGroundForwardTrace);
    }
    else
    {
        g_ospfValidationRuntime.reset();
        satelliteNetDevice::SetForwardTraceCallback(nullptr);
        groundNetDevice::SetForwardTraceCallback(nullptr);
    }
    noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
    StaticRoutingProbe staticAfterMyRouting = ProbeStaticRoutingAvailability(satellites);
    if (staticAfterMyRouting.satellitesWithStatic != 0)
    {
        std::cout << "MyRouting 安装后仍可见 static routing 数量: "
                  << staticAfterMyRouting.satellitesWithStatic << std::endl;
    }

    std::filesystem::create_directories("Statistics_874/output");
    std::string wiringSummaryPath =
        "Statistics_874/output/ospf_initial_mainline_wiring_" + algoForFile + "_" +
        std::to_string(numBusinesses) + ".txt";
    std::ofstream wiringOut(wiringSummaryPath, std::ios::trunc);
    if (wiringOut.is_open())
    {
        wiringOut << "[InitialOspfMainline]" << std::endl;
        wiringOut << "ospfWarmupSeconds=" << ospfWarmupSeconds << std::endl;
        wiringOut << "routeSignaturesStable=" << (routeSignaturesStable ? "true" : "false")
                  << " snapshot1Size=" << routeSigSnapshot1.size()
                  << " snapshot2Size=" << routeSigSnapshot2.size() << std::endl;
        wiringOut << "staticRoutingBeforeMyRouting="
                  << staticBeforeMyRouting.satellitesWithStatic << "/"
                  << staticBeforeMyRouting.totalSatellites << std::endl;
        wiringOut << "staticRoutingAfterMyRouting="
                  << staticAfterMyRouting.satellitesWithStatic << "/"
                  << staticAfterMyRouting.totalSatellites << std::endl;
        wiringOut << "fullFibKey=destination_node_primary_ip_without_flow_id" << std::endl;
        wiringOut << "ospfBusinessPaths=" << ospfBusinessPaths.size() << std::endl;
        wiringOut << "flowtableInitialDownloadMode=full_satellite_fib" << std::endl;
        wiringOut << "flowtableInitialDownloadCount="
                  << (fullFibResult.satelliteDestinationEntries + fullFibResult.gatewayProjectionEntries)
                  << std::endl;
        wiringOut << "fullFibSatelliteDestinationEntries="
                  << fullFibResult.satelliteDestinationEntries << std::endl;
        wiringOut << "fullFibGatewayProjectionEntries="
                  << fullFibResult.gatewayProjectionEntries << std::endl;
        wiringOut << "fullFibReachableSatellitePairs="
                  << fullFibResult.reachableSatellitePairs << std::endl;
        wiringOut << "fullFibUnresolvedSatellitePairs="
                  << fullFibResult.unresolvedSatellitePairs << std::endl;
        wiringOut << "fullFibGatewayProjectionSkipped="
                  << fullFibResult.gatewayProjectionSkipped << std::endl;
        OspfReadonlyBridgeHelper::WriteCandidateSummary(candidateSummary, wiringOut,businessesExt.size());
    }
    DumpSat0FlowTableSnapshot(
        satellites,
        "Statistics_874/output/sat0_flowtable_" + algoForFile + "_" +
            std::to_string(numBusinesses) + ".txt",
        Simulator::Now().GetSeconds(),
        firstFlowTableWrite);
    const SatelliteFlowTableDumpStats satelliteFlowtableStats =
        DumpSatelliteFlowTablesWithIndex(
            satellites, dirName, ospfBusinessPaths, Simulator::Now().GetSeconds());
    const std::vector<int> boundarySatellitesToExplain = {31, 256};
    const auto boundaryUsage =
        AnalyzeBoundarySatelliteUsages(ospfBusinessPaths, boundarySatellitesToExplain, satellites.GetN());
    WriteBoundaryEmptySatelliteExplanation(
        dirName / "boundary_empty_satellite_explanation.txt", boundaryUsage);
    if (wiringOut.is_open())
    {
        wiringOut << "satelliteFlowtableDumpDir=" << (dirName / "satellite_flowtables").string()
                  << std::endl;
        wiringOut << "satelliteFlowtableIndexPath="
                  << (dirName / "satellite_flowtable_index.txt").string() << std::endl;
        wiringOut << "boundaryEmptySatelliteExplanationPath="
                  << (dirName / "boundary_empty_satellite_explanation.txt").string()
                  << std::endl;
        wiringOut << "satelliteFlowtableTotalSatellites="
                  << satelliteFlowtableStats.totalSatellites << std::endl;
        wiringOut << "satelliteFlowtableNonEmptySatellites="
                  << satelliteFlowtableStats.nonEmptyFlowtableSatellites << std::endl;
        wiringOut << "satelliteFlowtableEmptySatellites="
                  << satelliteFlowtableStats.emptyFlowtableSatellites << std::endl;
        wiringOut << "satelliteFlowtableSatellitesOnAnyBusinessPath="
                  << satelliteFlowtableStats.satellitesOnAnyBusinessPath << std::endl;
        wiringOut << "satelliteFlowtableOnPathButEmpty="
                  << satelliteFlowtableStats.satellitesOnBusinessPathButEmpty << std::endl;
        wiringOut << "satelliteFlowtableNoDeviceSatellites="
                  << satelliteFlowtableStats.noFlowtableDeviceSatellites << std::endl;
        wiringOut << "satelliteFlowtableDumpFailedSatellites="
                  << satelliteFlowtableStats.dumpFailedSatellites
                  << std::endl;
    }
    std::cout << "OSPF 初始收敛完成时刻: " << Simulator::Now().GetSeconds() << "s" << std::endl;
    std::cout << "OSPF 业务路径数量: " << ospfBusinessPaths.size() << std::endl;
    std::cout << "初始下发模式: full_satellite_fib" << std::endl;
    std::cout << "Full FIB 统计: satEntries=" << fullFibResult.satelliteDestinationEntries
              << " gatewayEntries=" << fullFibResult.gatewayProjectionEntries
              << " reachablePairs=" << fullFibResult.reachableSatellitePairs
              << " unresolvedPairs=" << fullFibResult.unresolvedSatellitePairs
              << " gatewaySkipped=" << fullFibResult.gatewayProjectionSkipped << std::endl;
    std::cout << "卫星流表快照目录: " << (dirName / "satellite_flowtables").string()
              << std::endl;
    std::cout << "卫星流表索引文件: " << (dirName / "satellite_flowtable_index.txt").string()
              << std::endl;
    std::cout << "边界空表解释文件: "
              << (dirName / "boundary_empty_satellite_explanation.txt").string()
              << std::endl;
    std::cout << "卫星流表导出统计: totalSatellites="
              << satelliteFlowtableStats.totalSatellites
              << " nonEmpty=" << satelliteFlowtableStats.nonEmptyFlowtableSatellites
              << " empty=" << satelliteFlowtableStats.emptyFlowtableSatellites
              << " onAnyBusinessPath=" << satelliteFlowtableStats.satellitesOnAnyBusinessPath
              << " onPathButEmpty="
              << satelliteFlowtableStats.satellitesOnBusinessPathButEmpty
              << " noDevice=" << satelliteFlowtableStats.noFlowtableDeviceSatellites
              << " dumpFailed=" << satelliteFlowtableStats.dumpFailedSatellites << std::endl;
    std::cout << "初始流表下发完成，准备开始业务阶段。" << std::endl;

    const bool validationFastExitActive =
        enableOspfPathValidation && ospfValidationFastExit;
    const double fastExtraRunSeconds = std::max(0.0, ospfValidationExtraRunSeconds);
    const double businessPhaseStopSeconds = validationFastExitActive
                                                ? (businessStartOffsetSeconds + fastExtraRunSeconds)
                                                : (businessStartOffsetSeconds + simulate_end + 20.0);
    if (validationFastExitActive)
    {
        std::cout << "OSPF validation fast-exit enabled, business phase stops at "
                  << businessPhaseStopSeconds << " seconds." << std::endl;
    }
    Simulator::Stop(Seconds(businessPhaseStopSeconds));
    Simulator::Run();

    if (enableOspfPathValidation && g_ospfValidationRuntime)
    {
        WriteActualForwardTraceCsv(actualForwardTraceFile, g_ospfValidationRuntime->records);
        dynamicPathValidationSummary = CompareActualForwardTraceWithOspfPaths(
            actualVsOspfReportFile,
            ospfBusinessPaths,
            businessesExt,
            *g_ospfValidationRuntime);
    }
    satelliteNetDevice::SetForwardTraceCallback(nullptr);
    groundNetDevice::SetForwardTraceCallback(nullptr);

    std::cout << "仿真结束" << std::endl;
    uint64_t totalReceived = 0;
    for (uint32_t i = 0; i < serverApps.GetN(); i++)
    {
        if (DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived() != 0)
        {
            // std::cout << "Server " << i
            //           << " received: " << DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived()
            //           << std::endl;
        }
        // 求和
        totalReceived += DynamicCast<MyUdpServer>(serverApps.Get(i))->GetReceived();
    }
    // 求和droppacketcount值
    uint64_t totalDrop = 0;
    for (uint32_t i = 0; i < noccMgr.m_droppacketcount.size(); i++)
    {
        totalDrop += noccMgr.m_droppacketcount[i];
    }
    // totalReceived += totalDrop;
    // 打印clientapps的发送
    uint64_t totalSent = 0;
    // auto clientApps = bm.GetClientApps();
    for (uint32_t i = 0; i < clientApps.GetN(); i++)
    {
        if (DynamicCast<MyUdpClient>(clientApps.Get(i)))
        {
            // std::cout << "Client " << i
            //           << " flowId: " << DynamicCast<MyUdpClient>(clientApps.Get(i))->GetFlowId()
            //           << " sent: " << DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent()
            //           << std::endl;
        }
        totalSent += DynamicCast<MyUdpClient>(clientApps.Get(i))->GetSent();
    }
    std::cout << "totalSent: " << totalSent << std::endl;
    std::cout << "totalReceived: " << totalReceived << std::endl;
    std::cout << "totalDrop: " << totalDrop << std::endl;
    std::cout << "OSPF 路径验证结果:" << std::endl;
    if (enableOspfPathValidation)
    {
        std::cout << "  staticFlowTableValidation: "
                  << (staticFlowValidationSummary.allPassed ? "PASS" : "FAIL") << std::endl;
        std::cout << "  actualForwardPathValidation: "
                  << (dynamicPathValidationSummary.allPassed ? "PASS" : "FAIL") << std::endl;
        std::cout << "  expectedPathFile: " << ospfExpectedPathFile.string() << std::endl;
        std::cout << "  flowtableReport: " << flowtableVsOspfReportFile.string() << std::endl;
        std::cout << "  actualTraceFile: " << actualForwardTraceFile.string() << std::endl;
        std::cout << "  actualCompareReport: " << actualVsOspfReportFile.string() << std::endl;
    }
    else
    {
        std::cout << "  staticFlowTableValidation: DISABLED" << std::endl;
        std::cout << "  actualForwardPathValidation: DISABLED" << std::endl;
    }

    if (validationFastExitActive)
    {
        std::cout << "validation_fast_exit=true, skip capacity/complexity/elasticity evaluation."
                  << std::endl;
    }
    else
    {
        // 1.1.1 网络容量维度：
        // 从 client/server 中提取每条流的发送/接收统计，再计算单域有效服务容量。
        auto flowSamples = NetworkCapacityHelper::CollectFlows(clientApps, serverApps, businessesExt);
        auto effectiveCapacityResult = NetworkCapacityEvaluator::EvaluateSingleDomain(
            flowSamples, std::max(1.0, simulate_end), 0.01);
        std::sort(effectiveCapacityResult.flowResults.begin(),
                  effectiveCapacityResult.flowResults.end(),
                  [](const EffectiveServiceFlowResult& lhs, const EffectiveServiceFlowResult& rhs) {
                      return lhs.flowId < rhs.flowId;
                  });

        // 同样属于 1.1.1：基于仿真前挂好的 ISL 时间窗采样，计算星间链路负载均衡能力。
        const auto loadBalanceResult = NetworkCapacityHelper::Load(*islTrace, g_islLoadBalanceThreshold);

        // 1.1.4 网络复杂度维度：
        // 单域网络效费比 = 单域有效服务容量 / 单域网络总容量。
        const auto singleComplexityResult = NetworkComplexityHelper::Single(
            effectiveCapacityResult, DGM, gateway, g_singleFeederBeamCount);

        // 1.1.3.1 网络性能恢复比率：
        // 当前 single_DGM300 还没有单独的“故障后恢复容量”来源，
        // 所以这里先用当前单域有效服务容量做占位测试，结果会是 recoveryRatio=1。
        const auto elasticityResult = NetworkElasticityHelper::Recover(
            effectiveCapacityResult.effectiveServiceCapacityBps,
            effectiveCapacityResult.effectiveServiceCapacityBps,
            g_faultProbability,
            g_recoveryDelaySeconds,
            g_recoveryWindowSeconds,
            g_recoveryBoundaryThreshold);

        // 1.1.3 网络弹性维度中的结构韧性：
        // 直接对当前时刻的单域拓扑图 graph_init 做静态结构评估。
        const auto resilienceResult = NetworkElasticityHelper::Struct(
            graph_init, satellites, g_structAlpha, g_structBeta, g_structGamma);

        // 控制台输出四类评估结果，便于直接查看本次仿真的统计值。
        NetworkCapacityHelper::PrintCap(effectiveCapacityResult);
        NetworkCapacityHelper::PrintLoad(loadBalanceResult);
        NetworkComplexityHelper::PrintSingle(singleComplexityResult);
        NetworkElasticityHelper::PrintRecover(elasticityResult);
        NetworkElasticityHelper::PrintStruct(resilienceResult, g_structTopK);

        // 容量维度、复杂度维度和弹性维度分别写入各自的报告文件，便于后处理脚本读取。
        const std::string reportPath = NetworkCapacityHelper::SinglePath(algoForFile, numBusinesses);
        if (!NetworkCapacityHelper::WriteSingle(
                algoForFile, numBusinesses, effectiveCapacityResult, loadBalanceResult))
        {
            std::cerr << "无法写入单域网络容量统计文件: " << reportPath << std::endl;
        }

        const std::string complexityPath =
            NetworkComplexityHelper::SinglePath(algoForFile, numBusinesses);
        if (!NetworkComplexityHelper::WriteSingle(
                algoForFile, numBusinesses, singleComplexityResult))
        {
            std::cerr << "无法写入单域网络复杂度统计文件: " << complexityPath << std::endl;
        }

        const std::string elasticityPath =
            NetworkElasticityHelper::SinglePath(algoForFile, numBusinesses);
        if (!NetworkElasticityHelper::WriteSingle(algoForFile,
                                                  numBusinesses,
                                                  elasticityResult,
                                                  resilienceResult,
                                                  g_structTopK))
        {
            std::cerr << "无法写入单域网络弹性统计文件: " << elasticityPath << std::endl;
        }
    }

    std::ofstream file("gsl_count.txt");
    // Simulator::Destroy();
    //记录结束时间
    auto end_time = std::chrono::high_resolution_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(end_time - start_time);
    std::cout << "仿真时间: " << duration.count() << "秒" << std::endl;
    return 0;
}

void
UpdateState(NoccManagerHelper* noccMgr,
            AlgorithmInputData inputdata,
            BusinessManagerHelper& bm,
            NodeContainer& allNodes,
            UserManagerHelper& userMgr,
            std::vector<NodeContainer>& allNodes_vector)
{
    if (noccMgr)
    {
        noccMgr->ScheduleUnifiedUpdateAt(Simulator::Now() + noccMgr->GetUnifiedUpdateDelay());
    }

    // 主进程：发送数据到Python服务器并等待响应
    std::cout << "UpdateState: 当前仿真时间: " << Simulator::Now().GetSeconds() << " 秒"
              << std::endl;
    std::cout << "UpdateState: 发送数据到Python服务器" << std::endl;
    
    // 记录交互信息到文件（LBBD 在文件名中替换为 FlowTrace）
    std::string algoForFile = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
    std::string dataDir = "Statistics_874/data-" + std::to_string(numBusinesses);
    std::string interactionFile = dataDir + "/simulation_algorithm_interaction_" + 
                                  std::to_string(orbitNum) + "_" + std::to_string(orbitSat) + 
                                  "_" + algoForFile + "_" + std::to_string(numBusinesses) + ".txt";
    std::ofstream interactionOut(interactionFile, std::ios::app);
    if (interactionOut.is_open()) {
        interactionOut << "\n--- UpdateState 周期开始 ---" << std::endl;
        interactionOut << "时间: " << Simulator::Now().GetSeconds() << "秒" << std::endl;
        interactionOut << "准备发送数据到算法服务器" << std::endl;
    }
    // 建立整个网络的图
    Graph graph_all = GenerateGraphDGM(allNodes_vector[0],
                                    allNodes_vector[1],
                                    allNodes_vector[2],
                                    allNodes_vector[3],
                                    orbitNum,
                                    orbitSat,
                                    phaseFactor,
                                    interOrbitLinkCount);
    inputdata.Graph = ConvertGraphToMap(graph_all);

    // 使用LBBD算法
    std::cout << "UpdateState: 使用算法"<<algo_type<<",发送数据到Python服务器" << std::endl;

    // 获取当前时间（秒）
    int currentTime = static_cast<int>(Simulator::Now().GetSeconds());

    // 获取所有业务信息
    const auto& allBusinessesExt = noccMgr->GetAllBusinessesExt();
    std::vector<BusinessExt> businessesExt;
    for (const auto& [id, business] : allBusinessesExt)
    {
        businessesExt.push_back(business);
    }

    // 记录算法输入信息
    if (interactionOut.is_open()) {
        interactionOut << "算法类型: " << algo_type << std::endl;
        interactionOut << "当前时间: " << currentTime << "秒" << std::endl;
        interactionOut << "业务数量: " << businessesExt.size() << std::endl;
        interactionOut << "图节点数量: " << inputdata.Graph.size() << std::endl;
        
        // 记录详细的业务信息
        interactionOut << "当前周期业务详细信息:" << std::endl;
        for (const auto& business : businessesExt) {
            interactionOut << "  业务ID: " << business.BusinessID 
                          << ", 源节点: " << business.SourceUserID 
                          << ", 目标节点: " << business.DestinationUserID 
                          << ", 类型: " << business.Type 
                          << ", 主要类型: " << business.MajorType 
                          << ", 子类型: " << business.Subtype 
                          << ", QoS级别: " << business.QoSLevel 
                          << ", 带宽需求: " << business.RequiredBandwidth 
                          << ", 权重: " << business.Weight 
                          << ", 上行比例: " << business.UplinkRatio 
                          << ", 下行比例: " << business.DownlinkRatio 
                          << ", 配对ID: " << business.PairID << std::endl;
        }
        
        // 记录图结构信息（仅记录节点数量，不输出详细连接）
        interactionOut << "当前周期图结构信息: 节点数量=" << inputdata.Graph.size() << std::endl;
        
        interactionOut << "发送数据到Python服务器..." << std::endl;
    }

    // 转换为LBBD格式
    AlgorithmInputDataLBBD lbbdInputData =
        ConvertToLBBDInputData(inputdata.Graph, businessesExt, currentTime, algo_type_internal, orbitNum, orbitSat);

    noccMgr->SendToPythonLBBD(lbbdInputData);

    // if (algo_type == "LBBD")
    // {
    //     // 使用LBBD算法
    //     std::cout << "UpdateState: 使用算法，发送数据到Python服务器" << std::endl;

    //     // 获取当前时间（秒）
    //     int currentTime = static_cast<int>(Simulator::Now().GetSeconds());

    //     // 获取所有业务信息
    //     const auto& allBusinessesExt = noccMgr->GetAllBusinessesExt();
    //     std::vector<BusinessExt> businessesExt;
    //     for (const auto& [id, business] : allBusinessesExt)
    //     {
    //         businessesExt.push_back(business);
    //     }

    //     // 转换为LBBD格式
    //     AlgorithmInputDataLBBD lbbdInputData =
    //         ConvertToLBBDInputData(inputdata.Graph, businessesExt, currentTime, algo_type);

    //     noccMgr->SendToPythonLBBD(lbbdInputData);
    // }
    // else
    // {
    //     // 使用WL算法（默认）
    //     std::cout << "UpdateState: 使用WL算法，发送数据到Python服务器" << std::endl;
    //     noccMgr->SendToPython(inputdata);
    // }

    // 阻塞等待Python服务器返回数据
    std::cout << "UpdateState: 开始等待Python服务器响应..." << std::endl;
    if (interactionOut.is_open()) {
        interactionOut << "等待算法响应..." << std::endl;
    }
    noccMgr->WaitForDataReceived();
    std::cout << "UpdateState: Python服务器响应完成，继续执行" << std::endl;
    if (interactionOut.is_open()) {
        interactionOut << "算法响应完成，开始更新流表" << std::endl;
    }

    // 将0号卫星的流表输出到文件（每个周期一次）
    try
    {
        // 确保输出目录存在
        std::filesystem::create_directories("Statistics_874/output");
        std::string algoForFile2 = (algo_type == "LBBD") ? std::string("FlowTrace") : algo_type;
        std::string flowtablePath = "Statistics_874/output/sat0_flowtable_" + algoForFile2 + "_" + std::to_string(numBusinesses) + ".txt";

        // 获取0号卫星节点并查找其satelliteNetDevice
        if (allNodes_vector.size() > 0 && allNodes_vector[0].GetN() > 0)
        {
            Ptr<Node> sat0 = allNodes_vector[0].Get(0);
            Ptr<NetDevice> satDev;
            for (uint32_t d = 0; d < sat0->GetNDevices(); ++d)
            {
                Ptr<NetDevice> dev = sat0->GetDevice(d);
                if (DynamicCast<satelliteNetDevice>(dev))
                {
                    satDev = dev;
                    break;
                }
            }

            if (satDev)
            {
                // 第一次运行清空文件，之后追加
                std::ios_base::openmode mode = firstFlowTableWrite ? std::ios::trunc : std::ios::app;
                std::ofstream ofs(flowtablePath, mode);
                if (ofs.is_open())
                {
                    ofs << "=== 时间 " << Simulator::Now().GetSeconds() << "s 的0号卫星流表 ===\n";
                    // 临时重定向cout到文件，复用设备自带的打印函数
                    std::streambuf* oldBuf = std::cout.rdbuf(ofs.rdbuf());
                    DynamicCast<satelliteNetDevice>(satDev)->GetFlowtable();
                    std::cout.rdbuf(oldBuf);
                    ofs << "=== 结束 ===\n";
                    ofs.close();
                    
                    // 标记第一次写入已完成
                    firstFlowTableWrite = false;
                }
            }
        }
    }
    catch (const std::exception&)
    {
        // 静默失败，不影响仿真
    }
    std::cout << "UpdateState: 更新客户端" << std::endl;
    if (interactionOut.is_open()) {
        interactionOut << "调度下一次UpdateState (10秒后)" << std::endl;
        interactionOut << "--- UpdateState 周期结束 ---\n" << std::endl;
        interactionOut.close();
    }
    Simulator::Schedule(Seconds(10.0),
                        &UpdateState,
                        noccMgr,
                        inputdata,
                        bm,
                        allNodes,
                        userMgr,
                        allNodes_vector);
}

void
UpdateStatistics(StatisticsCollector& collector, BusinessManagerHelper& bm)
{
    ApplicationContainer serverApps = bm.GetServerApps();
    ApplicationContainer clientApps = bm.GetClientApps();
    collector.SetServers(serverApps);
    collector.SetClients(clientApps);
    collector.CollectAndOutputStatistics();
    Simulator::Schedule(Seconds(10.0), &UpdateStatistics, collector, bm);
}

void
UpdateStatistics_NoneZero(StatisticsCollector& collector,
                          BusinessManagerHelper& bm,
                          std::vector<uint32_t>& droppacketcount)
{
    // ApplicationContainer serverApps = bm.GetServerApps();
    // ApplicationContainer clientApps = bm.GetClientApps();
    // collector.SetServers(serverApps);
    // collector.SetClients(clientApps);
    collector.CollectAndOutputStatistics_NoneZero();
    Simulator::Schedule(Seconds(10.0), &UpdateStatistics_NoneZero, collector, bm, droppacketcount);
}

void
printtime()
{
    std::cout << "Time " << Simulator::Now().GetSeconds() << std::endl;
    Simulator::Schedule(Seconds(g_printTimeIntervalSeconds), &printtime);
}
