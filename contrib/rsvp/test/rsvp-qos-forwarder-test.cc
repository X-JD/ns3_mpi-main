/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-qos-forwarder-test.cc
 * \brief RsvpQosForwarder 应用层数据面原型测试。
 *
 * 本文件验证：
 * - RsvpFlowTag 分类（protected / best-effort）；
 * - protected session 注册与移除；
 * - token bucket 限速语义；
 * - route provider + receiver registry 在 protected hop-by-hop 决策中的作用。
 *
 * \warning 该测试针对应用层 forwarder 原型，不代表 QueueDisc/NetDevice
 * 层真实接口调度行为验证。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/inet-socket-address.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-route-provider.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/simulator.h"
#include "ns3/test.h"

namespace ns3
{

namespace
{

struct ForwarderScenario
{
    Ptr<RsvpQosForwarder> forwarder;
    Ptr<PacketSink> bestEffortSink;
    Ptr<PacketSink> protectedSink;
};

ForwarderScenario
BuildForwarderScenario(Time clientStop)
{
    const uint16_t forwarderListenPort = 10000;
    const uint16_t bestEffortPort = 11000;
    const uint16_t protectedPort = 11001;
    const uint32_t sessionId = 1;

    NodeContainer nodes;
    nodes.Create(3);

    Ptr<Node> sender = nodes.Get(0);
    Ptr<Node> router = nodes.Get(1);
    Ptr<Node> receiver = nodes.Get(2);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("1ms"));

    NetDeviceContainer dev01 = p2p.Install(sender, router);
    NetDeviceContainer dev12 = p2p.Install(router, receiver);

    InternetStackHelper internet;
    internet.Install(nodes);

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.10.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(dev01);

    ipv4.SetBase("10.10.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if12 = ipv4.Assign(dev12);

    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    const Ipv4Address routerAddress = if01.GetAddress(1);
    const Ipv4Address receiverAddress = if12.GetAddress(1);

    PacketSinkHelper bestEffortSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), bestEffortPort)));
    ApplicationContainer bestEffortSinkApps = bestEffortSinkHelper.Install(receiver);
    bestEffortSinkApps.Start(Seconds(0.0));
    bestEffortSinkApps.Stop(Seconds(5.0));

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedPort)));
    ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(receiver);
    protectedSinkApps.Start(Seconds(0.0));
    protectedSinkApps.Stop(Seconds(5.0));

    Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
    forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
    forwarder->SetAttribute("RemoteAddress",
                            AddressValue(InetSocketAddress(receiverAddress, bestEffortPort)));
    forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortPort));
    forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedPort));
    forwarder->SetAttribute("OutputRate", DataRateValue(DataRate("5Mbps")));
    forwarder->SetAttribute("QueueLimitPackets", UintegerValue(100));
    router->AddApplication(forwarder);
    forwarder->SetStartTime(Seconds(0.0));
    forwarder->SetStopTime(Seconds(5.0));

    Ptr<RsvpTaggedUdpClient> taggedClient = CreateObject<RsvpTaggedUdpClient>();
    taggedClient->SetAttribute("RemoteAddress",
                               AddressValue(InetSocketAddress(routerAddress, forwarderListenPort)));
    taggedClient->SetAttribute("RemotePort", UintegerValue(forwarderListenPort));
    taggedClient->SetAttribute("PacketSize", UintegerValue(200));
    taggedClient->SetAttribute("DataRate", DataRateValue(DataRate("200Kbps")));
    taggedClient->SetAttribute("SessionId", UintegerValue(sessionId));
    taggedClient->SetAttribute("IsReserved", BooleanValue(true));
    sender->AddApplication(taggedClient);
    taggedClient->SetStartTime(Seconds(1.0));
    taggedClient->SetStopTime(clientStop);

    ForwarderScenario scenario;
    scenario.forwarder = forwarder;
    scenario.bestEffortSink = DynamicCast<PacketSink>(bestEffortSinkApps.Get(0));
    scenario.protectedSink = DynamicCast<PacketSink>(protectedSinkApps.Get(0));
    return scenario;
}

