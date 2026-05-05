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
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-app-helper.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-mr-path-installer.h"
#include "ns3/rsvp-module.h"
#include "ns3/rsvp-route-provider.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/satellite-network-module.h"
#include "ns3/simulator-parameter-module.h"
#include "ns3/parameter-config.h"
#include "ns3/mobility-module.h"
#include "ns3/ipv4-static-routing-helper.h"
#include "ns3/my-routing-protocol.h"
#include "ns3/point-to-point-channel.h"
#include "ns3/point-to-point-net-device.h"
#include "ns3/data-rate.h"
#include "ns3/inet-socket-address.h"
#include "ns3/my-udp-client-server-helper.h"
#include "ns3/traffic-control-module.h"

#include <iostream>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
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

#ifndef NS3_ENABLE_OSPF_INTERNAL_ROUTE_PROBE
#define NS3_ENABLE_OSPF_INTERNAL_ROUTE_PROBE 0
#endif

struct MrRsvpRuntimeContext
{
    bool enabled{false};
    bool installAttempted{false};
    bool installSucceeded{false};
    std::string installReason;
    uint32_t srcNodeId{0};
    uint32_t dstNodeId{0};
    uint32_t baseSessionId{1000};
    uint32_t groupId{1};
    uint32_t requestedPathCount{2};
    uint32_t installedPathCount{0};
    std::vector<uint32_t> installedPathIds;
    std::map<uint32_t, uint32_t> childSessionIdByPathId;
    uint16_t dataPort{11001};
    bool enableDataFlow{false};
    bool dataFlowInstalled{false};
    uint64_t mrUniqueRx{0};
    uint64_t mrDuplicateRx{0};
    uint64_t mrTotalRx{0};
};

uint32_t
GetMrChildSessionIdLocal(uint32_t baseSessionId, uint32_t pathId)
{
    return baseSessionId * 100u + pathId;
}

Ipv4Address
GetFirstNonLoopbackAddressLocal(Ptr<Node> node)
{
    Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
    if (!ipv4)
    {
        return Ipv4Address::GetAny();
    }

    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
        {
            const Ipv4Address addr = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
            if (addr != Ipv4Address::GetAny() && addr != Ipv4Address::GetLoopback())
            {
                return addr;
            }
        }
    }
    return Ipv4Address::GetAny();
}

uint32_t
FindOutgoingInterfaceForNextHopLocal(Ptr<Node> node, Ipv4Address nextHop)
{
    Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
    if (!ipv4 || nextHop == Ipv4Address::GetAny())
    {
        return RsvpApp::RSVP_INVALID_INTERFACE;
    }

    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
        {
            Ipv4InterfaceAddress ifAddr = ipv4->GetAddress(ifIndex, addrIndex);
            Ipv4Address local = ifAddr.GetLocal();
            Ipv4Mask mask = ifAddr.GetMask();
            if (local.CombineMask(mask) == nextHop.CombineMask(mask))
            {
                return ifIndex;
            }
        }
    }

    return RsvpApp::RSVP_INVALID_INTERFACE;
}

uint32_t
CountQosReservationsForSession(Ptr<RsvpQosState> qosState, uint32_t sessionId)
{
    if (!qosState)
    {
        return 0;
    }

    uint32_t count = 0;
    for (uint32_t ifIndex : qosState->GetInterfacesWithReservations())
    {
        const std::vector<uint32_t> sessions = qosState->GetReservedSessions(ifIndex);
        if (std::find(sessions.begin(), sessions.end(), sessionId) != sessions.end())
        {
            ++count;
        }
    }
    return count;
}

NetDeviceContainer
CollectAllIpv4NetDevices(const NodeContainer& nodes)
{
    NetDeviceContainer devices;
    std::set<Ptr<NetDevice>> seen;

    for (uint32_t nodeIndex = 0; nodeIndex < nodes.GetN(); ++nodeIndex)
    {
        Ptr<Node> node = nodes.Get(nodeIndex);
        Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
            Ptr<NetDevice> device = ipv4->GetNetDevice(ifIndex);
            if (device && seen.insert(device).second)
            {
                devices.Add(device);
            }
        }
    }

    return devices;
}

NetDeviceContainer
CollectParticipatingIpv4NetDevices(const NodeContainer& nodes,
                                   const std::vector<std::vector<uint32_t>>& participatingIfs)
{
    NetDeviceContainer devices;
    std::set<Ptr<NetDevice>> seen;

    for (uint32_t nodeIndex = 0; nodeIndex < nodes.GetN() && nodeIndex < participatingIfs.size(); ++nodeIndex)
    {
        Ptr<Node> node = nodes.Get(nodeIndex);
        Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex : participatingIfs[nodeIndex])
        {
            if (ifIndex == 0 || ifIndex >= ipv4->GetNInterfaces())
            {
                continue;
            }

            Ptr<NetDevice> device = ipv4->GetNetDevice(ifIndex);
            if (device && seen.insert(device).second)
            {
                devices.Add(device);
            }
        }
    }

    return devices;
}

uint32_t
InstallRsvpSessionQueueDiscs(NetDeviceContainer& devices,
                             Ptr<RsvpQosState> qosState,
                             const std::string& labelPrefix)
{
    uint32_t installed = 0;

    for (uint32_t i = 0; i < devices.GetN(); ++i)
    {
        Ptr<NetDevice> device = devices.Get(i);
        Ptr<Node> node = device ? device->GetNode() : nullptr;
        Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
        if (!device || !node || !ipv4)
        {
            continue;
        }

        const int32_t signedIfIndex = ipv4->GetInterfaceForDevice(device);
        if (signedIfIndex < 0)
        {
            continue;
        }
        const uint32_t ifIndex = static_cast<uint32_t>(signedIfIndex);

        TrafficControlHelper tch;
        tch.Uninstall(device);
        tch.SetRootQueueDisc("ns3::RsvpSessionQueueDisc",
                             "InterfaceIndex", UintegerValue(ifIndex),
                             "BurstTime", TimeValue(MilliSeconds(20)),
                             "PerSessionMaxSize", QueueSizeValue(QueueSize("1000p")),
                             "BestEffortMaxSize", QueueSizeValue(QueueSize("10000p")),
                             "EnableBorrowing", BooleanValue(true));

        QueueDiscContainer qdiscs = tch.Install(device);
        Ptr<RsvpSessionQueueDisc> qdisc = DynamicCast<RsvpSessionQueueDisc>(qdiscs.Get(0));
        if (qdisc)
        {
            qdisc->SetQosState(qosState);
            ++installed;
        }
    }

    (void)labelPrefix;
    return installed;
}

void
ConfigureRsvpInterfaceCapacities(Ptr<RsvpApp> app, Ptr<Node> node, uint32_t capacityKbps)
{
    if (!app)
    {
        return;
    }
    app->SetTotalCapacity(capacityKbps);

    Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
    if (!ipv4)
    {
        return;
    }
    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        app->SetInterfaceCapacity(ifIndex, capacityKbps);
    }
}

void
WriteMrRsvpSummary(const std::filesystem::path& summaryPath,
                   const MrRsvpRuntimeContext& context,
                   const std::map<uint32_t, std::vector<uint32_t>>& pathNodesById,
                   Ptr<RsvpQosState> qosState,
                   Ptr<RsvpMrUdpReceiver> mrReceiver)
{
    std::ofstream out(summaryPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入 MR-RSVP summary: " << summaryPath << std::endl;
        return;
    }

    out << "enableMrRsvp=" << context.enabled << std::endl;
    out << "installAttempted=" << context.installAttempted << std::endl;
    out << "installSucceeded=" << context.installSucceeded << std::endl;
    out << "installReason=" << context.installReason << std::endl;
    out << "srcNodeId=" << context.srcNodeId << std::endl;
    out << "dstNodeId=" << context.dstNodeId << std::endl;
    out << "baseSessionId=" << context.baseSessionId << std::endl;
    out << "mrGroupId=" << context.groupId << std::endl;
    out << "requestedPathCount=" << context.requestedPathCount << std::endl;
    out << "installedPathCount=" << context.installedPathCount << std::endl;
    out << "mrRsvpEnableDataFlow=" << context.enableDataFlow << std::endl;
    out << "mrRsvpDataFlowInstalled=" << context.dataFlowInstalled << std::endl;
    for (uint32_t pathId : context.installedPathIds)
    {
        out << "installedPathId=" << pathId;
        auto childIt = context.childSessionIdByPathId.find(pathId);
        if (childIt != context.childSessionIdByPathId.end())
        {
            out << " childSessionId=" << childIt->second;
        }
        auto pathIt = pathNodesById.find(pathId);
        if (pathIt != pathNodesById.end())
        {
            out << " hopCount=" << (pathIt->second.empty() ? 0 : pathIt->second.size() - 1)
                << " nodes=";
            for (size_t i = 0; i < pathIt->second.size(); ++i)
            {
                if (i > 0)
                {
                    out << "->";
                }
                out << pathIt->second[i];
            }
        }
        out << std::endl;
    }

    if (mrReceiver)
    {
        out << "mrReceiverTotalRx=" << mrReceiver->GetTotalRx() << std::endl;
        out << "mrReceiverUniqueRx=" << mrReceiver->GetUniqueRx() << std::endl;
        out << "mrReceiverDuplicateRx=" << mrReceiver->GetDuplicateRx() << std::endl;
    }

    if (qosState)
    {
        for (const auto& [pathId, childSessionId] : context.childSessionIdByPathId)
        {
            out << "qos childPathId=" << pathId
                << " childSessionId=" << childSessionId
                << " reservationCount=" << CountQosReservationsForSession(qosState, childSessionId)
                << std::endl;
        }
    }
}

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

struct OspfDynamicMetricParams
{
    double delayWeight{0.5};
    double bandwidthWeight{0.5};

    uint32_t minMetric{1};
    uint32_t maxMetric{1000};
    uint32_t nonSatMetric{1000};

    double defaultCapacityBps{1e9};
    double minDelayMs{0.0};
    double maxDelayMs{50.0};
    double metricChangeHysteresisRatio{0.10};
    uint32_t metricChangeHysteresisAbsolute{2};
    double bandwidthSensitivityScale{1.0};

    bool dumpMetricDetails{true};
};

struct DirectedIslKey
{
    uint32_t src{0};
    uint32_t dst{0};

    bool operator==(const DirectedIslKey& other) const
    {
        return src == other.src && dst == other.dst;
    }

    bool operator!=(const DirectedIslKey& other) const
    {
        return !(*this == other);
    }
};

struct DirectedIslKeyHash
{
    std::size_t operator()(const DirectedIslKey& key) const
    {
        return (static_cast<std::size_t>(key.src) << 32) ^ static_cast<std::size_t>(key.dst);
    }
};

struct DirectedIslRuntimeState
{
    Ptr<NetDevice> localDev;
    Ptr<NetDevice> remoteDev;

    double capacityBps{0.0};
    double delayMs{0.0};

    uint64_t txBytesInWindow{0};
    double lastUsedBps{0.0};
    double lastRemainingBps{0.0};
    uint32_t lastMetricPreview{0};
    uint32_t initialMetric{0};
    uint32_t currentMetric{0};
    uint32_t previousMetric{0};
    uint32_t stableMetric{0};
    uint32_t previousStableMetric{0};
};

using DirectedIslStateMap =
    std::unordered_map<DirectedIslKey, DirectedIslRuntimeState, DirectedIslKeyHash>;

using EffectiveDirectedIslSet = std::unordered_set<DirectedIslKey, DirectedIslKeyHash>;

static DirectedIslStateMap g_directedIslStates;
static std::size_t g_expectedDirectedGraphEdges = 0;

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

struct LiveOspfMetricUpdateProbeResult
{
    double probeStartTimeSeconds{0.0};
    double settleSeconds{0.0};

    uint64_t neighborCountBefore{0};
    uint64_t fullNeighborCountBefore{0};
    uint64_t neighborCountAfter{0};
    uint64_t fullNeighborCountAfter{0};

    uint32_t rawMetricChangedEdgeCount{0};
    uint32_t stableMetricChangedEdgeCount{0};
    uint32_t injectedMetricChangedEdgeCount{0};
    uint32_t acceptedByHysteresisCount{0};
    uint32_t suppressedByHysteresisCount{0};

    double maxUsedMbps{0.0};
    uint32_t maxStableMetric{0};

    bool metricUpdateCalled{false};

    uint32_t interfaceMetricHashChangedCount{0};
    uint32_t routerLsaMetricHashChangedCount{0};
    uint32_t lsdbMetricHashChangedCount{0};
    uint32_t l1SpfMetricHashChangedCount{0};
    uint32_t routingHashChangedCount{0};
    uint32_t exportedRouteHashChangedCount{0};

    uint32_t beforeRouterCount{0};
    uint32_t afterRouterCount{0};
    uint32_t changedRouterCount{0};
    std::vector<uint32_t> changedRouterIds;
};

struct LiveOspfMetricEdgeChangeSample
{
    uint32_t src{0};
    uint32_t dst{0};
    double usedMbps{0.0};
    double remainingMbps{0.0};
    uint32_t initialMetric{0};
    uint32_t rawMetric{0};
    uint32_t stableMetric{0};
    uint32_t previousStableMetric{0};
    uint32_t injectedMetric{0};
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

std::unordered_map<uint32_t, uint64_t>
CaptureExportedRouteHashes(const NodeContainer& satellites)
{
    std::unordered_map<uint32_t, uint64_t> hashes;
    hashes.reserve(satellites.GetN());
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        hashes[sat->GetId()] = HashRouteEntries(app->ExportRoutes());
    }
    return hashes;
}

uint32_t
CountChangedHashes(const std::unordered_map<uint32_t, uint64_t>& before,
                   const std::unordered_map<uint32_t, uint64_t>& after)
{
    uint32_t changed = 0;
    for (const auto& [id, beforeHash] : before)
    {
        auto it = after.find(id);
        if (it == after.end())
        {
            continue;
        }
        if (it->second != beforeHash)
        {
            ++changed;
        }
    }
    return changed;
}

std::vector<LiveOspfMetricEdgeChangeSample>
CollectDirectedIslMetricSamples(const OspfApp::MetricsAdjList& injectedMetrics,
                               uint32_t maxSamples)
{
    std::vector<LiveOspfMetricEdgeChangeSample> samples;
    samples.reserve(std::min<uint32_t>(maxSamples, static_cast<uint32_t>(g_directedIslStates.size())));

    for (const auto& [key, state] : g_directedIslStates)
    {
        LiveOspfMetricEdgeChangeSample sample;
        sample.src = key.src;
        sample.dst = key.dst;
        sample.usedMbps = state.lastUsedBps / 1e6;
        sample.remainingMbps = state.lastRemainingBps / 1e6;
        sample.initialMetric = state.initialMetric;
        sample.rawMetric = state.currentMetric;
        sample.stableMetric = state.stableMetric;
        sample.previousStableMetric = state.previousStableMetric;
        sample.injectedMetric = 0;

        if (sample.src < injectedMetrics.size())
        {
            const auto& row = injectedMetrics[sample.src];
            for (const auto& [nbr, metric] : row)
            {
                if (nbr == sample.dst)
                {
                    sample.injectedMetric = metric;
                    break;
                }
            }
        }

        if (sample.rawMetric != sample.initialMetric ||
            sample.stableMetric != sample.initialMetric ||
            (sample.injectedMetric != 0 && sample.injectedMetric != sample.initialMetric))
        {
            samples.push_back(sample);
        }
    }

    std::sort(samples.begin(), samples.end(), [](const auto& a, const auto& b) {
        if (a.src != b.src)
        {
            return a.src < b.src;
        }
        return a.dst < b.dst;
    });

    if (samples.size() > maxSamples)
    {
        samples.resize(maxSamples);
    }

    return samples;
}

#if NS3_ENABLE_OSPF_INTERNAL_ROUTE_PROBE
struct OspfRouteProbeResult
{
    uint32_t beforeRouterCount{0};
    uint32_t afterRouterCount{0};
    uint32_t changedRouterCount{0};
    uint32_t missingAfterCount{0};
    std::vector<uint32_t> changedRouterIds;
};

OspfRouteProbeResult
CompareRouteSignatures(const std::unordered_map<uint32_t, uint64_t>& before,
                       const std::unordered_map<uint32_t, uint64_t>& after)
{
    OspfRouteProbeResult result;
    result.beforeRouterCount = before.size();
    result.afterRouterCount = after.size();

    for (const auto& [satId, beforeHash] : before)
    {
        auto afterIt = after.find(satId);
        if (afterIt == after.end())
        {
            ++result.missingAfterCount;
            continue;
        }
        if (afterIt->second != beforeHash)
        {
            ++result.changedRouterCount;
            if (result.changedRouterIds.size() < 30)
            {
                result.changedRouterIds.push_back(satId);
            }
        }
    }

    std::sort(result.changedRouterIds.begin(), result.changedRouterIds.end());
    return result;
}

using OspfDebugSnapshotMap = std::unordered_map<uint32_t, OspfApp::OspfDebugSnapshot>;

struct OspfDebugSnapshotComparison
{
    uint32_t beforeRouterCount{0};
    uint32_t afterRouterCount{0};
    uint32_t missingAfterCount{0};
    uint32_t localMetricHashChangedCount{0};
    uint32_t localLsaHashChangedCount{0};
    uint32_t lsdbHashChangedCount{0};
    uint32_t l1SpfHashChangedCount{0};
    uint32_t l1DistanceHashChangedCount{0};
    uint32_t l1NextHopOnlyHashChangedCount{0};
    uint32_t l1DistanceMetricHashChangedCount{0};
    uint32_t l1DistanceMetricSumChangedCount{0};
    uint32_t l2SpfHashChangedCount{0};
    uint32_t routingHashChangedCount{0};
    uint32_t routingMetricSumChangedCount{0};
    uint32_t routerLsaType1LinkHashChangedCount{0};
    uint32_t routerLsaType1MetricHashChangedCount{0};
    uint32_t spfCandidateEdgeHashChangedCount{0};
    uint32_t spfCandidateEdgeMetricHashChangedCount{0};
    uint32_t spfCandidateEdgeMetricSumChangedCount{0};
    uint32_t routerLsaType1ResolvableLinkCountChangedCount{0};
    uint64_t beforeNeighborCount{0};
    uint64_t beforeFullNeighborCount{0};
    uint64_t afterNeighborCount{0};
    uint64_t afterFullNeighborCount{0};
    uint32_t routerLinksFromLiveNeighborsCountChangedCount{0};
    uint32_t routerLinksFromSnapshotCountChangedCount{0};
    uint64_t interfacesUsingSnapshotFallbackCount{0};
    uint64_t usedSnapshotRouterLinksCount{0};
    uint64_t usedLiveRouterLinksCount{0};
    uint64_t totalL1SpfConsideredLinks{0};
    uint64_t totalL1SpfUsedLinks{0};
    uint64_t totalL1SpfSkippedNonType1{0};
    uint64_t totalL1SpfSkippedUnresolvedLinkId{0};
    uint64_t totalL1SpfSkippedAreaMismatch{0};
    uint64_t totalL1SpfSkippedOther{0};
    uint64_t beforeL1DistanceMetricSumTotal{0};
    uint64_t afterL1DistanceMetricSumTotal{0};
    uint64_t beforeSpfCandidateEdgeMetricSumTotal{0};
    uint64_t afterSpfCandidateEdgeMetricSumTotal{0};
    uint32_t updateRoutingCallCountIncreasedCount{0};
    uint32_t updateL1SpfCallCountIncreasedCount{0};
    uint32_t updateL2SpfCallCountIncreasedCount{0};
    uint32_t exportedRouteHashChangedCount{0};
    std::vector<uint32_t> changedRouterIds;
};

void
CaptureOspfDebugSnapshots(const NodeContainer& satellites, OspfDebugSnapshotMap* out)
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
        if (!sat || !app)
        {
            continue;
        }
        (*out)[sat->GetId()] = app->GetDebugSnapshot();
    }
}

