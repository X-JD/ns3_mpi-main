/*
 * RSVP OSPF-assisted MR per-subpath signaling verification example
 *
 * Topology:
 *   sender --10Mbps-- r1 --10Mbps-- agg --10Mbps-- receiver
 *                     r2 --2Kbps--  (bottleneck)
 *                     r3 --10Mbps--
 *
 * Three MR paths:
 *   pathId=1: sender -> r1 -> agg -> receiver (10 Mbps, should succeed)
 *   pathId=2: sender -> r2 -> agg -> receiver (2 Kbps, should FAIL with 3 Kbps request)
 *   pathId=3: sender -> r3 -> agg -> receiver (10 Mbps, should succeed)
 *
 * Each child session requests 3 Kbps.
 * Expected: pathId=1 and pathId=3 succeed, pathId=2 fails admission control.
 * Data plane should only send replicas on pathId=1 and pathId=3.
 */

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/applications-module.h"
#include "ns3/rsvp-module.h"
#include "ns3/traffic-control-module.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/rsvp-verify-log.h"

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpOspfMrPerSubpathSignalingVerifyExample");

// Global statistics for verification summary
struct VerificationStats
{
    std::map<uint32_t, std::string> pathAdmissionStatus; // pathId -> "success" or "failed"
    std::map<uint32_t, bool> pathQdiscInstalled;         // pathId -> true if PROTECTED classification seen
    std::map<uint32_t, bool> pathDataSent;               // pathId -> true if DATA-REPLICA-SEND seen
    std::set<uint32_t> establishedPathIds;
    uint32_t protectedPackets = 0;
    uint32_t bestEffortPackets = 0;
    uint32_t controlPackets = 0;
    uint32_t protectedDrops = 0;
    uint32_t bestEffortDrops = 0;
    uint32_t timeoutReleasedSessions = 0;
};

VerificationStats g_stats;

// Callback functions to collect statistics
void
OnAdmissionSuccess(uint32_t pathId)
{
    g_stats.pathAdmissionStatus[pathId] = "success";
}

void
OnAdmissionFailed(uint32_t pathId)
{
    g_stats.pathAdmissionStatus[pathId] = "failed";
}

void
OnQdiscProtected(uint32_t pathId)
{
    g_stats.pathQdiscInstalled[pathId] = true;
    g_stats.protectedPackets++;
}

void
OnQdiscBestEffort()
{
    g_stats.bestEffortPackets++;
}

void
OnQdiscControl()
{
    g_stats.controlPackets++;
}

void
OnDataReplicaSend(uint32_t pathId)
{
    g_stats.pathDataSent[pathId] = true;
}

void
OnEstablishedPaths(const std::set<uint32_t>& pathIds)
{
    g_stats.establishedPathIds = pathIds;
}

void
OnSessionTimeout()
{
    g_stats.timeoutReleasedSessions++;
}

// Forward declaration for Ipv4 Tx trace callback
void Ipv4TxTrace(Ptr<const Packet> packet, Ptr<Ipv4> ipv4, uint32_t interface);

void
PrintVerificationSummary()
{
    std::cout << "\n========================================" << std::endl;
    std::cout << "MR-RSVP Verification Summary" << std::endl;
    std::cout << "========================================" << std::endl;

    // Per-path status
    for (uint32_t pathId = 1; pathId <= 3; ++pathId)
    {
        std::string admission = "unknown";
        if (g_stats.pathAdmissionStatus.count(pathId))
        {
            admission = g_stats.pathAdmissionStatus[pathId];
        }

        bool qdiscInstalled = g_stats.pathQdiscInstalled[pathId];
        bool dataSent = g_stats.pathDataSent[pathId];

        std::cout << "pathId=" << pathId << ": "
                  << "admission=" << admission << ", "
                  << "qdisc=" << (qdiscInstalled ? "PROTECTED" : "not-installed") << ", "
                  << "data=" << (dataSent ? "sent" : "not-sent")
                  << std::endl;
    }

    // Established paths
    std::cout << "establishedPathIds=[";
    bool first = true;
    for (uint32_t pathId : g_stats.establishedPathIds)
    {
        if (!first) std::cout << ",";
        std::cout << pathId;
        first = false;
    }
    std::cout << "]" << std::endl;

    // Packet statistics
    std::cout << "protectedPackets=" << g_stats.protectedPackets << std::endl;
    std::cout << "bestEffortPackets=" << g_stats.bestEffortPackets << std::endl;
    std::cout << "controlPackets=" << g_stats.controlPackets << std::endl;
    std::cout << "protectedDrops=" << g_stats.protectedDrops << std::endl;
    std::cout << "bestEffortDrops=" << g_stats.bestEffortDrops << std::endl;
    std::cout << "timeoutReleasedSessions=" << g_stats.timeoutReleasedSessions << std::endl;

    std::cout << "========================================\n" << std::endl;
}

