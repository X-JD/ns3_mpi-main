/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-hop-by-hop-qos-example.cc
 * \brief RSVP over OSPF 的 protected hop-by-hop 数据面原型实验。
 *
 * 实验目的：
 * - 在 4 节点与 fullGround300 场景中验证 protected tagged flow 的逐跳转发；
 * - 验证控制面预留与应用层 forwarder 的联动（建链、转发、teardown 清理）。
 *
 * 模式语义：
 * - smoke：强调功能闭环与稳定回归；并发 smoke 可能将 effective offered 限制到 reserved；
 * - stress：保留 offered>reserved，用于过载观察；bounded stress 当前主要验证状态稳定性。
 *
 * 关键边界：
 * - 本例数据面基于应用层 RsvpQosForwarder，不是 QueueDisc/TrafficControl/NetDevice 层；
 * - concurrent smoke 不等价于大规模性能上限测试；
 * - bounded stress 不应被表述为吞吐达标证明。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpOspfHopByHopQosExample");

using MetricsAdjList = OspfApp::MetricsAdjList;

namespace
{

static uint32_t
GridIndex(uint32_t row, uint32_t col, uint32_t gridWidth)
{
    return row * gridWidth + col;
}

static bool
IsValidNextHop(Ipv4Address address)
{
    static const Ipv4Address zero("0.0.0.0");
    return address != Ipv4Address::GetAny() && address != zero;
}

static std::string
PathToString(const std::vector<uint32_t>& pathNodes, bool printAllNodes)
{
    if (pathNodes.empty())
    {
        return "(empty)";
    }

    std::ostringstream oss;
    if (printAllNodes || pathNodes.size() <= 24)
    {
        for (uint32_t i = 0; i < pathNodes.size(); ++i)
        {
            if (i > 0)
            {
                oss << " -> ";
            }
            oss << pathNodes[i];
        }
        return oss.str();
    }

    for (uint32_t i = 0; i < 10; ++i)
    {
        if (i > 0)
        {
            oss << " -> ";
        }
        oss << pathNodes[i];
    }

    oss << " -> ... -> ";

    for (uint32_t i = pathNodes.size() - 10; i < pathNodes.size(); ++i)
    {
        if (i > pathNodes.size() - 10)
        {
            oss << " -> ";
        }
        oss << pathNodes[i];
    }

    return oss.str();
}

static Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
{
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

static void
BuildLinearTopology(NodeContainer nodes,
                    PointToPointHelper& p2p,
                    NetDeviceContainer& devices,
                    MetricsAdjList& metrics)
{
    for (uint32_t i = 0; i + 1 < nodes.GetN(); ++i)
    {
        devices.Add(p2p.Install(nodes.Get(i), nodes.Get(i + 1)));
        SetSymmetricMetric(&metrics, i, i + 1, 100);
    }
}

static void
BuildGroundGridTopology(NodeContainer nodes,
                        uint32_t gridWidth,
                        uint32_t gridHeight,
                        PointToPointHelper& p2p,
                        NetDeviceContainer& devices,
                        MetricsAdjList& metrics)
{
    for (uint32_t col = 0; col < gridWidth; ++col)
    {
        uint32_t i = GridIndex(0, col, gridWidth);
        uint32_t j = GridIndex(0, (col + 1) % gridWidth, gridWidth);
        devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
        SetSymmetricMetric(&metrics, i, j, 100);
    }

    for (uint32_t row = 0; row < gridHeight; ++row)
    {
        for (uint32_t col = 0; col < gridWidth; ++col)
        {
            uint32_t i = GridIndex(row, col, gridWidth);
            uint32_t j = GridIndex((row + 1) % gridHeight, col, gridWidth);
            devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
            SetSymmetricMetric(&metrics, i, j, 100);
        }
    }
}

static void
ApplyPreferGroundPathMetrics(MetricsAdjList& metrics, uint32_t gridWidth, uint32_t gridHeight)
{
    if (gridWidth == 20 && gridHeight == 15)
    {
        const std::vector<uint32_t> preferredPath = {0,   1,   2,   3,   4,   5,   6,   7,   8,
                                                     9,   10,  11,  12,  13,  14,  29,  44,  59,
                                                     74,  89,  104, 119, 134, 149, 164, 179, 194,
                                                     209, 224, 239, 254, 269, 284, 299};
        for (uint32_t i = 0; i + 1 < preferredPath.size(); ++i)
        {
            SetSymmetricMetric(&metrics, preferredPath[i], preferredPath[i + 1], 1);
        }
        return;
    }

    if (gridHeight == 0 || gridWidth == 0)
    {
        return;
    }

    const uint32_t receiverCol = gridWidth - 1;
    const uint32_t receiverRow = gridHeight - 1;

    for (uint32_t col = 0; col < receiverCol; ++col)
    {
        uint32_t i = GridIndex(0, col, gridWidth);
        uint32_t j = GridIndex(0, col + 1, gridWidth);
        SetSymmetricMetric(&metrics, i, j, 1);
    }

    for (uint32_t row = 0; row < receiverRow; ++row)
    {
        uint32_t i = GridIndex(row, receiverCol, gridWidth);
        uint32_t j = GridIndex(row + 1, receiverCol, gridWidth);
        SetSymmetricMetric(&metrics, i, j, 1);
    }
}

static void
AssignPointToPointIpv4(NetDeviceContainer devices)
{
    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.1.0.0", "255.255.255.252");

    for (uint32_t i = 0; i + 1 < devices.GetN(); i += 2)
    {
        NetDeviceContainer link;
        link.Add(devices.Get(i));
        link.Add(devices.Get(i + 1));
        ipv4.Assign(link);
        ipv4.NewNetwork();
    }
}

static void
CollectNodeAddressMaps(const NodeContainer& nodes,
                       std::vector<Ipv4Address>* nodePrimaryAddresses,
                       std::map<Ipv4Address, uint32_t>* addressToNodeIndex)
{
    nodePrimaryAddresses->assign(nodes.GetN(), Ipv4Address::GetAny());
    addressToNodeIndex->clear();

    for (uint32_t nodeId = 0; nodeId < nodes.GetN(); ++nodeId)
    {
        Ptr<Ipv4> ipv4 = nodes.Get(nodeId)->GetObject<Ipv4>();
        if (!ipv4)
        {
            continue;
        }

        for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
            const uint32_t nAddresses = ipv4->GetNAddresses(ifIndex);
            for (uint32_t addrIndex = 0; addrIndex < nAddresses; ++addrIndex)
            {
                const Ipv4Address local = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
                if (local == Ipv4Address::GetAny() || local == Ipv4Address::GetLoopback())
                {
                    continue;
                }

                (*addressToNodeIndex)[local] = nodeId;
                if ((*nodePrimaryAddresses)[nodeId] == Ipv4Address::GetAny())
                {
                    (*nodePrimaryAddresses)[nodeId] = local;
                }
            }
        }
    }
}

struct OspfHopDecision
{
    uint32_t nodeIndex = 0;
    RsvpRouteProvider::RouteResult route;
    bool nextNodeResolved = false;
    uint32_t nextNodeIndex = std::numeric_limits<uint32_t>::max();
};

struct OspfPathTraceResult
{
    bool found = false;
    bool loopDetected = false;
    bool exceededMaxHops = false;
    std::string stopReason;
    std::vector<uint32_t> pathNodes;
    std::vector<OspfHopDecision> hopDecisions;
};

static OspfPathTraceResult
TraceOspfPath(const std::vector<Ptr<OspfRsvpRouteProvider>>& providers,
              uint32_t senderIndex,
              uint32_t receiverIndex,
              Ipv4Address receiverAddress,
              const std::map<Ipv4Address, uint32_t>& addressToNodeIndex,
              uint32_t maxHops)
{
    OspfPathTraceResult trace;

    if (senderIndex >= providers.size() || receiverIndex >= providers.size())
    {
        trace.stopReason = "sender/receiver index is out of range";
        return trace;
    }

    std::set<uint32_t> visited;
    uint32_t current = senderIndex;
    trace.pathNodes.push_back(current);
    visited.insert(current);

    for (uint32_t hop = 0; hop < maxHops; ++hop)
    {
        if (current == receiverIndex)
        {
            trace.found = true;
            trace.stopReason = "reached receiver";
            break;
        }

        Ptr<OspfRsvpRouteProvider> provider = providers[current];
        if (!provider)
        {
            trace.stopReason = "provider missing at node " + std::to_string(current);
            break;
        }

        OspfHopDecision decision;
        decision.nodeIndex = current;
        decision.route = provider->Lookup(receiverAddress);

        trace.hopDecisions.push_back(decision);

        if (!decision.route.found)
        {
            trace.stopReason = "route lookup miss at node " + std::to_string(current);
            break;
        }

        if (!IsValidNextHop(decision.route.nextHop))
        {
            trace.stopReason = "invalid nextHop at node " + std::to_string(current);
            break;
        }

        auto it = addressToNodeIndex.find(decision.route.nextHop);
        if (it == addressToNodeIndex.end())
        {
            std::ostringstream oss;
            oss << decision.route.nextHop;
            trace.stopReason = "nextHop " + oss.str() + " cannot be mapped at node " +
                               std::to_string(current);
            break;
        }

        const uint32_t nextNode = it->second;
        trace.hopDecisions.back().nextNodeResolved = true;
        trace.hopDecisions.back().nextNodeIndex = nextNode;

        if (visited.find(nextNode) != visited.end())
        {
            trace.pathNodes.push_back(nextNode);
            trace.loopDetected = true;
            trace.stopReason = "OSPF path loop detected at node " + std::to_string(nextNode);
            break;
        }

        trace.pathNodes.push_back(nextNode);
        visited.insert(nextNode);
        current = nextNode;

        if (current == receiverIndex)
        {
            trace.found = true;
            trace.stopReason = "reached receiver";
            break;
        }
    }

    if (!trace.found && trace.stopReason.empty())
    {
        trace.exceededMaxHops = true;
        trace.stopReason = "exceeded maxHops";
    }

    return trace;
}

static std::set<uint32_t>
BuildPathRouterSet(const std::vector<uint32_t>& tracedPath, uint32_t senderIndex, uint32_t receiverIndex)
{
    std::set<uint32_t> routers;
    for (uint32_t node : tracedPath)
    {
        if (node != senderIndex && node != receiverIndex)
        {
            routers.insert(node);
        }
    }
    return routers;
}

static std::vector<uint32_t>
SelectDumpNodes(uint32_t nodeCount,
                bool fullGround300,
                uint32_t senderIndex,
                uint32_t receiverIndex,
                const std::vector<uint32_t>& pathNodes,
                bool dumpAllPathNodes)
{
    std::set<uint32_t> selected;
    selected.insert(senderIndex);
    selected.insert(receiverIndex);

    if (fullGround300 && !dumpAllPathNodes && pathNodes.size() > 12)
    {
        for (uint32_t i = 0; i < 5; ++i)
        {
            selected.insert(pathNodes[i]);
            selected.insert(pathNodes[pathNodes.size() - 1 - i]);
        }
    }
    else
    {
        for (uint32_t node : pathNodes)
        {
            selected.insert(node);
        }
    }

    std::vector<uint32_t> out;
    out.reserve(selected.size());
    for (uint32_t node : selected)
    {
        if (node < nodeCount)
        {
            out.push_back(node);
        }
    }
    return out;
}

struct DataPlaneSnapshot
{
    std::map<uint32_t, uint64_t> pathRouterProtectedForwardedBytes;
    uint64_t receiverProtectedRx = 0;
    uint64_t receiverBestEffortRx = 0;
};

static DataPlaneSnapshot
CaptureDataPlaneSnapshot(const std::set<uint32_t>& pathRouters,
                        const std::vector<Ptr<RsvpQosForwarder>>& forwarders,
                        Ptr<PacketSink> protectedSink,
                        Ptr<PacketSink> bestEffortSink)
{
    DataPlaneSnapshot snapshot;

    for (uint32_t nodeId : pathRouters)
    {
        uint64_t forwarded = 0;
        if (nodeId < forwarders.size() && forwarders[nodeId])
        {
            forwarded = forwarders[nodeId]->GetProtectedForwardedBytes();
        }
        snapshot.pathRouterProtectedForwardedBytes[nodeId] = forwarded;
    }

    snapshot.receiverProtectedRx = protectedSink ? protectedSink->GetTotalRx() : 0;
    snapshot.receiverBestEffortRx = bestEffortSink ? bestEffortSink->GetTotalRx() : 0;
    return snapshot;
}

static std::string
NodeSetToString(const std::set<uint32_t>& nodes)
{
    if (nodes.empty())
    {
        return "(none)";
    }

    std::ostringstream oss;
    bool first = true;
    for (uint32_t n : nodes)
    {
        if (!first)
        {
            oss << ",";
        }
        first = false;
        oss << n;
    }
    return oss.str();
}

struct DataPlaneSessionConfig
{
    uint32_t sessionId = 0;
    uint32_t senderIndex = 0;
    uint32_t receiverIndex = 0;
    uint32_t reservedKbps = 0;
    uint32_t protectedOfferedKbps = 0;
};

struct SequentialSessionState
{
    DataPlaneSessionConfig config;
    Ipv4Address senderAddress = Ipv4Address::GetAny();
    Ipv4Address receiverAddress = Ipv4Address::GetAny();
    OspfPathTraceResult pathTrace;
    std::set<uint32_t> pathRouters;
    std::map<uint32_t, RsvpRouteProvider::RouteResult> routerRoutes;
    Ipv4Address ingressAddress = Ipv4Address::GetAny();
    bool valid = false;
    std::string invalidReason;
    DataPlaneSnapshot baseline;
    bool reservationEstablished = false;
    bool forwardersReady = false;
    bool protectedStateOnAllPathRouters = false;
    bool registryOnAllPathRouters = false;
    bool receiverGotPackets = false;
    bool throughputNearReserved = false;
    bool teardownClean = false;
    double throughputKbps = 0.0;
    uint64_t receiverProtectedDelta = 0;
    std::vector<std::string> errors;
    uint32_t effectiveProtectedOfferedKbps = 0;
};

struct MultiDataPlaneStats
{
    uint32_t total = 0;
    uint32_t routeFound = 0;
    uint32_t reservationEstablished = 0;
    uint32_t forwardersReady = 0;
    uint32_t receiverGotPackets = 0;
    uint32_t throughputNearReserved = 0;
    uint32_t teardownClean = 0;
    uint32_t failed = 0;
    std::vector<std::string> failureSamples;
};

struct ConcurrentDataPlaneStats
{
    uint32_t totalSessions = 0;
    uint32_t routeFound = 0;
    uint32_t reservationEstablished = 0;
    uint32_t sessionsWithProtectedStateOnAllPathRouters = 0;
    uint32_t sessionsWithReceiverRegistryOnAllPathRouters = 0;
    uint32_t sessionsTornDownCleanly = 0;
    uint64_t receiverProtectedBytesDelta = 0;
    double aggregateProtectedThroughputKbps = 0.0;
    uint32_t failures = 0;
    std::vector<std::string> failureSamples;
};

static std::vector<DataPlaneSessionConfig>
BuildDataPlaneSessionConfigs(uint32_t numSessions,
                             uint32_t gridWidth,
                             uint32_t gridHeight,
                             uint32_t senderDefault,
                             uint32_t receiverDefault,
                             const std::string& pattern,
                             uint32_t reservedKbps,
                             uint32_t protectedOfferedKbps)
{
    std::vector<DataPlaneSessionConfig> configs;
    const uint32_t nodeCount = gridWidth * gridHeight;
    if (numSessions == 0 || nodeCount < 2)
    {
        return configs;
    }

    configs.reserve(numSessions);
    for (uint32_t i = 0; i < numSessions; ++i)
    {
        DataPlaneSessionConfig cfg;
        cfg.sessionId = i + 1;
        cfg.reservedKbps = reservedKbps;
        cfg.protectedOfferedKbps = protectedOfferedKbps;

        if (pattern == "fixed-path-repeat")
        {
            cfg.senderIndex = senderDefault;
            cfg.receiverIndex = receiverDefault;
        }
        else if (pattern == "edge-to-edge")
        {
            cfg.senderIndex = i % (nodeCount - 1);
            cfg.receiverIndex = nodeCount - 1 - cfg.senderIndex;
        }
        else // default: column-pairs
        {
            const uint32_t col = i % gridWidth;
            cfg.senderIndex = col;
            cfg.receiverIndex = (gridHeight - 1) * gridWidth + col;
        }

        if (cfg.senderIndex >= nodeCount)
        {
            cfg.senderIndex = senderDefault;
        }
        if (cfg.receiverIndex >= nodeCount)
        {
            cfg.receiverIndex = receiverDefault;
        }
        if (cfg.senderIndex == cfg.receiverIndex)
        {
            cfg.receiverIndex = (cfg.receiverIndex + 1) % nodeCount;
        }

        configs.push_back(cfg);
    }
    return configs;
}

static void
PrintVerificationLine(bool pass, const std::string& text)
{
    std::cout << (pass ? "PASS" : "WARN") << ": " << text << std::endl;
}

} // namespace

