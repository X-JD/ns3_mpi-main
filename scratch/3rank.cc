// /* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
// /*
//  * MPI test for GSLChannel / GSLNetDevice (ns-3.40+ compatible):
//  *   - 3 nodes, each assigned to a different MPI SystemId (rank)
//  *   - Two subnets: n0<->n1 (10.0.0.0/24), n1<->n2 (10.0.1.0/24)
//  *   - UDP echo: client on n0, server on n2 (traffic routes across n1)
//  *
//  * Notes:
//  * 1) Your GSLNetDevice::GetBroadcast() throws, so ARP broadcast must be avoided.
//  *    This script pre-populates ARP caches (MarkAlive) for the two links.
//  * 2) In ns-3.40+, Node doesn't have SetSystemId(); set the "SystemId" attribute instead.
//  */

//  #include "ns3/core-module.h"
//  #include "ns3/network-module.h"
//  #include "ns3/internet-module.h"
//  #include "ns3/applications-module.h"
//  #include "ns3/mobility-module.h"
 
//  #ifdef NS3_MPI
//  #include "ns3/mpi-interface.h"
//  #endif
 
//  // Adjust these includes to your actual module names/paths.
//  #include "ns3/gsl-channel.h"
//  #include "ns3/gsl-net-device.h"
 
//  #include "ns3/arp-cache.h"
//  #include "ns3/ipv4-l3-protocol.h"
//  #include "ns3/ipv4-interface.h"
//  #include "ns3/ipv4-header.h"
 
//  using namespace ns3;
 
//  NS_LOG_COMPONENT_DEFINE ("GslMpi3RankTest");
 
//  /**
//   * Pre-populate one ARP entry on a given node/interface.
//   * For ns-3.40+, ArpCache::Entry::MarkWaitReply(...) expects a payload pair, so we simply
//   * mark the entry alive directly (unicast resolution becomes immediate).
//   */
//  static void
//  SetArpEntry (Ptr<Node> node,
//               uint32_t ipv4InterfaceIndex,
//               Ipv4Address ip,
//               Mac48Address mac)
//  {
//    Ptr<Ipv4L3Protocol> ipv4 = node->GetObject<Ipv4L3Protocol> ();
//    NS_ABORT_MSG_IF (!ipv4, "Missing Ipv4L3Protocol on node");
 
//    Ptr<Ipv4Interface> iface = ipv4->GetInterface (ipv4InterfaceIndex);
//    NS_ABORT_MSG_IF (!iface, "Invalid IPv4 interface index");
 
//    Ptr<ArpCache> arp = iface->GetArpCache ();
//    if (arp == nullptr)
//      {
//        arp = CreateObject<ArpCache> ();
//        arp->SetAliveTimeout (Seconds (24 * 3600));
//        iface->SetArpCache (arp);
//      }
 
//    ArpCache::Entry * entry = arp->Lookup (ip);
//    if (entry == nullptr)
//      {
//        entry = arp->Add (ip);
//      }
 
//    // ns-3.40+: Entry::MarkAlive() asserts the entry is in WAIT_REPLY state.
//    // For a "static" pre-populated cache entry, we can transition it via MarkWaitReply()
//    // using a harmless placeholder payload, then MarkAlive().
//    Ptr<Packet> placeholder = Create<Packet> (0);
//    Ipv4Header hdr; // default header; not used for real transmission in this test
//    entry->MarkWaitReply (std::make_pair (placeholder, hdr));
//    entry->MarkAlive (mac);
//  }
 
//  int
//  main (int argc, char *argv[])
//  {
//    bool verbose = true;
//    double simStopSeconds = 12.0;
 
//  #ifdef NS3_MPI
//    MpiInterface::Enable (&argc, &argv);
//    GlobalValue::Bind ("SimulatorImplementationType",
//                       StringValue ("ns3::DistributedSimulatorImpl"));
//  #else
//    NS_FATAL_ERROR ("This test requires NS3_MPI (configure/build ns-3 with MPI enabled).");
//  #endif
 
//    CommandLine cmd (__FILE__);
//    cmd.AddValue ("verbose", "Enable application/device/channel logging", verbose);
//    cmd.AddValue ("stop", "Simulation stop time (s)", simStopSeconds);
//    cmd.Parse (argc, argv);
 