OspfDebugSnapshotComparison
CompareOspfDebugSnapshots(const OspfDebugSnapshotMap& before,
                          const OspfDebugSnapshotMap& after)
{
    OspfDebugSnapshotComparison result;
    result.beforeRouterCount = before.size();
    result.afterRouterCount = after.size();
    for (const auto& [nodeId, snapshot] : before)
    {
        (void)nodeId;
        result.beforeNeighborCount += snapshot.neighborCount;
        result.beforeFullNeighborCount += snapshot.fullNeighborCount;
    }
    for (const auto& [nodeId, snapshot] : after)
    {
        (void)nodeId;
        result.afterNeighborCount += snapshot.neighborCount;
        result.afterFullNeighborCount += snapshot.fullNeighborCount;
        result.interfacesUsingSnapshotFallbackCount +=
            snapshot.interfacesUsingSnapshotFallbackCount;
        result.usedSnapshotRouterLinksCount += snapshot.usedSnapshotRouterLinksCount;
        result.usedLiveRouterLinksCount += snapshot.usedLiveRouterLinksCount;
    }

    for (const auto& [nodeId, beforeSnapshot] : before)
    {
        auto afterIt = after.find(nodeId);
        if (afterIt == after.end())
        {
            ++result.missingAfterCount;
            continue;
        }

        const auto& afterSnapshot = afterIt->second;
        bool anyChanged = false;
        if (beforeSnapshot.localMetricHash != afterSnapshot.localMetricHash)
        {
            ++result.localMetricHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.localLsaHash != afterSnapshot.localLsaHash)
        {
            ++result.localLsaHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.lsdbHash != afterSnapshot.lsdbHash)
        {
            ++result.lsdbHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.l1SpfHash != afterSnapshot.l1SpfHash)
        {
            ++result.l1SpfHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.l1DistanceHash != afterSnapshot.l1DistanceHash)
        {
            ++result.l1DistanceHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.l1NextHopOnlyHash != afterSnapshot.l1NextHopOnlyHash)
        {
            ++result.l1NextHopOnlyHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.l1DistanceMetricHash != afterSnapshot.l1DistanceMetricHash)
        {
            ++result.l1DistanceMetricHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.l1DistanceMetricSum != afterSnapshot.l1DistanceMetricSum)
        {
            ++result.l1DistanceMetricSumChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.l2SpfHash != afterSnapshot.l2SpfHash)
        {
            ++result.l2SpfHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.routingHash != afterSnapshot.routingHash)
        {
            ++result.routingHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.routingMetricSum != afterSnapshot.routingMetricSum)
        {
            ++result.routingMetricSumChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.routerLsaType1LinkHash != afterSnapshot.routerLsaType1LinkHash)
        {
            ++result.routerLsaType1LinkHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.routerLsaType1MetricHash != afterSnapshot.routerLsaType1MetricHash)
        {
            ++result.routerLsaType1MetricHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.spfCandidateEdgeHash != afterSnapshot.spfCandidateEdgeHash)
        {
            ++result.spfCandidateEdgeHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.spfCandidateEdgeMetricHash != afterSnapshot.spfCandidateEdgeMetricHash)
        {
            ++result.spfCandidateEdgeMetricHashChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.spfCandidateEdgeMetricSum != afterSnapshot.spfCandidateEdgeMetricSum)
        {
            ++result.spfCandidateEdgeMetricSumChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.routerLsaType1ResolvableLinkCount !=
            afterSnapshot.routerLsaType1ResolvableLinkCount)
        {
            ++result.routerLsaType1ResolvableLinkCountChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.routerLinksFromLiveNeighborsCount !=
            afterSnapshot.routerLinksFromLiveNeighborsCount)
        {
            ++result.routerLinksFromLiveNeighborsCountChangedCount;
            anyChanged = true;
        }
        if (beforeSnapshot.routerLinksFromSnapshotCount !=
            afterSnapshot.routerLinksFromSnapshotCount)
        {
            ++result.routerLinksFromSnapshotCountChangedCount;
            anyChanged = true;
        }
        result.totalL1SpfConsideredLinks += afterSnapshot.lastL1SpfConsideredLinks;
        result.totalL1SpfUsedLinks += afterSnapshot.lastL1SpfUsedLinks;
        result.totalL1SpfSkippedNonType1 += afterSnapshot.lastL1SpfSkippedNonType1;
        result.totalL1SpfSkippedUnresolvedLinkId +=
            afterSnapshot.lastL1SpfSkippedUnresolvedLinkId;
        result.totalL1SpfSkippedAreaMismatch += afterSnapshot.lastL1SpfSkippedAreaMismatch;
        result.totalL1SpfSkippedOther += afterSnapshot.lastL1SpfSkippedOther;
        result.beforeL1DistanceMetricSumTotal += beforeSnapshot.l1DistanceMetricSum;
        result.afterL1DistanceMetricSumTotal += afterSnapshot.l1DistanceMetricSum;
        result.beforeSpfCandidateEdgeMetricSumTotal += beforeSnapshot.spfCandidateEdgeMetricSum;
        result.afterSpfCandidateEdgeMetricSumTotal += afterSnapshot.spfCandidateEdgeMetricSum;
        if (afterSnapshot.updateRoutingCallCount > beforeSnapshot.updateRoutingCallCount)
        {
            ++result.updateRoutingCallCountIncreasedCount;
        }
        if (afterSnapshot.updateL1SpfCallCount > beforeSnapshot.updateL1SpfCallCount)
        {
            ++result.updateL1SpfCallCountIncreasedCount;
        }
        if (afterSnapshot.updateL2SpfCallCount > beforeSnapshot.updateL2SpfCallCount)
        {
            ++result.updateL2SpfCallCountIncreasedCount;
        }
        if (beforeSnapshot.exportedRouteHash != afterSnapshot.exportedRouteHash)
        {
            ++result.exportedRouteHashChangedCount;
            anyChanged = true;
        }
        if (anyChanged && result.changedRouterIds.size() < 30)
        {
            result.changedRouterIds.push_back(nodeId);
        }
    }

    std::sort(result.changedRouterIds.begin(), result.changedRouterIds.end());
    return result;
}
#endif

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

double
GetDeviceDataRateBps(Ptr<NetDevice> dev, double fallbackBps)
{
    if (!dev)
    {
        return fallbackBps;
    }

    DataRateValue rateValue;
    if (dev->GetAttributeFailSafe("DataRate", rateValue))
    {
        return static_cast<double>(rateValue.Get().GetBitRate());
    }

    Ptr<PointToPointNetDevice> p2pDev = DynamicCast<PointToPointNetDevice>(dev);
    if (p2pDev)
    {
        p2pDev->GetAttribute("DataRate", rateValue);
        return static_cast<double>(rateValue.Get().GetBitRate());
    }

    return fallbackBps;
}

double
GetChannelDelayMs(Ptr<Channel> channel, double fallbackMs)
{
    if (!channel)
    {
        return fallbackMs;
    }

    TimeValue delayValue;
    if (channel->GetAttributeFailSafe("Delay", delayValue))
    {
        return delayValue.Get().GetSeconds() * 1000.0;
    }

    Ptr<PointToPointChannel> p2pChannel = DynamicCast<PointToPointChannel>(channel);
    if (p2pChannel)
    {
        return p2pChannel->GetDelay().GetSeconds() * 1000.0;
    }

    return fallbackMs;
}

uint32_t
ComputeDelayResidualBandwidthMetric(double delayMs,
                                    double capacityBps,
                                    double remainingBps,
                                    const OspfDynamicMetricParams& params)
{
    if (capacityBps <= 0.0)
    {
        capacityBps = params.defaultCapacityBps;
    }

    const double remainingRatio =
        capacityBps > 0.0 ? std::clamp(remainingBps / capacityBps, 0.0, 1.0) : 0.0;
    const double bandwidthPenalty =
        std::clamp((1.0 - remainingRatio) * params.bandwidthSensitivityScale, 0.0, 1.0);

    double delayNorm = 0.0;
    if (params.maxDelayMs > params.minDelayMs)
    {
        delayNorm = std::clamp((delayMs - params.minDelayMs) /
                                   (params.maxDelayMs - params.minDelayMs),
                               0.0,
                               1.0);
    }

    const double score = params.delayWeight * delayNorm + params.bandwidthWeight * bandwidthPenalty;
    const uint32_t lower = std::min(params.minMetric, params.maxMetric);
    const uint32_t upper = std::max(params.minMetric, params.maxMetric);
    const double span = static_cast<double>(upper - lower);
    const uint32_t metric =
        lower + static_cast<uint32_t>(std::round(std::clamp(score, 0.0, 1.0) * span));

    return std::clamp(metric, lower, upper);
}

bool
ShouldAcceptMetricChange(uint32_t oldMetric,
                         uint32_t newMetric,
                         const OspfDynamicMetricParams& params)
{
    if (oldMetric == 0)
    {
        return true;
    }

    const uint32_t absDiff =
        oldMetric > newMetric ? oldMetric - newMetric : newMetric - oldMetric;
    const double ratio = static_cast<double>(absDiff) / static_cast<double>(oldMetric);

    return absDiff >= params.metricChangeHysteresisAbsolute ||
           ratio >= params.metricChangeHysteresisRatio;
}

EffectiveDirectedIslSet
BuildEffectiveDirectedIslSet(const NodeContainer& satellites, const Graph& graph)
{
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

    EffectiveDirectedIslSet effectiveEdges;
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        for (const auto& [neighborId, weight] : graph.getNeighbors(static_cast<int>(satId)))
        {
            (void)weight;
            if (neighborId < 0)
            {
                continue;
            }
            const uint32_t neighborSatId = static_cast<uint32_t>(neighborId);
            if (neighborSatId == satId ||
                satelliteNodeIds.find(neighborSatId) == satelliteNodeIds.end())
            {
                continue;
            }

            effectiveEdges.insert(DirectedIslKey{satId, neighborSatId});
        }
    }

    return effectiveEdges;
}

Ptr<NetDevice>
GetNetDeviceFromIpv4Interface(Ptr<Node> node, uint32_t interfaceIndex)
{
    if (!node)
    {
        return nullptr;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4 || interfaceIndex >= ipv4->GetNInterfaces())
    {
        return nullptr;
    }

    return ipv4->GetNetDevice(interfaceIndex);
}

OspfApp::MetricsAdjList
BuildSatelliteMetricsFromDelayAndResidualBandwidth(const NodeContainer& satellites,
                                                   const Graph& graph,
                                                   const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
                                                   const OspfDynamicMetricParams& params,
                                                   const std::filesystem::path& dumpPath)
{
    OspfApp::MetricsAdjList metrics(satellites.GetN());
    const EffectiveDirectedIslSet effectiveDirectedIsls =
        BuildEffectiveDirectedIslSet(satellites, graph);
    uint32_t emittedMetricEdges = 0;

    std::ofstream dump;
    if (params.dumpMetricDetails)
    {
        try
        {
            const auto parent = dumpPath.parent_path();
            if (!parent.empty())
            {
                std::filesystem::create_directories(parent);
            }
            dump.open(dumpPath, std::ios::out | std::ios::trunc);
            if (!dump.is_open())
            {
                std::cerr << "Failed to open OSPF dynamic metric dump file: " << dumpPath << std::endl;
            }
            else
            {
                dump << "[OspfDynamicMetricInitialDump]\n"
                     << "timeSeconds=0\n"
                     << "delayWeight=" << params.delayWeight << "\n"
                     << "bandwidthWeight=" << params.bandwidthWeight << "\n"
                     << "minMetric=" << params.minMetric << "\n"
                     << "maxMetric=" << params.maxMetric << "\n"
                     << "nonSatMetric=" << params.nonSatMetric << "\n"
                     << "expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << "\n"
                     << "----\n";
                dump << std::fixed << std::setprecision(6);
            }
        }
        catch (const std::exception& e)
        {
            std::cerr << "Failed to prepare OSPF dynamic metric dump file " << dumpPath << ": "
                      << e.what() << std::endl;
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
        metrics[satId].push_back(std::make_pair(satId, params.nonSatMetric));
        insertedNeighbors.insert(satId);

        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            DirectedIslKey key{satId, neighborSatId};
            if (effectiveDirectedIsls.find(key) == effectiveDirectedIsls.end() ||
                insertedNeighbors.find(neighborSatId) != insertedNeighbors.end())
            {
                continue;
            }

            Ptr<NetDevice> localDev = GetNetDeviceFromIpv4Interface(sat, ifIndex);
            double capacityBps = GetDeviceDataRateBps(localDev, params.defaultCapacityBps);
            if (capacityBps <= 0.0)
            {
                capacityBps = params.defaultCapacityBps;
            }
            const double delayMs =
                localDev ? GetChannelDelayMs(localDev->GetChannel(), 0.0) : 0.0;
            const double remainingBps = capacityBps;
            const uint32_t metric =
                ComputeDelayResidualBandwidthMetric(delayMs, capacityBps, remainingBps, params);

            metrics[satId].push_back(std::make_pair(neighborSatId, metric));
            insertedNeighbors.insert(neighborSatId);
            ++emittedMetricEdges;

            if (dump.is_open())
            {
                dump << "src=" << satId << " dst=" << neighborSatId
                     << " ifIndex=" << ifIndex
                     << " delayMs=" << delayMs
                     << " capacityMbps=" << capacityBps / 1e6
                     << " remainingMbps=" << remainingBps / 1e6
                     << " metric=" << metric << "\n";
            }
        }
    }

    if (dump.is_open())
    {
        dump << "----\n"
             << "emittedMetricEdges=" << emittedMetricEdges << "\n";
    }
    if (emittedMetricEdges != effectiveDirectedIsls.size())
    {
        std::cerr << "[OspfDynamicMetricInitialDump] warning: emittedMetricEdges="
                  << emittedMetricEdges
                  << " expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << std::endl;
    }

    return metrics;
}

void
OnDirectedIslTx(DirectedIslKey key, Ptr<const Packet> packet)
{
    auto it = g_directedIslStates.find(key);
    if (it == g_directedIslStates.end() || !packet)
    {
        return;
    }

    it->second.txBytesInWindow += packet->GetSize();
}

void
InstallDirectedIslTrafficMonitor(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const OspfDynamicMetricParams& params,
    const std::filesystem::path& indexDumpPath)
{
    g_directedIslStates.clear();
    const EffectiveDirectedIslSet expectedEdges = BuildEffectiveDirectedIslSet(satellites, graph);
    g_expectedDirectedGraphEdges = expectedEdges.size();

    uint32_t selfLoopSkipped = 0;
    uint32_t notInGraphSkipped = 0;
    uint32_t duplicateSkipped = 0;
    uint32_t missingDeviceSkipped = 0;
    uint32_t traceFailed = 0;
    std::vector<std::string> indexLines;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        if (!sat)
        {
            continue;
        }

        const uint32_t satId = sat->GetId();
        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            if (neighborSatId == satId)
            {
                ++selfLoopSkipped;
                continue;
            }

            DirectedIslKey key{satId, neighborSatId};
            if (expectedEdges.find(key) == expectedEdges.end())
            {
                ++notInGraphSkipped;
                continue;
            }
            if (g_directedIslStates.find(key) != g_directedIslStates.end())
            {
                ++duplicateSkipped;
                continue;
            }

            Ptr<NetDevice> localDev = GetNetDeviceFromIpv4Interface(sat, ifIndex);
            if (!localDev)
            {
                ++missingDeviceSkipped;
                continue;
            }

            DirectedIslRuntimeState state;
            state.localDev = localDev;
            state.capacityBps = GetDeviceDataRateBps(localDev, params.defaultCapacityBps);
            if (state.capacityBps <= 0.0)
            {
                state.capacityBps = params.defaultCapacityBps;
            }
            Ptr<Channel> channel = localDev->GetChannel();
            state.delayMs = channel ? GetChannelDelayMs(channel, 0.0) : 0.0;
            state.lastUsedBps = 0.0;
            state.lastRemainingBps = state.capacityBps;
            state.lastMetricPreview = ComputeDelayResidualBandwidthMetric(
                state.delayMs, state.capacityBps, state.capacityBps, params);
            state.initialMetric = state.lastMetricPreview;
            state.currentMetric = state.lastMetricPreview;
            state.previousMetric = state.lastMetricPreview;
            state.stableMetric = state.lastMetricPreview;

            g_directedIslStates.emplace(key, state);

            std::string traceSource = "None";
            bool connected =
                localDev->TraceConnectWithoutContext("PhyTxEnd",
                                                     MakeBoundCallback(&OnDirectedIslTx, key));
            if (connected)
            {
                traceSource = "PhyTxEnd";
            }
            else
            {
                connected =
                    localDev->TraceConnectWithoutContext("MacTx",
                                                         MakeBoundCallback(&OnDirectedIslTx, key));
                if (connected)
                {
                    traceSource = "MacTx";
                }
            }
            if (!connected)
            {
                ++traceFailed;
            }

            std::ostringstream line;
            line << std::fixed << std::setprecision(6)
                 << "src=" << satId << " dst=" << neighborSatId
                 << " ifIndex=" << ifIndex
                 << " delayMs=" << state.delayMs
                 << " capacityMbps=" << state.capacityBps / 1e6
                 << " traceSource=" << traceSource;
            indexLines.push_back(line.str());
        }
    }

    std::cout << "[DirectedIslTrafficMonitor] expectedDirectedGraphEdges="
              << g_expectedDirectedGraphEdges << std::endl;
    std::cout << "[DirectedIslTrafficMonitor] monitoredDirectedIslCount="
              << g_directedIslStates.size() << std::endl;
    std::cout << "[DirectedIslTrafficMonitor] selfLoopSkipped=" << selfLoopSkipped << std::endl;
    std::cout << "[DirectedIslTrafficMonitor] notInGraphSkipped=" << notInGraphSkipped
              << std::endl;
    std::cout << "[DirectedIslTrafficMonitor] duplicateSkipped=" << duplicateSkipped
              << std::endl;
    std::cout << "[DirectedIslTrafficMonitor] missingDeviceSkipped=" << missingDeviceSkipped
              << std::endl;
    std::cout << "[DirectedIslTrafficMonitor] traceFailed=" << traceFailed << std::endl;

    if (g_directedIslStates.size() != g_expectedDirectedGraphEdges)
    {
        std::cerr << "[DirectedIslTrafficMonitor] warning: monitoredDirectedIslCount="
                  << g_directedIslStates.size()
                  << " expectedDirectedGraphEdges=" << g_expectedDirectedGraphEdges << std::endl;
    }

    try
    {
        const auto parent = indexDumpPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }

        std::ofstream out(indexDumpPath, std::ios::out | std::ios::trunc);
        if (!out.is_open())
        {
            std::cerr << "[DirectedIslTrafficMonitor] failed to open index dump file: "
                      << indexDumpPath << std::endl;
            return;
        }

        out << "[DirectedIslTrafficMonitorIndex]\n"
            << "expectedDirectedGraphEdges=" << g_expectedDirectedGraphEdges << "\n"
            << "monitoredDirectedIslCount=" << g_directedIslStates.size() << "\n"
            << "selfLoopSkipped=" << selfLoopSkipped << "\n"
            << "notInGraphSkipped=" << notInGraphSkipped << "\n"
            << "duplicateSkipped=" << duplicateSkipped << "\n"
            << "missingDeviceSkipped=" << missingDeviceSkipped << "\n"
            << "traceFailed=" << traceFailed << "\n"
            << "----\n";
        for (const auto& line : indexLines)
        {
            out << line << "\n";
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[DirectedIslTrafficMonitor] failed to write index dump " << indexDumpPath
                  << ": " << e.what() << std::endl;
    }
}

void
DumpAndResetDirectedIslMetricSamples(const std::filesystem::path& outputPath,
                                     const OspfDynamicMetricParams& params,
                                     double windowSeconds,
                                     bool append)
{
    if (windowSeconds <= 0.0)
    {
        std::cerr << "[DirectedIslTrafficMonitor] invalid windowSeconds=" << windowSeconds
                  << std::endl;
        return;
    }

    try
    {
        const auto parent = outputPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[DirectedIslTrafficMonitor] failed to prepare output directory for "
                  << outputPath << ": " << e.what() << std::endl;
    }

    std::ofstream out(outputPath,
                      std::ios::out | (append ? std::ios::app : std::ios::trunc));
    if (!out.is_open())
    {
        std::cerr << "[DirectedIslTrafficMonitor] failed to open sample output file: "
                  << outputPath << std::endl;
        return;
    }

    out << std::fixed << std::setprecision(6);
    out << "[OspfDynamicMetricWindow]\n"
        << "timeSeconds=" << Simulator::Now().GetSeconds() << "\n"
        << "windowSeconds=" << windowSeconds << "\n"
        << "expectedDirectedGraphEdges=" << g_expectedDirectedGraphEdges << "\n"
        << "monitoredDirectedIslCount=" << g_directedIslStates.size() << "\n"
        << "----\n";

    for (auto& [key, state] : g_directedIslStates)
    {
        double capacityBps = state.capacityBps;
        if (capacityBps <= 0.0)
        {
            capacityBps = params.defaultCapacityBps;
        }
        const double usedBps = static_cast<double>(state.txBytesInWindow) * 8.0 / windowSeconds;
        const double remainingBps = std::max(0.0, capacityBps - usedBps);
        const uint32_t metricPreview =
            ComputeDelayResidualBandwidthMetric(state.delayMs, capacityBps, remainingBps, params);

        out << "src=" << key.src << " dst=" << key.dst
            << " delayMs=" << state.delayMs
            << " capacityMbps=" << capacityBps / 1e6
            << " usedMbps=" << usedBps / 1e6
            << " remainingMbps=" << remainingBps / 1e6
            << " metricPreview=" << metricPreview << "\n";

        state.lastUsedBps = usedBps;
        state.lastRemainingBps = remainingBps;
        state.lastMetricPreview = metricPreview;
        state.txBytesInWindow = 0;
    }

    out << "\n";
}

void
ScheduleDirectedIslMetricSampling(const std::filesystem::path& outputPath,
                                  const OspfDynamicMetricParams& params,
                                  double windowSeconds,
                                  bool append)
{
    DumpAndResetDirectedIslMetricSamples(outputPath, params, windowSeconds, append);
    Simulator::Schedule(Seconds(windowSeconds),
                        &ScheduleDirectedIslMetricSampling,
                        outputPath,
                        params,
                        windowSeconds,
                        true);
}

