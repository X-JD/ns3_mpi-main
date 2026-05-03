/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-qos-protected-flow-example.cc
 * \brief 应用层 QoS forwarder 的 protected flow 限速验证。
 *
 * 该例程只验证：
 * - RsvpFlowTag(sessionId) + protected session registry 的生效；
 * - token bucket 将 protected 吞吐限制在预留带宽附近；
 * - teardown 后 protected 会话释放。
 *
 * 拓扑：sender -> router(RsvpQosForwarder) -> receiver。
 *
 * 不验证：
 * - best-effort 与 protected 的竞争（由独立例程验证）；
 * - OSPF 路由；
 * - QueueDisc/TrafficControl/NetDevice 层真实接口调度。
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

#include <cmath>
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
    uint32_t offeredKbps = 400;
    uint32_t forwarderRateKbps = 1000;
    double stopTime = 9.5;

    CommandLine cmd(__FILE__);
    cmd.AddValue("reservedKbps", "protected 预留带宽（Kbps）", reservedKbps);
    cmd.AddValue("offeredKbps", "protected offered 速率（Kbps）", offeredKbps);
    cmd.AddValue("forwarderRateKbps", "forwarder 输出速率（Kbps）", forwarderRateKbps);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    std::cout << "=== Experiment: QoS RSVP Protected Flow ===\n";
    std::cout << "Objective: verify RSVP-enabled protected flow is shaped near reserved service\n";
    std::cout << "Enabled mechanisms: RSVP reservation + application-layer QoS forwarder"
              << " token-bucket\n";
    std::cout << "Topology scale: 3 nodes (sender -> router -> receiver), single protected flow\n";
    std::cout << "Key parameters: reservedKbps=" << reservedKbps << ", offeredKbps=" << offeredKbps
              << ", forwarderRateKbps=" << forwarderRateKbps << ", stopTime=" << stopTime
              << "s\n";
    std::cout << "Expected behavior: protected flow gets service close to reservation under"
              << " congestion, but UDP/queue effects can still cause loss\n";

    const uint16_t forwarderPort = 10000;
    const uint16_t protectedPort = 11001;
    const uint16_t bestEffortPort = 11000;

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
    ipv4.SetBase("10.6.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.6.2.0", "255.255.255.0");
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

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedPort)));
    ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(nodes.Get(2));
    protectedSinkApps.Start(Seconds(0.0));
    protectedSinkApps.Stop(Seconds(stopTime));

    Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
    forwarder->SetAttribute("ListenPort", UintegerValue(forwarderPort));
    forwarder->SetAttribute("RemoteAddress", AddressValue(InetSocketAddress(receiverAddress, bestEffortPort)));
    forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortPort));
    forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedPort));
    forwarder->SetAttribute("OutputRate", DataRateValue(DataRate(std::to_string(forwarderRateKbps) + "Kbps")));
    nodes.Get(1)->AddApplication(forwarder);
    forwarder->SetStartTime(Seconds(0.0));
    forwarder->SetStopTime(Seconds(stopTime));

    Ptr<RsvpTaggedUdpClient> protectedClient = CreateObject<RsvpTaggedUdpClient>();
    protectedClient->SetAttribute("RemoteAddress", AddressValue(InetSocketAddress(routerIngressAddress, forwarderPort)));
    protectedClient->SetAttribute("RemotePort", UintegerValue(forwarderPort));
    protectedClient->SetAttribute("PacketSize", UintegerValue(200));
    protectedClient->SetAttribute("DataRate", DataRateValue(DataRate(std::to_string(offeredKbps) + "Kbps")));
    protectedClient->SetAttribute("SessionId", UintegerValue(1));
    protectedClient->SetAttribute("IsReserved", BooleanValue(true));
    nodes.Get(0)->AddApplication(protectedClient);
    protectedClient->SetStartTime(Seconds(1.5));
    protectedClient->SetStopTime(Seconds(stopTime - 0.5));

    // 第三阶段：使用 RsvpScenarioHelper 简化 RSVP 控制面安装；
    // QoS 数据面（forwarder/client/统计）仍由本例程显式配置。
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
    sessionConfig.stopTime = Seconds(7.5);
    sessionConfig.enablePathTear = true;
    scenario.AddUnicastSession(sessionConfig);

    Ptr<RsvpApp> senderRsvp = scenario.GetApp(nodes.Get(0));
    Ptr<RsvpApp> routerRsvp = scenario.GetApp(nodes.Get(1));
    Ptr<RsvpApp> receiverRsvp = scenario.GetApp(nodes.Get(2));
    routerRsvp->SetQosForwarder(forwarder);
    (void)receiverRsvp;

    uint64_t rxAtStart = 0;
    Simulator::Schedule(Seconds(4.0), [&]() {
        rxAtStart = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
    });

    uint64_t rxAtEnd = 0;
    Simulator::Schedule(Seconds(7.0), [&]() {
        rxAtEnd = DynamicCast<PacketSink>(protectedSinkApps.Get(0))->GetTotalRx();
    });

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    const double throughputKbps = KbpsFromBytes(rxAtEnd - rxAtStart, 3.0);
    const bool established = senderRsvp->HasEstablishedReservation(1);
    const bool protectedBytesPositive = (rxAtEnd > rxAtStart);
    const bool nearReserved = (throughputKbps >= reservedKbps * 0.85) &&
                              (throughputKbps <= reservedKbps * 1.20);
    const bool sessionReleased = !forwarder->IsProtectedSession(1);

    std::cout << "\nProtected bytes received: " << (rxAtEnd - rxAtStart) << "\n";
    std::cout << "Protected throughput (4s-7s): " << throughputKbps << " Kbps\n";
    std::cout << "Reservation established during run: " << (established ? "PASS" : "WARN")
              << "\n";
    std::cout << "Protected traffic delivered: " << (protectedBytesPositive ? "PASS" : "FAIL")
              << "\n";
    std::cout << "Throughput near reserved: " << (nearReserved ? "PASS" : "WARN") << "\n";
    std::cout << "Protected session cleared after teardown: "
              << (sessionReleased ? "PASS" : "WARN") << "\n";

    const bool pass = protectedBytesPositive && nearReserved && sessionReleased;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - RSVP-enabled protected flow receives service near reservation (prototype"
              << " model).\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
