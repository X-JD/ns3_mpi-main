/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-state.h"
#include "ns3/rsvp-session-queue-disc.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/rsvp-tagged-udp-server.h"
#include "ns3/traffic-control-module.h"

#include <cstdint>
#include <iostream>
#include <map>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpSessionQueueDiscExample");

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

static Ptr<RsvpApp>
FindRsvpApp(Ptr<Node> node)
{
    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        Ptr<RsvpApp> app = DynamicCast<RsvpApp>(node->GetApplication(i));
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
    LogComponentEnable("RsvpSessionQueueDiscExample", LOG_LEVEL_INFO);
    LogComponentEnable("RsvpApp", LOG_LEVEL_INFO);
    LogComponentEnable("RsvpQosState", LOG_LEVEL_INFO);

    CommandLine cmd;
    cmd.Parse(argc, argv);

    // Topology:
    // s1 -- r1 ---- r2 -- d
    // s2 --|
    // s3 --|
    NodeContainer senders;
    senders.Create(3);

    Ptr<Node> r1 = CreateObject<Node>();
    Ptr<Node> r2 = CreateObject<Node>();
    Ptr<Node> dst = CreateObject<Node>();

    NodeContainer all;
    for (uint32_t i = 0; i < senders.GetN(); ++i)
    {
        all.Add(senders.Get(i));
    }
    all.Add(r1);
    all.Add(r2);
    all.Add(dst);

    InternetStackHelper internet;
    internet.Install(all);

    PointToPointHelper access;
    access.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
    access.SetChannelAttribute("Delay", StringValue("1ms"));

    PointToPointHelper bottleneck;
    bottleneck.SetDeviceAttribute("DataRate", StringValue("3Mbps"));
    bottleneck.SetChannelAttribute("Delay", StringValue("10ms"));

    std::vector<NetDeviceContainer> senderLinks;
    for (uint32_t i = 0; i < 3; ++i)
    {
        senderLinks.push_back(access.Install(senders.Get(i), r1));
    }

    NetDeviceContainer r1r2 = bottleneck.Install(r1, r2);
    NetDeviceContainer r2dst = access.Install(r2, dst);

    // Assign IPv4
    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.1.1.0", "255.255.255.252");
    for (auto& link : senderLinks)
    {
        ipv4.Assign(link);
        ipv4.NewNetwork();
    }

    ipv4.Assign(r1r2);
    ipv4.NewNetwork();

    ipv4.Assign(r2dst);

    // OSPF: configure metrics and install apps using the same pattern as the working OSPF examples.
    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(1)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(4)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(1)));
    ospfHelper.SetAttribute("ShortestPathUpdateDelay", TimeValue(MilliSeconds(0)));

    // Metrics adjacency list: symmetric metrics for physical p2p links.
    // Confirmed node ids:
    // s1=0, s2=1, s3=2, r1=3, r2=4, dst=5.
    OspfApp::MetricsAdjList metrics(all.GetN());

    const uint32_t s1NodeId = senders.Get(0)->GetId();
    const uint32_t s2NodeId = senders.Get(1)->GetId();
    const uint32_t s3NodeId = senders.Get(2)->GetId();
    const uint32_t r1NodeId = r1->GetId();
    const uint32_t r2NodeId = r2->GetId();
    const uint32_t dstNodeId = dst->GetId();

    auto addSymmetricMetric = [&metrics](uint32_t a, uint32_t b, uint32_t metric) {
        metrics[a].push_back({b, metric});
        metrics[b].push_back({a, metric});
    };

    addSymmetricMetric(s1NodeId, r1NodeId, 1);
    addSymmetricMetric(s2NodeId, r1NodeId, 1);
    addSymmetricMetric(s3NodeId, r1NodeId, 1);
    addSymmetricMetric(r1NodeId, r2NodeId, 1);
    addSymmetricMetric(r2NodeId, dstNodeId, 1);

    ApplicationContainer ospfApps =
        OspfApp::SetAllNodesMetrices(ospfHelper, all, &metrics);
    ospfApps.Start(Seconds(1.0));
    ospfApps.Stop(Seconds(14.0));

    // RSVP route provider: per node OspfRsvpRouteProvider
    std::vector<Ptr<OspfRsvpRouteProvider>> providers;
    providers.resize(all.GetN());

    for (uint32_t i = 0; i < all.GetN(); ++i)
    {
        Ptr<OspfApp> ospf = FindOspfApp(all.Get(i));
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetOspfApp(ospf);
        provider->SetNode(all.Get(i));
        providers[i] = provider;
    }

    // RSVP apps on r1, r2, and senders/dst as needed
    Ptr<RsvpQosState> qosState = CreateObject<RsvpQosState>();

    // Install RSVP apps
    ApplicationContainer rsvpApps;
    for (uint32_t i = 0; i < all.GetN(); ++i)
    {
        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetAttribute("PathRefreshInterval", TimeValue(Seconds(1.0)));
        app->SetAttribute("SoftStateTimeout", TimeValue(Seconds(30.0)));
        app->SetAttribute("SoftStateCheckInterval", TimeValue(Seconds(1.0)));
        // Default role: ROUTER; override on edges
        app->SetRole(RsvpApp::ROUTER);
        app->SetRouteProvider(providers[i]);
        app->SetQosState(qosState);
        all.Get(i)->AddApplication(app);
        rsvpApps.Add(app);
    }

    // Mark sender and receiver roles
    Ptr<RsvpApp> s1 = FindRsvpApp(senders.Get(0));
    Ptr<RsvpApp> s2 = FindRsvpApp(senders.Get(1));
    Ptr<RsvpApp> s3 = FindRsvpApp(senders.Get(2));
    Ptr<RsvpApp> d = FindRsvpApp(dst);

    s1->SetRole(RsvpApp::SENDER);
    s2->SetRole(RsvpApp::SENDER);
    s3->SetRole(RsvpApp::SENDER);
    d->SetRole(RsvpApp::RECEIVER);

    // Reservation sessions
    const uint32_t session1 = 1001;
    const uint32_t session2 = 1002;

    Ipv4Address dstAddr = dst->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
    Ipv4Address s1Addr = senders.Get(0)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();
    Ipv4Address s2Addr = senders.Get(1)->GetObject<Ipv4>()->GetAddress(1, 0).GetLocal();

    std::cout << "\nNode IDs:" << std::endl;
    std::cout << "  s1: " << senders.Get(0)->GetId() << std::endl;
    std::cout << "  s2: " << senders.Get(1)->GetId() << std::endl;
    std::cout << "  s3: " << senders.Get(2)->GetId() << std::endl;
    std::cout << "  r1: " << r1->GetId() << std::endl;
    std::cout << "  r2: " << r2->GetId() << std::endl;
    std::cout << "  dst: " << dst->GetId() << std::endl;

    std::cout << "\nAddresses:" << std::endl;
    std::cout << "  s1: " << s1Addr << std::endl;
    std::cout << "  s2: " << s2Addr << std::endl;
    std::cout << "  dst: " << dstAddr << std::endl;


    // Setup sender sessions and receiver reservations
    s1->AddSenderSession(session1, s1Addr, dstAddr, 2000);
    s2->AddSenderSession(session2, s2Addr, dstAddr, 1000);
    d->AddReceiverReservation(session1, s1Addr, dstAddr, 2000);
    d->AddReceiverReservation(session2, s2Addr, dstAddr, 1000);

    // Dynamically detect r1->r2 interface index
    Ptr<Ipv4> r1Ipv4 = r1->GetObject<Ipv4>();
    uint32_t bottleneckIfIndex = r1Ipv4->GetInterfaceForDevice(r1r2.Get(0));

    std::cout << "\nBottleneck interface index (r1->r2): " << bottleneckIfIndex << std::endl;

    // Install QueueDisc on r1->r2 device (bottleneck egress from r1)
    // First uninstall any existing queue disc
    TrafficControlHelper tch;
    tch.Uninstall(r1r2.Get(0));

    tch.SetRootQueueDisc("ns3::RsvpSessionQueueDisc",
                         "InterfaceIndex", UintegerValue(bottleneckIfIndex),
                         "BurstTime", TimeValue(MilliSeconds(20)),
                         "PerSessionMaxSize", QueueSizeValue(QueueSize("200p")),
                         "BestEffortMaxSize", QueueSizeValue(QueueSize("400p")),
                         "EnableBorrowing", BooleanValue(true));

    QueueDiscContainer qdiscs = tch.Install(r1r2.Get(0));
    Ptr<RsvpSessionQueueDisc> rsvpQdisc = DynamicCast<RsvpSessionQueueDisc>(qdiscs.Get(0));
    rsvpQdisc->SetQosState(qosState);

    // Keep best-effort borrowing enabled during OSPF/RSVP control-plane setup.
    // Disable it after reservations are expected to be established so the
    // data-plane validation shows RSVP sessions filling the 3 Mbps bottleneck.
    Simulator::Schedule(Seconds(3.3), [rsvpQdisc]() {
        rsvpQdisc->SetAttribute("EnableBorrowing", BooleanValue(false));
        std::cout << "Disabled RsvpSessionQueueDisc best-effort borrowing at "
                  << Simulator::Now().GetSeconds() << "s" << std::endl;
    });

    // Configure r1's RSVP app with bottleneck interface capacity (3 Mbps)
    Ptr<RsvpApp> r1RsvpApp = FindRsvpApp(r1);
    if (r1RsvpApp)
    {
        r1RsvpApp->SetInterfaceCapacity(bottleneckIfIndex, 3000); // 3 Mbps = 3000 Kbps
        std::cout << "Configured r1 RSVP interface " << bottleneckIfIndex
                  << " capacity: 3 Mbps" << std::endl;
    }

    // Configure r2's downstream interface toward dst so RESV admission is not rejected at r2.
    Ptr<Ipv4> r2Ipv4 = r2->GetObject<Ipv4>();
    uint32_t r2DstIfIndex = r2Ipv4->GetInterfaceForDevice(r2dst.Get(0));
    Ptr<RsvpApp> r2RsvpApp = FindRsvpApp(r2);
    if (r2RsvpApp)
    {
        r2RsvpApp->SetInterfaceCapacity(r2DstIfIndex, 100000); // r2->dst access link, 100 Mbps
        std::cout << "Configured r2 RSVP interface " << r2DstIfIndex
                  << " capacity: 100 Mbps" << std::endl;
    }

    // Start path refresh after OSPF has had time to converge.
    Simulator::Schedule(Seconds(2.0), &RsvpApp::StartPathRefresh, s1, session1);
    Simulator::Schedule(Seconds(2.0), &RsvpApp::StartPathRefresh, s2, session2);

    // Do not run the simulator here. RSVP control plane and data traffic
    // will execute during the single final Simulator::Run().

    // Print QoS state after reservation establishment
    std::cout << "\nQoS State reservations after PATH/RESV:" << std::endl;
    auto interfaces = qosState->GetInterfacesWithReservations();
    for (uint32_t iface : interfaces)
    {
        auto sessions = qosState->GetReservedSessions(iface);
        for (uint32_t sid : sessions)
        {
            DataRate rate = qosState->GetReservedRate(iface, sid);
            std::cout << "  Interface " << iface << " Session " << sid
                      << " reserved rate: " << rate.GetBitRate() / 1e6 << " Mbps" << std::endl;
        }
    }

    // Data traffic: use separate Tagged UDP servers for each session
    uint16_t port1 = 9001;
    uint16_t port2 = 9002;
    uint16_t portBE = 9003;

    // Install separate servers on destination for each session
    Ptr<RsvpTaggedUdpServer> server1 = CreateObject<RsvpTaggedUdpServer>();
    server1->SetAttribute("ListenPort", UintegerValue(port1));
    server1->SetAttribute("ExpectedSessionId", UintegerValue(session1));
    server1->SetAttribute("RequireReserved", BooleanValue(true));
    dst->AddApplication(server1);
    server1->SetStartTime(Seconds(3.0));
    server1->SetStopTime(Seconds(13.0));

    Ptr<RsvpTaggedUdpServer> server2 = CreateObject<RsvpTaggedUdpServer>();
    server2->SetAttribute("ListenPort", UintegerValue(port2));
    server2->SetAttribute("ExpectedSessionId", UintegerValue(session2));
    server2->SetAttribute("RequireReserved", BooleanValue(true));
    dst->AddApplication(server2);
    server2->SetStartTime(Seconds(3.0));
    server2->SetStopTime(Seconds(13.0));

    Ptr<RsvpTaggedUdpServer> serverBE = CreateObject<RsvpTaggedUdpServer>();
    serverBE->SetAttribute("ListenPort", UintegerValue(portBE));
    serverBE->SetAttribute("ExpectedSessionId", UintegerValue(2001));
    serverBE->SetAttribute("RequireReserved", BooleanValue(false));
    dst->AddApplication(serverBE);
    serverBE->SetStartTime(Seconds(3.0));
    serverBE->SetStopTime(Seconds(13.0));

    // session1: 2 Mbps reserved, offered 4 Mbps
    Ptr<RsvpTaggedUdpClient> c1App = CreateObject<RsvpTaggedUdpClient>();
    c1App->SetRemote(InetSocketAddress(dstAddr, port1), port1);
    c1App->SetSessionId(session1);
    c1App->SetIsReserved(true);
    c1App->SetAttribute("DataRate", DataRateValue(DataRate("4Mbps")));
    c1App->SetAttribute("PacketSize", UintegerValue(1000));
    senders.Get(0)->AddApplication(c1App);
    c1App->SetStartTime(Seconds(3.5));
    c1App->SetStopTime(Seconds(13.0));

    // session2: 1 Mbps reserved, offered 3 Mbps
    Ptr<RsvpTaggedUdpClient> c2App = CreateObject<RsvpTaggedUdpClient>();
    c2App->SetRemote(InetSocketAddress(dstAddr, port2), port2);
    c2App->SetSessionId(session2);
    c2App->SetIsReserved(true);
    c2App->SetAttribute("DataRate", DataRateValue(DataRate("3Mbps")));
    c2App->SetAttribute("PacketSize", UintegerValue(1000));
    senders.Get(1)->AddApplication(c2App);
    c2App->SetStartTime(Seconds(3.5));
    c2App->SetStopTime(Seconds(13.0));

    // Best-effort flow (unreserved)
    Ptr<RsvpTaggedUdpClient> beApp = CreateObject<RsvpTaggedUdpClient>();
    beApp->SetRemote(InetSocketAddress(dstAddr, portBE), portBE);
    beApp->SetSessionId(2001);
    beApp->SetIsReserved(false);
    beApp->SetAttribute("DataRate", DataRateValue(DataRate("10Mbps")));
    beApp->SetAttribute("PacketSize", UintegerValue(1000));
    senders.Get(2)->AddApplication(beApp);
    beApp->SetStartTime(Seconds(3.5));
    beApp->SetStopTime(Seconds(13.0));

    Simulator::Stop(Seconds(14.0));
    Simulator::Run();

    // Print per-session throughput statistics
    const double duration = 13.0 - 3.5; // seconds of actual data transmission

    std::cout << "\n=== Client Offered Load Statistics ===" << std::endl;

    std::cout << "\nClient 1:" << std::endl;
    std::cout << "  Tx packets: " << c1App->GetOriginalTxPackets() << std::endl;
    std::cout << "  Estimated Tx bytes: " << c1App->GetOriginalTxPackets() * 1000 << std::endl;
    std::cout << "  Estimated offered load: "
              << (c1App->GetOriginalTxPackets() * 1000.0 * 8.0 / duration / 1e6)
              << " Mbps" << std::endl;

    std::cout << "\nClient 2:" << std::endl;
    std::cout << "  Tx packets: " << c2App->GetOriginalTxPackets() << std::endl;
    std::cout << "  Estimated Tx bytes: " << c2App->GetOriginalTxPackets() * 1000 << std::endl;
    std::cout << "  Estimated offered load: "
              << (c2App->GetOriginalTxPackets() * 1000.0 * 8.0 / duration / 1e6)
              << " Mbps" << std::endl;

    std::cout << "\nBest-effort client:" << std::endl;
    std::cout << "  Tx packets: " << beApp->GetOriginalTxPackets() << std::endl;
    std::cout << "  Estimated Tx bytes: " << beApp->GetOriginalTxPackets() * 1000 << std::endl;
    std::cout << "  Estimated offered load: "
              << (beApp->GetOriginalTxPackets() * 1000.0 * 8.0 / duration / 1e6)
              << " Mbps" << std::endl;

    std::cout << "\n=== Per-Session Throughput Statistics ===" << std::endl;

    std::cout << "\nSession 1 (reserved 2 Mbps, offered 4 Mbps):" << std::endl;
    std::cout << "  Rx packets: " << server1->GetRxPackets() << std::endl;
    std::cout << "  Rx bytes: " << server1->GetRxBytes() << std::endl;
    std::cout << "  Throughput: " << (server1->GetRxBytes() * 8.0 / duration / 1e6) << " Mbps" << std::endl;

    std::cout << "\nSession 2 (reserved 1 Mbps, offered 3 Mbps):" << std::endl;
    std::cout << "  Rx packets: " << server2->GetRxPackets() << std::endl;
    std::cout << "  Rx bytes: " << server2->GetRxBytes() << std::endl;
    std::cout << "  Throughput: " << (server2->GetRxBytes() * 8.0 / duration / 1e6) << " Mbps" << std::endl;

    std::cout << "\nBest-effort (no reservation, offered 10 Mbps):" << std::endl;
    std::cout << "  Rx packets: " << serverBE->GetRxPackets() << std::endl;
    std::cout << "  Rx bytes: " << serverBE->GetRxBytes() << std::endl;
    std::cout << "  Throughput: " << (serverBE->GetRxBytes() * 8.0 / duration / 1e6) << " Mbps" << std::endl;

    // Print QueueDisc statistics
    std::cout << "\n=== QueueDisc Statistics ===" << std::endl;

    if (rsvpQdisc)
    {
        std::vector<uint32_t> activeSessions = rsvpQdisc->GetActiveSessions();
        for (uint32_t sid : activeSessions)
        {
            uint64_t enqPkts, enqBytes, deqPkts, deqBytes, dropPkts, dropBytes;
            if (rsvpQdisc->GetSessionStats(sid, enqPkts, enqBytes, deqPkts, deqBytes, dropPkts, dropBytes))
            {
                std::cout << "\nSession " << sid << ":" << std::endl;
                std::cout << "  Enqueued: " << enqPkts << " packets, " << enqBytes << " bytes" << std::endl;
                std::cout << "  Dequeued: " << deqPkts << " packets, " << deqBytes << " bytes" << std::endl;
                std::cout << "  Dropped: " << dropPkts << " packets, " << dropBytes << " bytes" << std::endl;
            }
        }

        uint64_t beEnqPkts, beEnqBytes, beDeqPkts, beDeqBytes;
        if (rsvpQdisc->GetBestEffortStats(beEnqPkts, beEnqBytes, beDeqPkts, beDeqBytes))
        {
            std::cout << "\nBest-effort queue:" << std::endl;
            std::cout << "  Enqueued: " << beEnqPkts << " packets, " << beEnqBytes << " bytes" << std::endl;
            std::cout << "  Dequeued: " << beDeqPkts << " packets, " << beDeqBytes << " bytes" << std::endl;
            std::cout << "  Not dequeued: " << (beEnqPkts - beDeqPkts) << " packets, "
                      << (beEnqBytes - beDeqBytes) << " bytes" << std::endl;
        }
    }

    Simulator::Destroy();
    return 0;
}