OspfApp::MetricsAdjList
BuildSatelliteMetricsFromCurrentResidualBandwidthPreview(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const OspfDynamicMetricParams& params,
    const std::filesystem::path& dumpPath)
{
    OspfApp::MetricsAdjList metrics(satellites.GetN());
    const EffectiveDirectedIslSet effectiveDirectedIsls =
        BuildEffectiveDirectedIslSet(satellites, graph);

    uint32_t emittedMetricEdges = 0;
    uint32_t missingRuntimeState = 0;
    uint32_t rawChangedFromInitialCount = 0;
    uint32_t rawChangedFromPreviousCount = 0;
    uint32_t stableChangedFromInitialCount = 0;
    uint32_t acceptedByHysteresisCount = 0;
    uint32_t suppressedByHysteresisCount = 0;
    double maxUsedMbps = 0.0;
    uint32_t minRawMetric = std::numeric_limits<uint32_t>::max();
    uint32_t maxRawMetric = 0;
    uint32_t minStableMetric = std::numeric_limits<uint32_t>::max();
    uint32_t maxStableMetric = 0;

    std::ofstream dump;
    try
    {
        const auto parent = dumpPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }
        dump.open(dumpPath, std::ios::out | std::ios::app);
        if (!dump.is_open())
        {
            std::cerr << "[OspfDynamicMetricPreview] failed to open dump file: " << dumpPath
                      << std::endl;
        }
        else
        {
            dump << std::fixed << std::setprecision(6);
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[OspfDynamicMetricPreview] failed to prepare dump file " << dumpPath
                  << ": " << e.what() << std::endl;
    }

    std::vector<std::string> detailLines;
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
        metrics[satId].push_back(std::make_pair(satId, params.nonSatMetric));
        insertedNeighbors.insert(satId);

        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            DirectedIslKey key{satId, neighborSatId};
            if (effectiveDirectedIsls.find(key) == effectiveDirectedIsls.end() ||
                insertedNeighbors.find(neighborSatId) != insertedNeighbors.end())
            {
                continue;
            }

            auto stateIt = g_directedIslStates.find(key);
            const bool hasRuntimeState = stateIt != g_directedIslStates.end();
            if (!hasRuntimeState)
            {
                ++missingRuntimeState;
            }

            Ptr<NetDevice> localDev = hasRuntimeState ? stateIt->second.localDev
                                                      : GetNetDeviceFromIpv4Interface(sat, ifIndex);
            double capacityBps =
                hasRuntimeState ? stateIt->second.capacityBps
                                : GetDeviceDataRateBps(localDev, params.defaultCapacityBps);
            if (capacityBps <= 0.0)
            {
                capacityBps = params.defaultCapacityBps;
            }

            double delayMs =
                hasRuntimeState
                    ? stateIt->second.delayMs
                    : (localDev ? GetChannelDelayMs(localDev->GetChannel(), 0.0) : 0.0);
            double usedBps = hasRuntimeState ? stateIt->second.lastUsedBps : 0.0;
            double remainingBps =
                hasRuntimeState ? stateIt->second.lastRemainingBps : capacityBps;
            if (remainingBps < 0.0)
            {
                remainingBps = 0.0;
            }

            uint32_t initialMetric = 0;
            uint32_t previousMetric = 0;
            uint32_t oldStableMetric = 0;
            if (hasRuntimeState)
            {
                initialMetric = stateIt->second.initialMetric;
                previousMetric = stateIt->second.currentMetric;
                oldStableMetric = stateIt->second.stableMetric;
            }

            const uint32_t rawMetric =
                ComputeDelayResidualBandwidthMetric(delayMs, capacityBps, remainingBps, params);
            const bool accepted = ShouldAcceptMetricChange(oldStableMetric, rawMetric, params);
            const uint32_t stableMetric = accepted ? rawMetric : oldStableMetric;

            if (hasRuntimeState)
            {
                if (rawMetric != stateIt->second.initialMetric)
                {
                    ++rawChangedFromInitialCount;
                }
                if (rawMetric != stateIt->second.currentMetric)
                {
                    ++rawChangedFromPreviousCount;
                }
                if (stableMetric != stateIt->second.initialMetric)
                {
                    ++stableChangedFromInitialCount;
                }
                if (accepted && rawMetric != oldStableMetric)
                {
                    ++acceptedByHysteresisCount;
                }
                if (!accepted && rawMetric != oldStableMetric)
                {
                    ++suppressedByHysteresisCount;
                }

                stateIt->second.previousMetric = stateIt->second.currentMetric;
                stateIt->second.currentMetric = rawMetric;
                stateIt->second.previousStableMetric = oldStableMetric;
                stateIt->second.stableMetric = stableMetric;
                stateIt->second.lastMetricPreview = rawMetric;
            }

            metrics[satId].push_back(std::make_pair(neighborSatId, stableMetric));
            insertedNeighbors.insert(neighborSatId);
            ++emittedMetricEdges;

            const double usedMbps = usedBps / 1e6;
            maxUsedMbps = std::max(maxUsedMbps, usedMbps);
            minRawMetric = std::min(minRawMetric, rawMetric);
            maxRawMetric = std::max(maxRawMetric, rawMetric);
            minStableMetric = std::min(minStableMetric, stableMetric);
            maxStableMetric = std::max(maxStableMetric, stableMetric);

            std::ostringstream line;
            line << std::fixed << std::setprecision(6)
                 << "src=" << satId << " dst=" << neighborSatId
                 << " ifIndex=" << ifIndex
                 << " delayMs=" << delayMs
                 << " capacityMbps=" << capacityBps / 1e6
                 << " usedMbps=" << usedMbps
                 << " remainingMbps=" << remainingBps / 1e6
                 << " initialMetric=" << initialMetric
                 << " previousMetric=" << previousMetric
                 << " rawMetric=" << rawMetric
                 << " stableMetric=" << stableMetric
                 << " accepted=" << (accepted ? "true" : "false");
            detailLines.push_back(line.str());
        }
    }

    if (emittedMetricEdges == 0)
    {
        minRawMetric = 0;
        minStableMetric = 0;
    }

    if (dump.is_open())
    {
        dump << "[OspfDynamicMetricPreview]\n"
             << "timeSeconds=" << Simulator::Now().GetSeconds() << "\n"
             << "expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << "\n"
             << "emittedMetricEdges=" << emittedMetricEdges << "\n"
             << "missingRuntimeState=" << missingRuntimeState << "\n"
             << "metricChangeHysteresisRatio=" << params.metricChangeHysteresisRatio << "\n"
             << "metricChangeHysteresisAbsolute=" << params.metricChangeHysteresisAbsolute << "\n"
             << "bandwidthSensitivityScale=" << params.bandwidthSensitivityScale << "\n"
             << "rawChangedFromInitialCount=" << rawChangedFromInitialCount << "\n"
             << "rawChangedFromPreviousCount=" << rawChangedFromPreviousCount << "\n"
             << "stableChangedFromInitialCount=" << stableChangedFromInitialCount << "\n"
             << "acceptedByHysteresisCount=" << acceptedByHysteresisCount << "\n"
             << "suppressedByHysteresisCount=" << suppressedByHysteresisCount << "\n"
             << "maxUsedMbps=" << maxUsedMbps << "\n"
             << "minRawMetric=" << minRawMetric << "\n"
             << "maxRawMetric=" << maxRawMetric << "\n"
             << "minStableMetric=" << minStableMetric << "\n"
             << "maxStableMetric=" << maxStableMetric << "\n"
             << "----\n";
        for (const auto& line : detailLines)
        {
            dump << line << "\n";
        }
        dump << "\n";
    }

    if (emittedMetricEdges != effectiveDirectedIsls.size())
    {
        std::cerr << "[OspfDynamicMetricPreview] warning: emittedMetricEdges="
                  << emittedMetricEdges
                  << " expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << std::endl;
    }

    return metrics;
}

void
ScheduleDirectedIslMetricSamplingAndPreview(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const std::filesystem::path& sampleOutputPath,
    const std::filesystem::path& previewOutputPath,
    const OspfDynamicMetricParams& params,
    double windowSeconds,
    bool appendSample,
    bool appendPreview)
{
    if (!appendPreview)
    {
        try
        {
            const auto parent = previewOutputPath.parent_path();
            if (!parent.empty())
            {
                std::filesystem::create_directories(parent);
            }
            std::ofstream clearPreview(previewOutputPath, std::ios::out | std::ios::trunc);
            if (!clearPreview.is_open())
            {
                std::cerr << "[OspfDynamicMetricPreview] failed to clear dump file: "
                          << previewOutputPath << std::endl;
            }
        }
        catch (const std::exception& e)
        {
            std::cerr << "[OspfDynamicMetricPreview] failed to clear dump file "
                      << previewOutputPath << ": " << e.what() << std::endl;
        }
    }

    DumpAndResetDirectedIslMetricSamples(sampleOutputPath, params, windowSeconds, appendSample);
    (void)BuildSatelliteMetricsFromCurrentResidualBandwidthPreview(satellites,
                                                                   graph,
                                                                   neighborProbe,
                                                                   params,
                                                                   previewOutputPath);
    Simulator::Schedule(Seconds(windowSeconds), [=]() {
        ScheduleDirectedIslMetricSamplingAndPreview(satellites,
                                                    graph,
                                                    neighborProbe,
                                                    sampleOutputPath,
                                                    previewOutputPath,
                                                    params,
                                                    windowSeconds,
                                                    true,
                                                    true);
    });
}

#if NS3_ENABLE_OSPF_INTERNAL_ROUTE_PROBE
OspfApp::MetricsAdjList
BuildSatelliteMetricsFromStableRuntimeMetrics(
    const NodeContainer& satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const OspfDynamicMetricParams& params,
    const std::filesystem::path& dumpPath,
    bool forceExtremeMetrics = false,
    uint32_t extremeMetric = 1000,
    bool forceAllIslExtremeMetrics = false,
    uint32_t targetSrc = std::numeric_limits<uint32_t>::max(),
    uint32_t targetDst = std::numeric_limits<uint32_t>::max())
{
    OspfApp::MetricsAdjList metrics(satellites.GetN());
    const EffectiveDirectedIslSet effectiveDirectedIsls =
        BuildEffectiveDirectedIslSet(satellites, graph);
    const bool targetedProbeEnabled =
        targetSrc != std::numeric_limits<uint32_t>::max() &&
        targetDst != std::numeric_limits<uint32_t>::max();

    uint32_t emittedMetricEdges = 0;
    uint32_t missingRuntimeState = 0;
    uint32_t forcedEdgeCount = 0;
    std::vector<std::string> detailLines;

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
        metrics[satId].push_back(std::make_pair(satId, params.nonSatMetric));
        insertedNeighbors.insert(satId);

        auto ifMapIt = neighborProbe.satIfaceToNeighborSat.find(satId);
        if (ifMapIt == neighborProbe.satIfaceToNeighborSat.end())
        {
            continue;
        }

        for (const auto& [ifIndex, neighborSatId] : ifMapIt->second)
        {
            DirectedIslKey key{satId, neighborSatId};
            if (effectiveDirectedIsls.find(key) == effectiveDirectedIsls.end() ||
                insertedNeighbors.find(neighborSatId) != insertedNeighbors.end())
            {
                continue;
            }

            auto stateIt = g_directedIslStates.find(key);
            const bool hasRuntimeState = stateIt != g_directedIslStates.end();
            uint32_t metric = params.maxMetric;
            double usedBps = 0.0;
            double remainingBps = params.defaultCapacityBps;
            uint32_t initialMetric = 0;
            uint32_t currentMetric = 0;
            uint32_t stableMetric = metric;

            if (hasRuntimeState)
            {
                const auto& state = stateIt->second;
                metric = state.stableMetric;
                usedBps = state.lastUsedBps;
                remainingBps = state.lastRemainingBps;
                initialMetric = state.initialMetric;
                currentMetric = state.currentMetric;
                stableMetric = state.stableMetric;
            }
            else
            {
                ++missingRuntimeState;
            }

            bool forceEdgeToExtreme = false;
            std::string forcedBy = "none";
            if (targetedProbeEnabled)
            {
                if (key.src == targetSrc && key.dst == targetDst)
                {
                    forceEdgeToExtreme = true;
                    forcedBy = "targeted";
                }
            }
            else if (forceAllIslExtremeMetrics)
            {
                forceEdgeToExtreme = true;
                forcedBy = "all_isl";
            }
            else if (forceExtremeMetrics && hasRuntimeState && currentMetric != initialMetric)
            {
                forceEdgeToExtreme = true;
                forcedBy = "changed_edge";
            }
            if (forceEdgeToExtreme)
            {
                metric = extremeMetric;
                ++forcedEdgeCount;
            }

            metrics[satId].push_back(std::make_pair(neighborSatId, metric));
            insertedNeighbors.insert(neighborSatId);
            ++emittedMetricEdges;

            std::ostringstream line;
            line << std::fixed << std::setprecision(6)
                 << "src=" << satId << " dst=" << neighborSatId
                 << " ifIndex=" << ifIndex
                 << " usedMbps=" << usedBps / 1e6
                 << " remainingMbps=" << remainingBps / 1e6
                 << " initialMetric=" << initialMetric
                 << " currentMetric=" << currentMetric
                 << " stableMetric=" << stableMetric
                 << " injectedMetric=" << metric
                 << " forcedToExtreme=" << (forceEdgeToExtreme ? "true" : "false")
                 << " forcedBy=" << forcedBy;
            detailLines.push_back(line.str());
        }
    }

    try
    {
        const auto parent = dumpPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }

        std::ofstream dump(dumpPath, std::ios::out | std::ios::trunc);
        if (!dump.is_open())
        {
            std::cerr << "[OspfStableMetricInjectionDump] failed to open dump file: "
                      << dumpPath << std::endl;
        }
        else
        {
            dump << std::fixed << std::setprecision(6)
                 << "[OspfStableMetricInjectionDump]\n"
                 << "timeSeconds=" << Simulator::Now().GetSeconds() << "\n"
                 << "expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << "\n"
                 << "emittedMetricEdges=" << emittedMetricEdges << "\n"
                 << "missingRuntimeState=" << missingRuntimeState << "\n"
                 << "forceExtremeMetrics=" << (forceExtremeMetrics ? "true" : "false") << "\n"
                 << "forceAllIslExtremeMetrics="
                 << (forceAllIslExtremeMetrics ? "true" : "false") << "\n"
                 << "targetedProbeEnabled=" << (targetedProbeEnabled ? "true" : "false") << "\n"
                 << "targetSrc=" << targetSrc << "\n"
                 << "targetDst=" << targetDst << "\n"
                 << "extremeMetric=" << extremeMetric << "\n"
                 << "forcedEdgeCount=" << forcedEdgeCount << "\n"
                 << "----\n";
            for (const auto& line : detailLines)
            {
                dump << line << "\n";
            }
            dump << "\n";
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[OspfStableMetricInjectionDump] failed to write " << dumpPath
                  << ": " << e.what() << std::endl;
    }

    if (emittedMetricEdges != effectiveDirectedIsls.size())
    {
        std::cerr << "[OspfStableMetricInjectionDump] warning: emittedMetricEdges="
                  << emittedMetricEdges
                  << " expectedDirectedGraphEdges=" << effectiveDirectedIsls.size() << std::endl;
    }

    return metrics;
}

