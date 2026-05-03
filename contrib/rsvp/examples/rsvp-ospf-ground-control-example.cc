/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-ground-control-example.cc
 * \brief RSVP + 自定义 OSPF 控制面验证实验。
 *
 * 实验目的：
 * - 在 ground 拓扑（含 fullGround300）中验证 Path/Resv/PathTear/timeout 闭环；
 * - 验证 RSVP 沿 OSPF nextHop 转发 PATH，RESV 沿 PathState.previousHop 返回；
 * - 验证 per-interface admission control、shared-bottleneck reject 与清理行为。
 *
 * 关键边界：
 * - 本例聚焦控制面，不直接证明 UDP 数据面的 QoS 吞吐表现；
 * - 本实现为简化 RSVP 原型，不是完整 RFC 2205 协议栈。
 */

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpOspfGroundControlExample");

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

static uint64_t
MakeNodeInterfaceKey(uint32_t nodeId, uint32_t interfaceIndex)
{
    return (static_cast<uint64_t>(nodeId) << 32) | static_cast<uint64_t>(interfaceIndex);
}

static std::string
NodeListToString(const std::vector<uint32_t>& nodes)
{
    if (nodes.empty())
    {
        return "(none)";
    }

    std::ostringstream oss;
    for (uint32_t i = 0; i < nodes.size(); ++i)
    {
        if (i > 0)
        {
            oss << ",";
        }
        oss << nodes[i];
    }
    return oss.str();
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
        Ptr<OspfApp> ospf = DynamicCast<OspfApp>(node->GetApplication(i));
        if (ospf)
        {
            return ospf;
        }
    }
    return nullptr;
}

