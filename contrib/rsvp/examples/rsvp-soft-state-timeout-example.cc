/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-soft-state-timeout-example.cc
 * \brief RSVP soft-state timeout 被动清理验证。
 *
 * 该例程使用 RsvpScenarioHelper 简化 app 安装与会话启动，
 * 保持“建立后停止 refresh，再等待 timeout 清理”的实验语义。
 *
 * 拓扑：sender -> router -> receiver。
 *
 * 不验证：QoS 数据面、OSPF、多会话、stress、QueueDisc 层行为。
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
    double disableRefreshTime = 2.5;
    double stopTime = 8.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("reservedKbps", "receiver 请求带宽（Kbps）", reservedKbps);
    cmd.AddValue("disableRefreshTime", "关闭 PATH refresh 时间（秒）", disableRefreshTime);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    std::cout << "=== Experiment: RSVP Soft-State Timeout ===\n";
    std::cout << "Objective: verify refresh stop leads to timeout-based Path/Resv cleanup\n";
    std::cout << "Enabled mechanisms: RSVP soft-state refresh/timeout, static route provider\n";
    std::cout << "Topology scale: 3 nodes (sender -> router -> receiver)\n";
    std::cout << "Key parameters: reservedKbps=" << reservedKbps
              << ", disableRefreshTime=" << disableRefreshTime << "s, stopTime=" << stopTime
              << "s\n";
    std::cout << "Expected behavior: after refresh is disabled, router state times out and sender"
              << " reservation is released\n";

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
    ipv4.SetBase("10.3.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.3.2.0", "255.255.255.0");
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
    scenario.SetStateTimeout(Seconds(2.5));
    scenario.SetRouteProvider(nodes.Get(0), senderProvider);
    scenario.SetRouteProvider(nodes.Get(1), routerProvider);

    RsvpInstallResult installed = scenario.Install(nodes);
    installed.apps.Start(Seconds(0.0));
    installed.apps.Stop(Seconds(stopTime));

    scenario.AddUnicastSession(1, nodes.Get(0), nodes.Get(2), DataRate(std::to_string(reservedKbps) + "Kbps"));
    scenario.ScheduleSessionStart(1, Seconds(0.1));

    Ptr<RsvpApp> sender = scenario.GetApp(nodes.Get(0));
    Ptr<RsvpApp> router = scenario.GetApp(nodes.Get(1));

    Simulator::Schedule(Seconds(disableRefreshTime), &RsvpApp::SetPathRefreshEnabled, sender, false);

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    const bool timedOutPath = !router->HasPathState(1);
    const bool timedOutResv = !router->HasResvState(1);
    const bool senderReleased = !sender->HasEstablishedReservation(1);

    std::cout << "\nPathState timeout cleanup: " << (timedOutPath ? "PASS" : "FAIL") << "\n";
    std::cout << "ResvState timeout cleanup: " << (timedOutResv ? "PASS" : "FAIL") << "\n";
    std::cout << "Sender reservation released: " << (senderReleased ? "PASS" : "FAIL")
              << "\n";

    const bool pass = timedOutPath && timedOutResv && senderReleased;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - soft-state timeout cleanup after refresh stop.\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