void
RunOspfDynamicMetricRouteProbe(
    ApplicationContainer ospfApps,
    NodeContainer satellites,
    const Graph& graph,
    const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
    const OspfDynamicMetricParams& params,
    const std::filesystem::path& outputPath,
    double settleSeconds,
    bool forceExtremeMetrics,
    bool forceAllIslExtremeMetrics,
    uint32_t targetSrc,
    uint32_t targetDst,
    uint32_t extremeMetric,
    bool forceRebuildRoutes,
    bool allowNeighborSnapshotFallback)
{
    try
    {
        const auto parent = outputPath.parent_path();
        if (!parent.empty())
        {
            std::filesystem::create_directories(parent);
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[OspfDynamicMetricRouteProbe] failed to prepare output directory for "
                  << outputPath << ": " << e.what() << std::endl;
    }

    const double probeStartTimeSeconds = Simulator::Now().GetSeconds();
    std::unordered_map<uint32_t, uint64_t> before;
    CaptureRouteSignatures(satellites, &before);
    OspfDebugSnapshotMap beforeDebugSnapshots;
    CaptureOspfDebugSnapshots(satellites, &beforeDebugSnapshots);
    const std::filesystem::path routingDebugPath =
        outputPath.parent_path() / "ospf_routing_debug_nodes.txt";
    const std::filesystem::path routerLsaLinkDebugPath =
        outputPath.parent_path() / "ospf_router_lsa_link_debug.txt";
    const std::filesystem::path neighborDebugPath =
        outputPath.parent_path() / "ospf_neighbor_debug_nodes.txt";
    std::set<uint32_t> routingDebugNodeIds{0, 15, 250};
    if (targetSrc != std::numeric_limits<uint32_t>::max())
    {
        routingDebugNodeIds.insert(targetSrc);
    }
    if (targetDst != std::numeric_limits<uint32_t>::max())
    {
        routingDebugNodeIds.insert(targetDst);
    }
    for (const auto& [key, state] : g_directedIslStates)
    {
        if (state.currentMetric != state.initialMetric)
        {
            routingDebugNodeIds.insert(key.src);
            if (routingDebugNodeIds.size() >= 6)
            {
                break;
            }
        }
    }
    try
    {
        std::ofstream clearRoutingDebug(routingDebugPath, std::ios::out | std::ios::trunc);
        (void)clearRoutingDebug;
        std::ofstream clearRouterLsaLinkDebug(routerLsaLinkDebugPath,
                                              std::ios::out | std::ios::trunc);
        (void)clearRouterLsaLinkDebug;
    }
    catch (const std::exception& e)
    {
        std::cerr << "[OspfDynamicMetricRouteProbe] failed to clear debug output files: "
                  << e.what() << std::endl;
    }
    for (uint32_t nodeId : routingDebugNodeIds)
    {
        if (nodeId >= satellites.GetN())
        {
            continue;
        }
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(nodeId));
        if (app)
        {
            app->DumpRoutingDebug(routingDebugPath, "before");
            app->DumpRouterLsaLinkDebug(routerLsaLinkDebugPath.string(), "before", 100);
            app->DumpNeighborDebug(neighborDebugPath.string(), "probe_before_metric_update");
        }
    }

    OspfApp::MetricsAdjList metrics =
        BuildSatelliteMetricsFromStableRuntimeMetrics(
            satellites,
            graph,
            neighborProbe,
            params,
            outputPath.parent_path() / "ospf_stable_metric_injection_dump.txt",
            forceExtremeMetrics,
            extremeMetric,
            forceAllIslExtremeMetrics,
            targetSrc,
            targetDst);

    OspfApp::UpdateAllNodesMetrices(ospfApps, satellites, &metrics);
    const bool metricUpdateCalled = true;
    const bool triggerMethodFound = true;
    const std::string triggerMethodName = "UpdateAllNodesMetricesOnly";
    bool explicitRefreshMethodCalled = false;
    const std::string explicitRefreshMethodName =
        forceRebuildRoutes ? "ForceRebuildRoutesAfterMetricChange"
                           : "RefreshRoutesAfterMetricChange";
    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(i));
        if (!app)
        {
            continue;
        }
        const bool refreshed =
            forceRebuildRoutes
                ? app->ForceRebuildRoutesAfterMetricChange(allowNeighborSnapshotFallback)
                : app->RefreshRoutesAfterMetricChange(allowNeighborSnapshotFallback);
        explicitRefreshMethodCalled = refreshed || explicitRefreshMethodCalled;
    }
    for (uint32_t nodeId : routingDebugNodeIds)
    {
        if (nodeId >= satellites.GetN())
        {
            continue;
        }
        Ptr<OspfApp> app = FindOspfApp(satellites.Get(nodeId));
        if (app)
        {
            app->DumpNeighborDebug(neighborDebugPath.string(), "probe_after_refresh");
        }
    }

    try
    {
        std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
        if (!out.is_open())
        {
            std::cerr << "[OspfDynamicMetricRouteProbe] failed to open output file: "
                      << outputPath << std::endl;
        }
        else
        {
            out << std::fixed << std::setprecision(6)
                << "[OspfDynamicMetricRouteProbe]\n"
                << "probeStartTimeSeconds=" << probeStartTimeSeconds << "\n"
                << "settleSeconds=" << settleSeconds << "\n"
                << "beforeRouterCount=" << before.size() << "\n"
                << "metricUpdateCalled=" << (metricUpdateCalled ? "true" : "false") << "\n"
                << "triggerMethodFound=" << (triggerMethodFound ? "true" : "false") << "\n"
                << "triggerMethodName=" << triggerMethodName << "\n"
                << "explicitRefreshMethodCalled="
                << (explicitRefreshMethodCalled ? "true" : "false") << "\n"
                << "explicitRefreshMethodName=" << explicitRefreshMethodName << "\n"
                << "forceExtremeMetrics=" << (forceExtremeMetrics ? "true" : "false") << "\n"
                << "forceAllIslExtremeMetrics="
                << (forceAllIslExtremeMetrics ? "true" : "false") << "\n"
                << "targetSrc=" << targetSrc << "\n"
                << "targetDst=" << targetDst << "\n"
                << "extremeMetric=" << extremeMetric << "\n"
                << "forceRebuildRoutes=" << (forceRebuildRoutes ? "true" : "false") << "\n"
                << "allowNeighborSnapshotFallback="
                << (allowNeighborSnapshotFallback ? "true" : "false") << "\n"
                << "----\n";
        }
    }
    catch (const std::exception& e)
    {
        std::cerr << "[OspfDynamicMetricRouteProbe] failed to write start section to "
                  << outputPath << ": " << e.what() << std::endl;
    }

    Simulator::Schedule(Seconds(settleSeconds), [=]() {
        std::unordered_map<uint32_t, uint64_t> after;
        CaptureRouteSignatures(satellites, &after);
        OspfDebugSnapshotMap afterDebugSnapshots;
        CaptureOspfDebugSnapshots(satellites, &afterDebugSnapshots);
        const OspfRouteProbeResult result = CompareRouteSignatures(before, after);

        std::string interpretation;
        if (result.changedRouterCount > 0)
        {
            interpretation = "exported_routes_changed_after_dynamic_metric_update";
        }
        else if (!triggerMethodFound)
        {
            interpretation = "no_route_change_and_no_explicit_trigger_method_found";
        }
        else
        {
            interpretation = "no_route_change_even_after_metric_update_trigger";
        }

        try
        {
            std::ofstream out(outputPath, std::ios::out | std::ios::app);
            if (!out.is_open())
            {
                std::cerr << "[OspfDynamicMetricRouteProbe] failed to append output file: "
                          << outputPath << std::endl;
                return;
            }

            out << std::fixed << std::setprecision(6)
                << "[OspfDynamicMetricRouteProbeResult]\n"
                << "probeCheckTimeSeconds=" << Simulator::Now().GetSeconds() << "\n"
                << "afterRouterCount=" << result.afterRouterCount << "\n"
                << "changedRouterCount=" << result.changedRouterCount << "\n"
                << "missingAfterCount=" << result.missingAfterCount << "\n"
                << "changedRouterIds=";
            for (std::size_t i = 0; i < result.changedRouterIds.size(); ++i)
            {
                if (i != 0)
                {
                    out << ",";
                }
                out << result.changedRouterIds[i];
            }
            out << "\n"
                << "interpretation=" << interpretation << "\n\n";
        }
        catch (const std::exception& e)
        {
            std::cerr << "[OspfDynamicMetricRouteProbe] failed to write result section to "
                      << outputPath << ": " << e.what() << std::endl;
        }
    });

    const std::filesystem::path internalOutputPath =
        outputPath.parent_path() / "ospf_dynamic_metric_internal_probe.txt";
    Simulator::Schedule(Seconds(settleSeconds), [=]() {
        OspfDebugSnapshotMap afterDebugSnapshots;
        CaptureOspfDebugSnapshots(satellites, &afterDebugSnapshots);
        for (uint32_t nodeId : routingDebugNodeIds)
        {
            if (nodeId >= satellites.GetN())
            {
                continue;
            }
            Ptr<OspfApp> app = FindOspfApp(satellites.Get(nodeId));
            if (app)
            {
                app->DumpRoutingDebug(routingDebugPath, "after");
                app->DumpRouterLsaLinkDebug(routerLsaLinkDebugPath.string(), "after", 100);
                app->DumpNeighborDebug(neighborDebugPath.string(), "probe_after_refresh");
            }
        }
        std::unordered_map<uint32_t, uint64_t> afterRouteSignatures;
        CaptureRouteSignatures(satellites, &afterRouteSignatures);

        const OspfDebugSnapshotComparison debugResult =
            CompareOspfDebugSnapshots(beforeDebugSnapshots, afterDebugSnapshots);
        const OspfRouteProbeResult routeResult =
            CompareRouteSignatures(before, afterRouteSignatures);

        std::string interpretation;
        if (debugResult.beforeFullNeighborCount > 0 && debugResult.afterFullNeighborCount == 0)
        {
            interpretation =
                "ospf_neighbors_were_full_during_warmup_but_not_full_during_dynamic_probe";
        }
        else if (!allowNeighborSnapshotFallback &&
                 debugResult.afterFullNeighborCount == 0 &&
                 debugResult.totalL1SpfUsedLinks == 0)
        {
            interpretation = "local_router_lsa_empty_because_no_live_full_neighbors";
        }
        else if (allowNeighborSnapshotFallback &&
                 debugResult.totalL1SpfUsedLinks > 0 &&
                 debugResult.l1SpfHashChangedCount > 0)
        {
            interpretation = "neighbor_snapshot_fallback_restored_spf_input";
        }
        else if (debugResult.spfCandidateEdgeMetricHashChangedCount == 0)
        {
            interpretation = "dynamic_metric_not_reaching_spf_candidate_edge_metrics";
        }
        else if (debugResult.spfCandidateEdgeMetricHashChangedCount > 0 &&
                 debugResult.l1DistanceMetricHashChangedCount == 0)
        {
            interpretation = "spf_input_metrics_changed_but_shortest_distances_unchanged";
        }
        else if (debugResult.l1DistanceMetricHashChangedCount > 0 &&
                 debugResult.l1NextHopOnlyHashChangedCount == 0)
        {
            interpretation = "spf_distances_changed_but_next_hops_unchanged";
        }
        else if (debugResult.l1DistanceMetricHashChangedCount > 0 &&
                 debugResult.routingHashChangedCount == 0)
        {
            interpretation = "spf_distance_changed_but_routing_cache_not_updated";
        }
        else if (debugResult.routingHashChangedCount > 0 &&
                 debugResult.exportedRouteHashChangedCount == 0)
        {
            interpretation = "routing_cache_changed_but_exported_routes_not_updated";
        }
        else if (debugResult.exportedRouteHashChangedCount > 0)
        {
            interpretation = "exported_routes_changed_after_spf_metric_refresh";
        }
        else if (allowNeighborSnapshotFallback && debugResult.totalL1SpfUsedLinks == 0)
        {
            interpretation = "neighbor_snapshot_fallback_failed_to_restore_spf_input";
        }
        else if (debugResult.updateRoutingCallCountIncreasedCount == 0 ||
                 debugResult.updateL1SpfCallCountIncreasedCount == 0 ||
                 debugResult.updateL2SpfCallCountIncreasedCount == 0)
        {
            interpretation = "refresh_method_did_not_execute_expected_update_functions";
        }
        else if (debugResult.localMetricHashChangedCount > 0 &&
            debugResult.localLsaHashChangedCount == 0)
        {
            interpretation = "metric_updated_but_router_lsa_not_recomputed";
        }
        else if (debugResult.localLsaHashChangedCount > 0 &&
                 debugResult.lsdbHashChangedCount == 0)
        {
            interpretation = "router_lsa_changed_but_lsdb_not_refreshed";
        }
        else if (debugResult.lsdbHashChangedCount > 0 &&
                 debugResult.totalL1SpfConsideredLinks == 0)
        {
            interpretation = "local_router_lsa_has_no_spf_candidate_links";
        }
        else if (debugResult.lsdbHashChangedCount > 0 &&
                 debugResult.totalL1SpfSkippedNonType1 > 0 &&
                 debugResult.totalL1SpfUsedLinks == 0)
        {
            interpretation = "router_lsa_links_not_type1_for_l1_spf";
        }
        else if (debugResult.lsdbHashChangedCount > 0 &&
                 debugResult.totalL1SpfSkippedUnresolvedLinkId > 0 &&
                 debugResult.totalL1SpfUsedLinks == 0)
        {
            interpretation = "router_lsa_link_id_not_resolvable_in_lsdb";
        }
        else if (debugResult.totalL1SpfUsedLinks > 0 &&
                 debugResult.l1SpfHashChangedCount == 0 &&
                 debugResult.l2SpfHashChangedCount == 0)
        {
            interpretation = "spf_used_edges_but_result_unchanged";
        }
        else if ((debugResult.l1SpfHashChangedCount > 0 ||
                  debugResult.l2SpfHashChangedCount > 0) &&
                 debugResult.routingHashChangedCount == 0)
        {
            interpretation = "spf_changed_but_routing_cache_not_rebuilt";
        }
        else if (debugResult.routingHashChangedCount > 0 &&
                 debugResult.exportedRouteHashChangedCount == 0)
        {
            interpretation = "routing_cache_changed_but_export_cache_not_updated";
        }
        else if (debugResult.routingHashChangedCount > 0 &&
                 debugResult.exportedRouteHashChangedCount > 0)
        {
            interpretation = "exported_routes_changed_after_route_rebuild";
        }
        else if (debugResult.lsdbHashChangedCount > 0 &&
                 debugResult.exportedRouteHashChangedCount == 0)
        {
            interpretation = "lsdb_changed_but_exported_routes_not_recomputed";
        }
        else if (debugResult.exportedRouteHashChangedCount > 0)
        {
            interpretation = "exported_routes_changed_after_explicit_refresh";
        }
        else
        {
            interpretation = "metric_update_did_not_reach_ospf_internal_state";
        }

        try
        {
            std::ofstream out(internalOutputPath, std::ios::out | std::ios::trunc);
            if (!out.is_open())
            {
                std::cerr << "[OspfDynamicMetricInternalProbe] failed to open output file: "
                          << internalOutputPath << std::endl;
                return;
            }

            out << std::fixed << std::setprecision(6)
                << "[OspfDynamicMetricInternalProbe]\n"
                << "probeStartTimeSeconds=" << probeStartTimeSeconds << "\n"
                << "probeCheckTimeSeconds=" << Simulator::Now().GetSeconds() << "\n"
                << "settleSeconds=" << settleSeconds << "\n"
                << "metricUpdateCalled=" << (metricUpdateCalled ? "true" : "false") << "\n"
                << "explicitRefreshMethodCalled="
                << (explicitRefreshMethodCalled ? "true" : "false") << "\n"
                << "explicitRefreshMethodName=" << explicitRefreshMethodName << "\n"
                << "forceExtremeMetrics=" << (forceExtremeMetrics ? "true" : "false") << "\n"
                << "forceAllIslExtremeMetrics="
                << (forceAllIslExtremeMetrics ? "true" : "false") << "\n"
                << "targetSrc=" << targetSrc << "\n"
                << "targetDst=" << targetDst << "\n"
                << "extremeMetric=" << extremeMetric << "\n"
                << "forceRebuildRoutes=" << (forceRebuildRoutes ? "true" : "false") << "\n"
                << "allowNeighborSnapshotFallback="
                << (allowNeighborSnapshotFallback ? "true" : "false") << "\n"
                << "beforeRouterCount=" << beforeDebugSnapshots.size() << "\n"
                << "----\n"
                << "[BeforeDebugSummary]\n"
                << "routerCount=" << beforeDebugSnapshots.size() << "\n"
                << "changedLocalMetricHashCount=not_applicable\n"
                << "----\n"
                << "[AfterDebugSummary]\n"
                << "routerCount=" << afterDebugSnapshots.size() << "\n"
                << "localMetricHashChangedCount=" << debugResult.localMetricHashChangedCount
                << "\n"
                << "localLsaHashChangedCount=" << debugResult.localLsaHashChangedCount << "\n"
                << "lsdbHashChangedCount=" << debugResult.lsdbHashChangedCount << "\n"
                << "l1SpfHashChangedCount=" << debugResult.l1SpfHashChangedCount << "\n"
                << "l1DistanceHashChangedCount=" << debugResult.l1DistanceHashChangedCount
                << "\n"
                << "l1NextHopOnlyHashChangedCount="
                << debugResult.l1NextHopOnlyHashChangedCount << "\n"
                << "l1DistanceMetricHashChangedCount="
                << debugResult.l1DistanceMetricHashChangedCount << "\n"
                << "l1DistanceMetricSumChangedCount="
                << debugResult.l1DistanceMetricSumChangedCount << "\n"
                << "l2SpfHashChangedCount=" << debugResult.l2SpfHashChangedCount << "\n"
                << "routingHashChangedCount=" << debugResult.routingHashChangedCount << "\n"
                << "routingMetricSumChangedCount=" << debugResult.routingMetricSumChangedCount
                << "\n"
                << "routerLsaType1LinkHashChangedCount="
                << debugResult.routerLsaType1LinkHashChangedCount << "\n"
                << "routerLsaType1MetricHashChangedCount="
                << debugResult.routerLsaType1MetricHashChangedCount << "\n"
                << "spfCandidateEdgeHashChangedCount="
                << debugResult.spfCandidateEdgeHashChangedCount << "\n"
                << "spfCandidateEdgeMetricHashChangedCount="
                << debugResult.spfCandidateEdgeMetricHashChangedCount << "\n"
                << "spfCandidateEdgeMetricSumChangedCount="
                << debugResult.spfCandidateEdgeMetricSumChangedCount << "\n"
                << "routerLsaType1ResolvableLinkCountChangedCount="
                << debugResult.routerLsaType1ResolvableLinkCountChangedCount << "\n"
                << "beforeNeighborCount=" << debugResult.beforeNeighborCount << "\n"
                << "beforeFullNeighborCount=" << debugResult.beforeFullNeighborCount << "\n"
                << "afterNeighborCount=" << debugResult.afterNeighborCount << "\n"
                << "afterFullNeighborCount=" << debugResult.afterFullNeighborCount << "\n"
                << "routerLinksFromLiveNeighborsCountChangedCount="
                << debugResult.routerLinksFromLiveNeighborsCountChangedCount << "\n"
                << "routerLinksFromSnapshotCountChangedCount="
                << debugResult.routerLinksFromSnapshotCountChangedCount << "\n"
                << "interfacesUsingSnapshotFallbackCount="
                << debugResult.interfacesUsingSnapshotFallbackCount << "\n"
                << "usedSnapshotRouterLinksCount=" << debugResult.usedSnapshotRouterLinksCount
                << "\n"
                << "usedLiveRouterLinksCount=" << debugResult.usedLiveRouterLinksCount << "\n"
                << "totalL1SpfConsideredLinks=" << debugResult.totalL1SpfConsideredLinks
                << "\n"
                << "totalL1SpfUsedLinks=" << debugResult.totalL1SpfUsedLinks << "\n"
                << "totalL1SpfSkippedNonType1=" << debugResult.totalL1SpfSkippedNonType1
                << "\n"
                << "totalL1SpfSkippedUnresolvedLinkId="
                << debugResult.totalL1SpfSkippedUnresolvedLinkId << "\n"
                << "totalL1SpfSkippedAreaMismatch="
                << debugResult.totalL1SpfSkippedAreaMismatch << "\n"
                << "totalL1SpfSkippedOther=" << debugResult.totalL1SpfSkippedOther << "\n"
                << "beforeL1DistanceMetricSumTotal="
                << debugResult.beforeL1DistanceMetricSumTotal << "\n"
                << "afterL1DistanceMetricSumTotal="
                << debugResult.afterL1DistanceMetricSumTotal << "\n"
                << "beforeSpfCandidateEdgeMetricSumTotal="
                << debugResult.beforeSpfCandidateEdgeMetricSumTotal << "\n"
                << "afterSpfCandidateEdgeMetricSumTotal="
                << debugResult.afterSpfCandidateEdgeMetricSumTotal << "\n"
                << "updateRoutingCallCountIncreasedCount="
                << debugResult.updateRoutingCallCountIncreasedCount << "\n"
                << "updateL1SpfCallCountIncreasedCount="
                << debugResult.updateL1SpfCallCountIncreasedCount << "\n"
                << "updateL2SpfCallCountIncreasedCount="
                << debugResult.updateL2SpfCallCountIncreasedCount << "\n"
                << "exportedRouteHashChangedCount="
                << debugResult.exportedRouteHashChangedCount << "\n"
                << "exportedRouteSignatureChangedCount=" << routeResult.changedRouterCount
                << "\n"
                << "changedRouterCount=" << routeResult.changedRouterCount << "\n"
                << "missingAfterCount=" << debugResult.missingAfterCount << "\n"
                << "----\n"
                << "[ChangedRoutersSample]\n";

            for (uint32_t nodeId : debugResult.changedRouterIds)
            {
                const auto beforeIt = beforeDebugSnapshots.find(nodeId);
                const auto afterIt = afterDebugSnapshots.find(nodeId);
                if (beforeIt == beforeDebugSnapshots.end() || afterIt == afterDebugSnapshots.end())
                {
                    continue;
                }
                const auto& beforeSnapshot = beforeIt->second;
                const auto& afterSnapshot = afterIt->second;
                out << "nodeId=" << nodeId
                    << " localMetricHashBefore=" << beforeSnapshot.localMetricHash
                    << " localMetricHashAfter=" << afterSnapshot.localMetricHash
                    << " localLsaHashBefore=" << beforeSnapshot.localLsaHash
                    << " localLsaHashAfter=" << afterSnapshot.localLsaHash
                    << " lsdbHashBefore=" << beforeSnapshot.lsdbHash
                    << " lsdbHashAfter=" << afterSnapshot.lsdbHash
                    << " l1SpfHashBefore=" << beforeSnapshot.l1SpfHash
                    << " l1SpfHashAfter=" << afterSnapshot.l1SpfHash
                    << " l1DistanceHashBefore=" << beforeSnapshot.l1DistanceHash
                    << " l1DistanceHashAfter=" << afterSnapshot.l1DistanceHash
                    << " l1NextHopOnlyHashBefore=" << beforeSnapshot.l1NextHopOnlyHash
                    << " l1NextHopOnlyHashAfter=" << afterSnapshot.l1NextHopOnlyHash
                    << " l1DistanceMetricHashBefore=" << beforeSnapshot.l1DistanceMetricHash
                    << " l1DistanceMetricHashAfter=" << afterSnapshot.l1DistanceMetricHash
                    << " l1DistanceMetricSumBefore=" << beforeSnapshot.l1DistanceMetricSum
                    << " l1DistanceMetricSumAfter=" << afterSnapshot.l1DistanceMetricSum
                    << " l2SpfHashBefore=" << beforeSnapshot.l2SpfHash
                    << " l2SpfHashAfter=" << afterSnapshot.l2SpfHash
                    << " routerLsaType1LinkHashBefore="
                    << beforeSnapshot.routerLsaType1LinkHash
                    << " routerLsaType1LinkHashAfter="
                    << afterSnapshot.routerLsaType1LinkHash
                    << " routerLsaType1MetricHashBefore="
                    << beforeSnapshot.routerLsaType1MetricHash
                    << " routerLsaType1MetricHashAfter="
                    << afterSnapshot.routerLsaType1MetricHash
                    << " spfCandidateEdgeHashBefore=" << beforeSnapshot.spfCandidateEdgeHash
                    << " spfCandidateEdgeHashAfter=" << afterSnapshot.spfCandidateEdgeHash
                    << " spfCandidateEdgeMetricHashBefore="
                    << beforeSnapshot.spfCandidateEdgeMetricHash
                    << " spfCandidateEdgeMetricHashAfter="
                    << afterSnapshot.spfCandidateEdgeMetricHash
                    << " spfCandidateEdgeMetricSumBefore="
                    << beforeSnapshot.spfCandidateEdgeMetricSum
                    << " spfCandidateEdgeMetricSumAfter="
                    << afterSnapshot.spfCandidateEdgeMetricSum
                    << " routerLsaType1ResolvableBefore="
                    << beforeSnapshot.routerLsaType1ResolvableLinkCount
                    << " routerLsaType1ResolvableAfter="
                    << afterSnapshot.routerLsaType1ResolvableLinkCount
                    << " lastL1SpfConsideredLinksAfter="
                    << afterSnapshot.lastL1SpfConsideredLinks
                    << " lastL1SpfUsedLinksAfter=" << afterSnapshot.lastL1SpfUsedLinks
                    << " lastL1SpfSkippedNonType1After="
                    << afterSnapshot.lastL1SpfSkippedNonType1
                    << " lastL1SpfSkippedUnresolvedLinkIdAfter="
                    << afterSnapshot.lastL1SpfSkippedUnresolvedLinkId
                    << " routingHashBefore=" << beforeSnapshot.routingHash
                    << " routingHashAfter=" << afterSnapshot.routingHash
                    << " routingMetricSumBefore=" << beforeSnapshot.routingMetricSum
                    << " routingMetricSumAfter=" << afterSnapshot.routingMetricSum
                    << " updateRoutingCallCountBefore=" << beforeSnapshot.updateRoutingCallCount
                    << " updateRoutingCallCountAfter=" << afterSnapshot.updateRoutingCallCount
                    << " updateL1SpfCallCountBefore=" << beforeSnapshot.updateL1SpfCallCount
                    << " updateL1SpfCallCountAfter=" << afterSnapshot.updateL1SpfCallCount
                    << " updateL2SpfCallCountBefore=" << beforeSnapshot.updateL2SpfCallCount
                    << " updateL2SpfCallCountAfter=" << afterSnapshot.updateL2SpfCallCount
                    << " exportedRouteHashBefore=" << beforeSnapshot.exportedRouteHash
                    << " exportedRouteHashAfter=" << afterSnapshot.exportedRouteHash << "\n";
            }

            out << "----\n"
                << "[Interpretation]\n"
                << "interpretation=" << interpretation << "\n";
        }
        catch (const std::exception& e)
        {
            std::cerr << "[OspfDynamicMetricInternalProbe] failed to write output file "
                      << internalOutputPath << ": " << e.what() << std::endl;
        }
    });
}
#endif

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