ForwarderScenario
BuildTokenBucketScenario()
{
    const uint16_t forwarderListenPort = 10000;
    const uint16_t bestEffortPort = 11000;
    const uint16_t protectedPort = 11001;
    const uint32_t sessionId = 1;

    NodeContainer nodes;
    nodes.Create(3);

    Ptr<Node> sender = nodes.Get(0);
    Ptr<Node> router = nodes.Get(1);
    Ptr<Node> receiver = nodes.Get(2);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("1ms"));

    NetDeviceContainer dev01 = p2p.Install(sender, router);
    NetDeviceContainer dev12 = p2p.Install(router, receiver);

    InternetStackHelper internet;
    internet.Install(nodes);

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.20.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(dev01);

    ipv4.SetBase("10.20.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if12 = ipv4.Assign(dev12);

    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    const Ipv4Address routerAddress = if01.GetAddress(1);
    const Ipv4Address receiverAddress = if12.GetAddress(1);

    PacketSinkHelper bestEffortSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), bestEffortPort)));
    ApplicationContainer bestEffortSinkApps = bestEffortSinkHelper.Install(receiver);
    bestEffortSinkApps.Start(Seconds(0.0));
    bestEffortSinkApps.Stop(Seconds(5.0));

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedPort)));
    ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(receiver);
    protectedSinkApps.Start(Seconds(0.0));
    protectedSinkApps.Stop(Seconds(5.0));

    Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
    forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
    forwarder->SetAttribute("RemoteAddress",
                            AddressValue(InetSocketAddress(receiverAddress, bestEffortPort)));
    forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortPort));
    forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedPort));
    forwarder->SetAttribute("OutputRate", DataRateValue(DataRate("1Mbps")));
    forwarder->SetAttribute("QueueLimitPackets", UintegerValue(100));
    forwarder->SetAttribute("ProtectedBucketSizeBytes", UintegerValue(10000));
    router->AddApplication(forwarder);
    forwarder->SetStartTime(Seconds(0.0));
    forwarder->SetStopTime(Seconds(5.0));

    Ptr<RsvpTaggedUdpClient> taggedClient = CreateObject<RsvpTaggedUdpClient>();
    taggedClient->SetAttribute("RemoteAddress",
                               AddressValue(InetSocketAddress(routerAddress, forwarderListenPort)));
    taggedClient->SetAttribute("RemotePort", UintegerValue(forwarderListenPort));
    taggedClient->SetAttribute("PacketSize", UintegerValue(200));
    taggedClient->SetAttribute("DataRate", DataRateValue(DataRate("400Kbps")));
    taggedClient->SetAttribute("SessionId", UintegerValue(sessionId));
    taggedClient->SetAttribute("IsReserved", BooleanValue(true));
    sender->AddApplication(taggedClient);
    taggedClient->SetStartTime(Seconds(1.0));
    taggedClient->SetStopTime(Seconds(4.0));

    OnOffHelper bestEffortClient("ns3::UdpSocketFactory",
                                 Address(InetSocketAddress(routerAddress, forwarderListenPort)));
    bestEffortClient.SetAttribute("DataRate", DataRateValue(DataRate("2Mbps")));
    bestEffortClient.SetAttribute("PacketSize", UintegerValue(1000));
    bestEffortClient.SetAttribute("OnTime",
                                  StringValue("ns3::ConstantRandomVariable[Constant=1]"));
    bestEffortClient.SetAttribute("OffTime",
                                  StringValue("ns3::ConstantRandomVariable[Constant=0]"));
    ApplicationContainer bestEffortApps = bestEffortClient.Install(sender);
    bestEffortApps.Start(Seconds(1.0));
    bestEffortApps.Stop(Seconds(4.0));

    ForwarderScenario scenario;
    scenario.forwarder = forwarder;
    scenario.bestEffortSink = DynamicCast<PacketSink>(bestEffortSinkApps.Get(0));
    scenario.protectedSink = DynamicCast<PacketSink>(protectedSinkApps.Get(0));
    return scenario;
}

} // namespace

