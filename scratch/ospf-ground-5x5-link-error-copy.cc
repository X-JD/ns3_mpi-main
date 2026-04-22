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

//
// Network topology: Grid

//待修改：1.OSPF和RIP协议在同一节点上运行，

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

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("OspfGround5x5");

Ipv4Address ospfHelloAddress ("224.0.0.5");

const uint32_t GRID_HEIGHT = 5;
const uint32_t GRID_WIDTH = 5;
const uint32_t SIM_SECONDS = 120;

using MetricsAdjList = OspfApp::MetricsAdjList;

void ChangeMetrices (MetricsAdjList* metrices);




void
CompareLsdb (NodeContainer nodes)
{
  NS_ASSERT (nodes.GetN () > 0);
  Ptr<OspfApp> app = DynamicCast<OspfApp> (nodes.Get (0)->GetApplication (0));
  if (!app) return; // ✅ 空指针校验
  uint32_t hash = app->GetLsdbHash ();

  for (uint32_t i = 1; i < nodes.GetN (); i++)
  {
    app = DynamicCast<OspfApp> (nodes.Get (i)->GetApplication (0));
    if (!app || hash != app->GetLsdbHash ()) // ✅ 空指针校验
    {
      std::cout << "[" << Simulator::Now () << "] LSDBs mismatched" << std::endl;
      return;
    }
  }
  std::cout << "[" << Simulator::Now () << "] LSDBs matched" << std::endl;
}

void
VerifyNeighbor (NodeContainer nodes)
{
  NS_ASSERT (nodes.GetN () > 0);
  bool match = true;
  for (uint32_t i = 0; i < nodes.GetN (); i++)
  {
    Ptr<OspfApp> app = DynamicCast<OspfApp> (nodes.Get (i)->GetApplication (0));
    if (!app) continue; // ✅ 空指针校验

    for (auto &pair : app->GetLsdb ())
    {
      Ptr<Node> node = nodes.Get (app->GetNode ()->GetId ());
      if (!node) continue; // ✅ 空指针校验

      uint32_t expected = node->GetNDevices () - 1;
      uint32_t actual = pair.second.second->GetNLink ();

      if (actual != expected)
      {
        std::cout << "[" << Simulator::Now () << "] LSDB entry [" << Ipv4Address (pair.first)
                  << "] of node [" << i << "] is incorrect ("
                  << actual << " != " << expected << ")" << std::endl;
        match = false;
      }
    }
  }
  if (match)
    std::cout << "[" << Simulator::Now () << "] LSDB entries correct" << std::endl;
}

// Fill static routes with
void
SetLinkDown (Ptr<NetDevice> nd)
{
  Ptr<RateErrorModel> pem = CreateObject<RateErrorModel> ();
  pem->SetRate (1.0);
  nd->SetAttribute ("ReceiveErrorModel", PointerValue (pem));
}

