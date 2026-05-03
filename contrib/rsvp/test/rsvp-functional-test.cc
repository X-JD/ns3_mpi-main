/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-functional-test.cc
 * \brief RSVP 控制面功能测试（简化模型）。
 *
 * 本文件覆盖 PATH/RESV 建立、admission reject、timeout/tear 清理、
 * 多会话状态隔离等核心控制面行为。
 *
 * \note 这些测试用于验证当前简化实现的机制正确性，不等价于 RFC 2205
 * 完整协议一致性认证。
 */

#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-header.h"
#include "ns3/socket.h"
#include "ns3/simulator.h"
#include "ns3/test.h"
#include "ns3/udp-socket-factory.h"

#include <vector>

namespace ns3
{

namespace
{

std::vector<uint8_t>
SerializeRsvpHeader(const RsvpHeader& header)
{
    Ptr<Packet> packet = Create<Packet>();
    packet->AddHeader(header);
    std::vector<uint8_t> bytes(packet->GetSize(), 0);
    packet->CopyData(bytes.data(), bytes.size());
    return bytes;
}

void
SendRawRsvpBytes(Ptr<Node> sender, Ipv4Address destination, const std::vector<uint8_t>& bytes)
{
    Ptr<Socket> socket = Socket::CreateSocket(sender, UdpSocketFactory::GetTypeId());
    socket->Bind();
    Ptr<Packet> packet = Create<Packet>(bytes.data(), bytes.size());
    socket->SendTo(packet, 0, InetSocketAddress(destination, 5000));
    socket->Close();
}

} // namespace

class RsvpSingleSessionSuccessTestCase : public TestCase
{
  public:
    RsvpSingleSessionSuccessTestCase()
        : TestCase("single session reservation should be established successfully")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.1.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.1.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.0));

        Simulator::Stop(Seconds(4.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(routerApp->HasPathState(1), true, "Router should have PathState");
        NS_TEST_ASSERT_MSG_EQ(routerApp->HasResvState(1), true, "Router should have ResvState");
        NS_TEST_ASSERT_MSG_EQ(routerApp->GetReservedCapacity(),
                              3u,
                              "Router reserved capacity should be 3");
        NS_TEST_ASSERT_MSG_EQ(senderApp->HasEstablishedReservation(1),
                              true,
                              "Sender should establish reservation");
        NS_TEST_ASSERT_MSG_EQ(receiverApp->HasReceivedResvErr(1),
                              false,
                              "Receiver should not receive ResvErr");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpSingleSessionSuccessTestCase()
{
    return new RsvpSingleSessionSuccessTestCase();
}

class RsvpAdmissionRejectTestCase : public TestCase
{
  public:
    RsvpAdmissionRejectTestCase()
        : TestCase("single session reservation should be rejected and trigger ResvErr")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.2.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.2.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(6);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.0));

        Simulator::Stop(Seconds(4.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(routerApp->GetReservedCapacity(),
                              0u,
                              "Router reserved capacity should stay 0");
        NS_TEST_ASSERT_MSG_EQ(receiverApp->HasReceivedResvErr(1),
                              true,
                              "Receiver should receive ResvErr");
        NS_TEST_ASSERT_MSG_EQ(senderApp->HasEstablishedReservation(1),
                              false,
                              "Sender should not establish reservation");
        NS_TEST_ASSERT_MSG_EQ(routerApp->HasResvState(1),
                              false,
                              "Router should not create ResvState on rejected reservation");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpAdmissionRejectTestCase()
{
    return new RsvpAdmissionRejectTestCase();
}

class RsvpReleaseAndReestablishTestCase : public TestCase
{
  public:
    RsvpReleaseAndReestablishTestCase()
        : TestCase("single session reservation should be released on timeout and re-established")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.3.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.3.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(8.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(8.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(8.0));

        bool phase1Established = false;
        bool phase2Released = false;
        bool phase3Reestablished = false;

        Simulator::Schedule(
            Seconds(2.0),
            [&phase1Established, senderApp, routerApp]() {
                phase1Established = senderApp->HasEstablishedReservation(1) &&
                                    routerApp->HasResvState(1) &&
                                    (routerApp->GetReservedCapacity() == 3u);
            });

        Simulator::Schedule(Seconds(2.2), [senderApp]() { senderApp->SetPathRefreshEnabled(false); });

        Simulator::Schedule(
            Seconds(5.4),
            [&phase2Released, routerApp]() {
                phase2Released = !routerApp->HasResvState(1) && (routerApp->GetReservedCapacity() == 0u);
            });

        Simulator::Schedule(Seconds(5.6), [senderApp]() { senderApp->SetPathRefreshEnabled(true); });

        Simulator::Schedule(
            Seconds(7.2),
            [&phase3Reestablished, senderApp, routerApp]() {
                phase3Reestablished = senderApp->HasEstablishedReservation(1) &&
                                      routerApp->HasResvState(1) &&
                                      (routerApp->GetReservedCapacity() == 3u);
            });

        Simulator::Stop(Seconds(8.2));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Established,
                              true,
                              "Phase 1 should establish reservation with reserved capacity 3");
        NS_TEST_ASSERT_MSG_EQ(phase2Released,
                              true,
                              "Phase 2 should release reservation and return reserved capacity to 0");
        NS_TEST_ASSERT_MSG_EQ(phase3Reestablished,
                              true,
                              "Phase 3 should re-establish reservation with reserved capacity 3");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpReleaseAndReestablishTestCase()
{
    return new RsvpReleaseAndReestablishTestCase();
}

class RsvpMultiSessionCompetitionTestCase : public TestCase
{
  public:
    RsvpMultiSessionCompetitionTestCase()
        : TestCase("multi session competition should reject then accept after release")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(4);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiverA = nodes.Get(2);
        Ptr<Node> receiverB = nodes.Get(3);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverADevices = pointToPoint.Install(router, receiverA);
        NetDeviceContainer routerReceiverBDevices = pointToPoint.Install(router, receiverB);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.4.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.4.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverAIfs = ipv4.Assign(routerReceiverADevices);
        ipv4.SetBase("10.4.3.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverBIfs = ipv4.Assign(routerReceiverBDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverAIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(8.5));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverAIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(8.5));

        Ptr<RsvpApp> receiverAApp = CreateObject<RsvpApp>();
        receiverAApp->SetRole(RsvpApp::RECEIVER);
        receiverAApp->SetSessionId(1);
        receiverAApp->SetUpstreamAddress(routerReceiverAIfs.GetAddress(0));
        receiverAApp->SetRequestedBandwidth(3);
        receiverA->AddApplication(receiverAApp);
        receiverAApp->SetStartTime(Seconds(0.0));
        receiverAApp->SetStopTime(Seconds(8.5));

        Ptr<RsvpApp> receiverBApp = CreateObject<RsvpApp>();
        receiverBApp->SetRole(RsvpApp::RECEIVER);
        receiverBApp->SetSessionId(2);
        receiverBApp->SetUpstreamAddress(routerReceiverBIfs.GetAddress(0));
        receiverBApp->SetRequestedBandwidth(4);
        receiverB->AddApplication(receiverBApp);
        receiverBApp->SetStartTime(Seconds(0.0));
        receiverBApp->SetStopTime(Seconds(8.5));

        bool phase1Established = false;
        bool phase2Rejected = false;
        bool phase3Released = false;
        bool phase4Established = false;

        Simulator::Schedule(
            Seconds(2.0),
            [&phase1Established, senderApp, routerApp]() {
                phase1Established = senderApp->HasEstablishedReservation(1) &&
                                    routerApp->HasResvState(1) &&
                                    (routerApp->GetReservedCapacity() == 3u);
            });

        Simulator::Schedule(
            Seconds(2.5),
            [senderApp, routerApp, routerReceiverBIfs]() {
                senderApp->SetSessionId(2);
                senderApp->SetReceiverAddress(routerReceiverBIfs.GetAddress(1));
                routerApp->SetDownstreamAddress(routerReceiverBIfs.GetAddress(1));
            });

        Simulator::Schedule(
            Seconds(4.0),
            [&phase2Rejected, senderApp, routerApp, receiverBApp]() {
                phase2Rejected = receiverBApp->HasReceivedResvErr(2) &&
                                 !senderApp->HasEstablishedReservation(2) &&
                                 (routerApp->GetReservedCapacity() == 3u);
            });

        Simulator::Schedule(Seconds(4.2), [senderApp]() { senderApp->SetPathRefreshEnabled(false); });

        Simulator::Schedule(
            Seconds(5.8),
            [&phase3Released, routerApp]() {
                phase3Released =
                    !routerApp->HasResvState(1) && (routerApp->GetReservedCapacity() == 0u);
            });

        Simulator::Schedule(Seconds(6.0), [senderApp]() { senderApp->SetPathRefreshEnabled(true); });

        Simulator::Schedule(
            Seconds(7.8),
            [&phase4Established, senderApp, routerApp]() {
                phase4Established = senderApp->HasEstablishedReservation(2) &&
                                    routerApp->HasResvState(2) &&
                                    (routerApp->GetReservedCapacity() == 4u);
            });

        Simulator::Stop(Seconds(8.8));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Established,
                              true,
                              "Phase 1 should establish session 1 reservation with capacity 3");
        NS_TEST_ASSERT_MSG_EQ(phase2Rejected,
                              true,
                              "Phase 2 should reject session 2 and keep reserved capacity at 3");
        NS_TEST_ASSERT_MSG_EQ(phase3Released,
                              true,
                              "Phase 3 should release session 1 and return reserved capacity to 0");
        NS_TEST_ASSERT_MSG_EQ(phase4Established,
                              true,
                              "Phase 4 should establish session 2 with reserved capacity 4");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpMultiSessionCompetitionTestCase()
{
    return new RsvpMultiSessionCompetitionTestCase();
}

class RsvpResvTearTestCase : public TestCase
{
  public:
    RsvpResvTearTestCase()
        : TestCase("ResvTear should remove reservation state and release capacity immediately")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.5.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.5.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(3.5));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(3.5));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(3.5));

        bool phase1Established = false;
        bool phase2TornDown = false;

        Simulator::Schedule(
            Seconds(1.5),
            [&phase1Established, senderApp, routerApp]() {
                phase1Established = senderApp->HasEstablishedReservation(1) &&
                                    routerApp->HasResvState(1) &&
                                    (routerApp->GetReservedCapacity() == 3u);
            });

        Simulator::Schedule(Seconds(1.6), [senderApp]() { senderApp->SetPathRefreshEnabled(false); });
        Simulator::Schedule(Seconds(1.7), [receiverApp]() { receiverApp->SendResvTear(); });

        Simulator::Schedule(
            Seconds(2.2),
            [&phase2TornDown, senderApp, routerApp]() {
                phase2TornDown = !routerApp->HasResvState(1) &&
                                 (routerApp->GetReservedCapacity() == 0u) &&
                                 !senderApp->HasResvState(1);
            });

        Simulator::Stop(Seconds(3.6));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Established,
                              true,
                              "Reservation should be established before ResvTear");
        NS_TEST_ASSERT_MSG_EQ(phase2TornDown,
                              true,
                              "ResvTear should remove reservation and release capacity immediately");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpResvTearTestCase()
{
    return new RsvpResvTearTestCase();
}

class RsvpPathTearTestCase : public TestCase
{
  public:
    RsvpPathTearTestCase()
        : TestCase("PathTear should remove path and reservation state immediately")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.6.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.6.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(3.5));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(3.5));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(3.5));

        bool phase1Established = false;
        bool phase2TornDown = false;

        Simulator::Schedule(
            Seconds(1.5),
            [&phase1Established, senderApp, routerApp]() {
                phase1Established = senderApp->HasEstablishedReservation(1) &&
                                    routerApp->HasPathState(1) &&
                                    routerApp->HasResvState(1) &&
                                    (routerApp->GetReservedCapacity() == 3u);
            });

        Simulator::Schedule(Seconds(1.6), [senderApp]() { senderApp->SetPathRefreshEnabled(false); });
        Simulator::Schedule(Seconds(1.7), [senderApp]() { senderApp->SendPathTear(); });

        Simulator::Schedule(
            Seconds(2.2),
            [&phase2TornDown, routerApp]() {
                phase2TornDown = !routerApp->HasPathState(1) && !routerApp->HasResvState(1) &&
                                 (routerApp->GetReservedCapacity() == 0u);
            });

        Simulator::Stop(Seconds(3.6));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Established,
                              true,
                              "Reservation should be established before PathTear");
        NS_TEST_ASSERT_MSG_EQ(phase2TornDown,
                              true,
                              "PathTear should clear path/reservation state and release capacity");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpPathTearTestCase()
{
    return new RsvpPathTearTestCase();
}

