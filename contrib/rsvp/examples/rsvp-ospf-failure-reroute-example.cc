/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-failure-reroute-example.cc
 * \brief RSVP over OSPF 链路故障重路由与重新预留最小闭环验证。
 *
 * 该例程验证：
 * 1) failure 前 OSPF 选择主路径并完成 RSVP Path/Resv；
 * 2) 注入链路故障后 OSPF 收敛到备用路径；
 * 3) 使用显式 PathTear + re-establish（SendPath）完成重新预留；
 * 4) 旧路径预留最终被清理，新路径预留建立；
 * 5) protected 流量在 reroute 后恢复接收（允许故障期间短暂丢包）。
 *
 * 拓扑：
 * 0(sender) -- 1(A) -- 2(B) -- 4(receiver)
 *                 \      /
 *                  3(C)
 *
 * 语义边界：
 * - 本例是“简化 RSVP + 自定义 OSPF”原型下的 failure/reroute smoke 验证；
 * - 链路故障通过 SetLinkDown 注入，不等价于完整 OSPF 邻接状态机实现；
 * - 重新预留使用显式 teardown + re-establish，不代表完整 RSVP 守护进程路由事件订阅；
 * - 数据面为应用层 RsvpQosForwarder 原型，不是 QueueDisc/TrafficControl/NetDevice 层 QoS。
 *
 * 安装说明：
 * - 使用 RsvpScenarioHelper 简化 RSVP App 安装与会话配置；
 * - OSPF route provider、故障注入与 re-establish 仍由本例程显式控制。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/ospf-runtime-helper.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-scenario-helper.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <vector>

using namespace ns3;
using MetricsAdjList = OspfApp::MetricsAdjList;

namespace
{

struct PathTraceResult
{
    bool found = false;
    std::vector<uint32_t> pathNodes;
    std::string stopReason;
};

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

static std::vector<Ipv4Address>
CollectPrimaryAddresses(const NodeContainer& nodes)
{
    std::vector<Ipv4Address> addrs(nodes.GetN(), Ipv4Address::GetAny());
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Ipv4> ip = nodes.Get(i)->GetObject<Ipv4>();
        for (uint32_t ifIndex = 1; ifIndex < ip->GetNInterfaces(); ++ifIndex)
        {
            if (ip->GetNAddresses(ifIndex) == 0)
            {
                continue;
            }
            const Ipv4Address a = ip->GetAddress(ifIndex, 0).GetLocal();
            if (a != Ipv4Address::GetAny() && a != Ipv4Address::GetLoopback())
            {
                addrs[i] = a;
                break;
            }
        }
    }
    return addrs;
}

static std::map<Ipv4Address, uint32_t>
BuildAddressToNodeMap(const NodeContainer& nodes)
{
    std::map<Ipv4Address, uint32_t> addrToNode;
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Ipv4> ip = nodes.Get(i)->GetObject<Ipv4>();
        for (uint32_t ifIndex = 0; ifIndex < ip->GetNInterfaces(); ++ifIndex)
        {
            for (uint32_t k = 0; k < ip->GetNAddresses(ifIndex); ++k)
            {
                const Ipv4Address a = ip->GetAddress(ifIndex, k).GetLocal();
                if (a != Ipv4Address::GetAny() && a != Ipv4Address::GetLoopback())
                {
                    addrToNode[a] = i;
                }
            }
        }
    }
    return addrToNode;
}

static bool
IsValidNextHop(Ipv4Address addr)
{
    static const Ipv4Address zero("0.0.0.0");
    return addr != Ipv4Address::GetAny() && addr != zero;
}