class RsvpQosForwarderUnprotectedTaggedPacketTestCase : public TestCase
{
  public:
    RsvpQosForwarderUnprotectedTaggedPacketTestCase()
        : TestCase("tagged packet without protected session should be forwarded as best-effort")
    {
    }

  private:
    void DoRun() override
    {
        ForwarderScenario scenario = BuildForwarderScenario(Seconds(3.0));
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetReservedBandwidth(1),
                              0u,
                              "Unprotected session must report reserved bandwidth 0");

        Simulator::Stop(Seconds(3.5));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetProtectedForwardedBytes(),
                              0ull,
                              "Protected forwarded bytes must be 0 without protection");
        NS_TEST_ASSERT_MSG_EQ((scenario.forwarder->GetBestEffortForwardedBytes() > 0),
                              true,
                              "Best-effort forwarded bytes must be > 0 without protection");
        NS_TEST_ASSERT_MSG_EQ(scenario.protectedSink->GetTotalRx(),
                              0ull,
                              "Protected sink must not receive bytes without protection");
        NS_TEST_ASSERT_MSG_EQ((scenario.bestEffortSink->GetTotalRx() > 0),
                              true,
                              "Best-effort sink must receive bytes without protection");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpQosForwarderUnprotectedTaggedPacketTestCase()
{
    return new RsvpQosForwarderUnprotectedTaggedPacketTestCase();
}

class RsvpQosForwarderProtectedTaggedPacketTestCase : public TestCase
{
  public:
    RsvpQosForwarderProtectedTaggedPacketTestCase()
        : TestCase("tagged packet with protected session should be forwarded as protected")
    {
    }

  private:
    void DoRun() override
    {
        ForwarderScenario scenario = BuildForwarderScenario(Seconds(3.0));
        scenario.forwarder->AddProtectedSession(1, 200);
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->IsProtectedSession(1),
                              true,
                              "Session 1 should be protected after AddProtectedSession");
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetReservedBandwidth(1),
                              200u,
                              "Session 1 reserved bandwidth should be set to 200");
        scenario.forwarder->AddProtectedSession(1, 300);
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetReservedBandwidth(1),
                              300u,
                              "Session 1 reserved bandwidth should be updated to 300");

        Simulator::Stop(Seconds(3.5));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ((scenario.forwarder->GetProtectedForwardedBytes() > 0),
                              true,
                              "Protected forwarded bytes must be > 0 with protection");
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetBestEffortForwardedBytes(),
                              0ull,
                              "Best-effort forwarded bytes must be 0 with protection");
        NS_TEST_ASSERT_MSG_EQ((scenario.protectedSink->GetTotalRx() > 0),
                              true,
                              "Protected sink must receive bytes with protection");
        NS_TEST_ASSERT_MSG_EQ(scenario.bestEffortSink->GetTotalRx(),
                              0ull,
                              "Best-effort sink must not receive bytes with protection");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpQosForwarderProtectedTaggedPacketTestCase()
{
    return new RsvpQosForwarderProtectedTaggedPacketTestCase();
}

class RsvpQosForwarderRemoveProtectionTestCase : public TestCase
{
  public:
    RsvpQosForwarderRemoveProtectionTestCase()
        : TestCase("removing protected session should make subsequent tagged packets best-effort")
    {
    }

  private:
    void DoRun() override
    {
        ForwarderScenario scenario = BuildForwarderScenario(Seconds(4.0));
        scenario.forwarder->AddProtectedSession(1, 200);
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetReservedBandwidth(1),
                              200u,
                              "Session 1 reserved bandwidth should initially be 200");

        Simulator::Schedule(Seconds(2.0),
                            &RsvpQosForwarder::RemoveProtectedSession,
                            scenario.forwarder,
                            1u);