//    if (verbose)
//      {
//        LogComponentEnable ("GslMpi3RankTest", LOG_LEVEL_INFO);
//        LogComponentEnable ("GSLChannel", LOG_LEVEL_INFO);
//        LogComponentEnable ("GSLNetDevice", LOG_LEVEL_INFO);
//        LogComponentEnable ("UdpEchoClientApplication", LOG_LEVEL_INFO);
//        LogComponentEnable ("UdpEchoServerApplication", LOG_LEVEL_INFO);
//      }
 
//    const uint32_t rank = MpiInterface::GetSystemId ();
//    const uint32_t size = MpiInterface::GetSize ();
//    NS_LOG_INFO ("MPI rank=" << rank << " size=" << size);
//    NS_ABORT_MSG_IF (size < 3, "Run with at least 3 ranks: mpirun -np 3 ...");
 
//    NodeContainer nodes;
//    nodes.Create (3);
 
//    // ns-3.40+: assign nodes to ranks using the "SystemId" attribute.
//    nodes.Get (0)->SetAttribute ("SystemId", UintegerValue (0));
//    nodes.Get (1)->SetAttribute ("SystemId", UintegerValue (1));
//    nodes.Get (2)->SetAttribute ("SystemId", UintegerValue (2));
 
//    // Mobility is required because GSLChannel computes delay from distance.
//    MobilityHelper mobility;
//    mobility.SetMobilityModel ("ns3::ConstantPositionMobilityModel");
//    mobility.Install (nodes);
 
//    nodes.Get (0)->GetObject<MobilityModel> ()->SetPosition (Vector (0.0, 0.0, 0.0));
//    nodes.Get (1)->GetObject<MobilityModel> ()->SetPosition (Vector (300000.0, 0.0, 0.0));  // 300 km
//    nodes.Get (2)->GetObject<MobilityModel> ()->SetPosition (Vector (600000.0, 0.0, 0.0));  // 600 km
 
//    Ptr<GSLChannel> ch01 = CreateObject<GSLChannel> ();
//    Ptr<GSLChannel> ch12 = CreateObject<GSLChannel> ();
 
//    Ptr<GSLNetDevice> d0  = CreateObject<GSLNetDevice> ();
//    Ptr<GSLNetDevice> d1a = CreateObject<GSLNetDevice> ();
//    Ptr<GSLNetDevice> d1b = CreateObject<GSLNetDevice> ();
//    Ptr<GSLNetDevice> d2  = CreateObject<GSLNetDevice> ();
 
//    d0->SetAddress  (Mac48Address::Allocate ());
//    d1a->SetAddress (Mac48Address::Allocate ());
//    d1b->SetAddress (Mac48Address::Allocate ());
//    d2->SetAddress  (Mac48Address::Allocate ());
 
//    nodes.Get (0)->AddDevice (d0);
//    nodes.Get (1)->AddDevice (d1a);
//    nodes.Get (1)->AddDevice (d1b);
//    nodes.Get (2)->AddDevice (d2);
 
//    const DataRate rate ("10Mbps");
//    const Time ifg = NanoSeconds (0);
 
//    for (auto dev : {d0, d1a, d1b, d2})
//      {
//        dev->SetDataRate (rate);
//        dev->SetInterframeGap (ifg);
//        dev->SetQueue (CreateObject<DropTailQueue<Packet>> ());
//      }
 
//    // Attach to channels
//    d0->Attach (ch01);
//    d1a->Attach (ch01);
 
//    d1b->Attach (ch12);
//    d2->Attach (ch12);
 
//    // IPv4 only
//    InternetStackHelper internet;
//    internet.SetIpv6StackInstall (false);
//    internet.Install (nodes);
 
//    Ipv4AddressHelper ipv4;
 
//    NetDeviceContainer nd01;
//    nd01.Add (d0);
//    nd01.Add (d1a);
//    ipv4.SetBase ("10.0.0.0", "255.255.255.0");
//    Ipv4InterfaceContainer if01 = ipv4.Assign (nd01);
 
//    NetDeviceContainer nd12;
//    nd12.Add (d1b);
//    nd12.Add (d2);
//    ipv4.SetBase ("10.0.1.0", "255.255.255.0");
//    Ipv4InterfaceContainer if12 = ipv4.Assign (nd12);
 
//    // Enable forwarding on node1
//    Config::Set ("/NodeList/1/$ns3::Ipv4L3Protocol/IpForward", BooleanValue (true));
 
