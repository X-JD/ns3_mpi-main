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
const uint32_t SIM_SECONDS = 100;

// ─────────────────────────────────────────────
// [PATH-TRACE]  数据结构
// ─────────────────────────────────────────────

/**
 * 每个报文（按 uid 区分）的路径记录：
 *   uid -> [(时间, 节点编号, 动作, 源IP, 目的IP, 接口索引)]
 *
 * 动作取值：
 *   "TX"  —— 节点主动发出（本机生成或转发）
 *   "RX"  —— 节点收到（本机是目的或中间转发节点）
 *   "GEN" —— 应用层生成（UdpEchoClient 发包）
 *   "RECV"—— 应用层收到（UdpEchoServer 收包）
 */
struct HopRecord
{
    double       time;
    uint32_t     nodeId;
    std::string  action;   // TX / RX / GEN / RECV
    Ipv4Address  srcIp;
    Ipv4Address  dstIp;
    uint32_t     ifIndex;  // IPv4 接口编号（TX 时为出接口，RX 时为入接口）
    uint32_t     uid;
};

// 全局路径表：uid -> 按时间顺序排列的 HopRecord 列表
static std::map<uint32_t, std::vector<HopRecord>> g_pathTable;

// 节点编号映射辅助表：节点指针 -> 编号（在 main 里填充）
static std::map<Ptr<Node>, uint32_t> g_nodeIdMap;

// 输出文件路径（在 main 里设置）
static std::string g_traceFile = "results/ospf-ground-5x5-area/echo_paths.txt";

using MetricsAdjList = OspfApp::MetricsAdjList;

void ChangeMetrices (MetricsAdjList* metrices);