        Simulator::Stop(Seconds(4.5));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ((scenario.forwarder->GetProtectedForwardedBytes() > 0),
                              true,
                              "Protected forwarded bytes must be > 0 before removing protection");
        NS_TEST_ASSERT_MSG_EQ((scenario.forwarder->GetBestEffortForwardedBytes() > 0),
                              true,
                              "Best-effort forwarded bytes must be > 0 after removing protection");
        NS_TEST_ASSERT_MSG_EQ((scenario.protectedSink->GetTotalRx() > 0),
                              true,
                              "Protected sink must receive initial protected traffic");
        NS_TEST_ASSERT_MSG_EQ((scenario.bestEffortSink->GetTotalRx() > 0),
                              true,
                              "Best-effort sink must receive traffic after protection is removed");
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->IsProtectedSession(1),
                              false,
                              "Session 1 should not remain protected after RemoveProtectedSession");
        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetReservedBandwidth(1),
                              0u,
                              "Session 1 reserved bandwidth should reset to 0 after removal");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpQosForwarderRemoveProtectionTestCase()
{
    return new RsvpQosForwarderRemoveProtectionTestCase();
}

class RsvpQosForwarderTokenBucketTestCase : public TestCase
{
  public:
    RsvpQosForwarderTokenBucketTestCase()
        : TestCase("global token bucket should limit protected rate and allow best-effort progress")
    {
    }

  private:
    void DoRun() override
    {
        ForwarderScenario scenario = BuildTokenBucketScenario();
        scenario.forwarder->AddProtectedSession(1, 100);

        NS_TEST_ASSERT_MSG_EQ(scenario.forwarder->GetTotalReservedBandwidth(),
                              100u,
                              "Total reserved bandwidth should be 100 Kbps");

        Simulator::Stop(Seconds(4.5));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ((scenario.forwarder->GetProtectedForwardedBytes() > 0),
                              true,
                              "Protected traffic should forward with token bucket enabled");
        NS_TEST_ASSERT_MSG_EQ((scenario.forwarder->GetBestEffortForwardedBytes() > 0),
                              true,
                              "Best-effort traffic should also forward under token-limited protected traffic");
        NS_TEST_ASSERT_MSG_EQ((scenario.protectedSink->GetTotalRx() > 0),
                              true,
                              "Protected sink should receive token-limited traffic");
        NS_TEST_ASSERT_MSG_EQ((scenario.bestEffortSink->GetTotalRx() > 0),
                              true,
                              "Best-effort sink should receive traffic when protected tokens are insufficient");

        const double protectedKbps =
            scenario.forwarder->GetProtectedForwardedBytes() * 8.0 / 3.5 / 1000.0;
        NS_TEST_ASSERT_MSG_EQ((protectedKbps < 600.0),
                              true,
                              "Protected throughput should be token-limited and well below 1Mbps output rate");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpQosForwarderTokenBucketTestCase()
{
    return new RsvpQosForwarderTokenBucketTestCase();
}

class RsvpQosForwarderProtectedReservationMetadataTestCase : public TestCase
{
  public:
    RsvpQosForwarderProtectedReservationMetadataTestCase()
        : TestCase("protected reservation metadata should be recorded and updated consistently")
    {
    }

  private:
    void DoRun() override
    {
        Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();

        forwarder->AddProtectedSession(1, 200);
        NS_TEST_ASSERT_MSG_EQ(forwarder->IsProtectedSession(1),
                              true,
                              "Session 1 should be protected");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetReservedBandwidth(1),
                              200u,
                              "Session 1 reserved bandwidth should be 200");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetTotalReservedBandwidth(),
                              200u,
                              "Total reserved bandwidth should be 200");
        NS_TEST_ASSERT_MSG_EQ(forwarder->ProtectedSessionUsesInterfaceAdmission(1),
                              false,
                              "Legacy AddProtectedSession should mark non-interface admission");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetProtectedOutgoingInterface(1),
                              RsvpQosForwarder::INVALID_INTERFACE,
                              "Legacy AddProtectedSession should keep outgoingInterface invalid");