class RsvpReceiverAbandonReservationTestCase : public TestCase
{
  public:
    RsvpReceiverAbandonReservationTestCase()
        : TestCase(
              "receiver-triggered reservation abandon should send ResvTear and release capacity")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.7.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.7.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.0));

        bool phase1Established = false;
        bool phase2Abandoned = false;

        Simulator::Schedule(
            Seconds(1.8),
            [&phase1Established, senderApp, routerApp]() {
                phase1Established = senderApp->HasEstablishedReservation(1) &&
                                    routerApp->HasResvState(1) &&
                                    (routerApp->GetReservedCapacity() == 3u);
            });

        Simulator::Schedule(Seconds(1.9), [senderApp]() { senderApp->SetPathRefreshEnabled(false); });
        Simulator::Schedule(
            Seconds(2.0),
            [receiverApp]() {
                receiverApp->TriggerResvTear(1);
            });

        Simulator::Schedule(
            Seconds(2.5),
            [&phase2Abandoned, senderApp, routerApp]() {
                phase2Abandoned = !routerApp->HasResvState(1) &&
                                  (routerApp->GetReservedCapacity() == 0u) &&
                                  !senderApp->HasEstablishedReservation(1);
            });

        Simulator::Stop(Seconds(4.1));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Established,
                              true,
                              "Reservation should be established before receiver abandons");
        NS_TEST_ASSERT_MSG_EQ(phase2Abandoned,
                              true,
                              "Receiver abandon should trigger immediate ResvTear release");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpReceiverAbandonReservationTestCase()
{
    return new RsvpReceiverAbandonReservationTestCase();
}