struct NormalUdpFlowContext
{
    uint32_t businessId{0};
    uint32_t flowId{0};
    uint32_t srcNodeId{0};
    uint32_t dstNodeId{0};
    uint16_t port{0};
    double startSeconds{0.0};
    double stopSeconds{0.0};
    double configuredRateMbps{0.0};
    uint32_t packetSizeBytes{200};
    double plannedSendIntervalMs{0.0};
    Ptr<MyUdpClient> client;
    Ptr<MyUdpServer> server;
};

struct HighPriorityRsvpFlowContext
{
    uint32_t businessId{0};
    uint32_t flowId{0};
    uint32_t highPriorityIndex{0};
    uint32_t srcNodeId{0};
    uint32_t dstNodeId{0};
    Ipv4Address srcAddress{Ipv4Address::GetAny()};
    Ipv4Address dstAddress{Ipv4Address::GetAny()};
    uint32_t sessionId{0};
    uint16_t controlPort{0};
    uint16_t dataPort{0};
    uint32_t mrGroupId{0};
    uint32_t pathCount{1};
    uint32_t reservedBandwidthKbps{0};
    double startSeconds{0.0};
    double stopSeconds{0.0};
    uint32_t packetSizeBytes{200};
    double plannedSendIntervalMs{0.0};
    Ptr<OspfRsvpRouteProvider> provider;
    Ptr<RsvpApp> senderRsvp;
    Ptr<RsvpApp> receiverRsvp;
    Ptr<RsvpTaggedUdpClient> client;
    Ptr<RsvpMrUdpReceiver> receiver;
    std::set<uint32_t> qosNodeIds;
    MrPathInstallResult installResult;
    std::map<uint32_t, std::vector<uint32_t>> pathNodesById;
};

struct MixedBusinessApps
{
    ApplicationContainer normalClientApps;
    ApplicationContainer normalServerApps;
    ApplicationContainer rsvpControlApps;
    ApplicationContainer rsvpClientApps;
    ApplicationContainer rsvpReceiverApps;
    std::vector<NormalUdpFlowContext> normalUdpFlows;
    std::vector<HighPriorityRsvpFlowContext> highPriorityFlows;
};

struct TrafficClassStats
{
    std::string name;
    uint32_t flowCount{0};
    uint64_t txPackets{0};
    uint64_t rxPackets{0};
    uint64_t lostPackets{0};
    double lossRate{0.0};
    double avgPlannedSendIntervalMs{0.0};
    double minPlannedSendIntervalMs{0.0};
    double maxPlannedSendIntervalMs{0.0};
    double avgConfiguredSendWindowSeconds{0.0};
    uint64_t delaySampleCount{0};
    double delaySumMs{0.0};
    double avgDelayMs{0.0};
    double minDelayMs{0.0};
    double maxDelayMs{0.0};
    uint64_t originalTxPackets{0};
    uint64_t replicaTxPackets{0};
    uint64_t uniqueRxPackets{0};
    uint64_t duplicateRxPackets{0};
    uint64_t totalReplicaRxPackets{0};
    double replicaLossRate{0.0};
    double duplicateRatio{0.0};
};

struct TwoClassTrafficStats
{
    TrafficClassStats normalUdp;
    TrafficClassStats highPriorityRsvp;
    TrafficClassStats overall;
};

Ptr<Node>
FindNodeByIdLocal(const NodeContainer& nodes, uint32_t nodeId)
{
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Node> node = nodes.Get(i);
        if (node && node->GetId() == nodeId)
        {
            return node;
        }
    }
    return nullptr;
}

double
ComputePlannedSendIntervalMs(uint32_t packetSizeBytes, double rateBps)
{
    if (rateBps <= 0.0)
    {
        return 0.0;
    }
    return static_cast<double>(packetSizeBytes) * 8.0 * 1000.0 / rateBps;
}

MixedBusinessApps
InstallMixedBusinessApplications(const std::vector<BusinessExt>& businessesExt,
                                 const std::vector<std::pair<double, double>>& businessWindows,
                                 NodeContainer& allNodes,
                                 uint16_t baseNormalUdpPort,
                                 uint32_t highPrioritySessionBase,
                                 uint16_t highPriorityControlPortBase,
                                 uint16_t highPriorityDataPortBase,
                                 uint32_t highPriorityGroupBase,
                                 uint32_t highPriorityPathCount,
                                 double highPriorityReservedBandwidthKbps,
                                 double normalUdpRateScale,
                                 double normalUdpRateCapMbps,
                                 double normalUdpReceiverDrainSeconds,
                                 uint32_t normalPacketSizeBytes,
                                 uint32_t highPriorityPacketSizeBytes)
{
    MixedBusinessApps result;
    uint32_t highPriorityIndex = 0;
    uint32_t normalUdpIndex = 0;

    for (const auto& businessItem : businessesExt)
    {
        const uint32_t businessId = static_cast<uint32_t>(businessItem.BusinessID);
        if (businessId >= businessWindows.size())
        {
            NS_FATAL_ERROR("业务ID超出业务时间窗数组范围: businessId=" << businessId
                           << " businessWindows.size=" << businessWindows.size());
        }

        Ptr<Node> srcNode = FindNodeByIdLocal(allNodes, static_cast<uint32_t>(businessItem.SourceUserID));
        Ptr<Node> dstNode = FindNodeByIdLocal(allNodes, static_cast<uint32_t>(businessItem.DestinationUserID));
        if (!srcNode || !dstNode)
        {
            NS_FATAL_ERROR("业务节点不存在: businessId=" << businessItem.BusinessID
                           << " srcNodeId=" << businessItem.SourceUserID
                           << " dstNodeId=" << businessItem.DestinationUserID);
        }

        Ipv4Address dstAddress;
        if (!GetNodePrimaryIpv4(dstNode, dstAddress))
        {
            NS_FATAL_ERROR("业务目的节点没有可用IPv4地址: businessId=" << businessItem.BusinessID
                           << " dstNodeId=" << businessItem.DestinationUserID);
        }

        const double startSeconds = businessWindows[businessId].first;
        const double stopSeconds = businessWindows[businessId].second;

        if (businessItem.MajorType == HighPriority)
        {
            HighPriorityRsvpFlowContext flow;
            flow.businessId = businessId;
            flow.flowId = static_cast<uint32_t>(businessItem.FlowID);
            flow.highPriorityIndex = highPriorityIndex;
            flow.srcNodeId = srcNode->GetId();
            flow.dstNodeId = dstNode->GetId();
            flow.srcAddress = GetFirstNonLoopbackAddressLocal(srcNode);
            flow.dstAddress = dstAddress;
            flow.sessionId = highPrioritySessionBase + businessId;
            flow.controlPort = static_cast<uint16_t>(highPriorityControlPortBase + highPriorityIndex);
            flow.dataPort = static_cast<uint16_t>(highPriorityDataPortBase + highPriorityIndex);
            flow.mrGroupId = highPriorityGroupBase + highPriorityIndex;
            flow.pathCount = std::max<uint32_t>(1u, std::min<uint32_t>(highPriorityPathCount, 3u));
            flow.reservedBandwidthKbps = static_cast<uint32_t>(std::max(1.0, highPriorityReservedBandwidthKbps));
            flow.startSeconds = startSeconds;
            flow.stopSeconds = stopSeconds;
            flow.packetSizeBytes = highPriorityPacketSizeBytes;
            flow.plannedSendIntervalMs = ComputePlannedSendIntervalMs(
                highPriorityPacketSizeBytes,
                static_cast<double>(flow.reservedBandwidthKbps) * 1000.0);

            if (flow.srcAddress == Ipv4Address::GetAny())
            {
                NS_FATAL_ERROR("高优先级业务源节点没有可用IPv4地址: businessId=" << businessItem.BusinessID
                               << " srcNodeId=" << flow.srcNodeId);
            }

            result.highPriorityFlows.push_back(flow);
            ++highPriorityIndex;
            continue;
        }

        NormalUdpFlowContext flow;
        flow.businessId = businessId;
        flow.flowId = static_cast<uint32_t>(businessItem.FlowID);
        flow.srcNodeId = srcNode->GetId();
        flow.dstNodeId = dstNode->GetId();
        flow.port = static_cast<uint16_t>(baseNormalUdpPort + normalUdpIndex + 1);
        flow.startSeconds = startSeconds;
        flow.stopSeconds = stopSeconds;
        flow.configuredRateMbps = std::max(0.001, businessItem.RequiredBandwidth * normalUdpRateScale);
        if (normalUdpRateCapMbps > 0.0)
        {
            flow.configuredRateMbps = std::min(flow.configuredRateMbps, normalUdpRateCapMbps);
        }
        flow.packetSizeBytes = normalPacketSizeBytes;
        flow.plannedSendIntervalMs = ComputePlannedSendIntervalMs(
            normalPacketSizeBytes,
            flow.configuredRateMbps * 1e6);

        NodeContainer serverNode;
        serverNode.Add(dstNode);
        MyUdpServerHelper serverHelper(flow.port);
        ApplicationContainer serverApp = serverHelper.Install(serverNode);
        serverApp.Start(Seconds(startSeconds));
        serverApp.Stop(Seconds(stopSeconds + normalUdpReceiverDrainSeconds));
        result.normalServerApps.Add(serverApp);
        flow.server = DynamicCast<MyUdpServer>(serverApp.Get(0));

        MyUdpClientHelper clientHelper(Address(InetSocketAddress(dstAddress, flow.port)), flow.port);
        clientHelper.SetFlowId(flow.flowId);
        clientHelper.SetAttribute("PacketSize", UintegerValue(normalPacketSizeBytes));
        clientHelper.SetAttribute("MaxPackets", UintegerValue(0));
        const double normalIntervalSeconds =
            std::max(1e-9,
                     static_cast<double>(normalPacketSizeBytes) * 8.0 /
                         (flow.configuredRateMbps * 1e6));
        clientHelper.SetAttribute("Interval", TimeValue(Seconds(normalIntervalSeconds)));
        ApplicationContainer clientApp = clientHelper.Install(srcNode);
        clientApp.Start(Seconds(startSeconds));
        clientApp.Stop(Seconds(stopSeconds));
        result.normalClientApps.Add(clientApp);
        flow.client = DynamicCast<MyUdpClient>(clientApp.Get(0));

        result.normalUdpFlows.push_back(flow);
        ++normalUdpIndex;
    }

    std::cout << "业务应用安装计划：普通UDP业务数量 normalUdpFlows=" << result.normalUdpFlows.size()
              << "，高优先级MR-RSVP业务数量 highPriorityFlows=" << result.highPriorityFlows.size()
              << std::endl;
    return result;
}

void
InstallHighPriorityMrRsvpApplications(MixedBusinessApps& mixedApps,
                                      NodeContainer& allNodes,
                                      Ptr<RsvpQosState> qosState,
                                      double startSeconds,
                                      double stopSeconds,
                                      double highPriorityRsvpReceiverDrainSeconds,
                                      const std::filesystem::path& summaryPath)
{
    uint32_t successCount = 0;
    uint32_t failedCount = 0;

    for (auto& flow : mixedApps.highPriorityFlows)
    {
        Ptr<Node> srcNode = FindNodeByIdLocal(allNodes, flow.srcNodeId);
        Ptr<Node> dstNode = FindNodeByIdLocal(allNodes, flow.dstNodeId);
        if (!srcNode || !dstNode)
        {
            flow.installResult.reason = "源节点或目的节点不存在";
            ++failedCount;
            continue;
        }

        Ptr<OspfApp> srcOspf = FindOspfApp(srcNode);
        if (!srcOspf)
        {
            flow.installResult.reason = "源节点没有安装OspfApp";
            ++failedCount;
            continue;
        }

        flow.provider = CreateObject<OspfRsvpRouteProvider>();
        flow.provider->SetNode(srcNode);
        flow.provider->SetOspfApp(srcOspf);
        flow.provider->BuildMrPaths(flow.srcNodeId, flow.dstNodeId, flow.pathCount);

        flow.qosNodeIds.clear();
        flow.qosNodeIds.insert(flow.srcNodeId);
        flow.qosNodeIds.insert(flow.dstNodeId);
        flow.installResult.requestedPathCount = flow.pathCount;

        for (uint32_t pathId = 1; pathId <= flow.pathCount; ++pathId)
        {
            if (!flow.provider->HasMrPath(flow.srcNodeId, flow.dstNodeId, pathId))
            {
                continue;
            }
            const auto pathNodes = flow.provider->GetMrPathNodes(flow.srcNodeId, flow.dstNodeId, pathId);
            flow.pathNodesById[pathId] = pathNodes;
            for (uint32_t nodeId : pathNodes)
            {
                flow.qosNodeIds.insert(nodeId);
            }
            const auto entries = flow.provider->GetMrPathEntries(flow.srcNodeId, flow.dstNodeId, pathId);
            for (const auto& entry : entries)
            {
                flow.qosNodeIds.insert(entry.currentNodeId);
            }
        }

        const uint32_t rsvpCapacityKbps = std::max<uint32_t>(
            flow.reservedBandwidthKbps * std::max<uint32_t>(1u, flow.pathCount) * 4u,
            flow.reservedBandwidthKbps + 1u);

        // Install per-flow RSVP control apps on the endpoints.  The protected
        // data plane no longer uses an application-layer forwarder; QoS state is pushed into
        // RsvpSessionQueueDisc through the shared RsvpQosState below.
        flow.senderRsvp = CreateObject<RsvpApp>();
        flow.senderRsvp->SetRole(RsvpApp::SENDER);
        flow.senderRsvp->SetSessionId(flow.sessionId);
        flow.senderRsvp->SetReceiverAddress(flow.dstAddress);
        flow.senderRsvp->SetRequestedBandwidth(flow.reservedBandwidthKbps);
        flow.senderRsvp->SetEnableMrRsvp(true);
        flow.senderRsvp->SetMrGroupId(flow.mrGroupId);
        flow.senderRsvp->SetMrTargetPathCount(flow.pathCount);
        flow.senderRsvp->SetMrMinActivePaths(1);
        flow.senderRsvp->SetMrStrictPathCount(false);
        flow.senderRsvp->SetRouteProvider(flow.provider);
        flow.senderRsvp->SetQosState(qosState);
        flow.senderRsvp->AddSenderSession(flow.sessionId,
                                          flow.srcAddress,
                                          flow.dstAddress,
                                          flow.reservedBandwidthKbps);
        ConfigureRsvpInterfaceCapacities(flow.senderRsvp, srcNode, rsvpCapacityKbps);
        srcNode->AddApplication(flow.senderRsvp);
        flow.senderRsvp->SetStartTime(Seconds(startSeconds));
        flow.senderRsvp->SetStopTime(Seconds(stopSeconds + highPriorityRsvpReceiverDrainSeconds));
        mixedApps.rsvpControlApps.Add(flow.senderRsvp);

        flow.receiverRsvp = CreateObject<RsvpApp>();
        flow.receiverRsvp->SetRole(RsvpApp::RECEIVER);
        flow.receiverRsvp->SetSessionId(flow.sessionId);
        flow.receiverRsvp->SetReceiverAddress(flow.dstAddress);
        flow.receiverRsvp->SetRequestedBandwidth(flow.reservedBandwidthKbps);
        flow.receiverRsvp->SetEnableMrRsvp(true);
        flow.receiverRsvp->SetMrGroupId(flow.mrGroupId);
        flow.receiverRsvp->SetMrTargetPathCount(flow.pathCount);
        flow.receiverRsvp->SetMrMinActivePaths(1);
        flow.receiverRsvp->SetMrStrictPathCount(false);
        flow.receiverRsvp->SetQosState(qosState);
        flow.receiverRsvp->AddReceiverReservation(flow.sessionId,
                                                  flow.srcAddress,
                                                  flow.dstAddress,
                                                  flow.reservedBandwidthKbps);
        ConfigureRsvpInterfaceCapacities(flow.receiverRsvp, dstNode, rsvpCapacityKbps);
        dstNode->AddApplication(flow.receiverRsvp);
        flow.receiverRsvp->SetStartTime(Seconds(startSeconds));
        flow.receiverRsvp->SetStopTime(Seconds(stopSeconds + highPriorityRsvpReceiverDrainSeconds));
        mixedApps.rsvpControlApps.Add(flow.receiverRsvp);

        flow.receiver = CreateObject<RsvpMrUdpReceiver>();
        flow.receiver->SetAttribute("ListenPort", UintegerValue(flow.dataPort));
        flow.receiver->SetAttribute("WindowSize", UintegerValue(10000));
        dstNode->AddApplication(flow.receiver);
        flow.receiver->SetStartTime(Seconds(startSeconds));
        flow.receiver->SetStopTime(Seconds(stopSeconds + highPriorityRsvpReceiverDrainSeconds));
        mixedApps.rsvpReceiverApps.Add(flow.receiver);

        flow.client = CreateObject<RsvpTaggedUdpClient>();
        flow.client->SetAttribute("RemoteAddress",
                                  AddressValue(InetSocketAddress(flow.dstAddress, flow.dataPort)));
        flow.client->SetAttribute("RemotePort", UintegerValue(flow.dataPort));
        flow.client->SetAttribute("PacketSize", UintegerValue(flow.packetSizeBytes));
        flow.client->SetAttribute("DataRate",
                                  DataRateValue(DataRate(std::to_string(flow.reservedBandwidthKbps) + "Kbps")));
        flow.client->SetAttribute("SessionId", UintegerValue(flow.sessionId));
        flow.client->SetAttribute("IsReserved", BooleanValue(true));
        flow.client->SetAttribute("EnableMrRsvp", BooleanValue(true));
        flow.client->SetAttribute("MrGroupId", UintegerValue(flow.mrGroupId));
        // 按已构建的 MR 路径数量发送副本；设备层队列按 MR 子会话 tag 分类。
        flow.client->SetAttribute("MrReplicaCount", UintegerValue(flow.pathCount));
        flow.client->SetRsvpApp(flow.senderRsvp);
        srcNode->AddApplication(flow.client);
        flow.client->SetStartTime(Seconds(startSeconds + 2.0));
        flow.client->SetStopTime(Seconds(std::max(startSeconds + 2.0, stopSeconds - 1.0)));
        mixedApps.rsvpClientApps.Add(flow.client);

        for (uint32_t pathId = 1; pathId <= flow.pathCount; ++pathId)
        {
            const auto entries = flow.provider->GetMrPathEntries(flow.srcNodeId, flow.dstNodeId, pathId);
            if (entries.empty())
            {
                continue;
            }

            const uint32_t childSessionId = GetMrChildSessionIdLocal(flow.sessionId, pathId);
            bool pathInstalled = true;
            for (const auto& entry : entries)
            {
                Ptr<Node> currentNode = FindNodeByIdLocal(allNodes, entry.currentNodeId);
                const uint32_t outInterface = FindOutgoingInterfaceForNextHopLocal(currentNode,
                                                                                   entry.nextHopAddress);
                if (!currentNode || outInterface == RsvpApp::RSVP_INVALID_INTERFACE)
                {
                    pathInstalled = false;
                    break;
                }

                if (qosState)
                {
                    qosState->AddOrUpdateReservation(outInterface,
                                                     childSessionId,
                                                     DataRate(static_cast<uint64_t>(flow.reservedBandwidthKbps) * 1000ull),
                                                     flow.srcAddress,
                                                     flow.dstAddress,
                                                     flow.mrGroupId,
                                                     pathId);
                }

                MrForwardingHopInstall hop;
                hop.pathId = pathId;
                hop.childSessionId = childSessionId;
                hop.nodeId = entry.currentNodeId;
                hop.nextHopAddress = entry.nextHopAddress;
                flow.installResult.installedHops.push_back(hop);
            }
            if (pathInstalled)
            {
                flow.installResult.installedPathIds.push_back(pathId);
                flow.installResult.childSessionIdByPathId[pathId] = childSessionId;
            }
        }

        flow.installResult.installedPathCount = static_cast<uint32_t>(flow.installResult.installedPathIds.size());
        flow.installResult.realDistinctPathCount = flow.installResult.installedPathCount;
        flow.installResult.success = flow.installResult.installedPathCount >= 1;
        flow.installResult.reason = flow.installResult.success ? "高优先级设备层MR-RSVP路径/QoS状态安装成功"
                                                               : "没有成功安装任何设备层MR-RSVP路径/QoS状态";
        if (flow.installResult.success)
        {
            ++successCount;
        }
        else
        {
            ++failedCount;
        }
    }

    std::ofstream out(summaryPath, std::ios::out | std::ios::trunc);
    if (out.is_open())
    {
        out << "[高优先级设备层MR-RSVP安装汇总]\n";
        out << "安装成功数量 successCount=" << successCount << "\n";
        out << "安装失败数量 failedCount=" << failedCount << "\n";
        out << "高优先级业务总数 highPriorityFlowCount=" << mixedApps.highPriorityFlows.size() << "\n";
        out << "----\n";
        for (const auto& flow : mixedApps.highPriorityFlows)
        {
            out << "业务ID businessId=" << flow.businessId
                << " 源节点ID srcNodeId=" << flow.srcNodeId
                << " 目的节点ID dstNodeId=" << flow.dstNodeId
                << " RSVP会话ID sessionId=" << flow.sessionId
                << " MR组ID mrGroupId=" << flow.mrGroupId
                << " 控制端口 controlPort=" << flow.controlPort
                << " 数据端口 dataPort=" << flow.dataPort
                << " 安装是否成功 installSuccess=" << (flow.installResult.success ? "true" : "false")
                << " 已安装路径数量 installedPathCount=" << flow.installResult.installedPathCount
                << " 原因 reason=" << flow.installResult.reason << "\n";
            for (const auto& [pathId, nodes] : flow.pathNodesById)
            {
                out << "  路径ID pathId=" << pathId << " 节点序列 nodes=";
                for (size_t i = 0; i < nodes.size(); ++i)
                {
                    if (i != 0)
                    {
                        out << "->";
                    }
                    out << nodes[i];
                }
                out << "\n";
            }
            for (const auto& [pathId, childSessionId] : flow.installResult.childSessionIdByPathId)
            {
                out << "  子会话 childSessionId=" << childSessionId
                    << " pathId=" << pathId
                    << " qosReservationCount=" << CountQosReservationsForSession(qosState, childSessionId)
                    << "\n";
            }
        }
    }

    std::cout << "高优先级设备层MR-RSVP安装完成：安装成功数量 successCount=" << successCount
              << "，安装失败数量 failedCount=" << failedCount << std::endl;
}

