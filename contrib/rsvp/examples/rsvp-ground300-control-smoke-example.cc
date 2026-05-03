/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ground300-control-smoke-example.cc
 * \brief 300 节点 ground 拓扑 RSVP 控制面 smoke 验证。
 *
 * 该例程验证：
 * - fullGround300（20x15）上 OSPF 路由可用；
 * - RSVP Path/Resv 建立；
 * - PathTear 后状态清理。
 *
 * 语义边界：
 * - 这是 smoke 级可运行性验证，不是性能上限评估；
 * - 不验证 QoS 数据吞吐。
 */

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"

#include <iostream>
#include <map>
#include <vector>

using namespace ns3;
using MetricsAdjList = OspfApp::MetricsAdjList;

static uint32_t
GridIndex(uint32_t row, uint32_t col, uint32_t gridWidth)
{
    return row * gridWidth + col;
}

static void
BuildGroundGridTopology(NodeContainer nodes,
                        uint32_t gridWidth,
                        uint32_t gridHeight,
                        PointToPointHelper& p2p,
                        NetDeviceContainer& devices,
                        MetricsAdjList& metrics)
{
    for (uint32_t col = 0; col < gridWidth; ++col)
    {
        uint32_t i = GridIndex(0, col, gridWidth);
        uint32_t j = GridIndex(0, (col + 1) % gridWidth, gridWidth);
        devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
        SetSymmetricMetric(&metrics, i, j, 100);
    }

    for (uint32_t row = 0; row < gridHeight; ++row)
    {
        for (uint32_t col = 0; col < gridWidth; ++col)
        {
            uint32_t i = GridIndex(row, col, gridWidth);
            uint32_t j = GridIndex((row + 1) % gridHeight, col, gridWidth);
            devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
            SetSymmetricMetric(&metrics, i, j, 100);
        }
    }
}

static void
AssignPointToPointIpv4(NetDeviceContainer devices)
{
    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.10.0.0", "255.255.255.252");
    for (uint32_t i = 0; i + 1 < devices.GetN(); i += 2)
    {
        NetDeviceContainer link;
        link.Add(devices.Get(i));
        link.Add(devices.Get(i + 1));
        ipv4.Assign(link);
        ipv4.NewNetwork();
    }
}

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