// 在文件顶部前向声明区添加
void IpTxCallback (uint32_t nodeId, Ptr<const Packet> packet, Ptr<Ipv4> ipv4, uint32_t ifIndex);
void IpRxCallback (uint32_t nodeId, Ptr<const Packet> packet, Ptr<Ipv4> ipv4, uint32_t ifIndex);
void InstallPathTrace (NodeContainer& nodes);
void PrintPathReport ();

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
  uint32_t p2pDelayMs = 2; // temporary diagnostics: compare 0/2/10ms scenarios
  bool enableOspfDbg = false; // temporary diagnostics
  int32_t ospfDbgNode = -1; // temporary diagnostics: local node filter
  std::string ospfDbgNbrRid = "0.0.0.0"; // temporary diagnostics: neighbor RID filter
  cmd.AddValue ("EnableMonitor", "Enable Flow Monitor", enableFlowMonitor);
  cmd.AddValue ("p2pDelayMs", "P2P link delay in milliseconds (temporary diagnostics)", p2pDelayMs);
  cmd.AddValue ("enableOspfDbg", "Enable temporary OSPF per-neighbor diagnostics", enableOspfDbg);
  cmd.AddValue ("ospfDbgNode", "Temporary OSPFDBG local node-id filter (-1 for all)", ospfDbgNode);
  cmd.AddValue ("ospfDbgNbrRid", "Temporary OSPFDBG neighbor router-id filter (0.0.0.0 for all)",
                ospfDbgNbrRid);
  cmd.Parse (argc, argv);

  // Create results folder
  std::filesystem::path dirName = "results/ospf-ground-5x5";

  try
    {
      std::filesystem::create_directories (dirName);
    }
  catch (const std::filesystem::filesystem_error &e)
    {
      std::cerr << "Error: " << e.what () << std::endl;
    }

  // [PATH-TRACE] 设置输出文件路径
  g_traceFile = dirName / "echo_paths.txt";

  // Create nodes
  NS_LOG_INFO ("Create nodes.");
  NodeContainer ospf_c;
  ospf_c.Create (GRID_HEIGHT * GRID_WIDTH);
 
  // [PATH-TRACE] 建立节点指针 -> 编号映射
  for (uint32_t i = 0; i < ospf_c.GetN (); ++i)
    g_nodeIdMap[ospf_c.Get (i)] = i;

  // ---------- 安装协议栈 ----------
  // OSPF层：使用标准协议栈
  InternetStackHelper internetOspf;
  internetOspf.Install (ospf_c);

  // [PATH-TRACE] 在协议栈安装完成后立即挂载 trace
  InstallPathTrace (ospf_c);

  // We create the channels first without any IP addressing information
  NS_LOG_INFO ("Create channels.");
  PointToPointHelper p2p;
  p2p.SetDeviceAttribute ("DataRate", StringValue ("5Mbps"));
  p2p.SetChannelAttribute ("Delay", StringValue (std::to_string (p2pDelayMs) + "ms"));
  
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
  ospfAppHelper.SetAttribute ("EnableNeighborDiag", BooleanValue (enableOspfDbg));
  ospfAppHelper.SetAttribute ("DiagNodeId", IntegerValue (ospfDbgNode));
  ospfAppHelper.SetAttribute ("DiagNbrRouterId", Ipv4AddressValue (Ipv4Address (ospfDbgNbrRid.c_str ())));

  ApplicationContainer ospfApp = OspfApp::SetAllNodesMetrices(ospfAppHelper, ospf_c, &metrices);
  ospfApp.Start (Seconds (1.0));
  ospfApp.Stop (Seconds (SIM_SECONDS));
  OspfApp::ScheduleUpdateMetrices(ospfApp, ospf_c, &metrices, Seconds (5.0));

  //设置应用层流量发送节点和接收节点
  std::vector<uint32_t> echoServerNodes = {0, 6, 10, 22};
  std::vector<uint32_t> echoClientNodes = {24, 10, 22, 18};
  // User Traffic
  uint16_t port = 9; // well-known echo port number
  UdpEchoServerHelper server (port);

  uint32_t tSize = 1024;
  uint32_t maxPacketCount = 10;
  Time interPacketInterval = Seconds (1.0);

  for(uint16_t i = 0; i < echoServerNodes.size(); i++)
  {
    uint32_t serverNodeId = echoServerNodes[i];
    uint32_t clientNodeId = echoClientNodes[i];

    // 安装服务器应用
    ApplicationContainer serverApp = server.Install(ospf_c.Get(serverNodeId));
    serverApp.Start(Seconds(1.0));
    serverApp.Stop(Seconds(SIM_SECONDS));

    // 直接从服务器节点获取其第一个非回环接口的IPv4地址
    Ptr<Node> serverNode = ospf_c.Get(serverNodeId);
    Ptr<Ipv4> ipv4 = serverNode->GetObject<Ipv4>();
    
    // 接口0通常是loopback，从接口1开始找第一个有效地址
    Ipv4Address serverAddr;
    for(uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ifIndex++)
    {
        if(ipv4->GetNAddresses(ifIndex) > 0)
        {
            serverAddr = ipv4->GetAddress(ifIndex, 0).GetLocal();
            break;
        }
    }

    // 安装客户端应用，使用服务器节点的真实IP
    UdpEchoClientHelper clientHelper(serverAddr, port);
    clientHelper.SetAttribute("MaxPackets", UintegerValue(maxPacketCount));
    clientHelper.SetAttribute("Interval", TimeValue(interPacketInterval));
    clientHelper.SetAttribute("PacketSize", UintegerValue(tSize));

    ApplicationContainer clientApp = clientHelper.Install(ospf_c.Get(clientNodeId));
    clientApp.Start(Seconds(60.0));
    clientApp.Stop(Seconds(SIM_SECONDS));
    
    // 打印确认地址映射（调试用）
    NS_LOG_UNCOND("Flow " << i << ": Client Node " << clientNodeId 
                  << " -> Server Node " << serverNodeId 
                  << " (IP: " << serverAddr << ")");
  }

  // //在50s时更新所有节点的度量值，触发OSPF重新计算路由
  // Simulator::Schedule (Seconds (50), &OspfApp::UpdateAllNodesMetrices, ospfApp, ospf_c, metrices);
  Simulator::Schedule (Seconds (49), PrintMetrices, &metrices);
  Simulator::Schedule (Seconds (50), ChangeMetrices, &metrices);
  Simulator::Schedule (Seconds (51), PrintMetrices, &metrices);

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
  for (uint32_t i : {0u, 24u})
    {
      Ptr<OspfApp> app = DynamicCast<OspfApp> (ospf_c.Get (i)->GetApplication (0));
      Simulator::Schedule (Seconds (49), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) + "_t49.routes");
      Simulator::Schedule (Seconds (54), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) + "_t54.routes");
      Simulator::Schedule (Seconds (56), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) + "_t56.routes");
      Simulator::Schedule (Seconds (60), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) + "_t60.routes");
    }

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

  // [PATH-TRACE] 仿真结束后输出路径报告
  PrintPathReport ();
  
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