void
AccumulateSendTiming(double intervalMs, double windowSeconds, TrafficClassStats& stats)
{
    if (stats.flowCount == 1)
    {
        stats.minPlannedSendIntervalMs = intervalMs;
        stats.maxPlannedSendIntervalMs = intervalMs;
    }
    else
    {
        stats.minPlannedSendIntervalMs = std::min(stats.minPlannedSendIntervalMs, intervalMs);
        stats.maxPlannedSendIntervalMs = std::max(stats.maxPlannedSendIntervalMs, intervalMs);
    }
    stats.avgPlannedSendIntervalMs += intervalMs;
    stats.avgConfiguredSendWindowSeconds += windowSeconds;
}

TrafficClassStats
CollectNormalUdpStats(const std::vector<NormalUdpFlowContext>& flows)
{
    TrafficClassStats stats;
    stats.name = "普通UDP业务";
    for (const auto& flow : flows)
    {
        ++stats.flowCount;
        if (flow.client)
        {
            stats.txPackets += flow.client->GetSent();
        }
        if (flow.server)
        {
            stats.rxPackets += flow.server->GetReceived();
            const uint64_t samples = flow.server->GetDelaySampleCount();
            if (samples > 0)
            {
                if (stats.delaySampleCount == 0)
                {
                    stats.minDelayMs = flow.server->GetMinDelayMs();
                    stats.maxDelayMs = flow.server->GetMaxDelayMs();
                }
                else
                {
                    stats.minDelayMs = std::min(stats.minDelayMs, flow.server->GetMinDelayMs());
                    stats.maxDelayMs = std::max(stats.maxDelayMs, flow.server->GetMaxDelayMs());
                }
                stats.delaySampleCount += samples;
                stats.delaySumMs += flow.server->GetDelaySumMs();
            }
        }
        AccumulateSendTiming(flow.plannedSendIntervalMs, flow.stopSeconds - flow.startSeconds, stats);
    }
    stats.lostPackets = stats.txPackets > stats.rxPackets ? stats.txPackets - stats.rxPackets : 0;
    stats.lossRate = stats.txPackets == 0 ? 0.0 : static_cast<double>(stats.lostPackets) / stats.txPackets;
    if (stats.flowCount > 0)
    {
        stats.avgPlannedSendIntervalMs /= stats.flowCount;
        stats.avgConfiguredSendWindowSeconds /= stats.flowCount;
    }
    if (stats.delaySampleCount > 0)
    {
        stats.avgDelayMs = stats.delaySumMs / static_cast<double>(stats.delaySampleCount);
    }
    return stats;
}

TrafficClassStats
CollectHighPriorityRsvpStats(const std::vector<HighPriorityRsvpFlowContext>& flows)
{
    TrafficClassStats stats;
    stats.name = "高优先级MR-RSVP业务";
    for (const auto& flow : flows)
    {
        ++stats.flowCount;
        if (flow.client)
        {
            stats.originalTxPackets += flow.client->GetOriginalTxPackets();
            stats.replicaTxPackets += flow.client->GetReplicaTxPackets();
        }
        if (flow.receiver)
        {
            stats.uniqueRxPackets += flow.receiver->GetUniqueRx();
            stats.duplicateRxPackets += flow.receiver->GetDuplicateRx();
            stats.totalReplicaRxPackets += flow.receiver->GetTotalRx();
            const uint64_t samples = flow.receiver->GetDelaySampleCount();
            if (samples > 0)
            {
                if (stats.delaySampleCount == 0)
                {
                    stats.minDelayMs = flow.receiver->GetMinDelayMs();
                    stats.maxDelayMs = flow.receiver->GetMaxDelayMs();
                }
                else
                {
                    stats.minDelayMs = std::min(stats.minDelayMs, flow.receiver->GetMinDelayMs());
                    stats.maxDelayMs = std::max(stats.maxDelayMs, flow.receiver->GetMaxDelayMs());
                }
                stats.delaySampleCount += samples;
                stats.delaySumMs += flow.receiver->GetDelaySumMs();
            }
        }
        AccumulateSendTiming(flow.plannedSendIntervalMs, flow.stopSeconds - flow.startSeconds, stats);
    }
    stats.txPackets = stats.originalTxPackets;
    stats.rxPackets = stats.uniqueRxPackets;
    stats.lostPackets = stats.txPackets > stats.rxPackets ? stats.txPackets - stats.rxPackets : 0;
    stats.lossRate = stats.txPackets == 0 ? 0.0 : static_cast<double>(stats.lostPackets) / stats.txPackets;
    const uint64_t replicaLost = stats.replicaTxPackets > stats.totalReplicaRxPackets
                                     ? stats.replicaTxPackets - stats.totalReplicaRxPackets
                                     : 0;
    stats.replicaLossRate = stats.replicaTxPackets == 0 ? 0.0 : static_cast<double>(replicaLost) / stats.replicaTxPackets;
    stats.duplicateRatio = stats.totalReplicaRxPackets == 0 ? 0.0 : static_cast<double>(stats.duplicateRxPackets) / stats.totalReplicaRxPackets;
    if (stats.flowCount > 0)
    {
        stats.avgPlannedSendIntervalMs /= stats.flowCount;
        stats.avgConfiguredSendWindowSeconds /= stats.flowCount;
    }
    if (stats.delaySampleCount > 0)
    {
        stats.avgDelayMs = stats.delaySumMs / static_cast<double>(stats.delaySampleCount);
    }
    return stats;
}

TrafficClassStats
BuildOverallStats(const TrafficClassStats& normalUdp, const TrafficClassStats& highPriorityRsvp)
{
    TrafficClassStats stats;
    stats.name = "整体业务";
    stats.flowCount = normalUdp.flowCount + highPriorityRsvp.flowCount;
    stats.txPackets = normalUdp.txPackets + highPriorityRsvp.txPackets;
    stats.rxPackets = normalUdp.rxPackets + highPriorityRsvp.rxPackets;
    stats.lostPackets = stats.txPackets > stats.rxPackets ? stats.txPackets - stats.rxPackets : 0;
    stats.lossRate = stats.txPackets == 0 ? 0.0 : static_cast<double>(stats.lostPackets) / stats.txPackets;
    stats.delaySampleCount = normalUdp.delaySampleCount + highPriorityRsvp.delaySampleCount;
    stats.delaySumMs = normalUdp.delaySumMs + highPriorityRsvp.delaySumMs;
    if (stats.delaySampleCount > 0)
    {
        stats.avgDelayMs = stats.delaySumMs / static_cast<double>(stats.delaySampleCount);
        if (normalUdp.delaySampleCount > 0 && highPriorityRsvp.delaySampleCount > 0)
        {
            stats.minDelayMs = std::min(normalUdp.minDelayMs, highPriorityRsvp.minDelayMs);
            stats.maxDelayMs = std::max(normalUdp.maxDelayMs, highPriorityRsvp.maxDelayMs);
        }
        else if (normalUdp.delaySampleCount > 0)
        {
            stats.minDelayMs = normalUdp.minDelayMs;
            stats.maxDelayMs = normalUdp.maxDelayMs;
        }
        else
        {
            stats.minDelayMs = highPriorityRsvp.minDelayMs;
            stats.maxDelayMs = highPriorityRsvp.maxDelayMs;
        }
    }
    if (stats.flowCount > 0)
    {
        stats.avgPlannedSendIntervalMs =
            (normalUdp.avgPlannedSendIntervalMs * normalUdp.flowCount +
             highPriorityRsvp.avgPlannedSendIntervalMs * highPriorityRsvp.flowCount) /
            stats.flowCount;
        stats.avgConfiguredSendWindowSeconds =
            (normalUdp.avgConfiguredSendWindowSeconds * normalUdp.flowCount +
             highPriorityRsvp.avgConfiguredSendWindowSeconds * highPriorityRsvp.flowCount) /
            stats.flowCount;
    }
    if (normalUdp.flowCount > 0 && highPriorityRsvp.flowCount > 0)
    {
        stats.minPlannedSendIntervalMs = std::min(normalUdp.minPlannedSendIntervalMs,
                                                  highPriorityRsvp.minPlannedSendIntervalMs);
        stats.maxPlannedSendIntervalMs = std::max(normalUdp.maxPlannedSendIntervalMs,
                                                  highPriorityRsvp.maxPlannedSendIntervalMs);
    }
    else if (normalUdp.flowCount > 0)
    {
        stats.minPlannedSendIntervalMs = normalUdp.minPlannedSendIntervalMs;
        stats.maxPlannedSendIntervalMs = normalUdp.maxPlannedSendIntervalMs;
    }
    else
    {
        stats.minPlannedSendIntervalMs = highPriorityRsvp.minPlannedSendIntervalMs;
        stats.maxPlannedSendIntervalMs = highPriorityRsvp.maxPlannedSendIntervalMs;
    }
    return stats;
}


void
WriteHighPriorityMrRsvpQosDiagnosis(const std::filesystem::path& outputPath,
                                           const std::vector<HighPriorityRsvpFlowContext>& flows,
                                           Ptr<RsvpQosState> qosState)
{
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入高优先级MR-RSVP设备层QoS诊断文件: " << outputPath << std::endl;
        return;
    }

    out << "[高优先级MR-RSVP设备层QoS诊断]\n";
    out << "说明：本诊断检查设备层RsvpSessionQueueDisc + RsvpQosState，不再依赖应用层转发器。\n";
    out << "说明：qosReservationCount表示指定MR子会话在设备层接口队列状态中的预留条目数量。\n";
    out << "----\n";

    for (const auto& flow : flows)
    {
        out << "[高优先级业务]\n";
        out << "业务ID businessId=" << flow.businessId << "\n";
        out << "源节点ID srcNodeId=" << flow.srcNodeId << "\n";
        out << "目的节点ID dstNodeId=" << flow.dstNodeId << "\n";
        out << "RSVP基础会话ID sessionId=" << flow.sessionId << "\n";
        out << "MR组ID mrGroupId=" << flow.mrGroupId << "\n";
        out << "控制端口 controlPort=" << flow.controlPort << "\n";
        out << "数据端口 dataPort=" << flow.dataPort << "\n";
        out << "安装是否成功 installSuccess=" << (flow.installResult.success ? "true" : "false") << "\n";
        out << "已安装路径数量 installedPathCount=" << flow.installResult.installedPathCount << "\n";

        if (flow.client)
        {
            out << "原始发送包数量 originalTxPackets=" << flow.client->GetOriginalTxPackets() << "\n";
            out << "副本发送包数量 replicaTxPackets=" << flow.client->GetReplicaTxPackets() << "\n";
        }
        if (flow.receiver)
        {
            out << "MR接收器总接收包数量 receiverTotalRx=" << flow.receiver->GetTotalRx() << "\n";
            out << "MR接收器去重接收包数量 receiverUniqueRx=" << flow.receiver->GetUniqueRx() << "\n";
            out << "MR接收器重复接收包数量 receiverDuplicateRx=" << flow.receiver->GetDuplicateRx() << "\n";
        }

        for (const auto& [pathId, nodes] : flow.pathNodesById)
        {
            out << "路径ID pathId=" << pathId << " 节点序列 nodes=";
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                if (i != 0)
                {
                    out << "->";
                }
                out << nodes[i];
            }
            auto childIt = flow.installResult.childSessionIdByPathId.find(pathId);
            if (childIt != flow.installResult.childSessionIdByPathId.end())
            {
                out << " childSessionId=" << childIt->second
                    << " qosReservationCount=" << CountQosReservationsForSession(qosState, childIt->second);
            }
            out << "\n";
        }

        for (const auto& hop : flow.installResult.installedHops)
        {
            out << "QoS安装跳 hop pathId=" << hop.pathId
                << " childSessionId=" << hop.childSessionId
                << " nodeId=" << hop.nodeId
                << " nextHop=" << hop.nextHopAddress << "\n";
        }

        out << "----\n";
    }
}


void
WriteTwoClassTrafficStats(const std::filesystem::path& outputPath, const TwoClassTrafficStats& stats)
{
    std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "无法写入双类业务统计文件: " << outputPath << std::endl;
        return;
    }

    auto writeClass = [&out](const TrafficClassStats& s) {
        out << "[" << s.name << "]\n";
        out << "业务流数量 flowCount=" << s.flowCount << "\n";
        out << "发送包数量 txPackets=" << s.txPackets << "\n";
        out << "接收包数量 rxPackets=" << s.rxPackets << "\n";
        out << "丢失包数量 lostPackets=" << s.lostPackets << "\n";
        out << "丢包率 lossRate=" << s.lossRate << "\n";
        out << "平均计划发送间隔毫秒 avgPlannedSendIntervalMs=" << s.avgPlannedSendIntervalMs << "\n";
        out << "最小计划发送间隔毫秒 minPlannedSendIntervalMs=" << s.minPlannedSendIntervalMs << "\n";
        out << "最大计划发送间隔毫秒 maxPlannedSendIntervalMs=" << s.maxPlannedSendIntervalMs << "\n";
        out << "平均配置发送窗口秒 avgConfiguredSendWindowSeconds=" << s.avgConfiguredSendWindowSeconds << "\n";
        out << "时延样本数量 delaySampleCount=" << s.delaySampleCount << "\n";
        out << "时延总和毫秒 delaySumMs=" << s.delaySumMs << "\n";
        out << "平均端到端时延毫秒 avgDelayMs=" << s.avgDelayMs << "\n";
        out << "最小端到端时延毫秒 minDelayMs=" << s.minDelayMs << "\n";
        out << "最大端到端时延毫秒 maxDelayMs=" << s.maxDelayMs << "\n";
        if (s.name == "高优先级MR-RSVP业务")
        {
            out << "原始发送包数量 originalTxPackets=" << s.originalTxPackets << "\n";
            out << "副本发送包数量 replicaTxPackets=" << s.replicaTxPackets << "\n";
            out << "去重后接收包数量 uniqueRxPackets=" << s.uniqueRxPackets << "\n";
            out << "重复接收包数量 duplicateRxPackets=" << s.duplicateRxPackets << "\n";
            out << "副本总接收包数量 totalReplicaRxPackets=" << s.totalReplicaRxPackets << "\n";
            out << "副本丢包率 replicaLossRate=" << s.replicaLossRate << "\n";
            out << "重复包比例 duplicateRatio=" << s.duplicateRatio << "\n";
        }
        out << "----\n";
    };

    out << "说明：当前普通UDP业务使用MyUdpClient/MyUdpServer；端到端时延来自MyUdpServer解析SeqTsHeader后的统计getter。\n";
    out << "说明：当前高优先级业务使用RsvpTaggedUdpClient和RsvpMrUdpReceiver；端到端时延按MR-RSVP去重后的首个到达副本统计。\n";
    out << "说明：MR-RSVP业务丢包率按原始包和去重接收包计算，副本丢包率按副本发送包和副本接收包计算。\n";
    out << "----\n";
    writeClass(stats.normalUdp);
    writeClass(stats.highPriorityRsvp);
    writeClass(stats.overall);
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