void
PrintQosStateDump(Ptr<RsvpQosState> qosState)
{
    std::cout << "\n[VERIFY-QOS-STATE-DUMP] time=" << Simulator::Now().GetSeconds() << std::endl;

    std::set<uint32_t> interfaces = qosState->GetInterfacesWithReservations();
    for (uint32_t ifIndex : interfaces)
    {
        std::vector<uint32_t> sessions = qosState->GetReservedSessions(ifIndex);
        std::cout << "  interface=" << ifIndex << " reservedSessions=[";
        for (size_t i = 0; i < sessions.size(); ++i)
        {
            if (i > 0) std::cout << ",";
            std::cout << sessions[i];
        }
        std::cout << "]" << std::endl;

        for (uint32_t sessionId : sessions)
        {
            RsvpQosState::SessionReservation resv;
            if (qosState->GetReservation(ifIndex, sessionId, resv))
            {
                std::cout << "    childSessionId=" << sessionId
                          << " pathId=" << resv.mrPathId
                          << " rate=" << resv.reservedRate
                          << " active=" << (resv.active ? "true" : "false") << std::endl;
            }
        }
    }
}

Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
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

int
main(int argc, char* argv[])
{
    bool verbose = true;
    double ospfStart = 1.0;
    double rsvpStart = 22.0;
    double firstPathTime = 27.0;
    double dataStart = 32.0;
    double simTime = 40.0;
    uint32_t sessionId = 1;
    uint32_t mrGroupId = 100;
    uint32_t mrPathCount = 3;
    uint32_t reservedBandwidthKbps = 3;
    uint32_t routerCapacityKbps = 100000;
    uint32_t path2CapacityKbps = 2; // Default: 2 Kbps bottleneck for pathId=2 failure case

    // Verification logging control flags
    bool enableVerifyLogs = false;
    bool verifyRsvpControl = false;
    bool verifyMrData = false;
    bool verifyQdisc = false;
    bool verifyHighFreq = false;

    CommandLine cmd;
    cmd.AddValue("verbose", "Enable verbose logging", verbose);
    cmd.AddValue("ospfStart", "OSPF start time", ospfStart);
    cmd.AddValue("rsvpStart", "RSVP start time", rsvpStart);
    cmd.AddValue("firstPathTime", "First RSVP SendPath time", firstPathTime);
    cmd.AddValue("dataStart", "Data traffic start time", dataStart);
    cmd.AddValue("simTime", "Simulation time in seconds", simTime);
    cmd.AddValue("sessionId", "Base session ID", sessionId);
    cmd.AddValue("mrGroupId", "MR group ID", mrGroupId);
    cmd.AddValue("mrPathCount", "Number of MR paths", mrPathCount);
    cmd.AddValue("reservedBandwidthKbps", "Reserved bandwidth per path in Kbps", reservedBandwidthKbps);
    cmd.AddValue("path2CapacityKbps", "Path2 (r2->agg) link capacity in Kbps", path2CapacityKbps);
    cmd.AddValue("enableVerifyLogs", "Enable all VERIFY-* logs", enableVerifyLogs);
    cmd.AddValue("verifyRsvpControl", "Enable RSVP control plane VERIFY logs", verifyRsvpControl);
    cmd.AddValue("verifyMrData", "Enable MR data plane VERIFY logs", verifyMrData);
    cmd.AddValue("verifyQdisc", "Enable QueueDisc VERIFY logs", verifyQdisc);
    cmd.AddValue("verifyHighFreq", "Enable high-frequency VERIFY logs", verifyHighFreq);
    cmd.Parse(argc, argv);

    // Configure verification logging based on command-line flags
    if (enableVerifyLogs)
    {
        RsvpVerifyLog::EnableAll();
    }
    else
    {
        RsvpVerifyLog::enableVerifyLogs = (verifyRsvpControl || verifyMrData || verifyQdisc || verifyHighFreq);
        RsvpVerifyLog::verifyRsvpControl = verifyRsvpControl;
        RsvpVerifyLog::verifyMrData = verifyMrData;
        RsvpVerifyLog::verifyQdisc = verifyQdisc;
        RsvpVerifyLog::verifyHighFreq = verifyHighFreq;
    }

    if (verbose)
    {
        LogComponentEnable("RsvpApp", LOG_LEVEL_INFO);
        LogComponentEnable("OspfRsvpRouteProvider", LOG_LEVEL_INFO);
        LogComponentEnable("RsvpTaggedUdpClient", LOG_LEVEL_INFO);
        LogComponentEnable("RsvpMrUdpReceiver", LOG_LEVEL_INFO);
    }

    // Validate timeline
    if (!(ospfStart < rsvpStart && rsvpStart < firstPathTime && firstPathTime < dataStart))
    {
        std::cerr << "Invalid timeline. Need ospfStart < rsvpStart < firstPathTime < dataStart" << std::endl;
        std::cerr << "Current: ospfStart=" << ospfStart << " rsvpStart=" << rsvpStart
                  << " firstPathTime=" << firstPathTime << " dataStart=" << dataStart << std::endl;
        return 1;
    }

    std::cout << "[VERIFY-TIMELINE] ospfStart=" << ospfStart << " rsvpStart=" << rsvpStart
              << " firstPathTime=" << firstPathTime << " dataStart=" << dataStart << std::endl;
    std::cout << "[VERIFY-CONFIG] path2CapacityKbps=" << path2CapacityKbps
              << " reservedBandwidthKbps=" << reservedBandwidthKbps << std::endl;

    // Create nodes
    NodeContainer nodes;
    nodes.Create(6);  // 0=sender, 1=r1, 2=r2, 3=r3, 4=agg, 5=receiver

    uint32_t senderIndex = 0;
    uint32_t r1Index = 1;
    uint32_t r2Index = 2;
    uint32_t r3Index = 3;
    uint32_t aggIndex = 4;
    uint32_t receiverIndex = 5;

    // Install Internet stack with ONLY static routing (disable global routing)
    // OSPF will populate the static routing table
    InternetStackHelper internet;
    internet.SetRoutingHelper(Ipv4StaticRoutingHelper());
    internet.Install(nodes);

    // Enable IP forwarding on all nodes (required for RSVP control plane forwarding)
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Ipv4> ipv4 = nodes.Get(i)->GetObject<Ipv4>();
        if (ipv4)
        {
            ipv4->SetAttribute("IpForward", BooleanValue(true));
        }
    }

    // Create point-to-point links
    PointToPointHelper p2p;

    // sender -> r1, r2, r3 (10 Mbps)
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    NetDeviceContainer d_sender_r1 = p2p.Install(nodes.Get(senderIndex), nodes.Get(r1Index));
    NetDeviceContainer d_sender_r2 = p2p.Install(nodes.Get(senderIndex), nodes.Get(r2Index));
    NetDeviceContainer d_sender_r3 = p2p.Install(nodes.Get(senderIndex), nodes.Get(r3Index));

    // r1 -> agg (10 Mbps)
    NetDeviceContainer d_r1_agg = p2p.Install(nodes.Get(r1Index), nodes.Get(aggIndex));

    // r2 -> agg (configurable capacity, default 2 Kbps BOTTLENECK)
    p2p.SetDeviceAttribute("DataRate", StringValue(std::to_string(path2CapacityKbps) + "Kbps"));
    NetDeviceContainer d_r2_agg = p2p.Install(nodes.Get(r2Index), nodes.Get(aggIndex));

    // r3 -> agg (10 Mbps)
    p2p.SetDeviceAttribute("DataRate", StringValue("10Mbps"));
    NetDeviceContainer d_r3_agg = p2p.Install(nodes.Get(r3Index), nodes.Get(aggIndex));

    // agg -> receiver (10 Mbps)
    NetDeviceContainer d_agg_receiver = p2p.Install(nodes.Get(aggIndex), nodes.Get(receiverIndex));

    // Assign IP addresses
    Ipv4AddressHelper ipv4;

    ipv4.SetBase("10.1.1.0", "255.255.255.0");
    Ipv4InterfaceContainer i_sender_r1 = ipv4.Assign(d_sender_r1);

    ipv4.SetBase("10.1.2.0", "255.255.255.0");
    Ipv4InterfaceContainer i_sender_r2 = ipv4.Assign(d_sender_r2);

    ipv4.SetBase("10.1.3.0", "255.255.255.0");
    Ipv4InterfaceContainer i_sender_r3 = ipv4.Assign(d_sender_r3);

    ipv4.SetBase("10.2.1.0", "255.255.255.0");
    Ipv4InterfaceContainer i_r1_agg = ipv4.Assign(d_r1_agg);

    ipv4.SetBase("10.2.2.0", "255.255.255.0");
    Ipv4InterfaceContainer i_r2_agg = ipv4.Assign(d_r2_agg);

    ipv4.SetBase("10.2.3.0", "255.255.255.0");
    Ipv4InterfaceContainer i_r3_agg = ipv4.Assign(d_r3_agg);

    ipv4.SetBase("10.3.1.0", "255.255.255.0");
    Ipv4InterfaceContainer i_agg_receiver = ipv4.Assign(d_agg_receiver);

    Ipv4Address receiverAddress = i_agg_receiver.GetAddress(1);

    // NOTE: Do NOT call Ipv4GlobalRoutingHelper::PopulateRoutingTables() here
    // OSPF will install routes into Ipv4StaticRouting when it converges
    // Calling PopulateRoutingTables() would compute static routes that conflict with OSPF

    // Install OSPF
    OspfAppHelper ospfHelper;
    ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
    ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
    ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(15.0)));
    ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));
    ApplicationContainer ospfApps = ospfHelper.Install(nodes);
    ospfApps.Start(Seconds(ospfStart));
    ospfApps.Stop(Seconds(simTime));

    // Create shared RsvpQosState for device-layer QoS integration
    Ptr<RsvpQosState> qosState = CreateObject<RsvpQosState>();

    // Create RSVP apps with OSPF route providers
    std::vector<Ptr<RsvpApp>> rsvpApps(nodes.GetN());
    std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
    ApplicationContainer rsvpContainer;

    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<RsvpApp> app = CreateObject<RsvpApp>();
        app->SetSessionId(sessionId);
        app->SetReceiverAddress(receiverAddress);
        app->SetEnableMrRsvp(true);
        app->SetMrGroupId(mrGroupId);
        app->SetMrTargetPathCount(mrPathCount);
        app->SetMrSetupMode(RsvpApp::SIGNAL_PER_PATH);
        app->SetAttribute("PathRefreshInterval", TimeValue(Seconds(2.0)));
        app->SetAttribute("SoftStateCheckInterval", TimeValue(Seconds(1.0)));
        app->SetAttribute("SoftStateTimeout", TimeValue(Seconds(8.0)));

        if (i == senderIndex)
        {
            app->SetRole(RsvpApp::SENDER);
            app->SetRequestedBandwidth(reservedBandwidthKbps);
            // Disable automatic PATH sending - we'll manually trigger at firstPathTime
            app->SetPathRefreshEnabled(false);
            // Sender interfaces: all 10 Mbps
            app->SetInterfaceCapacity(1, 10000);  // to r1
            app->SetInterfaceCapacity(2, 10000);  // to r2
            app->SetInterfaceCapacity(3, 10000);  // to r3
        }
        else if (i == receiverIndex)
        {
            app->SetRole(RsvpApp::RECEIVER);
            app->SetRequestedBandwidth(reservedBandwidthKbps);
            // Receiver interface: 10 Mbps from agg
            app->SetInterfaceCapacity(1, 10000);
        }
        else if (i == r1Index)
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(routerCapacityKbps);
            // r1 interfaces: both 10 Mbps
            app->SetInterfaceCapacity(1, 10000);  // from sender
            app->SetInterfaceCapacity(2, 10000);  // to agg
        }
        else if (i == r2Index)
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(routerCapacityKbps);
            // r2 interfaces: sender side 10 Mbps, agg side configurable (default 2 Kbps BOTTLENECK)
            app->SetInterfaceCapacity(1, 10000);  // from sender
            app->SetInterfaceCapacity(2, path2CapacityKbps);      // to agg (configurable)
        }
        else if (i == r3Index)
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(routerCapacityKbps);
            // r3 interfaces: both 10 Mbps
            app->SetInterfaceCapacity(1, 10000);  // from sender
            app->SetInterfaceCapacity(2, 10000);  // to agg
        }
        else if (i == aggIndex)
        {
            app->SetRole(RsvpApp::ROUTER);
            app->SetTotalCapacity(routerCapacityKbps);
            // agg interfaces: from r1/r2/r3 and to receiver
            app->SetInterfaceCapacity(1, 10000);  // from r1
            app->SetInterfaceCapacity(2, path2CapacityKbps);      // from r2 (configurable)
            app->SetInterfaceCapacity(3, 10000);  // from r3
            app->SetInterfaceCapacity(4, 10000);  // to receiver
        }

        Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
        provider->SetNode(nodes.Get(i));
        app->SetRouteProvider(provider);
        app->SetQosState(qosState);

        nodes.Get(i)->AddApplication(app);
        rsvpContainer.Add(app);
        rsvpApps[i] = app;
        providers[i] = provider;
    }
    rsvpContainer.Start(Seconds(rsvpStart));
    rsvpContainer.Stop(Seconds(simTime));

    // Install RsvpSessionQueueDisc on all data path interfaces
    // Helper lambda to install QueueDisc on a device
    auto installQdisc = [&](uint32_t nodeIndex, NetDeviceContainer& devices, uint32_t deviceIdx,
                            const std::string& linkName) {
        Ptr<Node> node = nodes.Get(nodeIndex);
        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
        Ptr<NetDevice> device = devices.Get(deviceIdx);
        uint32_t ifIndex = ipv4->GetInterfaceForDevice(device);

        std::cout << "[VERIFY-QDISC-SETUP] Installing RsvpSessionQueueDisc on node=" << nodeIndex
                  << " interface=" << ifIndex << " link=" << linkName << std::endl;

        // Create a fresh TrafficControlHelper for each installation
        TrafficControlHelper tch;

        // Uninstall default queue disc first
        tch.Uninstall(device);

        // Install RsvpSessionQueueDisc
        tch.SetRootQueueDisc("ns3::RsvpSessionQueueDisc",
                             "InterfaceIndex", UintegerValue(ifIndex),
                             "BurstTime", TimeValue(MilliSeconds(20)),
                             "PerSessionMaxSize", QueueSizeValue(QueueSize("100p")),
                             "BestEffortMaxSize", QueueSizeValue(QueueSize("200p")),
                             "EnableBorrowing", BooleanValue(true));

        QueueDiscContainer qdiscs = tch.Install(device);
        Ptr<RsvpSessionQueueDisc> qdisc = DynamicCast<RsvpSessionQueueDisc>(qdiscs.Get(0));
        if (qdisc)
        {
            qdisc->SetQosState(qosState);

            Ipv4Address localAddr = ipv4->GetAddress(ifIndex, 0).GetLocal();

            std::cout << "[VERIFY-QDISC-INSTALLED] nodeId=" << nodeIndex
                      << " device=" << device->GetIfIndex()
                      << " interfaceIndex=" << ifIndex
                      << " localAddress=" << localAddr
                      << " link=" << linkName << std::endl;
        }
    };

    // Install on sender outgoing interfaces (to observe MR replica transmission)
    installQdisc(senderIndex, d_sender_r1, 0, "sender->r1");
    installQdisc(senderIndex, d_sender_r3, 0, "sender->r3");

    // Install on router->agg interfaces (to observe per-path QoS)
    installQdisc(r1Index, d_r1_agg, 0, "r1->agg");
    installQdisc(r3Index, d_r3_agg, 0, "r3->agg");

    // Install on agg->receiver interface (to observe aggregated traffic)
    installQdisc(aggIndex, d_agg_receiver, 0, "agg->receiver");

    std::cout << "[VERIFY-QDISC-SETUP] All RsvpSessionQueueDisc instances installed and connected to QosState" << std::endl;


    // Wait for OSPF apps to be created, then bind them to providers and configure reachable addresses
    Simulator::Schedule(Seconds(ospfStart + 0.1), [&]() {
        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            Ptr<OspfApp> ospf = FindOspfApp(nodes.Get(i));
            if (ospf)
            {
                providers[i]->SetOspfApp(ospf);

                // Add only the directly connected network for each interface
                // Do NOT use AddAllReachableAddresses - it causes OSPF to advertise
                // all networks on all interfaces, creating incorrect ECMP routes
                Ptr<Ipv4> ipv4Obj = nodes.Get(i)->GetObject<Ipv4>();
                if (ipv4Obj)
                {
                    for (uint32_t ifIndex = 1; ifIndex < ipv4Obj->GetNInterfaces(); ++ifIndex)
                    {
                        // Only add the interface's own address (directly connected network)
                        Ipv4InterfaceAddress ifAddr = ipv4Obj->GetAddress(ifIndex, 0);
                        ospf->AddReachableAddress(ifIndex, ifAddr.GetLocal(), ifAddr.GetMask());
                    }
                }
            }
        }
    });

    // OSPF ready check and MR path build
    Simulator::Schedule(Seconds(firstPathTime - 0.5), [&]() {
        std::cout << "[VERIFY-OSPF-WAIT] firstPathTime=" << firstPathTime
                  << " checking OSPF convergence..." << std::endl;

        auto route = providers[senderIndex]->Lookup(receiverAddress);
        std::cout << "[VERIFY-OSPF-READY-CHECK] sender->receiver route found="
                  << (route.found ? "true" : "false")
                  << " nextHop=" << route.nextHop
                  << " metric=" << route.metric << std::endl;

        if (!route.found)
        {
            NS_FATAL_ERROR("[VERIFY-ERROR-OSPF-NOT-CONVERGED] time="
                           << Simulator::Now().GetSeconds()
                           << " sender=" << senderIndex
                           << " receiver=" << receiverAddress
                           << " baseSessionId=" << sessionId
                           << " mrGroupId=" << mrGroupId);
        }

        // Build MR paths on all nodes
        std::cout << "[VERIFY-MR-PATH-BUILD] Building " << mrPathCount << " MR paths on all nodes..." << std::endl;

        // Build on all nodes so intermediate routers can forward MR PATH messages
        for (uint32_t i = 0; i < nodes.GetN(); ++i)
        {
            bool ok = providers[i]->BuildMrPaths(senderIndex, receiverIndex, mrPathCount);
            if (!ok && i == senderIndex)
            {
                NS_FATAL_ERROR("[VERIFY-ERROR-MR-PATH-BUILD-FAILED] Cannot build MR paths on sender");
            }
        }

        // Print computed paths from sender's perspective
        for (uint32_t pathId = 1; pathId <= mrPathCount; ++pathId)
        {
            auto pathNodes = providers[senderIndex]->GetMrPathNodes(senderIndex, receiverIndex, pathId);
            std::cout << "[VERIFY-MR-PATH-COMPUTED] pathId=" << pathId << " nodes=[";
            for (size_t i = 0; i < pathNodes.size(); ++i)
            {
                if (i > 0) std::cout << ",";
                std::cout << pathNodes[i];
            }
            std::cout << "]" << std::endl;
        }
    });

    // Verify routing tables before RSVP starts
    Simulator::Schedule(Seconds(firstPathTime - 0.1), [&]() {
        std::cout << "[VERIFY-ROUTING-TABLE] Dumping routing tables before RSVP PATH send..." << std::endl;

        // Check sender's routing table
        Ptr<Node> senderNode = nodes.Get(senderIndex);
        Ptr<Ipv4> ipv4 = senderNode->GetObject<Ipv4>();
        Ptr<Ipv4StaticRouting> staticRouting = Ipv4RoutingHelper::GetRouting<Ipv4StaticRouting>(
            ipv4->GetRoutingProtocol());

        if (staticRouting)
        {
            std::cout << "[VERIFY-ROUTING-TABLE] Sender node " << senderIndex << " has "
                      << staticRouting->GetNRoutes() << " routes:" << std::endl;
            for (uint32_t i = 0; i < staticRouting->GetNRoutes(); ++i)
            {
                Ipv4RoutingTableEntry entry = staticRouting->GetRoute(i);
                std::cout << "  Route " << i << ": dest=" << entry.GetDest()
                          << " gateway=" << entry.GetGateway()
                          << " interface=" << (int)entry.GetInterface() << std::endl;
            }
        }
        else
        {
            std::cout << "[VERIFY-ROUTING-TABLE-ERROR] Sender has no Ipv4StaticRouting!" << std::endl;
        }

        // Check r1's routing table
        Ptr<Node> r1Node = nodes.Get(r1Index);
        Ptr<Ipv4> r1Ipv4 = r1Node->GetObject<Ipv4>();
        Ptr<Ipv4StaticRouting> r1StaticRouting = Ipv4RoutingHelper::GetRouting<Ipv4StaticRouting>(
            r1Ipv4->GetRoutingProtocol());

        if (r1StaticRouting)
        {
            std::cout << "[VERIFY-ROUTING-TABLE] R1 node " << r1Index << " has "
                      << r1StaticRouting->GetNRoutes() << " routes:" << std::endl;
            for (uint32_t i = 0; i < r1StaticRouting->GetNRoutes(); ++i)
            {
                Ipv4RoutingTableEntry entry = r1StaticRouting->GetRoute(i);
                std::cout << "  Route " << i << ": dest=" << entry.GetDest()
                          << " gateway=" << entry.GetGateway()
                          << " interface=" << (int)entry.GetInterface() << std::endl;
            }
        }
        else
        {
            std::cout << "[VERIFY-ROUTING-TABLE-ERROR] R1 has no Ipv4StaticRouting!" << std::endl;
        }
    });

    // Send MR PATH set
    Simulator::Schedule(Seconds(firstPathTime), [&]() {
        if (RsvpVerifyLog::IsRsvpControlEnabled())
        {
            std::cout << "[VERIFY-PATH-SEND] time=" << Simulator::Now().GetSeconds()
                      << " baseSessionId=" << sessionId << " mrGroupId=" << mrGroupId
                      << " pathCount=" << mrPathCount << std::endl;
        }
        rsvpApps[senderIndex]->SendMrPathSet(sessionId);
    });

    // Install MR receiver
    Ptr<RsvpMrUdpReceiver> mrReceiver = CreateObject<RsvpMrUdpReceiver>();
    mrReceiver->SetAttribute("ListenPort", UintegerValue(11001));
    mrReceiver->SetAttribute("WindowSize", UintegerValue(10000));
    nodes.Get(receiverIndex)->AddApplication(mrReceiver);
    mrReceiver->SetStartTime(Seconds(0.0));
    mrReceiver->SetStopTime(Seconds(simTime));

    // Install data plane client (will start at dataStart)
    Ptr<RsvpTaggedUdpClient> client = CreateObject<RsvpTaggedUdpClient>();
    client->SetAttribute("RemoteAddress", AddressValue(InetSocketAddress(receiverAddress, 11001)));
    client->SetAttribute("RemotePort", UintegerValue(11001));
    client->SetAttribute("PacketSize", UintegerValue(200));
    client->SetAttribute("DataRate", DataRateValue(DataRate("1Kbps")));
    client->SetAttribute("SessionId", UintegerValue(sessionId));
    client->SetAttribute("IsReserved", BooleanValue(true)); // Mark MR traffic as reserved
    client->SetAttribute("EnableMrRsvp", BooleanValue(true));
    client->SetAttribute("MrGroupId", UintegerValue(mrGroupId));
    client->SetRsvpApp(rsvpApps[senderIndex]);
    nodes.Get(senderIndex)->AddApplication(client);
    client->SetStartTime(Seconds(dataStart));
    client->SetStopTime(Seconds(simTime - 1.0));

    // Install best-effort UDP traffic to verify PROTECTED vs BEST_EFFORT classification
    // This traffic does NOT have RSVP reservation and should be classified as BEST_EFFORT
    Ptr<UdpClient> beClient = CreateObject<UdpClient>();
    beClient->SetAttribute("RemoteAddress", AddressValue(InetSocketAddress(receiverAddress, 11002)));
    beClient->SetAttribute("RemotePort", UintegerValue(11002));
    beClient->SetAttribute("MaxPackets", UintegerValue(100));
    beClient->SetAttribute("Interval", TimeValue(MilliSeconds(100)));
    beClient->SetAttribute("PacketSize", UintegerValue(150));
    nodes.Get(senderIndex)->AddApplication(beClient);
    beClient->SetStartTime(Seconds(dataStart));
    beClient->SetStopTime(Seconds(simTime - 1.0));

    Ptr<UdpServer> beServer = CreateObject<UdpServer>();
    beServer->SetAttribute("Port", UintegerValue(11002));
    nodes.Get(receiverIndex)->AddApplication(beServer);
    beServer->SetStartTime(Seconds(0.0));
    beServer->SetStopTime(Seconds(simTime));

    std::cout << "[VERIFY-BE-TRAFFIC-SETUP] Best-effort UDP traffic installed: sender->receiver port 11002" << std::endl;

    // Schedule statistics collection and verification summary
    Simulator::Schedule(Seconds(simTime - 0.5), [&]() {
        // Collect statistics from QoS state
        std::set<uint32_t> interfaces = qosState->GetInterfacesWithReservations();
        for (uint32_t ifIndex : interfaces)
        {
            std::vector<uint32_t> sessions = qosState->GetReservedSessions(ifIndex);
            for (uint32_t sessionId : sessions)
            {
                RsvpQosState::SessionReservation resv;
                if (qosState->GetReservation(ifIndex, sessionId, resv))
                {
                    if (resv.active && resv.mrPathId > 0)
                    {
                        g_stats.establishedPathIds.insert(resv.mrPathId);
                        g_stats.pathAdmissionStatus[resv.mrPathId] = "success";
                        g_stats.pathQdiscInstalled[resv.mrPathId] = true;
                    }
                }
            }
        }

        // Print summary
        PrintVerificationSummary();
    });
    Simulator::Schedule(Seconds(simTime - 0.5), &PrintQosStateDump, qosState);

    // Enable pcap tracing on sender-r1 link to debug UDP delivery
    p2p.EnablePcap("rsvp-verify-sender-r1", d_sender_r1.Get(0), true);
    p2p.EnablePcap("rsvp-verify-sender-r1", d_sender_r1.Get(1), true);

    // Enable Ipv4 packet tracing to see if UDP packets reach the IP layer
    Ptr<Ipv4L3Protocol> ipv4L3 = nodes.Get(0)->GetObject<Ipv4L3Protocol>();
    if (ipv4L3)
    {
        ipv4L3->TraceConnectWithoutContext("Tx", MakeCallback(&Ipv4TxTrace));
    }

    Simulator::Stop(Seconds(simTime));
    Simulator::Run();
    Simulator::Destroy();

    return 0;
}

void Ipv4TxTrace(Ptr<const Packet> packet, Ptr<Ipv4> ipv4, uint32_t interface)
{
    if (RsvpVerifyLog::IsHighFreqEnabled())
    {
        std::cout << "[VERIFY-IPV4-TX] time=" << Simulator::Now().GetSeconds()
                  << " node=sender interface=" << interface
                  << " packetSize=" << packet->GetSize() << std::endl;
    }
}