class RsvpRejectDrivenAutoTeardownTestCase : public TestCase
{
  public:
    RsvpRejectDrivenAutoTeardownTestCase()
        : TestCase("first admission reject should trigger receiver auto teardown")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.8.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.8.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(6);
        receiverApp->SetAttribute("AutoTeardownOnReject", BooleanValue(true));
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.0));

        bool phase1Rejected = false;
        bool phase2AutoTeardown = false;

        Simulator::Schedule(
            Seconds(1.6),
            [&phase1Rejected, senderApp, routerApp, receiverApp]() {
                phase1Rejected = receiverApp->HasReceivedResvErr(1) &&
                                 !senderApp->HasEstablishedReservation(1) &&
                                 !routerApp->HasResvState(1) &&
                                 (routerApp->GetReservedCapacity() == 0u);
            });

        Simulator::Schedule(
            Seconds(2.3),
            [&phase2AutoTeardown, senderApp, routerApp, receiverApp]() {
                phase2AutoTeardown = receiverApp->HasTriggeredAutoTeardown(1) &&
                                     !senderApp->HasEstablishedReservation(1) &&
                                     !routerApp->HasResvState(1) &&
                                     (routerApp->GetReservedCapacity() == 0u);
            });

        Simulator::Stop(Seconds(4.1));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(phase1Rejected,
                              true,
                              "Reject phase should be observed without successful reservation");
        NS_TEST_ASSERT_MSG_EQ(phase2AutoTeardown,
                              true,
                              "Receiver should auto-trigger teardown after first reject");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpRejectDrivenAutoTeardownTestCase()
{
    return new RsvpRejectDrivenAutoTeardownTestCase();
}

