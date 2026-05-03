/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ground300-bounded-stress-example.cc
 * \brief 300 节点 bounded stress 状态稳定性聚焦例程。
 *
 * 本例程直接构建 fullGround300 拓扑，并在受控参数下验证：
 * - 并发多 session 的 route/reservation 可建立；
 * - 压测窗口内可收到 protected 数据；
 * - teardown 后状态可清理。
 *
 * 语义边界：
 * - 仅支持状态稳定性结论；
 * - 不将结果解释为吞吐达标或性能上限证明。
 * - 数据面为应用层 RsvpQosForwarder，不是 QueueDisc/TrafficControl/NetDevice 层实现。
 */

#include "rsvp-example-utils.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <vector>

using namespace ns3;

namespace
{

struct SessionState
{
    uint32_t sessionId = 0;
    bool routeFound = false;
    bool reservationEstablished = false;
    bool protectedInstalledOnAllPathRouters = false;
    bool receiverRegistryOnAllPathRouters = false;
    bool receiverGotPackets = false;
    bool teardownClean = false;
};

static double
KbpsFromBytes(uint64_t bytes, double durationSec)
{
    if (durationSec <= 0.0)
    {
        return 0.0;
    }
    return static_cast<double>(bytes) * 8.0 / durationSec / 1000.0;
}

static void
PrintCheck(bool cond, const std::string& message, bool warnOnFalse)
{
    if (cond)
    {
        std::cout << "PASS: " << message << std::endl;
    }
    else
    {
        std::cout << (warnOnFalse ? "WARN: " : "FAIL: ") << message << std::endl;
    }
}

} // namespace