int
main(int argc, char* argv[])
{
    LogComponentEnable ("RsvpOspfHopByHopQosExample", LOG_LEVEL_INFO);
    
    Time::SetResolution(Time::NS);

    bool fullGround300 = false;
    uint32_t gridWidth = 4;
    uint32_t gridHeight = 1;
    uint32_t senderIndex = 0;
    uint32_t receiverIndex = std::numeric_limits<uint32_t>::max();

    uint32_t reservedKbps = 200;
    uint32_t protectedOfferedKbps = 400;
    uint32_t bestEffortOfferedKbps = 1800;
    uint32_t forwarderRateKbps = 1000;

    bool enableBestEffort = true;
    bool enableRouteDump = true;
    bool enableLsdbDump = false;
    bool printPathNodes = true;
    bool preferGroundPath = false;
    bool multiSessionDataPlane = false;
    uint32_t numDataSessions = 1;
    std::string dataSessionPattern = "column-pairs";
    double dataSessionSpacing = 0.5;
    double dataSessionWindow = 8.0;
    std::string dataTeardownMode = "pathtear";
    uint32_t maxFailureSamples = 10;
    uint32_t perSessionReservedKbps = 200;
    uint32_t perSessionProtectedOfferedKbps = 400;
    double dataPlaneSessionStart = 25.0;
    bool concurrentDataPlane = false;
    std::string concurrentLoadMode = "smoke";
    double concurrentDataStartSec = 25.0;
    double concurrentSnapshotTimeSec = 31.0;
    double concurrentTearTimeSec = 35.0;
    double concurrentTeardownSnapshotTimeSec = 38.0;
    double concurrentDataStopSec = 36.0;
    bool expectAggregateThroughputLimit = true;
    double stressDataDurationSec = 2.0;
    uint32_t stressMaxPacketsPerSession = 0;
    double stressWarmupTimeSec = 1.0;
    double stressSnapshotOffsetSec = 2.5;
    bool autoStressTimeline = true;
    bool debugConcurrentDataPlane = false;
    uint32_t concurrentPacketSize = 1400;

    double simStopSec = 40.0;
    double ospfStartSec = 1.0;
    double rsvpStartSec = 22.0;
    double dataStartSec = 25.0;
    double snapshotTimeSec = 30.0;
    double tearTimeSec = 35.0;
    double teardownSnapshotTimeSec = 38.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("fullGround300", "Enable 20x15 ground topology mode", fullGround300);
    cmd.AddValue("gridWidth", "Grid width when fullGround300=false", gridWidth);
    cmd.AddValue("gridHeight", "Grid height when fullGround300=false", gridHeight);
    cmd.AddValue("senderIndex", "Sender node index", senderIndex);
    cmd.AddValue("receiverIndex",
                 "Receiver node index (default: last node; fullGround300 default=299)",
                 receiverIndex);
    cmd.AddValue("reservedKbps", "RSVP reserved bandwidth (Kbps)", reservedKbps);
    cmd.AddValue("protectedOfferedKbps",
                 "Protected tagged flow offered load (Kbps)",
                 protectedOfferedKbps);
    cmd.AddValue("bestEffortOfferedKbps",
                 "Best-effort offered load (Kbps)",
                 bestEffortOfferedKbps);
    cmd.AddValue("forwarderRateKbps", "Forwarder output rate (Kbps)", forwarderRateKbps);
    cmd.AddValue("enableBestEffort", "Enable best-effort background flow", enableBestEffort);
    cmd.AddValue("enableRouteDump", "Dump selected node OSPF routing tables", enableRouteDump);
    cmd.AddValue("enableLsdbDump", "Dump selected node OSPF LSDB", enableLsdbDump);
    cmd.AddValue("printPathNodes", "Print full traced path nodes", printPathNodes);
    cmd.AddValue("preferGroundPath", "Apply preferred low-cost path metrics", preferGroundPath);
    cmd.AddValue("multiSessionDataPlane",
                 "Enable sequential multi-session data-plane smoke mode",
                 multiSessionDataPlane);
    cmd.AddValue("numDataSessions",
                 "Number of sequential data-plane sessions when multiSessionDataPlane=true",
                 numDataSessions);
    cmd.AddValue("dataSessionPattern",
                 "Sequential data-session pattern: column-pairs|edge-to-edge|fixed-path-repeat",
                 dataSessionPattern);
    cmd.AddValue("dataSessionSpacing",
                 "Unused compatibility knob (sequential mode uses dataSessionWindow)",
                 dataSessionSpacing);
    cmd.AddValue("dataSessionWindow",
                 "Per-session time window (seconds) in sequential data-plane mode",
                 dataSessionWindow);
    cmd.AddValue("dataTeardownMode",
                 "Sequential teardown mode: pathtear|timeout (timeout falls back to pathtear)",
                 dataTeardownMode);
    cmd.AddValue("maxFailureSamples",
                 "Maximum failure samples printed for sequential data-plane summary",
                 maxFailureSamples);
    cmd.AddValue("perSessionReservedKbps",
                 "Reserved bandwidth per sequential data-plane session",
                 perSessionReservedKbps);
    cmd.AddValue("perSessionProtectedOfferedKbps",
                 "Protected offered load per sequential data-plane session",
                 perSessionProtectedOfferedKbps);
    cmd.AddValue("dataPlaneSessionStart",
                 "Sequential multi-session first session base time",
                 dataPlaneSessionStart);
    cmd.AddValue("concurrentDataPlane",
                 "Enable concurrent multi-session data-plane mode (requires multiSessionDataPlane=true)",
                 concurrentDataPlane);
    cmd.AddValue("concurrentLoadMode",
                 "Concurrent load mode: smoke|stress",
                 concurrentLoadMode);
    cmd.AddValue("concurrentDataStart",
                 "Concurrent data flow start time (seconds)",
                 concurrentDataStartSec);
    cmd.AddValue("concurrentSnapshotTime",
                 "Concurrent snapshot time (seconds)",
                 concurrentSnapshotTimeSec);
    cmd.AddValue("concurrentTearTime",
                 "Concurrent PathTear time (seconds)",
                 concurrentTearTimeSec);
    cmd.AddValue("concurrentTeardownSnapshotTime",
                 "Concurrent teardown snapshot time (seconds)",
                 concurrentTeardownSnapshotTimeSec);
    cmd.AddValue("concurrentDataStop",
                 "Concurrent data flow stop time (seconds)",
                 concurrentDataStopSec);
    cmd.AddValue("expectAggregateThroughputLimit",
                 "Check aggregate protected throughput against min(sum(reserved), forwarderRate)",
                 expectAggregateThroughputLimit);
    cmd.AddValue("stressDataDuration",
                 "Stress-mode concurrent protected data duration in seconds.",
                 stressDataDurationSec);
    cmd.AddValue("stressMaxPacketsPerSession",
                 "Stress-mode max packets per session (0 means unlimited).",
                 stressMaxPacketsPerSession);
    cmd.AddValue("stressWarmupTime",
                 "Stress-mode warmup duration before concurrent protected data starts.",
                 stressWarmupTimeSec);
    cmd.AddValue("stressSnapshotOffset",
                 "Stress-mode snapshot offset after concurrent data start (seconds).",
                 stressSnapshotOffsetSec);
    cmd.AddValue("autoStressTimeline",
                 "Auto-derive bounded stress timeline in concurrent stress mode.",
                 autoStressTimeline);
    cmd.AddValue("debugConcurrentDataPlane",
                 "Enable coarse-grained diagnostics for concurrent data-plane scheduling.",
                 debugConcurrentDataPlane);
    cmd.AddValue("concurrentPacketSize",
                 "Packet size used by protected flows in concurrent data-plane mode.",
                 concurrentPacketSize);
    cmd.AddValue("simStop", "Simulation stop time (seconds)", simStopSec);
    cmd.AddValue("ospfStart", "OSPF start time (seconds)", ospfStartSec);
    cmd.AddValue("rsvpStart", "RSVP app start time (seconds)", rsvpStartSec);
    cmd.AddValue("dataStart", "Data flow start time (seconds)", dataStartSec);
    cmd.AddValue("snapshotTime", "Reservation/data snapshot time (seconds)", snapshotTimeSec);
    cmd.AddValue("tearTime", "PathTear send time (seconds)", tearTimeSec);
    cmd.AddValue("teardownSnapshotTime",
                 "Teardown snapshot time (seconds)",
                 teardownSnapshotTimeSec);
    cmd.Parse(argc, argv);

    if (fullGround300)
    {
        gridWidth = 20;
        gridHeight = 15;
        if (receiverIndex == std::numeric_limits<uint32_t>::max())
        {
            receiverIndex = 299;
        }
    }

    if (gridWidth == 0 || gridHeight == 0)
    {
        std::cerr << "ERROR: gridWidth and gridHeight must be > 0" << std::endl;
        return 1;
    }

    const bool useGroundMode = fullGround300 || (gridHeight > 1);
    const uint32_t nodeCount = useGroundMode ? (gridWidth * gridHeight) : gridWidth;

    if (receiverIndex == std::numeric_limits<uint32_t>::max())
    {
        receiverIndex = nodeCount - 1;
    }

    if (senderIndex >= nodeCount || receiverIndex >= nodeCount || senderIndex == receiverIndex)
    {
        std::cerr << "ERROR: invalid sender/receiver index" << std::endl;
        return 1;
    }

    if (simStopSec <= teardownSnapshotTimeSec || teardownSnapshotTimeSec <= tearTimeSec ||
        tearTimeSec <= snapshotTimeSec || snapshotTimeSec <= dataStartSec || dataStartSec <= rsvpStartSec ||
        rsvpStartSec <= ospfStartSec)
    {
        std::cerr << "ERROR: invalid timeline ordering" << std::endl;
        return 1;
    }

    if (concurrentDataPlane && !multiSessionDataPlane)
    {
        std::cout << "WARN: concurrentDataPlane=true requires multiSessionDataPlane=true; "
                     "fallback to single-session mode."
                  << std::endl;
        concurrentDataPlane = false;
    }

    if (concurrentLoadMode != "smoke" && concurrentLoadMode != "stress")
    {
        std::cout << "WARN: unknown concurrentLoadMode=" << concurrentLoadMode
                  << ", fallback to smoke" << std::endl;
        concurrentLoadMode = "smoke";
    }

    if (multiSessionDataPlane)
    {
        if (numDataSessions == 0)
        {
            std::cerr << "ERROR: numDataSessions must be > 0 when multiSessionDataPlane=true"
                      << std::endl;
            return 1;
        }
        if (dataSessionWindow < 2.0)
        {
            std::cerr << "ERROR: dataSessionWindow too small (must be >= 2.0)" << std::endl;
            return 1;
        }

        if (concurrentDataPlane && concurrentLoadMode == "stress" && autoStressTimeline)
        {
            if (stressWarmupTimeSec < 0.2)
            {
                stressWarmupTimeSec = 0.2;
            }
            if (stressDataDurationSec <= 0.0)
            {
                stressDataDurationSec = 1.0;
            }
            if (stressSnapshotOffsetSec <= 0.0)
            {
                stressSnapshotOffsetSec = std::max(0.5, stressDataDurationSec * 0.75);
            }

            double autoStart = concurrentDataStartSec;
            const double minStart = rsvpStartSec + stressWarmupTimeSec;
            if (autoStart < minStart)
            {
                std::cout << "WARN: concurrentDataStart adjusted from " << autoStart
                          << " to " << minStart
                          << " to satisfy stressWarmupTime after RSVP start"
                          << std::endl;
                autoStart = minStart;
            }
            const double autoStop = autoStart + stressDataDurationSec;
            const double autoSnapshot = autoStart + stressSnapshotOffsetSec;

            concurrentDataStartSec = autoStart;
            concurrentDataStopSec = autoStop;
            concurrentSnapshotTimeSec = autoSnapshot;
            concurrentTearTimeSec = concurrentSnapshotTimeSec + 1.0;
            concurrentTeardownSnapshotTimeSec = concurrentTearTimeSec + 2.0;

            std::cout << "WARN: autoStressTimeline=true overrides concurrent timeline in stress mode"
                      << " start=" << concurrentDataStartSec
                      << " snapshot=" << concurrentSnapshotTimeSec
                      << " tear=" << concurrentTearTimeSec
                      << " teardownSnapshot=" << concurrentTeardownSnapshotTimeSec
                      << " stop=" << concurrentDataStopSec << std::endl;
        }
        else if (concurrentDataPlane && concurrentLoadMode == "stress" && !autoStressTimeline)
        {
            std::cout << "WARN: default stress timeline may be heavy; use --stressDataDuration"
                         " to run bounded stress smoke"
                      << std::endl;
        }

        double requiredStop = 0.0;
        if (concurrentDataPlane)
        {
            if (concurrentTeardownSnapshotTimeSec <= concurrentTearTimeSec ||
                concurrentTearTimeSec <= concurrentSnapshotTimeSec ||
                concurrentSnapshotTimeSec <= concurrentDataStartSec ||
                concurrentDataStartSec <= rsvpStartSec ||
                concurrentDataStopSec <= concurrentDataStartSec)
            {
                std::cerr << "ERROR: invalid concurrent timeline ordering" << std::endl;
                return 1;
            }
            requiredStop = std::max(concurrentTeardownSnapshotTimeSec + 2.0, concurrentDataStopSec + 1.0);
            if (concurrentLoadMode == "stress" && autoStressTimeline && simStopSec > requiredStop)
            {
                std::cout << "WARN: autoStressTimeline caps simStop from " << simStopSec
                          << " to " << requiredStop << " for bounded stress runtime." << std::endl;
                simStopSec = requiredStop;
            }
        }
        else
        {
            requiredStop = dataPlaneSessionStart + (numDataSessions * dataSessionWindow) + 2.0;
        }
        if (simStopSec < requiredStop)
        {
            std::cout << "Adjust simStop for multi-session window: " << simStopSec
                      << " -> " << requiredStop << std::endl;
            simStopSec = requiredStop;
        }

        if (enableBestEffort)
        {
            std::cout << "WARN: best-effort disabled in sequential multi-session data-plane "
                         "smoke to isolate protected hop-by-hop forwarding."
                      << std::endl;
            enableBestEffort = false;
        }
        if (dataTeardownMode != "pathtear")
        {
            std::cout << "WARN: dataTeardownMode=" << dataTeardownMode
                      << " is not implemented in this phase, fallback to pathtear." << std::endl;
            dataTeardownMode = "pathtear";
        }
    }

    const Time simStop = Seconds(simStopSec);
    const Time ospfStart = Seconds(ospfStartSec);
    const Time rsvpStart = Seconds(rsvpStartSec);
    const Time dataStart = Seconds(dataStartSec);
    const Time snapshotTime = Seconds(snapshotTimeSec);
    const Time tearTime = Seconds(tearTimeSec);
    const Time teardownSnapshotTime = Seconds(teardownSnapshotTimeSec);
    const Time dataStop = Seconds(std::max(dataStartSec + 1.0, simStopSec - 1.0));
    const Time dataBaselineTime = Seconds(std::max(0.0, dataStartSec - 0.2));

    double configureSec = std::max(ospfStartSec + 15.0, rsvpStartSec - 2.0);
    configureSec = std::min(configureSec, dataStartSec - 1.0);
    if (configureSec < ospfStartSec + 1.0)
    {
        configureSec = ospfStartSec + 1.0;
    }
    const Time configureTime = Seconds(configureSec);

    const uint32_t sessionId = 1;
    const uint16_t forwarderListenPort = 10000;
    const uint16_t bestEffortSinkPort = 11000;
    const uint16_t protectedSinkPort = 11001;

    std::cout << "=== RSVP + OSPF hop-by-hop QoS experiment ===" << std::endl;
    std::cout << "Mode: " << (fullGround300 ? "fullGround300" : "small-topology") << std::endl;
    std::cout << "Topology: " << (useGroundMode ? "ground-grid" : "linear") << std::endl;
    std::cout << "gridWidth=" << gridWidth << " gridHeight=" << gridHeight
              << " nodes=" << nodeCount << std::endl;
    std::cout << "senderIndex=" << senderIndex << " receiverIndex=" << receiverIndex
              << std::endl;
    std::cout << "RSVP reserved bandwidth: " << reservedKbps << " Kbps" << std::endl;
    std::cout << "Protected offered load: " << protectedOfferedKbps << " Kbps" << std::endl;
    std::cout << "Best-effort offered load: " << bestEffortOfferedKbps << " Kbps"
              << " (enabled=" << (enableBestEffort ? "true" : "false") << ")" << std::endl;
    std::cout << "Forwarder output rate: " << forwarderRateKbps << " Kbps" << std::endl;
    std::cout << "Hop-by-hop forwarding: enabled for protected RSVP flow" << std::endl;
    std::cout << "Note: best-effort keeps existing fixed forwarding target behavior" << std::endl;
    std::cout << "multiSessionDataPlane=" << (multiSessionDataPlane ? "true" : "false")
              << " numDataSessions=" << numDataSessions
              << " dataSessionPattern=" << dataSessionPattern
              << " dataSessionSpacing=" << dataSessionSpacing
              << " dataSessionWindow=" << dataSessionWindow
              << " dataPlaneSessionStart=" << dataPlaneSessionStart
              << " concurrentDataPlane=" << (concurrentDataPlane ? "true" : "false")
              << " concurrentLoadMode=" << concurrentLoadMode
              << " concurrentDataStart=" << concurrentDataStartSec
              << " concurrentSnapshotTime=" << concurrentSnapshotTimeSec
              << " concurrentTearTime=" << concurrentTearTimeSec
              << " concurrentTeardownSnapshotTime=" << concurrentTeardownSnapshotTimeSec
              << " concurrentDataStop=" << concurrentDataStopSec
              << " expectAggregateThroughputLimit="
              << (expectAggregateThroughputLimit ? "true" : "false")
              << " stressDataDuration=" << stressDataDurationSec
              << " stressMaxPacketsPerSession=" << stressMaxPacketsPerSession
              << " stressWarmupTime=" << stressWarmupTimeSec
              << " stressSnapshotOffset=" << stressSnapshotOffsetSec
              << " autoStressTimeline=" << (autoStressTimeline ? "true" : "false")
              << " concurrentPacketSize=" << concurrentPacketSize
              << " debugConcurrentDataPlane=" << (debugConcurrentDataPlane ? "true" : "false")
              << std::endl;

    NodeContainer nodes;
    nodes.Create(nodeCount);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    if (useGroundMode)
    {
        p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("10ms"));
    }
    else
    {
        p2p.SetDeviceAttribute("DataRate", StringValue("2Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("2ms"));
    }

    NetDeviceContainer devices;
    MetricsAdjList metrics(nodeCount);

    if (useGroundMode)
    {
        BuildGroundGridTopology(nodes, gridWidth, gridHeight, p2p, devices, metrics);
        if (preferGroundPath)
        {
            ApplyPreferGroundPathMetrics(metrics, gridWidth, gridHeight);
        }
    }
    else
    {
        BuildLinearTopology(nodes, p2p, devices, metrics);
    }

    AssignPointToPointIpv4(devices);

    std::vector<Ipv4Address> nodePrimaryAddresses;
    std::map<Ipv4Address, uint32_t> addressToNodeIndex;
    CollectNodeAddressMaps(nodes, &nodePrimaryAddresses, &addressToNodeIndex);

    const Ipv4Address senderAddress = nodePrimaryAddresses[senderIndex];
    Ipv4Address receiverAddress = nodePrimaryAddresses[receiverIndex];
    if (senderAddress == Ipv4Address::GetAny() || receiverAddress == Ipv4Address::GetAny())
    {
        std::cerr << "ERROR: sender/receiver address resolution failed" << std::endl;
        return 1;
    }

    std::cout << "Sender index/address: " << senderIndex << " / " << senderAddress << std::endl;
    std::cout << "Receiver index/address: " << receiverIndex << " / " << receiverAddress << std::endl;

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(10)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "ERROR: missing OspfApp on node " << i << std::endl;
            return 1;
        }
        if (useGroundMode)
        {
            app->SetArea(i % gridWidth + 1);
        }
        else
        {
            app->SetArea(1);
        }
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(ospfStart);
    ospfApps.Stop(simStop);

    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodeCount);
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
        providers[i] = provider;
    }

    std::vector<Ptr<RsvpApp>> rsvpApps(nodeCount);
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(sessionId);
        app->SetReceiverAddress(receiverAddress);
        app->SetRequestedBandwidth(reservedKbps);
        app->SetRouteProvider(providers[i]);

        if (!multiSessionDataPlane && i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
        }
        else if (!multiSessionDataPlane && i == receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
        }
        else
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(std::max(10000u, forwarderRateKbps * 4));
        }

        nodes.Get(i)->AddApplication(app);
        app->SetStartTime(rsvpStart);
        app->SetStopTime(simStop);
        rsvpApps[i] = app;
    }

    Ptr<RsvpApp> senderRsvp = rsvpApps[senderIndex];
    Ptr<RsvpApp> receiverRsvp = rsvpApps[receiverIndex];

    PacketSinkHelper bestEffortSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), bestEffortSinkPort)));

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedSinkPort)));
    std::vector<Ptr<PacketSink>> bestEffortSinks(nodeCount, nullptr);
    std::vector<Ptr<PacketSink>> protectedSinks(nodeCount, nullptr);

    if (multiSessionDataPlane)
    {
        for (uint32_t i = 0; i < nodeCount; ++i)
        {
            ApplicationContainer be = bestEffortSinkHelper.Install(nodes.Get(i));
            be.Start(Seconds(0.0));
            be.Stop(simStop);
            bestEffortSinks[i] = DynamicCast<PacketSink>(be.Get(0));

            ApplicationContainer pr = protectedSinkHelper.Install(nodes.Get(i));
            pr.Start(Seconds(0.0));
            pr.Stop(simStop);
            protectedSinks[i] = DynamicCast<PacketSink>(pr.Get(0));
        }
    }
    else
    {
        ApplicationContainer bestEffortSinkApps = bestEffortSinkHelper.Install(nodes.Get(receiverIndex));
        bestEffortSinkApps.Start(Seconds(0.0));
        bestEffortSinkApps.Stop(simStop);
        bestEffortSinks[receiverIndex] = DynamicCast<PacketSink>(bestEffortSinkApps.Get(0));

        ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(nodes.Get(receiverIndex));
        protectedSinkApps.Start(Seconds(0.0));
        protectedSinkApps.Stop(simStop);
        protectedSinks[receiverIndex] = DynamicCast<PacketSink>(protectedSinkApps.Get(0));
    }

    Ptr<PacketSink> bestEffortSink = bestEffortSinks[receiverIndex];
    Ptr<PacketSink> protectedSink = protectedSinks[receiverIndex];

    Ptr<RsvpTaggedUdpClient> protectedFlow;
    Ptr<RsvpTaggedUdpClient> bestEffortFlow;
    if (!multiSessionDataPlane)
    {
        protectedFlow = CreateObject<RsvpTaggedUdpClient>();
        protectedFlow->SetAttribute("PacketSize", UintegerValue(200));
        protectedFlow->SetAttribute("DataRate",
                                    DataRateValue(DataRate(std::to_string(protectedOfferedKbps) +
                                                           "Kbps")));
        protectedFlow->SetAttribute("SessionId", UintegerValue(sessionId));
        protectedFlow->SetAttribute("IsReserved", BooleanValue(true));
        protectedFlow->SetRemote(InetSocketAddress(receiverAddress, protectedSinkPort), protectedSinkPort);
        nodes.Get(senderIndex)->AddApplication(protectedFlow);
        protectedFlow->SetStartTime(dataStart);
        protectedFlow->SetStopTime(dataStop);

        if (enableBestEffort)
        {
            bestEffortFlow = CreateObject<RsvpTaggedUdpClient>();
            bestEffortFlow->SetAttribute("PacketSize", UintegerValue(1000));
            bestEffortFlow->SetAttribute("DataRate",
                                         DataRateValue(DataRate(std::to_string(bestEffortOfferedKbps) +
                                                                "Kbps")));
            bestEffortFlow->SetAttribute("SessionId", UintegerValue(0));
            bestEffortFlow->SetAttribute("IsReserved", BooleanValue(false));
            bestEffortFlow->SetRemote(InetSocketAddress(receiverAddress, bestEffortSinkPort),
                                      bestEffortSinkPort);
            nodes.Get(senderIndex)->AddApplication(bestEffortFlow);
            bestEffortFlow->SetStartTime(dataStart);
            bestEffortFlow->SetStopTime(dataStop);
        }
    }

    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodeCount);
    if (!multiSessionDataPlane)
    {
        OspfPathTraceResult pathTrace;
        std::set<uint32_t> pathRouters;
        std::map<uint32_t, RsvpRouteProvider::RouteResult> pathRouterRoute;
        RsvpRouteProvider::RouteResult senderRoute;

        DataPlaneSnapshot baseline;
        DataPlaneSnapshot afterReservation;

        bool verificationOspfPathFound = false;
        bool verificationReservationEstablished = false;
        bool verificationPathRoutersInstalledProtected = false;
        bool verificationPathRoutersRegisteredReceiver = false;
        bool verificationProtectedTraversed = false;
        bool verificationProtectedReceived = false;
        bool verificationProtectedNearReserved = false;
        bool verificationBestEffortHasService = false;
        bool verificationTearReleased = false;

        Simulator::Schedule(configureTime, [&]() {
            OspfPathTraceResult initialTrace = TraceOspfPath(providers,
                                                             senderIndex,
                                                             receiverIndex,
                                                             receiverAddress,
                                                             addressToNodeIndex,
                                                             nodeCount + 5);

            if (initialTrace.found && !initialTrace.hopDecisions.empty())
            {
                const Ipv4Address terminalNextHop = initialTrace.hopDecisions.back().route.nextHop;
                auto it = addressToNodeIndex.find(terminalNextHop);
                if (IsValidNextHop(terminalNextHop) && it != addressToNodeIndex.end() &&
                    it->second == receiverIndex && terminalNextHop != receiverAddress)
                {
                    std::cout << "Adjust receiver address for session to receiver interface endpoint: "
                              << receiverAddress << " -> " << terminalNextHop << std::endl;
                    receiverAddress = terminalNextHop;
                    for (const auto& app : rsvpApps)
                    {
                        app->SetReceiverAddress(receiverAddress);
                    }
                    initialTrace = TraceOspfPath(providers,
                                                 senderIndex,
                                                 receiverIndex,
                                                 receiverAddress,
                                                 addressToNodeIndex,
                                                 nodeCount + 5);
                }
            }

            pathTrace = initialTrace;
            pathRouters = BuildPathRouterSet(pathTrace.pathNodes, senderIndex, receiverIndex);
            verificationOspfPathFound = pathTrace.found;

            std::cout << "=== OSPF path summary ===" << std::endl;
            std::cout << "Path found: " << (pathTrace.found ? "true" : "false") << std::endl;
            std::cout << "Hop count: "
                      << (pathTrace.pathNodes.empty() ? 0 : pathTrace.pathNodes.size() - 1)
                      << std::endl;
            std::cout << "Path nodes: " << PathToString(pathTrace.pathNodes, printPathNodes)
                      << std::endl;
            std::cout << "Path trace stop reason: " << pathTrace.stopReason << std::endl;

            std::cout << "Path next-hops:" << std::endl;
            for (const auto& hop : pathTrace.hopDecisions)
            {
                std::cout << "  node=" << hop.nodeIndex << " nextHop=" << hop.route.nextHop
                          << " outIf=" << hop.route.interfaceIndex
                          << " local=" << hop.route.localAddress
                          << " metric=" << hop.route.metric;
                if (hop.nextNodeResolved)
                {
                    std::cout << " nextNode=" << hop.nextNodeIndex;
                }
                std::cout << std::endl;
            }

            senderRoute = providers[senderIndex]->Lookup(receiverAddress);

            std::cout << "Path routers count: " << pathRouters.size() << std::endl;
            std::cout << "Path routers: " << NodeSetToString(pathRouters) << std::endl;

            for (uint32_t nodeId : pathRouters)
            {
                RsvpRouteProvider::RouteResult route = providers[nodeId]->Lookup(receiverAddress);
                pathRouterRoute[nodeId] = route;

                std::cout << "  path-router node=" << nodeId
                          << " nextHop=" << route.nextHop
                          << " outIf=" << route.interfaceIndex
                          << " local=" << route.localAddress
                          << " metric=" << route.metric << std::endl;

                if (route.found && route.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
                {
                    rsvpApps[nodeId]->SetInterfaceCapacity(route.interfaceIndex, forwarderRateKbps);
                    std::cout << "  configured interface capacity: node=" << nodeId
                              << " outIf=" << route.interfaceIndex
                              << " capacity=" << forwarderRateKbps << " Kbps" << std::endl;
                }
                else
                {
                    std::cout << "WARN: cannot configure interface capacity on node=" << nodeId
                              << " due to route miss/invalid interface" << std::endl;
                }

                Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
                forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
                forwarder->SetAttribute(
                    "RemoteAddress",
                    AddressValue(InetSocketAddress(receiverAddress, bestEffortSinkPort)));
                forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortSinkPort));
                forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
                forwarder->SetAttribute("OutputRate",
                                        DataRateValue(DataRate(std::to_string(forwarderRateKbps) +
                                                               "Kbps")));
                forwarder->SetAttribute("QueueLimitPackets", UintegerValue(100));
                forwarder->SetHopByHopForwardingEnabled(true);
                forwarder->SetNextHopForwarderPort(forwarderListenPort);
                forwarder->SetRouteProvider(providers[nodeId]);

                nodes.Get(nodeId)->AddApplication(forwarder);
                forwarder->SetStartTime(MilliSeconds(100));
                forwarder->SetStopTime(Seconds(std::max(0.2, simStopSec - configureSec)));

                forwarders[nodeId] = forwarder;
                rsvpApps[nodeId]->SetQosForwarder(forwarder);

                std::cout << "  forwarder installed: node=" << nodeId << " listenPort="
                          << forwarderListenPort << " hopByHop=true" << std::endl;
            }

            Ipv4Address firstTargetAddress = receiverAddress;
            uint16_t firstTargetPortProtected = protectedSinkPort;
            uint16_t firstTargetPortBestEffort = bestEffortSinkPort;

            if (!pathRouters.empty() && senderRoute.found && IsValidNextHop(senderRoute.nextHop))
            {
                firstTargetAddress = senderRoute.nextHop;
                firstTargetPortProtected = forwarderListenPort;
                firstTargetPortBestEffort = forwarderListenPort;
            }

            protectedFlow->SetRemote(InetSocketAddress(firstTargetAddress, firstTargetPortProtected),
                                     firstTargetPortProtected);
            if (bestEffortFlow)
            {
                bestEffortFlow->SetRemote(
                    InetSocketAddress(firstTargetAddress, firstTargetPortBestEffort),
                    firstTargetPortBestEffort);
            }

            std::cout << "Protected flow ingress target: " << firstTargetAddress << ":"
                      << firstTargetPortProtected << std::endl;
            if (enableBestEffort)
            {
                std::cout << "Best-effort flow ingress target: " << firstTargetAddress << ":"
                          << firstTargetPortBestEffort << std::endl;
            }

            if (!enableRouteDump && !enableLsdbDump)
            {
                return;
            }

            if (fullGround300 && enableLsdbDump)
            {
                std::cout << "WARN: enableLsdbDump=true in fullGround300 may produce large output"
                          << std::endl;
            }

            std::string outputDir = fullGround300 ? "results/rsvp-ospf-hop-by-hop-qos-300"
                                                  : "results/rsvp-ospf-hop-by-hop-qos-small";
            std::error_code ec;
            std::filesystem::create_directories(outputDir, ec);

            const auto dumpNodes =
                SelectDumpNodes(nodeCount,
                                fullGround300,
                                senderIndex,
                                receiverIndex,
                                pathTrace.pathNodes,
                                printPathNodes);

            std::cout << "=== OSPF dump selection ===" << std::endl;
            std::cout << "Dump nodes count: " << dumpNodes.size() << std::endl;

            for (uint32_t nodeId : dumpNodes)
            {
                Ptr<OspfApp> app = FindOspfApp(nodes.Get(nodeId));
                if (!app)
                {
                    continue;
                }

                if (enableLsdbDump)
                {
                    app->PrintLsdb();
                    app->PrintL1SummaryLsdb();
                    app->PrintAreaLsdb();
                    app->PrintL2SummaryLsdb();
                }

                if (enableRouteDump)
                {
                    app->PrintRouting(outputDir, "ospf_n" + std::to_string(nodeId) + ".routes");
                }
            }
        });

        Simulator::Schedule(dataBaselineTime, [&]() {
            baseline = CaptureDataPlaneSnapshot(pathRouters, forwarders, protectedSink, bestEffortSink);
        });

        Simulator::Schedule(snapshotTime, [&]() {
            afterReservation =
                CaptureDataPlaneSnapshot(pathRouters, forwarders, protectedSink, bestEffortSink);

            const bool senderEstablished = senderRsvp->HasEstablishedReservation(sessionId);
            const bool receiverHasPathState = receiverRsvp->HasPathState(sessionId);

            uint32_t routersWithPathState = 0;
            uint32_t routersWithResvState = 0;
            uint32_t routersWithInterfaceReservation = 0;
            uint32_t routersWithProtectedSession = 0;
            uint32_t routersWithReceiverRegistry = 0;

            std::cout << "=== RSVP reservation snapshot ===" << std::endl;
            std::cout << "Sender established reservation: " << (senderEstablished ? "true" : "false")
                      << std::endl;
            std::cout << "Receiver has PathState: " << (receiverHasPathState ? "true" : "false")
                      << std::endl;

            for (uint32_t nodeId : pathRouters)
            {
                const bool hasPath = rsvpApps[nodeId]->HasPathState(sessionId);
                const bool hasResv = rsvpApps[nodeId]->HasResvState(sessionId);
                uint32_t reservedOnOutIf = 0;
                bool hasIfReservation = false;
                uint32_t outIf = RsvpApp::RSVP_INVALID_INTERFACE;

                auto routeIt = pathRouterRoute.find(nodeId);
                if (routeIt != pathRouterRoute.end())
                {
                    outIf = routeIt->second.interfaceIndex;
                    if (outIf != RsvpApp::RSVP_INVALID_INTERFACE)
                    {
                        reservedOnOutIf = rsvpApps[nodeId]->GetInterfaceReservedBandwidth(outIf);
                        hasIfReservation = rsvpApps[nodeId]->HasInterfaceReservation(outIf, sessionId);
                    }
                }

                Ptr<RsvpQosForwarder> forwarder = forwarders[nodeId];
                const bool hasProtectedSession = forwarder && forwarder->IsProtectedSession(sessionId);
                const bool hasRegistry = forwarder && forwarder->HasSessionReceiver(sessionId);

                if (hasPath)
                {
                    ++routersWithPathState;
                }
                if (hasResv)
                {
                    ++routersWithResvState;
                }
                if (hasIfReservation)
                {
                    ++routersWithInterfaceReservation;
                }
                if (hasProtectedSession)
                {
                    ++routersWithProtectedSession;
                }
                if (hasRegistry)
                {
                    ++routersWithReceiverRegistry;
                }

                std::cout << "  node=" << nodeId
                          << " pathState=" << (hasPath ? "true" : "false")
                          << " resvState=" << (hasResv ? "true" : "false")
                          << " outIf=" << outIf
                          << " ifReserved=" << reservedOnOutIf
                          << " protectedSession=" << (hasProtectedSession ? "true" : "false")
                          << " registry=" << (hasRegistry ? "true" : "false") << std::endl;
            }

            std::cout << "Path routers with PathState: " << routersWithPathState
                      << "/" << pathRouters.size() << std::endl;
            std::cout << "Path routers with ResvState: " << routersWithResvState
                      << "/" << pathRouters.size() << std::endl;
            std::cout << "Path routers with interface reservation: "
                      << routersWithInterfaceReservation << "/" << pathRouters.size() << std::endl;
            std::cout << "Path routers with protected forwarder session: "
                      << routersWithProtectedSession << "/" << pathRouters.size() << std::endl;
            std::cout << "Path routers with session receiver registry: "
                      << routersWithReceiverRegistry << "/" << pathRouters.size() << std::endl;

            std::cout << "=== Data-plane snapshot ===" << std::endl;

            bool allPathRoutersForwardedProtected = true;
            for (uint32_t nodeId : pathRouters)
            {
                const uint64_t before = baseline.pathRouterProtectedForwardedBytes[nodeId];
                const uint64_t after = afterReservation.pathRouterProtectedForwardedBytes[nodeId];
                const uint64_t delta = (after >= before) ? (after - before) : 0;
                if (delta == 0)
                {
                    allPathRoutersForwardedProtected = false;
                }
                std::cout << "  node=" << nodeId
                          << " protectedForwardedBytesDelta=" << delta << std::endl;
            }

            const uint64_t protectedRxDelta =
                (afterReservation.receiverProtectedRx >= baseline.receiverProtectedRx)
                    ? (afterReservation.receiverProtectedRx - baseline.receiverProtectedRx)
                    : 0;
            const uint64_t bestEffortRxDelta =
                (afterReservation.receiverBestEffortRx >= baseline.receiverBestEffortRx)
                    ? (afterReservation.receiverBestEffortRx - baseline.receiverBestEffortRx)
                    : 0;

            const double duration =
                snapshotTime.GetSeconds() - dataBaselineTime.GetSeconds();
            const double protectedKbps =
                (duration > 0.0) ? (protectedRxDelta * 8.0 / duration / 1000.0) : 0.0;
            const double bestEffortKbps =
                (duration > 0.0) ? (bestEffortRxDelta * 8.0 / duration / 1000.0) : 0.0;

            std::cout << "Receiver protected received bytes: " << afterReservation.receiverProtectedRx
                      << std::endl;
            std::cout << "Receiver best-effort received bytes: "
                      << afterReservation.receiverBestEffortRx << std::endl;
            std::cout << std::fixed << std::setprecision(3)
                      << "Protected throughput after reservation: " << protectedKbps << " Kbps"
                      << std::endl;
            std::cout << "Best-effort throughput after reservation: " << bestEffortKbps << " Kbps"
                      << std::endl;

            verificationReservationEstablished =
                senderEstablished && receiverHasPathState &&
                (routersWithPathState == pathRouters.size()) &&
                (routersWithResvState == pathRouters.size()) &&
                (routersWithInterfaceReservation == pathRouters.size());
            verificationPathRoutersInstalledProtected =
                (routersWithProtectedSession == pathRouters.size()) && !pathRouters.empty();
            verificationPathRoutersRegisteredReceiver =
                (routersWithReceiverRegistry == pathRouters.size()) && !pathRouters.empty();
            verificationProtectedTraversed =
                pathRouters.empty() ? (protectedRxDelta > 0) : allPathRoutersForwardedProtected;
            verificationProtectedReceived = (protectedRxDelta > 0);

            const double lowerBound = static_cast<double>(reservedKbps) * 0.5;
            const double upperBound = static_cast<double>(reservedKbps) * 1.3;
            verificationProtectedNearReserved =
                protectedKbps >= lowerBound && protectedKbps <= upperBound;

            verificationBestEffortHasService = !enableBestEffort || (bestEffortKbps > 0.0);
        });

        Simulator::Schedule(tearTime - MilliSeconds(200),
                            &RsvpApp::SetPathRefreshEnabled,
                            senderRsvp,
                            false);
        Simulator::Schedule(tearTime,
                            static_cast<void (RsvpApp::*)()>(&RsvpApp::SendPathTear),
                            senderRsvp);

        Simulator::Schedule(teardownSnapshotTime, [&]() {
            const bool senderEstablishedAfterTear = senderRsvp->HasEstablishedReservation(sessionId);
            const bool receiverPathAfterTear = receiverRsvp->HasPathState(sessionId);

            uint32_t routersProtectedAfterTear = 0;
            uint32_t routersRegistryAfterTear = 0;
            uint32_t routersInterfaceReservationAfterTear = 0;
            std::vector<uint32_t> remainingProtected;
            std::vector<uint32_t> remainingRegistry;
            std::vector<uint32_t> remainingIfReservation;

            std::cout << "=== Teardown snapshot ===" << std::endl;
            std::cout << "Sender established reservation: "
                      << (senderEstablishedAfterTear ? "true" : "false") << std::endl;
            std::cout << "Receiver PathState after tear: "
                      << (receiverPathAfterTear ? "true" : "false") << std::endl;

            for (uint32_t nodeId : pathRouters)
            {
                Ptr<RsvpQosForwarder> forwarder = forwarders[nodeId];
                const bool hasProtected = forwarder && forwarder->IsProtectedSession(sessionId);
                const bool hasRegistry = forwarder && forwarder->HasSessionReceiver(sessionId);

                bool hasIfReservation = false;
                auto routeIt = pathRouterRoute.find(nodeId);
                if (routeIt != pathRouterRoute.end())
                {
                    const uint32_t outIf = routeIt->second.interfaceIndex;
                    if (outIf != RsvpApp::RSVP_INVALID_INTERFACE)
                    {
                        hasIfReservation =
                            rsvpApps[nodeId]->HasInterfaceReservation(outIf, sessionId) ||
                            (rsvpApps[nodeId]->GetInterfaceReservedBandwidth(outIf) > 0);
                    }
                }

                if (hasProtected)
                {
                    ++routersProtectedAfterTear;
                    remainingProtected.push_back(nodeId);
                }
                if (hasRegistry)
                {
                    ++routersRegistryAfterTear;
                    remainingRegistry.push_back(nodeId);
                }
                if (hasIfReservation)
                {
                    ++routersInterfaceReservationAfterTear;
                    remainingIfReservation.push_back(nodeId);
                }
            }

            std::cout << "Path routers protected session after tear: "
                      << routersProtectedAfterTear << "/" << pathRouters.size() << std::endl;
            std::cout << "Path routers receiver registry after tear: "
                      << routersRegistryAfterTear << "/" << pathRouters.size() << std::endl;
            std::cout << "Path routers interface reservation after tear: "
                      << routersInterfaceReservationAfterTear << "/" << pathRouters.size()
                      << std::endl;

            verificationTearReleased = !senderEstablishedAfterTear && !receiverPathAfterTear &&
                                       (routersProtectedAfterTear == 0) &&
                                       (routersRegistryAfterTear == 0) &&
                                       (routersInterfaceReservationAfterTear == 0);

            std::cout << "=== Verification ===" << std::endl;
            PrintVerificationLine(verificationOspfPathFound, "OSPF path found");
            PrintVerificationLine(verificationReservationEstablished,
                                  "RSVP reservation established along traced path");
            PrintVerificationLine(verificationPathRoutersInstalledProtected,
                                  "path routers installed protected forwarder session");
            PrintVerificationLine(verificationPathRoutersRegisteredReceiver,
                                  "path routers registered receiver for session");
            PrintVerificationLine(verificationProtectedTraversed,
                                  "protected packets traversed hop-by-hop forwarders");
            PrintVerificationLine(verificationProtectedReceived,
                                  "receiver protected sink received packets");
            PrintVerificationLine(verificationProtectedNearReserved,
                                  "protected throughput is limited near reserved bandwidth");
            PrintVerificationLine(verificationBestEffortHasService,
                                  "best-effort still receives service");
            PrintVerificationLine(verificationTearReleased,
                                  "PathTear removed protected sessions from path routers");

            if (fullGround300)
            {
                const bool fullGroundPass = verificationOspfPathFound &&
                                            verificationReservationEstablished &&
                                            verificationPathRoutersInstalledProtected &&
                                            verificationPathRoutersRegisteredReceiver &&
                                            verificationProtectedTraversed &&
                                            verificationProtectedReceived &&
                                            verificationProtectedNearReserved &&
                                            verificationBestEffortHasService &&
                                            verificationTearReleased;
                PrintVerificationLine(fullGroundPass,
                                      "fullGround300 hop-by-hop QoS single-flow smoke passed");
            }
            else
            {
                PrintVerificationLine(true,
                                      "fullGround300 hop-by-hop QoS single-flow smoke passed "
                                      "(skipped; fullGround300=false)");
            }
        });
    }
    else
    {
        std::vector<SequentialSessionState> sessionStates;
        uint32_t effectiveStressMaxPacketsPerSession = stressMaxPacketsPerSession;
        bool autoBoundedStressPackets = false;
        if (multiSessionDataPlane && concurrentDataPlane && concurrentLoadMode == "stress" &&
            autoStressTimeline && effectiveStressMaxPacketsPerSession == 0)
        {
            // Keep stress mode offered>reserved, but bound packet count to avoid
            // pathological wall-clock run time on 300-node concurrent smoke.
            effectiveStressMaxPacketsPerSession = 4;
            autoBoundedStressPackets = true;
            std::cout << "WARN: autoStressTimeline enabled bounded stress packet cap: "
                      << "stressMaxPacketsPerSession=0 -> effective "
                      << effectiveStressMaxPacketsPerSession
                      << " packets/session for runtime predictability" << std::endl;
        }

        Simulator::Schedule(configureTime, [&]() {
            auto configs = BuildDataPlaneSessionConfigs(numDataSessions,
                                                        gridWidth,
                                                        gridHeight,
                                                        senderIndex,
                                                        receiverIndex,
                                                        dataSessionPattern,
                                                        perSessionReservedKbps,
                                                        perSessionProtectedOfferedKbps);
            sessionStates.clear();
            sessionStates.reserve(configs.size());

            auto ensureForwarderInstalled = [&](uint32_t nodeId, Ipv4Address receiverAddr) {
                if (!forwarders[nodeId])
                {
                    Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
                    forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
                    forwarder->SetAttribute(
                        "RemoteAddress",
                        AddressValue(InetSocketAddress(receiverAddr, bestEffortSinkPort)));
                    forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortSinkPort));
                    forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
                    forwarder->SetAttribute("OutputRate",
                                            DataRateValue(DataRate(std::to_string(forwarderRateKbps) +
                                                                   "Kbps")));
                    forwarder->SetAttribute("QueueLimitPackets", UintegerValue(100));
                    forwarder->SetHopByHopForwardingEnabled(true);
                    forwarder->SetNextHopForwarderPort(forwarderListenPort);
                    forwarder->SetRouteProvider(providers[nodeId]);
                    nodes.Get(nodeId)->AddApplication(forwarder);
                    forwarder->SetStartTime(MilliSeconds(100));
                    forwarder->SetStopTime(Seconds(std::max(0.2, simStopSec - configureSec)));
                    forwarders[nodeId] = forwarder;
                    rsvpApps[nodeId]->SetQosForwarder(forwarder);
                }

                forwarders[nodeId]->SetAttribute("RemoteAddress",
                                                 AddressValue(
                                                     InetSocketAddress(receiverAddr, bestEffortSinkPort)));
            };

            auto prepareCandidate = [&](SequentialSessionState& state,
                                        const DataPlaneSessionConfig& candidate,
                                        std::string* reason) -> bool {
                state.config = candidate;
                state.senderAddress = nodePrimaryAddresses[state.config.senderIndex];
                state.receiverAddress = nodePrimaryAddresses[state.config.receiverIndex];

                if (state.senderAddress == Ipv4Address::GetAny() ||
                    state.receiverAddress == Ipv4Address::GetAny())
                {
                    *reason = "sender/receiver address resolution failed";
                    return false;
                }

                auto trace = TraceOspfPath(providers,
                                           state.config.senderIndex,
                                           state.config.receiverIndex,
                                           state.receiverAddress,
                                           addressToNodeIndex,
                                           nodeCount + 5);
                if (trace.found && !trace.hopDecisions.empty())
                {
                    const Ipv4Address terminalNextHop = trace.hopDecisions.back().route.nextHop;
                    auto it = addressToNodeIndex.find(terminalNextHop);
                    if (IsValidNextHop(terminalNextHop) && it != addressToNodeIndex.end() &&
                        it->second == state.config.receiverIndex &&
                        terminalNextHop != state.receiverAddress)
                    {
                        state.receiverAddress = terminalNextHop;
                        trace = TraceOspfPath(providers,
                                              state.config.senderIndex,
                                              state.config.receiverIndex,
                                              state.receiverAddress,
                                              addressToNodeIndex,
                                              nodeCount + 5);
                    }
                }

                state.pathTrace = trace;
                state.pathRouters = BuildPathRouterSet(state.pathTrace.pathNodes,
                                                       state.config.senderIndex,
                                                       state.config.receiverIndex);

                if (!state.pathTrace.found)
                {
                    *reason = "route trace failed: " + state.pathTrace.stopReason;
                    return false;
                }
                if (state.pathRouters.empty())
                {
                    *reason = "no path routers on traced path";
                    return false;
                }

                auto senderRoute = providers[state.config.senderIndex]->Lookup(state.receiverAddress);
                if (!senderRoute.found || !IsValidNextHop(senderRoute.nextHop))
                {
                    *reason = "sender route lookup miss/invalid nextHop";
                    return false;
                }
                state.ingressAddress = senderRoute.nextHop;
                return true;
            };

            for (uint32_t i = 0; i < configs.size(); ++i)
            {
                SequentialSessionState state;
                state.config = configs[i];
                std::string reason;
                bool prepared = prepareCandidate(state, state.config, &reason);

                if (!prepared)
                {
                    DataPlaneSessionConfig fallback;
                    fallback.sessionId = state.config.sessionId;
                    fallback.reservedKbps = state.config.reservedKbps;
                    fallback.protectedOfferedKbps = state.config.protectedOfferedKbps;
                    fallback.senderIndex = i % (nodeCount - 1);
                    fallback.receiverIndex = nodeCount - 1 - fallback.senderIndex;
                    if (fallback.senderIndex == fallback.receiverIndex)
                    {
                        fallback.receiverIndex = (fallback.receiverIndex + 1) % nodeCount;
                    }
                    prepared = prepareCandidate(state, fallback, &reason);
                }

                if (!prepared)
                {
                    DataPlaneSessionConfig fallback;
                    fallback.sessionId = state.config.sessionId;
                    fallback.reservedKbps = state.config.reservedKbps;
                    fallback.protectedOfferedKbps = state.config.protectedOfferedKbps;
                    fallback.senderIndex = senderIndex;
                    fallback.receiverIndex = receiverIndex;
                    if (fallback.senderIndex == fallback.receiverIndex)
                    {
                        fallback.receiverIndex = (fallback.receiverIndex + 1) % nodeCount;
                    }
                    prepared = prepareCandidate(state, fallback, &reason);
                }

                if (!prepared)
                {
                    state.invalidReason = reason;
                    sessionStates.push_back(state);
                    continue;
                }

                for (uint32_t nodeId : state.pathRouters)
                {
                    auto route = providers[nodeId]->Lookup(state.receiverAddress);
                    state.routerRoutes[nodeId] = route;
                    if (route.found && route.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
                    {
                        rsvpApps[nodeId]->SetInterfaceCapacity(route.interfaceIndex, forwarderRateKbps);
                    }
                    ensureForwarderInstalled(nodeId, state.receiverAddress);
                }

                rsvpApps[state.config.senderIndex]->AddSenderSession(state.config.sessionId,
                                                                     state.senderAddress,
                                                                     state.receiverAddress,
                                                                     state.config.reservedKbps);
                rsvpApps[state.config.receiverIndex]->AddReceiverReservation(state.config.sessionId,
                                                                             state.senderAddress,
                                                                             state.receiverAddress,
                                                                             state.config.reservedKbps);

                state.valid = true;
                sessionStates.push_back(state);
            }

            bool printedConcurrentSmokeClampWarn = false;
            bool printedConcurrentStressWarn = false;
            for (uint32_t i = 0; i < sessionStates.size(); ++i)
            {
                auto& state = sessionStates[i];
                if (!state.valid)
                {
                    continue;
                }

                Time tDataStart = Seconds(concurrentDataStartSec);
                Time tPathTear = Seconds(concurrentTearTimeSec);
                Time tDataStop = Seconds(concurrentDataStopSec);
                if (!concurrentDataPlane)
                {
                    const double base = dataPlaneSessionStart + (i * dataSessionWindow);
                    tDataStart = Seconds(base + 2.0);
                    tPathTear = Seconds(base + 6.0);
                    tDataStop = tPathTear;
                }
                const Time flowStartDelay = tDataStart - configureTime;
                Time flowStop = concurrentDataPlane ? tDataStop : tPathTear;
                uint32_t effectiveOfferedKbps = state.config.protectedOfferedKbps;
                if (concurrentDataPlane)
                {
                    if (concurrentLoadMode == "smoke")
                    {
                        const uint32_t clampedOffered =
                            std::min(state.config.protectedOfferedKbps, state.config.reservedKbps);
                        if (!printedConcurrentSmokeClampWarn &&
                            clampedOffered < state.config.protectedOfferedKbps)
                        {
                            std::cout << "WARN: concurrent smoke mode clamped offered rate from "
                                      << state.config.protectedOfferedKbps << " Kbps to "
                                      << clampedOffered
                                      << " Kbps per session to keep runtime bounded"
                                      << std::endl;
                            printedConcurrentSmokeClampWarn = true;
                        }
                        effectiveOfferedKbps = clampedOffered;
                    }
                    else if (concurrentLoadMode == "stress")
                    {
                        if (!printedConcurrentStressWarn)
                        {
                            std::cout << "WARN: concurrent stress mode keeps offered rate above "
                                         "reserved rate and may run slower"
                                      << std::endl;
                            printedConcurrentStressWarn = true;
                        }
                        effectiveOfferedKbps = state.config.protectedOfferedKbps;
                    }
                }
                state.effectiveProtectedOfferedKbps = effectiveOfferedKbps;

                if (concurrentDataPlane && concurrentLoadMode == "stress" &&
                    effectiveStressMaxPacketsPerSession > 0 && effectiveOfferedKbps > 0)
                {
                    const double pktIntervalSec =
                        (concurrentPacketSize * 8.0) /
                        static_cast<double>(effectiveOfferedKbps * 1000u);
                    if (pktIntervalSec > 0.0)
                    {
                        // First packet is sent immediately at start.
                        const double maxPacketsWindowSec =
                            (static_cast<double>(effectiveStressMaxPacketsPerSession) - 0.25) *
                            pktIntervalSec;
                        const Time boundedStop =
                            tDataStart + Seconds(std::max(0.0, maxPacketsWindowSec));
                        if (boundedStop < flowStop)
                        {
                            flowStop = boundedStop;
                        }
                    }
                }
                const Time flowStopDelay = flowStop - configureTime;

                Ptr<RsvpTaggedUdpClient> flow = CreateObject<RsvpTaggedUdpClient>();
                flow->SetAttribute("PacketSize",
                                   UintegerValue(concurrentDataPlane ? concurrentPacketSize : 200));
                flow->SetAttribute("DataRate",
                                   DataRateValue(DataRate(std::to_string(effectiveOfferedKbps) +
                                                          "Kbps")));
                flow->SetAttribute("SessionId", UintegerValue(state.config.sessionId));
                flow->SetAttribute("IsReserved", BooleanValue(true));
                flow->SetRemote(InetSocketAddress(state.ingressAddress, forwarderListenPort),
                                forwarderListenPort);
                nodes.Get(state.config.senderIndex)->AddApplication(flow);
                flow->SetStartTime(flowStartDelay);
                flow->SetStopTime(flowStopDelay);

                if (concurrentDataPlane && debugConcurrentDataPlane)
                {
                    const double pktIntervalSec =
                        (concurrentPacketSize * 8.0) /
                        static_cast<double>(effectiveOfferedKbps * 1000u);
                    const double dataWindowSec = (flowStopDelay - flowStartDelay).GetSeconds();
                    const double expectedPkts =
                        (pktIntervalSec > 0.0 && dataWindowSec > 0.0) ? (dataWindowSec / pktIntervalSec) : 0.0;
                    std::cout << "[concurrent-debug] session=" << state.config.sessionId
                              << " protectedOfferedKbps=" << state.config.protectedOfferedKbps
                              << " effectiveOfferedKbps=" << effectiveOfferedKbps
                              << " packetSize=" << concurrentPacketSize
                              << " packetIntervalSec=" << pktIntervalSec
                              << " dataWindowSec=" << dataWindowSec
                              << " expectedPackets~=" << expectedPkts << std::endl;
                }
            }

            std::cout << "=== "
                      << (concurrentDataPlane ? "Concurrent" : "Sequential")
                      << " multi-session data-plane setup ===" << std::endl;
            for (const auto& state : sessionStates)
            {
                std::cout << "sessionId=" << state.config.sessionId
                          << " sender=" << state.config.senderIndex
                          << " receiver=" << state.config.receiverIndex
                          << " valid=" << (state.valid ? "true" : "false");
                if (state.valid)
                {
                    std::cout << " path=" << PathToString(state.pathTrace.pathNodes, printPathNodes)
                              << " pathRouters=" << state.pathRouters.size();
                }
                else
                {
                    std::cout << " reason=" << state.invalidReason;
                }
                std::cout << std::endl;
            }

            if (!enableRouteDump && !enableLsdbDump)
            {
                return;
            }

            if (fullGround300 && enableLsdbDump)
            {
                std::cout << "WARN: enableLsdbDump=true in fullGround300 may produce large output"
                          << std::endl;
            }

            std::vector<uint32_t> referencePath;
            uint32_t dumpSender = senderIndex;
            uint32_t dumpReceiver = receiverIndex;
            for (const auto& state : sessionStates)
            {
                if (state.valid)
                {
                    referencePath = state.pathTrace.pathNodes;
                    dumpSender = state.config.senderIndex;
                    dumpReceiver = state.config.receiverIndex;
                    break;
                }
            }

            std::string outputDir = fullGround300 ? "rsvp-ospf-hop-by-hop-qos-300"
                                                  : "rsvp-ospf-hop-by-hop-qos-small";
            std::error_code ec;
            std::filesystem::create_directories(outputDir, ec);

            const auto dumpNodes =
                SelectDumpNodes(nodeCount, fullGround300, dumpSender, dumpReceiver, referencePath, printPathNodes);

            std::cout << "=== OSPF dump selection ===" << std::endl;
            std::cout << "Dump nodes count: " << dumpNodes.size() << std::endl;

            for (uint32_t nodeId : dumpNodes)
            {
                Ptr<OspfApp> app = FindOspfApp(nodes.Get(nodeId));
                if (!app)
                {
                    continue;
                }

                if (enableLsdbDump)
                {
                    app->PrintLsdb();
                    app->PrintL1SummaryLsdb();
                    app->PrintAreaLsdb();
                    app->PrintL2SummaryLsdb();
                }

                if (enableRouteDump)
                {
                    app->PrintRouting(outputDir, "ospf_n" + std::to_string(nodeId) + ".routes");
                }
            }
        });

        if (concurrentDataPlane)
        {
            const Time tStartPathBase = Seconds(std::max(rsvpStartSec + 0.2, concurrentDataStartSec - 2.0));
            const Time tBaseline = Seconds(std::max(rsvpStartSec + 0.5, concurrentDataStartSec - 0.2));
            const Time tSnapshot = Seconds(concurrentSnapshotTimeSec);
            const Time tPathTear = Seconds(concurrentTearTimeSec);
            const Time tTeardownSnapshot = Seconds(concurrentTeardownSnapshotTimeSec);
            const Time tStopRefreshBase = tPathTear - MilliSeconds(200);

            if (debugConcurrentDataPlane)
            {
                std::cout << "[concurrent-debug] concurrent setup start at t="
                          << Simulator::Now().GetSeconds() << "s" << std::endl;
                std::cout << "[concurrent-debug] schedule: startPathBase="
                          << tStartPathBase.GetSeconds() << " baseline=" << tBaseline.GetSeconds()
                          << " snapshot=" << tSnapshot.GetSeconds() << " tear="
                          << tPathTear.GetSeconds() << " teardownSnapshot="
                          << tTeardownSnapshot.GetSeconds() << " dataStop="
                          << concurrentDataStopSec << " simStop=" << simStopSec << std::endl;

                for (const auto& state : sessionStates)
                {
                    if (!state.valid || state.pathTrace.pathNodes.size() < 2)
                    {
                        continue;
                    }
                    const uint32_t lastRouter =
                        state.pathTrace.pathNodes[state.pathTrace.pathNodes.size() - 2];
                    const auto lastHopDecision = providers[lastRouter]->Lookup(state.receiverAddress);
                    const bool nextHopIsReceiver =
                        lastHopDecision.found && lastHopDecision.nextHop == state.receiverAddress;
                    std::cout << "[concurrent-debug] session=" << state.config.sessionId
                              << " receiverAddress=" << state.receiverAddress
                              << " lastRouter=" << lastRouter
                              << " lastHopNextHop=" << lastHopDecision.nextHop
                              << " lastHopFound=" << (lastHopDecision.found ? "true" : "false")
                              << " nextHopIsReceiver="
                              << (nextHopIsReceiver ? "true" : "false") << std::endl;
                }
            }

            std::map<uint32_t, uint64_t> baselineReceiverRx;
            std::map<uint32_t, uint64_t> baselineForwardedBytes;
            double aggregateThroughputKbps = 0.0;
            bool aggregateThroughputNearTarget = false;
            uint64_t aggregateProtectedDelta = 0;
            double expectedAggregateTargetKbps = 0.0;
            double expectedAggregateReservedKbps = 0.0;
            double expectedAggregateOfferedKbps = 0.0;
            uint32_t effectivePerSessionOfferedKbps = 0;

            if (concurrentLoadMode == "stress")
            {
                const uint32_t effectiveStressOfferedKbps = perSessionProtectedOfferedKbps;
                const double pps =
                    (concurrentPacketSize > 0)
                        ? (static_cast<double>(effectiveStressOfferedKbps) * 1000.0 / 8.0 /
                           static_cast<double>(concurrentPacketSize))
                        : 0.0;
                double estPacketsPerSession = pps * stressDataDurationSec;
                if (effectiveStressMaxPacketsPerSession > 0)
                {
                    estPacketsPerSession =
                        std::min(estPacketsPerSession,
                                 static_cast<double>(effectiveStressMaxPacketsPerSession));
                }
                const double estTotalPackets =
                    estPacketsPerSession * static_cast<double>(numDataSessions);
                const double estReservedAgg =
                    static_cast<double>(numDataSessions) * static_cast<double>(perSessionReservedKbps);
                const double estOfferedAgg =
                    static_cast<double>(numDataSessions) * static_cast<double>(effectiveStressOfferedKbps);
                const double estTarget =
                    std::min(estReservedAgg,
                             std::min(estOfferedAgg, static_cast<double>(forwarderRateKbps)));

                std::cout << "=== Concurrent data-plane stress estimate ===" << std::endl;
                std::cout << "Sessions: " << numDataSessions << std::endl;
                std::cout << "Offered per session: " << perSessionProtectedOfferedKbps << " Kbps"
                          << std::endl;
                std::cout << "Reserved per session: " << perSessionReservedKbps << " Kbps"
                          << std::endl;
                std::cout << "Packet size: " << concurrentPacketSize << " bytes" << std::endl;
                std::cout << "Stress data duration: " << stressDataDurationSec << " s" << std::endl;
                std::cout << "Estimated packets per session: " << estPacketsPerSession << std::endl;
                std::cout << "Estimated total source packets: " << estTotalPackets << std::endl;
                std::cout << "Expected aggregate reserved: " << estReservedAgg << " Kbps"
                          << std::endl;
                std::cout << "Expected aggregate offered: " << estOfferedAgg << " Kbps"
                          << std::endl;
                std::cout << "Expected target throughput: " << estTarget << " Kbps"
                          << std::endl;
                if (autoBoundedStressPackets)
                {
                    std::cout << "Effective stressMaxPacketsPerSession: "
                              << effectiveStressMaxPacketsPerSession << " (auto-bounded)"
                              << std::endl;
                }
                if (estTotalPackets > 20000.0)
                {
                    std::cout << "WARN: stress run may exceed wall-clock timeout (estimated packets > "
                              << estTotalPackets << ")" << std::endl;
                }
                else if (estTotalPackets > 5000.0)
                {
                    std::cout << "WARN: stress run may be slow (estimated packets > "
                              << estTotalPackets << ")" << std::endl;
                }
            }

            for (uint32_t i = 0; i < numDataSessions; ++i)
            {
                const Time tStartPath =
                    tStartPathBase + Seconds(static_cast<double>(i) * dataSessionSpacing);
                const Time tStopRefresh = tStopRefreshBase;

                Simulator::Schedule(tStartPath, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    auto& state = sessionStates[i];
                    std::cout << "=== Concurrent data-plane session " << (i + 1) << " ==="
                              << std::endl;
                    std::cout << "sessionId=" << state.config.sessionId
                              << " sender=" << state.config.senderIndex
                              << " receiver=" << state.config.receiverIndex
                              << " path=" << PathToString(state.pathTrace.pathNodes, printPathNodes)
                              << " pathRouters=" << state.pathRouters.size() << std::endl;
                    if (debugConcurrentDataPlane)
                    {
                        const auto receiverMapIt = addressToNodeIndex.find(state.receiverAddress);
                        const auto ingressMapIt = addressToNodeIndex.find(state.ingressAddress);
                        std::cout << "[concurrent-debug] StartPathRefresh entered for session="
                                  << state.config.sessionId << " at t="
                                  << Simulator::Now().GetSeconds() << "s"
                                  << " receiverAddress=" << state.receiverAddress
                                  << " receiverMappedNode="
                                  << (receiverMapIt == addressToNodeIndex.end()
                                          ? -1
                                          : static_cast<int32_t>(receiverMapIt->second))
                                  << " ingressAddress=" << state.ingressAddress
                                  << " ingressMappedNode="
                                  << (ingressMapIt == addressToNodeIndex.end()
                                          ? -1
                                          : static_cast<int32_t>(ingressMapIt->second))
                                  << std::endl;
                    }

                    rsvpApps[state.config.senderIndex]->StartPathRefresh(state.config.sessionId);
                });

                Simulator::Schedule(tStopRefresh, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    rsvpApps[sessionStates[i].config.senderIndex]->StopPathRefresh(
                        sessionStates[i].config.sessionId);
                });
            }

            Simulator::Schedule(tBaseline, [&]() {
                if (debugConcurrentDataPlane)
                {
                    std::cout << "[concurrent-debug] aggregate baseline callback entered at t="
                              << Simulator::Now().GetSeconds() << "s" << std::endl;
                }
                baselineReceiverRx.clear();
                baselineForwardedBytes.clear();

                std::set<uint32_t> allPathRouters;
                std::set<uint32_t> receiverIds;
                for (const auto& state : sessionStates)
                {
                    if (!state.valid)
                    {
                        continue;
                    }
                    receiverIds.insert(state.config.receiverIndex);
                    allPathRouters.insert(state.pathRouters.begin(), state.pathRouters.end());
                }

                for (uint32_t receiverId : receiverIds)
                {
                    Ptr<PacketSink> sink = protectedSinks[receiverId];
                    baselineReceiverRx[receiverId] = sink ? sink->GetTotalRx() : 0;
                }
                for (uint32_t nodeId : allPathRouters)
                {
                    Ptr<RsvpQosForwarder> f = forwarders[nodeId];
                    baselineForwardedBytes[nodeId] = f ? f->GetProtectedForwardedBytes() : 0;
                }
            });

            Simulator::Schedule(tSnapshot, [&, tBaseline, tSnapshot]() {
                if (debugConcurrentDataPlane)
                {
                    std::cout << "[concurrent-debug] aggregate snapshot callback entered at t="
                              << Simulator::Now().GetSeconds() << "s" << std::endl;
                }
                std::map<uint32_t, uint64_t> receiverDelta;
                std::set<uint32_t> allPathRouters;
                std::set<uint32_t> receiverIds;

                for (const auto& state : sessionStates)
                {
                    if (!state.valid)
                    {
                        continue;
                    }
                    receiverIds.insert(state.config.receiverIndex);
                    allPathRouters.insert(state.pathRouters.begin(), state.pathRouters.end());
                }

                aggregateProtectedDelta = 0;
                for (uint32_t receiverId : receiverIds)
                {
                    Ptr<PacketSink> sink = protectedSinks[receiverId];
                    const uint64_t after = sink ? sink->GetTotalRx() : 0;
                    const uint64_t before = baselineReceiverRx.count(receiverId) ? baselineReceiverRx[receiverId] : 0;
                    const uint64_t delta = (after >= before) ? (after - before) : 0;
                    receiverDelta[receiverId] = delta;
                    aggregateProtectedDelta += delta;
                }

                const double duration = tSnapshot.GetSeconds() - tBaseline.GetSeconds();
                aggregateThroughputKbps =
                    (duration > 0.0) ? (aggregateProtectedDelta * 8.0 / duration / 1000.0) : 0.0;

                uint32_t establishedSessions = 0;
                for (auto& state : sessionStates)
                {
                    if (!state.valid)
                    {
                        continue;
                    }

                    state.errors.clear();
                    const bool senderEstablished =
                        rsvpApps[state.config.senderIndex]->HasEstablishedReservation(state.config.sessionId);
                    const bool receiverHasPath =
                        rsvpApps[state.config.receiverIndex]->HasPathState(state.config.sessionId);
                    state.reservationEstablished = senderEstablished && receiverHasPath;
                    if (state.reservationEstablished)
                    {
                        ++establishedSessions;
                    }

                    uint32_t protectedCount = 0;
                    uint32_t registryCount = 0;
                    bool allRoutersForwarded = true;
                    bool allInterfaceReservationPresent = true;

                    for (uint32_t nodeId : state.pathRouters)
                    {
                        Ptr<RsvpQosForwarder> f = forwarders[nodeId];
                        if (f && f->IsProtectedSession(state.config.sessionId))
                        {
                            ++protectedCount;
                        }
                        if (f && f->HasSessionReceiver(state.config.sessionId))
                        {
                            ++registryCount;
                        }

                        const uint64_t before = baselineForwardedBytes.count(nodeId) ? baselineForwardedBytes[nodeId] : 0;
                        const uint64_t after = f ? f->GetProtectedForwardedBytes() : 0;
                        if (after <= before)
                        {
                            allRoutersForwarded = false;
                        }

                        auto routeIt = state.routerRoutes.find(nodeId);
                        if (routeIt != state.routerRoutes.end())
                        {
                            const uint32_t outIf = routeIt->second.interfaceIndex;
                            if (outIf != RsvpApp::RSVP_INVALID_INTERFACE &&
                                !rsvpApps[nodeId]->HasInterfaceReservation(outIf, state.config.sessionId))
                            {
                                allInterfaceReservationPresent = false;
                            }
                        }
                    }

                    state.forwardersReady = (protectedCount == state.pathRouters.size()) &&
                                            (registryCount == state.pathRouters.size()) &&
                                            allInterfaceReservationPresent;
                    state.protectedStateOnAllPathRouters =
                        (protectedCount == state.pathRouters.size());
                    state.registryOnAllPathRouters =
                        (registryCount == state.pathRouters.size());
                    state.receiverProtectedDelta = receiverDelta[state.config.receiverIndex];
                    state.receiverGotPackets = state.receiverProtectedDelta > 0;
                    state.throughputKbps = 0.0;
                    state.throughputNearReserved = true; // concurrent mode validates aggregate throughput.

                    std::cout << "sessionId=" << state.config.sessionId
                              << " reservationEstablished="
                              << (state.reservationEstablished ? "true" : "false")
                              << " pathRoutersWithProtectedSession=" << protectedCount << "/"
                              << state.pathRouters.size()
                              << " pathRoutersWithReceiverRegistry=" << registryCount << "/"
                              << state.pathRouters.size()
                              << " receiverProtectedBytesDelta=" << state.receiverProtectedDelta
                              << std::endl;

                    if (!state.reservationEstablished)
                    {
                        state.errors.push_back("reservation not established");
                    }
                    if (!state.forwardersReady)
                    {
                        state.errors.push_back("forwarder protected/registry/interface state missing");
                    }
                    if (!allRoutersForwarded)
                    {
                        state.errors.push_back("protected packets did not traverse all path routers");
                    }
                    if (!state.receiverGotPackets)
                    {
                        state.errors.push_back("receiver got zero protected bytes");
                    }
                }

                expectedAggregateReservedKbps =
                    static_cast<double>(establishedSessions) * static_cast<double>(perSessionReservedKbps);
                if (effectivePerSessionOfferedKbps == 0)
                {
                    effectivePerSessionOfferedKbps =
                        (concurrentLoadMode == "smoke")
                            ? std::min(perSessionProtectedOfferedKbps, perSessionReservedKbps)
                            : perSessionProtectedOfferedKbps;
                }
                expectedAggregateOfferedKbps =
                    static_cast<double>(sessionStates.size()) *
                    static_cast<double>(effectivePerSessionOfferedKbps);
                expectedAggregateTargetKbps =
                    std::min(expectedAggregateReservedKbps,
                             std::min(expectedAggregateOfferedKbps,
                                      static_cast<double>(forwarderRateKbps)));
                const double lower =
                    expectedAggregateTargetKbps *
                    ((concurrentLoadMode == "stress") ? 0.4 : 0.5);
                const double upper =
                    expectedAggregateTargetKbps *
                    ((concurrentLoadMode == "stress") ? 1.6 : 1.4);
                aggregateThroughputNearTarget =
                    aggregateThroughputKbps >= lower && aggregateThroughputKbps <= upper;

                std::cout << "=== Concurrent aggregate data-plane snapshot ===" << std::endl;
                std::cout << "Receiver protected bytes delta: " << aggregateProtectedDelta << std::endl;
                std::cout << "Aggregate protected throughput: " << std::fixed << std::setprecision(3)
                          << aggregateThroughputKbps << " Kbps" << std::endl;
                std::cout << "Expected aggregate target: " << expectedAggregateTargetKbps << " Kbps"
                          << std::endl;
                std::cout << "NOTE: per-session fairness is not evaluated in this phase." << std::endl;
            });

            for (uint32_t i = 0; i < numDataSessions; ++i)
            {
                const Time tSessionTear = tPathTear + MilliSeconds(i);
                Simulator::Schedule(tSessionTear, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    if (debugConcurrentDataPlane)
                    {
                        std::cout << "[concurrent-debug] SendPathTear entered for session="
                                  << sessionStates[i].config.sessionId << " at t="
                                  << Simulator::Now().GetSeconds() << "s" << std::endl;
                    }
                    rsvpApps[sessionStates[i].config.senderIndex]->SendPathTear(
                        sessionStates[i].config.sessionId);
                });
            }

            Simulator::Schedule(tTeardownSnapshot, [&]() {
                if (debugConcurrentDataPlane)
                {
                    std::cout << "[concurrent-debug] teardown snapshot callback entered at t="
                              << Simulator::Now().GetSeconds() << "s" << std::endl;
                }
                ConcurrentDataPlaneStats stats;
                stats.totalSessions = sessionStates.size();
                stats.receiverProtectedBytesDelta = aggregateProtectedDelta;
                stats.aggregateProtectedThroughputKbps = aggregateThroughputKbps;

                for (auto& state : sessionStates)
                {
                    if (!state.valid)
                    {
                        ++stats.failures;
                        if (stats.failureSamples.size() < maxFailureSamples)
                        {
                            std::ostringstream oss;
                            oss << "sessionId=" << state.config.sessionId
                                << " sender=" << state.config.senderIndex
                                << " receiver=" << state.config.receiverIndex
                                << " reason=" << state.invalidReason;
                            stats.failureSamples.push_back(oss.str());
                        }
                        continue;
                    }

                    if (state.valid && state.pathTrace.found)
                    {
                        ++stats.routeFound;
                    }
                    if (state.reservationEstablished)
                    {
                        ++stats.reservationEstablished;
                    }

                    bool senderCleared = true;
                    bool receiverCleared = true;
                    bool routersCleared = true;
                    if (state.valid)
                    {
                        senderCleared =
                            !rsvpApps[state.config.senderIndex]->HasEstablishedReservation(state.config.sessionId);
                        receiverCleared =
                            !rsvpApps[state.config.receiverIndex]->HasPathState(state.config.sessionId);
                    }

                    for (uint32_t nodeId : state.pathRouters)
                    {
                        Ptr<RsvpQosForwarder> f = forwarders[nodeId];
                        if (f && (f->IsProtectedSession(state.config.sessionId) ||
                                  f->HasSessionReceiver(state.config.sessionId)))
                        {
                            routersCleared = false;
                            state.errors.push_back("teardown left forwarder state on node " +
                                                   std::to_string(nodeId));
                        }

                        auto routeIt = state.routerRoutes.find(nodeId);
                        if (routeIt != state.routerRoutes.end())
                        {
                            const uint32_t outIf = routeIt->second.interfaceIndex;
                            if (outIf != RsvpApp::RSVP_INVALID_INTERFACE &&
                                (rsvpApps[nodeId]->HasInterfaceReservation(outIf, state.config.sessionId) ||
                                 rsvpApps[nodeId]->GetInterfaceReservedBandwidth(outIf) > 0))
                            {
                                routersCleared = false;
                                state.errors.push_back("teardown left interface reservation on node " +
                                                       std::to_string(nodeId));
                            }
                        }
                    }

                    state.teardownClean = senderCleared && receiverCleared && routersCleared;

                    if (state.protectedStateOnAllPathRouters)
                    {
                        ++stats.sessionsWithProtectedStateOnAllPathRouters;
                    }
                    if (state.registryOnAllPathRouters)
                    {
                        ++stats.sessionsWithReceiverRegistryOnAllPathRouters;
                    }
                    if (state.teardownClean)
                    {
                        ++stats.sessionsTornDownCleanly;
                    }

                    const bool failed = !state.valid || !state.reservationEstablished || !state.forwardersReady ||
                                        !state.receiverGotPackets || !state.teardownClean;
                    if (failed)
                    {
                        ++stats.failures;
                        if (stats.failureSamples.size() < maxFailureSamples)
                        {
                            std::ostringstream oss;
                            oss << "sessionId=" << state.config.sessionId
                                << " sender=" << state.config.senderIndex
                                << " receiver=" << state.config.receiverIndex;
                            if (!state.valid)
                            {
                                oss << " reason=" << state.invalidReason;
                            }
                            else if (!state.errors.empty())
                            {
                                oss << " reason=" << state.errors.front();
                            }
                            stats.failureSamples.push_back(oss.str());
                        }
                    }
                }

                std::cout << "=== Concurrent data-plane load mode ===" << std::endl;
                std::cout << "Mode: " << concurrentLoadMode << std::endl;
                std::cout << "Configured per-session reserved: " << perSessionReservedKbps
                          << " Kbps" << std::endl;
                std::cout << "Configured per-session offered: " << perSessionProtectedOfferedKbps
                          << " Kbps" << std::endl;
                std::cout << "Effective per-session offered: " << effectivePerSessionOfferedKbps
                          << " Kbps" << std::endl;
                std::cout << "Number of sessions: " << stats.totalSessions << std::endl;
                std::cout << "Expected aggregate reserved: " << expectedAggregateReservedKbps
                          << " Kbps" << std::endl;
                std::cout << "Expected aggregate offered: " << expectedAggregateOfferedKbps
                          << " Kbps" << std::endl;
                std::cout << "Forwarder output rate: " << forwarderRateKbps << " Kbps"
                          << std::endl;
                std::cout << "Note: per-session fairness is not evaluated in this phase"
                          << std::endl;

                std::cout << "=== Concurrent data-plane summary ===" << std::endl;
                std::cout << "Total sessions: " << stats.totalSessions << std::endl;
                std::cout << "Route found: " << stats.routeFound << "/" << stats.totalSessions
                          << std::endl;
                std::cout << "Reservation established: " << stats.reservationEstablished << "/"
                          << stats.totalSessions << std::endl;
                std::cout << "Protected state installed on path routers: "
                          << stats.sessionsWithProtectedStateOnAllPathRouters << "/"
                          << stats.totalSessions << std::endl;
                std::cout << "Receiver registry installed on path routers: "
                          << stats.sessionsWithReceiverRegistryOnAllPathRouters << "/"
                          << stats.totalSessions << std::endl;
                std::cout << "Receiver protected bytes delta: " << stats.receiverProtectedBytesDelta
                          << std::endl;
                std::cout << "Aggregate protected throughput: " << std::fixed << std::setprecision(3)
                          << stats.aggregateProtectedThroughputKbps << " Kbps" << std::endl;
                std::cout << "Teardown clean: " << stats.sessionsTornDownCleanly << "/"
                          << stats.totalSessions << std::endl;
                std::cout << "Failures: " << stats.failures << "/" << stats.totalSessions
                          << std::endl;

                if (!stats.failureSamples.empty())
                {
                    std::cout << "=== Failure samples ===" << std::endl;
                    for (const auto& sample : stats.failureSamples)
                    {
                        std::cout << sample << std::endl;
                    }
                }

                std::cout << "=== Verification ===" << std::endl;
                PrintVerificationLine(stats.routeFound == stats.totalSessions,
                                      "concurrent multi-session data-plane route tracing succeeded");
                PrintVerificationLine(stats.reservationEstablished == stats.totalSessions,
                                      "concurrent multi-session RSVP reservation succeeded");
                PrintVerificationLine(stats.sessionsWithProtectedStateOnAllPathRouters ==
                                          stats.totalSessions,
                                      "path routers keep protected state for all concurrent sessions");
                PrintVerificationLine(stats.sessionsWithReceiverRegistryOnAllPathRouters ==
                                          stats.totalSessions,
                                      "path routers keep receiver registry for all concurrent sessions");
                PrintVerificationLine(stats.receiverProtectedBytesDelta > 0,
                                      "receiver protected sink received concurrent protected packets");
                PrintVerificationLine(aggregateThroughputNearTarget,
                                      "aggregate protected throughput matches reserved/forwarder limit");
                PrintVerificationLine(stats.sessionsTornDownCleanly == stats.totalSessions,
                                      "concurrent multi-session teardown cleaned forwarder state");

                const bool fullPass = (stats.totalSessions > 0) && (stats.failures == 0) &&
                                      aggregateThroughputNearTarget;
                const std::string modeSummary =
                    (concurrentLoadMode == "stress")
                        ? "fullGround300 concurrent multi-session data-plane stress state-stability"
                          " passed"
                        : "fullGround300 concurrent multi-session data-plane smoke passed";
                PrintVerificationLine(fullPass, modeSummary);
            });
        }
        else
        {
            for (uint32_t i = 0; i < numDataSessions; ++i)
            {
                const double base = dataPlaneSessionStart + (i * dataSessionWindow);
                const Time tStartPath = Seconds(base + 0.2);
                const Time tBaseline = Seconds(base + 1.9);
                const Time tSnapshot = Seconds(base + 5.0);
                const Time tPathTear = Seconds(base + 6.0);
                const Time tTeardownSnapshot = Seconds(base + 7.0);
                const Time tStopRefresh = tPathTear - MilliSeconds(200);

                Simulator::Schedule(tStartPath, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }

                    auto& state = sessionStates[i];
                    std::cout << "=== Data-plane session " << (i + 1) << " ===" << std::endl;
                    std::cout << "sessionId=" << state.config.sessionId
                              << " sender=" << state.config.senderIndex
                              << " receiver=" << state.config.receiverIndex
                              << " path=" << PathToString(state.pathTrace.pathNodes, printPathNodes)
                              << " pathRouters=" << state.pathRouters.size() << std::endl;

                    rsvpApps[state.config.senderIndex]->StartPathRefresh(state.config.sessionId);
                });

                Simulator::Schedule(tBaseline, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    auto& state = sessionStates[i];
                    state.baseline = CaptureDataPlaneSnapshot(state.pathRouters,
                                                              forwarders,
                                                              protectedSinks[state.config.receiverIndex],
                                                              bestEffortSinks[state.config.receiverIndex]);
                });

                Simulator::Schedule(tSnapshot, [&, i, tBaseline, tSnapshot]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    auto& state = sessionStates[i];

                    const auto after = CaptureDataPlaneSnapshot(state.pathRouters,
                                                                forwarders,
                                                                protectedSinks[state.config.receiverIndex],
                                                                bestEffortSinks[state.config.receiverIndex]);
                    const bool senderEstablished =
                        rsvpApps[state.config.senderIndex]->HasEstablishedReservation(state.config.sessionId);
                    const bool receiverHasPath =
                        rsvpApps[state.config.receiverIndex]->HasPathState(state.config.sessionId);
                    state.reservationEstablished = senderEstablished && receiverHasPath;

                    uint32_t protectedCount = 0;
                    uint32_t registryCount = 0;
                    bool allRoutersForwarded = true;
                    for (uint32_t nodeId : state.pathRouters)
                    {
                        Ptr<RsvpQosForwarder> f = forwarders[nodeId];
                        if (f && f->IsProtectedSession(state.config.sessionId))
                        {
                            ++protectedCount;
                        }
                        if (f && f->HasSessionReceiver(state.config.sessionId))
                        {
                            ++registryCount;
                        }
                        const uint64_t beforeBytes = state.baseline.pathRouterProtectedForwardedBytes[nodeId];
                        uint64_t afterBytes = 0;
                        auto forwardedIt = after.pathRouterProtectedForwardedBytes.find(nodeId);
                        if (forwardedIt != after.pathRouterProtectedForwardedBytes.end())
                        {
                            afterBytes = forwardedIt->second;
                        }
                        if (afterBytes <= beforeBytes)
                        {
                            allRoutersForwarded = false;
                        }
                    }
                    state.forwardersReady = (protectedCount == state.pathRouters.size()) &&
                                            (registryCount == state.pathRouters.size());

                    state.receiverProtectedDelta =
                        (after.receiverProtectedRx >= state.baseline.receiverProtectedRx)
                            ? (after.receiverProtectedRx - state.baseline.receiverProtectedRx)
                            : 0;
                    state.receiverGotPackets = state.receiverProtectedDelta > 0;

                    const double duration = tSnapshot.GetSeconds() - tBaseline.GetSeconds();
                    state.throughputKbps =
                        (duration > 0.0) ? (state.receiverProtectedDelta * 8.0 / duration / 1000.0) : 0.0;
                    const double lower = static_cast<double>(state.config.reservedKbps) * 0.5;
                    const double upper = static_cast<double>(state.config.reservedKbps) * 1.4;
                    state.throughputNearReserved =
                        state.throughputKbps >= lower && state.throughputKbps <= upper;

                    std::cout << "reservationEstablished="
                              << (state.reservationEstablished ? "true" : "false")
                              << " pathRoutersWithProtectedSession=" << protectedCount << "/"
                              << state.pathRouters.size()
                              << " pathRoutersWithReceiverRegistry=" << registryCount << "/"
                              << state.pathRouters.size()
                              << " receiverProtectedBytesDelta=" << state.receiverProtectedDelta
                              << " protectedThroughput=" << std::fixed << std::setprecision(3)
                              << state.throughputKbps << " Kbps" << std::endl;

                    if (!allRoutersForwarded)
                    {
                        state.errors.push_back("protected packets did not traverse all path routers");
                    }
                    if (!state.reservationEstablished)
                    {
                        state.errors.push_back("reservation not established");
                    }
                    if (!state.forwardersReady)
                    {
                        state.errors.push_back("forwarder protected/registry state missing");
                    }
                    if (!state.receiverGotPackets)
                    {
                        state.errors.push_back("receiver got zero protected bytes");
                    }
                    if (!state.throughputNearReserved)
                    {
                        state.errors.push_back("throughput outside tolerance");
                    }
                });

                Simulator::Schedule(tPathTear, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    rsvpApps[sessionStates[i].config.senderIndex]->SendPathTear(
                        sessionStates[i].config.sessionId);
                });

                Simulator::Schedule(tTeardownSnapshot, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    auto& state = sessionStates[i];

                    const bool senderCleared =
                        !rsvpApps[state.config.senderIndex]->HasEstablishedReservation(state.config.sessionId);
                    const bool receiverCleared =
                        !rsvpApps[state.config.receiverIndex]->HasPathState(state.config.sessionId);
                    bool routersCleared = true;
                    for (uint32_t nodeId : state.pathRouters)
                    {
                        Ptr<RsvpQosForwarder> f = forwarders[nodeId];
                        if (f && (f->IsProtectedSession(state.config.sessionId) ||
                                  f->HasSessionReceiver(state.config.sessionId)))
                        {
                            routersCleared = false;
                            state.errors.push_back("teardown left forwarder state on node " +
                                                   std::to_string(nodeId));
                        }

                        auto routeIt = state.routerRoutes.find(nodeId);
                        if (routeIt != state.routerRoutes.end())
                        {
                            const uint32_t outIf = routeIt->second.interfaceIndex;
                            if (outIf != RsvpApp::RSVP_INVALID_INTERFACE &&
                                (rsvpApps[nodeId]->HasInterfaceReservation(outIf, state.config.sessionId) ||
                                 rsvpApps[nodeId]->GetInterfaceReservedBandwidth(outIf) > 0))
                            {
                                routersCleared = false;
                                state.errors.push_back("teardown left interface reservation on node " +
                                                       std::to_string(nodeId));
                            }
                        }
                    }
                    state.teardownClean = senderCleared && receiverCleared && routersCleared;
                    if (!state.teardownClean && state.errors.empty())
                    {
                        state.errors.push_back("teardown not clean");
                    }

                    std::cout << "teardownClean=" << (state.teardownClean ? "true" : "false")
                              << std::endl;
                });

                Simulator::Schedule(tStopRefresh, [&, i]() {
                    if (i >= sessionStates.size() || !sessionStates[i].valid)
                    {
                        return;
                    }
                    rsvpApps[sessionStates[i].config.senderIndex]->StopPathRefresh(
                        sessionStates[i].config.sessionId);
                });
            }

            const Time summaryTime =
                Seconds(dataPlaneSessionStart + (numDataSessions * dataSessionWindow) + 0.2);
            Simulator::Schedule(summaryTime, [&]() {
                MultiDataPlaneStats stats;
                stats.total = sessionStates.size();

                for (const auto& state : sessionStates)
                {
                    if (state.valid && state.pathTrace.found)
                    {
                        ++stats.routeFound;
                    }
                    if (state.reservationEstablished)
                    {
                        ++stats.reservationEstablished;
                    }
                    if (state.forwardersReady)
                    {
                        ++stats.forwardersReady;
                    }
                    if (state.receiverGotPackets)
                    {
                        ++stats.receiverGotPackets;
                    }
                    if (state.throughputNearReserved)
                    {
                        ++stats.throughputNearReserved;
                    }
                    if (state.teardownClean)
                    {
                        ++stats.teardownClean;
                    }

                    if (!state.valid || !state.reservationEstablished || !state.forwardersReady ||
                        !state.receiverGotPackets || !state.throughputNearReserved || !state.teardownClean)
                    {
                        ++stats.failed;
                        std::ostringstream oss;
                        oss << "sessionId=" << state.config.sessionId
                            << " sender=" << state.config.senderIndex
                            << " receiver=" << state.config.receiverIndex;
                        if (!state.valid)
                        {
                            oss << " reason=" << state.invalidReason;
                        }
                        else if (!state.errors.empty())
                        {
                            oss << " reason=" << state.errors.front();
                        }
                        if (stats.failureSamples.size() < maxFailureSamples)
                        {
                            stats.failureSamples.push_back(oss.str());
                        }
                    }
                }

                std::cout << "=== Sequential multi-session data-plane summary ===" << std::endl;
                std::cout << "Total sessions: " << stats.total << std::endl;
                std::cout << "Route found: " << stats.routeFound << "/" << stats.total << std::endl;
                std::cout << "Reservation established: " << stats.reservationEstablished << "/"
                          << stats.total << std::endl;
                std::cout << "Path forwarders ready: " << stats.forwardersReady << "/"
                          << stats.total << std::endl;
                std::cout << "Receiver got protected packets: " << stats.receiverGotPackets << "/"
                          << stats.total << std::endl;
                std::cout << "Throughput near reserved: " << stats.throughputNearReserved << "/"
                          << stats.total << std::endl;
                std::cout << "Teardown clean: " << stats.teardownClean << "/" << stats.total
                          << std::endl;
                std::cout << "Failures: " << stats.failed << "/" << stats.total << std::endl;

                if (!stats.failureSamples.empty())
                {
                    std::cout << "=== Failure samples ===" << std::endl;
                    for (const auto& sample : stats.failureSamples)
                    {
                        std::cout << sample << std::endl;
                    }
                }

                std::cout << "=== Verification ===" << std::endl;
                PrintVerificationLine(stats.routeFound == stats.total,
                                      "sequential multi-session data-plane route tracing succeeded");
                PrintVerificationLine(stats.reservationEstablished == stats.total,
                                      "sequential multi-session RSVP reservation succeeded");
                PrintVerificationLine(stats.receiverGotPackets == stats.total,
                                      "sequential multi-session protected packets reached receivers");
                PrintVerificationLine(stats.throughputNearReserved == stats.total,
                                      "sequential multi-session throughput near reserved bandwidth");
                PrintVerificationLine(stats.teardownClean == stats.total,
                                      "sequential multi-session teardown cleaned forwarder state");

                const bool fullPass = (stats.total > 0) && (stats.failed == 0);
                PrintVerificationLine(fullPass,
                                      "fullGround300 sequential multi-session data-plane smoke passed");
            });
        }
    }

    if (debugConcurrentDataPlane && concurrentDataPlane && multiSessionDataPlane)
    {
        Simulator::Schedule(Seconds(concurrentDataStartSec), []() {
            std::cout << "[concurrent-debug] reached concurrentDataStart t="
                      << Simulator::Now().GetSeconds() << "s" << std::endl;
        });
        for (uint32_t i = 1; i <= 6; ++i)
        {
            const double marker = concurrentDataStartSec + static_cast<double>(i);
            Simulator::Schedule(Seconds(marker), [marker]() {
                std::cout << "[concurrent-debug] heartbeat target t=" << marker
                          << " reached at now=" << Simulator::Now().GetSeconds() << "s"
                          << std::endl;
            });
        }
        Simulator::Schedule(Seconds(concurrentSnapshotTimeSec), []() {
            std::cout << "[concurrent-debug] reached concurrentSnapshotTime t="
                      << Simulator::Now().GetSeconds() << "s" << std::endl;
        });
        Simulator::Schedule(Seconds(concurrentTearTimeSec), []() {
            std::cout << "[concurrent-debug] reached concurrentTearTime t="
                      << Simulator::Now().GetSeconds() << "s" << std::endl;
        });
        Simulator::Schedule(Seconds(concurrentTeardownSnapshotTimeSec), []() {
            std::cout << "[concurrent-debug] reached concurrentTeardownSnapshotTime t="
                      << Simulator::Now().GetSeconds() << "s" << std::endl;
        });
    }

    Simulator::Stop(simStop);
    if (debugConcurrentDataPlane && concurrentDataPlane && multiSessionDataPlane)
    {
        std::cout << "[concurrent-debug] entering Simulator::Run with simStop="
                  << simStop.GetSeconds() << "s" << std::endl;
    }
    Simulator::Run();
    if (debugConcurrentDataPlane && concurrentDataPlane && multiSessionDataPlane)
    {
        std::cout << "[concurrent-debug] leaving Simulator::Run at t="
                  << Simulator::Now().GetSeconds() << "s" << std::endl;
    }
    Simulator::Destroy();

    return 0;
}