int
main(int argc, char* argv[])
{
    uint32_t requestedKbps = 200;
    double ospfStart = 1.0;
    double rsvpStart = 22.0;
    double tearTime = 35.0;
    double checkTime = 38.0;
    double stopTime = 40.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("requestedKbps", "reservation 请求带宽（Kbps）", requestedKbps);
    cmd.AddValue("ospfStart", "OSPF 启动时间（秒）", ospfStart);
    cmd.AddValue("rsvpStart", "RSVP 启动时间（秒）", rsvpStart);
    cmd.AddValue("tearTime", "PathTear 时间（秒）", tearTime);
    cmd.AddValue("checkTime", "teardown 后检查时间（秒）", checkTime);
    cmd.AddValue("stopTime", "仿真停止时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    const uint32_t gridWidth = 20;
    const uint32_t gridHeight = 15;
    const uint32_t nodeCount = gridWidth * gridHeight;
    const uint32_t senderIndex = 0;
    const uint32_t receiverIndex = 299;

    std::cout << "=== RSVP ground300 control smoke example ===\n";
    std::cout << "Goal: verify basic RSVP control-plane closure on fullGround300\n";
    std::cout << "Topology: ground-grid 20x15 (300 nodes)\n";
    std::cout << "Mode: smoke\n";

    NodeContainer nodes;
    nodes.Create(nodeCount);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("10ms"));

    NetDeviceContainer devices;
    MetricsAdjList metrics(nodeCount);
    BuildGroundGridTopology(nodes, gridWidth, gridHeight, p2p, devices, metrics);
    AssignPointToPointIpv4(devices);

    std::vector<Ipv4Address> primary(nodeCount, Ipv4Address::GetAny());
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<Ipv4> ip = nodes.Get(i)->GetObject<Ipv4>();
        for (uint32_t ifIndex = 1; ifIndex < ip->GetNInterfaces(); ++ifIndex)
        {
            if (ip->GetNAddresses(ifIndex) > 0)
            {
                Ipv4Address a = ip->GetAddress(ifIndex, 0).GetLocal();
                if (a != Ipv4Address::GetAny() && a != Ipv4Address::GetLoopback())
                {
                    primary[i] = a;
                    break;
                }
            }
        }
    }

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(10)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "FAIL: missing OspfApp on node " << i << "\n";
            return 1;
        }
        app->SetArea(i % gridWidth + 1);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));

    std::vector<Ptr<RsvpApp>> rsvp(nodeCount);
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodeCount);
    ApplicationContainer rsvpApps;

    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(1);
        app->SetReceiverAddress(primary[receiverIndex]);

        if (i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
        }
        else if (i == receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
            app->SetRequestedBandwidth(requestedKbps);
        }
        else
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(5000);
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
        app->SetRouteProvider(provider);

        providers[i] = provider;
        rsvp[i] = app;
        nodes.Get(i)->AddApplication(app);
        rsvpApps.Add(app);
    }

    rsvpApps.Start(Seconds(rsvpStart));
    rsvpApps.Stop(Seconds(stopTime));

    bool senderEstablishedAtCheck = false;
    Simulator::Schedule(Seconds(checkTime - 3.0), [&]() {
        senderEstablishedAtCheck = rsvp[senderIndex]->HasEstablishedReservation(1);
    });

    Simulator::Schedule(Seconds(tearTime - 0.1),
                        &RsvpApp::SetPathRefreshEnabled,
                        rsvp[senderIndex],
                        false);
    Simulator::Schedule(Seconds(tearTime),
                        static_cast<void (RsvpApp::*)(uint32_t)>(&RsvpApp::SendPathTear),
                        rsvp[senderIndex],
                        1u);

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    const auto route = providers[senderIndex]->Lookup(primary[receiverIndex]);
    const bool ospfRouteFound = route.found;
    const bool reservationEstablished = senderEstablishedAtCheck;
    const bool senderReleased = !rsvp[senderIndex]->HasEstablishedReservation(1);
    const bool receiverPathCleared = !rsvp[receiverIndex]->HasPathState(1);

    uint32_t routersWithResidualState = 0;
    for (uint32_t i = 0; i < nodeCount; ++i)
    {
        if (i == senderIndex || i == receiverIndex)
        {
            continue;
        }
        if (rsvp[i]->HasPathState(1) || rsvp[i]->HasResvState(1))
        {
            ++routersWithResidualState;
        }
    }
    const bool noResidual = (routersWithResidualState == 0);

    std::cout << "\nOSPF route found: " << (ospfRouteFound ? "PASS" : "FAIL") << "\n";
    std::cout << "Reservation established in smoke window: "
              << (reservationEstablished ? "PASS" : "FAIL") << "\n";
    std::cout << "Sender reservation released after PathTear: "
              << (senderReleased ? "PASS" : "FAIL") << "\n";
    std::cout << "Receiver PathState cleared after PathTear: "
              << (receiverPathCleared ? "PASS" : "FAIL") << "\n";
    std::cout << "Residual RSVP state on transit routers: " << (noResidual ? "PASS" : "WARN")
              << " (count=" << routersWithResidualState << ")\n";

    const bool pass = ospfRouteFound && reservationEstablished && senderReleased && receiverPathCleared;

    std::cout << "\nScope note:\n";
    std::cout << "This is a control-plane smoke validation on 300 nodes. It does not prove"
              << " large-scale throughput limits or data-plane QoS performance.\n";
    std::cout << "\nFinal result: " << (pass ? "PASS" : "FAIL") << "\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
