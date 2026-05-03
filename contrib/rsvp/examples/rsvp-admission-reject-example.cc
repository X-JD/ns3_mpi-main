/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-admission-reject-example.cc
 * \brief RSVP admission control 拒绝场景验证。
 *
 * 该例程使用 RsvpScenarioHelper 简化安装，验证容量不足时 reservation 被拒绝且不占用资源。
 *
 * 拓扑：sender -> router -> receiver。
 *
 * 不验证：QoS 数据面、OSPF、多会话并发、stress。
 */

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-route-provider.h"
#include "ns3/rsvp-scenario-helper.h"

#include <iostream>
#include <string>

using namespace ns3;

int
main(int argc, char* argv[])
{
    uint32_t interfaceCapacityKbps = 150;
    uint32_t requestedKbps = 300;
    double stopTime = 6.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("interfaceCapacityKbps", "router 出接口容量（Kbps）", interfaceCapacityKbps);
    cmd.AddValue("requestedKbps", "receiver 请求带宽（Kbps）", requestedKbps);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    std::cout << "=== Experiment: RSVP Admission Reject ===\n";
    std::cout << "Objective: verify admission rejects reservation when capacity is insufficient\n";
    std::cout << "Enabled mechanisms: RSVP admission control, static route provider\n";
    std::cout << "Topology scale: 3 nodes (sender -> router -> receiver)\n";
    std::cout << "Key parameters: requestedKbps=" << requestedKbps
              << ", interfaceCapacityKbps=" << interfaceCapacityKbps
              << ", stopTime=" << stopTime << "s\n";
    std::cout << "Expected behavior: sender not established, receiver gets ResvErr, router keeps"
              << " zero reservation\n";
    std::cout << "Expected ResvErr mapping: ErrorCode=1 (Admission Control failure),"
              << " ErrorValue=2 (Requested bandwidth unavailable)\n";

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
    ipv4.SetBase("10.5.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.5.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if12 = ipv4.Assign(d12);

    Ptr<Ipv4> senderIpv4 = nodes.Get(0)->GetObject<Ipv4>();
    Ptr<Ipv4> routerIpv4 = nodes.Get(1)->GetObject<Ipv4>();
    const uint32_t senderIf = senderIpv4->GetInterfaceForDevice(d01.Get(0));
    const uint32_t routerToReceiverIf = routerIpv4->GetInterfaceForDevice(d12.Get(0));

    Ptr<StaticRsvpRouteProvider> senderProvider = CreateObject<StaticRsvpRouteProvider>();
    senderProvider->AddRoute(if12.GetAddress(1), if01.GetAddress(1), if01.GetAddress(0), senderIf);

    Ptr<StaticRsvpRouteProvider> routerProvider = CreateObject<StaticRsvpRouteProvider>();
    routerProvider->AddRoute(if12.GetAddress(1),
                             if12.GetAddress(1),
                             if12.GetAddress(0),
                             routerToReceiverIf);

    RsvpScenarioHelper scenario;
    scenario.SetRouteProvider(nodes.Get(0), senderProvider);
    scenario.SetRouteProvider(nodes.Get(1), routerProvider);

    RsvpInstallResult installed = scenario.Install(nodes);
    installed.apps.Start(Seconds(0.0));
    installed.apps.Stop(Seconds(stopTime));

    scenario.SetInterfaceCapacity(nodes.Get(1),
                                  routerToReceiverIf,
                                  DataRate(std::to_string(interfaceCapacityKbps) + "Kbps"));

    scenario.AddUnicastSession(1, nodes.Get(0), nodes.Get(2), DataRate(std::to_string(requestedKbps) + "Kbps"));
    scenario.ScheduleSessionStart(1, Seconds(0.1));

    Ptr<RsvpApp> sender = scenario.GetApp(nodes.Get(0));
    Ptr<RsvpApp> receiver = scenario.GetApp(nodes.Get(2));
    Ptr<RsvpApp> router = scenario.GetApp(nodes.Get(1));

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    const bool notEstablished = !sender->HasEstablishedReservation(1);
    const bool hasResvErr = receiver->HasReceivedResvErr(1);
    const bool noResvState = !router->HasResvState(1);
    const bool reservedZero = router->GetReservedCapacity() == 0 &&
                              router->GetInterfaceReservedBandwidth(routerToReceiverIf) == 0;

    std::cout << "\nSender reservation not established: " << (notEstablished ? "PASS" : "FAIL")
              << "\n";
    std::cout << "Receiver received ResvErr: " << (hasResvErr ? "PASS" : "FAIL") << "\n";
    std::cout << "Router has no ResvState: " << (noResvState ? "PASS" : "FAIL") << "\n";
    std::cout << "Reserved capacity remains 0: " << (reservedZero ? "PASS" : "FAIL")
              << "\n";

    const bool pass = notEstablished && hasResvErr && noResvState && reservedZero;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - admission rejected without resource occupation.\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
