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
static std::string g_traceFile = "results/ospf-three-nodes-link-down-echo/echo_paths.txt";

// 在文件顶部前向声明区添加
void IpTxCallback (uint32_t nodeId, Ptr<const Packet> packet, Ptr<Ipv4> ipv4, uint32_t ifIndex);
void IpRxCallback (uint32_t nodeId, Ptr<const Packet> packet, Ptr<Ipv4> ipv4, uint32_t ifIndex);
void InstallPathTrace (NodeContainer& nodes);
void PrintPathReport ();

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
  std::filesystem::path dirName = "results/ospf-three-nodes-link-down-echo";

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
 
  // Here, we will explicitly create four nodes.  In more sophisticated
  // topologies, we could configure a node factory.
  NS_LOG_INFO ("Create nodes.");
  NodeContainer c;
  c.Create (3);
  NodeContainer n0n1 = NodeContainer (c.Get (0), c.Get (1));
  NodeContainer n1n2 = NodeContainer (c.Get (1), c.Get (2));
  NodeContainer n2n0 = NodeContainer (c.Get (2), c.Get (0));

  // [PATH-TRACE] 建立节点指针 -> 编号映射
  for (uint32_t i = 0; i < c.GetN (); ++i)
    g_nodeIdMap[c.Get (i)] = i;

  InternetStackHelper internet;
  internet.Install (c);

  // [PATH-TRACE] 在协议栈安装完成后立即挂载 trace
  InstallPathTrace (c);

  // We create the channels first without any IP addressing information
  NS_LOG_INFO ("Create channels.");
  PointToPointHelper p2p;
  p2p.SetDeviceAttribute ("DataRate", StringValue ("5Mbps"));
  p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));

  NetDeviceContainer d0d1 = p2p.Install (n0n1);
  NetDeviceContainer d1d2 = p2p.Install (n1n2);
  NetDeviceContainer d2d0 = p2p.Install (n2n0);
  // Later, we add IP addresses.

  NS_LOG_INFO ("Assign IP Addresses.");
  Ipv4AddressHelper ipv4 ("10.1.0.0", "255.255.255.0");
  ipv4.Assign (d0d1);
  ipv4.NewNetwork();
  ipv4.Assign (d1d2);
  ipv4.NewNetwork();
  ipv4.Assign (d2d0);

  MetricsAdjList metrices (c.GetN ());
  SetSymmetricMetric (&metrices, 0, 1, 1);
  SetSymmetricMetric (&metrices, 1, 2, 1);
  SetSymmetricMetric (&metrices, 2, 0, 100);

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
  
  //设置应用层流量发送节点和接收节点
  std::vector<uint32_t> echoServerNodes = {0,2};
  std::vector<uint32_t> echoClientNodes = {2,0};
  // User Traffic
  uint16_t port = 9; // well-known echo port number
  UdpEchoServerHelper server (port);

  uint32_t tSize = 1024;
  uint32_t maxPacketCount = 10;
  Time interPacketInterval = Seconds (5.0);

  for(uint16_t i = 0; i < echoServerNodes.size(); i++)
  {
    uint32_t serverNodeId = echoServerNodes[i];
    uint32_t clientNodeId = echoClientNodes[i];

    // 安装服务器应用
    ApplicationContainer serverApp = server.Install(c.Get(serverNodeId));
    serverApp.Start(Seconds(1.0));
    serverApp.Stop(Seconds(SIM_SECONDS));

    // 直接从服务器节点获取其第一个非回环接口的IPv4地址
    Ptr<Node> serverNode = c.Get(serverNodeId);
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

    ApplicationContainer clientApp = clientHelper.Install(c.Get(clientNodeId));
    clientApp.Start(Seconds(25.0));
    clientApp.Stop(Seconds(SIM_SECONDS));
    
    // 打印确认地址映射（调试用）
    NS_LOG_UNCOND("Flow " << i << ": Client Node " << clientNodeId 
                  << " -> Server Node " << serverNodeId 
                  << " (IP: " << serverAddr << ")");
  }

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

  // [PATH-TRACE] 仿真结束后输出路径报告
  PrintPathReport ();
  
  return 0;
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
