/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/ipv4-address.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <iostream>
#include <map>
#include <vector>

using namespace ns3;

namespace
{

Ptr<OspfApp>
FindOspf(Ptr<Node> node)
{
    if (!node)
    {
        return nullptr;
    }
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

Ipv4Address
GetPrimaryAddress(Ptr<Node> node)
{
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return Ipv4Address::GetAny();
    }

    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
        {
            const Ipv4Address addr = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
            if (addr != Ipv4Address::GetAny() && addr != Ipv4Address::GetLoopback())
            {
                return addr;
            }
        }
    }
    return Ipv4Address::GetAny();
}

void
PrintPathIds(const std::vector<uint32_t>& pathIds)
{
    if (pathIds.empty())
    {
        std::cout << "<empty>";
        return;
    }

    for (size_t i = 0; i < pathIds.size(); ++i)
    {
        if (i > 0)
        {
            std::cout << ",";
        }
        std::cout << pathIds[i];
    }
}

} // namespace

int
main(int argc, char* argv[])
{
    const uint32_t senderIndex = 0;
    const uint32_t r1Index = 1;
    const uint32_t r2Index = 2;
    const uint32_t r3Index = 3;
    const uint32_t aggIndex = 4;
    const uint32_t receiverIndex = 5;

    const uint32_t baseSessionId = 1;
    uint32_t mrGroupId = 1;
    uint32_t requestedPathCount = 3;
    uint32_t minActivePaths = 3;
    bool strictPathCount = true;
    bool enableMrRsvp = true;

    const uint16_t forwarderPort = 9000;
    const uint16_t receiverPort = 9001;

    const double rsvpStart = 1.0;
    const double snapshotControlPlane = 3.0;
    const double snapshotMrInstall = 3.5;
    const double clientStart = 4.0;
    const double clientStop = 9.0;
    const double simStop = 10.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("enableMrRsvp", "Enable MR auto-install after base Resv", enableMrRsvp);
    cmd.AddValue("requestedPathCount", "Requested MR path count", requestedPathCount);
    cmd.AddValue("strictPathCount", "Require full requested path count", strictPathCount);
    cmd.AddValue("minActivePaths", "Minimum installed paths in degraded mode", minActivePaths);
    cmd.Parse(argc, argv);

    if (requestedPathCount < 1 || requestedPathCount > 3)
    {
        std::cerr << "requestedPathCount must be in [1,3]" << std::endl;
        return 1;
    }

    NodeContainer nodes;
    nodes.Create(6);

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer d01 = p2p.Install(nodes.Get(senderIndex), nodes.Get(r1Index));
    NetDeviceContainer d14 = p2p.Install(nodes.Get(r1Index), nodes.Get(aggIndex));
    NetDeviceContainer d02 = p2p.Install(nodes.Get(senderIndex), nodes.Get(r2Index));
    NetDeviceContainer d24 = p2p.Install(nodes.Get(r2Index), nodes.Get(aggIndex));
    NetDeviceContainer d03 = p2p.Install(nodes.Get(senderIndex), nodes.Get(r3Index));
    NetDeviceContainer d34 = p2p.Install(nodes.Get(r3Index), nodes.Get(aggIndex));
    NetDeviceContainer d45 = p2p.Install(nodes.Get(aggIndex), nodes.Get(receiverIndex));

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.190.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.190.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if14 = ipv4.Assign(d14);
    ipv4.SetBase("10.190.3.0", "255.255.255.0");
    Ipv4InterfaceContainer if02 = ipv4.Assign(d02);
    ipv4.SetBase("10.190.4.0", "255.255.255.0");
    Ipv4InterfaceContainer if24 = ipv4.Assign(d24);
    ipv4.SetBase("10.190.5.0", "255.255.255.0");
    Ipv4InterfaceContainer if03 = ipv4.Assign(d03);
    ipv4.SetBase("10.190.6.0", "255.255.255.0");
    Ipv4InterfaceContainer if34 = ipv4.Assign(d34);
    ipv4.SetBase("10.190.7.0", "255.255.255.0");
    Ipv4InterfaceContainer if45 = ipv4.Assign(d45);

    const Ipv4Address receiverAddress = if45.GetAddress(1);

    Ipv4StaticRoutingHelper staticRoutingHelper;
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Ipv4> nodeIpv4 = nodes.Get(i)->GetObject<Ipv4>();
        Ptr<Ipv4StaticRouting> staticRouting = staticRoutingHelper.GetStaticRouting(nodeIpv4);

        if (i == senderIndex)
        {
            staticRouting->AddHostRouteTo(if01.GetAddress(1), d01.Get(0)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if02.GetAddress(1), d02.Get(0)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if03.GetAddress(1), d03.Get(0)->GetIfIndex(), 1);

            staticRouting->AddHostRouteTo(receiverAddress,
                                          if01.GetAddress(1),
                                          d01.Get(0)->GetIfIndex(),
                                          10);
            staticRouting->AddHostRouteTo(receiverAddress,
                                          if02.GetAddress(1),
                                          d02.Get(0)->GetIfIndex(),
                                          20);
            staticRouting->AddHostRouteTo(receiverAddress,
                                          if03.GetAddress(1),
                                          d03.Get(0)->GetIfIndex(),
                                          30);
        }
        else if (i == r1Index)
        {
            staticRouting->AddHostRouteTo(if01.GetAddress(0), d01.Get(1)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if14.GetAddress(1), d14.Get(0)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(receiverAddress,
                                          if14.GetAddress(1),
                                          d14.Get(0)->GetIfIndex(),
                                          10);
        }
        else if (i == r2Index)
        {
            staticRouting->AddHostRouteTo(if02.GetAddress(0), d02.Get(1)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if24.GetAddress(1), d24.Get(0)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(receiverAddress,
                                          if24.GetAddress(1),
                                          d24.Get(0)->GetIfIndex(),
                                          10);
        }
        else if (i == r3Index)
        {
            staticRouting->AddHostRouteTo(if03.GetAddress(0), d03.Get(1)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if34.GetAddress(1), d34.Get(0)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(receiverAddress,
                                          if34.GetAddress(1),
                                          d34.Get(0)->GetIfIndex(),
                                          10);
        }
        else if (i == aggIndex)
        {
            staticRouting->AddHostRouteTo(if14.GetAddress(0), d14.Get(1)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if24.GetAddress(0), d24.Get(1)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if34.GetAddress(0), d34.Get(1)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(if45.GetAddress(1), d45.Get(0)->GetIfIndex(), 1);
            staticRouting->AddHostRouteTo(receiverAddress, d45.Get(0)->GetIfIndex(), 10);
        }
        else if (i == receiverIndex)
        {
            staticRouting->AddHostRouteTo(if45.GetAddress(0), d45.Get(1)->GetIfIndex(), 1);
        }

        Ptr<OspfApp> ospf = CreateObject<OspfApp>();
        ospf->SetRouting(staticRouting);
        nodes.Get(i)->AddApplication(ospf);
        // Keep OSPF app available for provider lookups; no runtime OSPF exchange is needed in this
        // control-plane installer integration example.
        ospf->SetStartTime(Seconds(simStop + 100.0));
        ospf->SetStopTime(Seconds(simStop + 101.0));
    }

    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    std::vector<Ptr<RsvpApp>> rsvpApps(nodes.GetN());
    std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspf(nodes.Get(i)));
        providers[i] = provider;

        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(baseSessionId);
        app->SetReceiverAddress(receiverAddress);
        app->SetEnableMrRsvp(enableMrRsvp);
        app->SetMrGroupId(mrGroupId);
        app->SetMrTargetPathCount(requestedPathCount);
        app->SetMrMinActivePaths(minActivePaths);
        app->SetMrStrictPathCount(strictPathCount);
        app->SetRouteProvider(provider);

        if (i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
            app->SetDownstreamAddress(if01.GetAddress(1));
        }
        else if (i == receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
            app->SetRequestedBandwidth(200);
        }
        else
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(10000);
            if (i == r1Index)
            {
                app->SetDownstreamAddress(if14.GetAddress(1));
            }
            else if (i == r2Index)
            {
                app->SetDownstreamAddress(if24.GetAddress(1));
            }
            else if (i == r3Index)
            {
                app->SetDownstreamAddress(if34.GetAddress(1));
            }
            else if (i == aggIndex)
            {
                app->SetDownstreamAddress(if45.GetAddress(1));
            }
        }

        nodes.Get(i)->AddApplication(app);
        app->SetStartTime(Seconds(rsvpStart));
        app->SetStopTime(Seconds(simStop));
        rsvpApps[i] = app;
    }

    for (uint32_t i : {senderIndex, r1Index, r2Index, r3Index, aggIndex})
    {
        Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
        forwarder->SetAttribute("ListenPort", UintegerValue(forwarderPort));
        forwarder->SetAttribute("RemoteAddress",
                                AddressValue(InetSocketAddress(receiverAddress, receiverPort)));
        forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(11000));
        forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(receiverPort));
        forwarder->SetAttribute("OutputRate", DataRateValue(DataRate("5Mbps")));
        forwarder->SetAttribute("QueueLimitPackets", UintegerValue(500));
        forwarder->SetHopByHopForwardingEnabled(true);
        forwarder->SetNextHopForwarderPort(forwarderPort);
        forwarder->SetRouteProvider(providers[i]);

        nodes.Get(i)->AddApplication(forwarder);
        forwarder->SetStartTime(Seconds(0.5));
        forwarder->SetStopTime(Seconds(simStop));

        forwarders[i] = forwarder;
        rsvpApps[i]->SetQosForwarder(forwarder);
    }

    Ptr<RsvpMrUdpReceiver> mrReceiver = CreateObject<RsvpMrUdpReceiver>();
    mrReceiver->SetAttribute("ListenPort", UintegerValue(receiverPort));
    mrReceiver->SetAttribute("WindowSize", UintegerValue(10000));
    nodes.Get(receiverIndex)->AddApplication(mrReceiver);
    mrReceiver->SetStartTime(Seconds(0.0));
    mrReceiver->SetStopTime(Seconds(simStop));

    Ptr<RsvpTaggedUdpClient> client = CreateObject<RsvpTaggedUdpClient>();
    client->SetAttribute("RemoteAddress",
                         AddressValue(InetSocketAddress(GetPrimaryAddress(nodes.Get(senderIndex)),
                                                        forwarderPort)));
    client->SetAttribute("RemotePort", UintegerValue(forwarderPort));
    client->SetAttribute("PacketSize", UintegerValue(200));
    client->SetAttribute("DataRate", DataRateValue(DataRate("200Kbps")));
    client->SetAttribute("SessionId", UintegerValue(baseSessionId));
    client->SetAttribute("IsReserved", BooleanValue(true));
    client->SetAttribute("EnableMrRsvp", BooleanValue(enableMrRsvp));
    client->SetAttribute("MrGroupId", UintegerValue(mrGroupId));
    client->SetRsvpApp(rsvpApps[senderIndex]);
    nodes.Get(senderIndex)->AddApplication(client);
    client->SetStartTime(Seconds(clientStart));
    client->SetStopTime(Seconds(clientStop));

    bool senderSentPath = false;
    bool receiverReceivedPath = false;
    bool receiverSentResv = false;
    bool senderReceivedResv = false;
    bool baseEstablished = false;

    bool buildMrPathsObserved = false;
    bool autoInstallObserved = false;
    std::vector<uint32_t> establishedPathIds;

    Simulator::Schedule(Seconds(snapshotControlPlane), [&]() {
        senderSentPath = rsvpApps[r1Index]->HasPathState(baseSessionId) ||
                         rsvpApps[r2Index]->HasPathState(baseSessionId) ||
                         rsvpApps[r3Index]->HasPathState(baseSessionId) ||
                         rsvpApps[aggIndex]->HasPathState(baseSessionId) ||
                         rsvpApps[receiverIndex]->HasPathState(baseSessionId);

        receiverReceivedPath = rsvpApps[receiverIndex]->HasPathState(baseSessionId);
        senderReceivedResv = rsvpApps[senderIndex]->HasResvState(baseSessionId);
        baseEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(baseSessionId);

        receiverSentResv = senderReceivedResv ||
                           rsvpApps[r1Index]->HasResvState(baseSessionId) ||
                           rsvpApps[r2Index]->HasResvState(baseSessionId) ||
                           rsvpApps[r3Index]->HasResvState(baseSessionId) ||
                           rsvpApps[aggIndex]->HasResvState(baseSessionId);
    });

    Simulator::Schedule(Seconds(snapshotMrInstall), [&]() {
        establishedPathIds =
            rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
        buildMrPathsObserved = providers[senderIndex]->HasMrPath(senderIndex, receiverIndex, 1);
        autoInstallObserved = !establishedPathIds.empty();
    });

    Simulator::Stop(Seconds(simStop + 0.2));
    Simulator::Run();

    if (establishedPathIds.empty())
    {
        establishedPathIds =
            rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
        autoInstallObserved = !establishedPathIds.empty();
    }

    const uint32_t installedPathCount = static_cast<uint32_t>(establishedPathIds.size());
    const uint64_t originalTx = client->GetOriginalTxPackets();
    const uint64_t replicaTx = client->GetReplicaTxPackets();
    const uint64_t uniqueRx = mrReceiver->GetUniqueRx();
    const uint64_t duplicateRx = mrReceiver->GetDuplicateRx();

    bool senderForwarderMappingsOk = true;
    for (uint32_t pathId : establishedPathIds)
    {
        Ipv4Address nextHop = Ipv4Address::GetAny();
        if (!forwarders[senderIndex] ||
            !forwarders[senderIndex]->LookupMrPathNextHop(mrGroupId, pathId, nextHop))
        {
            senderForwarderMappingsOk = false;
            break;
        }
    }

    std::cout << "=== RSVP OSPF MR 自动安装控制面示例 ===" << std::endl;
    std::cout << "sender sent Path: " << (senderSentPath ? "true" : "false") << std::endl;
    std::cout << "receiver received Path: " << (receiverReceivedPath ? "true" : "false")
              << std::endl;
    std::cout << "receiver sent Resv: " << (receiverSentResv ? "true" : "false")
              << std::endl;
    std::cout << "sender received Resv: " << (senderReceivedResv ? "true" : "false")
              << std::endl;
    std::cout << "sender HasEstablishedReservation(" << baseSessionId
              << "): " << (baseEstablished ? "true" : "false") << std::endl;

    std::cout << "BuildMrPaths observed: " << (buildMrPathsObserved ? "true" : "false")
              << std::endl;
    std::cout << "MR auto-install observed: " << (autoInstallObserved ? "true" : "false")
              << std::endl;
    std::cout << "installedPathCount: " << installedPathCount << std::endl;
    std::cout << "installedPathIds: ";
    PrintPathIds(establishedPathIds);
    std::cout << std::endl;

    std::cout << "original tx: " << originalTx << std::endl;
    std::cout << "replica tx: " << replicaTx << std::endl;
    std::cout << "unique rx: " << uniqueRx << std::endl;
    std::cout << "duplicate rx: " << duplicateRx << std::endl;

    const bool cond1 = senderReceivedResv;
    const bool cond2 = baseEstablished;
    const bool cond3 = (!enableMrRsvp) || (buildMrPathsObserved && autoInstallObserved);
    const bool cond4 = (!enableMrRsvp) || !establishedPathIds.empty();
    const bool cond5 = (!enableMrRsvp) || (installedPathCount >= minActivePaths);
    const bool cond6 =
        (!enableMrRsvp) || ((originalTx > 0) && (replicaTx == originalTx * installedPathCount));
    const bool cond7 = (!enableMrRsvp) || ((installedPathCount == 0) ? true : (uniqueRx > 0));
    const bool cond8 = (installedPathCount > 1) ? (duplicateRx > 0) : true;
    const bool cond9 = senderForwarderMappingsOk;

    std::cout << "PASS cond1 sender received Resv: " << (cond1 ? "true" : "false") << std::endl;
    std::cout << "PASS cond2 base reservation established: " << (cond2 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond3 MR install auto-triggered: " << (cond3 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond4 established pathIds non-empty: " << (cond4 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond5 installedPathCount >= minActivePaths: "
              << (cond5 ? "true" : "false") << std::endl;
    std::cout << "PASS cond6 replica factor uses established pathIds: "
              << (cond6 ? "true" : "false") << std::endl;
    std::cout << "PASS cond7 receiver received replicated traffic: "
              << (cond7 ? "true" : "false") << std::endl;
    std::cout << "PASS cond8 duplicate suppression when multipath: "
              << (cond8 ? "true" : "false") << std::endl;
    std::cout << "PASS cond9 sender forwarder has installed mappings: "
              << (cond9 ? "true" : "false") << std::endl;

    const bool pass = cond1 && cond2 && cond3 && cond4 && cond5 && cond6 && cond7 && cond8 && cond9;
    std::cout << (pass ? "PASS" : "FAIL") << std::endl;

    Simulator::Destroy();
    return pass ? 0 : 1;
}