class RsvpPathErrReceiveBasicTestCase : public TestCase
{
  public:
    RsvpPathErrReceiveBasicTestCase()
        : TestCase("PathErr receive should record ERROR_SPEC fields")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(2);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("1ms"));
        NetDeviceContainer devices = pointToPoint.Install(sender, router);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.10.1.0", "255.255.255.0");
        Ipv4InterfaceContainer interfaces = ipv4.Assign(devices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.0));
        senderApp->SetStopTime(Seconds(1.5));

        RsvpHeader pathErr;
        pathErr.SetMessageType(RsvpHeader::PATH_ERR);
        pathErr.SetSessionId(9001);
        pathErr.SetSender(interfaces.GetAddress(0));
        pathErr.SetReceiver(Ipv4Address("10.10.9.9"));
        pathErr.SetRequestedBandwidth(777);
        pathErr.SetErrorCode(RsvpHeader::UNKNOWN_OBJECT_CLASS);
        pathErr.SetErrorValue(static_cast<uint16_t>((2u << 8) | 55u));
        pathErr.SetErrorNodeAddress(interfaces.GetAddress(1));
        pathErr.SetErrorFlags(0);
        const std::vector<uint8_t> bytes = SerializeRsvpHeader(pathErr);

        Simulator::Schedule(Seconds(0.2),
                            &SendRawRsvpBytes,
                            router,
                            interfaces.GetAddress(0),
                            bytes);

        Simulator::Stop(Seconds(1.6));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(senderApp->GetPathErrCount(), 1u, "Sender should record one PathErr");
        NS_TEST_ASSERT_MSG_EQ(senderApp->GetLastPathErrSessionId(),
                              9001u,
                              "PathErr sessionId should be recorded");
        NS_TEST_ASSERT_MSG_EQ(senderApp->GetLastPathErrCode(),
                              static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CLASS),
                              "PathErr error code mismatch");
        NS_TEST_ASSERT_MSG_EQ(senderApp->GetLastPathErrValue(),
                              static_cast<uint16_t>((2u << 8) | 55u),
                              "PathErr error value mismatch");
        NS_TEST_ASSERT_MSG_EQ(senderApp->GetLastPathErrNode(),
                              interfaces.GetAddress(1),
                              "PathErr error node mismatch");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpPathErrReceiveBasicTestCase()
{
    return new RsvpPathErrReceiveBasicTestCase();
}