void
RunLiveOspfMetricUpdateProbe(const NodeContainer& satellites,
                             const Graph& graph,
                             const ApplicationContainer& ospfApps,
                             const OspfProbeHelper::NeighborMappingProbeResult& neighborProbe,
                             const OspfDynamicMetricParams& ospfMetricParams,
                             const std::shared_ptr<IslTrace> islTrace,
                             const std::filesystem::path& resultsDir,
                             double windowSeconds,
                             double settleSeconds)
{
    LiveOspfMetricUpdateProbeResult result;
    result.probeStartTimeSeconds = Simulator::Now().GetSeconds();
    result.settleSeconds = settleSeconds;

    std::cout << "<Live OSPF Metric Update Probe> Starting at " << result.probeStartTimeSeconds << "s"
              << std::endl;
    std::cout << "<Live OSPF Metric Update Probe> Window: " << windowSeconds << "s, Settle: " << settleSeconds
              << "s" << std::endl;

    uint64_t neighborCountBefore = 0;
    uint64_t fullNeighborCountBefore = 0;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        const auto snapshot = app->GetDebugSnapshot();
        neighborCountBefore += snapshot.neighborCount;
        fullNeighborCountBefore += snapshot.fullNeighborCount;
    }

    result.neighborCountBefore = neighborCountBefore;
    result.fullNeighborCountBefore = fullNeighborCountBefore;
    std::cout << "<Live OSPF Metric Update Probe> Before update: neighbors=" << result.neighborCountBefore
              << ", full=" << result.fullNeighborCountBefore << std::endl;

    std::unordered_map<uint32_t, uint64_t> beforeRouteSignatures;
    CaptureRouteSignatures(satellites, &beforeRouteSignatures);
    result.beforeRouterCount = beforeRouteSignatures.size();

    double maxUsedMbps = 0.0;
    uint64_t maxUsedBps = 0;

    for (const auto& [key, state] : g_directedIslStates)
    {
        if (state.lastUsedBps > static_cast<double>(maxUsedBps))
        {
            maxUsedBps = static_cast<uint64_t>(state.lastUsedBps);
        }
    }
    maxUsedMbps = static_cast<double>(maxUsedBps) / 1e6;
    result.maxUsedMbps = maxUsedMbps;

    OspfApp::MetricsAdjList updatedMetrics =
        BuildSatelliteMetricsFromCurrentResidualBandwidthPreview(satellites,
                                                                 graph,
                                                                 neighborProbe,
                                                                 ospfMetricParams,
                                                                 resultsDir / "ospf_live_update_metrics.txt");

    uint32_t maxStableMetric = 0;

    uint32_t rawMetricChangedEdgeCount = 0;
    uint32_t stableMetricChangedEdgeCount = 0;
    uint32_t injectedMetricChangedEdgeCount = 0;
    uint32_t acceptedByHysteresisCount = 0;
    uint32_t suppressedByHysteresisCount = 0;

    for (const auto& [key, state] : g_directedIslStates)
    {
        maxStableMetric = std::max(maxStableMetric, state.stableMetric);

        if (state.currentMetric != state.initialMetric)
        {
            ++rawMetricChangedEdgeCount;
        }
        if (state.stableMetric != state.initialMetric)
        {
            ++stableMetricChangedEdgeCount;
        }
        if (state.stableMetric != state.previousStableMetric)
        {
            ++acceptedByHysteresisCount;
        }
        if (state.currentMetric != state.stableMetric)
        {
            ++suppressedByHysteresisCount;
        }
    }

    for (uint32_t src = 0; src < updatedMetrics.size(); ++src)
    {
        for (const auto& [dst, injectedMetric] : updatedMetrics[src])
        {
            auto it = g_directedIslStates.find(DirectedIslKey{src, dst});
            if (it == g_directedIslStates.end())
            {
                continue;
            }
            if (injectedMetric != it->second.initialMetric)
            {
                ++injectedMetricChangedEdgeCount;
            }
        }
    }

    const auto changedEdgeSamples = CollectDirectedIslMetricSamples(updatedMetrics, 30);

    result.rawMetricChangedEdgeCount = rawMetricChangedEdgeCount;
    result.stableMetricChangedEdgeCount = stableMetricChangedEdgeCount;
    result.injectedMetricChangedEdgeCount = injectedMetricChangedEdgeCount;
    result.acceptedByHysteresisCount = acceptedByHysteresisCount;
    result.suppressedByHysteresisCount = suppressedByHysteresisCount;
    result.maxStableMetric = maxStableMetric;

    std::cout << "<Live OSPF Metric Update Probe> Max used bandwidth: " << maxUsedMbps << " Mbps"
              << std::endl;
    std::cout << "<Live OSPF Metric Update Probe> Metric changes: raw=" << rawMetricChangedEdgeCount
              << ", stable=" << stableMetricChangedEdgeCount
              << ", injected=" << injectedMetricChangedEdgeCount
              << ", accepted=" << acceptedByHysteresisCount
              << ", suppressed=" << suppressedByHysteresisCount
              << ", maxStableMetric=" << maxStableMetric << std::endl;

    std::unordered_map<uint32_t, uint64_t> beforeExportedRouteHashes;
    CaptureRouteSignatures(satellites, &beforeExportedRouteHashes);

    std::unordered_map<uint32_t, uint64_t> beforeInterfaceMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeRouterLsaMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeLsdbMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeL1SpfMetricHashes;
    std::unordered_map<uint32_t, uint64_t> beforeRoutingHashes;

    for (uint32_t i = 0; i < satellites.GetN(); ++i)
    {
        Ptr<Node> sat = satellites.Get(i);
        Ptr<OspfApp> app = FindOspfApp(sat);
        if (!app)
        {
            continue;
        }
        const auto snap = app->GetDebugSnapshot();
        beforeInterfaceMetricHashes[sat->GetId()] = snap.localMetricHash;
        beforeRouterLsaMetricHashes[sat->GetId()] = snap.routerLsaType1MetricHash;
        beforeLsdbMetricHashes[sat->GetId()] = snap.lsdbHash;
        beforeL1SpfMetricHashes[sat->GetId()] = snap.l1DistanceMetricHash;
        beforeRoutingHashes[sat->GetId()] = snap.routingHash;
    }

    OspfApp::UpdateAllNodesMetrices(const_cast<ApplicationContainer&>(ospfApps),
                                   const_cast<NodeContainer&>(satellites),
                                   &updatedMetrics);
    result.metricUpdateCalled = true;
    std::cout << "<Live OSPF Metric Update Probe> Metrics updated, waiting " << settleSeconds
              << "s for OSPF settle..." << std::endl;

    Simulator::Schedule(Seconds(settleSeconds),
                        [result,
                         satellites,
                         resultsDir,
                         beforeRouteSignatures,
                         beforeInterfaceMetricHashes,
                         beforeRouterLsaMetricHashes,
                         beforeLsdbMetricHashes,
                         beforeL1SpfMetricHashes,
                         beforeRoutingHashes,
                         beforeExportedRouteHashes,
                         changedEdgeSamples]() mutable {
                            uint64_t neighborCountAfter = 0;
                            uint64_t fullNeighborCountAfter = 0;
                            for (uint32_t i = 0; i < satellites.GetN(); ++i)
                            {
                                Ptr<Node> sat = satellites.Get(i);
                                Ptr<OspfApp> app = FindOspfApp(sat);
                                if (!app)
                                {
                                    continue;
                                }
                                const auto snapshot = app->GetDebugSnapshot();
                                neighborCountAfter += snapshot.neighborCount;
                                fullNeighborCountAfter += snapshot.fullNeighborCount;
                            }
                            result.neighborCountAfter = neighborCountAfter;
                            result.fullNeighborCountAfter = fullNeighborCountAfter;

                            std::cout << "<Live OSPF Metric Update Probe> After update: neighbors="
                                      << result.neighborCountAfter
                                      << ", full=" << result.fullNeighborCountAfter << std::endl;

                            std::unordered_map<uint32_t, uint64_t> afterRouteSignatures;
                            CaptureRouteSignatures(satellites, &afterRouteSignatures);
                            result.afterRouterCount = afterRouteSignatures.size();

                            uint32_t changedRouterCount = 0;
                            std::vector<uint32_t> changedRouterIds;
                            for (const auto& [satId, beforeHash] : beforeRouteSignatures)
                            {
                                auto it = afterRouteSignatures.find(satId);
                                if (it == afterRouteSignatures.end())
                                {
                                    continue;
                                }
                                if (it->second != beforeHash)
                                {
                                    ++changedRouterCount;
                                    if (changedRouterIds.size() < 30)
                                    {
                                        changedRouterIds.push_back(satId);
                                    }
                                }
                            }
                            std::sort(changedRouterIds.begin(), changedRouterIds.end());
                            result.changedRouterCount = changedRouterCount;
                            result.changedRouterIds = changedRouterIds;

                            std::unordered_map<uint32_t, uint64_t> afterInterfaceMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterRouterLsaMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterLsdbMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterL1SpfMetricHashes;
                            std::unordered_map<uint32_t, uint64_t> afterRoutingHashes;
                            std::unordered_map<uint32_t, uint64_t> afterExportedRouteHashes;

                            for (uint32_t i = 0; i < satellites.GetN(); ++i)
                            {
                                Ptr<Node> sat = satellites.Get(i);
                                Ptr<OspfApp> app = FindOspfApp(sat);
                                if (!app)
                                {
                                    continue;
                                }
                                const auto snap = app->GetDebugSnapshot();
                                afterInterfaceMetricHashes[sat->GetId()] = snap.localMetricHash;
                                afterRouterLsaMetricHashes[sat->GetId()] = snap.routerLsaType1MetricHash;
                                afterLsdbMetricHashes[sat->GetId()] = snap.lsdbHash;
                                afterL1SpfMetricHashes[sat->GetId()] = snap.l1DistanceMetricHash;
                                afterRoutingHashes[sat->GetId()] = snap.routingHash;
                                afterExportedRouteHashes[sat->GetId()] = HashRouteEntries(app->ExportRoutes());
                            }

                            result.interfaceMetricHashChangedCount =
                                CountChangedHashes(beforeInterfaceMetricHashes, afterInterfaceMetricHashes);
                            result.routerLsaMetricHashChangedCount =
                                CountChangedHashes(beforeRouterLsaMetricHashes, afterRouterLsaMetricHashes);
                            result.lsdbMetricHashChangedCount =
                                CountChangedHashes(beforeLsdbMetricHashes, afterLsdbMetricHashes);
                            result.l1SpfMetricHashChangedCount =
                                CountChangedHashes(beforeL1SpfMetricHashes, afterL1SpfMetricHashes);
                            result.routingHashChangedCount =
                                CountChangedHashes(beforeRoutingHashes, afterRoutingHashes);
                            result.exportedRouteHashChangedCount =
                                CountChangedHashes(beforeExportedRouteHashes, afterExportedRouteHashes);


                            const auto outputPath = resultsDir / "live_ospf_metric_update_probe.txt";

                            std::string interpretation;
                            if (result.fullNeighborCountAfter == 0)
                            {
                                interpretation = "ospf_neighbors_lost_during_probe";
                            }
                            else if (result.injectedMetricChangedEdgeCount == 0)
                            {
                                interpretation = "no_effective_metric_change_in_probe_window";
                            }
                            else if (result.interfaceMetricHashChangedCount == 0)
                            {
                                interpretation = "metric_not_applied_to_ospf_interfaces";
                            }
                            else if (result.routerLsaMetricHashChangedCount == 0)
                            {
                                interpretation = "interface_metric_changed_but_router_lsa_not_recomputed";
                            }
                            else if (result.lsdbMetricHashChangedCount == 0)
                            {
                                interpretation = "router_lsa_changed_but_lsdb_not_updated";
                            }
                            else if (result.l1SpfMetricHashChangedCount == 0)
                            {
                                interpretation = "lsdb_changed_but_spf_not_updated_or_paths_unchanged";
                            }
                            else if (result.routingHashChangedCount == 0)
                            {
                                interpretation = "spf_changed_but_routing_not_updated";
                            }
                            else if (result.exportedRouteHashChangedCount == 0)
                            {
                                interpretation = "routing_changed_but_export_routes_not_updated";
                            }
                            else if (result.changedRouterCount > 0)
                            {
                                interpretation = "live_ospf_export_routes_changed_after_metric_update";
                            }
                            else
                            {
                                interpretation = "metric_changed_but_export_routes_unchanged";
                            }

                            try
                            {
                                std::filesystem::create_directories(resultsDir);
                                std::ofstream out(outputPath, std::ios::out | std::ios::trunc);
                                if (!out.is_open())
                                {
                                    std::cerr << "<Live OSPF Metric Update Probe> Failed to open output file: "
                                              << outputPath << std::endl;
                                    return;
                                }

                                out << std::fixed << std::setprecision(6);
                                out << "probeStartTimeSeconds=" << result.probeStartTimeSeconds << "\n";
                                out << "neighborCountBefore=" << result.neighborCountBefore << "\n";
                                out << "fullNeighborCountBefore=" << result.fullNeighborCountBefore << "\n";
                                out << "rawMetricChangedEdgeCount=" << result.rawMetricChangedEdgeCount << "\n";
                                out << "stableMetricChangedEdgeCount=" << result.stableMetricChangedEdgeCount << "\n";
                                out << "injectedMetricChangedEdgeCount=" << result.injectedMetricChangedEdgeCount << "\n";
                                out << "acceptedByHysteresisCount=" << result.acceptedByHysteresisCount << "\n";
                                out << "suppressedByHysteresisCount=" << result.suppressedByHysteresisCount << "\n";
                                out << "interfaceMetricHashChangedCount=" << result.interfaceMetricHashChangedCount
                                    << "\n";
                                out << "routerLsaMetricHashChangedCount=" << result.routerLsaMetricHashChangedCount
                                    << "\n";
                                out << "lsdbMetricHashChangedCount=" << result.lsdbMetricHashChangedCount
                                    << "\n";
                                out << "l1SpfMetricHashChangedCount=" << result.l1SpfMetricHashChangedCount
                                    << "\n";
                                out << "routingHashChangedCount=" << result.routingHashChangedCount
                                    << "\n";
                                out << "exportedRouteHashChangedCount=" << result.exportedRouteHashChangedCount
                                    << "\n";
                                out << "maxUsedMbps=" << result.maxUsedMbps << "\n";
                                out << "maxStableMetric=" << result.maxStableMetric << "\n";
                                out << "metricUpdateCalled=" << (result.metricUpdateCalled ? "true" : "false") << "\n";
                                out << "changedEdgesSampleCount=" << changedEdgeSamples.size() << "\n";
                                out << "changedEdgesSample=";
                                for (size_t i = 0; i < changedEdgeSamples.size(); ++i)
                                {
                                    const auto& e = changedEdgeSamples[i];
                                    if (i != 0)
                                    {
                                        out << ";";
                                    }
                                    out << "src=" << e.src
                                        << " dst=" << e.dst
                                        << " usedMbps=" << e.usedMbps
                                        << " remainingMbps=" << e.remainingMbps
                                        << " initialMetric=" << e.initialMetric
                                        << " rawMetric=" << e.rawMetric
                                        << " stableMetric=" << e.stableMetric
                                        << " injectedMetric=" << e.injectedMetric;
                                }
                                out << "\n";
                                out << "neighborCountAfter=" << result.neighborCountAfter << "\n";
                                out << "fullNeighborCountAfter=" << result.fullNeighborCountAfter << "\n";
                                out << "beforeRouterCount=" << result.beforeRouterCount << "\n";
                                out << "afterRouterCount=" << result.afterRouterCount << "\n";
                                out << "changedRouterCount=" << result.changedRouterCount << "\n";
                                out << "changedRouterIds=";
                                for (size_t i = 0; i < result.changedRouterIds.size(); ++i)
                                {
                                    if (i != 0)
                                    {
                                        out << ",";
                                    }
                                    out << result.changedRouterIds[i];
                                }
                                out << "\n";
                                out << "interpretation=" << interpretation << "\n";
                            }
                            catch (const std::exception& e)
                            {
                                std::cerr << "<Live OSPF Metric Update Probe> Failed to write results: " << e.what()
                                          << std::endl;
                            }
                        });
}

// 下面这组参数只控制”评估如何统计”，不影响业务转发本身。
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