        forwarder->AddProtectedSession(2, 300, 4, Ipv4Address("10.0.0.2"), true);
        NS_TEST_ASSERT_MSG_EQ(forwarder->IsProtectedSession(2),
                              true,
                              "Session 2 should be protected");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetReservedBandwidth(2),
                              300u,
                              "Session 2 reserved bandwidth should be 300");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetProtectedOutgoingInterface(2),
                              4u,
                              "Session 2 outgoingInterface should be 4");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetProtectedNextHop(2),
                              Ipv4Address("10.0.0.2"),
                              "Session 2 nextHop should match the configured address");
        NS_TEST_ASSERT_MSG_EQ(forwarder->ProtectedSessionUsesInterfaceAdmission(2),
                              true,
                              "Session 2 should be marked as interface-admission based");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetTotalReservedBandwidth(),
                              500u,
                              "Total reserved bandwidth should be 500 after adding session 2");

        forwarder->AddProtectedSession(2, 400, 4, Ipv4Address("10.0.0.2"), true);
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetReservedBandwidth(2),
                              400u,
                              "Session 2 reserved bandwidth should update to 400");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetTotalReservedBandwidth(),
                              600u,
                              "Total reserved bandwidth should update, not accumulate duplicate session");

        forwarder->RemoveProtectedSession(2);
        NS_TEST_ASSERT_MSG_EQ(forwarder->IsProtectedSession(2),
                              false,
                              "Session 2 should be removed");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetReservedBandwidth(2),
                              0u,
                              "Session 2 reserved bandwidth should reset after removal");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetProtectedOutgoingInterface(2),
                              RsvpQosForwarder::INVALID_INTERFACE,
                              "Session 2 outgoingInterface should be invalid after removal");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetProtectedNextHop(2),
                              Ipv4Address::GetAny(),
                              "Session 2 nextHop should be any after removal");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetTotalReservedBandwidth(),
                              200u,
                              "Total reserved bandwidth should return to session 1 only");
    }
};

TestCase*
CreateRsvpQosForwarderProtectedReservationMetadataTestCase()
{
    return new RsvpQosForwarderProtectedReservationMetadataTestCase();
}

class RsvpQosForwarderRouteProviderRegistryTestCase : public TestCase
{
  public:
    RsvpQosForwarderRouteProviderRegistryTestCase()
        : TestCase("forwarder session receiver registry and route-provider lookup should work")
    {
    }

  private:
    void DoRun() override
    {
        Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();

        NS_TEST_ASSERT_MSG_EQ(forwarder->HasSessionReceiver(1),
                              false,
                              "Session receiver should not exist initially");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetSessionReceiver(1),
                              Ipv4Address::GetAny(),
                              "Unknown session receiver should be GetAny()");

        auto decision = forwarder->ResolveSessionRoute(1);
        NS_TEST_ASSERT_MSG_EQ(decision.found,
                              false,
                              "ResolveSessionRoute should fail without registered receiver");
        NS_TEST_ASSERT_MSG_EQ(decision.receiverAddress,
                              Ipv4Address::GetAny(),
                              "Receiver in decision should be GetAny() when not registered");
        NS_TEST_ASSERT_MSG_EQ(decision.interfaceIndex,
                              RsvpQosForwarder::INVALID_INTERFACE,
                              "Interface should be invalid on route miss");

        forwarder->RegisterSessionReceiver(1, Ipv4Address("10.0.0.9"));
        NS_TEST_ASSERT_MSG_EQ(forwarder->HasSessionReceiver(1),
                              true,
                              "Session receiver should be registered");
        NS_TEST_ASSERT_MSG_EQ(forwarder->GetSessionReceiver(1),
                              Ipv4Address("10.0.0.9"),
                              "Registered receiver address should match");

