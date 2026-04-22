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

NS_LOG_COMPONENT_DEFINE ("OspfGround300nodes");

Ipv4Address ospfHelloAddress ("224.0.0.5");

const uint32_t GRID_HEIGHT = 20;
const uint32_t GRID_WIDTH = 15;
const uint32_t SIM_SECONDS = 50;

using MetricsAdjList = OspfApp::MetricsAdjList;

void ChangeMetrices (MetricsAdjList* metrices);


int
main (int argc, char *argv[])
{
  // Users may find it convenient to turn on explicit debugging
  // for selected modules; the below lines suggest how to do this
  LogComponentEnable ("OspfGround300nodes", LOG_LEVEL_INFO);
  // Set up some default values for the simulation.  Use the

  // DefaultValue::Bind ("DropTailQueue::m_maxPackets", 30);

  // Allow the user to override any of the defaults and the above
  // DefaultValue::Bind ()s at run-time, via command-line arguments
  CommandLine cmd (__FILE__);
  bool enableFlowMonitor = false;
  cmd.AddValue ("EnableMonitor", "Enable Flow Monitor", enableFlowMonitor);
  cmd.Parse (argc, argv);

  // Create results folder
  std::filesystem::path dirName = "results/ospf-ground-300-nodes";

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
  p2p.SetDeviceAttribute ("DataRate", StringValue ("100Mbps")); //原来为5
  p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));
  
  // 辅助函数：获取网格中节点的索引
  // (row, col) -> index
  // 0   1   2   3  ... 14
  // 15  16  17  18 ... 29
  //
  // 285 286 287 288 ... 299

  NS_LOG_INFO ("Create NetDevices and channels.");
  NetDeviceContainer ospf_nd;
  MetricsAdjList metrices (ospf_c.GetN ());
  // 连接OSPF层的网格
  // 连接OSPF层
  // 水平环形连接
  //RID_WIDTH=15 ，GRID_HEIGHT=20，15*20=300，上下左右全连接
  for (uint32_t row = 0; row < GRID_HEIGHT; row++)
  {
    for (uint32_t col = 0; col < GRID_WIDTH; col++)
    {
      uint32_t i = row * GRID_WIDTH + col;
      uint32_t j = row * GRID_WIDTH + (col + 1) % GRID_WIDTH;
      ospf_nd.Add(p2p.Install(ospf_c.Get(i), ospf_c.Get(j)));
      SetSymmetricMetric (&metrices, i, j, 100);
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
      SetSymmetricMetric (&metrices, i, j, 100);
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

  NS_LOG_INFO ("Configuring default routes.");
  Ipv4StaticRoutingHelper ipv4RoutingHelper;

  // 为OSPF层配置默认路由
  NS_LOG_INFO ("Configuring OSPF routes.");
  OspfAppHelper ospfAppHelper;
  ospfAppHelper.SetAttribute ("HelloInterval", TimeValue (Seconds (10)));
  ospfAppHelper.SetAttribute ("HelloAddress", Ipv4AddressValue (ospfHelloAddress)); //Ipv4Address ospfHelloAddress ("224.0.0.5");
  ospfAppHelper.SetAttribute ("RouterDeadInterval", TimeValue (Seconds (30)));
  ospfAppHelper.SetAttribute ("LSUInterval", TimeValue (Seconds (5)));
  ospfAppHelper.SetAttribute ("ShortestPathUpdateDelay", TimeValue (MilliSeconds (0)));

  ApplicationContainer ospfApp = OspfApp::SetAllNodesMetrices(ospfAppHelper, ospf_c, &metrices);
  ospfApp.Start (Seconds (1.0));
  ospfApp.Stop (Seconds (SIM_SECONDS));//50s
//  OspfApp::ScheduleUpdateMetrices(ospfApp, ospf_c, &metrices, Seconds (5.0));

  // User Traffic
  uint16_t port = 9; // well-known echo port number
  UdpEchoServerHelper server (port);
  ApplicationContainer apps = server.Install (ospf_c.Get (0));
  apps.Start (Seconds (1.0));
  apps.Stop (Seconds (SIM_SECONDS));

  uint32_t tSize = 1024;
  uint32_t maxPacketCount = 100;
  Time interPacketInterval = Seconds (1.0);
  UdpEchoClientHelper client (Ipv4Address ("10.1.0.1"), port);
  client.SetAttribute ("MaxPackets", UintegerValue (maxPacketCount));
  client.SetAttribute ("Interval", TimeValue (interPacketInterval));
  client.SetAttribute ("PacketSize", UintegerValue (tSize));
  apps = client.Install (ospf_c.Get (24));

  // //在50s时更新所有节点的度量值，触发OSPF重新计算路由
  // Simulator::Schedule (Seconds (50), &OspfApp::UpdateAllNodesMetrices, ospfApp, ospf_c, metrices);
//   Simulator::Schedule (Seconds (45), PrintMetrices, &metrices);
//   Simulator::Schedule (Seconds (49), PrintMetrices, &metrices);
//   Simulator::Schedule (Seconds (50), ChangeMetrices, &metrices);
//   Simulator::Schedule (Seconds (51), PrintMetrices, &metrices);
//   Simulator::Schedule (Seconds (55), PrintMetrices, &metrices);
//   Simulator::Schedule (Seconds (56), PrintMetrices, &metrices);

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
//   for (uint32_t i : {0u, 24u})
//     {
//       Ptr<OspfApp> app = DynamicCast<OspfApp> (ospf_c.Get (i)->GetApplication (0));
//       Simulator::Schedule (Seconds (49), &OspfApp::PrintRouting, app, dirName,
//                            "ospf_n" + std::to_string (i) + "_t49.routes");
//       Simulator::Schedule (Seconds (54), &OspfApp::PrintRouting, app, dirName,
//                            "ospf_n" + std::to_string (i) + "_t54.routes");
//       Simulator::Schedule (Seconds (56), &OspfApp::PrintRouting, app, dirName,
//                            "ospf_n" + std::to_string (i) + "_t56.routes");
//       Simulator::Schedule (Seconds (60), &OspfApp::PrintRouting, app, dirName,
//                            "ospf_n" + std::to_string (i) + "_t60.routes");
//     }

  // //调试区域
  // Ptr<OspfApp> app15 = DynamicCast<OspfApp>(ospf_c.Get(15)->GetApplication(0));
  // Ptr<OspfApp> app20 = DynamicCast<OspfApp>(ospf_c.Get(20)->GetApplication(0));
  // Simulator::Schedule(Seconds(15), &OspfApp::PrintLsdb, app15);
  // Simulator::Schedule(Seconds(15), &OspfApp::PrintLsdb, app20);
  // Simulator::Schedule(Seconds(SIM_SECONDS - 1), &OspfApp::PrintLsdb, app20);

  // for (uint32_t n : {19u, 20u}) {
  //     Ptr<Ipv4> ipv4 = ospf_c.Get(n)->GetObject<Ipv4>();
  //     Simulator::Schedule(Seconds(1.5), [ipv4, n]() {
  //         for (uint32_t i = 0; i < ipv4->GetNInterfaces(); i++) {
  //             for (uint32_t j = 0; j < ipv4->GetNAddresses(i); j++) {
  //                 std::cout << "Node" << n << " iface " << i
  //                           << ": " << ipv4->GetAddress(i,j).GetLocal()
  //                           << std::endl;
  //             }
  //         }
  //     });
  // }

  // Ptr<Ipv4> ipv4_20 = ospf_c.Get(20)->GetObject<Ipv4>();
  // Simulator::Schedule(Seconds(1.5), [ipv4_20]() {
  //     for (uint32_t i = 0; i < ipv4_20->GetNInterfaces(); i++) {
  //         for (uint32_t j = 0; j < ipv4_20->GetNAddresses(i); j++) {
  //             Ipv4InterfaceAddress addr = ipv4_20->GetAddress(i, j);
  //             std::cout << "Node20 iface " << i << ": " << addr.GetLocal() << std::endl;
  //         }
  //     }
  // });
  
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
//希望的UDP流路径：0 -> 1 -> 2 -> 3 -> 4 -> 5 -> 6 -> 7 -> 8 -> 9 -> 10 -> 11 -> 12 -> 13 -> 14 
//-> 29 -> 44 -> 59 -> 74 -> 89 -> 104 -> 119 -> 134 -> 149 -> 164 -> 179 -> 194 -> 209 -> 224 
//-> 239 -> 254 -> 269 -> 284 -> 299
    SetSymmetricMetric (metrices, 0, 1, 1);
    SetSymmetricMetric (metrices, 1, 2, 1);
    SetSymmetricMetric (metrices, 2, 3, 1);
    SetSymmetricMetric (metrices, 3, 4, 1);
    SetSymmetricMetric (metrices, 4, 5, 1);
    SetSymmetricMetric (metrices, 5, 6, 1);
    SetSymmetricMetric (metrices, 6, 7, 1);
    SetSymmetricMetric (metrices, 7, 8, 1);
    SetSymmetricMetric (metrices, 8, 9, 1);
    SetSymmetricMetric (metrices, 9, 10, 1);
    SetSymmetricMetric (metrices, 10, 11, 1);
    SetSymmetricMetric (metrices, 11, 12, 1);
    SetSymmetricMetric (metrices, 12, 13, 1);
    SetSymmetricMetric (metrices, 13, 14, 1);
    SetSymmetricMetric (metrices, 14, 29, 1);  
    SetSymmetricMetric (metrices, 29, 44, 1);
    SetSymmetricMetric (metrices, 44, 59, 1);
    SetSymmetricMetric (metrices, 59, 74, 1);
    SetSymmetricMetric (metrices, 74, 89, 1);
    SetSymmetricMetric (metrices, 89, 104, 1);
    SetSymmetricMetric (metrices, 104, 119, 1);
    SetSymmetricMetric (metrices, 119, 134, 1);
    SetSymmetricMetric (metrices, 134, 149, 1);
    SetSymmetricMetric (metrices, 149, 164, 1);
    SetSymmetricMetric (metrices, 164, 179, 1);
    SetSymmetricMetric (metrices, 179, 194, 1);
    SetSymmetricMetric (metrices, 194, 209, 1);
    SetSymmetricMetric (metrices, 209, 224, 1);
    SetSymmetricMetric (metrices, 224, 239, 1);
    SetSymmetricMetric (metrices, 239, 254, 1);
    SetSymmetricMetric (metrices, 254, 269, 1);
    SetSymmetricMetric (metrices, 269, 284, 1);
    SetSymmetricMetric (metrices, 284, 299, 1);



}