void
ScheduleOspfNeighborSnapshotLog(const NodeContainer& satellites, double atSeconds, bool logRouterLsaLinkCount)
{
    Simulator::Schedule(Seconds(atSeconds), [satellites, logRouterLsaLinkCount]() {
        uint64_t totalNeighborCount = 0;
        uint64_t totalFullNeighborCount = 0;
        uint64_t totalRouterLsaType1ResolvableLinkCount = 0;
        uint32_t sampledRouters = 0;
        uint32_t sat0RouterLsaType1ResolvableLinkCount = 0;
        bool sat0Captured = false;

        for (uint32_t i = 0; i < satellites.GetN(); ++i)
        {
            Ptr<Node> sat = satellites.Get(i);
            Ptr<OspfApp> app = FindOspfApp(sat);
            if (!sat || !app)
            {
                continue;
            }

            const auto snapshot = app->GetDebugSnapshot();
            totalNeighborCount += snapshot.neighborCount;
            totalFullNeighborCount += snapshot.fullNeighborCount;
            totalRouterLsaType1ResolvableLinkCount += snapshot.routerLsaType1ResolvableLinkCount;
            ++sampledRouters;

            if (sat->GetId() == 0)
            {
                sat0RouterLsaType1ResolvableLinkCount = snapshot.routerLsaType1ResolvableLinkCount;
                sat0Captured = true;
            }
        }

        std::cout << "[OSPFSnapshot] time=" << Simulator::Now().GetSeconds()
                  << " sampledRouters=" << sampledRouters
                  << " neighborCount=" << totalNeighborCount
                  << " fullNeighborCount=" << totalFullNeighborCount;
        const auto ioCounters = MyRoutingProtocol::GetOspfIoCounters();
        std::cout << " ospfRouteOutputCalled=" << ioCounters.ospfRouteOutputCalled
                  << " ospfRouteOutputSuccess=" << ioCounters.ospfRouteOutputSuccess
                  << " ospfRouteOutputFailed=" << ioCounters.ospfRouteOutputFailed
                  << " ospfRouteInputDelivered=" << ioCounters.ospfRouteInputDelivered
                  << " ospfRouteInputDropped=" << ioCounters.ospfRouteInputDropped;
        if (logRouterLsaLinkCount)
        {
            std::cout << " totalRouterLsaType1ResolvableLinkCount="
                      << totalRouterLsaType1ResolvableLinkCount
                      << " sat0RouterLsaType1ResolvableLinkCount="
                      << (sat0Captured ? sat0RouterLsaType1ResolvableLinkCount : 0);
        }
        std::cout << std::endl;
    });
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
    CommandLine cmd;
    double dynamicMetricSampleWindowSeconds = 10.0;
    double ospfMetricBandwidthSensitivityScale = 1.0;
    double ospfMetricChangeHysteresisRatio = 0.10;
    uint32_t ospfMetricChangeHysteresisAbsolute = 2;
    bool keepOspfAliveDuringBusiness = false;
    bool enableMrRsvp = false;
    double mrRsvpStartTime = 31.0;
    double mrRsvpStopTime = -1.0;
    double mrRsvpBandwidth = 200.0;
    uint32_t mrRsvpBaseSessionId = 1000;
    uint32_t mrRsvpGroupId = 1;
    uint32_t mrRsvpPathCount = 2;
    int mrRsvpSrcNode = -1;
    int mrRsvpDstNode = -1;
    uint16_t mrRsvpDataPort = 11001;
    uint16_t mrRsvpControlPort = 10000;
    bool mrRsvpEnableDataFlow = false;
    bool mrRsvpInstallApps = true;
    bool mrRsvpStrictAppInstall = false;
    double highPriorityRsvpBandwidthKbps = 500.0;
    double highPriorityRsvpReceiverDrainSeconds = 5.0; // 高优先级MR-RSVP接收端额外保留时间，用于排空在途副本和设备层队列
    uint32_t highPriorityRsvpSessionBase = 100000;
    uint16_t highPriorityRsvpControlPortBase = 10000;
    uint16_t highPriorityRsvpDataPortBase = 11000;
    uint32_t highPriorityRsvpGroupBase = 1;
    uint32_t normalUdpPacketSizeBytes = 200;
    double normalUdpRateScale = 0.1; // 普通UDP业务速率缩放系数，调试默认降为10%
    double normalUdpRateCapMbps = 1.0; // 普通UDP单流速率上限Mbps，小于等于0表示不限制
    double normalUdpReceiverDrainSeconds = 5.0; // 普通UDP接收端额外保留时间，避免业务停止边界在途包被误判为丢包
    uint32_t highPriorityRsvpPacketSizeBytes = 200;
    double simulateEndOverrideSeconds = -1.0; // 命令行覆盖业务阶段持续时间，小于0表示使用配置文件中的simulate_end
    uint32_t totalBusinessCountOverride = 0; // 0表示使用配置文件中的numBusinesses
    cmd.AddValue("dynamicMetricSampleWindowSeconds",
                 "Window seconds for directed ISL metric sampling",
                 dynamicMetricSampleWindowSeconds);
    cmd.AddValue("ospfMetricBandwidthSensitivityScale",
                 "Scale factor applied to bandwidth penalty in dynamic OSPF metric preview",
                 ospfMetricBandwidthSensitivityScale);
    cmd.AddValue("ospfMetricChangeHysteresisRatio",
                 "Relative hysteresis threshold for accepting dynamic metric changes",
                 ospfMetricChangeHysteresisRatio);
    cmd.AddValue("ospfMetricChangeHysteresisAbsolute",
                 "Absolute hysteresis threshold for accepting dynamic metric changes",
                 ospfMetricChangeHysteresisAbsolute);
    cmd.AddValue("keepOspfAliveDuringBusiness",
                 "Keep OSPF apps running during the whole business stage",
                 keepOspfAliveDuringBusiness);
    cmd.AddValue("enableMrRsvp", "Enable MR-RSVP integration block", enableMrRsvp);
    cmd.AddValue("mrRsvpStartTime",
                 "MR-RSVP install/start time; must be later than OSPF warmup",
                 mrRsvpStartTime);
    cmd.AddValue("mrRsvpStopTime",
                 "MR-RSVP stop time; negative means business end",
                 mrRsvpStopTime);
    cmd.AddValue("mrRsvpBandwidth",
                 "Requested MR-RSVP bandwidth in Kbps",
                 mrRsvpBandwidth);
    cmd.AddValue("mrRsvpBaseSessionId",
                 "Base MR-RSVP session id",
                 mrRsvpBaseSessionId);
    cmd.AddValue("mrRsvpGroupId", "MR-RSVP group id", mrRsvpGroupId);
    cmd.AddValue("mrRsvpPathCount", "Requested MR-RSVP path count", mrRsvpPathCount);
    cmd.AddValue("mrRsvpSrcNode", "Preferred MR-RSVP source satellite node id", mrRsvpSrcNode);
    cmd.AddValue("mrRsvpDstNode", "Preferred MR-RSVP destination satellite node id", mrRsvpDstNode);
    cmd.AddValue("mrRsvpDataPort", "MR-RSVP receiver data port", mrRsvpDataPort);
    cmd.AddValue("mrRsvpControlPort", "MR-RSVP control port", mrRsvpControlPort);
    cmd.AddValue("mrRsvpEnableDataFlow",
                 "Enable MR-RSVP tagged UDP data flow in addition to signaling",
                 mrRsvpEnableDataFlow);
    cmd.AddValue("mrRsvpInstallApps",
                 "Install RsvpApp/RsvpSessionQueueDisc/RsvpMrUdpReceiver; false means BuildMrPaths-only",
                 mrRsvpInstallApps);
    cmd.AddValue("mrRsvpStrictAppInstall",
                 "If true, app install failure is fatal; if false, fallback to BuildMrPaths-only",
                 mrRsvpStrictAppInstall);
    cmd.AddValue("highPriorityRsvpBandwidthKbps",
                 "High priority MR-RSVP reserved bandwidth in Kbps, default 5000 Kbps",
                 highPriorityRsvpBandwidthKbps);
    cmd.AddValue("highPriorityRsvpReceiverDrainSeconds",
                 "高优先级MR-RSVP接收端额外保留时间 highPriorityRsvpReceiverDrainSeconds，单位秒，用于排空在途副本和设备层队列",
                 highPriorityRsvpReceiverDrainSeconds);
    cmd.AddValue("highPriorityRsvpSessionBase",
                 "Base RSVP session id for high priority MR-RSVP flows",
                 highPriorityRsvpSessionBase);
    cmd.AddValue("highPriorityRsvpControlPortBase",
                 "Base control UDP port for high priority MR-RSVP flows",
                 highPriorityRsvpControlPortBase);
    cmd.AddValue("highPriorityRsvpDataPortBase",
                 "Base data receiver UDP port for high priority MR-RSVP flows",
                 highPriorityRsvpDataPortBase);
    cmd.AddValue("highPriorityRsvpGroupBase",
                 "Base MR-RSVP group id for high priority flows",
                 highPriorityRsvpGroupBase);
    cmd.AddValue("normalUdpPacketSizeBytes",
                 "Packet size for normal MyUdpClient flows",
                 normalUdpPacketSizeBytes);
    cmd.AddValue("normalUdpRateScale",
                 "普通UDP业务速率缩放系数 normalUdpRateScale，例如0.1表示使用原速率的10%",
                 normalUdpRateScale);
    cmd.AddValue("normalUdpRateCapMbps",
                 "普通UDP单流速率上限 normalUdpRateCapMbps，单位Mbps；小于等于0表示不限制",
                 normalUdpRateCapMbps);
    cmd.AddValue("normalUdpReceiverDrainSeconds",
                 "普通UDP接收端额外保留时间 normalUdpReceiverDrainSeconds，单位秒，用于接收业务停止边界附近的在途包",
                 normalUdpReceiverDrainSeconds);
    cmd.AddValue("highPriorityRsvpPacketSizeBytes",
                 "Packet size for high priority RsvpTaggedUdpClient flows",
                 highPriorityRsvpPacketSizeBytes);
    cmd.AddValue("totalBusinessCount",
                 "业务总数 totalBusinessCount。0表示使用配置文件中的numBusinesses",
                 totalBusinessCountOverride);
    cmd.AddValue("simulateEndSeconds",
                 "业务阶段持续时间 simulate_end，单位秒；小于0表示使用配置文件中的simulate_end",
                 simulateEndOverrideSeconds);
    bool enableLiveOspfMetricUpdateProbe = false;
    cmd.AddValue("enableLiveOspfMetricUpdateProbe",
                 "Enable live OSPF metric update probe during business phase",
                 enableLiveOspfMetricUpdateProbe);
    double liveOspfMetricProbeSettleSeconds = 5.0;
    cmd.AddValue("liveOspfMetricProbeSettleSeconds",
                 "Settle seconds after metric update before checking ExportRoutes",
                 liveOspfMetricProbeSettleSeconds);
    double liveOspfMetricProbeWindowSeconds = 10.0;
    cmd.AddValue("liveOspfMetricProbeWindowSeconds",
                 "Window seconds for collecting ISL bandwidth statistics",
                 liveOspfMetricProbeWindowSeconds);
    cmd.Parse(argc, argv);

    // 新业务模型：高优先级业务全部走 MR-RSVP，普通业务走 MyUdpClient/MyUdpServer。
    enableMrRsvp = true;
    mrRsvpEnableDataFlow = true;
    mrRsvpInstallApps = true;
    keepOspfAliveDuringBusiness = true;

    if (mrRsvpPathCount == 0)
    {
        mrRsvpPathCount = 1;
    }
    if (mrRsvpPathCount > 3)
    {
        std::cout << "WARN: MR-RSVP pathCount>3, clamp to 3" << std::endl;
        mrRsvpPathCount = 3;
    }

    if (enableLiveOspfMetricUpdateProbe)
    {
        keepOspfAliveDuringBusiness = true;
        std::cout << "Live OSPF metric update probe enabled: automatically setting keepOspfAliveDuringBusiness=true"
                  << std::endl;
    }

    // Create results folder
    std::filesystem::path dirName = "results/single_DGM300-ospf-mr-rsvp";

    try
        {
        std::filesystem::create_directories (dirName);
        }
    catch (const std::filesystem::filesystem_error &e)
        {
        std::cerr << "Error: " << e.what () << std::endl;
        }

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

    if (simulateEndOverrideSeconds >= 0.0)
    {
        std::cout << "仿真业务阶段时长覆盖：配置文件业务阶段时长 simulate_end=" << simulate_end
                  << "，命令行覆盖业务阶段时长 simulateEndOverrideSeconds="
                  << simulateEndOverrideSeconds << std::endl;
        simulate_end = simulateEndOverrideSeconds;
    }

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

    // 高优先级 MR-RSVP 全局时间设置：业务模型现在按每条高优先级业务单独安装 RSVP session。
    if (mrRsvpStartTime < ospfWarmupSeconds)
    {
        std::cerr << "高优先级MR-RSVP启动时间 mrRsvpStartTime=" << mrRsvpStartTime
                  << " 早于OSPF预热结束时间 ospfWarmupSeconds=" << ospfWarmupSeconds
                  << "，自动调整为 " << (ospfWarmupSeconds + 1.0) << std::endl;
        mrRsvpStartTime = ospfWarmupSeconds + 1.0;
    }

    if (mrRsvpStopTime < 0)
    {
        mrRsvpStopTime = businessStartOffsetSeconds + std::max(1.0, simulate_end);
    }



    /******* 创建业务 *******/
    BusinessManagerHelper bm;
    std::vector<BusinessExt> businessesExt;
    std::unordered_map<int, std::vector<int>> routingFilePaths;

    const uint32_t totalBusinessCount =
        totalBusinessCountOverride == 0 ? numBusinesses : totalBusinessCountOverride;

    if (totalBusinessCount == 0)
    {
        std::cerr << "业务总数 totalBusinessCount=0，无法创建业务。请检查配置文件中的numBusinesses或命令行参数--totalBusinessCount。"
                  << std::endl;
        return 1;
    }

    std::cout << "业务总数设置：配置文件业务数 numBusinesses=" << numBusinesses
              << "，命令行覆盖业务数 totalBusinessCountOverride=" << totalBusinessCountOverride
              << "，实际创建业务数 totalBusinessCount=" << totalBusinessCount << std::endl;
    const uint16_t businessPort = 9;
    const uint32_t satelliteCount = satellites.GetN();
    const uint32_t userCount = users.GetN();
    const uint32_t gatewayCount = gateways.GetN();

    if (satelliteCount == 0 || gatewayCount == 0)
    {
        std::cerr << "无法创建业务: satelliteCount=" << satelliteCount
                << " gatewayCount=" << gatewayCount << std::endl;
        return 1;
    }

    businessesExt.reserve(totalBusinessCount);
    std::vector<std::pair<double, double>> businessWindows;
    businessWindows.reserve(totalBusinessCount);

    const uint32_t gatewayStartIndex = satelliteCount + userCount;
    const double businessStopTime = businessStartOffsetSeconds + std::max(1.0, simulate_end);

    // 业务大类比例：高优先级 : QoS保障 : 尽力而为 = 1 : 2 : 7
    const uint32_t highPriorityCount = totalBusinessCount/10;   // 10% 高优先级
    const uint32_t qosGuaranteedCount = totalBusinessCount/5;   // 20% QoS保障
    const uint32_t bestEffortCount = totalBusinessCount - highPriorityCount - qosGuaranteedCount;       // 70% 尽力而为

    uint32_t highCreated = 0;
    uint32_t qosCreated = 0;
    uint32_t bestCreated = 0;

    for (uint32_t i = 0; i < totalBusinessCount; ++i)
    {
        const int sourceSatelliteIndex = static_cast<int>(i % satelliteCount);
        const int destinationGatewayIndex =
            static_cast<int>(gatewayStartIndex + (i % gatewayCount));

        BusinessMajorType majorType = BestEffort;
        QoSBusinessSubtype subtype = Command;
        int qosLevel = 0;
        double requiredBandwidthMbps = 1.0;
        double weight = 1.0;

        if (highCreated < highPriorityCount)
        {
            majorType = HighPriority;
            subtype = Command;
            qosLevel = 0;

            // 高优先级业务：建议先用 50 Mbps，和你当前实验保持一致
            requiredBandwidthMbps = 50.0;
            weight = 20.0;

            ++highCreated;
        }
        else if (qosCreated < qosGuaranteedCount)
        {
            majorType = QoSGuaranteed;
            qosLevel = 1 + static_cast<int>(qosCreated % 6);
            weight = 10.0;

            // QoS保障业务子类型轮换
            switch (qosCreated % 5)
            {
            case 0:
                subtype = Command;
                requiredBandwidthMbps = 2.0;
                break;
            case 1:
                subtype = File;
                requiredBandwidthMbps = 15.0;
                break;
            case 2:
                subtype = Streaming;
                requiredBandwidthMbps = 15.0;
                break;
            case 3:
                subtype = Interactive;
                requiredBandwidthMbps = 5.0;
                break;
            case 4:
            default:
                subtype = RemoteControl;
                requiredBandwidthMbps = 0.1;
                break;
            }

            ++qosCreated;
        }
        else
        {
            majorType = BestEffort;
            subtype = Command;
            qosLevel = 0;

            // 尽力而为业务：建议先用低带宽，避免事件量过大
            requiredBandwidthMbps = 1.0;
            weight = 1.0;

            ++bestCreated;
        }

        BusinessExt businessItem = {
            static_cast<int>(i),              // FlowID
            static_cast<int>(i),              // BusinessID
            sourceSatelliteIndex,             // 源节点：卫星
            destinationGatewayIndex,          // 目的节点：信关站
            requiredBandwidthMbps,            // RequiredBandwidth Mbps
            weight,                           // Weight
            0.0,                              // UplinkRatio
            0.0,                              // DownlinkRatio
            UserToGateway,                    // Type
            majorType,                        // MajorType
            qosLevel,                         // QoSLevel
            subtype,                          // Subtype
            -1                                // PairID
        };

        businessesExt.push_back(businessItem);
        businessWindows.emplace_back(businessStartOffsetSeconds, businessStopTime);
    }

    //bm.PrintBusinessList(businessesExt);
    bm.PrintBusinessStatistics(businessesExt);

    std::cout << "普通UDP速率参数：普通UDP速率缩放系数 normalUdpRateScale=" << normalUdpRateScale
              << "，普通UDP单流速率上限Mbps normalUdpRateCapMbps=" << normalUdpRateCapMbps
              << "，普通UDP包大小字节 normalUdpPacketSizeBytes=" << normalUdpPacketSizeBytes
              << "，高优先级MR-RSVP预留带宽Kbps highPriorityRsvpBandwidthKbps="
              << highPriorityRsvpBandwidthKbps
              << "，高优先级MR-RSVP包大小字节 highPriorityRsvpPacketSizeBytes="
              << highPriorityRsvpPacketSizeBytes << std::endl;

    MixedBusinessApps mixedApps = InstallMixedBusinessApplications(businessesExt,
                                                                businessWindows,
                                                                allNodes,
                                                                businessPort,
                                                                highPriorityRsvpSessionBase,
                                                                highPriorityRsvpControlPortBase,
                                                                highPriorityRsvpDataPortBase,
                                                                highPriorityRsvpGroupBase,
                                                                mrRsvpPathCount,
                                                                highPriorityRsvpBandwidthKbps,
                                                                normalUdpRateScale,
                                                                normalUdpRateCapMbps,
                                                                normalUdpReceiverDrainSeconds,
                                                                normalUdpPacketSizeBytes,
                                                                highPriorityRsvpPacketSizeBytes);
    ApplicationContainer serverApps = mixedApps.normalServerApps;
    ApplicationContainer clientApps = mixedApps.normalClientApps;

    std::cout << "已创建业务：业务总数 businessesExt.size=" << businessesExt.size()
              << "，高优先级业务 highCreated=" << highCreated
              << "，QoS保障业务 qosCreated=" << qosCreated
              << "，尽力而为业务 bestCreated=" << bestCreated
              << "，普通UDP应用数量 normalUdpClientApps=" << clientApps.GetN()
              << "，高优先级MR-RSVP待安装业务数量 highPriorityFlows="
              << mixedApps.highPriorityFlows.size()
              << "，业务发送窗口 businessStartOffsetSeconds=" << businessStartOffsetSeconds
              << "s - businessStopTime=" << businessStopTime << "s" << std::endl;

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

    // RSVP/MR-RSVP QoS state and queue discs must be ready before the first
    // Simulator::Run(), because OSPF and later MR-RSVP control packets use
    // these graph_init/participatingIfs links during warmup and at 30s.
    Ptr<RsvpQosState> rsvpQosState = CreateObject<RsvpQosState>();
    NetDeviceContainer rsvpOspfQdiscDevices =
        CollectParticipatingIpv4NetDevices(satellites, participatingIfs);
    const uint32_t installedOspfRsvpQdiscs =
        InstallRsvpSessionQueueDiscs(rsvpOspfQdiscDevices,
                                     rsvpQosState,
                                     "single-dgm300-mr-rsvp-ospf-links");
    std::cout << "[MR-RSVP-QDISC-SETUP] Installed " << installedOspfRsvpQdiscs
              << " RsvpSessionQueueDisc instances on graph_init/OSPF participating links before warmup"
              << std::endl;

    StaticRoutingProbe staticBeforeMyRouting = ProbeStaticRoutingAvailability(satellites);
    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(1.0)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(4.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(1.0)));

    OspfDynamicMetricParams ospfMetricParams;
    ospfMetricParams.delayWeight = 0.5;
    ospfMetricParams.bandwidthWeight = 0.5;
    ospfMetricParams.minMetric = 1;
    ospfMetricParams.maxMetric = 1000;
    ospfMetricParams.nonSatMetric = 1000;
    ospfMetricParams.defaultCapacityBps = 1e9;
    ospfMetricParams.minDelayMs = 0.0;
    ospfMetricParams.maxDelayMs = 50.0;
    ospfMetricParams.metricChangeHysteresisRatio = ospfMetricChangeHysteresisRatio;
    ospfMetricParams.metricChangeHysteresisAbsolute = ospfMetricChangeHysteresisAbsolute;
    ospfMetricParams.bandwidthSensitivityScale = ospfMetricBandwidthSensitivityScale;
    ospfMetricParams.dumpMetricDetails = true;

    OspfApp::MetricsAdjList metrics =
        BuildSatelliteMetricsFromDelayAndResidualBandwidth(satellites,
                                                           graph_init,
                                                           physicalNeighborProbe,
                                                           ospfMetricParams,
                                                           dirName /
                                                               "ospf_initial_dynamic_metrics.txt");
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
    const double ospfStopSeconds =
        keepOspfAliveDuringBusiness
            ? businessStartOffsetSeconds + simulate_end + 20.0
            : ospfWarmupSeconds;
    const std::filesystem::path ospfNeighborDebugPath =
        dirName / "ospf_neighbor_debug_nodes.txt";
    {
        std::ofstream clearNeighborDebug(ospfNeighborDebugPath, std::ios::out | std::ios::trunc);
        (void)clearNeighborDebug;
    }
    auto dumpNeighborDebugForNodes = [&satellites, &ospfNeighborDebugPath](
                                         const std::set<uint32_t>& nodeIds,
                                         const std::string& tag) {
        for (uint32_t nodeId : nodeIds)
        {
            if (nodeId >= satellites.GetN())
            {
                continue;
            }
            Ptr<OspfApp> app = FindOspfApp(satellites.Get(nodeId));
            if (!app)
            {
                continue;
            }
            app->DumpNeighborDebug(ospfNeighborDebugPath.string(), tag);
        }
    };
    const std::set<uint32_t> baseNeighborDebugNodes{0, 15, 250};
    Simulator::Schedule(Seconds(std::max(1.0, ospfWarmupSeconds - 1.0)),
                        [dumpNeighborDebugForNodes, baseNeighborDebugNodes]() {
                            dumpNeighborDebugForNodes(baseNeighborDebugNodes, "warmup_before_stop");
                        });
    ScheduleOspfNeighborSnapshotLog(satellites, 29.0, false);
    ScheduleOspfNeighborSnapshotLog(satellites, 40.0, true);
    ScheduleOspfNeighborSnapshotLog(satellites, 50.0, false);
    ospfApps.Start(Seconds(1.0));
    ospfApps.Stop(Seconds(ospfStopSeconds));

    // 高优先级 MR-RSVP 应用不在OSPF预热前安装；
    // 它们会在OSPF初始收敛完成后，按每条高优先级业务调用 InstallHighPriorityMrRsvpApplications()。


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

    if (enableLiveOspfMetricUpdateProbe)
    {
        const double probeStartTime = businessStartOffsetSeconds + liveOspfMetricProbeWindowSeconds;
        Simulator::Schedule(Seconds(probeStartTime),
                            [&satellites,
                             &graph_init,
                             &ospfApps,
                             &physicalNeighborProbe,
                             &ospfMetricParams,
                             &islTrace,
                             &dirName,
                             &liveOspfMetricProbeWindowSeconds,
                             &liveOspfMetricProbeSettleSeconds]() {
                                RunLiveOspfMetricUpdateProbe(satellites,
                                                             graph_init,
                                                             ospfApps,
                                                             physicalNeighborProbe,
                                                             ospfMetricParams,
                                                             islTrace,
                                                             dirName,
                                                             liveOspfMetricProbeWindowSeconds,
                                                             liveOspfMetricProbeSettleSeconds);
                            });
        std::cout << "<Live OSPF Metric Update Probe> Scheduled to run at " << probeStartTime << "s"
                  << std::endl;
    }

    // 原 StatisticsCollector/NetworkCapacity/NetworkComplexity/NetworkElasticity 统计接口已删除。
    // 本程序只在仿真结束后输出普通UDP、高优先级MR-RSVP和整体业务的丢包率与发送侧时延相关数据。
    printtime();

    Simulator::Schedule(Seconds(businessStartOffsetSeconds), []() {
        std::cout << "开始发包" << std::endl;
    });
    Simulator::Schedule(Seconds(businessStartOffsetSeconds + simulate_end), []() {
        std::cout << "结束发包" << std::endl;
    });

    Simulator::Stop(Seconds(ospfWarmupSeconds));
    Simulator::Run();

    // ===== 高优先级 MR-RSVP 应用安装与路径表安装 =====
    InstallHighPriorityMrRsvpApplications(mixedApps,
                                          allNodes,
                                          rsvpQosState,
                                          mrRsvpStartTime,
                                          mrRsvpStopTime,
                                          highPriorityRsvpReceiverDrainSeconds,
                                          dirName / "high_priority_mr_rsvp_install_summary.txt");
    // ===== 高优先级 MR-RSVP 安装结束 =====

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
    const uint32_t installedSwitchRsvpQdiscs =
        InstallRsvpSessionQueueDiscs(switches,
                                     rsvpQosState,
                                     "single-dgm300-mr-rsvp-switches");
    std::cout << "[MR-RSVP-QDISC-SETUP] Installed " << installedSwitchRsvpQdiscs
              << " RsvpSessionQueueDisc instances on switch devices after InitializeSwitch"
              << std::endl;
    const auto gatewayAttachments = BuildGatewayAttachmentInfo(gateways, GatewayToSatelliteMap);
    const auto fullFibResult = BuildFullSatelliteFibFromBridgeTable(
        satellites, gateways, bridgeTable, GatewayToSatelliteMap, gatewayAttachments);
    InstallFullSatelliteFib(switches, satellites.GetN(), fullFibResult.satelliteFlowtables);
    noccMgr.SetRoutingProtocol(satellites, users, gateways, nocc);
    dumpNeighborDebugForNodes(baseNeighborDebugNodes, "after_warmup_before_probe");
    InstallDirectedIslTrafficMonitor(satellites,
                                     graph_init,
                                     physicalNeighborProbe,
                                     ospfMetricParams,
                                     dirName / "ospf_directed_isl_monitor_index.txt");
    Simulator::Schedule(Seconds(dynamicMetricSampleWindowSeconds), [=]() {
        ScheduleDirectedIslMetricSamplingAndPreview(satellites,
                                                    graph_init,
                                                    physicalNeighborProbe,
                                                    dirName /
                                                        "ospf_dynamic_metric_samples.txt",
                                                    dirName /
                                                        "ospf_dynamic_metric_preview.txt",
                                                    ospfMetricParams,
                                                    dynamicMetricSampleWindowSeconds,
                                                    false,
                                                    false);
    });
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

    Simulator::Stop(Seconds(businessStartOffsetSeconds + simulate_end + 20.0));
    Simulator::Run();

    std::cout << "仿真结束" << std::endl;

    TwoClassTrafficStats twoClassStats;
    twoClassStats.normalUdp = CollectNormalUdpStats(mixedApps.normalUdpFlows);
    twoClassStats.highPriorityRsvp = CollectHighPriorityRsvpStats(mixedApps.highPriorityFlows);
    twoClassStats.overall = BuildOverallStats(twoClassStats.normalUdp, twoClassStats.highPriorityRsvp);
    WriteTwoClassTrafficStats(dirName / "two_class_traffic_stats.txt", twoClassStats);
    WriteHighPriorityMrRsvpQosDiagnosis(dirName / "high_priority_mr_rsvp_qos_diagnosis.txt",
                                              mixedApps.highPriorityFlows,
                                              rsvpQosState);

    std::cout << "[普通UDP业务统计] 发送包数量 txPackets=" << twoClassStats.normalUdp.txPackets
              << "，接收包数量 rxPackets=" << twoClassStats.normalUdp.rxPackets
              << "，丢失包数量 lostPackets=" << twoClassStats.normalUdp.lostPackets
              << "，丢包率 lossRate=" << twoClassStats.normalUdp.lossRate
              << "，平均计划发送间隔毫秒 avgPlannedSendIntervalMs="
              << twoClassStats.normalUdp.avgPlannedSendIntervalMs << std::endl;

    std::cout << "[高优先级MR-RSVP业务统计] 原始发送包数量 originalTxPackets="
              << twoClassStats.highPriorityRsvp.originalTxPackets
              << "，去重后接收包数量 uniqueRxPackets=" << twoClassStats.highPriorityRsvp.uniqueRxPackets
              << "，丢失包数量 lostPackets=" << twoClassStats.highPriorityRsvp.lostPackets
              << "，丢包率 lossRate=" << twoClassStats.highPriorityRsvp.lossRate
              << "，副本发送包数量 replicaTxPackets=" << twoClassStats.highPriorityRsvp.replicaTxPackets
              << "，副本总接收包数量 totalReplicaRxPackets="
              << twoClassStats.highPriorityRsvp.totalReplicaRxPackets
              << "，重复包比例 duplicateRatio=" << twoClassStats.highPriorityRsvp.duplicateRatio
              << "，平均计划发送间隔毫秒 avgPlannedSendIntervalMs="
              << twoClassStats.highPriorityRsvp.avgPlannedSendIntervalMs << std::endl;

    std::cout << "[整体业务统计] 发送包数量 txPackets=" << twoClassStats.overall.txPackets
              << "，接收包数量 rxPackets=" << twoClassStats.overall.rxPackets
              << "，丢失包数量 lostPackets=" << twoClassStats.overall.lostPackets
              << "，丢包率 lossRate=" << twoClassStats.overall.lossRate
              << "，平均计划发送间隔毫秒 avgPlannedSendIntervalMs="
              << twoClassStats.overall.avgPlannedSendIntervalMs << std::endl;

    std::ofstream file("gsl_count.txt");

    // ===== 高优先级 MR-RSVP 接收与副本统计已写入 two_class_traffic_stats.txt =====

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
