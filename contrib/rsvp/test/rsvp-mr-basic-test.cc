/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/inet-socket-address.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-flow-tag.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/test.h"
#include "ns3/udp-socket-factory.h"

#include <sstream>
#include <vector>

namespace ns3
{

class RsvpFlowTagMrRoundTripTestCase : public TestCase
{
  public:
    RsvpFlowTagMrRoundTripTestCase()
        : TestCase("rsvp flow tag should round-trip MR metadata")
    {
    }

  private:
    void DoRun() override
    {
        RsvpFlowTag tag;
        tag.SetSessionId(12345u);
        tag.SetReserved(true);
        tag.SetMrEnabled(true);
        tag.SetMrGroupId(1001u);
        tag.SetMrPathId(3u);
        tag.SetMrSequence(77u);
        tag.SetMrReplicaCount(3u);

        Ptr<Packet> packet = Create<Packet>(100);
        packet->AddPacketTag(tag);

        RsvpFlowTag decoded;
        const bool hasTag = packet->PeekPacketTag(decoded);
        NS_TEST_ASSERT_MSG_EQ(hasTag, true, "Packet should carry RsvpFlowTag");
        NS_TEST_ASSERT_MSG_EQ(decoded.GetSessionId(), 12345u, "SessionId mismatch");
        NS_TEST_ASSERT_MSG_EQ(decoded.IsReserved(), true, "Reserved flag mismatch");
        NS_TEST_ASSERT_MSG_EQ(decoded.IsMrEnabled(), true, "MR enabled mismatch");
        NS_TEST_ASSERT_MSG_EQ(decoded.GetMrGroupId(), 1001u, "MR groupId mismatch");
        NS_TEST_ASSERT_MSG_EQ(decoded.GetMrPathId(), 3u, "MR pathId mismatch");
        NS_TEST_ASSERT_MSG_EQ(decoded.GetMrSequence(), 77u, "MR sequence mismatch");
        NS_TEST_ASSERT_MSG_EQ(decoded.GetMrReplicaCount(), 3u, "MR replicaCount mismatch");
    }
};

TestCase*
CreateRsvpFlowTagMrRoundTripTestCase()
{
    return new RsvpFlowTagMrRoundTripTestCase();
}

class OspfRsvpRouteProviderEcmpTestCase : public TestCase
{
  public:
    OspfRsvpRouteProviderEcmpTestCase()
        : TestCase("OspfRsvpRouteProvider should return equal-cost next hops")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);
        Ptr<Node> center = nodes.Get(0);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("1ms"));

        std::vector<Ipv4InterfaceContainer> links;
        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        for (uint32_t i = 1; i <= 3; ++i)
        {
            NetDeviceContainer devices = p2p.Install(center, nodes.Get(i));
            std::ostringstream subnet;
            subnet << "10.90." << i << ".0";
            ipv4.SetBase(subnet.str().c_str(), "255.255.255.0");
            links.push_back(ipv4.Assign(devices));
        }

        Ptr<Ipv4> centerIpv4 = center->GetObject<Ipv4>();
        NS_TEST_ASSERT_MSG_NE(centerIpv4, nullptr, "Center node missing Ipv4");

        Ipv4StaticRoutingHelper helper;
        Ptr<Ipv4StaticRouting> routing = helper.GetStaticRouting(centerIpv4);
        NS_TEST_ASSERT_MSG_NE(routing, nullptr, "Center static routing is null");

        const Ipv4Address destination("10.99.0.1");
        for (uint32_t i = 0; i < links.size(); ++i)
        {
            const Ipv4Address nextHop = links[i].GetAddress(1);
            const Ipv4Address localAddress = links[i].GetAddress(0);
            const int32_t interfaceIndex = centerIpv4->GetInterfaceForAddress(localAddress);
            NS_TEST_ASSERT_MSG_NE(interfaceIndex,
                                  -1,
                                  "Unable to resolve interface index for center local address");
            routing->AddNetworkRouteTo(destination,
                                       Ipv4Mask("255.255.255.255"),
                                       nextHop,
                                       static_cast<uint32_t>(interfaceIndex),
                                       10u);
        }

        Ptr<OspfApp> ospf = CreateObject<OspfApp>();
        ospf->SetRouting(routing);

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(center);
        provider->SetOspfApp(ospf);

        const auto all = provider->GetEqualCostNextHops(destination, 3u);
        NS_TEST_ASSERT_MSG_EQ(all.size(), 3u, "ECMP next-hop count mismatch");
        NS_TEST_ASSERT_MSG_EQ(all[0].metric, 10u, "Metric mismatch on first ECMP hop");
        NS_TEST_ASSERT_MSG_EQ(all[1].metric, 10u, "Metric mismatch on second ECMP hop");
        NS_TEST_ASSERT_MSG_EQ(all[2].metric, 10u, "Metric mismatch on third ECMP hop");
        const bool stableOrder01 = all[0].nextHop.Get() <= all[1].nextHop.Get();
        const bool stableOrder12 = all[1].nextHop.Get() <= all[2].nextHop.Get();
        NS_TEST_ASSERT_MSG_EQ(stableOrder01, true, "ECMP next hops should be stably ordered");
        NS_TEST_ASSERT_MSG_EQ(stableOrder12, true, "ECMP next hops should be stably ordered");

        const auto limited = provider->GetEqualCostNextHops(destination, 2u);
        NS_TEST_ASSERT_MSG_EQ(limited.size(), 2u, "maxPaths limit should be applied");
    }
};

