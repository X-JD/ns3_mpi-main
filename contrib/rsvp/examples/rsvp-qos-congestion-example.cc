/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-qos-congestion-example.cc
 * \brief RSVP 应用层 QoS forwarder 基线实验。
 *
 * 实验目的：
 * - 验证简化 RSVP 控制面建立 protected session 后，应用层 token bucket
 *   能将 protected 吞吐限制在预留带宽附近；
 * - 验证 best-effort 在 protected 活跃时仍可获得服务；
 * - 验证 PathTear 后 protected 会话与预留状态释放。
 *
 * 关键边界：
 * - 本例仅验证单 forwarder 应用层原型，不是 QueueDisc/TrafficControl/NetDevice 层 QoS；
 * - 不用于证明完整 RFC 2205 RSVP 或真实路由器 IntServ 调度性能上限。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <iomanip>
#include <iostream>
#include <string>

using namespace ns3;

struct StatsSnapshot
{
    double timeSeconds;
    bool isSessionProtected;
    uint32_t sessionReservedBandwidth;
    uint32_t totalReservedBandwidth;
    double protectedTokensBytes;
    uint32_t protectedBucketSizeBytes;
    uint64_t protectedForwardedBytes;
    uint64_t bestEffortForwardedBytes;
    uint32_t protectedDroppedPackets;
    uint32_t bestEffortDroppedPackets;
    uint64_t protectedReceivedBytes;
    uint64_t bestEffortReceivedBytes;
};

struct DeltaStats
{
    double durationSeconds;
    uint64_t protectedForwardedBytesDelta;
    uint64_t bestEffortForwardedBytesDelta;
    uint64_t protectedReceivedBytesDelta;
    uint64_t bestEffortReceivedBytesDelta;
    uint32_t protectedDroppedPacketsDelta;
    uint32_t bestEffortDroppedPacketsDelta;
    double protectedForwardedKbps;
    double bestEffortForwardedKbps;
    double protectedReceivedKbps;
    double bestEffortReceivedKbps;
};

static StatsSnapshot
CaptureSnapshot(Ptr<RsvpQosForwarder> forwarder,
                uint32_t sessionId,
                Ptr<PacketSink> protectedSink,
                Ptr<PacketSink> bestEffortSink)
{
    StatsSnapshot snapshot;
    snapshot.timeSeconds = Simulator::Now().GetSeconds();
    snapshot.isSessionProtected = forwarder->IsProtectedSession(sessionId);
    snapshot.sessionReservedBandwidth = forwarder->GetReservedBandwidth(sessionId);
    snapshot.totalReservedBandwidth = forwarder->GetTotalReservedBandwidth();
    snapshot.protectedTokensBytes = forwarder->GetProtectedTokensBytes();
    snapshot.protectedBucketSizeBytes = forwarder->GetProtectedBucketSizeBytes();
    snapshot.protectedForwardedBytes = forwarder->GetProtectedForwardedBytes();
    snapshot.bestEffortForwardedBytes = forwarder->GetBestEffortForwardedBytes();
    snapshot.protectedDroppedPackets = forwarder->GetProtectedDroppedPackets();
    snapshot.bestEffortDroppedPackets = forwarder->GetBestEffortDroppedPackets();
    snapshot.protectedReceivedBytes = protectedSink->GetTotalRx();
    snapshot.bestEffortReceivedBytes = bestEffortSink->GetTotalRx();
    return snapshot;
}

