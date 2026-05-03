/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-forwarder.h"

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

    const uint16_t forwarderPort = 9000;
    const uint16_t receiverPort = 9001;

    const double rsvpStart = 1.0;
    const double snapshotInstall = 3.5;
    const double disableRefreshTime = 4.8;
    const double tearTime = 5.0;
    const double snapshotCleanup = 7.0;
    const double simStop = 9.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("mrGroupId", "MR group id", mrGroupId);
    cmd.AddValue("requestedPathCount", "Requested MR path count", requestedPathCount);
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
    ipv4.SetBase("10.191.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(d01);
    ipv4.SetBase("10.191.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if14 = ipv4.Assign(d14);
    ipv4.SetBase("10.191.3.0", "255.255.255.0");
    Ipv4InterfaceContainer if02 = ipv4.Assign(d02);
    ipv4.SetBase("10.191.4.0", "255.255.255.0");
    Ipv4InterfaceContainer if24 = ipv4.Assign(d24);
    ipv4.SetBase("10.191.5.0", "255.255.255.0");
    Ipv4InterfaceContainer if03 = ipv4.Assign(d03);
    ipv4.SetBase("10.191.6.0", "255.255.255.0");
    Ipv4InterfaceContainer if34 = ipv4.Assign(d34);
    ipv4.SetBase("10.191.7.0", "255.255.255.0");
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
        app->SetMrTargetPathCount(requestedPathCount);
        app->SetMrMinActivePaths(requestedPathCount);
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

    bool baseEstablishedBeforeTear = false;
    std::vector<uint32_t> installedPathIdsBeforeTear;

    bool senderResvStateCleared = false;
    bool baseEstablishedAfterTear = true;
    std::vector<uint32_t> installedPathIdsAfterTear;
    bool hasMrPathResidual = false;
    bool hasProtectedSessionResidual = false;
    bool hasSessionReceiverResidual = false;

    Simulator::Schedule(Seconds(snapshotInstall), [&]() {
        baseEstablishedBeforeTear = rsvpApps[senderIndex]->HasEstablishedReservation(baseSessionId);
        installedPathIdsBeforeTear =
            rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
    });

    Simulator::Schedule(Seconds(disableRefreshTime), [&]() {
        rsvpApps[senderIndex]->SetPathRefreshEnabled(false);
    });

    Simulator::Schedule(Seconds(tearTime), [&]() {
        rsvpApps[receiverIndex]->TriggerResvTear(baseSessionId);
    });

    Simulator::Schedule(Seconds(snapshotCleanup), [&]() {
        senderResvStateCleared = !rsvpApps[senderIndex]->HasResvState(baseSessionId);
        baseEstablishedAfterTear = rsvpApps[senderIndex]->HasEstablishedReservation(baseSessionId);
        installedPathIdsAfterTear =
            rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);

        for (uint32_t i : {senderIndex, r1Index, r2Index, r3Index, aggIndex})
        {
            Ptr<RsvpQosForwarder> forwarder = forwarders[i];
            if (!forwarder)
            {
                continue;
            }
            for (uint32_t pathId : installedPathIdsBeforeTear)
            {
                Ipv4Address nextHop = Ipv4Address::GetAny();
                if (forwarder->LookupMrPathNextHop(mrGroupId, pathId, nextHop))
                {
                    hasMrPathResidual = true;
                }
                const uint32_t childSessionId = baseSessionId * 100u + pathId;
                if (forwarder->IsProtectedSession(childSessionId))
                {
                    hasProtectedSessionResidual = true;
                }
                if (forwarder->HasSessionReceiver(childSessionId))
                {
                    hasSessionReceiverResidual = true;
                }
            }
        }
    });

    Simulator::Stop(Seconds(simStop));
    Simulator::Run();

    std::cout << "=== RSVP OSPF MR teardown cleanup 示例 ===" << std::endl;
    std::cout << "base reservation established(before tear): "
              << (baseEstablishedBeforeTear ? "true" : "false") << std::endl;
    std::cout << "installedPathIds(before tear): ";
    PrintPathIds(installedPathIdsBeforeTear);
    std::cout << std::endl;
    std::cout << "sender base ResvState cleared after tear: "
              << (senderResvStateCleared ? "true" : "false") << std::endl;
    std::cout << "base reservation established(after tear): "
              << (baseEstablishedAfterTear ? "true" : "false") << std::endl;
    std::cout << "installedPathIds(after tear): ";
    PrintPathIds(installedPathIdsAfterTear);
    std::cout << std::endl;
    std::cout << "forwarder MR path residual: " << (hasMrPathResidual ? "true" : "false")
              << std::endl;
    std::cout << "forwarder child protected residual: "
              << (hasProtectedSessionResidual ? "true" : "false") << std::endl;
    std::cout << "forwarder child receiver residual: "
              << (hasSessionReceiverResidual ? "true" : "false") << std::endl;

    const bool cond1 = baseEstablishedBeforeTear;
    const bool cond2 = !installedPathIdsBeforeTear.empty();
    const bool cond3 = senderResvStateCleared;
    const bool cond4 = installedPathIdsAfterTear.empty();
    const bool cond5 = !hasMrPathResidual;
    const bool cond6 = !hasProtectedSessionResidual;
    const bool cond7 = !hasSessionReceiverResidual;
    const bool cond8 = !baseEstablishedAfterTear;

    std::cout << "PASS cond1 base established before tear: " << (cond1 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond2 installed path ids non-empty before tear: "
              << (cond2 ? "true" : "false") << std::endl;
    std::cout << "PASS cond3 sender ResvState cleared by tear: " << (cond3 ? "true" : "false")
              << std::endl;
    std::cout << "PASS cond4 installed path ids empty after tear: "
              << (cond4 ? "true" : "false") << std::endl;
    std::cout << "PASS cond5 forwarder MR path mappings cleared: "
              << (cond5 ? "true" : "false") << std::endl;
    std::cout << "PASS cond6 forwarder child protected sessions cleared: "
              << (cond6 ? "true" : "false") << std::endl;
    std::cout << "PASS cond7 forwarder child receiver addresses cleared: "
              << (cond7 ? "true" : "false") << std::endl;
    std::cout << "PASS cond8 base reservation cleared after tear: "
              << (cond8 ? "true" : "false") << std::endl;

    const bool pass = cond1 && cond2 && cond3 && cond4 && cond5 && cond6 && cond7 && cond8;
    std::cout << (pass ? "PASS" : "FAIL") << std::endl;

    Simulator::Destroy();
    return pass ? 0 : 1;
}