TestCase*
CreateOspfRsvpRouteProviderEcmpTestCase()
{
    return new OspfRsvpRouteProviderEcmpTestCase();
}

class OspfRsvpRouteProviderNonEcmpTestCase : public TestCase
{
  public:
    OspfRsvpRouteProviderNonEcmpTestCase()
        : TestCase("OspfRsvpRouteProvider should return one next hop on non-ECMP topology")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);
        Ptr<Node> center = nodes.Get(0);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("1ms"));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        NetDeviceContainer d1 = p2p.Install(center, nodes.Get(1));
        ipv4.SetBase("10.91.1.0", "255.255.255.0");
        Ipv4InterfaceContainer if1 = ipv4.Assign(d1);
        NetDeviceContainer d2 = p2p.Install(center, nodes.Get(2));
        ipv4.SetBase("10.91.2.0", "255.255.255.0");
        Ipv4InterfaceContainer if2 = ipv4.Assign(d2);

        Ptr<Ipv4> centerIpv4 = center->GetObject<Ipv4>();
        NS_TEST_ASSERT_MSG_NE(centerIpv4, nullptr, "Center node missing Ipv4");

        Ipv4StaticRoutingHelper helper;
        Ptr<Ipv4StaticRouting> routing = helper.GetStaticRouting(centerIpv4);
        NS_TEST_ASSERT_MSG_NE(routing, nullptr, "Center static routing is null");

        const Ipv4Address destination("10.199.0.1");
        const int32_t ifIndex1 = centerIpv4->GetInterfaceForAddress(if1.GetAddress(0));
        const int32_t ifIndex2 = centerIpv4->GetInterfaceForAddress(if2.GetAddress(0));
        NS_TEST_ASSERT_MSG_NE(ifIndex1, -1, "Unable to resolve interface index for route 1");
        NS_TEST_ASSERT_MSG_NE(ifIndex2, -1, "Unable to resolve interface index for route 2");

        routing->AddNetworkRouteTo(destination,
                                   Ipv4Mask("255.255.255.255"),
                                   if1.GetAddress(1),
                                   static_cast<uint32_t>(ifIndex1),
                                   10u);
        routing->AddNetworkRouteTo(destination,
                                   Ipv4Mask("255.255.255.255"),
                                   if2.GetAddress(1),
                                   static_cast<uint32_t>(ifIndex2),
                                   20u);

        Ptr<OspfApp> ospf = CreateObject<OspfApp>();
        ospf->SetRouting(routing);

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(center);
        provider->SetOspfApp(ospf);

        const auto best = provider->GetEqualCostNextHops(destination, 3u);
        NS_TEST_ASSERT_MSG_EQ(best.size(), 1u, "Non-ECMP topology should return one next-hop");
        NS_TEST_ASSERT_MSG_EQ(best[0].metric, 10u, "Best route metric mismatch");
        NS_TEST_ASSERT_MSG_EQ(best[0].nextHop, if1.GetAddress(1), "Best route next-hop mismatch");
    }
};

TestCase*
CreateOspfRsvpRouteProviderNonEcmpTestCase()
{
    return new OspfRsvpRouteProviderNonEcmpTestCase();
}