static void
PrintSnapshot(const std::string& title, const StatsSnapshot& snapshot, uint32_t sessionId)
{
    std::cout << "=== " << title << " ===" << std::endl;
    std::cout << "Time: " << std::fixed << std::setprecision(3) << snapshot.timeSeconds << "s"
              << std::endl;
    std::cout << "Protected sessions contains session " << sessionId << ": "
              << (snapshot.isSessionProtected ? "true" : "false") << std::endl;
    std::cout << "Session " << sessionId
              << " reserved bandwidth: " << snapshot.sessionReservedBandwidth << std::endl;
    std::cout << "Total reserved bandwidth: " << snapshot.totalReservedBandwidth << " Kbps"
              << std::endl;
    std::cout << "Protected tokens: " << std::fixed << std::setprecision(3)
              << snapshot.protectedTokensBytes << " bytes" << std::endl;
    std::cout << "Protected bucket size: " << snapshot.protectedBucketSizeBytes << " bytes"
              << std::endl;
    std::cout << "Protected forwarded bytes: " << snapshot.protectedForwardedBytes << std::endl;
    std::cout << "Best-effort forwarded bytes: " << snapshot.bestEffortForwardedBytes << std::endl;
    std::cout << "Protected received bytes: " << snapshot.protectedReceivedBytes << std::endl;
    std::cout << "Best-effort received bytes: " << snapshot.bestEffortReceivedBytes << std::endl;
    std::cout << "Protected dropped packets: " << snapshot.protectedDroppedPackets << std::endl;
    std::cout << "Best-effort dropped packets: " << snapshot.bestEffortDroppedPackets << std::endl;
}

static void
CaptureAndPrintSnapshot(const std::string& title,
                        Ptr<RsvpQosForwarder> forwarder,
                        uint32_t sessionId,
                        Ptr<PacketSink> protectedSink,
                        Ptr<PacketSink> bestEffortSink,
                        StatsSnapshot* output)
{
    *output = CaptureSnapshot(forwarder, sessionId, protectedSink, bestEffortSink);
    PrintSnapshot(title, *output, sessionId);
}

static double
ToKbps(uint64_t deltaBytes, double durationSeconds)
{
    if (durationSeconds <= 0.0)
    {
        return 0.0;
    }
    return deltaBytes * 8.0 / durationSeconds / 1000.0;
}

static DeltaStats
ComputeDelta(const StatsSnapshot& from, const StatsSnapshot& to)
{
    DeltaStats delta{};
    delta.durationSeconds = to.timeSeconds - from.timeSeconds;
    delta.protectedForwardedBytesDelta = to.protectedForwardedBytes - from.protectedForwardedBytes;
    delta.bestEffortForwardedBytesDelta = to.bestEffortForwardedBytes - from.bestEffortForwardedBytes;
    delta.protectedReceivedBytesDelta = to.protectedReceivedBytes - from.protectedReceivedBytes;
    delta.bestEffortReceivedBytesDelta = to.bestEffortReceivedBytes - from.bestEffortReceivedBytes;
    delta.protectedDroppedPacketsDelta = to.protectedDroppedPackets - from.protectedDroppedPackets;
    delta.bestEffortDroppedPacketsDelta = to.bestEffortDroppedPackets - from.bestEffortDroppedPackets;
    delta.protectedForwardedKbps = ToKbps(delta.protectedForwardedBytesDelta, delta.durationSeconds);
    delta.bestEffortForwardedKbps = ToKbps(delta.bestEffortForwardedBytesDelta, delta.durationSeconds);
    delta.protectedReceivedKbps = ToKbps(delta.protectedReceivedBytesDelta, delta.durationSeconds);
    delta.bestEffortReceivedKbps = ToKbps(delta.bestEffortReceivedBytesDelta, delta.durationSeconds);
    return delta;
}

static void
PrintDelta(const std::string& title, const DeltaStats& delta)
{
    std::cout << "=== " << title << " ===" << std::endl;
    std::cout << "Duration: " << std::fixed << std::setprecision(3) << delta.durationSeconds << "s"
              << std::endl;
    std::cout << "Protected forwarded bytes delta: " << delta.protectedForwardedBytesDelta
              << std::endl;
    std::cout << "Best-effort forwarded bytes delta: " << delta.bestEffortForwardedBytesDelta
              << std::endl;
    std::cout << "Protected received bytes delta: " << delta.protectedReceivedBytesDelta
              << std::endl;
    std::cout << "Best-effort received bytes delta: " << delta.bestEffortReceivedBytesDelta
              << std::endl;
    std::cout << "Protected dropped packets delta: " << delta.protectedDroppedPacketsDelta
              << std::endl;
    std::cout << "Best-effort dropped packets delta: " << delta.bestEffortDroppedPacketsDelta
              << std::endl;
    std::cout << "Protected forwarded throughput: " << delta.protectedForwardedKbps << " Kbps"
              << std::endl;
    std::cout << "Best-effort forwarded throughput: " << delta.bestEffortForwardedKbps
              << " Kbps" << std::endl;
    std::cout << "Protected received throughput: " << delta.protectedReceivedKbps << " Kbps"
              << std::endl;
    std::cout << "Best-effort received throughput: " << delta.bestEffortReceivedKbps
              << " Kbps" << std::endl;
}

