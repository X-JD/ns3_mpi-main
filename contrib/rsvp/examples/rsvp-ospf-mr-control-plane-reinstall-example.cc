/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <iostream>
#include <vector>

using namespace ns3;

namespace
{

Ptr<OspfApp>
FindOspf(Ptr<Node> node)
{
    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        Ptr<OspfApp> ospf = DynamicCast<OspfApp>(node->GetApplication(i));
        if (ospf)
        {
            return ospf;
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

    for (uint32_t i = 0; i < ipv4->GetNInterfaces(); ++i)
    {
        for (uint32_t j = 0; j < ipv4->GetNAddresses(i); ++j)
        {
            Ipv4Address addr = ipv4->GetAddress(i, j).GetLocal();
            if (addr != Ipv4Address::GetLoopback() && addr != Ipv4Address::GetAny())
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

    const uint16_t forwarderPort = 9000;
    const uint16_t receiverPort = 9001;

    const double rsvpStart = 1.0;
    const double snapshotFirstInstall = 3.5;
    const double reinstallTime = 4.0;
    const double snapshotReinstall = 5.0;
    const double clientStart = 6.0;
    const double clientStop = 8.5;
    const double simStop = 9.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("mrGroupId", "MR group id", mrGroupId);
    cmd.Parse(argc, argv);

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
    ipv4.SetBase("10.192.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.192.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if14 = ipv4.Assign(d14);
    ipv4.SetBase("10.192.3.0", "255.255.255.0");
    Ipv4InterfaceContainer if02 = ipv4.Assign(d02);
    ipv4.SetBase("10.192.4.0", "255.255.255.0");
    Ipv4InterfaceContainer if24 = ipv4.Assign(d24);
    ipv4.SetBase("10.192.5.0", "255.255.255.0");
    Ipv4InterfaceContainer if03 = ipv4.Assign(d03);
    ipv4.SetBase("10.192.6.0", "255.255.255.0");
    Ipv4InterfaceContainer if34 = ipv4.Assign(d34);
    ipv4.SetBase("10.192.7.0", "255.255.255.0");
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
        app->SetEnableMrRsvp(true);
        app->SetMrGroupId(mrGroupId);
        app->SetMrTargetPathCount(3);
        app->SetMrMinActivePaths(3);
        app->SetMrStrictPathCount(true);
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
            app->SetUpstreamAddress(if45.GetAddress(0));
        }
        else
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(10000);
            if (i == r1Index)
            {
                app->SetDownstreamAddress(if14.GetAddress(1));
                app->SetUpstreamAddress(if01.GetAddress(0));
            }
            else if (i == r2Index)
            {
                app->SetDownstreamAddress(if24.GetAddress(1));
                app->SetUpstreamAddress(if02.GetAddress(0));
            }
            else if (i == r3Index)
            {
                app->SetDownstreamAddress(if34.GetAddress(1));
                app->SetUpstreamAddress(if03.GetAddress(0));
            }
            else if (i == aggIndex)
            {
                app->SetDownstreamAddress(if45.GetAddress(1));
                app->SetUpstreamAddress(if14.GetAddress(0));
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
    client->SetAttribute("EnableMrRsvp", BooleanValue(true));
    client->SetAttribute("MrGroupId", UintegerValue(mrGroupId));
    client->SetRsvpApp(rsvpApps[senderIndex]);
    nodes.Get(senderIndex)->AddApplication(client);
    client->SetStartTime(Seconds(clientStart));
    client->SetStopTime(Seconds(clientStop));

    std::vector<uint32_t> firstPathIds;
    std::vector<uint32_t> secondPathIds;
    bool reinstallCallOk = false;
    bool path3WasInstalledBeforeReinstall = false;

    Simulator::Schedule(Seconds(snapshotFirstInstall), [&]() {
        firstPathIds = rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
        Ipv4Address nextHop = Ipv4Address::GetAny();
        path3WasInstalledBeforeReinstall =
            forwarders[senderIndex] && forwarders[senderIndex]->LookupMrPathNextHop(mrGroupId, 3, nextHop);
    });

    Simulator::Schedule(Seconds(reinstallTime), [&]() {
        rsvpApps[senderIndex]->SetMrTargetPathCount(2);
        rsvpApps[senderIndex]->SetMrMinActivePaths(2);
        rsvpApps[senderIndex]->SetMrStrictPathCount(true);
        reinstallCallOk = rsvpApps[senderIndex]->ReinstallMrPathsForSession(baseSessionId, mrGroupId);
    });

    bool path3MappingCleared = true;
    bool child103ProtectedCleared = true;
    bool child103ReceiverCleared = true;

    Simulator::Schedule(Seconds(snapshotReinstall), [&]() {
        secondPathIds = rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);

        for (uint32_t i : {senderIndex, r1Index, r2Index, r3Index, aggIndex})
        {
            Ptr<RsvpQosForwarder> forwarder = forwarders[i];
            if (!forwarder)
            {
                continue;
            }
            Ipv4Address nextHop = Ipv4Address::GetAny();
            if (forwarder->LookupMrPathNextHop(mrGroupId, 3, nextHop))
            {
                path3MappingCleared = false;
            }
            if (forwarder->IsProtectedSession(baseSessionId * 100u + 3u))
            {
                child103ProtectedCleared = false;
            }
            if (forwarder->HasSessionReceiver(baseSessionId * 100u + 3u))
            {
                child103ReceiverCleared = false;
            }
        }
    });

    Simulator::Stop(Seconds(simStop));
    Simulator::Run();

    const bool baseEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(baseSessionId);
    const uint32_t secondInstalledCount = static_cast<uint32_t>(secondPathIds.size());
    const uint64_t originalTx = client->GetOriginalTxPackets();
    const uint64_t replicaTx = client->GetReplicaTxPackets();
    const uint64_t uniqueRx = mrReceiver->GetUniqueRx();

    std::cout << "=== RSVP OSPF MR 显式重装控制面示例 ===" << std::endl;
    std::cout << "first installedPathIds: ";
    PrintPathIds(firstPathIds);
    std::cout << std::endl;
    std::cout << "reinstall call success: " << (reinstallCallOk ? "true" : "false") << std::endl;
    std::cout << "second installedPathIds: ";
    PrintPathIds(secondPathIds);
    std::cout << std::endl;
    std::cout << "pathId=3 installed before reinstall: "
              << (path3WasInstalledBeforeReinstall ? "true" : "false") << std::endl;
    std::cout << "pathId=3 mapping cleared after reinstall: "
              << (path3MappingCleared ? "true" : "false") << std::endl;
    std::cout << "childSessionId=103 protected cleared: "
              << (child103ProtectedCleared ? "true" : "false") << std::endl;
    std::cout << "childSessionId=103 receiver cleared: "
              << (child103ReceiverCleared ? "true" : "false") << std::endl;
    std::cout << "base reservation still established: " << (baseEstablished ? "true" : "false")
              << std::endl;
    std::cout << "original tx: " << originalTx << std::endl;
    std::cout << "replica tx: " << replicaTx << std::endl;
    std::cout << "unique rx: " << uniqueRx << std::endl;

    const bool cond1 = !firstPathIds.empty();
    const bool cond2 = reinstallCallOk;
    const bool cond3 = secondInstalledCount >= 1;
    const bool cond4 = path3WasInstalledBeforeReinstall;
    const bool cond5 = path3MappingCleared;
    const bool cond6 = child103ProtectedCleared;
    const bool cond7 = child103ReceiverCleared;
    const bool cond8 = baseEstablished;
    const bool cond9 = (originalTx > 0) && (replicaTx == originalTx * secondInstalledCount);
    const bool cond10 = (secondInstalledCount == 0) ? true : (uniqueRx > 0);

    std::cout << "PASS cond1 first installedPathIds non-empty: " << (cond1 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond2 reinstall API returned success: " << (cond2 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond3 second installedPathIds non-empty: " << (cond3 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond4 old pathId=3 existed before reinstall: "
              << (cond4 ? "true" : "false") << std::endl;
    std::cout << "PASS cond5 old pathId=3 mapping cleared: " << (cond5 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond6 old child protected session cleared: "
              << (cond6 ? "true" : "false") << std::endl;
    std::cout << "PASS cond7 old child receiver cleared: " << (cond7 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond8 base reservation preserved: " << (cond8 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond9 client replicated by new installedPathIds: "
              << (cond9 ? "true" : "false") << std::endl;
    std::cout << "PASS cond10 receiver got post-reinstall traffic: "
              << (cond10 ? "true" : "false") << std::endl;

    const bool pass =
        cond1 && cond2 && cond3 && cond4 && cond5 && cond6 && cond7 && cond8 && cond9 && cond10;
    std::cout << (pass ? "PASS" : "FAIL") << std::endl;

    Simulator::Destroy();
    return pass ? 0 : 1;
}
