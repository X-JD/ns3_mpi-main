/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-path-tear-example.cc
 * \brief RSVP PathTear 主动释放验证。
 *
 * 该例程使用 RsvpScenarioHelper 简化基础控制面 app 安装与会话调度，
 * 不改变 RsvpApp 的 PathTear 语义。
 *
 * 拓扑：sender -> router -> receiver。
 *
 * 不验证：QoS 数据面、OSPF、多会话并发、stress、QueueDisc 层行为。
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
    double tearTime = 3.0;
    double stopTime = 6.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("reservedKbps", "receiver 请求带宽（Kbps）", reservedKbps);
    cmd.AddValue("tearTime", "发送 PathTear 的时间（秒）", tearTime);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    std::cout << "=== Experiment: RSVP PathTear ===\n";
    std::cout << "Objective: verify PathTear actively clears reservation state and resources\n";
    std::cout << "Enabled mechanisms: RSVP PathTear control message, static route provider\n";
    std::cout << "Topology scale: 3 nodes (sender -> router -> receiver)\n";
    std::cout << "Key parameters: reservedKbps=" << reservedKbps << ", tearTime=" << tearTime
              << "s, stopTime=" << stopTime << "s\n";
    std::cout << "Expected behavior: router PathState/ResvState and sender reservation are cleared"
              << " after tear\n";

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
    ipv4.SetBase("10.2.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.2.2.0", "255.255.255.0");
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
    scenario.SchedulePathTear(1, Seconds(tearTime));

    Ptr<RsvpApp> sender = scenario.GetApp(nodes.Get(0));
    Ptr<RsvpApp> router = scenario.GetApp(nodes.Get(1));

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    const bool pathCleared = !router->HasPathState(1);
    const bool resvCleared = !router->HasResvState(1);
    const bool senderReleased = !sender->HasEstablishedReservation(1);

    std::cout << "\nPath state cleared after tear: " << (pathCleared ? "PASS" : "FAIL") << "\n";
    std::cout << "Resv state cleared after tear: " << (resvCleared ? "PASS" : "FAIL") << "\n";
    std::cout << "Sender reservation released: " << (senderReleased ? "PASS" : "FAIL")
              << "\n";

    const bool pass = pathCleared && resvCleared && senderReleased;
    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - PathTear active cleanup on state/resource.\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