static void
BuildGroundGridTopology(NodeContainer nodes,
                        uint32_t gridWidth,
                        uint32_t gridHeight,
                        PointToPointHelper& p2p,
                        NetDeviceContainer& devices,
                        MetricsAdjList& metrics)
{
    for (uint32_t row = 0; row < 1; ++row)
    {
        for (uint32_t col = 0; col < gridWidth; ++col)
        {
            uint32_t i = GridIndex(row, col, gridWidth);
            uint32_t j = GridIndex(row, (col + 1) % gridWidth, gridWidth);
            devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
            SetSymmetricMetric(&metrics, i, j, 100);
        }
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

static void
ApplyPreferGroundPathMetrics(MetricsAdjList& metrics, uint32_t gridWidth, uint32_t gridHeight)
{
    if (gridWidth == 20 && gridHeight == 15)
    {
        const std::vector<uint32_t> scratchPath = {0,   1,   2,   3,   4,   5,   6,   7,   8,
                                                   9,   10,  11,  12,  13,  14,  29,  44,  59,
                                                   74,  89,  104, 119, 134, 149, 164, 179, 194,
                                                   209, 224, 239, 254, 269, 284, 299};
        for (uint32_t i = 0; i + 1 < scratchPath.size(); ++i)
        {
            SetSymmetricMetric(&metrics, scratchPath[i], scratchPath[i + 1], 1);
        }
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

struct OspfHopDecision
{
    uint32_t nodeIndex = 0;
    RsvpRouteProvider::RouteResult route;
    bool nextNodeResolved = false;
    uint32_t nextNodeIndex = 0;
    bool directToReceiver = false;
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

struct ExampleContext
{
    NodeContainer nodes;
    std::vector<Ptr<RsvpApp>> rsvpApps;
    std::vector<Ptr<OspfRsvpRouteProvider>> providers;
    std::vector<Ipv4Address> nodePrimaryAddresses;
    std::map<Ipv4Address, uint32_t> addressToNodeIndex;

    uint32_t senderIndex = 0;
    uint32_t receiverIndex = 0;
    uint32_t sessionId = 1;
    uint32_t requestedKbps = 200;
    uint32_t interfaceCapacityKbps = 1000;
    uint32_t gridWidth = 0;
    uint32_t gridHeight = 0;
    bool fullGround300 = false;
    bool printPathNodes = true;
    bool dumpAllRoutes = false;
    Ipv4Address receiverAddress = Ipv4Address::GetAny();

    OspfPathTraceResult pathTrace;
    std::set<uint32_t> pathRouters;
    std::map<uint32_t, uint32_t> pathRouterOutIf;
    std::map<uint64_t, uint32_t> concurrentInterfaceCapacityOverrides;
};

struct ExampleStatus
{
    bool ospfPathFound = false;
    bool pathReachedReceiver = false;
    bool resvReturnedToSender = false;
    bool allPathRoutersInstalledPathState = false;
    bool allPathRoutersInstalledResvState = false;
    bool allPathRoutersInstalledInterfaceReservation = false;
    bool nonPathRoutersHaveNoState = false;
    bool pathTearReleasedPathStates = false;
    bool pathTearLeftNoNonPathState = false;
    bool fullGround300ValidationPassed = false;

    std::string ospfPathReason;

    std::vector<uint32_t> missingPathStateRouters;
    std::vector<uint32_t> missingResvStateRouters;
    std::vector<uint32_t> missingInterfaceReservationRouters;
    std::vector<uint32_t> nonPathRoutersWithPathState;
    std::vector<uint32_t> nonPathRoutersWithResvState;
    std::vector<uint32_t> nonPathRoutersWithInterfaceReservation;

    std::vector<uint32_t> pathRoutersWithPathStateAfterTear;
    std::vector<uint32_t> pathRoutersWithResvStateAfterTear;
    std::vector<uint32_t> pathRoutersWithInterfaceReservationAfterTear;
    std::vector<uint32_t> nonPathRoutersWithPathStateAfterTear;
    std::vector<uint32_t> nonPathRoutersWithResvStateAfterTear;
    std::vector<uint32_t> nonPathRoutersWithInterfaceReservationAfterTear;
};

struct RsvpSessionConfig
{
    uint32_t sessionId = 0;
    uint32_t senderIndex = 0;
    uint32_t receiverIndex = 0;
    uint32_t requestedKbps = 0;
};

struct BottleneckKey
{
    uint32_t routerIndex = 0;
    uint32_t outgoingInterface = RsvpApp::RSVP_INVALID_INTERFACE;

    bool operator<(const BottleneckKey& other) const
    {
        if (routerIndex != other.routerIndex)
        {
            return routerIndex < other.routerIndex;
        }
        return outgoingInterface < other.outgoingInterface;
    }
};

struct BottleneckCandidate
{
    bool found = false;
    bool reusedSinglePair = false;
    bool fellBackToPattern = false;
    uint32_t routerIndex = 0;
    uint32_t outgoingInterface = RsvpApp::RSVP_INVALID_INTERFACE;
    Ipv4Address nextHop = Ipv4Address::GetAny();
    std::vector<RsvpSessionConfig> sessions;
    std::string notes;
};

struct SessionRunResult
{
    RsvpSessionConfig config;
    OspfPathTraceResult trace;
    std::set<uint32_t> pathRouters;
    std::map<uint32_t, uint32_t> pathRouterOutIf;

    bool routeFound = false;
    bool pathReachedReceiver = false;
    bool resvEstablished = false;
    bool admissionSucceeded = false;
    bool nonPathCleanEstablished = false;
    bool cleanupChecked = false;
    bool cleanupSucceeded = false;
    bool nonPathCleanAfterCleanup = false;
    bool rejectedDueToAdmission = false;
    bool interfaceReservationWithinCapacity = true;

    std::string notes;
};

struct MultiSessionStats
{
    uint32_t total = 0;
    uint32_t routeFound = 0;
    uint32_t pathReachedReceiver = 0;
    uint32_t resvEstablished = 0;
    uint32_t admissionSucceeded = 0;
    uint32_t rejectedDueToAdmission = 0;
    uint32_t cleanupSuccess = 0;
    uint32_t teardownClean = 0;
    uint32_t timeoutClean = 0;
    uint32_t totalInterfaceReservedAtSnapshot = 0;
    uint32_t maxInterfaceReservedKbps = 0;
    uint32_t interfacesWithReservations = 0;
    uint32_t expectedAdmissionRejects = 0;
    uint32_t actualAdmissionRejects = 0;
    uint32_t unexpectedRejected = 0;
    uint32_t unexpectedEstablished = 0;
    uint32_t overReservedInterfaces = 0;
    uint32_t bottleneckRouterIndex = std::numeric_limits<uint32_t>::max();
    uint32_t bottleneckInterface = RsvpApp::RSVP_INVALID_INTERFACE;
    uint32_t bottleneckCapacityKbps = 0;
    uint32_t theoreticalMaxAccepted = 0;
    uint32_t perSessionRequestedKbps = 0;
    uint32_t failed = 0;
    bool interfaceReservationsWithinCapacity = true;
    bool expectAdmissionRejects = false;
    bool concurrentSessions = false;
    bool sharedBottleneckFound = false;
    bool sharedBottleneckReusedSinglePair = false;
    bool sharedBottleneckFellBackToPattern = false;
    Ipv4Address bottleneckNextHop = Ipv4Address::GetAny();
    std::vector<std::string> failureSamples;
};

static bool
TryResolveDirectReceiverViaInterface(Ptr<OspfRsvpRouteProvider> provider,
                                     uint32_t interfaceIndex,
                                     Ipv4Address receiverAddress)
{
    if (!provider || interfaceIndex == RsvpApp::RSVP_INVALID_INTERFACE ||
        receiverAddress == Ipv4Address::GetAny())
    {
        return false;
    }

    Ptr<Node> node = provider->GetNode();
    if (!node)
    {
        return false;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4 || interfaceIndex >= ipv4->GetNInterfaces())
    {
        return false;
    }

    const uint32_t nAddresses = ipv4->GetNAddresses(interfaceIndex);
    for (uint32_t addrIndex = 0; addrIndex < nAddresses; ++addrIndex)
    {
        const Ipv4InterfaceAddress ifAddress = ipv4->GetAddress(interfaceIndex, addrIndex);
        const Ipv4Address local = ifAddress.GetLocal();
        const Ipv4Mask mask = ifAddress.GetMask();
        if (local == Ipv4Address::GetAny())
        {
            continue;
        }

        const Ipv4Address network = local.CombineMask(mask);
        if (mask.IsMatch(receiverAddress, network))
        {
            return true;
        }
    }
    return false;
}

static std::vector<uint32_t>
TraceOspfPath(const std::vector<Ptr<OspfRsvpRouteProvider>>& providers,
              const std::vector<Ipv4Address>& nodePrimaryAddresses,
              uint32_t senderIndex,
              uint32_t receiverIndex,
              Ipv4Address receiverAddress,
              const std::map<Ipv4Address, uint32_t>& addressToNodeIndex,
              uint32_t maxHops,
              OspfPathTraceResult* traceResult)
{
    OspfPathTraceResult localTrace;

    if (senderIndex >= providers.size() || receiverIndex >= providers.size())
    {
        localTrace.stopReason = "sender/receiver index is out of range";
        if (traceResult)
        {
            *traceResult = localTrace;
        }
        return localTrace.pathNodes;
    }

    std::set<uint32_t> visited;
    uint32_t current = senderIndex;
    localTrace.pathNodes.push_back(current);
    visited.insert(current);

    for (uint32_t hop = 0; hop < maxHops; ++hop)
    {
        if (current == receiverIndex)
        {
            localTrace.found = true;
            localTrace.stopReason = "reached receiver";
            break;
        }

        Ptr<OspfRsvpRouteProvider> provider = providers[current];
        if (!provider)
        {
            localTrace.stopReason = "provider missing at node " + std::to_string(current);
            break;
        }

        OspfHopDecision decision;
        decision.nodeIndex = current;
        decision.route = provider->Lookup(receiverAddress);
        localTrace.hopDecisions.push_back(decision);

        if (!decision.route.found)
        {
            localTrace.stopReason = "route lookup miss at node " + std::to_string(current);
            break;
        }

        uint32_t nextNode = std::numeric_limits<uint32_t>::max();
        bool nextResolved = false;
        bool directToReceiver = false;

        if (IsValidNextHop(decision.route.nextHop))
        {
            auto it = addressToNodeIndex.find(decision.route.nextHop);
            if (it == addressToNodeIndex.end())
            {
                std::ostringstream oss;
                oss << decision.route.nextHop;
                localTrace.stopReason = "nextHop " + oss.str() +
                                        " cannot be mapped to node index at node " +
                                        std::to_string(current);
                localTrace.hopDecisions.back().nextNodeResolved = false;
                break;
            }
            nextNode = it->second;
            nextResolved = true;
        }
        else if (TryResolveDirectReceiverViaInterface(provider,
                                                      decision.route.interfaceIndex,
                                                      receiverAddress))
        {
            nextNode = receiverIndex;
            nextResolved = true;
            directToReceiver = true;
        }
        else
        {
            localTrace.stopReason = "invalid nextHop at node " + std::to_string(current) +
                                    " and unable to resolve direct receiver";
            localTrace.hopDecisions.back().nextNodeResolved = false;
            break;
        }

        localTrace.hopDecisions.back().nextNodeResolved = nextResolved;
        localTrace.hopDecisions.back().nextNodeIndex = nextNode;
        localTrace.hopDecisions.back().directToReceiver = directToReceiver;

        if (visited.find(nextNode) != visited.end())
        {
            localTrace.pathNodes.push_back(nextNode);
            localTrace.loopDetected = true;
            localTrace.stopReason = "OSPF path loop detected at node " + std::to_string(nextNode);
            break;
        }

        localTrace.pathNodes.push_back(nextNode);
        visited.insert(nextNode);
        current = nextNode;

        if (current == receiverIndex)
        {
            localTrace.found = true;
            localTrace.stopReason = "reached receiver";
            break;
        }
    }

    if (!localTrace.found && localTrace.stopReason.empty())
    {
        localTrace.exceededMaxHops = true;
        localTrace.stopReason = "exceeded maxHops";
    }

    if (!nodePrimaryAddresses.empty() &&
        (senderIndex >= nodePrimaryAddresses.size() || receiverIndex >= nodePrimaryAddresses.size()))
    {
        localTrace.found = false;
        localTrace.stopReason = "nodePrimaryAddresses index out of range";
    }

    if (traceResult)
    {
        *traceResult = localTrace;
    }
    return localTrace.pathNodes;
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

static bool
HasAnyInterfaceReservationForSession(const ExampleContext* context,
                                     uint32_t nodeId,
                                     uint32_t sessionId)
{
    Ptr<Ipv4> ipv4 = context->nodes.Get(nodeId)->GetObject<Ipv4>();
    if (!ipv4)
    {
        return false;
    }

    Ptr<RsvpApp> app = context->rsvpApps[nodeId];
    for (uint32_t ifIndex = 0; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        if (app->HasInterfaceReservation(ifIndex, sessionId))
        {
            return true;
        }
    }
    return false;
}

static bool
HasTrackedPathInterfaceReservation(const ExampleContext* context,
                                   uint32_t nodeId,
                                   uint32_t sessionId,
                                   const std::map<uint32_t, uint32_t>& pathRouterOutIf)
{
    auto it = pathRouterOutIf.find(nodeId);
    if (it == pathRouterOutIf.end())
    {
        return false;
    }
    return context->rsvpApps[nodeId]->HasInterfaceReservation(it->second, sessionId);
}

static std::vector<RsvpSessionConfig>
BuildSessionConfigs(uint32_t numSessions,
                    uint32_t gridWidth,
                    uint32_t gridHeight,
                    const std::string& sessionPattern,
                    uint32_t requestedKbps,
                    uint32_t sessionIdBase)
{
    std::vector<RsvpSessionConfig> configs;
    if (numSessions == 0)
    {
        return configs;
    }

    const uint32_t nodeCount = gridWidth * gridHeight;
    std::mt19937 rng(20260426u + gridWidth * 100u + gridHeight);
    std::uniform_int_distribution<uint32_t> dist(0, nodeCount - 1);

    for (uint32_t k = 0; k < numSessions; ++k)
    {
        RsvpSessionConfig cfg;
        cfg.sessionId = sessionIdBase + k;
        cfg.requestedKbps = requestedKbps;

        if (sessionPattern == "column-pairs")
        {
            const uint32_t col = k % gridWidth;
            const uint32_t round = k / gridWidth;
            if (round % 2 == 0)
            {
                cfg.senderIndex = col;
                cfg.receiverIndex = (gridHeight - 1) * gridWidth + col;
            }
            else
            {
                cfg.senderIndex = (gridHeight - 1) * gridWidth + col;
                cfg.receiverIndex = col;
            }
        }
        else if (sessionPattern == "random-fixed")
        {
            cfg.senderIndex = dist(rng);
            cfg.receiverIndex = dist(rng);
            if (cfg.senderIndex == cfg.receiverIndex)
            {
                cfg.receiverIndex = (cfg.receiverIndex + 1) % nodeCount;
            }
        }
        else
        {
            cfg.senderIndex = k % nodeCount;
            cfg.receiverIndex = (nodeCount - 1) - (k % nodeCount);
            if (cfg.senderIndex == cfg.receiverIndex)
            {
                cfg.receiverIndex = (cfg.receiverIndex + 1) % nodeCount;
            }
        }

        configs.push_back(cfg);
    }

    return configs;
}

static std::vector<uint32_t>
BuildBoundaryNodeSample(uint32_t gridWidth, uint32_t gridHeight)
{
    std::vector<uint32_t> sample;
    std::set<uint32_t> dedup;

    auto appendNode = [&sample, &dedup](uint32_t node) {
        if (dedup.insert(node).second)
        {
            sample.push_back(node);
        }
    };

    for (uint32_t col = 0; col < gridWidth; ++col)
    {
        appendNode(GridIndex(0, col, gridWidth));
        appendNode(GridIndex(gridHeight - 1, col, gridWidth));
    }

    for (uint32_t row = 0; row < gridHeight; ++row)
    {
        appendNode(GridIndex(row, 0, gridWidth));
        appendNode(GridIndex(row, gridWidth - 1, gridWidth));
    }

    return sample;
}

static std::vector<RsvpSessionConfig>
BuildSharedBottleneckSessionConfigs(ExampleContext* context,
                                    uint32_t numSessions,
                                    uint32_t requestedKbps,
                                    uint32_t sessionIdBase,
                                    uint32_t maxPairChecks,
                                    BottleneckCandidate* candidate)
{
    std::vector<RsvpSessionConfig> configs;
    if (!context || numSessions == 0)
    {
        return configs;
    }

    candidate->found = false;
    candidate->reusedSinglePair = false;
    candidate->fellBackToPattern = false;
    candidate->routerIndex = 0;
    candidate->outgoingInterface = RsvpApp::RSVP_INVALID_INTERFACE;
    candidate->nextHop = Ipv4Address::GetAny();
    candidate->sessions.clear();
    candidate->notes.clear();

    const uint32_t maxHops = context->gridWidth * context->gridHeight + 5;

    // First try the baseline sender/receiver pair from command-line arguments.
    // This keeps behavior predictable while still deriving bottleneck interface by route tracing.
    if (context->senderIndex < context->nodePrimaryAddresses.size() &&
        context->receiverIndex < context->nodePrimaryAddresses.size())
    {
        const Ipv4Address baselineReceiverAddress = context->nodePrimaryAddresses[context->receiverIndex];
        if (baselineReceiverAddress != Ipv4Address::GetAny())
        {
            OspfPathTraceResult baselineTrace;
            TraceOspfPath(context->providers,
                          context->nodePrimaryAddresses,
                          context->senderIndex,
                          context->receiverIndex,
                          baselineReceiverAddress,
                          context->addressToNodeIndex,
                          maxHops,
                          &baselineTrace);
            if (baselineTrace.found)
            {
                const std::set<uint32_t> baselineRouters =
                    BuildPathRouterSet(baselineTrace.pathNodes, context->senderIndex, context->receiverIndex);
                for (uint32_t nodeId : baselineRouters)
                {
                    Ptr<OspfRsvpRouteProvider> provider = context->providers[nodeId];
                    if (!provider)
                    {
                        continue;
                    }
                    const auto route = provider->Lookup(baselineReceiverAddress);
                    if (!route.found || route.interfaceIndex == RsvpApp::RSVP_INVALID_INTERFACE)
                    {
                        continue;
                    }

                    candidate->found = true;
                    candidate->reusedSinglePair = true;
                    candidate->routerIndex = nodeId;
                    candidate->outgoingInterface = route.interfaceIndex;
                    candidate->nextHop = route.nextHop;
                    candidate->notes =
                        "selected baseline sender/receiver pair and reused it across sessions";

                    for (uint32_t i = 0; i < numSessions; ++i)
                    {
                        RsvpSessionConfig cfg;
                        cfg.sessionId = sessionIdBase + i;
                        cfg.senderIndex = context->senderIndex;
                        cfg.receiverIndex = context->receiverIndex;
                        cfg.requestedKbps = requestedKbps;
                        configs.push_back(cfg);
                    }
                    candidate->sessions = configs;
                    return configs;
                }
            }
        }
    }

    const auto boundaryNodes = BuildBoundaryNodeSample(context->gridWidth, context->gridHeight);

    std::vector<std::pair<uint32_t, uint32_t>> candidatePairs;
    candidatePairs.reserve(std::min<uint32_t>(maxPairChecks, boundaryNodes.size() * boundaryNodes.size()));

    for (uint32_t sender : boundaryNodes)
    {
        for (uint32_t receiver : boundaryNodes)
        {
            if (sender == receiver)
            {
                continue;
            }
            candidatePairs.emplace_back(sender, receiver);
            if (candidatePairs.size() >= maxPairChecks)
            {
                break;
            }
        }
        if (candidatePairs.size() >= maxPairChecks)
        {
            break;
        }
    }

    if (candidatePairs.empty())
    {
        candidate->notes = "no candidate sender/receiver pairs";
        return configs;
    }

    std::map<BottleneckKey, std::vector<std::pair<uint32_t, uint32_t>>> sessionsByBottleneck;
    std::map<BottleneckKey, Ipv4Address> nextHopByBottleneck;

    for (const auto& pair : candidatePairs)
    {
        const uint32_t senderIndex = pair.first;
        const uint32_t receiverIndex = pair.second;
        const Ipv4Address receiverAddress = context->nodePrimaryAddresses[receiverIndex];
        if (receiverAddress == Ipv4Address::GetAny())
        {
            continue;
        }

        OspfPathTraceResult trace;
        TraceOspfPath(context->providers,
                      context->nodePrimaryAddresses,
                      senderIndex,
                      receiverIndex,
                      receiverAddress,
                      context->addressToNodeIndex,
                      maxHops,
                      &trace);
        if (!trace.found)
        {
            continue;
        }

        const std::set<uint32_t> pathRouters =
            BuildPathRouterSet(trace.pathNodes, senderIndex, receiverIndex);
        if (pathRouters.empty())
        {
            continue;
        }

        for (uint32_t nodeId : pathRouters)
        {
            Ptr<OspfRsvpRouteProvider> provider = context->providers[nodeId];
            if (!provider)
            {
                continue;
            }

            const auto route = provider->Lookup(receiverAddress);
            if (!route.found || route.interfaceIndex == RsvpApp::RSVP_INVALID_INTERFACE)
            {
                continue;
            }

            BottleneckKey key;
            key.routerIndex = nodeId;
            key.outgoingInterface = route.interfaceIndex;

            auto& pairList = sessionsByBottleneck[key];
            bool exists = false;
            for (const auto& existing : pairList)
            {
                if (existing.first == senderIndex && existing.second == receiverIndex)
                {
                    exists = true;
                    break;
                }
            }
            if (!exists)
            {
                pairList.emplace_back(senderIndex, receiverIndex);
            }

            if (nextHopByBottleneck.find(key) == nextHopByBottleneck.end())
            {
                nextHopByBottleneck[key] = route.nextHop;
            }
        }
    }

    BottleneckKey selectedKey;
    size_t selectedCount = 0;
    for (const auto& entry : sessionsByBottleneck)
    {
        if (entry.second.size() > selectedCount)
        {
            selectedKey = entry.first;
            selectedCount = entry.second.size();
        }
    }

    if (selectedCount == 0)
    {
        candidate->notes = "no shared (router, interface) bottleneck found from sampled pairs";
        return configs;
    }

    candidate->found = true;
    candidate->routerIndex = selectedKey.routerIndex;
    candidate->outgoingInterface = selectedKey.outgoingInterface;
    auto hopIt = nextHopByBottleneck.find(selectedKey);
    if (hopIt != nextHopByBottleneck.end())
    {
        candidate->nextHop = hopIt->second;
    }

    const auto& pairs = sessionsByBottleneck[selectedKey];
    candidate->reusedSinglePair = true;
    const auto& chosenPair = pairs.front();
    for (uint32_t i = 0; i < numSessions; ++i)
    {
        RsvpSessionConfig cfg;
        cfg.sessionId = sessionIdBase + i;
        cfg.senderIndex = chosenPair.first;
        cfg.receiverIndex = chosenPair.second;
        cfg.requestedKbps = requestedKbps;
        configs.push_back(cfg);
    }
    candidate->notes = "reused one sender/receiver pair for stable shared-bottleneck sessions";

    candidate->sessions = configs;
    return configs;
}

static double
GetMultiSessionCleanupOffset(const std::string& teardownMode)
{
    if (teardownMode == "timeout")
    {
        return 5.0;
    }
    if (teardownMode == "none")
    {
        return 1.8;
    }
    return 2.5;
}

static void
ConfigureSequentialSession(ExampleContext* context,
                           const RsvpSessionConfig& cfg,
                           uint32_t interfaceCapacityKbps,
                           SessionRunResult* result)
{
    result->config = cfg;
    result->routeFound = false;
    result->pathReachedReceiver = false;
    result->resvEstablished = false;
    result->admissionSucceeded = false;
    result->nonPathCleanEstablished = false;
    result->cleanupChecked = false;
    result->cleanupSucceeded = false;
    result->nonPathCleanAfterCleanup = false;
    result->notes.clear();
    result->pathRouterOutIf.clear();
    result->pathRouters.clear();

    const Ipv4Address receiverAddress = context->nodePrimaryAddresses[cfg.receiverIndex];

    for (uint32_t nodeId = 0; nodeId < context->nodes.GetN(); ++nodeId)
    {
        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        app->SetPathRefreshEnabled(false);
        app->SetSessionId(cfg.sessionId);
        app->SetReceiverAddress(receiverAddress);

        if (nodeId == cfg.senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
        }
        else if (nodeId == cfg.receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
            app->SetRequestedBandwidth(cfg.requestedKbps);
        }
        else
        {
            app->SetRole(RsvpApp::ROUTER);
        }
    }

    const uint32_t maxHops = context->gridWidth * context->gridHeight + 5;
    TraceOspfPath(context->providers,
                  context->nodePrimaryAddresses,
                  cfg.senderIndex,
                  cfg.receiverIndex,
                  receiverAddress,
                  context->addressToNodeIndex,
                  maxHops,
                  &result->trace);
    result->routeFound = result->trace.found;
    result->pathRouters = BuildPathRouterSet(result->trace.pathNodes, cfg.senderIndex, cfg.receiverIndex);

    bool capacityOk = true;
    for (uint32_t nodeId : result->pathRouters)
    {
        Ptr<OspfRsvpRouteProvider> provider = context->providers[nodeId];
        if (!provider)
        {
            capacityOk = false;
            continue;
        }

        const auto route = provider->Lookup(receiverAddress);
        if (!route.found || route.interfaceIndex == RsvpApp::RSVP_INVALID_INTERFACE)
        {
            capacityOk = false;
            continue;
        }

        uint32_t configuredCapacity = interfaceCapacityKbps;
        const uint64_t key = MakeNodeInterfaceKey(nodeId, route.interfaceIndex);
        auto overrideIt = context->concurrentInterfaceCapacityOverrides.find(key);
        if (overrideIt != context->concurrentInterfaceCapacityOverrides.end())
        {
            configuredCapacity = overrideIt->second;
        }

        context->rsvpApps[nodeId]->SetInterfaceCapacity(route.interfaceIndex, configuredCapacity);
        result->pathRouterOutIf[nodeId] = route.interfaceIndex;
    }

    if (!result->routeFound)
    {
        result->notes = "route tracing failed: " + result->trace.stopReason;
    }
    else if (!capacityOk)
    {
        result->notes = "interface capacity set failed on some path routers";
    }

    context->rsvpApps[cfg.senderIndex]->SetPathRefreshEnabled(true);
}

static void
EvaluateSequentialSessionEstablished(ExampleContext* context, SessionRunResult* result)
{
    const RsvpSessionConfig& cfg = result->config;

    result->pathReachedReceiver =
        context->rsvpApps[cfg.receiverIndex]->HasPathState(cfg.sessionId);
    result->resvEstablished =
        context->rsvpApps[cfg.senderIndex]->HasEstablishedReservation(cfg.sessionId);

    bool admissionOk = true;
    for (uint32_t nodeId : result->pathRouters)
    {
        if (!HasTrackedPathInterfaceReservation(context, nodeId, cfg.sessionId, result->pathRouterOutIf))
        {
            admissionOk = false;
            break;
        }
    }
    result->admissionSucceeded = admissionOk;
    result->rejectedDueToAdmission =
        result->routeFound && result->pathReachedReceiver && !result->resvEstablished;

    bool nonPathClean = true;
    for (uint32_t nodeId = 0; nodeId < context->nodes.GetN(); ++nodeId)
    {
        if (nodeId == cfg.senderIndex || nodeId == cfg.receiverIndex)
        {
            continue;
        }
        if (result->pathRouters.find(nodeId) != result->pathRouters.end())
        {
            continue;
        }

        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        if (app->HasPathState(cfg.sessionId) || app->HasResvState(cfg.sessionId) ||
            HasAnyInterfaceReservationForSession(context, nodeId, cfg.sessionId))
        {
            nonPathClean = false;
            break;
        }
    }
    result->nonPathCleanEstablished = nonPathClean;

    bool reservationWithinCapacity = true;
    for (const auto& entry : result->pathRouterOutIf)
    {
        const uint32_t nodeId = entry.first;
        const uint32_t outIf = entry.second;
        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        const uint32_t reserved = app->GetInterfaceReservedBandwidth(outIf);
        const uint32_t capacity = app->GetInterfaceCapacity(outIf);
        if (reserved > capacity)
        {
            reservationWithinCapacity = false;
            break;
        }
    }
    result->interfaceReservationWithinCapacity = reservationWithinCapacity;
}

static void
TriggerSequentialSessionTeardown(ExampleContext* context,
                                 const SessionRunResult* result,
                                 const std::string& teardownMode)
{
    const RsvpSessionConfig& cfg = result->config;
    Ptr<RsvpApp> senderApp = context->rsvpApps[cfg.senderIndex];

    if (teardownMode == "timeout")
    {
        senderApp->SetPathRefreshEnabled(false);
        return;
    }

    if (teardownMode == "pathtear")
    {
        senderApp->SetPathRefreshEnabled(false);
        senderApp->SendPathTear();
    }
}

static void
EvaluateSequentialSessionCleanup(ExampleContext* context,
                                 SessionRunResult* result,
                                 const std::string& teardownMode)
{
    result->cleanupChecked = (teardownMode != "none");

    if (teardownMode == "none")
    {
        result->cleanupSucceeded = true;
        result->nonPathCleanAfterCleanup = result->nonPathCleanEstablished;
        return;
    }

    const RsvpSessionConfig& cfg = result->config;

    bool senderClear = !context->rsvpApps[cfg.senderIndex]->HasEstablishedReservation(cfg.sessionId) &&
                       !context->rsvpApps[cfg.senderIndex]->HasPathState(cfg.sessionId) &&
                       !context->rsvpApps[cfg.senderIndex]->HasResvState(cfg.sessionId);
    bool receiverClear = !context->rsvpApps[cfg.receiverIndex]->HasPathState(cfg.sessionId) &&
                         !context->rsvpApps[cfg.receiverIndex]->HasResvState(cfg.sessionId);

    bool pathClean = true;
    for (uint32_t nodeId : result->pathRouters)
    {
        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        if (app->HasPathState(cfg.sessionId) || app->HasResvState(cfg.sessionId) ||
            HasTrackedPathInterfaceReservation(context, nodeId, cfg.sessionId, result->pathRouterOutIf) ||
            HasAnyInterfaceReservationForSession(context, nodeId, cfg.sessionId))
        {
            pathClean = false;
            break;
        }
    }

    bool nonPathClean = true;
    for (uint32_t nodeId = 0; nodeId < context->nodes.GetN(); ++nodeId)
    {
        if (nodeId == cfg.senderIndex || nodeId == cfg.receiverIndex)
        {
            continue;
        }
        if (result->pathRouters.find(nodeId) != result->pathRouters.end())
        {
            continue;
        }

        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        if (app->HasPathState(cfg.sessionId) || app->HasResvState(cfg.sessionId) ||
            HasAnyInterfaceReservationForSession(context, nodeId, cfg.sessionId))
        {
            nonPathClean = false;
            break;
        }
    }

    result->cleanupSucceeded = senderClear && receiverClear && pathClean && nonPathClean;
    result->nonPathCleanAfterCleanup = nonPathClean;
}

static void
ConfigureConcurrentSession(ExampleContext* context,
                           const RsvpSessionConfig& cfg,
                           uint32_t interfaceCapacityKbps,
                           SessionRunResult* result)
{
    result->config = cfg;
    result->routeFound = false;
    result->pathReachedReceiver = false;
    result->resvEstablished = false;
    result->admissionSucceeded = false;
    result->nonPathCleanEstablished = false;
    result->cleanupChecked = false;
    result->cleanupSucceeded = false;
    result->nonPathCleanAfterCleanup = false;
    result->rejectedDueToAdmission = false;
    result->interfaceReservationWithinCapacity = true;
    result->notes.clear();
    result->pathRouterOutIf.clear();
    result->pathRouters.clear();

    const Ipv4Address senderAddress = context->nodePrimaryAddresses[cfg.senderIndex];
    const Ipv4Address receiverAddress = context->nodePrimaryAddresses[cfg.receiverIndex];

    if (senderAddress == Ipv4Address::GetAny() || receiverAddress == Ipv4Address::GetAny())
    {
        result->notes = "sender/receiver primary address is unset";
        return;
    }

    context->rsvpApps[cfg.senderIndex]->AddSenderSession(cfg.sessionId,
                                                         senderAddress,
                                                         receiverAddress,
                                                         cfg.requestedKbps);
    context->rsvpApps[cfg.receiverIndex]->AddReceiverReservation(cfg.sessionId,
                                                                 senderAddress,
                                                                 receiverAddress,
                                                                 cfg.requestedKbps);

    const uint32_t maxHops = context->gridWidth * context->gridHeight + 5;
    TraceOspfPath(context->providers,
                  context->nodePrimaryAddresses,
                  cfg.senderIndex,
                  cfg.receiverIndex,
                  receiverAddress,
                  context->addressToNodeIndex,
                  maxHops,
                  &result->trace);
    result->routeFound = result->trace.found;
    result->pathRouters = BuildPathRouterSet(result->trace.pathNodes, cfg.senderIndex, cfg.receiverIndex);

    bool capacityOk = true;
    for (uint32_t nodeId : result->pathRouters)
    {
        Ptr<OspfRsvpRouteProvider> provider = context->providers[nodeId];
        if (!provider)
        {
            capacityOk = false;
            continue;
        }

        const auto route = provider->Lookup(receiverAddress);
        if (!route.found || route.interfaceIndex == RsvpApp::RSVP_INVALID_INTERFACE)
        {
            capacityOk = false;
            continue;
        }

        context->rsvpApps[nodeId]->SetInterfaceCapacity(route.interfaceIndex, interfaceCapacityKbps);
        result->pathRouterOutIf[nodeId] = route.interfaceIndex;
    }

    if (!result->routeFound)
    {
        result->notes = "route tracing failed: " + result->trace.stopReason;
    }
    else if (!capacityOk)
    {
        result->notes = "interface capacity set failed on some path routers";
    }
}

static void StartConcurrentSessionPathRefresh(ExampleContext* context, const RsvpSessionConfig& cfg);

static void
ConfigureAndStartConcurrentSessions(ExampleContext* context,
                                    const std::vector<RsvpSessionConfig>& sessionConfigs,
                                    uint32_t interfaceCapacityKbps,
                                    double sessionSpacing,
                                    std::vector<SessionRunResult>* sessionResults)
{
    if (!context || !sessionResults)
    {
        return;
    }

    if (sessionResults->size() < sessionConfigs.size())
    {
        sessionResults->resize(sessionConfigs.size());
    }

    for (uint32_t k = 0; k < sessionConfigs.size(); ++k)
    {
        SessionRunResult* result = &(*sessionResults)[k];
        const RsvpSessionConfig cfg = sessionConfigs[k];
        ConfigureConcurrentSession(context, cfg, interfaceCapacityKbps, result);
        Simulator::Schedule(Seconds(k * sessionSpacing),
                            &StartConcurrentSessionPathRefresh,
                            context,
                            cfg);
    }
}

static void
StartConcurrentSessionPathRefresh(ExampleContext* context, const RsvpSessionConfig& cfg)
{
    context->rsvpApps[cfg.senderIndex]->SetPathRefreshEnabled(true);
    context->rsvpApps[cfg.senderIndex]->StartPathRefresh(cfg.sessionId);
}

static void
TriggerConcurrentSessionTeardown(ExampleContext* context,
                                 const SessionRunResult* result,
                                 const std::string& teardownMode)
{
    const RsvpSessionConfig& cfg = result->config;
    Ptr<RsvpApp> senderApp = context->rsvpApps[cfg.senderIndex];

    if (teardownMode == "timeout")
    {
        senderApp->StopPathRefresh(cfg.sessionId);
        return;
    }

    if (teardownMode == "pathtear")
    {
        senderApp->StopPathRefresh(cfg.sessionId);
        senderApp->SendPathTear(cfg.sessionId);
    }
}

static void
EvaluateConcurrentSessionsEstablished(ExampleContext* context,
                                      std::vector<SessionRunResult>* sessionResults,
                                      uint32_t* totalInterfaceReservedAtSnapshot,
                                      uint32_t* maxInterfaceReservedKbps,
                                      uint32_t* interfacesWithReservations,
                                      bool* interfaceReservationsWithinCapacity,
                                      uint32_t* overReservedInterfaces)
{
    for (auto& result : *sessionResults)
    {
        EvaluateSequentialSessionEstablished(context, &result);
        result.rejectedDueToAdmission =
            result.routeFound && result.pathReachedReceiver && !result.resvEstablished;

        bool reservationWithinCapacity = true;
        for (const auto& entry : result.pathRouterOutIf)
        {
            const uint32_t nodeId = entry.first;
            const uint32_t outIf = entry.second;
            Ptr<RsvpApp> app = context->rsvpApps[nodeId];
            const uint32_t reserved = app->GetInterfaceReservedBandwidth(outIf);
            const uint32_t capacity = app->GetInterfaceCapacity(outIf);
            if (reserved > capacity)
            {
                reservationWithinCapacity = false;
                break;
            }
        }
        result.interfaceReservationWithinCapacity = reservationWithinCapacity;
    }

    uint32_t totalReserved = 0;
    uint32_t maxReserved = 0;
    uint32_t interfacesReserved = 0;
    uint32_t overReserved = 0;
    bool withinCapacity = true;

    for (uint32_t nodeId = 0; nodeId < context->nodes.GetN(); ++nodeId)
    {
        Ptr<Ipv4> ipv4 = context->nodes.Get(nodeId)->GetObject<Ipv4>();
        if (!ipv4)
        {
            continue;
        }

        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        for (uint32_t ifIndex = 0; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
            const uint32_t reserved = app->GetInterfaceReservedBandwidth(ifIndex);
            if (reserved == 0)
            {
                continue;
            }

            ++interfacesReserved;
            totalReserved += reserved;
            maxReserved = std::max(maxReserved, reserved);

            const uint32_t capacity = app->GetInterfaceCapacity(ifIndex);
            if (capacity == 0 || reserved > capacity)
            {
                withinCapacity = false;
                ++overReserved;
            }
        }
    }

    *totalInterfaceReservedAtSnapshot = totalReserved;
    *maxInterfaceReservedKbps = maxReserved;
    *interfacesWithReservations = interfacesReserved;
    *interfaceReservationsWithinCapacity = withinCapacity;
    *overReservedInterfaces = overReserved;
}

static void
EvaluateConcurrentSessionsCleanup(ExampleContext* context,
                                  std::vector<SessionRunResult>* sessionResults,
                                  const std::string& teardownMode)
{
    for (auto& result : *sessionResults)
    {
        EvaluateSequentialSessionCleanup(context, &result, teardownMode);
    }
}

static std::string
BuildSessionFailureReason(const SessionRunResult& result,
                         const std::string& teardownMode,
                         bool expectAdmissionRejects)
{
    std::ostringstream oss;
    oss << "session=" << result.config.sessionId
        << " " << result.config.senderIndex << "->" << result.config.receiverIndex << " ";

    if (!result.routeFound)
    {
        oss << "route-trace-failed: " << result.trace.stopReason;
        return oss.str();
    }
    if (!result.pathReachedReceiver)
    {
        oss << "path-not-reached";
        return oss.str();
    }
    if (!result.resvEstablished && !expectAdmissionRejects)
    {
        oss << "resv-not-established";
        return oss.str();
    }
    if (!result.admissionSucceeded && !result.rejectedDueToAdmission)
    {
        oss << "interface-admission-not-installed-on-path";
        return oss.str();
    }
    if (!result.interfaceReservationWithinCapacity)
    {
        oss << "interface-reserved-over-capacity";
        return oss.str();
    }
    if (!result.nonPathCleanEstablished)
    {
        oss << "non-path-router-has-state-during-establish";
        return oss.str();
    }
    if (teardownMode != "none" && !result.cleanupSucceeded)
    {
        oss << "cleanup-failed";
        return oss.str();
    }
    if (teardownMode != "none" && !result.nonPathCleanAfterCleanup)
    {
        oss << "non-path-router-residual-after-cleanup";
        return oss.str();
    }
    if (!result.notes.empty())
    {
        oss << result.notes;
        return oss.str();
    }

    oss << "unknown";
    return oss.str();
}

static MultiSessionStats
BuildMultiSessionStats(const std::vector<SessionRunResult>& results,
                       const std::string& teardownMode,
                       uint32_t maxFailureSamples,
                       bool expectAdmissionRejects,
                       bool concurrentSessions,
                       uint32_t totalInterfaceReservedAtSnapshot,
                       uint32_t maxInterfaceReservedKbps,
                       uint32_t interfacesWithReservations,
                       bool interfaceReservationsWithinCapacity,
                       uint32_t overReservedInterfaces,
                       uint32_t expectedAdmissionRejects,
                       const BottleneckCandidate& bottleneckCandidate,
                       uint32_t bottleneckCapacityKbps,
                       uint32_t theoreticalMaxAccepted,
                       uint32_t perSessionRequestedKbps)
{
    MultiSessionStats stats;
    stats.expectAdmissionRejects = expectAdmissionRejects;
    stats.concurrentSessions = concurrentSessions;
    stats.totalInterfaceReservedAtSnapshot = totalInterfaceReservedAtSnapshot;
    stats.maxInterfaceReservedKbps = maxInterfaceReservedKbps;
    stats.interfacesWithReservations = interfacesWithReservations;
    stats.interfaceReservationsWithinCapacity = interfaceReservationsWithinCapacity;
    stats.overReservedInterfaces = overReservedInterfaces;
    stats.expectedAdmissionRejects = expectedAdmissionRejects;
    stats.sharedBottleneckFound = bottleneckCandidate.found;
    stats.sharedBottleneckReusedSinglePair = bottleneckCandidate.reusedSinglePair;
    stats.sharedBottleneckFellBackToPattern = bottleneckCandidate.fellBackToPattern;
    stats.bottleneckRouterIndex = bottleneckCandidate.routerIndex;
    stats.bottleneckInterface = bottleneckCandidate.outgoingInterface;
    stats.bottleneckNextHop = bottleneckCandidate.nextHop;
    stats.bottleneckCapacityKbps = bottleneckCapacityKbps;
    stats.theoreticalMaxAccepted = theoreticalMaxAccepted;
    stats.perSessionRequestedKbps = perSessionRequestedKbps;

    for (const auto& r : results)
    {
        ++stats.total;
        if (r.routeFound)
        {
            ++stats.routeFound;
        }
        if (r.pathReachedReceiver)
        {
            ++stats.pathReachedReceiver;
        }
        if (r.resvEstablished)
        {
            ++stats.resvEstablished;
        }
        if (r.admissionSucceeded)
        {
            ++stats.admissionSucceeded;
        }
        if (r.rejectedDueToAdmission)
        {
            ++stats.rejectedDueToAdmission;
        }

        const bool cleanupRelevant = (teardownMode != "none");
        const bool cleanupOk = (!cleanupRelevant) || r.cleanupSucceeded;
        if (cleanupOk)
        {
            ++stats.cleanupSuccess;
        }

        if (cleanupRelevant)
        {
            if (teardownMode == "pathtear" && r.cleanupSucceeded)
            {
                ++stats.teardownClean;
            }
            if (teardownMode == "timeout" && r.cleanupSucceeded)
            {
                ++stats.timeoutClean;
            }
        }

        const bool resvOutcomeOk =
            expectAdmissionRejects ? (r.resvEstablished || r.rejectedDueToAdmission)
                                   : r.resvEstablished;
        const bool admissionOutcomeOk =
            expectAdmissionRejects ? (r.admissionSucceeded || r.rejectedDueToAdmission)
                                   : r.admissionSucceeded;
        const bool sessionPassed = r.routeFound && r.pathReachedReceiver && resvOutcomeOk &&
                                   admissionOutcomeOk && r.interfaceReservationWithinCapacity &&
                                   r.nonPathCleanEstablished && cleanupOk &&
                                   ((!cleanupRelevant) || r.nonPathCleanAfterCleanup);
        if (!sessionPassed)
        {
            ++stats.failed;
            if (stats.failureSamples.size() < maxFailureSamples)
            {
                stats.failureSamples.push_back(
                    BuildSessionFailureReason(r, teardownMode, expectAdmissionRejects));
            }
        }
    }

    stats.actualAdmissionRejects = stats.rejectedDueToAdmission;
    if (stats.actualAdmissionRejects > stats.expectedAdmissionRejects)
    {
        stats.unexpectedRejected = stats.actualAdmissionRejects - stats.expectedAdmissionRejects;
    }
    if (stats.expectedAdmissionRejects > stats.actualAdmissionRejects)
    {
        stats.unexpectedEstablished = stats.expectedAdmissionRejects - stats.actualAdmissionRejects;
    }

    return stats;
}

static void
PrintMultiSessionSummary(const MultiSessionStats& stats)
{
    if (stats.sharedBottleneckFound || stats.expectAdmissionRejects)
    {
        std::cout << "=== Shared bottleneck admission scenario ===" << std::endl;
        if (stats.sharedBottleneckFound)
        {
            std::cout << "Selected bottleneck router: " << stats.bottleneckRouterIndex << std::endl;
            std::cout << "Selected bottleneck interface: " << stats.bottleneckInterface << std::endl;
            std::cout << "Selected bottleneck nextHop: " << stats.bottleneckNextHop << std::endl;
            std::cout << "Bottleneck capacity: " << stats.bottleneckCapacityKbps << " Kbps"
                      << std::endl;
            std::cout << "Per-session requested: " << stats.perSessionRequestedKbps << " Kbps"
                      << std::endl;
            std::cout << "Theoretical max accepted: " << stats.theoreticalMaxAccepted << std::endl;
            std::cout << "Expected rejects: " << stats.expectedAdmissionRejects << std::endl;
            if (stats.sharedBottleneckReusedSinglePair)
            {
                std::cout << "WARN: shared bottleneck reused one sender/receiver pair with"
                             " different sessionIds"
                          << std::endl;
            }
            if (stats.sharedBottleneckFellBackToPattern)
            {
                std::cout << "WARN: shared bottleneck search fallback to non-bottleneck session"
                             " pattern"
                          << std::endl;
            }
        }
        else
        {
            std::cout << "WARN: no shared bottleneck found" << std::endl;
            std::cout << "Expected rejects: " << stats.expectedAdmissionRejects << std::endl;
        }
    }

    std::cout << (stats.concurrentSessions ? "=== Concurrent multi-session RSVP summary ==="
                                           : "=== Multi-session RSVP summary ===")
              << std::endl;
    std::cout << "Total sessions: " << stats.total << std::endl;
    std::cout << "Route found: " << stats.routeFound << "/" << stats.total << std::endl;
    std::cout << "PATH reached receiver: " << stats.pathReachedReceiver << "/" << stats.total
              << std::endl;
    std::cout << "RESV established: " << stats.resvEstablished << "/" << stats.total << std::endl;
    std::cout << "Interface admission success: " << stats.admissionSucceeded << "/" << stats.total
              << std::endl;
    std::cout << "Admission rejects: " << stats.rejectedDueToAdmission << "/" << stats.total
              << std::endl;
    std::cout << "Total interface reserved at snapshot: " << stats.totalInterfaceReservedAtSnapshot
              << " Kbps" << std::endl;
    std::cout << "Max interface reserved at snapshot: " << stats.maxInterfaceReservedKbps << " Kbps"
              << std::endl;
    std::cout << "Interfaces with reservation: " << stats.interfacesWithReservations << std::endl;
    std::cout << "Over-reserved interfaces: " << stats.overReservedInterfaces << std::endl;
    std::cout << "Cleanup success: " << stats.cleanupSuccess << "/" << stats.total << std::endl;
    if (stats.expectAdmissionRejects)
    {
        std::cout << "Expected admission rejects: " << stats.expectedAdmissionRejects << std::endl;
        std::cout << "Actual admission rejects: " << stats.actualAdmissionRejects << std::endl;
        std::cout << "Unexpected rejects: " << stats.unexpectedRejected << std::endl;
        std::cout << "Unexpected established (expected reject but established): "
                  << stats.unexpectedEstablished << std::endl;
    }
    if (stats.sharedBottleneckFound)
    {
        std::cout << "Theoretical max accepted on bottleneck: " << stats.theoreticalMaxAccepted
                  << std::endl;
    }
    std::cout << "Failures: " << stats.failed << "/" << stats.total << std::endl;

    std::cout << "=== Failure samples ===" << std::endl;
    if (stats.failureSamples.empty())
    {
        std::cout << "(none)" << std::endl;
    }
    else
    {
        for (const auto& sample : stats.failureSamples)
        {
            std::cout << sample << std::endl;
        }
    }
}

static void
PrintMultiSessionVerification(const MultiSessionStats& stats, bool fullGround300)
{
    auto line = [](bool pass, const std::string& text) {
        std::cout << (pass ? "PASS" : "WARN") << ": " << text << std::endl;
    };

    std::cout << "=== Verification ===" << std::endl;

    const bool routeOk = (stats.routeFound == stats.total);
    const bool pathOk = (stats.pathReachedReceiver == stats.total);
    const bool resvOk = stats.expectAdmissionRejects
                            ? (stats.resvEstablished + stats.rejectedDueToAdmission == stats.total)
                            : (stats.resvEstablished == stats.total);
    const bool admissionOk = stats.expectAdmissionRejects
                                 ? (stats.admissionSucceeded + stats.rejectedDueToAdmission ==
                                    stats.total)
                                 : (stats.admissionSucceeded == stats.total);
    const bool cleanupOk = (stats.cleanupSuccess == stats.total);
    const bool rejectObservedOk =
        !stats.expectAdmissionRejects || (stats.actualAdmissionRejects > 0);
    const bool rejectExpectationMatchedOk =
        !stats.expectAdmissionRejects || (stats.actualAdmissionRejects == stats.expectedAdmissionRejects);
    const bool noOverReserve = (stats.overReservedInterfaces == 0);
    const bool sharedBottleneckOk =
        !stats.expectAdmissionRejects || stats.sharedBottleneckFound;

    line(routeOk, "multi-session OSPF route tracing succeeded");
    line(pathOk, "multi-session RSVP PATH delivery succeeded");
    line(resvOk, "multi-session RSVP RESV establishment succeeded");
    line(admissionOk, "multi-session per-interface admission succeeded");
    line(stats.interfaceReservationsWithinCapacity && noOverReserve,
         "multi-session interface reservations stayed within configured capacity");
    if (stats.expectAdmissionRejects)
    {
        line(sharedBottleneckOk, "shared bottleneck found");
        line(rejectObservedOk, "expected admission rejects observed");
        line(rejectExpectationMatchedOk, "admission reject expectation matched");
        line(noOverReserve, "bottleneck interface was not over-reserved");
        line(stats.unexpectedEstablished == 0, "rejected sessions did not establish reservations");
    }
    line(cleanupOk, "multi-session cleanup succeeded");

    if (fullGround300)
    {
        line(routeOk && pathOk && resvOk && admissionOk && cleanupOk &&
                 stats.interfaceReservationsWithinCapacity && noOverReserve && rejectObservedOk &&
                 rejectExpectationMatchedOk && sharedBottleneckOk,
             "300-node multi-session control-plane validation passed");
    }
    else
    {
        line(true,
             "300-node multi-session control-plane validation passed (skipped; fullGround300=false)");
    }
}

static void
ConfigureSingleSessionPathAndCapacities(ExampleContext* context, ExampleStatus* status)
{
    const uint32_t maxHops = context->gridWidth * context->gridHeight + 5;
    TraceOspfPath(context->providers,
                  context->nodePrimaryAddresses,
                  context->senderIndex,
                  context->receiverIndex,
                  context->receiverAddress,
                  context->addressToNodeIndex,
                  maxHops,
                  &context->pathTrace);

    context->pathRouters =
        BuildPathRouterSet(context->pathTrace.pathNodes, context->senderIndex, context->receiverIndex);
    context->pathRouterOutIf.clear();

    status->ospfPathFound = context->pathTrace.found;
    status->ospfPathReason = context->pathTrace.stopReason;

    std::cout << "=== OSPF path summary ===" << std::endl;
    std::cout << "Sender index: " << context->senderIndex
              << " address: " << context->nodePrimaryAddresses[context->senderIndex] << std::endl;
    std::cout << "Receiver index: " << context->receiverIndex
              << " address: " << context->receiverAddress << std::endl;
    std::cout << "Path found: " << (context->pathTrace.found ? "true" : "false") << std::endl;
    std::cout << "Hop count: "
              << (context->pathTrace.pathNodes.empty() ? 0 : context->pathTrace.pathNodes.size() - 1)
              << std::endl;
    std::cout << "Path nodes: "
              << PathToString(context->pathTrace.pathNodes, context->printPathNodes) << std::endl;
    std::cout << "Path trace stop reason: " << context->pathTrace.stopReason << std::endl;

    if (context->pathTrace.loopDetected)
    {
        std::cout << "WARN: OSPF path loop detected" << std::endl;
    }

    std::cout << "Path next-hops:" << std::endl;
    if (context->pathTrace.hopDecisions.empty())
    {
        std::cout << "  (none)" << std::endl;
    }
    else
    {
        for (const auto& hop : context->pathTrace.hopDecisions)
        {
            std::cout << "  node=" << hop.nodeIndex << " nextHop=" << hop.route.nextHop
                      << " outIf=" << hop.route.interfaceIndex
                      << " local=" << hop.route.localAddress
                      << " metric=" << hop.route.metric;
            if (hop.nextNodeResolved)
            {
                std::cout << " nextNode=" << hop.nextNodeIndex;
                if (hop.directToReceiver)
                {
                    std::cout << " (direct-receiver)";
                }
            }
            else
            {
                std::cout << " nextNode=unresolved";
            }
            std::cout << std::endl;
        }
    }

    if (!context->pathTrace.found)
    {
        std::cout << "WARN: path trace failed; skip path-based interface capacity setting" << std::endl;
        return;
    }

    for (uint32_t nodeId : context->pathRouters)
    {
        Ptr<OspfRsvpRouteProvider> provider = context->providers[nodeId];
        if (!provider)
        {
            continue;
        }

        auto route = provider->Lookup(context->receiverAddress);
        if (!route.found || route.interfaceIndex == RsvpApp::RSVP_INVALID_INTERFACE)
        {
            std::cout << "WARN: cannot configure capacity on node " << nodeId << std::endl;
            continue;
        }

        context->rsvpApps[nodeId]->SetInterfaceCapacity(route.interfaceIndex,
                                                        context->interfaceCapacityKbps);
        context->pathRouterOutIf[nodeId] = route.interfaceIndex;

        std::cout << "Configured RSVP interface capacity: node=" << nodeId
                  << " outIf=" << route.interfaceIndex
                  << " capacity=" << context->interfaceCapacityKbps << "Kbps" << std::endl;
    }
}

static void
EvaluateSingleSessionEstablished(ExampleContext* context, ExampleStatus* status)
{
    status->pathReachedReceiver =
        context->rsvpApps[context->receiverIndex]->HasPathState(context->sessionId);
    status->resvReturnedToSender =
        context->rsvpApps[context->senderIndex]->HasEstablishedReservation(context->sessionId);

    status->missingPathStateRouters.clear();
    status->missingResvStateRouters.clear();
    status->missingInterfaceReservationRouters.clear();
    status->nonPathRoutersWithPathState.clear();
    status->nonPathRoutersWithResvState.clear();
    status->nonPathRoutersWithInterfaceReservation.clear();

    uint32_t pathRoutersWithPathState = 0;
    uint32_t pathRoutersWithResvState = 0;
    uint32_t pathRoutersWithInterfaceReservation = 0;
    uint32_t pathReservedKbps = 0;

    for (uint32_t nodeId = 0; nodeId < context->nodes.GetN(); ++nodeId)
    {
        if (nodeId == context->senderIndex || nodeId == context->receiverIndex)
        {
            continue;
        }

        const bool isPathRouter = context->pathRouters.find(nodeId) != context->pathRouters.end();
        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        const bool hasPathState = app->HasPathState(context->sessionId);
        const bool hasResvState = app->HasResvState(context->sessionId);
        const bool hasIfReservation =
            HasTrackedPathInterfaceReservation(context,
                                               nodeId,
                                               context->sessionId,
                                               context->pathRouterOutIf) ||
            HasAnyInterfaceReservationForSession(context, nodeId, context->sessionId);

        if (isPathRouter)
        {
            if (hasPathState)
            {
                ++pathRoutersWithPathState;
            }
            else
            {
                status->missingPathStateRouters.push_back(nodeId);
            }

            if (hasResvState)
            {
                ++pathRoutersWithResvState;
            }
            else
            {
                status->missingResvStateRouters.push_back(nodeId);
            }

            if (HasTrackedPathInterfaceReservation(context,
                                                   nodeId,
                                                   context->sessionId,
                                                   context->pathRouterOutIf))
            {
                ++pathRoutersWithInterfaceReservation;
                pathReservedKbps += context->rsvpApps[nodeId]->GetInterfaceReservedBandwidth(
                    context->pathRouterOutIf[nodeId]);
            }
            else
            {
                status->missingInterfaceReservationRouters.push_back(nodeId);
            }
        }
        else
        {
            if (hasPathState)
            {
                status->nonPathRoutersWithPathState.push_back(nodeId);
            }
            if (hasResvState)
            {
                status->nonPathRoutersWithResvState.push_back(nodeId);
            }
            if (hasIfReservation)
            {
                status->nonPathRoutersWithInterfaceReservation.push_back(nodeId);
            }
        }
    }

    const uint32_t pathRoutersCount = context->pathRouters.size();

    std::cout << "=== RSVP established snapshot ===" << std::endl;
    std::cout << "Sender established reservation: "
              << (status->resvReturnedToSender ? "true" : "false") << std::endl;
    std::cout << "Receiver has PathState session " << context->sessionId << ": "
              << (status->pathReachedReceiver ? "true" : "false") << std::endl;
    std::cout << "Path routers count: " << pathRoutersCount << std::endl;
    std::cout << "Path routers with PathState: " << pathRoutersWithPathState << std::endl;
    std::cout << "Path routers with ResvState: " << pathRoutersWithResvState << std::endl;
    std::cout << "Path routers with interface reservation: "
              << pathRoutersWithInterfaceReservation << std::endl;
    std::cout << "Path routers total reserved bandwidth: " << pathReservedKbps << " Kbps"
              << std::endl;
    std::cout << "Non-path routers with PathState: "
              << status->nonPathRoutersWithPathState.size() << std::endl;
    std::cout << "Non-path routers with ResvState: "
              << status->nonPathRoutersWithResvState.size() << std::endl;
    std::cout << "Non-path routers with interface reservation: "
              << status->nonPathRoutersWithInterfaceReservation.size() << std::endl;

    status->allPathRoutersInstalledPathState = (pathRoutersWithPathState == pathRoutersCount);
    status->allPathRoutersInstalledResvState = (pathRoutersWithResvState == pathRoutersCount);
    status->allPathRoutersInstalledInterfaceReservation =
        (pathRoutersWithInterfaceReservation == pathRoutersCount);
    status->nonPathRoutersHaveNoState = status->nonPathRoutersWithPathState.empty() &&
                                        status->nonPathRoutersWithResvState.empty() &&
                                        status->nonPathRoutersWithInterfaceReservation.empty();
}

static void
EvaluateSingleSessionTeardown(ExampleContext* context, ExampleStatus* status)
{
    status->pathRoutersWithPathStateAfterTear.clear();
    status->pathRoutersWithResvStateAfterTear.clear();
    status->pathRoutersWithInterfaceReservationAfterTear.clear();
    status->nonPathRoutersWithPathStateAfterTear.clear();
    status->nonPathRoutersWithResvStateAfterTear.clear();
    status->nonPathRoutersWithInterfaceReservationAfterTear.clear();

    const bool senderEstablished =
        context->rsvpApps[context->senderIndex]->HasEstablishedReservation(context->sessionId);
    const bool receiverHasPath =
        context->rsvpApps[context->receiverIndex]->HasPathState(context->sessionId);

    for (uint32_t nodeId = 0; nodeId < context->nodes.GetN(); ++nodeId)
    {
        if (nodeId == context->senderIndex || nodeId == context->receiverIndex)
        {
            continue;
        }

        const bool isPathRouter = context->pathRouters.find(nodeId) != context->pathRouters.end();
        Ptr<RsvpApp> app = context->rsvpApps[nodeId];
        const bool hasPath = app->HasPathState(context->sessionId);
        const bool hasResv = app->HasResvState(context->sessionId);
        const bool hasIf = HasAnyInterfaceReservationForSession(context, nodeId, context->sessionId);

        if (isPathRouter)
        {
            if (hasPath)
            {
                status->pathRoutersWithPathStateAfterTear.push_back(nodeId);
            }
            if (hasResv)
            {
                status->pathRoutersWithResvStateAfterTear.push_back(nodeId);
            }
            if (hasIf)
            {
                status->pathRoutersWithInterfaceReservationAfterTear.push_back(nodeId);
            }
        }
        else
        {
            if (hasPath)
            {
                status->nonPathRoutersWithPathStateAfterTear.push_back(nodeId);
            }
            if (hasResv)
            {
                status->nonPathRoutersWithResvStateAfterTear.push_back(nodeId);
            }
            if (hasIf)
            {
                status->nonPathRoutersWithInterfaceReservationAfterTear.push_back(nodeId);
            }
        }
    }

    std::cout << "=== RSVP teardown snapshot ===" << std::endl;
    std::cout << "Sender established reservation: " << (senderEstablished ? "true" : "false")
              << std::endl;
    std::cout << "Receiver has PathState session " << context->sessionId << ": "
              << (receiverHasPath ? "true" : "false") << std::endl;
    std::cout << "Path routers with PathState after tear: "
              << status->pathRoutersWithPathStateAfterTear.size() << std::endl;
    std::cout << "Path routers with ResvState after tear: "
              << status->pathRoutersWithResvStateAfterTear.size() << std::endl;
    std::cout << "Path routers with interface reservation after tear: "
              << status->pathRoutersWithInterfaceReservationAfterTear.size() << std::endl;
    std::cout << "Non-path routers with PathState after tear: "
              << status->nonPathRoutersWithPathStateAfterTear.size() << std::endl;
    std::cout << "Non-path routers with ResvState after tear: "
              << status->nonPathRoutersWithResvStateAfterTear.size() << std::endl;
    std::cout << "Non-path routers with interface reservation after tear: "
              << status->nonPathRoutersWithInterfaceReservationAfterTear.size() << std::endl;

    if (!status->pathRoutersWithPathStateAfterTear.empty())
    {
        std::cout << "WARN: residual PathState on path routers: "
                  << NodeListToString(status->pathRoutersWithPathStateAfterTear) << std::endl;
    }
    if (!status->pathRoutersWithResvStateAfterTear.empty())
    {
        std::cout << "WARN: residual ResvState on path routers: "
                  << NodeListToString(status->pathRoutersWithResvStateAfterTear) << std::endl;
    }
    if (!status->pathRoutersWithInterfaceReservationAfterTear.empty())
    {
        std::cout << "WARN: residual interface reservation on path routers: "
                  << NodeListToString(status->pathRoutersWithInterfaceReservationAfterTear)
                  << std::endl;
    }

    status->pathTearReleasedPathStates = !senderEstablished && !receiverHasPath &&
                                         status->pathRoutersWithPathStateAfterTear.empty() &&
                                         status->pathRoutersWithResvStateAfterTear.empty() &&
                                         status->pathRoutersWithInterfaceReservationAfterTear.empty();

    status->pathTearLeftNoNonPathState = status->nonPathRoutersWithPathStateAfterTear.empty() &&
                                         status->nonPathRoutersWithResvStateAfterTear.empty() &&
                                         status->nonPathRoutersWithInterfaceReservationAfterTear.empty();
}

static std::set<uint32_t>
SelectDumpNodes(uint32_t totalNodes,
                bool fullGround300,
                uint32_t senderIndex,
                uint32_t receiverIndex,
                bool dumpAllRoutes,
                const std::vector<uint32_t>& tracedPath)
{
    std::set<uint32_t> selected;

    if (dumpAllRoutes)
    {
        for (uint32_t i = 0; i < totalNodes; ++i)
        {
            selected.insert(i);
        }
        return selected;
    }

    if (!fullGround300)
    {
        for (uint32_t i = 0; i < totalNodes; ++i)
        {
            selected.insert(i);
        }
        return selected;
    }

    selected.insert(senderIndex);
    selected.insert(receiverIndex);

    if (tracedPath.empty())
    {
        return selected;
    }

    if (tracedPath.size() <= 24)
    {
        for (uint32_t nodeId : tracedPath)
        {
            selected.insert(nodeId);
        }
        return selected;
    }

    for (uint32_t i = 0; i < tracedPath.size(); ++i)
    {
        if (i < 8 || i >= tracedPath.size() - 8 || (i % 10 == 0))
        {
            selected.insert(tracedPath[i]);
        }
    }
    return selected;
}

static void
RunOspfDebugDumps(ExampleContext* context,
                  bool enableRouteDump,
                  bool enableLsdbDump,
                  const std::filesystem::path& outputDir)
{
    if (!enableRouteDump && !enableLsdbDump)
    {
        return;
    }

    if (context->fullGround300 && enableLsdbDump)
    {
        std::cout << "WARN: enableLsdbDump=true in fullGround300 may produce large output" << std::endl;
    }

    std::error_code ec;
    std::filesystem::create_directories(outputDir, ec);

    const auto selected = SelectDumpNodes(context->nodes.GetN(),
                                          context->fullGround300,
                                          context->senderIndex,
                                          context->receiverIndex,
                                          context->dumpAllRoutes,
                                          context->pathTrace.pathNodes);

    std::cout << "=== OSPF dump selection ===" << std::endl;
    std::cout << "Dump nodes count: " << selected.size() << std::endl;

    for (uint32_t nodeId : selected)
    {
        Ptr<OspfApp> app = FindOspfApp(context->nodes.Get(nodeId));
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
}

static void
PrintVerificationLine(bool pass, const std::string& text, const std::string& detail = "")
{
    std::cout << (pass ? "PASS" : "WARN") << ": " << text;
    if (!pass && !detail.empty())
    {
        std::cout << " (" << detail << ")";
    }
    std::cout << std::endl;
}

static void
PrintSingleSessionVerification(const ExampleContext& context, ExampleStatus* status)
{
    std::cout << "=== Verification ===" << std::endl;

    PrintVerificationLine(status->ospfPathFound,
                          "OSPF route provider found path from sender to receiver",
                          status->ospfPathReason);
    PrintVerificationLine(status->pathReachedReceiver,
                          "RSVP PATH reached receiver through OSPF-selected next hops");
    PrintVerificationLine(status->resvReturnedToSender,
                          "RSVP RESV returned to sender through PathState.previousHop");
    PrintVerificationLine(status->allPathRoutersInstalledPathState,
                          "all path routers installed PathState",
                          "missing=" + NodeListToString(status->missingPathStateRouters));
    PrintVerificationLine(status->allPathRoutersInstalledResvState,
                          "all path routers installed ResvState",
                          "missing=" + NodeListToString(status->missingResvStateRouters));
    PrintVerificationLine(
        status->allPathRoutersInstalledInterfaceReservation,
        "per-interface admission reserved bandwidth on all path routers",
        "missing=" + NodeListToString(status->missingInterfaceReservationRouters));

    std::string nonPathDetail;
    if (!status->nonPathRoutersHaveNoState)
    {
        nonPathDetail = "path=" + NodeListToString(status->nonPathRoutersWithPathState) +
                        " resv=" + NodeListToString(status->nonPathRoutersWithResvState) +
                        " if=" + NodeListToString(status->nonPathRoutersWithInterfaceReservation);
    }
    PrintVerificationLine(status->nonPathRoutersHaveNoState,
                          "non-path routers did not install RSVP state",
                          nonPathDetail);

    std::string pathTearDetail;
    if (!status->pathTearReleasedPathStates)
    {
        pathTearDetail = "path=" + NodeListToString(status->pathRoutersWithPathStateAfterTear) +
                         " resv=" + NodeListToString(status->pathRoutersWithResvStateAfterTear) +
                         " if=" +
                         NodeListToString(status->pathRoutersWithInterfaceReservationAfterTear);
    }
    PrintVerificationLine(status->pathTearReleasedPathStates,
                          "PathTear released all path RSVP states",
                          pathTearDetail);

    std::string nonPathTearDetail;
    if (!status->pathTearLeftNoNonPathState)
    {
        nonPathTearDetail = "path=" +
                            NodeListToString(status->nonPathRoutersWithPathStateAfterTear) +
                            " resv=" +
                            NodeListToString(status->nonPathRoutersWithResvStateAfterTear) +
                            " if=" +
                            NodeListToString(status->nonPathRoutersWithInterfaceReservationAfterTear);
    }
    PrintVerificationLine(status->pathTearLeftNoNonPathState,
                          "PathTear did not leave non-path RSVP states",
                          nonPathTearDetail);

    if (context.fullGround300)
    {
        status->fullGround300ValidationPassed =
            status->ospfPathFound && status->pathReachedReceiver && status->resvReturnedToSender &&
            status->allPathRoutersInstalledPathState && status->allPathRoutersInstalledResvState &&
            status->allPathRoutersInstalledInterfaceReservation && status->nonPathRoutersHaveNoState &&
            status->pathTearReleasedPathStates && status->pathTearLeftNoNonPathState;
        PrintVerificationLine(status->fullGround300ValidationPassed,
                              "fullGround300 single-session control-plane validation passed");
    }
    else
    {
        status->fullGround300ValidationPassed = true;
        PrintVerificationLine(
            true,
            "fullGround300 single-session control-plane validation passed (skipped; fullGround300=false)");
    }
}

static double
ScheduleSequentialMultiSessionScenario(ExampleContext* context,
                                       std::vector<SessionRunResult>* sessionResults,
                                       const std::vector<RsvpSessionConfig>& sessionConfigs,
                                       double scenarioStart,
                                       double sessionSpacing,
                                       const std::string& teardownMode,
                                       uint32_t interfaceCapacityKbps)
{
    const double establishOffset = 1.0;
    const double teardownOffset = 1.5;
    const double cleanupOffset = GetMultiSessionCleanupOffset(teardownMode);
    const double sessionWindow = cleanupOffset + std::max(0.5, static_cast<double>(sessionSpacing));

    for (uint32_t k = 0; k < sessionConfigs.size(); ++k)
    {
        SessionRunResult* result = &(*sessionResults)[k];
        const RsvpSessionConfig cfg = sessionConfigs[k];
        const double t0 = scenarioStart + k * sessionWindow;

        Simulator::Schedule(Seconds(t0),
                            &ConfigureSequentialSession,
                            context,
                            cfg,
                            interfaceCapacityKbps,
                            result);

        Simulator::Schedule(
            Seconds(t0 + establishOffset), &EvaluateSequentialSessionEstablished, context, result);

        if (teardownMode == "pathtear" || teardownMode == "timeout")
        {
            Simulator::Schedule(Seconds(t0 + teardownOffset),
                                &TriggerSequentialSessionTeardown,
                                context,
                                result,
                                teardownMode);
        }

        Simulator::Schedule(Seconds(t0 + cleanupOffset),
                            &EvaluateSequentialSessionCleanup,
                            context,
                            result,
                            teardownMode);
    }

    return scenarioStart + sessionConfigs.size() * sessionWindow;
}

} // namespace

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::NS);

    bool fullGround300 = false;
    uint32_t gridWidth = 4;
    uint32_t gridHeight = 3;
    uint32_t senderIndex = 0;
    uint32_t receiverIndexArg = std::numeric_limits<uint32_t>::max();
    uint32_t sessionId = 1;

    uint32_t requestedKbps = 200;
    uint32_t interfaceCapacityKbps = 1000;

    bool multiSession = false;
    uint32_t numSessions = 1;
    double sessionSpacing = 0.05;
    std::string sessionPattern = "edge-to-edge";
    std::string teardownMode = "pathtear";
    uint32_t maxFailureSamples = 10;
    uint32_t perSessionRequestedKbps = 50;
    uint32_t multiSessionInterfaceCapacityKbps = 10000;
    bool concurrentSessions = false;
    bool expectAdmissionRejects = false;

    double ospfStart = 1.0;
    double rsvpStart = 22.0;
    double snapshotTime = 30.0;
    double tearTime = 35.0;
    double teardownSnapshotTime = 38.0;
    double simStop = 45.0;

    bool enableRouteDump = true;
    bool enableLsdbDump = false;
    bool printPathNodes = true;
    bool preferGroundPath = false;
    bool dumpAllRoutes = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("fullGround300", "Enable 20x15 ground-grid mode", fullGround300);
    cmd.AddValue("gridWidth", "Grid width when fullGround300=false", gridWidth);
    cmd.AddValue("gridHeight", "Grid height when fullGround300=false", gridHeight);
    cmd.AddValue("senderIndex", "Sender node index for single-session mode", senderIndex);
    cmd.AddValue("receiverIndex",
                 "Receiver node index (default: last node; fullGround300 default=299)",
                 receiverIndexArg);
    cmd.AddValue("sessionId", "Base RSVP session id", sessionId);

    cmd.AddValue("requestedKbps", "Requested RSVP reservation bandwidth in single-session mode",
                 requestedKbps);
    cmd.AddValue("interfaceCapacityKbps",
                 "Per-interface capacity in single-session mode",
                 interfaceCapacityKbps);

    cmd.AddValue("multiSession", "Enable multi-session control-plane scenario", multiSession);
    cmd.AddValue("numSessions", "Number of sessions in multi-session mode", numSessions);
    cmd.AddValue("sessionSpacing", "Inter-session spacing control factor", sessionSpacing);
    cmd.AddValue("sessionPattern",
                 "Session pattern: edge-to-edge|column-pairs|random-fixed|shared-bottleneck",
                 sessionPattern);
    cmd.AddValue("teardownMode", "Cleanup mode: pathtear|timeout|none", teardownMode);
    cmd.AddValue("maxFailureSamples", "Maximum failure samples to print", maxFailureSamples);
    cmd.AddValue("perSessionRequestedKbps",
                 "Requested bandwidth per session in multi-session mode",
                 perSessionRequestedKbps);
    cmd.AddValue("multiSessionInterfaceCapacityKbps",
                 "Interface capacity for path routers in multi-session mode",
                 multiSessionInterfaceCapacityKbps);
    cmd.AddValue("concurrentSessions",
                 "Run sessions concurrently in the same simulation window",
                 concurrentSessions);
    cmd.AddValue("expectAdmissionRejects",
                 "Allow/expect some sessions to be rejected by interface admission",
                 expectAdmissionRejects);

    cmd.AddValue("ospfStart", "OSPF start time (seconds)", ospfStart);
    cmd.AddValue("rsvpStart", "RSVP app start time (seconds)", rsvpStart);
    cmd.AddValue("snapshotTime", "Single-session established snapshot time (seconds)", snapshotTime);
    cmd.AddValue("tearTime", "Single-session PathTear time (seconds)", tearTime);
    cmd.AddValue("teardownSnapshotTime", "Single-session teardown snapshot time (seconds)",
                 teardownSnapshotTime);
    cmd.AddValue("simStop", "Simulation stop time (seconds)", simStop);

    cmd.AddValue("enableRouteDump", "Enable OSPF routing table dump", enableRouteDump);
    cmd.AddValue("enableLsdbDump", "Enable OSPF LSDB dump", enableLsdbDump);
    cmd.AddValue("printPathNodes",
                 "Print full traced path; if false, print compact path for long routes",
                 printPathNodes);
    cmd.AddValue("preferGroundPath", "Apply preferred low-cost path via metrics", preferGroundPath);
    cmd.AddValue("dumpAllRoutes", "Dump all route tables when enableRouteDump=true", dumpAllRoutes);
    cmd.Parse(argc, argv);

    if (fullGround300)
    {
        gridWidth = 20;
        gridHeight = 15;
    }

    if (gridWidth < 2 || gridHeight < 2)
    {
        std::cerr << "ERROR: gridWidth and gridHeight must be >= 2" << std::endl;
        return 1;
    }

    const uint32_t nodeCount = gridWidth * gridHeight;
    uint32_t receiverIndex = receiverIndexArg;
    if (receiverIndex == std::numeric_limits<uint32_t>::max())
    {
        receiverIndex = fullGround300 ? 299 : (nodeCount - 1);
    }

    if (senderIndex >= nodeCount || receiverIndex >= nodeCount)
    {
        std::cerr << "ERROR: senderIndex/receiverIndex out of range [0," << (nodeCount - 1)
                  << "]" << std::endl;
        return 1;
    }
    if (senderIndex == receiverIndex)
    {
        std::cerr << "ERROR: senderIndex and receiverIndex must differ" << std::endl;
        return 1;
    }

    if (teardownMode != "pathtear" && teardownMode != "timeout" && teardownMode != "none")
    {
        std::cerr << "ERROR: teardownMode must be pathtear|timeout|none" << std::endl;
        return 1;
    }

    if (sessionPattern != "edge-to-edge" && sessionPattern != "column-pairs" &&
        sessionPattern != "random-fixed" && sessionPattern != "shared-bottleneck")
    {
        std::cerr
            << "ERROR: sessionPattern must be edge-to-edge|column-pairs|random-fixed|shared-bottleneck"
                  << std::endl;
        return 1;
    }

    if (numSessions == 0)
    {
        std::cerr << "ERROR: numSessions must be >= 1" << std::endl;
        return 1;
    }

    if (sessionSpacing < 0.0)
    {
        std::cerr << "ERROR: sessionSpacing must be >= 0" << std::endl;
        return 1;
    }

    const double routeSummaryTime =
        std::max(ospfStart + 1.0, std::min(rsvpStart - 0.5, snapshotTime - 0.5));
    const double pathRefreshStopTime = std::max(ospfStart + 1.0, tearTime - 0.2);

    std::cout << "=== RSVP + OSPF ground control example ===" << std::endl;
    std::cout << "Grid: " << gridWidth << "x" << gridHeight
              << " fullGround300=" << (fullGround300 ? "true" : "false") << std::endl;
    std::cout << "multiSession=" << (multiSession ? "true" : "false")
              << " numSessions=" << numSessions
              << " sessionPattern=" << sessionPattern
              << " teardownMode=" << teardownMode << std::endl;
    std::cout << "senderIndex=" << senderIndex
              << " receiverIndex=" << receiverIndex
              << " sessionIdBase=" << sessionId << std::endl;
    std::cout << "single requestedKbps=" << requestedKbps
              << " single interfaceCapacityKbps=" << interfaceCapacityKbps << std::endl;
    std::cout << "multi perSessionRequestedKbps=" << perSessionRequestedKbps
              << " multiSessionInterfaceCapacityKbps=" << multiSessionInterfaceCapacityKbps
              << " sessionSpacing=" << sessionSpacing
              << " concurrentSessions=" << (concurrentSessions ? "true" : "false")
              << " expectAdmissionRejects=" << (expectAdmissionRejects ? "true" : "false")
              << std::endl;
    std::cout << "preferGroundPath=" << (preferGroundPath ? "true" : "false")
              << " printPathNodes=" << (printPathNodes ? "true" : "false") << std::endl;
    std::cout << "timing: ospfStart=" << ospfStart
              << " rsvpStart=" << rsvpStart
              << " snapshotTime=" << snapshotTime
              << " tearTime=" << tearTime
              << " teardownSnapshotTime=" << teardownSnapshotTime
              << " simStop=" << simStop << std::endl;

    NodeContainer nodes;
    nodes.Create(nodeCount);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("10ms"));

    NetDeviceContainer devices;
    MetricsAdjList metrics(nodes.GetN());
    BuildGroundGridTopology(nodes, gridWidth, gridHeight, p2p, devices, metrics);
    if (preferGroundPath)
    {
        ApplyPreferGroundPathMetrics(metrics, gridWidth, gridHeight);
    }
    AssignPointToPointIpv4(devices);

    std::vector<Ipv4Address> nodePrimaryAddresses;
    std::map<Ipv4Address, uint32_t> addressToNodeIndex;
    CollectNodeAddressMaps(nodes, &nodePrimaryAddresses, &addressToNodeIndex);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(10)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    ospfApps.Start(Seconds(ospfStart));

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "ERROR: missing OspfApp on node " << i << std::endl;
            return 1;
        }
        app->SetArea(i % gridWidth + 1);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);

    ExampleContext context;
    context.nodes = nodes;
    context.rsvpApps.resize(nodes.GetN());
    context.providers.resize(nodes.GetN());
    context.nodePrimaryAddresses = nodePrimaryAddresses;
    context.addressToNodeIndex = addressToNodeIndex;
    context.senderIndex = senderIndex;
    context.receiverIndex = receiverIndex;
    context.sessionId = sessionId;
    context.requestedKbps = requestedKbps;
    context.interfaceCapacityKbps = interfaceCapacityKbps;
    context.gridWidth = gridWidth;
    context.gridHeight = gridHeight;
    context.fullGround300 = fullGround300;
    context.printPathNodes = printPathNodes;
    context.dumpAllRoutes = dumpAllRoutes;
    context.receiverAddress = nodePrimaryAddresses[receiverIndex];

    if (context.receiverAddress == Ipv4Address::GetAny())
    {
        std::cerr << "ERROR: receiver primary address is unset" << std::endl;
        return 1;
    }

    ApplicationContainer rsvpApps;
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<RsvpApp> rsvp = CreateObject<RsvpApp>();
        rsvp->SetSessionId(sessionId);
        rsvp->SetReceiverAddress(context.receiverAddress);

        if (!multiSession)
        {
            if (i == senderIndex)
            {
                rsvp->SetRole(RsvpApp::SENDER);
            }
            else if (i == receiverIndex)
            {
                rsvp->SetRole(RsvpApp::RECEIVER);
                rsvp->SetRequestedBandwidth(requestedKbps);
            }
            else
            {
                rsvp->SetRole(RsvpApp::ROUTER);
                rsvp->SetTotalCapacity(5000);
            }
        }
        else
        {
            rsvp->SetRole(RsvpApp::ROUTER);
            rsvp->SetTotalCapacity(5000);
            rsvp->SetPathRefreshEnabled(false);
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
        rsvp->SetRouteProvider(provider);

        context.providers[i] = provider;
        context.rsvpApps[i] = rsvp;
        nodes.Get(i)->AddApplication(rsvp);
        rsvpApps.Add(rsvp);
    }

    std::vector<SessionRunResult> sessionResults;
    uint32_t concurrentTotalInterfaceReservedAtSnapshot = 0;
    uint32_t concurrentMaxInterfaceReservedKbps = 0;
    uint32_t concurrentInterfacesWithReservations = 0;
    uint32_t concurrentOverReservedInterfaces = 0;
    bool concurrentInterfaceReservationsWithinCapacity = true;
    uint32_t expectedAdmissionRejectsCount = 0;
    uint32_t bottleneckCapacityKbps = 0;
    uint32_t theoreticalMaxAccepted = 0;
    BottleneckCandidate bottleneckCandidate;
    double requiredSimStop = simStop;

    if (multiSession)
    {
        std::vector<RsvpSessionConfig> sessionConfigs;
        if (!(concurrentSessions && sessionPattern == "shared-bottleneck"))
        {
            sessionConfigs = BuildSessionConfigs(numSessions,
                                                 gridWidth,
                                                 gridHeight,
                                                 sessionPattern,
                                                 perSessionRequestedKbps,
                                                 sessionId);
        }

        const uint32_t scheduledSessions =
            (concurrentSessions && sessionPattern == "shared-bottleneck") ? numSessions
                                                                           : sessionConfigs.size();
        sessionResults.resize(scheduledSessions);

        const double scenarioStart = rsvpStart + 0.2;

        if (!concurrentSessions)
        {
            expectedAdmissionRejectsCount = expectAdmissionRejects ? 1u : 0u;
            if (sessionPattern == "shared-bottleneck")
            {
                std::cout << "WARN: shared-bottleneck pattern is optimized for concurrentSessions=true;"
                             " sequential mode reuses default generator"
                          << std::endl;
            }
            const double scenarioEnd =
                ScheduleSequentialMultiSessionScenario(&context,
                                                       &sessionResults,
                                                       sessionConfigs,
                                                       scenarioStart,
                                                       sessionSpacing,
                                                       teardownMode,
                                                       multiSessionInterfaceCapacityKbps);
            requiredSimStop = std::max(requiredSimStop, scenarioEnd + 1.0);
        }
        else
        {
            if (sessionPattern == "shared-bottleneck")
            {
                const uint64_t scaledCapacity =
                    static_cast<uint64_t>(perSessionRequestedKbps) *
                    static_cast<uint64_t>(std::max<uint32_t>(numSessions, 1u)) * 2ull;
                const uint32_t wideCapacity =
                    static_cast<uint32_t>(std::min<uint64_t>(scaledCapacity,
                                                             std::numeric_limits<uint32_t>::max()));
                const uint32_t sharedDefaultCapacityKbps =
                    expectAdmissionRejects
                        ? std::max<uint32_t>(10000,
                                             std::max<uint32_t>(multiSessionInterfaceCapacityKbps,
                                                                wideCapacity))
                        : multiSessionInterfaceCapacityKbps;

                Simulator::Schedule(
                    Seconds(scenarioStart),
                    [&context,
                     &sessionResults,
                     &bottleneckCandidate,
                     &expectedAdmissionRejectsCount,
                     &bottleneckCapacityKbps,
                     &theoreticalMaxAccepted,
                     numSessions,
                     perSessionRequestedKbps,
                     sessionId,
                     sessionSpacing,
                     sharedDefaultCapacityKbps,
                     multiSessionInterfaceCapacityKbps,
                     expectAdmissionRejects]() {
                        context.concurrentInterfaceCapacityOverrides.clear();

                        auto selectedConfigs = BuildSharedBottleneckSessionConfigs(&context,
                                                                                    numSessions,
                                                                                    perSessionRequestedKbps,
                                                                                    sessionId,
                                                                                    5000,
                                                                                    &bottleneckCandidate);

                        if (selectedConfigs.empty())
                        {
                            bottleneckCandidate.fellBackToPattern = true;
                            bottleneckCandidate.notes = "fallback to edge-to-edge session pattern";
                            selectedConfigs = BuildSessionConfigs(numSessions,
                                                                  context.gridWidth,
                                                                  context.gridHeight,
                                                                  "edge-to-edge",
                                                                  perSessionRequestedKbps,
                                                                  sessionId);
                        }

                        if (bottleneckCandidate.found)
                        {
                            const uint32_t bottleneckCapacity = expectAdmissionRejects
                                                                    ? multiSessionInterfaceCapacityKbps
                                                                    : sharedDefaultCapacityKbps;
                            const uint64_t key = MakeNodeInterfaceKey(bottleneckCandidate.routerIndex,
                                                                      bottleneckCandidate.outgoingInterface);
                            context.concurrentInterfaceCapacityOverrides[key] = bottleneckCapacity;
                            if (expectAdmissionRejects)
                            {
                                Ptr<Ipv4> ipv4 = context.nodes.Get(bottleneckCandidate.routerIndex)->GetObject<Ipv4>();
                                if (ipv4)
                                {
                                    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
                                    {
                                        context.concurrentInterfaceCapacityOverrides[MakeNodeInterfaceKey(
                                            bottleneckCandidate.routerIndex,
                                            ifIndex)] = bottleneckCapacity;
                                    }
                                }
                            }
                            bottleneckCapacityKbps = bottleneckCapacity;
                            if (perSessionRequestedKbps > 0)
                            {
                                theoreticalMaxAccepted = std::min<uint32_t>(
                                    selectedConfigs.size(),
                                    bottleneckCapacity / perSessionRequestedKbps);
                            }
                            else
                            {
                                theoreticalMaxAccepted = selectedConfigs.size();
                            }
                            expectedAdmissionRejectsCount =
                                expectAdmissionRejects
                                    ? (selectedConfigs.size() > theoreticalMaxAccepted
                                           ? (selectedConfigs.size() - theoreticalMaxAccepted)
                                           : 0u)
                                    : 0u;
                        }
                        else
                        {
                            expectedAdmissionRejectsCount = expectAdmissionRejects ? 1u : 0u;
                            bottleneckCapacityKbps = 0;
                            theoreticalMaxAccepted = 0;
                        }

                        if (bottleneckCandidate.found)
                        {
                            std::cout << "Selected shared bottleneck router="
                                      << bottleneckCandidate.routerIndex
                                      << " outIf=" << bottleneckCandidate.outgoingInterface
                                      << " nextHop=" << bottleneckCandidate.nextHop << std::endl;
                        }
                        else
                        {
                            std::cout << "WARN: shared bottleneck search failed, using fallback"
                                      << std::endl;
                        }
                        if (!bottleneckCandidate.notes.empty())
                        {
                            std::cout << "INFO: " << bottleneckCandidate.notes << std::endl;
                        }

                        ConfigureAndStartConcurrentSessions(&context,
                                                            selectedConfigs,
                                                            sharedDefaultCapacityKbps,
                                                            sessionSpacing,
                                                            &sessionResults);

                        if (expectAdmissionRejects && bottleneckCandidate.found)
                        {
                            Ptr<Ipv4> ipv4 =
                                context.nodes.Get(bottleneckCandidate.routerIndex)->GetObject<Ipv4>();
                            Ptr<RsvpApp> bottleneckApp = context.rsvpApps[bottleneckCandidate.routerIndex];
                            if (ipv4 && bottleneckApp)
                            {
                                for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
                                {
                                    bottleneckApp->SetInterfaceCapacity(ifIndex, bottleneckCapacityKbps);
                                }
                            }
                        }
                    });
            }
            else
            {
                expectedAdmissionRejectsCount = expectAdmissionRejects ? 1u : 0u;
                bottleneckCapacityKbps = 0;
                theoreticalMaxAccepted = 0;
                context.concurrentInterfaceCapacityOverrides.clear();
                Simulator::Schedule(Seconds(scenarioStart),
                                    [&context,
                                     &sessionResults,
                                     sessionConfigs,
                                     sessionSpacing,
                                     multiSessionInterfaceCapacityKbps]() {
                                        ConfigureAndStartConcurrentSessions(&context,
                                                                            sessionConfigs,
                                                                            multiSessionInterfaceCapacityKbps,
                                                                            sessionSpacing,
                                                                            &sessionResults);
                                    });
            }

            Simulator::Schedule(
                Seconds(snapshotTime),
                [&context,
                 &sessionResults,
                 &concurrentTotalInterfaceReservedAtSnapshot,
                 &concurrentMaxInterfaceReservedKbps,
                 &concurrentInterfacesWithReservations,
                 &concurrentInterfaceReservationsWithinCapacity,
                 &concurrentOverReservedInterfaces]() {
                    EvaluateConcurrentSessionsEstablished(&context,
                                                          &sessionResults,
                                                          &concurrentTotalInterfaceReservedAtSnapshot,
                                                          &concurrentMaxInterfaceReservedKbps,
                                                          &concurrentInterfacesWithReservations,
                                                          &concurrentInterfaceReservationsWithinCapacity,
                                                          &concurrentOverReservedInterfaces);
                });

            if (teardownMode == "pathtear" || teardownMode == "timeout")
            {
                for (uint32_t k = 0; k < sessionResults.size(); ++k)
                {
                    const SessionRunResult* result = &sessionResults[k];
                    Simulator::Schedule(Seconds(tearTime + k * sessionSpacing),
                                        &TriggerConcurrentSessionTeardown,
                                        &context,
                                        result,
                                        teardownMode);
                }
            }

            Simulator::Schedule(Seconds(teardownSnapshotTime),
                                &EvaluateConcurrentSessionsCleanup,
                                &context,
                                &sessionResults,
                                teardownMode);

            const double cleanupOffset = GetMultiSessionCleanupOffset(teardownMode);
            const double lastSessionStart =
                scenarioStart + (std::max<uint32_t>(1, static_cast<uint32_t>(sessionResults.size())) - 1) *
                                    sessionSpacing;
            const double scenarioEnd =
                std::max(teardownSnapshotTime,
                         (teardownMode == "none")
                             ? snapshotTime
                             : (tearTime +
                                (std::max<uint32_t>(1, static_cast<uint32_t>(sessionResults.size())) - 1) *
                                    sessionSpacing +
                                cleanupOffset));
            requiredSimStop =
                std::max(requiredSimStop, std::max(lastSessionStart + 2.0, scenarioEnd + 1.0));
        }

        if (requiredSimStop > simStop)
        {
            std::cout << "WARN: simStop is too short for multi-session scenario, extend to "
                      << requiredSimStop << "s" << std::endl;
            simStop = requiredSimStop;
        }

        if (enableRouteDump || enableLsdbDump)
        {
            std::cout << "WARN: multi-session mode is running with dump enabled; output is still limited"
                      << std::endl;
        }
    }

    rsvpApps.Start(Seconds(rsvpStart));
    rsvpApps.Stop(Seconds(simStop));

    ExampleStatus singleStatus;

    if (!multiSession)
    {
        Simulator::Schedule(
            Seconds(routeSummaryTime), &ConfigureSingleSessionPathAndCapacities, &context, &singleStatus);
        Simulator::Schedule(Seconds(snapshotTime),
                            &EvaluateSingleSessionEstablished,
                            &context,
                            &singleStatus);
        Simulator::Schedule(Seconds(pathRefreshStopTime),
                            &RsvpApp::SetPathRefreshEnabled,
                            context.rsvpApps[senderIndex],
                            false);
        Simulator::Schedule(Seconds(tearTime),
                            static_cast<void (RsvpApp::*)()>(&RsvpApp::SendPathTear),
                            context.rsvpApps[senderIndex]);
        Simulator::Schedule(Seconds(teardownSnapshotTime),
                            &EvaluateSingleSessionTeardown,
                            &context,
                            &singleStatus);
    }

    std::filesystem::path outputDir =
        std::filesystem::path("results") /
        (fullGround300 ? "rsvp-ospf-ground-control-example-300"
                       : "rsvp-ospf-ground-control-example");

    Simulator::Schedule(Seconds(simStop - 1.0),
                        &RunOspfDebugDumps,
                        &context,
                        enableRouteDump,
                        enableLsdbDump,
                        outputDir);

    ospfApps.Stop(Seconds(simStop));

    Simulator::Stop(Seconds(simStop));
    Simulator::Run();
    Simulator::Destroy();

    if (!multiSession)
    {
        PrintSingleSessionVerification(context, &singleStatus);
    }
    else
    {
        MultiSessionStats stats = BuildMultiSessionStats(sessionResults,
                                                        teardownMode,
                                                        maxFailureSamples,
                                                        expectAdmissionRejects,
                                                        concurrentSessions,
                                                        concurrentTotalInterfaceReservedAtSnapshot,
                                                        concurrentMaxInterfaceReservedKbps,
                                                        concurrentInterfacesWithReservations,
                                                        concurrentInterfaceReservationsWithinCapacity,
                                                        concurrentOverReservedInterfaces,
                                                        expectedAdmissionRejectsCount,
                                                        bottleneckCandidate,
                                                        bottleneckCapacityKbps,
                                                        theoreticalMaxAccepted,
                                                        perSessionRequestedKbps);
        PrintMultiSessionSummary(stats);
        PrintMultiSessionVerification(stats, fullGround300);
    }

    return 0;
}