class RsvpPathErrDoesNotMutateStateTestCase : public TestCase
{
  public:
    RsvpPathErrDoesNotMutateStateTestCase()
        : TestCase("PathErr receive should not mutate existing Path or Resv state")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(3);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);
        Ptr<Node> receiver = nodes.Get(2);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("2ms"));

        NetDeviceContainer senderRouterDevices = pointToPoint.Install(sender, router);
        NetDeviceContainer routerReceiverDevices = pointToPoint.Install(router, receiver);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.13.1.0", "255.255.255.0");
        Ipv4InterfaceContainer senderRouterIfs = ipv4.Assign(senderRouterDevices);
        ipv4.SetBase("10.13.2.0", "255.255.255.0");
        Ipv4InterfaceContainer routerReceiverIfs = ipv4.Assign(routerReceiverDevices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        senderApp->SetSessionId(1);
        senderApp->SetDownstreamAddress(senderRouterIfs.GetAddress(1));
        senderApp->SetReceiverAddress(routerReceiverIfs.GetAddress(1));
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.1));
        senderApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        routerApp->SetSessionId(1);
        routerApp->SetUpstreamAddress(senderRouterIfs.GetAddress(0));
        routerApp->SetDownstreamAddress(routerReceiverIfs.GetAddress(1));
        routerApp->SetTotalCapacity(5);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(4.0));

        Ptr<RsvpApp> receiverApp = CreateObject<RsvpApp>();
        receiverApp->SetRole(RsvpApp::RECEIVER);
        receiverApp->SetSessionId(1);
        receiverApp->SetUpstreamAddress(routerReceiverIfs.GetAddress(0));
        receiverApp->SetRequestedBandwidth(3);
        receiver->AddApplication(receiverApp);
        receiverApp->SetStartTime(Seconds(0.0));
        receiverApp->SetStopTime(Seconds(4.0));

        bool establishedBeforePathErr = false;
        bool stateStableAfterPathErr = false;

        Simulator::Schedule(
            Seconds(1.6),
            [&establishedBeforePathErr, senderApp, routerApp]() {
                establishedBeforePathErr = senderApp->HasEstablishedReservation(1) &&
                                           routerApp->HasPathState(1) &&
                                           routerApp->HasResvState(1);
            });

        Simulator::Schedule(
            Seconds(1.8),
            [router, senderRouterIfs, routerReceiverIfs]() {
                RsvpHeader pathErr;
                pathErr.SetMessageType(RsvpHeader::PATH_ERR);
                pathErr.SetSessionId(1);
                pathErr.SetSender(senderRouterIfs.GetAddress(0));
                pathErr.SetReceiver(routerReceiverIfs.GetAddress(1));
                pathErr.SetRequestedBandwidth(3);
                pathErr.SetErrorCode(RsvpHeader::UNKNOWN_OBJECT_CTYPE);
                pathErr.SetErrorValue(static_cast<uint16_t>((1u << 8) | 99u));
                pathErr.SetErrorNodeAddress(senderRouterIfs.GetAddress(1));
                pathErr.SetErrorFlags(0);
                const std::vector<uint8_t> bytes = SerializeRsvpHeader(pathErr);
                SendRawRsvpBytes(router, senderRouterIfs.GetAddress(0), bytes);
            });

        Simulator::Schedule(
            Seconds(2.4),
            [&stateStableAfterPathErr, senderApp, routerApp]() {
                stateStableAfterPathErr = senderApp->HasEstablishedReservation(1) &&
                                          routerApp->HasPathState(1) &&
                                          routerApp->HasResvState(1) &&
                                          (senderApp->GetPathErrCount() > 0) &&
                                          (senderApp->GetLastPathErrCode() ==
                                           static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CTYPE)) &&
                                          (senderApp->GetLastPathErrValue() ==
                                           static_cast<uint16_t>((1u << 8) | 99u));
            });

        Simulator::Stop(Seconds(4.1));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(establishedBeforePathErr,
                              true,
                              "Reservation should be established before injecting PathErr");
        NS_TEST_ASSERT_MSG_EQ(stateStableAfterPathErr,
                              true,
                              "PathErr should be recorded but must not delete Path/Resv state");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpPathErrDoesNotMutateStateTestCase()
{
    return new RsvpPathErrDoesNotMutateStateTestCase();
}

