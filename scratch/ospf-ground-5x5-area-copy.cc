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
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("OspfGround5x5-area");

Ipv4Address ospfHelloAddress ("224.0.0.5");

const uint32_t GRID_HEIGHT = 5;
const uint32_t GRID_WIDTH = 5;
const uint32_t SIM_SECONDS = 50;

using MetricsAdjList = OspfApp::MetricsAdjList;

void ChangeMetrices (MetricsAdjList* metrices);




int
main (int argc, char *argv[])
{
  // Users may find it convenient to turn on explicit debugging
  // for selected modules; the below lines suggest how to do this
  LogComponentEnable ("OspfGround5x5-area", LOG_LEVEL_INFO);
  // Set up some default values for the simulation.  Use the

  // DefaultValue::Bind ("DropTailQueue::m_maxPackets", 30);

  // Allow the user to override any of the defaults and the above
  // DefaultValue::Bind ()s at run-time, via command-line arguments
  CommandLine cmd (__FILE__);
  bool enableFlowMonitor = false;
  cmd.AddValue ("EnableMonitor", "Enable Flow Monitor", enableFlowMonitor);
  cmd.Parse (argc, argv);

  // Create results folder
  std::filesystem::path dirName = "results/ospf-ground-5x5-area";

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

  MetricsAdjList metrices = ReadMetricFromFile("scratch/topologies/ospf-ground-5x5-area.txt");

  NS_LOG_INFO ("Configuring default routes.");
  Ipv4StaticRoutingHelper ipv4RoutingHelper;

  // 为OSPF层配置默认路由
  NS_LOG_INFO ("Configuring OSPF routes.");
  OspfAppHelper ospfAppHelper;
  ospfAppHelper.SetAttribute ("HelloInterval", TimeValue (Seconds (10)));
  ospfAppHelper.SetAttribute ("HelloAddress", Ipv4AddressValue (ospfHelloAddress));
  ospfAppHelper.SetAttribute ("RouterDeadInterval", TimeValue (Seconds (30)));
  ospfAppHelper.SetAttribute ("LSUInterval", TimeValue (Seconds (5)));

  ApplicationContainer ospfApp = 
              OspfApp::SetAllNodesMetrices(ospfAppHelper, ospf_c, &metrices);
  ospfApp.Start (Seconds (1.0));
  ospfApp.Stop (Seconds (SIM_SECONDS));

  for (uint32_t i = 0; i < ospf_c.GetN(); i++)
    {
      Ptr<OspfApp> app = DynamicCast<OspfApp> (ospf_c.Get (i)->GetApplication (0));
      if (i < GRID_WIDTH)
        {
          // 第一行节点属于骨干区域0
          app->SetArea(0);
        }
      else
        {
          // 其他节点属于各列区域1-5
          app->SetArea(i % GRID_WIDTH + 1);
        }
    //   app->SetDoInitialize(true); // 预加载LSA，避免在仿真开始时的初始收敛时间过长
    }
  // 根据节点分区自动为骨干节点配置跨区域接口。
  ospfAppHelper.ConfigureInterfaceAreasFromPartitions (ospf_c, 0);
  
   //查看LSA第一次大量泛洪前后的路由表和LSDB
  Ptr<OspfApp> app0 = DynamicCast<OspfApp> (ospf_c.Get (0)->GetApplication (0));
      Simulator::Schedule (Seconds (11), &OspfApp::PrintLsdb, app0);
      Simulator::Schedule (Seconds (11), &OspfApp::PrintL1SummaryLsdb, app0);
      Simulator::Schedule (Seconds (11), &OspfApp::PrintAreaLsdb, app0);
      Simulator::Schedule (Seconds (11), &OspfApp::PrintL2SummaryLsdb, app0);
      Simulator::Schedule (Seconds (11), &OspfApp::PrintRouting, app0, dirName,
                           "ospf_n0_11s.routes");

  app0 = DynamicCast<OspfApp> (ospf_c.Get (0)->GetApplication (0));
      Simulator::Schedule (Seconds (12), &OspfApp::PrintLsdb, app0);
      Simulator::Schedule (Seconds (12), &OspfApp::PrintL1SummaryLsdb, app0);
      Simulator::Schedule (Seconds (12), &OspfApp::PrintAreaLsdb, app0);
      Simulator::Schedule (Seconds (12), &OspfApp::PrintL2SummaryLsdb, app0);
      Simulator::Schedule (Seconds (12), &OspfApp::PrintRouting, app0, dirName,
                           "ospf_n0_12s.routes");

  app0 = DynamicCast<OspfApp> (ospf_c.Get (0)->GetApplication (0));
      Simulator::Schedule (Seconds (16), &OspfApp::PrintLsdb, app0);
      Simulator::Schedule (Seconds (16), &OspfApp::PrintL1SummaryLsdb, app0);
      Simulator::Schedule (Seconds (16), &OspfApp::PrintAreaLsdb, app0);
      Simulator::Schedule (Seconds (16), &OspfApp::PrintL2SummaryLsdb, app0);
      Simulator::Schedule (Seconds (16), &OspfApp::PrintRouting, app0, dirName,
                           "ospf_n0_16s.routes");

  app0 = DynamicCast<OspfApp> (ospf_c.Get (0)->GetApplication (0));
      Simulator::Schedule (Seconds (17), &OspfApp::PrintLsdb, app0);
      Simulator::Schedule (Seconds (17), &OspfApp::PrintL1SummaryLsdb, app0);
      Simulator::Schedule (Seconds (17), &OspfApp::PrintAreaLsdb, app0);
      Simulator::Schedule (Seconds (17), &OspfApp::PrintL2SummaryLsdb, app0);
      Simulator::Schedule (Seconds (17), &OspfApp::PrintRouting, app0, dirName,
                           "ospf_n0_17s.routes");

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



