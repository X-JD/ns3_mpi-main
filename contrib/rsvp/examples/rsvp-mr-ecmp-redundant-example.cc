/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/error-model.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-route-provider.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

using namespace ns3;

namespace
{

Ptr<OspfApp>
FindOspf(Ptr<Node> node)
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

Ipv4Address
GetPrimaryAddress(Ptr<Node> node)
{
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    for (uint32_t i = 1; ipv4 && i < ipv4->GetNInterfaces(); ++i)
    {
        if (ipv4->GetNAddresses(i) == 0)
        {
            continue;
        }
        Ipv4Address addr = ipv4->GetAddress(i, 0).GetAddress();
        if (addr != Ipv4Address::GetAny() && addr != Ipv4Address::GetLoopback())
        {
            return addr;
        }
    }
    return Ipv4Address::GetAny();
}

} // namespace

int
main(int argc, char* argv[])
{
    const uint32_t baseSessionId = 1;
    uint32_t mrGroupId = 1001;
    uint32_t mrTargetPathCount = 3;
    uint32_t mrMinActivePaths = 1;
    bool mrStrictPathCount = false;
    std::string lossMode = "no-loss";
    double singlePathLossRate = 1.0;
    const uint16_t forwarderPort = 10000;
    const uint16_t receiverPort = 11001;
    const double simStop = 24.0;

    CommandLine cmd(__FILE__);
    cmd.AddValue("mrGroupId", "MR group id", mrGroupId);
    cmd.AddValue("mrTargetPathCount", "Requested ECMP path count", mrTargetPathCount);
    cmd.AddValue("mrMinActivePaths", "Minimum active MR paths", mrMinActivePaths);
    cmd.AddValue("mrStrictPathCount", "Enable strict path count", mrStrictPathCount);
    cmd.AddValue("lossMode",
                 "Experiment mode: no-loss | single-path-disabled | single-path-data-loss "
                 "(legacy alias: single-path-loss -> single-path-disabled).",
                 lossMode);
    cmd.AddValue("singlePathLossRate",
                 "Packet loss rate used by path-disabled / data-loss mode (0.0~1.0).",
                 singlePathLossRate);
    cmd.Parse(argc, argv);

    NodeContainer nodes;
    nodes.Create(6);
    const uint32_t senderIndex = 0;
    const uint32_t r1Index = 1;
    const uint32_t r2Index = 2;
    const uint32_t r3Index = 3;
    const uint32_t aggIndex = 4;
    const uint32_t receiverIndex = 5;

    InternetStackHelper internet;
    internet.Install(nodes);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    std::vector<NetDeviceContainer> links;
    links.push_back(p2p.Install(nodes.Get(senderIndex), nodes.Get(r1Index)));      // 0
    links.push_back(p2p.Install(nodes.Get(senderIndex), nodes.Get(r2Index)));      // 1
    links.push_back(p2p.Install(nodes.Get(senderIndex), nodes.Get(r3Index)));      // 2
    links.push_back(p2p.Install(nodes.Get(r1Index), nodes.Get(aggIndex)));         // 3
    links.push_back(p2p.Install(nodes.Get(r2Index), nodes.Get(aggIndex)));         // 4
    links.push_back(p2p.Install(nodes.Get(r3Index), nodes.Get(aggIndex)));         // 5
    links.push_back(p2p.Install(nodes.Get(aggIndex), nodes.Get(receiverIndex)));   // 6

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.130.1.0", "255.255.255.0");
    Ipv4InterfaceContainer ifS1 = ipv4.Assign(links[0]);
    ipv4.SetBase("10.130.2.0", "255.255.255.0");
    Ipv4InterfaceContainer ifS2 = ipv4.Assign(links[1]);
    ipv4.SetBase("10.130.3.0", "255.255.255.0");
    Ipv4InterfaceContainer ifS3 = ipv4.Assign(links[2]);
    ipv4.SetBase("10.130.11.0", "255.255.255.0");
    ipv4.Assign(links[3]);
    ipv4.SetBase("10.130.12.0", "255.255.255.0");
    ipv4.Assign(links[4]);
    ipv4.SetBase("10.130.13.0", "255.255.255.0");
    ipv4.Assign(links[5]);
    ipv4.SetBase("10.130.20.0", "255.255.255.0");
    Ipv4InterfaceContainer ifAggRx = ipv4.Assign(links[6]);

    bool singlePathDisabledMode = false;
    bool singlePathDataLossMode = false;
    bool singlePathLossApplied = false;
    if (lossMode == "single-path-loss")
    {
        std::cout << "WARN: lossMode=single-path-loss is a legacy alias; "
                  << "use single-path-disabled for explicit semantics." << std::endl;
        lossMode = "single-path-disabled";
    }

    if (lossMode == "single-path-disabled")
    {
        const double clampedLossRate = std::max(0.0, std::min(1.0, singlePathLossRate));
        Ptr<RateErrorModel> dropOnR1Ingress = CreateObject<RateErrorModel>();
        dropOnR1Ingress->SetAttribute("ErrorUnit",
                                      EnumValue(RateErrorModel::ERROR_UNIT_PACKET));
        dropOnR1Ingress->SetAttribute("ErrorRate", DoubleValue(clampedLossRate));
        links[3].Get(0)->SetAttribute("ReceiveErrorModel", PointerValue(dropOnR1Ingress));

        Ptr<RateErrorModel> dropOnAggIngress = CreateObject<RateErrorModel>();
        dropOnAggIngress->SetAttribute("ErrorUnit",
                                       EnumValue(RateErrorModel::ERROR_UNIT_PACKET));
        dropOnAggIngress->SetAttribute("ErrorRate", DoubleValue(clampedLossRate));
        links[3].Get(1)->SetAttribute("ReceiveErrorModel", PointerValue(dropOnAggIngress));
        singlePathLossApplied = true;
        singlePathDisabledMode = true;
        singlePathLossRate = clampedLossRate;
    }
    else if (lossMode == "single-path-data-loss")
    {
        singlePathDataLossMode = true;
        singlePathLossRate = std::max(0.0, std::min(1.0, singlePathLossRate));
    }
    else if (lossMode == "no-loss")
    {
        // no-op
    }
    else
    {
        std::cout << "WARN: unknown lossMode='" << lossMode
                  << "', fallback to no-loss." << std::endl;
        lossMode = "no-loss";
    }

    if (singlePathDataLossMode)
    {
        Simulator::Schedule(Seconds(13.9), [&, singlePathLossRate]() {
            Ptr<RateErrorModel> dropOnAggIngress = CreateObject<RateErrorModel>();
            dropOnAggIngress->SetAttribute("ErrorUnit",
                                           EnumValue(RateErrorModel::ERROR_UNIT_PACKET));
            dropOnAggIngress->SetAttribute("ErrorRate", DoubleValue(singlePathLossRate));
            links[3].Get(1)->SetAttribute("ReceiveErrorModel", PointerValue(dropOnAggIngress));
        });
    }

    OspfApp::MetricsAdjList metrics(nodes.GetN());
    SetSymmetricMetric(&metrics, senderIndex, r1Index, 10);
    SetSymmetricMetric(&metrics, senderIndex, r2Index, 10);
    SetSymmetricMetric(&metrics, senderIndex, r3Index, 10);
    SetSymmetricMetric(&metrics, r1Index, aggIndex, 10);
    SetSymmetricMetric(&metrics, r2Index, aggIndex, 10);
    SetSymmetricMetric(&metrics, r3Index, aggIndex, 10);
    SetSymmetricMetric(&metrics, aggIndex, receiverIndex, 10);

    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(10.0)));
    ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<OspfApp> app = FindOspf(nodes.Get(i));
        if (!app)
        {
            std::cerr << "FAIL: missing OSPF on node " << i << std::endl;
            return 1;
        }
        app->SetArea(1);
    }
    ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
    ospfApps.Start(Seconds(1.0));

    const Ipv4Address receiverAddress = ifAggRx.GetAddress(1);

    std::vector<Ptr<RsvpApp>> rsvpApps(nodes.GetN());
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(baseSessionId);
        app->SetReceiverAddress(receiverAddress);
        app->SetEnableMrRsvp(true);
        app->SetMrGroupId(mrGroupId);
        app->SetMrTargetPathCount(mrTargetPathCount);
        app->SetMrMinActivePaths(mrMinActivePaths);
        app->SetMrStrictPathCount(mrStrictPathCount);

        if (i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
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
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        provider->SetOspfApp(FindOspf(nodes.Get(i)));
        app->SetRouteProvider(provider);
        nodes.Get(i)->AddApplication(app);
        app->SetStartTime(Seconds(8.0));
        app->SetStopTime(Seconds(simStop));

        rsvpApps[i] = app;
        providers[i] = provider;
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
        forwarder->SetAttribute("QueueLimitPackets", UintegerValue(200));
        forwarder->SetHopByHopForwardingEnabled(true);
        forwarder->SetNextHopForwarderPort(forwarderPort);
        forwarder->SetRouteProvider(providers[i]);
        nodes.Get(i)->AddApplication(forwarder);
        forwarder->SetStartTime(Seconds(0.5));
        forwarder->SetStopTime(Seconds(simStop));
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
    if (singlePathDataLossMode)
    {
        client->SetAttribute("MrReplicaCount", UintegerValue(mrTargetPathCount));
    }
    client->SetRsvpApp(rsvpApps[senderIndex]);
    nodes.Get(senderIndex)->AddApplication(client);
    client->SetStartTime(Seconds(14.0));
    client->SetStopTime(Seconds(20.0));

    std::vector<RsvpRouteProvider::RsvpNextHop> ecmpNextHops;
    std::vector<uint32_t> establishedPathIds;
    Simulator::Schedule(Seconds(12.0), [&]() {
        ecmpNextHops =
            providers[senderIndex]->GetEqualCostNextHops(receiverAddress, mrTargetPathCount);
    });
    const Time establishedSnapshotTime =
        singlePathDataLossMode ? Seconds(13.8) : Seconds(22.0);
    Simulator::Schedule(establishedSnapshotTime, [&]() {
        establishedPathIds = rsvpApps[senderIndex]->GetMrEstablishedPathIds(baseSessionId, mrGroupId);
    });

    Simulator::Stop(Seconds(simStop + 0.2));
    Simulator::Run();

    const uint32_t establishedPaths = static_cast<uint32_t>(establishedPathIds.size());
    const uint64_t originalTx = client->GetOriginalTxPackets();
    const uint64_t replicaTx = client->GetReplicaTxPackets();
    const uint64_t uniqueRx = mrReceiver->GetUniqueRx();
    const uint64_t duplicateRx = mrReceiver->GetDuplicateRx();
    const uint64_t totalReplicaRx = uniqueRx + duplicateRx;
    const uint64_t replicaLoss = (replicaTx >= totalReplicaRx) ? (replicaTx - totalReplicaRx) : 0ull;
    const auto safeRatio = [](uint64_t numerator, uint64_t denominator) -> double {
        if (denominator == 0)
        {
            return 0.0;
        }
        return static_cast<double>(numerator) / static_cast<double>(denominator);
    };
    const double packetDeliveryRatio = safeRatio(uniqueRx, originalTx);
    const double replicaOverhead = safeRatio(replicaTx, originalTx);
    const double duplicateSuppressionRatio = safeRatio(duplicateRx, totalReplicaRx);
    const double dataPlaneReplicaLossRatio = safeRatio(replicaLoss, replicaTx);

    const uint32_t cond2ReplicaFactor = singlePathDataLossMode ? mrTargetPathCount : establishedPaths;
    const bool cond1 = establishedPaths >= mrMinActivePaths;
    const bool cond2 = (replicaTx == originalTx * cond2ReplicaFactor);
    const bool cond3 = (uniqueRx == originalTx);
    const bool cond4 = (establishedPaths <= 1u) ? true : (duplicateRx > 0);
    const bool pass = cond1 && cond2 && cond3 && cond4;

    std::cout << "=== MR-RSVP ECMP redundant example ===" << std::endl;
    std::cout << "mode: " << lossMode << std::endl;
    if (singlePathDisabledMode)
    {
        std::cout << "single-path-disabled semantics: disable pathId=1 by dropping control+data on "
                  << "link R1<->AGG, so sender uses remaining active paths." << std::endl;
        std::cout << "single-path-disabled applied: " << (singlePathLossApplied ? "true" : "false")
                  << " (configured drop rate=" << singlePathLossRate << ")" << std::endl;
    }
    else if (singlePathDataLossMode)
    {
        std::cout << "single-path-data-loss semantics: keep ECMP path set, inject data-plane loss on "
                  << "pathId=1 link ingress during data window." << std::endl;
        std::cout << "single-path-data-loss configured rate: " << singlePathLossRate << std::endl;
    }
    std::cout << "MR group id: " << mrGroupId << std::endl;
    std::cout << "requested path count: " << mrTargetPathCount << std::endl;
    std::cout << "metric definitions:" << std::endl;
    std::cout << "  original packets sent    = application-level packets before replication"
              << std::endl;
    std::cout << "  replica packets sent     = all transmitted replicas across active MR paths"
              << std::endl;
    std::cout << "  unique packets delivered = first-arrival packets after receiver dedup"
              << std::endl;
    std::cout << "  duplicate packets suppressed = extra replicas dropped by dedup"
              << std::endl;
    std::cout << "ECMP next-hops found: " << ecmpNextHops.size() << std::endl;
    for (uint32_t i = 0; i < ecmpNextHops.size(); ++i)
    {
        std::cout << "  hop[" << (i + 1) << "] nextHop=" << ecmpNextHops[i].nextHop
                  << " ifIndex=" << ecmpNextHops[i].interfaceIndex
                  << " metric=" << ecmpNextHops[i].metric << std::endl;
    }
    std::cout << "established MR paths: " << establishedPaths << std::endl;
    std::cout << "established-path snapshot time: " << establishedSnapshotTime.GetSeconds() << "s"
              << std::endl;
    std::cout << "original packets sent: " << originalTx << std::endl;
    std::cout << "replica packets sent: " << replicaTx << std::endl;
    std::cout << "unique packets delivered: " << uniqueRx << std::endl;
    std::cout << "duplicate packets suppressed: " << duplicateRx << std::endl;
    std::cout << "total replicas received at receiver (unique + duplicate): " << totalReplicaRx
              << std::endl;
    std::cout << "replica packets lost in data plane: " << replicaLoss << std::endl;
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "packet delivery ratio (unique/original): " << packetDeliveryRatio << std::endl;
    std::cout << "replica overhead (replica/original): " << replicaOverhead << std::endl;
    std::cout << "duplicate suppression ratio (duplicate/totalReplicaRx): "
              << duplicateSuppressionRatio << std::endl;
    std::cout << "data-plane replica loss ratio (replicaLoss/replicaTx): "
              << dataPlaneReplicaLossRatio << std::endl;
    std::cout << std::defaultfloat;
    std::cout << "pathId 1 replicas received: " << mrReceiver->GetPathRxCount(1) << std::endl;
    std::cout << "pathId 2 replicas received: " << mrReceiver->GetPathRxCount(2) << std::endl;
    std::cout << "pathId 3 replicas received: " << mrReceiver->GetPathRxCount(3) << std::endl;
    std::cout << "PASS condition 1 (established >= min): " << (cond1 ? "true" : "false")
              << std::endl;
    std::cout << "PASS condition 2 (replicaTx == originalTx * replicaFactor="
              << cond2ReplicaFactor << "): "
              << (cond2 ? "true" : "false") << std::endl;
    std::cout << "PASS condition 3 (uniqueRx == originalTx): " << (cond3 ? "true" : "false")
              << std::endl;
    std::cout << "PASS condition 4 (if establishedPaths>1 then duplicateRx>0): "
              << (cond4 ? "true" : "false") << std::endl;
    std::cout << (pass ? "PASS" : "FAIL") << std::endl;

    Simulator::Destroy();
    return pass ? 0 : 1;
}