static PathTraceResult
TraceOspfPath(const std::vector<Ptr<OspfRsvpRouteProvider>>& providers,
              uint32_t senderNode,
              uint32_t receiverNode,
              Ipv4Address receiverAddress,
              const std::map<Ipv4Address, uint32_t>& addrToNode,
              uint32_t hopLimit)
{
    PathTraceResult out;
    if (senderNode >= providers.size() || receiverNode >= providers.size())
    {
        out.stopReason = "invalid sender/receiver index";
        return out;
    }

    std::set<uint32_t> visited;
    uint32_t current = senderNode;

    for (uint32_t hop = 0; hop < hopLimit; ++hop)
    {
        out.pathNodes.push_back(current);
        if (current == receiverNode)
        {
            out.found = true;
            out.stopReason = "reached receiver";
            return out;
        }

        if (visited.count(current))
        {
            out.stopReason = "loop detected";
            return out;
        }
        visited.insert(current);

        Ptr<OspfRsvpRouteProvider> provider = providers[current];
        if (!provider)
        {
            out.stopReason = "missing route provider";
            return out;
        }

        const auto route = provider->Lookup(receiverAddress);
        if (!route.found)
        {
            out.stopReason = "route miss";
            return out;
        }

        if (!IsValidNextHop(route.nextHop))
        {
            out.stopReason = "invalid next hop";
            return out;
        }

        uint32_t nextNode = UINT32_MAX;
        auto it = addrToNode.find(route.nextHop);
        if (it != addrToNode.end())
        {
            nextNode = it->second;
        }
        else if (route.nextHop == receiverAddress)
        {
            nextNode = receiverNode;
        }

        if (nextNode == UINT32_MAX)
        {
            out.stopReason = "next hop unresolved";
            return out;
        }

        current = nextNode;
    }

    out.stopReason = "hop limit exceeded";
    return out;
}

static std::string
PathToString(const std::vector<uint32_t>& nodes)
{
    if (nodes.empty())
    {
        return "<empty>";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        if (i != 0)
        {
            oss << " -> ";
        }
        oss << nodes[i];
    }
    return oss.str();
}

static std::string
PathToCompactString(const std::vector<uint32_t>& nodes)
{
    if (nodes.empty())
    {
        return "<empty>";
    }
    std::ostringstream oss;
    for (size_t i = 0; i < nodes.size(); ++i)
    {
        if (i != 0)
        {
            oss << "->";
        }
        oss << nodes[i];
    }
    return oss.str();
}

static bool
PathEquals(const std::vector<uint32_t>& lhs, const std::vector<uint32_t>& rhs)
{
    return lhs == rhs;
}

static bool
PathContainsSubsequence(const std::vector<uint32_t>& path, const std::vector<uint32_t>& subseq)
{
    if (subseq.empty() || path.size() < subseq.size())
    {
        return false;
    }
    for (size_t i = 0; i + subseq.size() <= path.size(); ++i)
    {
        bool match = true;
        for (size_t j = 0; j < subseq.size(); ++j)
        {
            if (path[i + j] != subseq[j])
            {
                match = false;
                break;
            }
        }
        if (match)
        {
            return true;
        }
    }
    return false;
}

} // namespace

