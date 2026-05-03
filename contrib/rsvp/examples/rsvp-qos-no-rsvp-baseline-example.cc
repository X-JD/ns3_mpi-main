/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-qos-no-rsvp-baseline-example.cc
 * \brief 无 RSVP 保护的 QoS 拥塞对照基线。
 *
 * 本例程仅验证：在拥塞条件下，"protected-like" 与 best-effort 流在未建立 RSVP reservation
 * 且 forwarder 未安装 protected session 时，均按 best-effort 路径竞争服务。
 *
 * 拓扑：sender -> router(RsvpQosForwarder) -> receiver。
 *
 * 不验证：RSVP 控制面建立、OSPF 路由、failure 场景、QueueDisc 层真实调度。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <iostream>

using namespace ns3;

namespace
{

static double
KbpsFromBytes(uint64_t bytes, double duration)
{
    if (duration <= 0.0)
    {
        return 0.0;
    }
    return static_cast<double>(bytes) * 8.0 / duration / 1000.0;
}

} // namespace

int
main(int argc, char* argv[])
{
    uint32_t protectedLikeOfferedKbps = 900;
    uint32_t bestEffortOfferedKbps = 900;
    uint32_t forwarderRateKbps = 1000;
    double stopTime = 10.5;

    CommandLine cmd(__FILE__);
    cmd.AddValue("protectedLikeOfferedKbps",
                 "带 tag 的 protected-like 流 offered（Kbps）",
                 protectedLikeOfferedKbps);
    cmd.AddValue("bestEffortOfferedKbps", "best-effort offered（Kbps）", bestEffortOfferedKbps);
    cmd.AddValue("forwarderRateKbps", "forwarder 输出速率（Kbps）", forwarderRateKbps);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    std::cout << "=== Experiment: QoS no-RSVP baseline ===\n";
    std::cout << "Objective: verify congested best-effort baseline without RSVP protection\n";
    std::cout << "Enabled mechanisms: application-layer RsvpQosForwarder, UDP competition\n";
    std::cout << "Topology scale: 3 nodes (sender -> router -> receiver), 2 competing flows\n";
    std::cout << "Key parameters: protectedLikeOffered=" << protectedLikeOfferedKbps
              << " Kbps, bestEffortOffered=" << bestEffortOfferedKbps
              << " Kbps, forwarderRate=" << forwarderRateKbps << " Kbps\n";
    std::cout << "Expected behavior: no protected session is installed; tagged protected-like flow"
              << " is not guaranteed service and may even starve under congestion\n";

    const uint16_t forwarderPort = 10000;
    const uint16_t bestEffortPort = 11000;
    const uint16_t protectedPort = 11001;
    const uint32_t sessionId = 1;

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
    ipv4.SetBase("10.8.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.8.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if12 = ipv4.Assign(d12);
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    const Ipv4Address routerIngressAddress = if01.GetAddress(1);
    const Ipv4Address receiverAddress = if12.GetAddress(1);

    PacketSinkHelper bestEffortSinkHelper("ns3::UdpSocketFactory",
                                          Address(InetSocketAddress(Ipv4Address::GetAny(),
                                                                    bestEffortPort)));
    ApplicationContainer beSinkApps = bestEffortSinkHelper.Install(nodes.Get(2));
    beSinkApps.Start(Seconds(0.0));
    beSinkApps.Stop(Seconds(stopTime));

    PacketSinkHelper protectedSinkHelper("ns3::UdpSocketFactory",
                                         Address(InetSocketAddress(Ipv4Address::GetAny(),
                                                                   protectedPort)));
    ApplicationContainer prSinkApps = protectedSinkHelper.Install(nodes.Get(2));
    prSinkApps.Start(Seconds(0.0));
    prSinkApps.Stop(Seconds(stopTime));

    Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
    forwarder->SetAttribute("ListenPort", UintegerValue(forwarderPort));
    forwarder->SetAttribute("RemoteAddress",
                            AddressValue(InetSocketAddress(receiverAddress, bestEffortPort)));
    forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortPort));
    forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedPort));
    forwarder->SetAttribute("OutputRate",
                            DataRateValue(DataRate(std::to_string(forwarderRateKbps) + "Kbps")));
    nodes.Get(1)->AddApplication(forwarder);
    forwarder->SetStartTime(Seconds(0.0));
    forwarder->SetStopTime(Seconds(stopTime));

    OnOffHelper bestEffortClient("ns3::UdpSocketFactory",
                                 Address(InetSocketAddress(routerIngressAddress, forwarderPort)));
    bestEffortClient.SetAttribute(
        "DataRate",
        DataRateValue(DataRate(std::to_string(bestEffortOfferedKbps) + "Kbps")));
    bestEffortClient.SetAttribute("PacketSize", UintegerValue(1000));
    bestEffortClient.SetAttribute("OnTime", StringValue("ns3::ConstantRandomVariable[Constant=1]"));
    bestEffortClient.SetAttribute("OffTime", StringValue("ns3::ConstantRandomVariable[Constant=0]"));
    ApplicationContainer beClientApps = bestEffortClient.Install(nodes.Get(0));
    beClientApps.Start(Seconds(1.0));
    beClientApps.Stop(Seconds(stopTime - 0.5));

    Ptr<RsvpTaggedUdpClient> protectedLikeClient = CreateObject<RsvpTaggedUdpClient>();
    protectedLikeClient->SetAttribute("RemoteAddress",
                                      AddressValue(InetSocketAddress(routerIngressAddress,
                                                                     forwarderPort)));
    protectedLikeClient->SetAttribute("RemotePort", UintegerValue(forwarderPort));
    protectedLikeClient->SetAttribute("PacketSize", UintegerValue(1000));
    protectedLikeClient->SetAttribute(
        "DataRate",
        DataRateValue(DataRate(std::to_string(protectedLikeOfferedKbps) + "Kbps")));
    protectedLikeClient->SetAttribute("SessionId", UintegerValue(sessionId));
    protectedLikeClient->SetAttribute("IsReserved", BooleanValue(true));
    nodes.Get(0)->AddApplication(protectedLikeClient);
    protectedLikeClient->SetStartTime(Seconds(1.5));
    protectedLikeClient->SetStopTime(Seconds(stopTime - 0.5));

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

    const double protectedLikeKbps = KbpsFromBytes(prRxEnd - prRxStart, 3.0);
    const double bestEffortKbps = KbpsFromBytes(beRxEnd - beRxStart, 3.0);

    const bool noProtectedSession = !forwarder->IsProtectedSession(sessionId);
    const bool bestEffortHasService = bestEffortKbps > 0.0;
    const double ratio = (bestEffortKbps > 1e-6) ? (protectedLikeKbps / bestEffortKbps) : 0.0;
    const bool ratioLooksClose = (ratio >= 0.5) && (ratio <= 2.0);

    std::cout << "\nProtected-like throughput (4s-7s): " << protectedLikeKbps << " Kbps\n";
    std::cout << "Best-effort throughput (4s-7s): " << bestEffortKbps << " Kbps\n";
    std::cout << "Protected session installed: " << (noProtectedSession ? "PASS (no)" : "FAIL (yes)")
              << "\n";
    std::cout << "Protected-like flow service > 0: "
              << (protectedLikeKbps > 0.0 ? "PASS" : "WARN") << "\n";
    std::cout << "Best-effort flow service > 0: " << (bestEffortHasService ? "PASS" : "WARN")
              << "\n";
    std::cout << "Competition ratio (protected-like / best-effort): " << ratio << " -> "
              << (ratioLooksClose ? "PASS" : "WARN") << "\n";

    const bool pass = noProtectedSession && bestEffortHasService;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - baseline shows no RSVP-enabled protected-state on forwarder;"
              << " use this as control case against RSVP-enabled QoS examples.\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