int
main(int argc, char* argv[])
{
    Time::SetResolution(Time::NS);

    const uint16_t forwarderListenPort = 10000;
    const uint16_t bestEffortSinkPort = 11000;
    const uint16_t protectedSinkPort = 11001;
    const uint32_t qosSessionId = 1;
    const uint32_t outputRateKbps = 1000;
    const uint32_t backgroundOfferedKbps = 2000;
    const uint32_t candidateOfferedKbps = 400;
    const uint32_t requestedReservedKbps = 200;

    const Time sinkStart = Seconds(0.0);
    const Time dataStartBackground = Seconds(1.0);
    const Time dataStartCandidate = Seconds(1.5);
    const Time rsvpStart = Seconds(3.0);
    const Time pathTearTime = Seconds(9.0);
    const Time dataStop = Seconds(10.0);
    const Time simStop = Seconds(10.5);

    std::cout << "=== RSVP QoS token bucket experiment ===" << std::endl;
    std::cout << "Topology: Sender -- Router(RsvpQosForwarder) -- Receiver" << std::endl;
    std::cout << "Forwarder output rate: " << outputRateKbps << " Kbps" << std::endl;
    std::cout << "Best-effort sink port: " << bestEffortSinkPort << std::endl;
    std::cout << "Protected sink port: " << protectedSinkPort << std::endl;
    std::cout << "Background offered load: " << backgroundOfferedKbps << " Kbps" << std::endl;
    std::cout << "Candidate QoS offered load: " << candidateOfferedKbps << " Kbps" << std::endl;
    std::cout << "RSVP requested/reserved bandwidth: " << requestedReservedKbps << " Kbps"
              << std::endl;
    std::cout << "Candidate QoS UDP packets are tagged with RsvpFlowTag(session=1)" << std::endl;
    std::cout << "RSVP control starts at 3.0s; PathTear at 9.0s" << std::endl;
    std::cout << "RequestedBandwidth is interpreted as Kbps for data-plane token bucket."
              << std::endl;
    std::cout << "Expected behavior:" << std::endl;
    std::cout << "- Before reservation: tagged QoS packets are best-effort" << std::endl;
    std::cout << "- After reservation: protected throughput should be near reserved bandwidth"
              << std::endl;
    std::cout << "- Best-effort should still receive service when protected tokens are limited"
              << std::endl;
    std::cout << "- After teardown: session 1 should no longer be protected" << std::endl;

    NodeContainer nodes;
    nodes.Create(3);

    Ptr<Node> sender = nodes.Get(0);
    Ptr<Node> router = nodes.Get(1);
    Ptr<Node> receiver = nodes.Get(2);

    PointToPointHelper senderToRouter;
    senderToRouter.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    senderToRouter.SetChannelAttribute("Delay", StringValue("2ms"));

    PointToPointHelper routerToReceiver;
    routerToReceiver.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    routerToReceiver.SetChannelAttribute("Delay", StringValue("5ms"));
    routerToReceiver.SetQueue("ns3::DropTailQueue", "MaxSize", StringValue("100p"));

    NetDeviceContainer dev01 = senderToRouter.Install(sender, router);
    NetDeviceContainer dev12 = routerToReceiver.Install(router, receiver);

    InternetStackHelper stack;
    stack.Install(nodes);

    Ipv4AddressHelper ipv4;
    ipv4.SetBase("10.0.1.0", "255.255.255.0");
    Ipv4InterfaceContainer if01 = ipv4.Assign(dev01);

    ipv4.SetBase("10.0.2.0", "255.255.255.0");
    Ipv4InterfaceContainer if12 = ipv4.Assign(dev12);

    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    const Ipv4Address senderAddress = if01.GetAddress(0);
    const Ipv4Address routerAddress = if01.GetAddress(1);
    const Ipv4Address routerToReceiverAddress = if12.GetAddress(0);
    const Ipv4Address receiverAddress = if12.GetAddress(1);

    PacketSinkHelper bestEffortSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), bestEffortSinkPort)));
    ApplicationContainer bestEffortSinkApps = bestEffortSinkHelper.Install(receiver);
    bestEffortSinkApps.Start(sinkStart);
    bestEffortSinkApps.Stop(simStop);

    PacketSinkHelper protectedSinkHelper(
        "ns3::UdpSocketFactory",
        Address(InetSocketAddress(Ipv4Address::GetAny(), protectedSinkPort)));
    ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(receiver);
    protectedSinkApps.Start(sinkStart);
    protectedSinkApps.Stop(simStop);

    Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
    forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
    forwarder->SetAttribute("RemoteAddress",
                            AddressValue(InetSocketAddress(receiverAddress, bestEffortSinkPort)));
    forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(bestEffortSinkPort));
    forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
    forwarder->SetAttribute("OutputRate", DataRateValue(DataRate("1Mbps")));
    forwarder->SetAttribute("QueueLimitPackets", UintegerValue(20));
    forwarder->SetAttribute("ProtectedBucketSizeBytes", UintegerValue(10000));
    router->AddApplication(forwarder);

    ApplicationContainer forwarderApps(forwarder);
    forwarderApps.Start(sinkStart);
    forwarderApps.Stop(simStop);

    OnOffHelper backgroundFlow("ns3::UdpSocketFactory",
                               Address(InetSocketAddress(routerAddress, forwarderListenPort)));
    backgroundFlow.SetAttribute("DataRate", DataRateValue(DataRate("2Mbps")));
    backgroundFlow.SetAttribute("PacketSize", UintegerValue(1000));
    backgroundFlow.SetAttribute("OnTime", StringValue("ns3::ConstantRandomVariable[Constant=1]"));
    backgroundFlow.SetAttribute("OffTime", StringValue("ns3::ConstantRandomVariable[Constant=0]"));

    ApplicationContainer backgroundApps = backgroundFlow.Install(sender);
    backgroundApps.Start(dataStartBackground);
    backgroundApps.Stop(dataStop);

    Ptr<RsvpTaggedUdpClient> candidateClient = CreateObject<RsvpTaggedUdpClient>();
    candidateClient->SetAttribute("RemoteAddress",
                                  AddressValue(InetSocketAddress(routerAddress, forwarderListenPort)));
    candidateClient->SetAttribute("RemotePort", UintegerValue(forwarderListenPort));
    candidateClient->SetAttribute("PacketSize", UintegerValue(200));
    candidateClient->SetAttribute("DataRate", DataRateValue(DataRate("400Kbps")));
    candidateClient->SetAttribute("SessionId", UintegerValue(qosSessionId));
    candidateClient->SetAttribute("IsReserved", BooleanValue(true));
    sender->AddApplication(candidateClient);

    ApplicationContainer candidateApps(candidateClient);
    candidateApps.Start(dataStartCandidate);
    candidateApps.Stop(dataStop);

    Ptr<RsvpApp> senderRsvp = CreateObject<RsvpApp>();
    senderRsvp->SetRole(RsvpApp::SENDER);
    senderRsvp->SetSessionId(qosSessionId);
    senderRsvp->SetDownstreamAddress(routerAddress);
    senderRsvp->SetReceiverAddress(receiverAddress);

    Ptr<RsvpApp> routerRsvp = CreateObject<RsvpApp>();
    routerRsvp->SetRole(RsvpApp::ROUTER);
    routerRsvp->SetSessionId(qosSessionId);
    routerRsvp->SetUpstreamAddress(senderAddress);
    routerRsvp->SetDownstreamAddress(receiverAddress);
    routerRsvp->SetTotalCapacity(1000);
    routerRsvp->SetQosForwarder(forwarder);

    Ptr<RsvpApp> receiverRsvp = CreateObject<RsvpApp>();
    receiverRsvp->SetRole(RsvpApp::RECEIVER);
    receiverRsvp->SetSessionId(qosSessionId);
    receiverRsvp->SetUpstreamAddress(routerToReceiverAddress);
    receiverRsvp->SetRequestedBandwidth(requestedReservedKbps);

    sender->AddApplication(senderRsvp);
    router->AddApplication(routerRsvp);
    receiver->AddApplication(receiverRsvp);

    ApplicationContainer senderRsvpApps(senderRsvp);
    ApplicationContainer routerRsvpApps(routerRsvp);
    ApplicationContainer receiverRsvpApps(receiverRsvp);

    senderRsvpApps.Start(rsvpStart);
    routerRsvpApps.Start(rsvpStart);
    receiverRsvpApps.Start(rsvpStart);

    senderRsvpApps.Stop(simStop);
    routerRsvpApps.Stop(simStop);
    receiverRsvpApps.Stop(simStop);

    Ptr<PacketSink> bestEffortSink = DynamicCast<PacketSink>(bestEffortSinkApps.Get(0));
    Ptr<PacketSink> protectedSink = DynamicCast<PacketSink>(protectedSinkApps.Get(0));

    StatsSnapshot snapshotA{};
    StatsSnapshot snapshotB{};
    StatsSnapshot snapshotD{};

    Simulator::Schedule(Seconds(8.8), &RsvpApp::SetPathRefreshEnabled, senderRsvp, false);
    Simulator::Schedule(pathTearTime,
                        static_cast<void (RsvpApp::*)()>(&RsvpApp::SendPathTear),
                        senderRsvp);

    Simulator::Schedule(Seconds(2.5),
                        &CaptureAndPrintSnapshot,
                        std::string("Snapshot A: before RSVP reservation"),
                        forwarder,
                        qosSessionId,
                        protectedSink,
                        bestEffortSink,
                        &snapshotA);
    Simulator::Schedule(Seconds(5.0),
                        &CaptureAndPrintSnapshot,
                        std::string("Snapshot B: after RSVP reservation"),
                        forwarder,
                        qosSessionId,
                        protectedSink,
                        bestEffortSink,
                        &snapshotB);
    Simulator::Schedule(Seconds(9.6),
                        &CaptureAndPrintSnapshot,
                        std::string("Snapshot D: after teardown/release"),
                        forwarder,
                        qosSessionId,
                        protectedSink,
                        bestEffortSink,
                        &snapshotD);

    Simulator::Stop(simStop);
    Simulator::Run();

    StatsSnapshot baseline{};
    baseline.timeSeconds = dataStartBackground.GetSeconds();

    StatsSnapshot finalSnapshot =
        CaptureSnapshot(forwarder, qosSessionId, protectedSink, bestEffortSink);

    const DeltaStats deltaA = ComputeDelta(baseline, snapshotA);
    const DeltaStats deltaAB = ComputeDelta(snapshotA, snapshotB);
    const DeltaStats deltaBD = ComputeDelta(snapshotB, snapshotD);
    const DeltaStats deltaDFinal = ComputeDelta(snapshotD, finalSnapshot);

    PrintDelta("Delta: data start -> Snapshot A", deltaA);
    PrintDelta("Delta: Snapshot A -> Snapshot B", deltaAB);
    PrintDelta("Delta: Snapshot B -> Snapshot D", deltaBD);
    PrintDelta("Delta: Snapshot D -> Final", deltaDFinal);

    std::cout << "=== Token bucket check: after reservation ===" << std::endl;
    std::cout << "Reserved bandwidth target: " << std::fixed << std::setprecision(3)
              << static_cast<double>(requestedReservedKbps) << " Kbps" << std::endl;
    std::cout << "Candidate QoS offered load: " << std::fixed << std::setprecision(3)
              << static_cast<double>(candidateOfferedKbps) << " Kbps" << std::endl;
    std::cout << "Protected received throughput: " << deltaAB.protectedReceivedKbps << " Kbps"
              << std::endl;
    std::cout << "Protected forwarded throughput: " << deltaAB.protectedForwardedKbps << " Kbps"
              << std::endl;

    const double lowerBoundKbps = requestedReservedKbps * 0.5;
    const double upperBoundKbps = requestedReservedKbps * 1.5;
    const bool protectedNearReserved =
        deltaAB.protectedForwardedKbps >= lowerBoundKbps &&
        deltaAB.protectedForwardedKbps <= upperBoundKbps;

    std::cout << (protectedNearReserved ? "PASS" : "WARN")
              << ": protected throughput "
              << (protectedNearReserved ? "is limited near reserved bandwidth"
                                        : "is far from reserved bandwidth")
              << std::endl;

    std::cout << "Best-effort received throughput: " << deltaAB.bestEffortReceivedKbps
              << " Kbps" << std::endl;
    std::cout << "Best-effort forwarded throughput: " << deltaAB.bestEffortForwardedKbps
              << " Kbps" << std::endl;
    const bool bestEffortStillServed =
        deltaAB.bestEffortReceivedKbps > 0.0 && deltaAB.bestEffortForwardedKbps > 0.0;
    std::cout << (bestEffortStillServed ? "PASS" : "WARN")
              << ": best-effort "
              << (bestEffortStillServed ? "still receives service while protected flow is active"
                                        : "does not receive service while protected flow is active")
              << std::endl;

    std::cout << "=== Teardown check ===" << std::endl;
    std::cout << "Protected sessions contains session " << qosSessionId << ": "
              << (snapshotD.isSessionProtected ? "true" : "false") << std::endl;
    std::cout << "Session " << qosSessionId
              << " reserved bandwidth: " << snapshotD.sessionReservedBandwidth << std::endl;
    const bool teardownClearedProtection =
        !snapshotD.isSessionProtected && snapshotD.sessionReservedBandwidth == 0;
    std::cout << (teardownClearedProtection ? "PASS" : "WARN")
              << ": "
              << (teardownClearedProtection
                      ? "teardown removed session 1 from protected set"
                      : "session 1 is still protected after teardown")
              << std::endl;

    std::cout << "=== Final RSVP QoS data-plane statistics ===" << std::endl;
    std::cout << "Protected sessions contains session " << qosSessionId << ": "
              << (finalSnapshot.isSessionProtected ? "true" : "false") << std::endl;
    std::cout << "Session " << qosSessionId
              << " reserved bandwidth: " << finalSnapshot.sessionReservedBandwidth << std::endl;
    std::cout << "Total reserved bandwidth: " << finalSnapshot.totalReservedBandwidth << " Kbps"
              << std::endl;
    std::cout << "Protected tokens: " << std::fixed << std::setprecision(3)
              << finalSnapshot.protectedTokensBytes << " bytes" << std::endl;
    std::cout << "Protected bucket size: " << finalSnapshot.protectedBucketSizeBytes << " bytes"
              << std::endl;
    std::cout << "Protected received bytes: " << finalSnapshot.protectedReceivedBytes << std::endl;
    std::cout << "Best-effort received bytes: " << finalSnapshot.bestEffortReceivedBytes
              << std::endl;
    std::cout << "Receiver total received bytes: "
              << (finalSnapshot.protectedReceivedBytes + finalSnapshot.bestEffortReceivedBytes)
              << std::endl;
    std::cout << "Protected forwarded bytes: " << finalSnapshot.protectedForwardedBytes
              << std::endl;
    std::cout << "Best-effort forwarded bytes: " << finalSnapshot.bestEffortForwardedBytes
              << std::endl;
    std::cout << "Protected dropped packets: " << finalSnapshot.protectedDroppedPackets
              << std::endl;
    std::cout << "Best-effort dropped packets: " << finalSnapshot.bestEffortDroppedPackets
              << std::endl;

    Simulator::Destroy();
    return 0;
}