int
main(int argc, char* argv[])
{
    uint32_t reservedKbps = 200;
    uint32_t primaryCapacityKbps = 1000;
    uint32_t backupCapacityKbps = 1000;
    uint32_t protectedOfferedKbps = 300;
    double failTime = 20.0;
    double reestablishDelay = 2.0;
    double checkTime = 28.0;
    double stopTime = 40.0;
    bool verbose = false;
    bool enableMrPathDump = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("reservedKbps", "RSVP 预留带宽（Kbps）", reservedKbps);
    cmd.AddValue("primaryCapacityKbps", "主路径关键接口容量（Kbps）", primaryCapacityKbps);
    cmd.AddValue("backupCapacityKbps", "备用路径关键接口容量（Kbps）", backupCapacityKbps);
    cmd.AddValue("protectedOfferedKbps", "protected offered 发送速率（Kbps）", protectedOfferedKbps);
    cmd.AddValue("failTime", "链路故障注入时间（秒）", failTime);
    cmd.AddValue("reestablishDelay", "故障后重新发起 PATH 延迟（秒）", reestablishDelay);
    cmd.AddValue("checkTime", "故障后检查时间（秒）", checkTime);
    cmd.AddValue("stopTime", "仿真结束时间（秒）", stopTime);
    cmd.AddValue("verbose", "是否打印更多中间信息", verbose);
    cmd.AddValue("enableMrPathDump",
                 "是否导出并打印 OSPF MR pathId=1/2/3 路径表（仅本地逻辑拓扑计算，不改普通路由）",
                 enableMrPathDump);
    cmd.Parse(argc, argv);

    const uint32_t sessionId = 1;
    const double ospfStart = 1.0;
    const double rsvpStart = 5.0;
    const double dataStart = 8.0;
    const uint16_t forwarderPort = 10000;
    const uint16_t bestEffortSinkPort = 11000;
    const uint16_t protectedSinkPort = 11001;

    std::cout << "=== Experiment: RSVP OSPF Failure Scenario ===\n";
    std::cout << "Objective: verify link failure triggers OSPF path change and explicit RSVP"
              << " re-reservation\n";
    std::cout << "Enabled mechanisms: OSPF route provider, RSVP Path/Resv, explicit PathTear +"
              << " re-establish, hop-by-hop forwarder\n";
    std::cout << "Topology scale: 5 nodes, primary path 0-1-2-4 and backup segment 1-3-2\n";
    std::cout << "Key parameters: reservedKbps=" << reservedKbps
              << ", primaryCapacityKbps=" << primaryCapacityKbps
              << ", backupCapacityKbps=" << backupCapacityKbps
              << ", failTime=" << std::fixed << std::setprecision(3) << failTime
              << "s, reestablishDelay=" << reestablishDelay << "s, checkTime=" << checkTime
              << "s\n";
    std::cout << "Expected behavior: failure window may drop packets; after reroute, old reservation"
              << " is cleaned and traffic resumes on backup path\n";

    NodeContainer nodes;
    nodes.Create(5);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer d01 = p2p.Install(nodes.Get(0), nodes.Get(1));
    NetDeviceContainer d12 = p2p.Install(nodes.Get(1), nodes.Get(2));
    NetDeviceContainer d24 = p2p.Install(nodes.Get(2), nodes.Get(4));
    NetDeviceContainer d13 = p2p.Install(nodes.Get(1), nodes.Get(3));
    NetDeviceContainer d32 = p2p.Install(nodes.Get(3), nodes.Get(2));

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.20.1.0", "255.255.255.252");
    ipv4.Assign(d01);
    ipv4.NewNetwork();
    ipv4.Assign(d12);
    ipv4.NewNetwork();
    ipv4.Assign(d24);
    ipv4.NewNetwork();
    ipv4.Assign(d13);
    ipv4.NewNetwork();
    ipv4.Assign(d32);

    const std::vector<Ipv4Address> primaryAddr = CollectPrimaryAddresses(nodes);
    const Ipv4Address receiverAddress = primaryAddr[4];
    const auto addrToNode = BuildAddressToNodeMap(nodes);

    MetricsAdjList metrics(nodes.GetN());
    SetSymmetricMetric(&metrics, 0, 1, 10);
    SetSymmetricMetric(&metrics, 1, 2, 10);
    SetSymmetricMetric(&metrics, 2, 4, 10);
    SetSymmetricMetric(&metrics, 1, 3, 50);
    SetSymmetricMetric(&metrics, 3, 2, 50);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(0.5)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(1.5)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(0.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "FAIL: missing OspfApp on node " << i << "\n";
            return 1;
        }
        app->SetArea(1);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));

    std::vector<Ptr<RsvpApp>> rsvpApps(nodes.GetN());
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    std::map<uint32_t, Ptr<RsvpRouteProvider>> routeProviders;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
        providers[i] = provider;
        routeProviders[i] = provider;
    }

    // 第二阶段：RSVP 安装流程交由 RsvpScenarioHelper，故障注入与重建仍显式写在本例程。
    RsvpScenarioHelper scenario;
    scenario.SetDefaultInterfaceCapacity(DataRate("5000Kbps"));
    scenario.SetRouteProviders(routeProviders);
    RsvpInstallResult installResult = scenario.Install(nodes);
    ApplicationContainer rsvpContainer = installResult.apps;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        rsvpApps[i] = scenario.GetApp(nodes.Get(i));
    }

    RsvpSessionConfig sessionConfig;
    sessionConfig.sessionId = sessionId;
    sessionConfig.sender = nodes.Get(0);
    sessionConfig.receiver = nodes.Get(4);
    sessionConfig.reservedRate = DataRate(std::to_string(reservedKbps) + "Kbps");
    sessionConfig.startTime = Seconds(rsvpStart);
    scenario.AddUnicastSession(sessionConfig);

    const uint32_t if12_node1 = d12.Get(0)->GetIfIndex();
    const uint32_t if13_node1 = d13.Get(0)->GetIfIndex();
    const uint32_t if24_node2 = d24.Get(0)->GetIfIndex();
    const uint32_t if32_node3 = d32.Get(0)->GetIfIndex();

    scenario.SetInterfaceCapacity(
        nodes.Get(1), if12_node1, DataRate(std::to_string(primaryCapacityKbps) + "Kbps"));
    scenario.SetInterfaceCapacity(
        nodes.Get(1), if13_node1, DataRate(std::to_string(backupCapacityKbps) + "Kbps"));
    scenario.SetInterfaceCapacity(
        nodes.Get(2), if24_node2, DataRate(std::to_string(primaryCapacityKbps) + "Kbps"));
    scenario.SetInterfaceCapacity(
        nodes.Get(3), if32_node3, DataRate(std::to_string(backupCapacityKbps) + "Kbps"));

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedSinkPort)));
    ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(nodes.Get(4));
    protectedSinkApps.Start(Seconds(0.0));
    protectedSinkApps.Stop(Seconds(stopTime));

    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());
    for (uint32_t nodeId : {1u, 2u, 3u})
    {
        Ptr<RsvpQosForwarder> fwd = CreateObject<RsvpQosForwarder>();
        fwd->SetAttribute("ListenPort", UintegerValue(forwarderPort));
        fwd->SetAttribute("RemoteAddress",
                          AddressValue(InetSocketAddress(receiverAddress, bestEffortSinkPort)));
        fwd->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortSinkPort));
        fwd->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
        fwd->SetAttribute("OutputRate", DataRateValue(DataRate("1000Kbps")));
        fwd->SetHopByHopForwardingEnabled(true);
        fwd->SetNextHopForwarderPort(forwarderPort);
        fwd->SetRouteProvider(providers[nodeId]);

        nodes.Get(nodeId)->AddApplication(fwd);
        fwd->SetStartTime(Seconds(0.2));
        fwd->SetStopTime(Seconds(stopTime));

        rsvpApps[nodeId]->SetQosForwarder(fwd);
        forwarders[nodeId] = fwd;
    }

    Ptr<RsvpTaggedUdpClient> protectedFlow = CreateObject<RsvpTaggedUdpClient>();
    protectedFlow->SetAttribute("PacketSize", UintegerValue(500));
    protectedFlow->SetAttribute("DataRate",
                                DataRateValue(DataRate(std::to_string(protectedOfferedKbps) +
                                                       "Kbps")));
    protectedFlow->SetAttribute("SessionId", UintegerValue(sessionId));
    protectedFlow->SetAttribute("IsReserved", BooleanValue(true));
    protectedFlow->SetRemote(InetSocketAddress(receiverAddress, protectedSinkPort), protectedSinkPort);
    nodes.Get(0)->AddApplication(protectedFlow);
    protectedFlow->SetStartTime(Seconds(dataStart));
    protectedFlow->SetStopTime(Seconds(stopTime));

    rsvpContainer.Start(Seconds(rsvpStart));
    rsvpContainer.Stop(Seconds(stopTime));

    std::vector<uint32_t> initialPath;
    std::vector<uint32_t> reroutedPath;

    bool initialPathFound = false;
    bool initialPathIsPrimary = false;
    bool reservationBeforeFailure = false;
    bool oldPathReservationBeforeFailure = false;
    bool trafficBeforeFailure = false;

    bool reroutePathFound = false;
    bool pathChanged = false;
    bool rerouteLooksLikeBackup = false;
    bool reservationAfterReroute = false;
    bool oldReservationCleaned = false;
    bool newReservationInstalled = false;
    bool noPermanentDuplicate = false;
    bool trafficAfterReroute = false;

    uint64_t rxBeforeStart = 0;
    uint64_t rxBeforeEnd = 0;
    uint64_t rxAfterStart = 0;
    uint64_t rxAfterEnd = 0;

    const double ingressConfigTime = rsvpStart + 1.0;
    const double initialPathTime = failTime - 2.0;

    Simulator::Schedule(Seconds(ingressConfigTime), [&]() {
        const auto senderRoute = providers[0]->Lookup(receiverAddress);
        Ipv4Address ingressTarget = receiverAddress;
        uint16_t ingressPort = protectedSinkPort;
        if (senderRoute.found && IsValidNextHop(senderRoute.nextHop))
        {
            ingressTarget = senderRoute.nextHop;
            ingressPort = forwarderPort;
        }
        protectedFlow->SetRemote(InetSocketAddress(ingressTarget, ingressPort), ingressPort);
        if (verbose)
        {
            std::cout << "[" << Simulator::Now().GetSeconds() << "s] protected flow ingress target: "
                      << ingressTarget << ":" << ingressPort << "\n";
        }
    });

    Simulator::Schedule(Seconds(initialPathTime), [&]() {
        if (enableMrPathDump)
        {
            std::cout << "\nMR path table:\n";
            if (!providers[0]->BuildMrPaths(0, 4, 3))
            {
                std::cout << "BuildMrPaths(src=0,dst=4,maxPaths=3) failed\n";
            }

            for (uint32_t pathId = 1; pathId <= 3; ++pathId)
            {
                if (!providers[0]->HasMrPath(0, 4, pathId))
                {
                    std::cout << "src=0 dst=4 pathId=" << pathId << " build failed\n";
                    continue;
                }

                const auto mrPathNodes = providers[0]->GetMrPathNodes(0, 4, pathId);
                const auto mrEntries = providers[0]->GetMrPathEntries(0, 4, pathId);
                std::cout << "src=0 dst=4 pathId=" << pathId
                          << " pathNodes=" << PathToCompactString(mrPathNodes) << "\n";
                for (const auto& entry : mrEntries)
                {
                    std::cout << "entry current=" << entry.currentNodeId
                              << " nextHopNode=" << entry.nextHopNodeId
                              << " nextHopAddress=" << entry.nextHopAddress << "\n";
                }
            }
        }

        const auto path = TraceOspfPath(providers, 0, 4, receiverAddress, addrToNode, 16);
        initialPath = path.pathNodes;
        initialPathFound = path.found;
        initialPathIsPrimary = PathEquals(path.pathNodes, {0, 1, 2, 4});

        std::cout << "\nInitial OSPF path: " << PathToString(path.pathNodes) << "\n";
        if (verbose)
        {
            std::cout << "Initial path stop reason: " << path.stopReason << "\n";
        }

        const auto senderRoute = providers[0]->Lookup(receiverAddress);
        if (senderRoute.found && IsValidNextHop(senderRoute.nextHop))
        {
            protectedFlow->SetRemote(InetSocketAddress(senderRoute.nextHop, forwarderPort),
                                     forwarderPort);
        }
    });

    Simulator::Schedule(Seconds(failTime - 1.0), [&]() {
        rxBeforeStart = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
    });

    Simulator::Schedule(Seconds(failTime - 0.2), [&]() {
        rxBeforeEnd = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
        reservationBeforeFailure = rsvpApps[0]->HasEstablishedReservation(sessionId);
        oldPathReservationBeforeFailure = rsvpApps[1]->HasInterfaceReservation(if12_node1, sessionId);
    });

    Simulator::Schedule(Seconds(failTime), [&]() {
        std::cout << "\n--- Link failure injected ---\n";
        std::cout << "Failed link: 1 <-> 2\n";
        std::cout << "Failure model: SetLinkDown (receive error model=1.0), then explicit RSVP"
                  << " teardown + re-establish in this simplified prototype\n";

        SetLinkDown(d12.Get(0));
        SetLinkDown(d12.Get(1));

        rsvpApps[0]->SetPathRefreshEnabled(false);
        rsvpApps[0]->SendPathTear(sessionId);
    });

    Simulator::Schedule(Seconds(failTime + reestablishDelay), [&]() {
        rsvpApps[0]->SetPathRefreshEnabled(true);
        // helper 侧并不注入自动故障恢复，这里仍显式恢复 refresh + SendPath。
        rsvpApps[0]->StartPathRefresh(sessionId);
        rsvpApps[0]->SendPath(sessionId);
        if (verbose)
        {
            std::cout << "[" << Simulator::Now().GetSeconds()
                      << "s] re-establish PATH sent after failure\n";
        }
    });

    Simulator::Schedule(Seconds(failTime + reestablishDelay + 0.8), [&]() {
        rsvpApps[0]->SendPath(sessionId);
        if (verbose)
        {
            std::cout << "[" << Simulator::Now().GetSeconds() << "s] second PATH retry sent\n";
        }
    });

    Simulator::Schedule(Seconds(checkTime - 1.0), [&]() {
        rxAfterStart = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
    });

    Simulator::Schedule(Seconds(checkTime), [&]() {
        rxAfterEnd = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();

        const auto path = TraceOspfPath(providers, 0, 4, receiverAddress, addrToNode, 16);
        reroutedPath = path.pathNodes;
        reroutePathFound = path.found;
        pathChanged = (initialPathFound && reroutePathFound && initialPath != reroutedPath);
        rerouteLooksLikeBackup = PathContainsSubsequence(reroutedPath, {1, 3, 2});

        reservationAfterReroute = rsvpApps[0]->HasEstablishedReservation(sessionId);
        oldReservationCleaned = !rsvpApps[1]->HasInterfaceReservation(if12_node1, sessionId);

        const bool newOn13 = rsvpApps[1]->HasInterfaceReservation(if13_node1, sessionId);
        const bool newOn32 = rsvpApps[3]->HasInterfaceReservation(if32_node3, sessionId);
        const bool newOn24 = rsvpApps[2]->HasInterfaceReservation(if24_node2, sessionId);
        newReservationInstalled = newOn13 && newOn32 && newOn24;

        noPermanentDuplicate = oldReservationCleaned && newOn13;

        const uint64_t beforeDelta = (rxBeforeEnd >= rxBeforeStart) ? (rxBeforeEnd - rxBeforeStart) : 0;
        const uint64_t afterDelta = (rxAfterEnd >= rxAfterStart) ? (rxAfterEnd - rxAfterStart) : 0;
        trafficBeforeFailure = beforeDelta > 0;
        trafficAfterReroute = afterDelta > 0;

        std::cout << "\nRerouted OSPF path: " << PathToString(reroutedPath) << "\n";
        if (verbose)
        {
            std::cout << "Reroute path stop reason: " << path.stopReason << "\n";
        }
    });

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    std::cout << "\nInitial RSVP reservation: "
              << ((reservationBeforeFailure && oldPathReservationBeforeFailure) ? "PASS" : "FAIL")
              << "\n";
    std::cout << "Protected traffic before failure: " << (trafficBeforeFailure ? "PASS" : "WARN")
              << "\n";

    std::cout << "\nPath changed: " << (pathChanged ? "PASS" : "FAIL") << "\n";
    std::cout << "Initial path is primary (0->1->2->4): "
              << (initialPathIsPrimary ? "PASS" : "WARN") << "\n";
    std::cout << "Rerouted path includes backup segment (1->3->2): "
              << (rerouteLooksLikeBackup ? "PASS" : "WARN") << "\n";

    std::cout << "Old reservation cleanup: " << (oldReservationCleaned ? "PASS" : "FAIL") << "\n";
    std::cout << "New RSVP reservation: "
              << ((reservationAfterReroute && newReservationInstalled) ? "PASS" : "FAIL") << "\n";
    std::cout << "No permanent old/new duplicate reservation: "
              << (noPermanentDuplicate ? "PASS" : "FAIL") << "\n";

    std::cout << "Protected traffic after reroute: " << (trafficAfterReroute ? "PASS" : "WARN")
              << "\n";

    const uint64_t totalRx = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
    std::cout << "Receiver protected bytes (total): " << totalRx << "\n";

    const bool pass = initialPathFound && initialPathIsPrimary && reservationBeforeFailure &&
                      oldPathReservationBeforeFailure && reroutePathFound && pathChanged &&
                      rerouteLooksLikeBackup && reservationAfterReroute && newReservationInstalled &&
                      oldReservationCleaned && noPermanentDuplicate && trafficAfterReroute;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - simplified failure scenario validated OSPF reroute plus explicit RSVP"
              << " re-reservation (not full automatic failure recovery).\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