//    Ipv4GlobalRoutingHelper::PopulateRoutingTables ();
 
//    // Pre-populate ARP (avoid broadcast ARP)
//    auto addLinkArp = [&] (Ptr<Node> aNode, Ptr<NetDevice> aDev, Ipv4Address aIp,
//                           Ptr<Node> bNode, Ptr<NetDevice> bDev, Ipv4Address bIp)
//    {
//      Ptr<Ipv4> aIpv4 = aNode->GetObject<Ipv4> ();
//      Ptr<Ipv4> bIpv4 = bNode->GetObject<Ipv4> ();
//      uint32_t aIf = aIpv4->GetInterfaceForDevice (aDev);
//      uint32_t bIf = bIpv4->GetInterfaceForDevice (bDev);
 
//      Mac48Address aMac = Mac48Address::ConvertFrom (aDev->GetAddress ());
//      Mac48Address bMac = Mac48Address::ConvertFrom (bDev->GetAddress ());
 
//      SetArpEntry (aNode, aIf, bIp, bMac);
//      SetArpEntry (bNode, bIf, aIp, aMac);
//    };
 
//    addLinkArp (nodes.Get (0), d0,  if01.GetAddress (0),
//                nodes.Get (1), d1a, if01.GetAddress (1));
 
//    addLinkArp (nodes.Get (1), d1b, if12.GetAddress (0),
//                nodes.Get (2), d2,  if12.GetAddress (1));
 
//    // UDP echo server on n2
//    const uint16_t port = 9;
//    UdpEchoServerHelper server (port);
//    auto serverApps = server.Install (nodes.Get (2));
//    serverApps.Start (Seconds (1.0));
//    serverApps.Stop (Seconds (simStopSeconds - 1.0));
 
//    // UDP echo client on n0 -> n2 (10.0.1.2)
//    UdpEchoClientHelper client (if12.GetAddress (1), port);
//    client.SetAttribute ("MaxPackets", UintegerValue (4));
//    client.SetAttribute ("Interval", TimeValue (Seconds (1.0)));
//    client.SetAttribute ("PacketSize", UintegerValue (64));
//    auto clientApps = client.Install (nodes.Get (0));
//    clientApps.Start (Seconds (2.0));
//    clientApps.Stop (Seconds (simStopSeconds - 1.0));
 
//    Simulator::Stop (Seconds (simStopSeconds));
//    Simulator::Run ();
//    Simulator::Destroy ();
 