        decision = forwarder->ResolveSessionRoute(1);
        NS_TEST_ASSERT_MSG_EQ(decision.found,
                              false,
                              "ResolveSessionRoute should fail without route provider");
        NS_TEST_ASSERT_MSG_EQ(decision.receiverAddress,
                              Ipv4Address("10.0.0.9"),
                              "Decision should still expose registered receiver on provider miss");

        Ptr<StaticRsvpRouteProvider> provider = CreateObject<StaticRsvpRouteProvider>();
        provider->AddRoute(Ipv4Address("10.0.0.9"),
                           Ipv4Address("10.0.0.2"),
                           Ipv4Address("10.0.0.1"),
                           3,
                           7);
        forwarder->SetRouteProvider(provider);
        NS_TEST_ASSERT_MSG_EQ((forwarder->GetRouteProvider() != nullptr),
                              true,
                              "GetRouteProvider should be non-null after SetRouteProvider");

        decision = forwarder->ResolveSessionRoute(1);
        NS_TEST_ASSERT_MSG_EQ(decision.found,
                              true,
                              "ResolveSessionRoute should succeed with provider and route");
        NS_TEST_ASSERT_MSG_EQ(decision.receiverAddress,
                              Ipv4Address("10.0.0.9"),
                              "Receiver address should match registry");
        NS_TEST_ASSERT_MSG_EQ(decision.nextHop,
                              Ipv4Address("10.0.0.2"),
                              "Next-hop should match provider result");
        NS_TEST_ASSERT_MSG_EQ(decision.localAddress,
                              Ipv4Address("10.0.0.1"),
                              "Local address should match provider result");
        NS_TEST_ASSERT_MSG_EQ(decision.interfaceIndex, 3u, "Interface index should match provider");
        NS_TEST_ASSERT_MSG_EQ(decision.metric, 7u, "Metric should match provider");

        forwarder->UnregisterSessionReceiver(1);
        NS_TEST_ASSERT_MSG_EQ(forwarder->HasSessionReceiver(1),
                              false,
                              "Session receiver should be removed after unregister");
        decision = forwarder->ResolveSessionRoute(1);
        NS_TEST_ASSERT_MSG_EQ(decision.found,
                              false,
                              "ResolveSessionRoute should fail after unregistering receiver");

        forwarder->SetRouteProvider(nullptr);
        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpQosForwarderRouteProviderRegistryTestCase()
{
    return new RsvpQosForwarderRouteProviderRegistryTestCase();
}

class RsvpQosForwarderHopByHopRouteDecisionTestCase : public TestCase
{
  public:
    RsvpQosForwarderHopByHopRouteDecisionTestCase()
        : TestCase("hop-by-hop forwarding target should follow route decision when enabled")
    {
    }