void
SetLinkError (Ptr<NetDevice> nd)
{
  Ptr<RateErrorModel> pem = CreateObject<RateErrorModel> ();
  pem->SetRate (0.005);
  nd->SetAttribute ("ReceiveErrorModel", PointerValue (pem));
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
  LogComponentEnable ("OspfGround5x5", LOG_LEVEL_INFO);
  // Set up some default values for the simulation.  Use the

  // DefaultValue::Bind ("DropTailQueue::m_maxPackets", 30);

  // Allow the user to override any of the defaults and the above
  // DefaultValue::Bind ()s at run-time, via command-line arguments
  CommandLine cmd (__FILE__);
  bool enableFlowMonitor = false;
  cmd.AddValue ("EnableMonitor", "Enable Flow Monitor", enableFlowMonitor);
  cmd.Parse (argc, argv);

  // Create results folder
  std::filesystem::path dirName = "results/ospf-ground-5x5-link-error";

  try
    {
      std::filesystem::create_directories (dirName);
    }
  catch (const std::filesystem::filesystem_error &e)
    {
      std::cerr << "Error: " << e.what () << std::endl;
    }

  // Create nodes
  NS_LOG_INFO ("Create nodes.");
  NodeContainer ospf_c;
  ospf_c.Create (GRID_HEIGHT * GRID_WIDTH);
 
  // ---------- 安装协议栈 ----------
  // OSPF层：使用标准协议栈
  InternetStackHelper internetOspf;
  internetOspf.Install (ospf_c);

  // We create the channels first without any IP addressing information
  NS_LOG_INFO ("Create channels.");
  PointToPointHelper p2p;
  p2p.SetDeviceAttribute ("DataRate", StringValue ("100Mbps"));   //5Mbps->100Mbps
  p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));
  
  // 辅助函数：获取网格中节点的索引
  // (row, col) -> index
  // 0  1  2  3  4
  // 5  6  7  8  9
  // 10 11 12 13 14
  // 15 16 17 18 19
  // 20 21 22 23 24

  NS_LOG_INFO ("Create NetDevices and channels.");
  NetDeviceContainer ospf_nd;
  // 连接OSPF层的5x5网格
  // 连接OSPF层
  // 水平环形连接
  for (uint32_t row = 0; row < GRID_HEIGHT; row++)
  {
    for (uint32_t col = 0; col < GRID_WIDTH; col++)
    {
      uint32_t i = row * GRID_WIDTH + col;
      uint32_t j = row * GRID_WIDTH + (col + 1) % GRID_WIDTH;
      ospf_nd.Add(p2p.Install(ospf_c.Get(i), ospf_c.Get(j)));
    }
  }

  // 垂直环形连接
  for (uint32_t row = 0; row < GRID_HEIGHT; row++)
  {
    for (uint32_t col = 0; col < GRID_WIDTH; col++)
    {
      uint32_t i = row * GRID_WIDTH + col;
      uint32_t j = ((row + 1) % GRID_HEIGHT) * GRID_WIDTH + col;
      ospf_nd.Add(p2p.Install(ospf_c.Get(i), ospf_c.Get(j)));
    }
  }

  NS_LOG_INFO ("Total Net Devices Installed: " << ospf_nd.GetN ());

  // OSPF层：10.1.x.0/24，每条链路一个 /24 子网
  NS_LOG_INFO ("Assigning IP Addresses.");
  Ipv4AddressHelper ipv4Ospf;
  for (uint32_t i = 0; i < ospf_nd.GetN (); i += 2)
    {
      NetDeviceContainer link;
      link.Add (ospf_nd.Get (i));
      link.Add (ospf_nd.Get (i + 1));
      ipv4Ospf.SetBase (
          Ipv4Address (0x0A010000 + (i / 2 << 8)),  // 10.1.0.0, 10.1.1.0, 10.1.2.0 ...
          "255.255.255.0");
      ipv4Ospf.Assign (link);
    }
  
  // // 打印每个NetDevice所属的Node
  // for (uint32_t i = 0; i < ospf_nd.GetN(); i++) {
  //     Ptr<NetDevice> dev = ospf_nd.Get(i);
  //     std::cout << "ospf_nd[" << i << "] -> Node "
  //               << dev->GetNode()->GetId() << std::endl;
  // }

  MetricsAdjList metrices = ReadMetricFromFile("scratch/topologies/ospf-ground-5x5.txt");

  NS_LOG_INFO ("Configuring default routes.");
  Ipv4StaticRoutingHelper ipv4RoutingHelper;

  // 为OSPF层配置默认路由
  NS_LOG_INFO ("Configuring OSPF routes.");
  OspfAppHelper ospfAppHelper;
  ospfAppHelper.SetAttribute ("HelloInterval", TimeValue (Seconds (10)));
  ospfAppHelper.SetAttribute ("HelloAddress", Ipv4AddressValue (ospfHelloAddress));
  ospfAppHelper.SetAttribute ("RouterDeadInterval", TimeValue (Seconds (30)));
  ospfAppHelper.SetAttribute ("LSUInterval", TimeValue (Seconds (5)));
  ospfAppHelper.SetAttribute ("ShortestPathUpdateDelay", TimeValue (MilliSeconds (0)));
  
  ApplicationContainer ospfApp = OspfApp::SetAllNodesMetrices(ospfAppHelper, ospf_c, &metrices);
  ospfApp.Start (Seconds (1.0));
  ospfApp.Stop (Seconds (SIM_SECONDS));

  // Test Error
  Simulator::Schedule (Seconds (30), &SetLinkDown, ospf_nd.Get (0));
  Simulator::Schedule (Seconds (30), &SetLinkDown, ospf_nd.Get (1));
  Simulator::Schedule (Seconds (80), &SetLinkUp, ospf_nd.Get (0));
  Simulator::Schedule (Seconds (80), &SetLinkUp, ospf_nd.Get (1));
  
  Ptr<OspfApp> app0 = DynamicCast<OspfApp> (ospf_c.Get (0)->GetApplication (0));
  for (uint32_t t = 20; t < SIM_SECONDS; t+=10)
  {
    Simulator::Schedule (Seconds (t), &OspfApp::PrintLsdb, app0);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintL1SummaryLsdb, app0);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintAreaLsdb, app0);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintL2SummaryLsdb, app0);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintRouting, app0, dirName,
                           "ospf_n0_"+ std::to_string (t) +"s.routes");
  }

  Ptr<OspfApp> app1 = DynamicCast<OspfApp> (ospf_c.Get (1)->GetApplication (0));
  for (uint32_t t = 20; t < SIM_SECONDS; t+=10)
  {
    Simulator::Schedule (Seconds (t), &OspfApp::PrintLsdb, app1);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintL1SummaryLsdb, app1);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintAreaLsdb, app1);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintL2SummaryLsdb, app1);
    Simulator::Schedule (Seconds (t), &OspfApp::PrintRouting, app1, dirName,
                           "ospf_n1_"+ std::to_string (t) +"s.routes");
  }
  
  // Print LSDB
  for (uint32_t i = 0; i < ospf_c.GetN(); i++)
    {
      Ptr<OspfApp> app = DynamicCast<OspfApp> (ospf_c.Get (i)->GetApplication (0));
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintLsdb, app);
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintL1SummaryLsdb, app);
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintAreaLsdb, app);
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintL2SummaryLsdb, app);
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) + ".routes");
    }
  // Simulator::Schedule (Seconds (SIM_SECONDS), CompareLsdb, ospf_c);
  // Simulator::Schedule (Seconds (SIM_SECONDS), VerifyNeighbor, ospf_c);

  AsciiTraceHelper ascii;
  p2p.EnableAsciiAll (ascii.CreateFileStream (dirName / "ascii.tr"));
  p2p.EnablePcapAll (dirName / "pcap");

  Simulator::Stop (Seconds (SIM_SECONDS));
  Simulator::Run ();
  Simulator::Destroy ();
  
  return 0;
}

void ChangeMetrices (MetricsAdjList* metrices)
{
//希望的UDP流路径：24 -> 19 -> 14 -> 9 -> 4 -> 3 -> 2 -> 1 -> 0
    SetSymmetricMetric (metrices, 0, 1, 1);
    SetSymmetricMetric (metrices, 1, 2, 1);
    SetSymmetricMetric (metrices, 2, 3, 1);
    SetSymmetricMetric (metrices, 3, 4, 1);
    SetSymmetricMetric (metrices, 4, 9, 1);
    SetSymmetricMetric (metrices, 9, 14, 1);
    SetSymmetricMetric (metrices, 14, 19, 1);
    SetSymmetricMetric (metrices, 19, 24, 1);

}




