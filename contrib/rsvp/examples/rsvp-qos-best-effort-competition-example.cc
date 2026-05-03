/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-qos-best-effort-competition-example.cc
 * \brief 应用层 QoS forwarder 中 protected 与 best-effort 竞争验证。
 *
 * 该例程验证：
 * - protected flow 在 reservation 下接近预留速率；
 * - best-effort 在 protected 激活时仍有服务；
 * - teardown 后 protected 会话释放。
 *
 * 拓扑：sender -> router(RsvpQosForwarder) -> receiver。
 *
 * 不验证：OSPF 路由、多跳 hop-by-hop、stress、QueueDisc 层真实调度。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-route-provider.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-scenario-helper.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <iostream>

using namespace ns3;

static double
KbpsFromBytes(uint64_t bytes, double duration)
{
    if (duration <= 0.0)
    {
        return 0.0;
    }
    return static_cast<double>(bytes) * 8.0 / duration / 1000.0;
}

int
main(int argc, char* argv[])
{
    uint32_t reservedKbps = 200;
    uint32_t protectedOfferedKbps = 400;
    uint32_t bestEffortOfferedKbps = 1800;
    uint32_t forwarderRateKbps = 1000;
    double stopTime = 10.5;

    CommandLine cmd(__FILE__);
    cmd.AddValue("reservedKbps", "protected 预留带宽（Kbps）", reservedKbps);
    cmd.AddValue("protectedOfferedKbps", "protected offered（Kbps）", protectedOfferedKbps);
    cmd.AddValue("bestEffortOfferedKbps", "best-effort offered（Kbps）", bestEffortOfferedKbps);
    cmd.AddValue("forwarderRateKbps", "forwarder 输出速率（Kbps）", forwarderRateKbps);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    std::cout << "=== Experiment: QoS RSVP-Enabled Competition ===\n";
    std::cout << "Objective: verify RSVP-enabled protected flow gets preferential service versus"
              << " best-effort under congestion\n";
    std::cout << "Enabled mechanisms: RSVP reservation + application-layer QoS forwarder"
              << " token-bucket\n";
    std::cout << "Topology scale: 3 nodes (sender -> router -> receiver), 2 competing flows\n";
    std::cout << "Key parameters: reservedKbps=" << reservedKbps
              << ", protectedOfferedKbps=" << protectedOfferedKbps
              << ", bestEffortOfferedKbps=" << bestEffortOfferedKbps
              << ", forwarderRateKbps=" << forwarderRateKbps << ", stopTime=" << stopTime
              << "s\n";
    std::cout << "Expected behavior: protected flow receives preferential service / closer to"
              << " reserved service; UDP and queue pressure may still cause loss\n";

    const uint16_t forwarderPort = 10000;
    const uint16_t bestEffortPort = 11000;
    const uint16_t protectedPort = 11001;

    NodeContainer nodes;
    nodes.Create(3);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer d01 = p2p.Install(nodes.Get(0), nodes.Get(1));
    NetDeviceContainer d12 = p2p.Install(nodes.Get(1), nodes.Get(2));

    InternetStackHelper internet;
    internet.Install(nodes);

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.7.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.7.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    const Ipv4Address senderAddress = if01.GetAddress(0);
    const Ipv4Address routerIngressAddress = if01.GetAddress(1);
    const Ipv4Address routerToReceiverAddress = if12.GetAddress(0);
    const Ipv4Address receiverAddress = if12.GetAddress(1);
    Ptr<Ipv4> senderIpv4 = nodes.Get(0)->GetObject<Ipv4>();
    Ptr<Ipv4> routerIpv4 = nodes.Get(1)->GetObject<Ipv4>();
    const uint32_t senderIf = senderIpv4->GetInterfaceForDevice(d01.Get(0));
    const uint32_t routerToReceiverIf = routerIpv4->GetInterfaceForDevice(d12.Get(0));

    PacketSinkHelper bestEffortSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), bestEffortPort)));
    ApplicationContainer beSinkApps = bestEffortSinkHelper.Install(nodes.Get(2));
    beSinkApps.Start(Seconds(0.0));
    beSinkApps.Stop(Seconds(stopTime));

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedPort)));
    ApplicationContainer prSinkApps = protectedSinkHelper.Install(nodes.Get(2));
    prSinkApps.Start(Seconds(0.0));
    prSinkApps.Stop(Seconds(stopTime));

    Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
    forwarder->SetAttribute("ListenPort", UintegerValue(forwarderPort));
    forwarder->SetAttribute("RemoteAddress", AddressValue(InetSocketAddress(receiverAddress, bestEffortPort)));
    forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortPort));
    forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedPort));
    forwarder->SetAttribute("OutputRate", DataRateValue(DataRate(std::to_string(forwarderRateKbps) + "Kbps")));
    nodes.Get(1)->AddApplication(forwarder);
    forwarder->SetStartTime(Seconds(0.0));
    forwarder->SetStopTime(Seconds(stopTime));

    OnOffHelper bestEffortClient("ns3::UdpSocketFactory", Address(InetSocketAddress(routerIngressAddress, forwarderPort)));
    bestEffortClient.SetAttribute("DataRate", DataRateValue(DataRate(std::to_string(bestEffortOfferedKbps) + "Kbps")));
    bestEffortClient.SetAttribute("PacketSize", UintegerValue(1000));
    bestEffortClient.SetAttribute("OnTime", StringValue("ns3::ConstantRandomVariable[Constant=1]"));
    bestEffortClient.SetAttribute("OffTime", StringValue("ns3::ConstantRandomVariable[Constant=0]"));
    ApplicationContainer beClientApps = bestEffortClient.Install(nodes.Get(0));
    beClientApps.Start(Seconds(1.0));
    beClientApps.Stop(Seconds(stopTime - 0.5));

    Ptr<RsvpTaggedUdpClient> protectedClient = CreateObject<RsvpTaggedUdpClient>();
    protectedClient->SetAttribute("RemoteAddress", AddressValue(InetSocketAddress(routerIngressAddress, forwarderPort)));
    protectedClient->SetAttribute("RemotePort", UintegerValue(forwarderPort));
    protectedClient->SetAttribute("PacketSize", UintegerValue(200));
    protectedClient->SetAttribute("DataRate", DataRateValue(DataRate(std::to_string(protectedOfferedKbps) + "Kbps")));
    protectedClient->SetAttribute("SessionId", UintegerValue(1));
    protectedClient->SetAttribute("IsReserved", BooleanValue(true));
    nodes.Get(0)->AddApplication(protectedClient);
    protectedClient->SetStartTime(Seconds(1.5));
    protectedClient->SetStopTime(Seconds(stopTime - 0.5));

    // 第三阶段：RSVP 控制面安装改由 RsvpScenarioHelper；
    // QoS 数据面（forwarder、best-effort/protected 流与统计）仍保持显式代码。
    Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
    senderProvider->AddRoute(receiverAddress, routerIngressAddress, senderAddress, senderIf);
    Ptr<StaticRsvpRouteProvider> routerProvider = CreateObject<StaticRsvpRouteProvider>();
    routerProvider->AddRoute(
        receiverAddress, receiverAddress, routerToReceiverAddress, routerToReceiverIf);

    RsvpScenarioHelper scenario;
    scenario.SetDefaultInterfaceCapacity(DataRate("5000Kbps"));
    scenario.SetRouteProvider(nodes.Get(0), senderProvider);
    scenario.SetRouteProvider(nodes.Get(1), routerProvider);
    RsvpInstallResult installResult = scenario.Install(nodes);
    installResult.apps.Start(Seconds(0.0));
    installResult.apps.Stop(Seconds(stopTime));

    RsvpSessionConfig sessionConfig;
    sessionConfig.sessionId = 1;
    sessionConfig.sender = nodes.Get(0);
    sessionConfig.receiver = nodes.Get(2);
    sessionConfig.reservedRate = DataRate(std::to_string(reservedKbps) + "Kbps");
    sessionConfig.startTime = Seconds(0.2);
    sessionConfig.stopTime = Seconds(8.0);
    sessionConfig.enablePathTear = true;
    scenario.AddUnicastSession(sessionConfig);

    Ptr<RsvpApp> senderRsvp = scenario.GetApp(nodes.Get(0));
    Ptr<RsvpApp> routerRsvp = scenario.GetApp(nodes.Get(1));
    Ptr<RsvpApp> receiverRsvp = scenario.GetApp(nodes.Get(2));
    routerRsvp->SetQosForwarder(forwarder);
    (void)senderRsvp;
    (void)receiverRsvp;

    uint64_t beRxStart = 0;
    uint64_t prRxStart = 0;
    Simulator::Schedule(Seconds(4.0), [&]() {
        beRxStart = DynamicCast<PacketSink>(beSinkApps.Get(0))->GetTotalRx();
        prRxStart = DynamicCast<PacketSink>(prSinkApps.Get(0))->GetTotalRx();
    });

    uint64_t beRxEnd = 0;
    uint64_t prRxEnd = 0;
    Simulator::Schedule(Seconds(7.0), [&]() {
        beRxEnd = DynamicCast<PacketSink>(beSinkApps.Get(0))->GetTotalRx();
        prRxEnd = DynamicCast<PacketSink>(prSinkApps.Get(0))->GetTotalRx();
    });

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    const double prThroughput = KbpsFromBytes(prRxEnd - prRxStart, 3.0);
    const double beThroughput = KbpsFromBytes(beRxEnd - beRxStart, 3.0);

    const bool protectedNearReserved = (prThroughput >= reservedKbps * 0.85) &&
                                       (prThroughput <= reservedKbps * 1.25);
    const bool bestEffortAlive = beThroughput > 0.0;
    const bool teardownReleased = !forwarder->IsProtectedSession(1);

    std::cout << "\nProtected throughput (4s-7s): " << prThroughput << " Kbps\n";
    std::cout << "Best-effort throughput (4s-7s): " << beThroughput << " Kbps\n";
    std::cout << "Protected near reserved: " << (protectedNearReserved ? "PASS" : "WARN") << "\n";
    std::cout << "Best-effort service > 0: " << (bestEffortAlive ? "PASS" : "FAIL") << "\n";
    std::cout << "Teardown released protected session: " << (teardownReleased ? "PASS" : "WARN")
              << "\n";

    const bool pass = protectedNearReserved && bestEffortAlive && teardownReleased;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - RSVP-enabled protected flow shows preferential service over best-effort"
              << " (prototype model, no zero-loss guarantee).\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