  private:
    void DoRun() override
    {
        Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
        forwarder->SetAttribute("RemoteAddress",
                                AddressValue(InetSocketAddress(Ipv4Address("10.0.0.99"), 11000)));

        forwarder->RegisterSessionReceiver(1, Ipv4Address("10.0.0.9"));

        Ptr<StaticRsvpRouteProvider> provider = CreateObject<StaticRsvpRouteProvider>();
        provider->AddRoute(Ipv4Address("10.0.0.9"),
                           Ipv4Address("10.0.0.2"),
                           Ipv4Address("10.0.0.1"),
                           3,
                           7);
        forwarder->SetRouteProvider(provider);
        forwarder->SetHopByHopForwardingEnabled(true);
        forwarder->SetNextHopForwarderPort(9999);

        auto target = forwarder->ResolveForwardTarget(1, true);
        NS_TEST_ASSERT_MSG_EQ(target.usedHopByHop,
                              true,
                              "Hop-by-hop should be attempted when enabled for protected flow");
        NS_TEST_ASSERT_MSG_EQ(target.found,
                              true,
                              "Hop-by-hop target should be resolved for routed session");
        NS_TEST_ASSERT_MSG_EQ(target.nextHop,
                              Ipv4Address("10.0.0.2"),
                              "Next-hop should match route provider decision");
        NS_TEST_ASSERT_MSG_EQ(target.receiverAddress,
                              Ipv4Address("10.0.0.9"),
                              "Receiver address should match registry");
        NS_TEST_ASSERT_MSG_EQ(target.nextHopIsReceiver,
                              false,
                              "Next-hop should be treated as intermediate router");
        NS_TEST_ASSERT_MSG_EQ(target.port, 9999u, "Intermediate next-hop should use forwarder port");
        NS_TEST_ASSERT_MSG_EQ(InetSocketAddress::IsMatchingType(target.address),
                              true,
                              "Resolved target address should be IPv4 socket address");
        InetSocketAddress interHop = InetSocketAddress::ConvertFrom(target.address);
        NS_TEST_ASSERT_MSG_EQ(interHop.GetIpv4(),
                              Ipv4Address("10.0.0.2"),
                              "Intermediate target IP should be next-hop router");
        NS_TEST_ASSERT_MSG_EQ(interHop.GetPort(),
                              9999u,
                              "Intermediate target port should be next-hop forwarder port");

        // Direct receiver route should use protected receiver sink port.
        Ptr<StaticRsvpRouteProvider> directProvider = CreateObject<StaticRsvpRouteProvider>();
        directProvider->AddRoute(Ipv4Address("10.0.0.9"),
                                 Ipv4Address("10.0.0.9"),
                                 Ipv4Address("10.0.0.1"),
                                 4,
                                 1);
        forwarder->SetRouteProvider(directProvider);
        target = forwarder->ResolveForwardTarget(1, true);
        NS_TEST_ASSERT_MSG_EQ(target.found, true, "Direct receiver route should resolve");
        NS_TEST_ASSERT_MSG_EQ(target.nextHopIsReceiver,
                              true,
                              "nextHop==receiver should be marked as receiver direct target");
        NS_TEST_ASSERT_MSG_EQ(target.port,
                              11001u,
                              "Direct receiver target should use protected remote port");
        NS_TEST_ASSERT_MSG_EQ(InetSocketAddress::IsMatchingType(target.address),
                              true,
                              "Direct receiver target should be IPv4 address");
        InetSocketAddress directHop = InetSocketAddress::ConvertFrom(target.address);
        NS_TEST_ASSERT_MSG_EQ(directHop.GetIpv4(),
                              Ipv4Address("10.0.0.9"),
                              "Direct receiver target IP should be receiver");
        NS_TEST_ASSERT_MSG_EQ(directHop.GetPort(),
                              11001u,
                              "Direct receiver target port should be protected sink port");

        // Disable hop-by-hop should fallback to fixed remote target.
        forwarder->SetHopByHopForwardingEnabled(false);
        target = forwarder->ResolveForwardTarget(1, true);
        NS_TEST_ASSERT_MSG_EQ(target.usedHopByHop,
                              false,
                              "Hop-by-hop should not be used when feature is disabled");
        NS_TEST_ASSERT_MSG_EQ(target.found,
                              false,
                              "Fallback fixed target should not be marked as hop-by-hop found");
        NS_TEST_ASSERT_MSG_EQ(InetSocketAddress::IsMatchingType(target.address),
                              true,
                              "Fallback target should be fixed IPv4 remote address");
        InetSocketAddress fallback = InetSocketAddress::ConvertFrom(target.address);
        NS_TEST_ASSERT_MSG_EQ(fallback.GetIpv4(),
                              Ipv4Address("10.0.0.99"),
                              "Fallback should use fixed remote address");
        NS_TEST_ASSERT_MSG_EQ(fallback.GetPort(),
                              11001u,
                              "Fallback protected target should use protected remote port");

        forwarder->UnregisterSessionReceiver(1);
        forwarder->SetRouteProvider(nullptr);
        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpQosForwarderHopByHopRouteDecisionTestCase()
{
    return new RsvpQosForwarderHopByHopRouteDecisionTestCase();
}

} // namespace ns3