//  #ifdef NS3_MPI
//    MpiInterface::Disable ();
//  #endif
//    return 0;
//  }
/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * MPI test for GSLChannel / GSLNetDevice (ns-3.40+ compatible):
 *   - 3 nodes, each assigned to a different MPI SystemId (rank)
 *   - Two subnets: n0<->n1 (10.0.0.0/24), n1<->n2 (10.0.1.0/24)
 *   - UDP echo: client on n0, server on n2 (traffic routes across n1)
 *
 * Notes:
 * 1) Your GSLNetDevice::GetBroadcast() throws, so ARP broadcast must be avoided.
 *    This script pre-populates ARP caches (MarkAlive) for the two links.
 * 2) In ns-3.40+, Node doesn't have SetSystemId(); set the "SystemId" attribute instead.
 */

 #include "ns3/core-module.h"
 #include "ns3/network-module.h"
 #include "ns3/internet-module.h"
 #include "ns3/applications-module.h"
 #include "ns3/mobility-module.h"
 
 #ifdef NS3_MPI
 #include "ns3/mpi-interface.h"
 #endif
 
 // Adjust these includes to your actual module names/paths.
 #include "ns3/gsl-channel.h"
 #include "ns3/gsl-net-device.h"
 
 #include "ns3/arp-cache.h"
 #include "ns3/ipv4-l3-protocol.h"
 #include "ns3/ipv4-interface.h"
 
 using namespace ns3;

 NS_LOG_COMPONENT_DEFINE ("GslMpi3RankTest");
 
 
 /**
  * Pre-populate one ARP entry on a given node/interface.
  * For ns-3.40+, ArpCache::Entry::MarkWaitReply(...) expects a payload pair, so we simply
  * mark the entry alive directly (unicast resolution becomes immediate).
  */
 static void
 SetArpEntry (Ptr<Node> node,
              uint32_t ipv4InterfaceIndex,
              Ipv4Address ip,
              Mac48Address mac)
 {
   Ptr<Ipv4L3Protocol> ipv4 = node->GetObject<Ipv4L3Protocol> ();
 
   Ptr<Ipv4Interface> iface = ipv4->GetInterface (ipv4InterfaceIndex);
 
   Ptr<ArpCache> arp = iface->GetArpCache ();
   if (arp == nullptr)
     {
       arp = CreateObject<ArpCache> ();
       arp->SetAliveTimeout (Seconds (24 * 3600));
       iface->SetArpCache (arp);
     }
 
   ArpCache::Entry * entry = arp->Lookup (ip);
   if (entry == nullptr)
     {
       entry = arp->Add (ip);
     }
 
   // ns-3.40+: MarkAlive() asserts WAIT_REPLY. For pre-populating a static ARP cache,
   // use MarkPermanent(), which puts the entry in PERMANENT state.
   entry->SetMacAddress (mac);
   entry->MarkPermanent ();

 }
 
 int
 main (int argc, char *argv[])
 {
   bool verbose = true;
   double simStopSeconds = 12.0;
 
 #ifdef NS3_MPI
   MpiInterface::Enable (&argc, &argv);
   GlobalValue::Bind ("SimulatorImplementationType",
                      StringValue ("ns3::DistributedSimulatorImpl"));
 #else
   NS_FATAL_ERROR ("This test requires NS3_MPI (configure/build ns-3 with MPI enabled).");
 #endif
 
   CommandLine cmd (__FILE__);
   cmd.AddValue ("verbose", "Enable application/device/channel logging", verbose);
   cmd.AddValue ("stop", "Simulation stop time (s)", simStopSeconds);
   cmd.Parse (argc, argv);
 
   if (verbose)
     {
      //  LogComponentEnable ("GslMpi3RankTest", LOG_LEVEL_INFO);
      //  LogComponentEnable ("GSLChannel", LOG_LEVEL_INFO);
      //  LogComponentEnable ("GSLNetDevice", LOG_LEVEL_INFO);
       LogComponentEnable ("UdpEchoClientApplication", LOG_LEVEL_INFO);
       LogComponentEnable ("UdpEchoServerApplication", LOG_LEVEL_INFO);
     }
 
   const uint32_t rank = MpiInterface::GetSystemId ();
   const uint32_t size = MpiInterface::GetSize ();
   NS_LOG_INFO ("MPI rank=" << rank << " size=" << size);
   NS_ABORT_MSG_IF (size < 3, "Run with at least 3 ranks: mpirun -np 3 ...");
 
   NodeContainer nodes;
   nodes.Create (3);
 
   // ns-3.40+: assign nodes to ranks using the "SystemId" attribute.
   nodes.Get (0)->SetAttribute ("SystemId", UintegerValue (0));
   nodes.Get (1)->SetAttribute ("SystemId", UintegerValue (1));
   nodes.Get (2)->SetAttribute ("SystemId", UintegerValue (2));
 
   // Mobility is required because GSLChannel computes delay from distance.
   MobilityHelper mobility;
   mobility.SetMobilityModel ("ns3::ConstantPositionMobilityModel");
   mobility.Install (nodes);
 
   nodes.Get (0)->GetObject<MobilityModel> ()->SetPosition (Vector (0.0, 0.0, 0.0));
   nodes.Get (1)->GetObject<MobilityModel> ()->SetPosition (Vector (300000.0, 0.0, 0.0));  // 300 km
   nodes.Get (2)->GetObject<MobilityModel> ()->SetPosition (Vector (600000.0, 0.0, 0.0));  // 600 km
 
   Ptr<GSLChannel> ch01 = CreateObject<GSLChannel> ();
   Ptr<GSLChannel> ch12 = CreateObject<GSLChannel> ();
 
   Ptr<GSLNetDevice> d0  = CreateObject<GSLNetDevice> ();
   Ptr<GSLNetDevice> d1a = CreateObject<GSLNetDevice> ();
   Ptr<GSLNetDevice> d1b = CreateObject<GSLNetDevice> ();
   Ptr<GSLNetDevice> d2  = CreateObject<GSLNetDevice> ();
 
   d0->SetAddress  (Mac48Address::Allocate ());
   d1a->SetAddress (Mac48Address::Allocate ());
   d1b->SetAddress (Mac48Address::Allocate ());
   d2->SetAddress  (Mac48Address::Allocate ());
 
   nodes.Get (0)->AddDevice (d0);
   nodes.Get (1)->AddDevice (d1a);
   nodes.Get (1)->AddDevice (d1b);
   nodes.Get (2)->AddDevice (d2);
 
   const DataRate rate ("10Mbps");
   const Time ifg = NanoSeconds (0);
 
   for (auto dev : {d0, d1a, d1b, d2})
     {
       dev->SetDataRate (rate);
       dev->SetInterframeGap (ifg);
       dev->SetQueue (CreateObject<DropTailQueue<Packet>> ());
     }
 
   // Attach to channels
   d0->Attach (ch01);
   d1a->Attach (ch01);
 
   d1b->Attach (ch01);
   d2->Attach (ch01);
 
   // IPv4 only
   InternetStackHelper internet;
   internet.SetIpv6StackInstall (false);
   internet.Install (nodes);
 
   Ipv4AddressHelper ipv4;
 
   NetDeviceContainer nd01;
   nd01.Add (d0);
   nd01.Add (d1a);
   nd01.Add (d1b);
   nd01.Add (d2);
   ipv4.SetBase ("10.0.0.0", "255.255.255.0");
   Ipv4InterfaceContainer if01 = ipv4.Assign (nd01);
 
  //  NetDeviceContainer nd12;
  //  nd12.Add (d1b);
  //  nd12.Add (d2);
  //  ipv4.SetBase ("10.0.1.0", "255.255.255.0");
  //  Ipv4InterfaceContainer if12 = ipv4.Assign (nd12);
 
   // Enable forwarding on node1
   Config::Set ("/NodeList/1/$ns3::Ipv4L3Protocol/IpForward", BooleanValue (true));
 
   Ipv4GlobalRoutingHelper::PopulateRoutingTables ();
 
   // Pre-populate ARP (avoid broadcast ARP)
   auto addLinkArp = [&] (Ptr<Node> aNode, Ptr<NetDevice> aDev, Ipv4Address aIp,
                          Ptr<Node> bNode, Ptr<NetDevice> bDev, Ipv4Address bIp)
   {
     Ptr<Ipv4> aIpv4 = aNode->GetObject<Ipv4> ();
     Ptr<Ipv4> bIpv4 = bNode->GetObject<Ipv4> ();
     uint32_t aIf = aIpv4->GetInterfaceForDevice (aDev);
     uint32_t bIf = bIpv4->GetInterfaceForDevice (bDev);
 
     Mac48Address aMac = Mac48Address::ConvertFrom (aDev->GetAddress ());
     Mac48Address bMac = Mac48Address::ConvertFrom (bDev->GetAddress ());
 
     SetArpEntry (aNode, aIf, bIp, bMac);
     SetArpEntry (bNode, bIf, aIp, aMac);
   };
 
   addLinkArp (nodes.Get (0), d0,  if01.GetAddress (0),
               nodes.Get (1), d1a, if01.GetAddress (1));
 
   addLinkArp (nodes.Get (1), d1b, if01.GetAddress (2),
               nodes.Get (2), d2,  if01.GetAddress (3));

   // UDP echo server on n2
   const uint16_t port = 9;
   UdpEchoServerHelper server (port);
   auto serverApps = server.Install (nodes.Get (2));
   serverApps.Start (Seconds (1.0));
   serverApps.Stop (Seconds (simStopSeconds - 1.0));
   if (rank == 0) {
   // UDP echo client on n0 -> n2 (10.0.1.2)
   std::cout << "rank " << rank << " is sending packets" << std::endl;
   UdpEchoClientHelper client (if01.GetAddress (3), port);
   client.SetAttribute ("MaxPackets", UintegerValue (4));
   client.SetAttribute ("Interval", TimeValue (Seconds (1.0)));
   client.SetAttribute ("PacketSize", UintegerValue (64));
   auto clientApps = client.Install (nodes.Get (0));
   clientApps.Start (Seconds (2.0));
   clientApps.Stop (Seconds (simStopSeconds - 1.0));
   }
 
   Simulator::Stop (Seconds (simStopSeconds));
   Simulator::Run ();
   Simulator::Destroy ();
 
 #ifdef NS3_MPI
   MpiInterface::Disable ();
 #endif
   return 0;
 }
 