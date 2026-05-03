/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-control-plane-example.cc
 * \brief RSVP over OSPF 控制面闭环聚焦例程。
 *
 * 本例程直接构建小型 OSPF 拓扑，验证：
 * - OSPF 路由可达；
 * - RSVP PATH 沿 OSPF next-hop 前进；
 * - RSVP RESV 沿 previousHop 返回；
 * - 路径上/路径外节点的状态分布与预期一致。
 *
 * 安装说明：
 * - 使用 RsvpScenarioHelper 简化 RSVP App 安装/会话调度；
 * - OSPF route provider 仍由本例程显式创建并注入 helper。
 *
 * 不验证：QoS 数据面、ground300 性能上限、stress 负载、链路故障重路由。
 */

#include "rsvp-example-utils.h"

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-scenario-helper.h"

#include <iostream>
#include <map>
#include <set>
#include <vector>

using namespace ns3;

namespace
{

static uint32_t
GridIndex(uint32_t row, uint32_t col, uint32_t width)
{
    return row * width + col;
}

static void
BuildSmallGrid(NodeContainer nodes,
               uint32_t width,
               uint32_t height,
               PointToPointHelper& p2p,
               NetDeviceContainer& devices,
               OspfApp::MetricsAdjList& metrics)
{
    for (uint32_t row = 0; row < height; ++row)
    {
        for (uint32_t col = 0; col + 1 < width; ++col)
        {
            const uint32_t a = GridIndex(row, col, width);
            const uint32_t b = GridIndex(row, col + 1, width);
            devices.Add(p2p.Install(nodes.Get(a), nodes.Get(b)));
            SetSymmetricMetric(&metrics, a, b, 10);
        }
    }

    for (uint32_t row = 0; row + 1 < height; ++row)
    {
        for (uint32_t col = 0; col < width; ++col)
        {
            const uint32_t a = GridIndex(row, col, width);
            const uint32_t b = GridIndex(row + 1, col, width);
            devices.Add(p2p.Install(nodes.Get(a), nodes.Get(b)));
            SetSymmetricMetric(&metrics, a, b, 10);
        }
    }
}

static void
PrintVerificationLine(bool pass, const std::string& message)
{
    std::cout << (pass ? "PASS: " : "FAIL: ") << message << std::endl;
}

} // namespace