// ─────────────────────────────────────────────
// [PATH-TRACE]  辅助函数：获取节点编号
// ─────────────────────────────────────────────
uint32_t
GetNodeId (Ptr<Node> node)
{
    auto it = g_nodeIdMap.find (node);
    if (it != g_nodeIdMap.end ())
        return it->second;
    return UINT32_MAX; // 未知节点
}

// ─────────────────────────────────────────────
// [PATH-TRACE]  IPv4 TX/RX 回调
// ─────────────────────────────────────────────

/**
 * 挂载到每个节点的 Ipv4L3Protocol::Tx trace source。
 * 每当节点向某接口发送 IP 包时触发。
 *
 * @param nodeId  当前节点编号（通过 MakeBoundCallback 绑定）
 * @param header  IP 首部
 * @param packet  净荷（不含 IP 首部）
 * @param ifIndex 出接口编号
 */
void
IpTxCallback (uint32_t nodeId,
              Ptr<const Packet> packet,
              Ptr<Ipv4>         ipv4,
              uint32_t          ifIndex)
{
    // 只追踪 UDP（协议号 17）流量，过滤 OSPF Hello 等控制包
    Ipv4Header hdr;
    Ptr<Packet> copy = packet->Copy ();
    copy->RemoveHeader (hdr);
    if (hdr.GetProtocol () != 17)
        return;

    // 只追踪去往/来自 Echo 服务端口 9 的 UDP 包
    // （通过检查目的地址是否为 10.1.0.1 来粗筛；
    //  更精确的做法是解 UDP 首部，但 Echo 场景下目标明确，此处从简）
    Ipv4Address dst = hdr.GetDestination ();
    Ipv4Address src = hdr.GetSource ();

    uint32_t uid = packet->GetUid ();

    HopRecord rec;
    rec.time    = Simulator::Now ().GetSeconds ();
    rec.nodeId  = nodeId;
    rec.action  = "TX";
    rec.srcIp   = src;
    rec.dstIp   = dst;
    rec.ifIndex = ifIndex;
    rec.uid     = uid;

    g_pathTable[uid].push_back (rec);
}

/**
 * 挂载到每个节点的 Ipv4L3Protocol::Rx trace source。
 * 每当节点从某接口收到 IP 包时触发。
 */
void
IpRxCallback (uint32_t nodeId,
              Ptr<const Packet> packet,
              Ptr<Ipv4>         ipv4,
              uint32_t          ifIndex)
{
    Ipv4Header hdr;
    Ptr<Packet> copy = packet->Copy ();
    copy->RemoveHeader (hdr);
    if (hdr.GetProtocol () != 17)
        return;

    uint32_t uid = packet->GetUid ();

    HopRecord rec;
    rec.time    = Simulator::Now ().GetSeconds ();
    rec.nodeId  = nodeId;
    rec.action  = "RX";
    rec.srcIp   = hdr.GetSource ();
    rec.dstIp   = hdr.GetDestination ();
    rec.ifIndex = ifIndex;
    rec.uid     = uid;

    g_pathTable[uid].push_back (rec);
}

// ─────────────────────────────────────────────
// [PATH-TRACE]  注册所有节点的 trace
// ─────────────────────────────────────────────

/**
 * 为 NodeContainer 中的每个节点挂载 IPv4 TX/RX trace。
 * 必须在 InternetStackHelper::Install() 之后调用。
 */
void
InstallPathTrace (NodeContainer& nodes)
{
    for (uint32_t i = 0; i < nodes.GetN (); ++i)
    {
        Ptr<Node> node = nodes.Get (i);
        uint32_t  nid  = GetNodeId (node);
        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4> ();
        if (!ipv4)
            continue;

        // Ipv4L3Protocol 提供 "Tx" 和 "Rx" 两个 TraceSource
        ipv4->TraceConnectWithoutContext (
            "Tx",
            MakeBoundCallback (&IpTxCallback, nid));
        ipv4->TraceConnectWithoutContext (
            "Rx",
            MakeBoundCallback (&IpRxCallback, nid));
    }
    NS_LOG_INFO ("[PATH-TRACE] Installed IPv4 TX/RX trace on "
                 << nodes.GetN () << " nodes.");
}