class RsvpMalformedPathTriggersPathErrTestCase : public TestCase
{
  public:
    RsvpMalformedPathTriggersPathErrTestCase()
        : TestCase("malformed PATH with unknown class(00) should trigger simplified PathErr feedback")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(2);

        Ptr<Node> sender = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("1ms"));
        NetDeviceContainer devices = pointToPoint.Install(sender, router);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.11.1.0", "255.255.255.0");
        Ipv4InterfaceContainer interfaces = ipv4.Assign(devices);

        Ptr<RsvpApp> senderApp = CreateObject<RsvpApp>();
        senderApp->SetRole(RsvpApp::SENDER);
        sender->AddApplication(senderApp);
        senderApp->SetStartTime(Seconds(0.0));
        senderApp->SetStopTime(Seconds(1.0));

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(1.0));

        RsvpHeader path;
        path.SetMessageType(RsvpHeader::PATH);
        path.SetSessionId(1001);
        path.SetSender(interfaces.GetAddress(0));
        path.SetReceiver(interfaces.GetAddress(1));
        path.SetRequestedBandwidth(300);
        std::vector<uint8_t> bytes = SerializeRsvpHeader(path);
        const bool hasPathMutationOffset = bytes.size() > 30;
        NS_TEST_ASSERT_MSG_EQ(hasPathMutationOffset, true, "PATH bytes too short for mutation");

        // PATH object order: SESSION, private-session-id, RSVP_HOP, ...
        // Mutate RSVP_HOP class 3 -> 2 (unknown class with high bits 00), should be rejected with code 13.
        bytes[30] = 2;

        Simulator::Schedule(Seconds(0.1),
                            &SendRawRsvpBytes,
                            sender,
                            interfaces.GetAddress(1),
                            bytes);

        Simulator::Stop(Seconds(1.1));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(routerApp->HasPathState(1001),
                              false,
                              "Malformed PATH must not enter normal PathState");
        const bool hasPathErrFeedback = routerApp->GetParseErrorPathErrSentCount() > 0;
        NS_TEST_ASSERT_MSG_EQ(hasPathErrFeedback,
                              true,
                              "Router should send/attempt simplified PathErr feedback");
        NS_TEST_ASSERT_MSG_EQ(routerApp->GetParseErrorResvErrSentCount(),
                              0u,
                              "Malformed PATH should not trigger ResvErr feedback");
        const bool senderReceivedPathErr = senderApp->GetPathErrCount() > 0;
        NS_TEST_ASSERT_MSG_EQ(senderReceivedPathErr,
                              true,
                              "Sender should record parse-error generated PathErr");
        NS_TEST_ASSERT_MSG_EQ(senderApp->GetLastPathErrCode(),
                              static_cast<uint8_t>(RsvpHeader::UNKNOWN_OBJECT_CLASS),
                              "PathErr error code should be Unknown object class");
        NS_TEST_ASSERT_MSG_EQ(senderApp->GetLastPathErrValue(),
                              static_cast<uint16_t>((2u << 8) | 1u),
                              "PathErr error value should map (class<<8)|ctype");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpMalformedPathTriggersPathErrTestCase()
{
    return new RsvpMalformedPathTriggersPathErrTestCase();
}