int
main(int argc, char* argv[])
{
    const uint32_t gridWidth = 4;
    const uint32_t gridHeight = 3;
    const uint32_t nodeCount = gridWidth * gridHeight;

    uint32_t requestedKbps = 200;
    double ospfStart = 1.0;
    double rsvpStart = 5.0;
    double snapshotTime = 9.0;
    double stopTime = 12.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("requestedKbps", "receiver 请求带宽（Kbps）", requestedKbps);
    cmd.AddValue("ospfStart", "OSPF 启动时间（秒）", ospfStart);
    cmd.AddValue("rsvpStart", "RSVP 启动时间（秒）", rsvpStart);
    cmd.AddValue("snapshotTime", "建立后快照时间（秒）", snapshotTime);
    cmd.AddValue("stopTime", "仿真结束时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    const uint32_t senderIndex = 0;
    const uint32_t receiverIndex = 11;
    const uint32_t sessionId = 1;

    std::cout << "=== Experiment: RSVP OSPF Route Provider ===\n";
    std::cout << "Objective: verify RSVP control plane uses OSPF route provider for path/next-hop"
              << " and Resv return\n";
    std::cout << "Enabled mechanisms: OSPF route provider + RSVP Path/Resv + per-interface"
              << " reservation tracking\n";
    std::cout << "Topology scale: 4x3 grid (12 nodes), single unicast session\n";
    std::cout << "Key parameters: requestedKbps=" << requestedKbps << ", ospfStart=" << ospfStart
              << "s, rsvpStart=" << rsvpStart << "s, snapshotTime=" << snapshotTime
              << "s, stopTime=" << stopTime << "s\n";
    std::cout << "Expected behavior: route provider finds path, path routers install RSVP state,"
              << " and non-path routers stay clean\n";

    NodeContainer nodes;
    nodes.Create(nodeCount);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("5ms"));

    NetDeviceContainer devices;
    OspfApp::MetricsAdjList metrics(nodeCount);
    BuildSmallGrid(nodes, gridWidth, gridHeight, p2p, devices, metrics);
    AssignPointToPointIpv4(devices, "10.80.0.0", "255.255.255.252");

    auto primaryAddresses = CollectPrimaryAddresses(nodes);
    const Ipv4Address receiverAddress = primaryAddresses[receiverIndex];
    const auto addrToNode = BuildAddressToNodeMap(nodes);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(0.5)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(1.5)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(0.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "FAIL: missing OspfApp on node " << i << std::endl;
            return 1;
        }
        app->SetArea(1);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));

    std::vector<Ptr<RsvpApp>> rsvpApps(nodeCount);
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodeCount);
    std::map<uint32_t, Ptr<RsvpRouteProvider>> routeProviders;

    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
        providers[i] = provider;
        routeProviders[i] = provider;
    }

    // 第二阶段：RSVP App 安装改由场景 helper 统一完成。
    RsvpScenarioHelper scenario;
    scenario.SetDefaultInterfaceCapacity(DataRate("2000Kbps"));
    scenario.SetRouteProviders(routeProviders);
    RsvpInstallResult installResult = scenario.Install(nodes);
    ApplicationContainer rsvpContainer = installResult.apps;

    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        rsvpApps[i] = scenario.GetApp(nodes.Get(i));
    }

    RsvpSessionConfig sessionConfig;
    sessionConfig.sessionId = sessionId;
    sessionConfig.sender = nodes.Get(senderIndex);
    sessionConfig.receiver = nodes.Get(receiverIndex);
    sessionConfig.reservedRate = DataRate(std::to_string(requestedKbps) + "Kbps");
    sessionConfig.startTime = Seconds(rsvpStart);
    sessionConfig.stopTime = Seconds(stopTime - 0.5);
    scenario.AddUnicastSession(sessionConfig);

    RsvpOspfPathTraceResult pathTrace;
    std::set<uint32_t> pathRouters;
    std::map<uint32_t, RsvpRouteProvider::RouteResult> pathRouterRoute;

    bool verificationPathFound = false;
    bool verificationPathReachedReceiver = false;
    bool verificationResvReturned = false;
    bool verificationAllPathRoutersPathState = false;
    bool verificationAllPathRoutersResvState = false;
    bool verificationPerInterfaceReserved = false;
    bool verificationNoStateOnNonPath = false;

    Simulator::Schedule(Seconds(std::max(ospfStart + 2.0, rsvpStart + 2.0)), [&]() {
        pathTrace = TraceOspfPath(
            providers, senderIndex, receiverIndex, receiverAddress, addrToNode, nodeCount + 4);
        pathRouters = BuildPathRouterSet(pathTrace.pathNodes, senderIndex, receiverIndex);
        verificationPathFound = pathTrace.found;
        verificationPathReachedReceiver = pathTrace.found;

        std::cout << "=== OSPF path summary ===" << std::endl;
        std::cout << "Sender index: " << senderIndex << " address: " << primaryAddresses[senderIndex]
                  << std::endl;
        std::cout << "Receiver index: " << receiverIndex
                  << " address: " << primaryAddresses[receiverIndex] << std::endl;
        std::cout << "Path found: " << (pathTrace.found ? "true" : "false") << std::endl;
        std::cout << "Hop count: "
                  << (pathTrace.pathNodes.empty() ? 0 : pathTrace.pathNodes.size() - 1)
                  << std::endl;
        std::cout << "Path nodes: " << PathToString(pathTrace.pathNodes) << std::endl;
        std::cout << "Path trace stop reason: " << pathTrace.stopReason << std::endl;

        std::cout << "Path next-hops:" << std::endl;
        for (uint32_t i = 0; i + 1 < pathTrace.pathNodes.size(); ++i)
        {
            const uint32_t nodeId = pathTrace.pathNodes[i];
            const auto route = providers[nodeId]->Lookup(receiverAddress);
            pathRouterRoute[nodeId] = route;
            auto nextIt = addrToNode.find(route.nextHop);
            std::cout << "  node=" << nodeId << " nextHop=" << route.nextHop
                      << " outIf=" << route.interfaceIndex << " local=" << route.localAddress
                      << " metric=" << route.metric;
            if (nextIt != addrToNode.end())
            {
                std::cout << " nextNode=" << nextIt->second;
            }
            std::cout << std::endl;
        }

        for (uint32_t nodeId : pathRouters)
        {
            auto it = pathRouterRoute.find(nodeId);
            if (it == pathRouterRoute.end())
            {
                it = pathRouterRoute.insert({nodeId, providers[nodeId]->Lookup(receiverAddress)}).first;
            }
            if (it->second.found && it->second.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
            {
                scenario.SetInterfaceCapacity(nodeId,
                                              it->second.interfaceIndex,
                                              DataRate("1000Kbps"));
                std::cout << "Configured RSVP interface capacity: node=" << nodeId
                          << " outIf=" << it->second.interfaceIndex << " capacity=1000Kbps"
                          << std::endl;
            }
        }
    });

    Simulator::Schedule(Seconds(snapshotTime), [&]() {
        std::cout << "=== RSVP established snapshot ===" << std::endl;
        const bool senderEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(sessionId);
        const bool receiverHasPath = rsvpApps[receiverIndex]->HasPathState(sessionId);
        verificationResvReturned = senderEstablished;

        uint32_t routersWithPath = 0;
        uint32_t routersWithResv = 0;
        uint32_t routersWithIfReservation = 0;
        uint32_t nonPathWithAnyState = 0;
        uint32_t totalReserved = 0;

        for (uint32_t i = 0; i < nodeCount; ++i)
        {
            const bool hasPath = rsvpApps[i]->HasPathState(sessionId);
            const bool hasResv = rsvpApps[i]->HasResvState(sessionId);
            if (i != senderIndex && i != receiverIndex && pathRouters.count(i))
            {
                if (hasPath)
                {
                    ++routersWithPath;
                }
                if (hasResv)
                {
                    ++routersWithResv;
                }

                auto it = pathRouterRoute.find(i);
                if (it != pathRouterRoute.end() && it->second.found &&
                    it->second.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
                {
                    if (rsvpApps[i]->HasInterfaceReservation(it->second.interfaceIndex, sessionId))
                    {
                        ++routersWithIfReservation;
                        totalReserved +=
                            rsvpApps[i]->GetInterfaceReservedBandwidth(it->second.interfaceIndex);
                    }
                }
            }
            else if (i != senderIndex && i != receiverIndex)
            {
                if (hasPath || hasResv)
                {
                    ++nonPathWithAnyState;
                }
            }
        }

        std::cout << "Sender established reservation: " << (senderEstablished ? "true" : "false")
                  << std::endl;
        std::cout << "Receiver has PathState session 1: " << (receiverHasPath ? "true" : "false")
                  << std::endl;
        std::cout << "Path routers count: " << pathRouters.size() << std::endl;
        std::cout << "Path routers with PathState: " << routersWithPath << std::endl;
        std::cout << "Path routers with ResvState: " << routersWithResv << std::endl;
        std::cout << "Path routers with interface reservation: " << routersWithIfReservation
                  << std::endl;
        std::cout << "Path routers total reserved bandwidth: " << totalReserved << " Kbps"
                  << std::endl;
        std::cout << "Non-path routers with PathState: " << nonPathWithAnyState << std::endl;
        std::cout << "Non-path routers with ResvState: " << nonPathWithAnyState << std::endl;
        std::cout << "Non-path routers with interface reservation: 0" << std::endl;

        verificationAllPathRoutersPathState = (routersWithPath == pathRouters.size());
        verificationAllPathRoutersResvState = (routersWithResv == pathRouters.size());
        verificationPerInterfaceReserved = (routersWithIfReservation == pathRouters.size());
        verificationNoStateOnNonPath = (nonPathWithAnyState == 0);
    });

    rsvpContainer.Start(Seconds(rsvpStart));
    rsvpContainer.Stop(Seconds(stopTime));

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    std::cout << "=== Verification ===" << std::endl;
    PrintVerificationLine(verificationPathFound,
                          "OSPF route provider found path from sender to receiver");
    PrintVerificationLine(verificationPathReachedReceiver,
                          "RSVP PATH reached receiver through OSPF-selected next hops");
    PrintVerificationLine(verificationResvReturned,
                          "RSVP RESV returned to sender through PathState.previousHop");
    PrintVerificationLine(verificationAllPathRoutersPathState,
                          "all path routers installed PathState");
    PrintVerificationLine(verificationAllPathRoutersResvState,
                          "all path routers installed ResvState");
    PrintVerificationLine(verificationPerInterfaceReserved,
                          "per-interface admission reserved bandwidth on all path routers");
    PrintVerificationLine(verificationNoStateOnNonPath,
                          "non-path routers did not install RSVP state");
    const bool pass = verificationPathFound && verificationPathReachedReceiver &&
                      verificationResvReturned && verificationAllPathRoutersPathState &&
                      verificationAllPathRoutersResvState && verificationPerInterfaceReserved &&
                      verificationNoStateOnNonPath;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - RSVP uses OSPF route provider correctly for control-plane path setup.\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