int
main(int argc, char* argv[])
{
    uint32_t numDataSessions = 3;
    uint32_t perSessionReservedKbps = 100;
    uint32_t perSessionProtectedOfferedKbps = 120;
    uint32_t forwarderRateKbps = 1000;
    uint32_t packetSize = 1400;
    double ospfStart = 0.5;
    double rsvpStart = 8.0;
    double dataStart = 11.0;
    double stressDataDuration = 1.5;
    double snapshotTime = 13.0;
    double tearTime = 14.0;
    double teardownSnapshotTime = 16.0;
    double stopTime = 100;
    uint32_t stressMaxPacketsPerSession = 4;
    bool autoStressTimeline = true;
    bool debugStress = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("numDataSessions", "并发数据会话数", numDataSessions);
    cmd.AddValue("perSessionReservedKbps", "每会话 reservation（Kbps）", perSessionReservedKbps);
    cmd.AddValue("perSessionProtectedOfferedKbps",
                 "每会话 offered（Kbps）",
                 perSessionProtectedOfferedKbps);
    cmd.AddValue("forwarderRateKbps", "forwarder 输出速率（Kbps）", forwarderRateKbps);
    cmd.AddValue("packetSize", "并发数据包大小（字节）", packetSize);
    cmd.AddValue("ospfStart", "OSPF 启动时间（秒）", ospfStart);
    cmd.AddValue("rsvpStart", "RSVP 启动时间（秒）", rsvpStart);
    cmd.AddValue("dataStart", "并发数据开始时间（秒）", dataStart);
    cmd.AddValue("stressDataDuration", "有界 stress 数据窗口时长（秒）", stressDataDuration);
    cmd.AddValue("snapshotTime", "数据快照时间（秒）", snapshotTime);
    cmd.AddValue("tearTime", "PathTear 时间（秒）", tearTime);
    cmd.AddValue("teardownSnapshotTime", "teardown 后快照时间（秒）", teardownSnapshotTime);
    cmd.AddValue("stopTime", "仿真结束时间（秒）", stopTime);
    cmd.AddValue("stressMaxPacketsPerSession", "每会话最大发送包数（0 表示不限制）", stressMaxPacketsPerSession);
    cmd.AddValue("autoStressTimeline", "自动修正 bounded stress 时间线", autoStressTimeline);
    cmd.AddValue("debugStress", "打印阶段级诊断日志", debugStress);
    cmd.Parse(argc, argv);

    auto stage = [&](const std::string& msg) {
        if (debugStress)
        {
            std::cout << "[debugStress] " << msg << std::endl;
        }
    };

    if (numDataSessions == 0)
    {
        numDataSessions = 1;
        std::cout << "WARN: numDataSessions=0 is invalid, auto-correct to 1" << std::endl;
    }
    if (perSessionProtectedOfferedKbps <= perSessionReservedKbps)
    {
        perSessionProtectedOfferedKbps = perSessionReservedKbps + 100;
        std::cout << "WARN: stress mode requires offered > reserved; auto-correct offered to "
                  << perSessionProtectedOfferedKbps << " Kbps" << std::endl;
    }
    if (packetSize == 0)
    {
        packetSize = 1400;
        std::cout << "WARN: packetSize=0 is invalid, auto-correct to 1400" << std::endl;
    }
    if (stressDataDuration <= 0.0)
    {
        stressDataDuration = 1.5;
        std::cout << "WARN: stressDataDuration<=0 is invalid, auto-correct to 1.5s" << std::endl;
    }

    if (autoStressTimeline)
    {
        rsvpStart = std::max(rsvpStart, ospfStart + 6.0);
        dataStart = std::max(dataStart, rsvpStart + 2.0);
        snapshotTime = std::max(snapshotTime, dataStart + 2.5);
        tearTime = std::max(tearTime, snapshotTime + 1.0);
        teardownSnapshotTime = std::max(teardownSnapshotTime, tearTime + 2.0);
        const double requiredStop = teardownSnapshotTime + 2.0;
        if (stopTime < requiredStop)
        {
            std::cout << "WARN: 仿真停止时间过早，自动延长至 " << requiredStop
                      << " 秒以适应限定压力时间线" << std::endl;
            stopTime = requiredStop;
        }
    }

    const uint32_t gridWidth = 20;
    const uint32_t gridHeight = 15;
    const uint32_t nodeCount = gridWidth * gridHeight;
    const uint32_t senderIndex = 0;
    const uint32_t receiverIndex = 299;
    const uint16_t forwarderListenPort = 10000;
    const uint16_t protectedSinkPort = 11001;

    const double nominalDataStop = dataStart + stressDataDuration;

    double estimatedPacketsPerSession =
        (static_cast<double>(perSessionProtectedOfferedKbps) * 1000.0 * stressDataDuration) /
        (static_cast<double>(packetSize) * 8.0);
    double cappedDataStop = nominalDataStop;
    if (stressMaxPacketsPerSession > 0)
    {
        const double pps = (static_cast<double>(perSessionProtectedOfferedKbps) * 1000.0) /
                           (static_cast<double>(packetSize) * 8.0);
        if (pps > 0.0)
        {
            const double maxDur =
                std::max(0.3, (static_cast<double>(stressMaxPacketsPerSession) - 0.25) / pps);
            cappedDataStop = std::min(nominalDataStop, dataStart + maxDur);
            estimatedPacketsPerSession = std::min(estimatedPacketsPerSession,
                                                  static_cast<double>(stressMaxPacketsPerSession));
        }
    }

    const double throughputWindow = std::max(0.2, snapshotTime - dataStart);

    std::cout << "=== 实验：Ground300 限定压力测试 ===\n";
    std::cout << "目标：验证并发RSVP会话的大规模拓扑限定压力状态下稳定性\n";
    std::cout << "启用机制：OSPF路由提供器、RSVP多会话预留、逐跳应用层转发器\n";
    std::cout << "拓扑规模：20x15网格（300个节点），发送方=0 接收方=299\n";
    std::cout << "关键参数：数据会话数" << numDataSessions
              << "，每会话预留Kbps=" << perSessionReservedKbps
              << "，每会话保护提供Kbps=" << perSessionProtectedOfferedKbps
              << "，转发器速率Kbps=" << forwarderRateKbps
              << "，压力数据持续时间=" << stressDataDuration
              << "秒，每会话最大数据包数=" << stressMaxPacketsPerSession << "\n";
    std::cout << "预期行为：在限定负载下会话干净地建立/拆除；这是压力/可扩展性状态验证，非吞吐量保证\n";
    std::cout << "估计每会话数据包数：" << std::fixed << std::setprecision(2)
              << estimatedPacketsPerSession << "\n";
    std::cout << "估计总源数据包数：" << std::fixed << std::setprecision(2)
              << (estimatedPacketsPerSession * numDataSessions) << "\n";

    stage("topology build begin");
    NodeContainer nodes;
    nodes.Create(nodeCount);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("10ms"));

    NetDeviceContainer devices;
    OspfApp::MetricsAdjList metrics(nodeCount);
    BuildGroundGridTopology(nodes, gridWidth, gridHeight, p2p, devices, metrics, 100);
    AssignPointToPointIpv4(devices, "10.90.0.0", "255.255.255.252");
    stage("topology built");

    auto primaryAddresses = CollectPrimaryAddresses(nodes);
    const Ipv4Address receiverAddress = primaryAddresses[receiverIndex];
    const auto addrToNode = BuildAddressToNodeMap(nodes);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(1.0)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(3.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(1.0)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    stage("OSPF apps installed");
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "FAIL: missing OspfApp on node " << i << std::endl;
            return 1;
        }
        app->SetArea(i % gridWidth + 1);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));
    // 维持 OSPF 到仿真结束，避免过早停止后影响数据期路由可达性判断。
    // 本例程的有界性由短时序 + 有界包数保证，不依赖提前停止 OSPF。
    const double ospfStopTime = stopTime;
    ospfApps.Stop(Seconds(ospfStopTime));
    stage("OSPF started");

    std::vector<Ptr<RsvpApp>> rsvpApps(nodeCount);
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodeCount);
    ApplicationContainer rsvpContainer;

    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(1);
        app->SetReceiverAddress(receiverAddress);
        app->SetAttribute("PathRefreshInterval", TimeValue(Seconds(1.5)));
        app->SetAttribute("SoftStateCheckInterval", TimeValue(Seconds(1.0)));
        app->SetAttribute("SoftStateTimeout", TimeValue(Seconds(4.0)));

        if (i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
        }
        else if (i == receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
            app->SetRequestedBandwidth(perSessionReservedKbps);
        }
        else
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(100000);
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
        app->SetRouteProvider(provider);

        rsvpApps[i] = app;
        providers[i] = provider;
        nodes.Get(i)->AddApplication(app);
        rsvpContainer.Add(app);
    }
    stage("route providers created");

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedSinkPort)));
    ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(nodes.Get(receiverIndex));
    protectedSinkApps.Start(Seconds(0.0));
    protectedSinkApps.Stop(Seconds(stopTime));

    // 在 fullGround300 中，最后一跳可能将 protected 包送到 receiver 的 forwarder 监听端口。
    // 为避免把该地址别名差异误判为“无收包”，额外监听该端口并与主 protected sink 合并统计。
    PacketSinkHelper protectedIngressSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), forwarderListenPort)));
    ApplicationContainer protectedIngressSinkApps =
        protectedIngressSinkHelper.Install(nodes.Get(receiverIndex));
    protectedIngressSinkApps.Start(Seconds(0.0));
    protectedIngressSinkApps.Stop(Seconds(stopTime));

    std::vector<Ptr<RsvpTaggedUdpClient>> flows;
    flows.reserve(numDataSessions);
    for (uint32_t i = 0; i < numDataSessions; ++i)
    {
        const uint32_t sessionId = i + 1;
        Ptr<RsvpTaggedUdpClient> flow = CreateObject<RsvpTaggedUdpClient>();
        flow->SetAttribute("PacketSize", UintegerValue(packetSize));
        flow->SetAttribute("DataRate",
                           DataRateValue(DataRate(std::to_string(perSessionProtectedOfferedKbps) +
                                                  "Kbps")));
        flow->SetAttribute("SessionId", UintegerValue(sessionId));
        flow->SetAttribute("IsReserved", BooleanValue(true));
        flow->SetRemote(InetSocketAddress(receiverAddress, protectedSinkPort), protectedSinkPort);
        nodes.Get(senderIndex)->AddApplication(flow);
        flow->SetStartTime(Seconds(dataStart));
        flow->SetStopTime(Seconds(cappedDataStop));
        flows.push_back(flow);
    }

    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodeCount);
    std::set<uint32_t> pathRouters;
    std::map<uint32_t, RsvpRouteProvider::RouteResult> pathRouterRoute;
    bool forwardersConfigured = false;

    std::vector<SessionState> sessions(numDataSessions);
    for (uint32_t i = 0; i < numDataSessions; ++i)
    {
        sessions[i].sessionId = i + 1;
    }

    bool routeFoundAll = false;
    bool reservationAll = false;
    bool protectedStateAll = false;
    bool receiverRegistryAll = false;
    bool receiverGotAny = false;
    bool teardownAll = false;
    bool noOverReservation = true;

    uint64_t rxStart = 0;
    uint64_t rxEnd = 0;
    double aggregateKbps = 0.0;

   std::cout << "时间线: ospf开始=" << ospfStart << " rsvp开始=" << rsvpStart
              << " 数据开始=" << dataStart << " 数据停止=" << cappedDataStop
              << " 快照=" << snapshotTime << " 撕裂=" << tearTime
              << " 拆除快照=" << teardownSnapshotTime << " 仿真停止=" << stopTime
              << std::endl;

    uint32_t configureRetry = 0;
    std::function<void()> configurePathAndForwarders;
    configurePathAndForwarders = [&]() {
        if (forwardersConfigured)
        {
            return;
        }
        stage("OSPF path trace callback entered");
        RsvpOspfPathTraceResult path =
            TraceOspfPath(providers, senderIndex, receiverIndex, receiverAddress, addrToNode, 512);

        if (!path.found && Simulator::Now().GetSeconds() + 0.6 < dataStart)
        {
            ++configureRetry;
            if (debugStress)
            {
                std::cout << "[debugStress] OSPF path trace miss, retry=" << configureRetry
                          << std::endl;
            }
            Simulator::Schedule(Seconds(0.5), configurePathAndForwarders);
            return;
        }

        pathRouters = BuildPathRouterSet(path.pathNodes, senderIndex, receiverIndex);
        for (auto& state : sessions)
        {
            state.routeFound = path.found;
        }

        std::cout << "=== 并发多会话数据平面设置 ===" << std::endl;
        for (auto& state : sessions)
        {
            std::cout << "会话ID=" << state.sessionId << " 发送方=" << senderIndex
                      << " 接收方=" << receiverIndex << " 有效="
                      << (state.routeFound ? "真" : "假") << " 路径="
                      << PathToString(path.pathNodes) << " 路径路由器=" << pathRouters.size()
                      << std::endl;
        }

        if (!path.found || pathRouters.empty())
        {
            return;
        }

        for (uint32_t nodeId : pathRouters)
        {
            const auto route = providers[nodeId]->Lookup(receiverAddress);
            pathRouterRoute[nodeId] = route;
            if (route.found && route.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
            {
                rsvpApps[nodeId]->SetInterfaceCapacity(route.interfaceIndex, forwarderRateKbps);
            }

            Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
            forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
            forwarder->SetAttribute("RemoteAddress",
                                    AddressValue(InetSocketAddress(receiverAddress,
                                                                   protectedSinkPort)));
            forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(protectedSinkPort));
            forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
            forwarder->SetAttribute("OutputRate",
                                    DataRateValue(DataRate(std::to_string(forwarderRateKbps) +
                                                           "Kbps")));
            forwarder->SetHopByHopForwardingEnabled(true);
            forwarder->SetNextHopForwarderPort(forwarderListenPort);
            forwarder->SetRouteProvider(providers[nodeId]);
            nodes.Get(nodeId)->AddApplication(forwarder);
            forwarder->SetStartTime(MilliSeconds(100));
            forwarder->SetStopTime(Seconds(stopTime));

            forwarders[nodeId] = forwarder;
            rsvpApps[nodeId]->SetQosForwarder(forwarder);
        }

        const auto senderRoute = providers[senderIndex]->Lookup(receiverAddress);
        if (senderRoute.found && IsValidNextHop(senderRoute.nextHop))
        {
            for (auto& flow : flows)
            {
                flow->SetRemote(InetSocketAddress(senderRoute.nextHop, forwarderListenPort),
                                forwarderListenPort);
            }
        }

        forwardersConfigured = true;
        stage("forwarders installed");
    };

    Simulator::Schedule(Seconds(std::max(ospfStart + 6.0, rsvpStart + 1.0)),
                        configurePathAndForwarders);

    Simulator::Schedule(Seconds(dataStart - 0.8), [&]() {
        stage("reservation start scheduled");
        for (auto& state : sessions)
        {
            rsvpApps[senderIndex]->SendPath(state.sessionId);
        }
    });
    Simulator::Schedule(Seconds(dataStart - 0.2), [&]() {
        for (auto& state : sessions)
        {
            rsvpApps[senderIndex]->SendPath(state.sessionId);
        }
    });

    Simulator::Schedule(Seconds(dataStart), [&]() {
        stage("data flow scheduled");
        rxStart = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx() +
                  DynamicCast<PacketSink>(protectedIngressSinkApps.Get(0))->GetTotalRx();
    });

    Simulator::Schedule(Seconds(snapshotTime), [&]() {
        stage("stress snapshot callback entered");
        rxEnd = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx() +
                DynamicCast<PacketSink>(protectedIngressSinkApps.Get(0))->GetTotalRx();
        const uint64_t rxDelta = (rxEnd >= rxStart) ? (rxEnd - rxStart) : 0;
        const uint64_t rxMain = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
        const uint64_t rxIngress =
            DynamicCast<PacketSink>(protectedIngressSinkApps.Get(0))->GetTotalRx();
        const uint64_t rxTotal = rxMain + rxIngress;
        aggregateKbps = KbpsFromBytes(rxDelta, throughputWindow);

        for (auto& state : sessions)
        {
            state.reservationEstablished =
                rsvpApps[senderIndex]->HasEstablishedReservation(state.sessionId);

            uint32_t protectedCount = 0;
            uint32_t registryCount = 0;
            for (uint32_t nodeId : pathRouters)
            {
                Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
                if (fwd && fwd->IsProtectedSession(state.sessionId))
                {
                    ++protectedCount;
                }
                if (fwd && fwd->HasSessionReceiver(state.sessionId))
                {
                    ++registryCount;
                }
            }

            state.protectedInstalledOnAllPathRouters =
                (!pathRouters.empty() && protectedCount == pathRouters.size());
            state.receiverRegistryOnAllPathRouters =
                (!pathRouters.empty() && registryCount == pathRouters.size());
            state.receiverGotPackets = (rxTotal > 0);

            std::cout << "会话ID=" << state.sessionId
                      << " 预留建立="
                      << (state.reservationEstablished ? "真" : "假")
                      << " 路径路由器含保护会话=" << protectedCount << "/"
                      << pathRouters.size() << " 路径路由器含接收方注册="
                      << registryCount << "/" << pathRouters.size()
                      << " 接收方保护字节增量=" << rxDelta << std::endl;
        }

        std::cout << "=== 并发聚合数据平面快照 ===" << std::endl;
        std::cout << "接收方保护字节总数: " << rxTotal
                  << " (主端口=" << rxMain << ", 入口端口=" << rxIngress << ")" << std::endl;
        std::cout << "接收方保护字节增量: " << rxDelta << std::endl;
        for (uint32_t nodeId : pathRouters)
        {
            Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
            if (fwd)
            {
                std::cout << "转发器节点 " << nodeId
                          << " 保护转发字节数=" << fwd->GetProtectedForwardedBytes()
                          << " 保护丢弃数据包数=" << fwd->GetProtectedDroppedPackets()
                          << std::endl;
            }
        }
        std::cout << "聚合保护吞吐量: " << std::fixed << std::setprecision(3)
                  << aggregateKbps << " Kbps" << std::endl;
        std::cout << "预期聚合目标: "
                  << std::min(numDataSessions * perSessionReservedKbps, forwarderRateKbps)
                  << " Kbps" << std::endl;
        std::cout << "注意: 此阶段不评估每会话公平性。" << std::endl;
    });
    
    Simulator::Schedule(Seconds(tearTime - 0.1), [&]() {
        rsvpApps[senderIndex]->SetPathRefreshEnabled(false);
    });

    Simulator::Schedule(Seconds(tearTime), [&]() {
        stage("tear scheduled");
        for (auto& state : sessions)
        {
            rsvpApps[senderIndex]->SendPathTear(state.sessionId);
        }
    });

    Simulator::Schedule(Seconds(teardownSnapshotTime), [&]() {
        stage("teardown snapshot callback entered");
        for (auto& state : sessions)
        {
            bool residual = false;
            for (uint32_t nodeId : pathRouters)
            {
                Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
                if (fwd && (fwd->IsProtectedSession(state.sessionId) ||
                            fwd->HasSessionReceiver(state.sessionId)))
                {
                    residual = true;
                    break;
                }
                auto it = pathRouterRoute.find(nodeId);
                if (it != pathRouterRoute.end() && it->second.found &&
                    it->second.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
                {
                    const uint32_t reserved =
                        rsvpApps[nodeId]->GetInterfaceReservedBandwidth(it->second.interfaceIndex);
                    if (reserved > forwarderRateKbps)
                    {
                        noOverReservation = false;
                    }
                    if (rsvpApps[nodeId]->HasInterfaceReservation(it->second.interfaceIndex,
                                                                  state.sessionId))
                    {
                        residual = true;
                        break;
                    }
                }
            }
            state.teardownClean = !residual;
        }
    });

    rsvpContainer.Start(Seconds(rsvpStart));
    rsvpContainer.Stop(Seconds(stopTime));

    stage("Simulator::Stop time set to " + std::to_string(stopTime));
    Simulator::Stop(Seconds(stopTime));
    stage("entering Simulator::Run");
    Simulator::Run();
    stage("leaving Simulator::Run");

    uint32_t routeFoundCount = 0;
    uint32_t reservationCount = 0;
    uint32_t protectedCount = 0;
    uint32_t registryCount = 0;
    uint32_t teardownCount = 0;
    uint32_t failures = 0;

    for (const auto& state : sessions)
    {
        routeFoundCount += state.routeFound ? 1 : 0;
        reservationCount += state.reservationEstablished ? 1 : 0;
        protectedCount += state.protectedInstalledOnAllPathRouters ? 1 : 0;
        registryCount += state.receiverRegistryOnAllPathRouters ? 1 : 0;
        teardownCount += state.teardownClean ? 1 : 0;

        if (!(state.routeFound && state.reservationEstablished &&
              state.protectedInstalledOnAllPathRouters &&
              state.receiverRegistryOnAllPathRouters && state.receiverGotPackets &&
              state.teardownClean))
        {
            ++failures;
        }
    }

    routeFoundAll = (routeFoundCount == numDataSessions);
    reservationAll = (reservationCount == numDataSessions);
    protectedStateAll = (protectedCount == numDataSessions);
    receiverRegistryAll = (registryCount == numDataSessions);
    const uint64_t finalRxMain = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
    const uint64_t finalRxIngress =
        DynamicCast<PacketSink>(protectedIngressSinkApps.Get(0))->GetTotalRx();
    const uint64_t finalRxTotal = finalRxMain + finalRxIngress;
    receiverGotAny = (finalRxTotal > 0);
    teardownAll = (teardownCount == numDataSessions);

    const double expectedTarget =
        std::min(numDataSessions * perSessionReservedKbps, forwarderRateKbps);
    const bool aggregateThroughputNearTarget =
        (aggregateKbps >= expectedTarget * 0.4) && (aggregateKbps <= expectedTarget * 1.6);

    std::cout << "=== 并发数据平面摘要 ===" << std::endl;
    std::cout << "总会话数: " << numDataSessions << std::endl;
    std::cout << "找到路由: " << routeFoundCount << "/" << numDataSessions << std::endl;
    std::cout << "预留建立: " << reservationCount << "/" << numDataSessions
              << std::endl;
    std::cout << "路径路由器上安装保护状态: " << protectedCount << "/"
              << numDataSessions << std::endl;
    std::cout << "路径路由器上安装接收方注册: " << registryCount << "/"
              << numDataSessions << std::endl;
    std::cout << "接收方保护字节增量: " << (rxEnd - rxStart) << std::endl;
    std::cout << "接收方保护字节总数: " << finalRxTotal
              << " (主端口=" << finalRxMain << ", 入口端口=" << finalRxIngress << ")"
              << std::endl;
    std::cout << "聚合保护吞吐量: " << std::fixed << std::setprecision(3)
              << aggregateKbps << " Kbps" << std::endl;
    std::cout << "拆除清理: " << teardownCount << "/" << numDataSessions << std::endl;
    std::cout << "失败: " << failures << "/" << numDataSessions << std::endl;

    std::cout << "=== 验证 ===" << std::endl;
    PrintCheck(routeFoundAll, "并发多会话数据平面路由追踪成功", false);
    PrintCheck(reservationAll, "并发多会话RSVP预留成功", false);
    PrintCheck(protectedStateAll,
               "路径路由器为所有并发会话保持保护状态",
               false);
    PrintCheck(receiverRegistryAll,
               "路径路由器为所有并发会话保持接收方注册",
               false);
    PrintCheck(receiverGotAny,
               "接收方保护接收器收到并发保护数据包",
               false);
    PrintCheck(aggregateThroughputNearTarget,
               "聚合保护吞吐量匹配预留/转发器限制",
               true);
    PrintCheck(teardownAll,
               "并发多会话拆除清理了转发器状态",
               false);
    PrintCheck(noOverReservation,
               "跟踪的路径接口上无过度预留",
               false);

    const bool stateStabilityPass = routeFoundAll && reservationAll && protectedStateAll &&
                                    receiverRegistryAll && receiverGotAny && teardownAll &&
                                    noOverReservation;

    std::cout << (stateStabilityPass ? "通过: " : "失败: ")
              << "fullGround300 并发多会话限定压力状态稳定性"
              << std::endl;

    const bool pass = stateStabilityPass;
    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - ground300 bounded stress validates state stability only (throughput line is"
              << " informational/warn-capable).\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