class RsvpTaggedUdpClientMrDisabledSingleReplicaTestCase : public TestCase
{
  public:
    RsvpTaggedUdpClientMrDisabledSingleReplicaTestCase()
        : TestCase("RsvpTaggedUdpClient should keep single-packet mode when MR is disabled")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(2);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("1ms"));
        NetDeviceContainer dev = p2p.Install(nodes.Get(0), nodes.Get(1));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.92.1.0", "255.255.255.0");
        Ipv4InterfaceContainer iface = ipv4.Assign(dev);

        PacketSinkHelper sinkHelper("ns3::UdpSocketFactory",
                                    InetSocketAddress(Ipv4Address::GetAny(), 13001));
        ApplicationContainer sinkApps = sinkHelper.Install(nodes.Get(1));
        sinkApps.Start(Seconds(0.0));
        sinkApps.Stop(Seconds(2.0));

        Ptr<RsvpTaggedUdpClient> client = CreateObject<RsvpTaggedUdpClient>();
        client->SetAttribute("RemoteAddress", AddressValue(InetSocketAddress(iface.GetAddress(1), 13001)));
        client->SetAttribute("RemotePort", UintegerValue(13001));
        client->SetAttribute("PacketSize", UintegerValue(200));
        client->SetAttribute("DataRate", DataRateValue(DataRate("200Kbps")));
        client->SetAttribute("SessionId", UintegerValue(7));
        client->SetAttribute("IsReserved", BooleanValue(true));
        client->SetAttribute("EnableMrRsvp", BooleanValue(false));
        client->SetAttribute("MrReplicaCount", UintegerValue(3));
        nodes.Get(0)->AddApplication(client);
        client->SetStartTime(Seconds(0.5));
        client->SetStopTime(Seconds(1.5));

        Simulator::Stop(Seconds(1.7));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ((client->GetOriginalTxPackets() > 0), true, "Client sent no packets");
        NS_TEST_ASSERT_MSG_EQ(client->GetReplicaTxPackets(),
                              client->GetOriginalTxPackets(),
                              "MR disabled client must send one replica per original packet");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpTaggedUdpClientMrDisabledSingleReplicaTestCase()
{
    return new RsvpTaggedUdpClientMrDisabledSingleReplicaTestCase();
}

class RsvpMrReceiverMrEnabledGateTestCase : public TestCase
{
  public:
    RsvpMrReceiverMrEnabledGateTestCase()
        : TestCase("RsvpMrUdpReceiver should deduplicate only when mrEnabled is true")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(2);

        PointToPointHelper p2p;
        p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        p2p.SetChannelAttribute("Delay", StringValue("1ms"));
        NetDeviceContainer dev = p2p.Install(nodes.Get(0), nodes.Get(1));

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.93.1.0", "255.255.255.0");
        Ipv4InterfaceContainer iface = ipv4.Assign(dev);

        Ptr<RsvpMrUdpReceiver> receiver = CreateObject<RsvpMrUdpReceiver>();
        receiver->SetAttribute("ListenPort", UintegerValue(13002));
        receiver->SetAttribute("WindowSize", UintegerValue(32));
        nodes.Get(1)->AddApplication(receiver);
        receiver->SetStartTime(Seconds(0.0));
        receiver->SetStopTime(Seconds(2.0));

        Ptr<Socket> tx = Socket::CreateSocket(nodes.Get(0), UdpSocketFactory::GetTypeId());
        const int connected = tx->Connect(InetSocketAddress(iface.GetAddress(1), 13002));
        NS_TEST_ASSERT_MSG_EQ(connected, 0, "Sender socket connect failed");

        auto sendTagged = [tx](bool mrEnabled, uint32_t groupId, uint32_t pathId, uint32_t seq) {
            Ptr<Packet> packet = Create<Packet>(80);
            RsvpFlowTag tag;
            tag.SetSessionId(9);
            tag.SetReserved(true);
            tag.SetMrEnabled(mrEnabled);
            tag.SetMrGroupId(groupId);
            tag.SetMrPathId(pathId);
            tag.SetMrSequence(seq);
            tag.SetMrReplicaCount(2);
            packet->AddPacketTag(tag);
            tx->Send(packet);
        };

        Simulator::Schedule(Seconds(0.2), [sendTagged]() { sendTagged(false, 1001, 1, 42); });
        Simulator::Schedule(Seconds(0.3), [sendTagged]() { sendTagged(false, 1001, 1, 42); });
        Simulator::Schedule(Seconds(0.4), [sendTagged]() { sendTagged(true, 1001, 1, 77); });
        Simulator::Schedule(Seconds(0.5), [sendTagged]() { sendTagged(true, 1001, 2, 77); });

        Simulator::Stop(Seconds(1.0));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(receiver->GetTotalRx(), 4ull, "Receiver total packet count mismatch");
        NS_TEST_ASSERT_MSG_EQ(receiver->GetUniqueRx(), 3ull, "Receiver unique packet count mismatch");
        NS_TEST_ASSERT_MSG_EQ(receiver->GetDuplicateRx(), 1ull, "Receiver duplicate packet count mismatch");
        NS_TEST_ASSERT_MSG_EQ(receiver->GetPathRxCount(1), 1ull, "PathId 1 MR replica count mismatch");
        NS_TEST_ASSERT_MSG_EQ(receiver->GetPathRxCount(2), 1ull, "PathId 2 MR replica count mismatch");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpMrReceiverMrEnabledGateTestCase()
{
    return new RsvpMrReceiverMrEnabledGateTestCase();
}

} // namespace ns3