// ─────────────────────────────────────────────
// [PATH-TRACE]  输出路径报告
// ─────────────────────────────────────────────

/**
 * 在仿真结束后调用，将 g_pathTable 整理成可读报告写入文件，
 * 同时在控制台打印摘要。
 *
 * 报告格式（每个 uid 一段）：
 *
 *   === Packet UID 42 ===
 *   Direction: 24 -> 0   (REQUEST)
 *   Hops: 8
 *   t=60.00  Node-24  RX  [if=1]  10.1.19.2 -> 10.1.0.1
 *   t=60.00  Node-24  TX  [if=2]  10.1.19.2 -> 10.1.0.1
 *   ...
 *
 *   === Packet UID 43 ===
 *   Direction: 0 -> 24   (REPLY)
 *   ...
 */
void
PrintPathReport ()
{
    std::ofstream ofs (g_traceFile);
    if (!ofs.is_open ())
    {
        NS_LOG_ERROR ("[PATH-TRACE] Cannot open output file: " << g_traceFile);
        return;
    }

    ofs << "=== UDP Echo Path Report ===\n";
    ofs << "Total tracked packet UIDs: " << g_pathTable.size () << "\n\n";

    uint32_t requestCount = 0, replyCount = 0;

    for (auto& [uid, hops] : g_pathTable)
    {
        if (hops.empty ())
            continue;

        // 按时间排序（同时间按 action 字母序，RX < TX）
        std::stable_sort (hops.begin (), hops.end (),
                          [] (const HopRecord& a, const HopRecord& b) {
                              if (a.time != b.time)
                                  return a.time < b.time;
                              return a.action < b.action;
                          });

        // 判断方向：首个 RX/TX 的目的地址
        Ipv4Address dst = hops.front ().dstIp;
        std::string direction;
        if (dst == Ipv4Address ("10.1.0.1"))
        {
            direction = "REQUEST (24 -> 0)";
            ++requestCount;
        }
        else
        {
            direction = "REPLY   (0 -> 24)";
            ++replyCount;
        }

        ofs << "=== Packet UID " << uid << " ===\n";
        ofs << "Direction : " << direction << "\n";
        ofs << "Hop count : " << hops.size () << "\n";
        ofs << std::left
            << std::setw (10) << "Time(s)"
            << std::setw (10) << "Node"
            << std::setw (8)  << "Action"
            << std::setw (6)  << "If"
            << "Src -> Dst\n";
        ofs << std::string (60, '-') << "\n";

        for (const auto& h : hops)
        {
            std::ostringstream src_str, dst_str;
            src_str << h.srcIp;
            dst_str << h.dstIp;

            ofs << std::fixed << std::setprecision (3)
                << std::setw (10) << h.time
                << std::setw (10) << ("Node-" + std::to_string (h.nodeId))
                << std::setw (8)  << h.action
                << std::setw (6)  << ("[" + std::to_string (h.ifIndex) + "]")
                << src_str.str () << " -> " << dst_str.str ()
                << "\n";
        }
        ofs << "\n";
    }

    ofs << "=== Summary ===\n";
    ofs << "REQUEST packets tracked : " << requestCount << "\n";
    ofs << "REPLY   packets tracked : " << replyCount   << "\n";
    ofs.close ();

    // 控制台摘要
    std::cout << "\n[PATH-TRACE] Report written to: " << g_traceFile << "\n";
    std::cout << "[PATH-TRACE] REQUEST packets: " << requestCount
              << "  REPLY packets: " << replyCount << "\n";

    // ── 额外：将每个 UID 的节点跳跃序列单独打印 ──
    std::cout << "\n[PATH-TRACE] Node-hop sequences:\n";
    for (auto& [uid, hops] : g_pathTable)
    {
        if (hops.empty ())
            continue;

        // 去重：相同 nodeId 连续出现时只保留第一次（RX+TX 同节点算一跳）
        std::vector<uint32_t> nodePath;
        for (const auto& h : hops)
        {
            if (nodePath.empty () || nodePath.back () != h.nodeId)
                nodePath.push_back (h.nodeId);
        }

        std::cout << "  UID " << std::setw (5) << uid << " : ";
        for (size_t k = 0; k < nodePath.size (); ++k)
        {
            std::cout << nodePath[k];
            if (k + 1 < nodePath.size ())
                std::cout << " -> ";
        }
        std::cout << "\n";
    }
}