class RsvpMalformedResvTriggersResvErrTestCase : public TestCase
{
  public:
    RsvpMalformedResvTriggersResvErrTestCase()
        : TestCase(
              "malformed RESV with known class unknown ctype should trigger simplified ResvErr feedback")
    {
    }

  private:
    void DoRun() override
    {
        NodeContainer nodes;
        nodes.Create(2);

        Ptr<Node> receiver = nodes.Get(0);
        Ptr<Node> router = nodes.Get(1);

        PointToPointHelper pointToPoint;
        pointToPoint.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
        pointToPoint.SetChannelAttribute("Delay", StringValue("1ms"));
        NetDeviceContainer devices = pointToPoint.Install(receiver, router);

        InternetStackHelper internet;
        internet.Install(nodes);

        Ipv4AddressHelper ipv4;
        ipv4.SetBase("10.12.1.0", "255.255.255.0");
        Ipv4InterfaceContainer interfaces = ipv4.Assign(devices);

        Ptr<RsvpApp> routerApp = CreateObject<RsvpApp>();
        routerApp->SetRole(RsvpApp::ROUTER);
        router->AddApplication(routerApp);
        routerApp->SetStartTime(Seconds(0.0));
        routerApp->SetStopTime(Seconds(1.0));

        RsvpHeader resv;
        resv.SetMessageType(RsvpHeader::RESV);
        resv.SetSessionId(2002);
        resv.SetSender(interfaces.GetAddress(0));
        resv.SetReceiver(interfaces.GetAddress(1));
        resv.SetRequestedBandwidth(400);
        std::vector<uint8_t> bytes = SerializeRsvpHeader(resv);
        const bool hasResvMutationOffset = bytes.size() > 51;
        NS_TEST_ASSERT_MSG_EQ(hasResvMutationOffset, true, "RESV bytes too short for mutation");

        // RESV object order: SESSION, private-session-id, RSVP_HOP, TIME_VALUES, STYLE, ...
        // Mutate STYLE ctype 1 -> 99, should be rejected with code 14.
        bytes[51] = 99;

        Simulator::Schedule(Seconds(0.1),
                            &SendRawRsvpBytes,
                            receiver,
                            interfaces.GetAddress(1),
                            bytes);

        Simulator::Stop(Seconds(1.1));
        Simulator::Run();

        NS_TEST_ASSERT_MSG_EQ(routerApp->HasResvState(2002),
                              false,
                              "Malformed RESV must not enter normal reservation/admission path");
        const bool hasResvErrFeedback = routerApp->GetParseErrorResvErrSentCount() > 0;
        NS_TEST_ASSERT_MSG_EQ(hasResvErrFeedback,
                              true,
                              "Router should send/attempt simplified ResvErr feedback");
        NS_TEST_ASSERT_MSG_EQ(routerApp->GetParseErrorPathErrSentCount(),
                              0u,
                              "Malformed RESV should not trigger PathErr feedback");

        Simulator::Destroy();
    }
};

TestCase*
CreateRsvpMalformedResvTriggersResvErrTestCase()
{
    return new RsvpMalformedResvTriggersResvErrTestCase();
}

} // namespace ns3
