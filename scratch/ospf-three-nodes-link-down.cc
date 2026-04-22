/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * Copyright (c) 2025 Sirapop Theeranantachai
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Author: Sirapop Theeranantachaoi <stheera@g.ucla.edu>
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/flow-monitor-helper.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"

#include <cassert>
#include <fstream>
#include <iostream>
#include <string>
#include <filesystem>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("OspfThreeNode");

Ipv4Address ospfHelloAddress ("224.0.0.5");

const uint32_t SIM_SECONDS = 4000;

using MetricsAdjList = OspfApp::MetricsAdjList;

void
SetLinkDown (Ptr<OspfApp> app, Ptr<NetDevice> nd)
{
  Ptr<RateErrorModel> pem = CreateObject<RateErrorModel> ();
  pem->SetRate (1.0);
  nd->SetAttribute ("ReceiveErrorModel", PointerValue (pem));
  app->HandleLLDown (nd);
}

void
SetLinkUp (Ptr<NetDevice> nd)
{
  Ptr<RateErrorModel> pem = CreateObject<RateErrorModel> ();
  pem->SetRate (0.0);
  nd->SetAttribute ("ReceiveErrorModel", PointerValue (pem));
}

int
main (int argc, char *argv[])
{
  // Users may find it convenient to turn on explicit debugging
  // for selected modules; the below lines suggest how to do this
  LogComponentEnable ("OspfThreeNode", LOG_LEVEL_INFO);
  // Set up some default values for the simulation.  Use the

  // DefaultValue::Bind ("DropTailQueue::m_maxPackets", 30);

  // Allow the user to override any of the defaults and the above
  // DefaultValue::Bind ()s at run-time, via command-line arguments
  CommandLine cmd (__FILE__);
  bool enableFlowMonitor = false;
  cmd.AddValue ("EnableMonitor", "Enable Flow Monitor", enableFlowMonitor);
  cmd.Parse (argc, argv);

  // Create results folder
  std::filesystem::path dirName = "results/ospf-three-nodes-link-down";

  try
    {
      std::filesystem::create_directories (dirName);
    }
  catch (const std::filesystem::filesystem_error &e)
    {
      std::cerr << "Error: " << e.what () << std::endl;
    }

  // Here, we will explicitly create four nodes.  In more sophisticated
  // topologies, we could configure a node factory.
  NS_LOG_INFO ("Create nodes.");
  NodeContainer c;
  c.Create (3);
  NodeContainer n0n1 = NodeContainer (c.Get (0), c.Get (1));
  NodeContainer n1n2 = NodeContainer (c.Get (1), c.Get (2));

  InternetStackHelper internet;
  internet.Install (c);

  // We create the channels first without any IP addressing information
  NS_LOG_INFO ("Create channels.");
  PointToPointHelper p2p;
  p2p.SetDeviceAttribute ("DataRate", StringValue ("5Mbps"));
  p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));

  NetDeviceContainer d0d1 = p2p.Install (n0n1);
  NetDeviceContainer d1d2 = p2p.Install (n1n2);
  // Later, we add IP addresses.

  NS_LOG_INFO ("Assign IP Addresses.");
  Ipv4AddressHelper ipv4 ("10.1.0.0", "255.255.255.0");
  ipv4.Assign (d0d1);
  ipv4.NewNetwork();
  ipv4.Assign (d1d2);

  MetricsAdjList metrices (c.GetN ());
  SetSymmetricMetric (&metrices, 0, 1, 1);
  SetSymmetricMetric (&metrices, 1, 2, 1);

  // Create router nodes, initialize routing database and set up the routing
  // tables in the nodes.
  NS_LOG_INFO ("Configuring default routes.");
  Ipv4StaticRoutingHelper ipv4RoutingHelper;

  // Populate Routes
  // Ipv4GlobalRoutingHelper::PopulateRoutingTables();
  // populateBroadcastPointToPointRoute(c, ospfHelloAddress);
  // Ipv4GlobalRoutingHelper::PopulateRoutingTables ();
  // staticRouting0->AddHostRouteTo (Ipv4Address ("10.1.3.1"), Ipv4Address ("10.1.1.2"), d0d2.Get(0)->GetIfIndex());
  // staticRouting3->AddHostRouteTo (Ipv4Address ("10.1.1.1"), Ipv4Address ("10.1.3.2"), d3d2.Get(0)->GetIfIndex());

  OspfAppHelper ospfAppHelper;
  ospfAppHelper.SetAttribute ("HelloInterval", TimeValue (Seconds (10)));
  ospfAppHelper.SetAttribute ("HelloAddress", Ipv4AddressValue (ospfHelloAddress));
  ospfAppHelper.SetAttribute ("RouterDeadInterval", TimeValue (Seconds (30)));
  ospfAppHelper.SetAttribute ("LSUInterval", TimeValue (Seconds (5)));
  ApplicationContainer ospfApp = OspfApp::SetAllNodesMetrices(ospfAppHelper, c, &metrices);
  // ospfAppHelper.Preload (c);

  ospfApp.Start (Seconds (1.0));
  ospfApp.Stop (Seconds (SIM_SECONDS));

  auto app0 = DynamicCast<OspfApp> (c.Get (0)->GetApplication (0));
  auto app1 = DynamicCast<OspfApp> (c.Get (1)->GetApplication (0));
  auto app2 = DynamicCast<OspfApp> (c.Get (2)->GetApplication (0));
  app0->SetArea (0);
  app1->SetArea (0);
  app2->SetArea (0);
  
  // Test Error
  Simulator::Schedule (Seconds (30), &SetLinkDown, app1,d1d2.Get (0));
  Simulator::Schedule (Seconds (30), &SetLinkDown, app2,d1d2.Get (1));
  
  //print LSDB and Route
  for(uint32_t t=20;t<=100;t+=10)
  {
    for (uint32_t i = 0; i < c.GetN(); i++)
    {
      Ptr<OspfApp> app = DynamicCast<OspfApp> (c.Get (i)->GetApplication (0));
      Simulator::Schedule (Seconds (t), &OspfApp::PrintLsdb, app);
      // Simulator::Schedule (Seconds (t), &OspfApp::PrintL1SummaryLsdb, app);
      // Simulator::Schedule (Seconds (t), &OspfApp::PrintAreaLsdb, app);
      // Simulator::Schedule (Seconds (t), &OspfApp::PrintL2SummaryLsdb, app);
      Simulator::Schedule (Seconds (t), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) +"_"+ std::to_string (t) + "s.routes");
    }
  }
  
  for (uint32_t i = 0; i < c.GetN(); i++)
    {
      Ptr<OspfApp> app = DynamicCast<OspfApp> (c.Get (i)->GetApplication (0));
      Simulator::Schedule (Seconds (3650), &OspfApp::PrintLsdb, app);
      // Simulator::Schedule (Seconds (t), &OspfApp::PrintL1SummaryLsdb, app);
      // Simulator::Schedule (Seconds (t), &OspfApp::PrintAreaLsdb, app);
      // Simulator::Schedule (Seconds (t), &OspfApp::PrintL2SummaryLsdb, app);
      Simulator::Schedule (Seconds (3650), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) +"_3650s.routes");
    }

  // Enable Pcap
  AsciiTraceHelper ascii;
  p2p.EnableAsciiAll (ascii.CreateFileStream (dirName / "ascii.tr"));
  p2p.EnablePcapAll (dirName / "pcap");

  // Flow Monitor
  FlowMonitorHelper flowmonHelper;
  if (enableFlowMonitor)
    {
      flowmonHelper.InstallAll ();
    }
  if (enableFlowMonitor)
    {
      flowmonHelper.SerializeToXmlFile (dirName / "flow.flowmon", false, false);
    }

  Simulator::Run ();
  Simulator::Destroy ();
  return 0;
}
