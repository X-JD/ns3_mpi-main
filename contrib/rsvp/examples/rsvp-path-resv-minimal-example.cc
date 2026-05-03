/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-path-resv-minimal-example.cc
 * \brief RSVP Path/Resv 最小闭环验证。
 *
 * 该例程使用 RsvpScenarioHelper 简化基础控制面 app 安装与会话调度，
 * 仅封装安装流程，不改变 RsvpApp 协议语义。
 *
 * 拓扑：sender -> router -> receiver。
 *
 * 不验证：
 * - QoS 数据转发；
 * - OSPF 路由集成；
 * - 多会话并发；
 * - stress 负载；
 * - QueueDisc/TrafficControl 层调度。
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
    uint32_t reservedKbps = 200;
    double stopTime = 6.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("reservedKbps", "receiver 请求带宽（Kbps）", reservedKbps);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    std::cout << "=== Experiment: RSVP Path/Resv Minimal ===\n";
    std::cout << "Objective: verify receiver-initiated reservation establishes Path/Resv state\n";
    std::cout << "Enabled mechanisms: RSVP Path/Resv control plane, static route provider\n";
    std::cout << "Topology scale: 3 nodes (sender -> router -> receiver)\n";
    std::cout << "Key parameters: reservedKbps=" << reservedKbps << ", stopTime=" << stopTime
              << "s\n";
    std::cout << "Expected behavior: router installs PathState+ResvState and sender marks"
              << " reservation established\n";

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
    ipv4.SetBase("10.1.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.1.2.0", "255.255.255.0");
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
    scenario.SetDefaultInterfaceCapacity(DataRate("1000Kbps"));
    scenario.SetRouteProvider(nodes.Get(0), senderProvider);
    scenario.SetRouteProvider(nodes.Get(1), routerProvider);

    RsvpInstallResult installed = scenario.Install(nodes);
    installed.apps.Start(Seconds(0.0));
    installed.apps.Stop(Seconds(stopTime));

    scenario.AddUnicastSession(1, nodes.Get(0), nodes.Get(2), DataRate(std::to_string(reservedKbps) + "Kbps"));
    scenario.ScheduleSessionStart(1, Seconds(0.1));

    Ptr<RsvpApp> sender = scenario.GetApp(nodes.Get(0));
    Ptr<RsvpApp> router = scenario.GetApp(nodes.Get(1));

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    const bool pathStateCreated = router->HasPathState(1);
    const bool resvStateCreated = router->HasResvState(1);
    const bool reservationEstablished = sender->HasEstablishedReservation(1);

    std::cout << "\nPath state created: " << (pathStateCreated ? "PASS" : "FAIL") << "\n";
    std::cout << "Resv state created: " << (resvStateCreated ? "PASS" : "FAIL") << "\n";
    std::cout << "Reservation established: " << (reservationEstablished ? "PASS" : "FAIL")
              << "\n";

    const bool pass = pathStateCreated && resvStateCreated && reservationEstablished;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - Path/Resv minimal control-plane closure.\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
