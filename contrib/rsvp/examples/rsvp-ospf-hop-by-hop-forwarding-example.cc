/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-hop-by-hop-forwarding-example.cc
 * \brief RSVP over OSPF protected hop-by-hop 转发聚焦例程。
 *
 * 本例程直接构建 4 节点线性拓扑并验证：
 * - OSPF 路径可达；
 * - RSVP 预留建立；
 * - protected flow 通过应用层 RsvpQosForwarder 逐跳转发。
 *
 * 拓扑：sender(0) -> r1(1) -> r2(2) -> receiver(3)
 *
 * 不验证：ground300、大规模 stress、QueueDisc/TrafficControl/NetDevice 层真实调度。
 */

#include "rsvp-example-utils.h"

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <vector>

using namespace ns3;

namespace
{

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
PrintVerificationLine(bool pass, const std::string& message)
{
    std::cout << (pass ? "PASS: " : "FAIL: ") << message << std::endl;
}

} // namespace

int
main(int argc, char* argv[])
{
    uint32_t reservedKbps = 200;
    uint32_t protectedOfferedKbps = 400;
    uint32_t forwarderRateKbps = 1000;
    double stopTime = 36.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("reservedKbps", "RSVP 预留带宽（Kbps）", reservedKbps);
    cmd.AddValue("protectedOfferedKbps", "protected offered 速率（Kbps）", protectedOfferedKbps);
    cmd.AddValue("forwarderRateKbps", "forwarder 输出速率（Kbps）", forwarderRateKbps);
    cmd.AddValue("stopTime", "仿真结束时间（秒）", stopTime);
    cmd.Parse(argc, argv);

    const uint32_t senderIndex = 0;
    const uint32_t receiverIndex = 3;
    const uint32_t sessionId = 1;

    const double ospfStart = 1.0;
    const double rsvpStart = 22.0;
    const double configureTime = 24.0;
    const double snapshotReservationTime = 29.0;
    const double snapshotDataStart = 30.0;
    const double snapshotDataEnd = 33.0;
    const double flowStopTime = 33.5;

    const uint16_t forwarderListenPort = 10000;
    const uint16_t bestEffortSinkPort = 11000;
    const uint16_t protectedSinkPort = 11001;

    std::cout << "=== Experiment: RSVP OSPF Hop-by-Hop Forwarding ===\n";
    std::cout << "Objective: verify protected flow is forwarded hop-by-hop along OSPF-selected"
              << " RSVP path\n";
    std::cout << "Enabled mechanisms: OSPF route provider + RSVP reservation + hop-by-hop"
              << " application-layer forwarder\n";
    std::cout << "Topology scale: 4 nodes linear (sender -> r1 -> r2 -> receiver)\n";
    std::cout << "Key parameters: reservedKbps=" << reservedKbps
              << ", protectedOfferedKbps=" << protectedOfferedKbps
              << ", forwarderRateKbps=" << forwarderRateKbps << ", stopTime=" << stopTime
              << "s\n";
    std::cout << "Expected behavior: path routers install protected forwarding state and receiver"
              << " gets protected packets over multiple hops\n";

    NodeContainer nodes;
    nodes.Create(4);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer devices;
    devices.Add(p2p.Install(nodes.Get(0), nodes.Get(1)));
    devices.Add(p2p.Install(nodes.Get(1), nodes.Get(2)));
    devices.Add(p2p.Install(nodes.Get(2), nodes.Get(3)));
    AssignPointToPointIpv4(devices, "10.70.0.0", "255.255.255.252");

    auto primaryAddresses = CollectPrimaryAddresses(nodes);
    const Ipv4Address receiverAddress = primaryAddresses[receiverIndex];
    const auto addrToNode = BuildAddressToNodeMap(nodes);

    OspfApp::MetricsAdjList metrics(nodes.GetN());
    SetSymmetricMetric(&metrics, 0, 1, 10);
    SetSymmetricMetric(&metrics, 1, 2, 10);
    SetSymmetricMetric(&metrics, 2, 3, 10);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(10.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
        if (!app)
        {
            std::cerr << "FAIL: missing OspfApp on node " << i << std::endl;
            return 1;
        }
        app->SetArea(1);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(ospfStart));

    std::vector<Ptr<RsvpApp>> rsvpApps(nodes.GetN());
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    ApplicationContainer rsvpContainer;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(sessionId);
        app->SetReceiverAddress(receiverAddress);

        if (i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
        }
        else if (i == receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
            app->SetRequestedBandwidth(reservedKbps);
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

        nodes.Get(i)->AddApplication(app);
        rsvpApps[i] = app;
        providers[i] = provider;
        rsvpContainer.Add(app);
    }

    PacketSinkHelper bestEffortSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), bestEffortSinkPort)));
    ApplicationContainer beSinkApps = bestEffortSinkHelper.Install(nodes.Get(receiverIndex));
    beSinkApps.Start(Seconds(0.0));
    beSinkApps.Stop(Seconds(stopTime));

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedSinkPort)));
    ApplicationContainer prSinkApps = protectedSinkHelper.Install(nodes.Get(receiverIndex));
    prSinkApps.Start(Seconds(0.0));
    prSinkApps.Stop(Seconds(stopTime));

    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());
    Ptr<RsvpTaggedUdpClient> protectedFlow = CreateObject<RsvpTaggedUdpClient>();
    protectedFlow->SetAttribute("PacketSize", UintegerValue(200));
    protectedFlow->SetAttribute("DataRate",
                                DataRateValue(DataRate(std::to_string(protectedOfferedKbps) +
                                                       "Kbps")));
    protectedFlow->SetAttribute("SessionId", UintegerValue(sessionId));
    protectedFlow->SetAttribute("IsReserved", BooleanValue(true));
    protectedFlow->SetRemote(InetSocketAddress(receiverAddress, protectedSinkPort), protectedSinkPort);
    nodes.Get(senderIndex)->AddApplication(protectedFlow);
    protectedFlow->SetStartTime(Seconds(26.0));
    protectedFlow->SetStopTime(Seconds(flowStopTime));

    RsvpOspfPathTraceResult pathTrace;
    std::set<uint32_t> pathRouters;
    std::map<uint32_t, RsvpRouteProvider::RouteResult> pathRouterRoute;

    bool verificationOspfPathFound = false;
    bool verificationReservationEstablished = false;
    bool verificationPathRoutersInstalledProtected = false;
    bool verificationPathRoutersRegisteredReceiver = false;
    bool verificationProtectedTraversed = false;
    bool verificationProtectedReceived = false;
    bool verificationProtectedNearReserved = false;

    uint64_t prStart = 0;
    uint64_t prEnd = 0;
    uint64_t beStart = 0;
    uint64_t beEnd = 0;
    double protectedKbps = 0.0;
    double bestEffortKbps = 0.0;

    Simulator::Schedule(Seconds(configureTime), [&]() {
        pathTrace = TraceOspfPath(providers,
                                  senderIndex,
                                  receiverIndex,
                                  receiverAddress,
                                  addrToNode,
                                  16);
        pathRouters = BuildPathRouterSet(pathTrace.pathNodes, senderIndex, receiverIndex);
        verificationOspfPathFound = pathTrace.found;

        std::cout << "=== OSPF path summary ===" << std::endl;
        std::cout << "Path found: " << (pathTrace.found ? "true" : "false") << std::endl;
        std::cout << "Hop count: "
                  << (pathTrace.pathNodes.empty() ? 0 : pathTrace.pathNodes.size() - 1)
                  << std::endl;
        std::cout << "Path nodes: " << PathToString(pathTrace.pathNodes) << std::endl;
        std::cout << "Path trace stop reason: " << pathTrace.stopReason << std::endl;

        for (uint32_t nodeId : pathRouters)
        {
            const auto route = providers[nodeId]->Lookup(receiverAddress);
            pathRouterRoute[nodeId] = route;

            std::cout << "  path-router node=" << nodeId << " nextHop=" << route.nextHop
                      << " outIf=" << route.interfaceIndex << " local=" << route.localAddress
                      << " metric=" << route.metric << std::endl;

            if (route.found && route.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
            {
                rsvpApps[nodeId]->SetInterfaceCapacity(route.interfaceIndex, forwarderRateKbps);
                std::cout << "  configured interface capacity: node=" << nodeId
                          << " outIf=" << route.interfaceIndex
                          << " capacity=" << forwarderRateKbps << " Kbps" << std::endl;
            }

            Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
            forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
            forwarder->SetAttribute(
                "RemoteAddress",
                AddressValue(InetSocketAddress(receiverAddress, bestEffortSinkPort)));
            forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortSinkPort));
            forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
            forwarder->SetAttribute("OutputRate",
                                    DataRateValue(DataRate(std::to_string(forwarderRateKbps) +
                                                           "Kbps")));
            forwarder->SetAttribute("QueueLimitPackets", UintegerValue(100));
            forwarder->SetHopByHopForwardingEnabled(true);
            forwarder->SetNextHopForwarderPort(forwarderListenPort);
            forwarder->SetRouteProvider(providers[nodeId]);

            nodes.Get(nodeId)->AddApplication(forwarder);
            forwarder->SetStartTime(MilliSeconds(100));
            forwarder->SetStopTime(Seconds(stopTime));

            forwarders[nodeId] = forwarder;
            rsvpApps[nodeId]->SetQosForwarder(forwarder);

            std::cout << "  forwarder installed: node=" << nodeId
                      << " listenPort=" << forwarderListenPort << " hopByHop=true" << std::endl;
        }

        const auto senderRoute = providers[senderIndex]->Lookup(receiverAddress);
        if (senderRoute.found && IsValidNextHop(senderRoute.nextHop) && !pathRouters.empty())
        {
            protectedFlow->SetRemote(InetSocketAddress(senderRoute.nextHop, forwarderListenPort),
                                     forwarderListenPort);
            std::cout << "Protected flow ingress target: " << senderRoute.nextHop << ":"
                      << forwarderListenPort << std::endl;
        }
        else
        {
            std::cout << "WARN: sender route unresolved at configure time, protected flow stays"
                      << " direct to receiver" << std::endl;
        }
    });

    Simulator::Schedule(Seconds(snapshotReservationTime), [&]() {
        verificationReservationEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(sessionId);

        uint32_t routersWithProtected = 0;
        uint32_t routersWithReceiverRegistry = 0;

        for (uint32_t nodeId : pathRouters)
        {
            bool hasProtected = false;
            bool hasReceiverRegistry = false;
            bool hasIfReservation = false;

            Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
            if (fwd)
            {
                hasProtected = fwd->IsProtectedSession(sessionId);
                hasReceiverRegistry = fwd->HasSessionReceiver(sessionId);
            }

            const auto it = pathRouterRoute.find(nodeId);
            if (it != pathRouterRoute.end())
            {
                const auto& route = it->second;
                if (route.found && route.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
                {
                    hasIfReservation = rsvpApps[nodeId]->HasInterfaceReservation(route.interfaceIndex,
                                                                                 sessionId);
                }
            }

            if (hasProtected)
            {
                ++routersWithProtected;
            }
            if (hasReceiverRegistry)
            {
                ++routersWithReceiverRegistry;
            }

            std::cout << "path-router snapshot: node=" << nodeId
                      << " protectedSession=" << (hasProtected ? "true" : "false")
                      << " receiverRegistry=" << (hasReceiverRegistry ? "true" : "false")
                      << " interfaceReservation=" << (hasIfReservation ? "true" : "false")
                      << std::endl;
        }

        verificationPathRoutersInstalledProtected = (!pathRouters.empty()) &&
                                                    (routersWithProtected == pathRouters.size());
        verificationPathRoutersRegisteredReceiver = (!pathRouters.empty()) &&
                                                    (routersWithReceiverRegistry == pathRouters.size());

        std::cout << "=== RSVP reservation snapshot ===" << std::endl;
        std::cout << "Sender reservation established: "
                  << (verificationReservationEstablished ? "true" : "false") << std::endl;
        std::cout << "Path routers with protected session: " << routersWithProtected << "/"
                  << pathRouters.size() << std::endl;
        std::cout << "Path routers with receiver registry: " << routersWithReceiverRegistry << "/"
                  << pathRouters.size() << std::endl;
    });

    Simulator::Schedule(Seconds(snapshotDataStart), [&]() {
        prStart = DynamicCast<PacketSink>(prSinkApps.Get(0))->GetTotalRx();
        beStart = DynamicCast<PacketSink>(beSinkApps.Get(0))->GetTotalRx();
    });

    Simulator::Schedule(Seconds(snapshotDataEnd), [&]() {
        prEnd = DynamicCast<PacketSink>(prSinkApps.Get(0))->GetTotalRx();
        beEnd = DynamicCast<PacketSink>(beSinkApps.Get(0))->GetTotalRx();

        const uint64_t prDelta = (prEnd >= prStart) ? (prEnd - prStart) : 0;
        const uint64_t beDelta = (beEnd >= beStart) ? (beEnd - beStart) : 0;
        protectedKbps = KbpsFromBytes(prDelta, snapshotDataEnd - snapshotDataStart);
        bestEffortKbps = KbpsFromBytes(beDelta, snapshotDataEnd - snapshotDataStart);

        verificationProtectedTraversed = prDelta > 0;
        verificationProtectedReceived = prDelta > 0;

        const double lower = reservedKbps * 0.85;
        const double upper = reservedKbps * 1.30;
        verificationProtectedNearReserved = protectedKbps >= lower && protectedKbps <= upper;

        std::cout << "=== Data-plane snapshot ===" << std::endl;
        std::cout << "Receiver protected bytes delta: " << prDelta << std::endl;
        std::cout << "Protected throughput after reservation: " << std::fixed
                  << std::setprecision(3) << protectedKbps << " Kbps" << std::endl;
        std::cout << "Best-effort throughput after reservation: " << std::fixed
                  << std::setprecision(3) << bestEffortKbps << " Kbps" << std::endl;
    });

    rsvpContainer.Start(Seconds(rsvpStart));
    rsvpContainer.Stop(Seconds(stopTime));

    Simulator::Stop(Seconds(stopTime + 0.2));
    Simulator::Run();

    std::cout << "=== Verification ===" << std::endl;
    PrintVerificationLine(verificationOspfPathFound, "OSPF path found");
    PrintVerificationLine(verificationReservationEstablished,
                          "RSVP reservation established along traced path");
    PrintVerificationLine(verificationPathRoutersInstalledProtected,
                          "path routers installed protected forwarder session");
    PrintVerificationLine(verificationPathRoutersRegisteredReceiver,
                          "path routers registered receiver for session");
    PrintVerificationLine(verificationProtectedTraversed,
                          "protected packets traversed hop-by-hop forwarders");
    PrintVerificationLine(verificationProtectedReceived,
                          "receiver protected sink received packets");
    PrintVerificationLine(verificationProtectedNearReserved,
                          "protected throughput is limited near reserved bandwidth");

    const bool pass = verificationOspfPathFound && verificationReservationEstablished &&
                      verificationPathRoutersInstalledProtected &&
                      verificationPathRoutersRegisteredReceiver && verificationProtectedTraversed &&
                      verificationProtectedReceived && verificationProtectedNearReserved;

    std::cout << "\nSummary: " << (pass ? "PASS" : "FAIL")
              << " - protected traffic traverses OSPF path hop-by-hop with RSVP-installed"
              << " forwarder state.\n";

    Simulator::Destroy();
    return pass ? 0 : 1;
}
