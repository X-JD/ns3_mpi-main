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

//待修改：1.OSPF和RIP协议在同一节点上运行（完成）

// ===== 头文件引入 =====
#include "ns3/applications-module.h"    // 引入ns3应用层模块（包含UdpEchoClient/Server等）
#include "ns3/core-module.h"            // 引入ns3核心模块（包含Simulator、Time等基础组件）
#include "ns3/flow-monitor-helper.h"    // 引入流量监控助手，用于统计网络流量数据
#include "ns3/internet-module.h"        // 引入Internet协议栈模块（IPv4、TCP、UDP等）
#include "ns3/network-module.h"         // 引入网络模块（Node、NetDevice、Channel等）
#include "ns3/point-to-point-module.h"  // 引入点对点链路模块
#include "ns3/ospf-app-helper.h"        // 引入OSPF应用助手，用于便捷安装OSPF协议
#include "ns3/ospf-app.h"               // 引入OSPF应用核心类
#include "ns3/rip-helper.h"             // 引入RIP路由协议助手
#include "ns3/rip.h"                    // 引入RIP路由协议核心类

#include <cassert>      // 引入断言库，用于运行时条件检查
#include <fstream>      // 引入文件流库，用于文件读写
#include <iostream>     // 引入标准输入输出流库
#include <string>       // 引入字符串库
#include <filesystem>   // 引入C++17文件系统库，用于目录操作
#include <set>          // 引入集合容器库，用于存储不重复的接口索引


/*
 * OSPF and RIP coexistence example
 *
 * ========================================================
       OSPF-RIP 双层网格仿真网络拓扑 (ospf-rip.cc)
========================================================

【OSPF 层】  3×3 网格   IP: 10.1.x.0/24
┌─────────────────────────────────────┐
│  N0(border) ─── O1 ─── O2           │
│      │           │       │          │
│     O3 ─────── O4 ─── O5            │
│      │           │       │          │
│     O6 ─────── O7 ─── O8            │
│                                     │
│  节点数: 9 (ospf_c)                 │
│  链路数: 12  (6水平 + 6垂直)         │
│  子网:  10.1.0.0/24 ~ 10.1.11.0/24  │
└─────────────────────────────────────┘
         ↕  路由再分发（N0/R0 边界节点）
         ↕  RIP → OSPF: 广播 10.2.0.0/16 汇总路由
         ↕  OSPF → RIP: 设置默认路由指向 OSPF 侧下一跳
┌─────────────────────────────────────┐
│ 【RIP 层】  3×3 网格  IP: 10.2.x.0/24│
│  R0(border) ─── R1 ─── R2           │
│      │           │       │          │
│     R3 ─────── R4 ─── R5            │
│      │           │       │          │
│     R6 ─────── R7 ─── R8            │
│                                     │
│  节点数: 9 (rip_c)                   │
│  链路数: 12  (6水平 + 6垂直)         │
│  子网:  10.2.0.0/24 ~ 10.2.11.0/24  │
└─────────────────────────────────────┘

【关键设计】
  ★ N0 = R0：同一物理节点，同时安装 OSPF App + RIP 协议栈
  ★ 其余 OSPF 节点(O1-O8)：仅安装 InternetStackHelper（标准栈）
  ★ RIP节点(R0-R8)：安装 RipHelper + StaticRoutingHelper（优先级10）
  ★ 链路参数: DataRate=5Mbps, Delay=2ms, SIM=100s
========================================================
 * 
 */

using namespace ns3;    // 使用ns3命名空间，避免每次都写 ns3::

NS_LOG_COMPONENT_DEFINE ("OspfRip");   // 定义日志组件，名称为"OspfRip"，用于控制该文件的日志输出

Ipv4Address ospfHelloAddress ("224.0.0.5");  // 定义OSPF Hello报文的组播地址（224.0.0.5是OSPF All Routers组播地址）

// ===== 全局常量定义 =====
const uint32_t GRID_HEIGHT = 3;      // 网格高度（行数），即每层网格有3行节点
const uint32_t GRID_WIDTH = 3;       // 网格宽度（列数），即每层网格有3列节点
const uint32_t NUM_LAYERS = 2;       // 网络层数：OSPF层 + RIP层共两层
const uint32_t SIM_SECONDS = 100;    // 仿真总时长，单位为秒

// ===== 跨域UDP流量计数全局变量 =====
static uint32_t g_ospfToRipTx = 0;   // OSPF域→RIP域方向：已发送的UDP报文数量
static uint32_t g_ospfToRipRx = 0;   // OSPF域→RIP域方向：已收到回显的UDP报文数量
static uint32_t g_ripToOspfTx = 0;   // RIP域→OSPF域方向：已发送的UDP报文数量
static uint32_t g_ripToOspfRx = 0;   // RIP域→OSPF域方向：已收到回显的UDP报文数量

// ===== 回调函数：统计OSPF→RIP方向发送的报文数 =====
static void
CountOspfToRipTx (Ptr<const Packet>)   // 参数为发送的数据包指针（此处不使用包内容，只计数）
{
  ++g_ospfToRipTx;   // 每次Tx事件触发时，OSPF→RIP发送计数器加1
}

// ===== 回调函数：统计OSPF→RIP方向收到的回显报文数 =====
static void
CountOspfToRipRx (Ptr<const Packet>)   // 参数为接收的数据包指针（此处不使用包内容，只计数）
{
  ++g_ospfToRipRx;   // 每次Rx事件触发时，OSPF→RIP接收计数器加1
}

// ===== 回调函数：统计RIP→OSPF方向发送的报文数 =====
static void
CountRipToOspfTx (Ptr<const Packet>)   // 参数为发送的数据包指针（此处不使用包内容，只计数）
{
  ++g_ripToOspfTx;   // 每次Tx事件触发时，RIP→OSPF发送计数器加1
}

// ===== 回调函数：统计RIP→OSPF方向收到的回显报文数 =====
static void
CountRipToOspfRx (Ptr<const Packet>)   // 参数为接收的数据包指针（此处不使用包内容，只计数）
{
  ++g_ripToOspfRx;   // 每次Rx事件触发时，RIP→OSPF接收计数器加1
}

// ===== 辅助函数：在指定节点上查找属于某个IP前缀的接口地址 =====
static Ipv4Address
FindAddressInPrefix (Ptr<Node> node, Ipv4Address prefix, Ipv4Mask mask)
// 参数：node=目标节点；prefix=目标前缀（如10.1.0.0）；mask=子网掩码（如255.255.0.0）
{
  Ptr<Ipv4> ipv4 = node->GetObject<Ipv4> ();            // 获取该节点的IPv4协议对象
  for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces (); ++ifIndex)  // 从接口1开始遍历（接口0为loopback）
    {
      if (ipv4->GetNAddresses (ifIndex) == 0)   // 若该接口没有配置IP地址则跳过
        {
          continue;
        }
      Ipv4Address local = ipv4->GetAddress (ifIndex, 0).GetLocal ();         // 获取该接口的第一个本地IP地址
      if (local.CombineMask (mask) == prefix)   // 将地址与掩码做与运算，判断是否属于目标前缀
        {
          return local;   // 找到匹配地址，直接返回
        }
    }
  return Ipv4Address::GetAny ();   // 未找到匹配地址，返回0.0.0.0（任意地址）表示失败
}

// ===== 仿真结束前打印UDP Echo跨域连通性统计摘要 =====
static void
PrintUdpEchoSummary ()
{
  NS_LOG_UNCOND ("UDPEcho summary OSPF->RIP tx=" << g_ospfToRipTx
                                                 << ", echo-rx=" << g_ospfToRipRx);
  // 无条件输出（不受日志级别限制）：OSPF域→RIP域方向的发送数与接收数
  NS_LOG_UNCOND ("UDPEcho summary RIP->OSPF tx=" << g_ripToOspfTx
                                                 << ", echo-rx=" << g_ripToOspfRx);
  // 无条件输出：RIP域→OSPF域方向的发送数与接收数
}

int
main (int argc, char *argv[])
{
  // Users may find it convenient to turn on explicit debugging
  // for selected modules; the below lines suggest how to do this
  LogComponentEnable ("OspfRip", LOG_LEVEL_INFO);   // 启用"OspfRip"日志组件，级别为INFO（输出INFO及以上的日志）
  // Set up some default values for the simulation.  Use the

  // DefaultValue::Bind ("DropTailQueue::m_maxPackets", 30);

  // Allow the user to override any of the defaults and the above
  // DefaultValue::Bind ()s at run-time, via command-line arguments
  CommandLine cmd (__FILE__);                              // 创建命令行解析对象，绑定当前源文件名
  bool enableFlowMonitor = false;                          // 定义流量监控开关，默认关闭
  cmd.AddValue ("EnableMonitor", "Enable Flow Monitor", enableFlowMonitor);  // 注册命令行参数"--EnableMonitor"
  cmd.Parse (argc, argv);                                  // 解析实际传入的命令行参数

  // Create results folder
  std::filesystem::path dirName = "results/ospf-rip";     // 定义仿真结果输出目录路径

  try
    {
      std::filesystem::create_directories (dirName);       // 递归创建输出目录（若已存在则不报错）
    }
  catch (const std::filesystem::filesystem_error &e)
    {
      std::cerr << "Error: " << e.what () << std::endl;   // 若目录创建失败，打印错误信息到标准错误流
    }

  // Create nodes
  NS_LOG_INFO ("Create nodes.");                           // 输出INFO级日志：正在创建节点
  NodeContainer ospf_c;                                    // 声明OSPF层节点容器
  ospf_c.Create (GRID_HEIGHT * GRID_WIDTH);                // 创建9个OSPF层节点（3×3网格）
  // RIP uses the same physical gateway node as OSPF (node 0), plus 8 RIP-only nodes.
  NodeContainer rip_only_c;                                // 声明仅属于RIP层的节点容器（不含边界节点）
  rip_only_c.Create (GRID_HEIGHT * GRID_WIDTH - 1);        // 创建8个纯RIP节点（9个RIP节点减去1个共享边界节点）
  NodeContainer rip_c;                                     // 声明完整的RIP层节点容器（含边界节点）
  rip_c.Add (ospf_c.Get (0));                              // 将OSPF层节点0（边界节点）加入RIP容器，实现节点复用
  for (uint32_t i = 0; i < rip_only_c.GetN (); ++i)       // 遍历8个纯RIP节点
    {
      rip_c.Add (rip_only_c.Get (i));                      // 将每个纯RIP节点依次加入RIP层容器
    }

  NodeContainer ospf_no_gateway_c;                         // 声明不含边界节点的OSPF节点容器（O1~O8）
  for (uint32_t i = 1; i < ospf_c.GetN (); ++i)           // 从索引1开始遍历，跳过边界节点（索引0）
    {
      ospf_no_gateway_c.Add (ospf_c.Get (i));              // 将O1~O8逐一加入非网关OSPF节点容器
    }

  // ---------- 安装协议栈 ----------
  // OSPF nodes (except the shared border node) use standard internet stack.
  InternetStackHelper internetOspf;                        // 创建标准Internet协议栈助手
  internetOspf.Install (ospf_no_gateway_c);                // 在O1~O8上安装标准Internet协议栈（IPv4+TCP+UDP）

  // RIP层：使用带RIP路由协议的协议栈
  RipHelper ripHelper;                                     // 创建RIP路由协议助手
  Ipv4StaticRoutingHelper staticRoutingHelper;             // 创建静态路由助手（用于手动配置路由）
  Ipv4ListRoutingHelper listRoutingHelper;                 // 创建路由协议列表助手（支持多协议共存）
  listRoutingHelper.Add (staticRoutingHelper, 0);          // 将静态路由加入列表，优先级为0（最高）
  listRoutingHelper.Add (ripHelper, 10);                   // 将RIP路由加入列表，优先级为10（次于静态路由）

  InternetStackHelper internetRip;                         // 创建用于RIP节点的Internet协议栈助手
  internetRip.SetRoutingHelper (listRoutingHelper);        // 设置该协议栈使用"静态路由+RIP"复合路由
  // Install RIP-capable stack on RIP layer and the shared border node.
  internetRip.Install (rip_c);                             // 在所有RIP层节点（含边界节点R0）上安装带RIP的协议栈

  // We create the channels first without any IP addressing information
  NS_LOG_INFO ("Create channels.");                        // 输出INFO日志：正在创建信道
  PointToPointHelper p2p;                                  // 创建点对点链路助手
  p2p.SetDeviceAttribute ("DataRate", StringValue ("5Mbps"));   // 设置链路带宽为5Mbps
  p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));       // 设置链路传播时延为2ms
  
  // 辅助函数：获取网格中节点的索引
  // (row, col) -> index
  // 0 1 2
  // 3 4 5
  // 6 7 8

  NetDeviceContainer ospf_nd;   // 声明OSPF层网络设备容器，用于收集所有OSPF链路两端的网络设备
  NetDeviceContainer rip_nd;    // 声明RIP层网络设备容器，用于收集所有RIP链路两端的网络设备

  // 连接OSPF层的3x3网格
  // 水平连接 (每行相邻节点)
  for (uint32_t row = 0; row < GRID_HEIGHT; row++)         // 遍历3行
  {
    for (uint32_t col = 0; col < GRID_WIDTH - 1; col++)    // 遍历每行中相邻的列对（0-1、1-2）
    {
      uint32_t i = row * GRID_WIDTH + col;                 // 计算左节点在容器中的线性索引
      uint32_t j = row * GRID_WIDTH + col + 1;             // 计算右节点在容器中的线性索引
      ospf_nd.Add(p2p.Install(ospf_c.Get(i), ospf_c.Get(j)));  // 在节点i和j之间安装p2p链路并收集设备
    }
  }

  // 垂直连接 (每列相邻节点)
  for (uint32_t row = 0; row < GRID_HEIGHT - 1; row++)     // 遍历相邻的行对（0-1、1-2）
  {
    for (uint32_t col = 0; col < GRID_WIDTH; col++)         // 遍历3列
    {
      uint32_t i = row * GRID_WIDTH + col;                 // 计算上节点在容器中的线性索引
      uint32_t j = (row + 1) * GRID_WIDTH + col;           // 计算下节点在容器中的线性索引
      ospf_nd.Add(p2p.Install(ospf_c.Get(i), ospf_c.Get(j)));  // 在节点i和j之间安装p2p链路并收集设备
    }
  }

  // 连接RIP层的3x3网格
  // 水平连接
  for (uint32_t row = 0; row < GRID_HEIGHT; row++)         // 遍历3行
  {
    for (uint32_t col = 0; col < GRID_WIDTH - 1; col++)    // 遍历每行中相邻的列对
    {
      uint32_t i = row * GRID_WIDTH + col;                 // 计算左节点线性索引
      uint32_t j = row * GRID_WIDTH + col + 1;             // 计算右节点线性索引
      rip_nd.Add(p2p.Install(rip_c.Get(i), rip_c.Get(j)));     // 在RIP节点i和j之间安装p2p链路并收集设备
    }
  }

  // 垂直连接
  for (uint32_t row = 0; row < GRID_HEIGHT - 1; row++)     // 遍历相邻的行对
  {
    for (uint32_t col = 0; col < GRID_WIDTH; col++)         // 遍历3列
    {
      uint32_t i = row * GRID_WIDTH + col;                 // 计算上节点线性索引
      uint32_t j = (row + 1) * GRID_WIDTH + col;           // 计算下节点线性索引
      rip_nd.Add(p2p.Install(rip_c.Get(i), rip_c.Get(j)));     // 在RIP节点i和j之间安装p2p链路并收集设备
    }
  }

  NS_LOG_INFO ("Total Net Devices Installed: " << ospf_nd.GetN () + rip_nd.GetN ());
  // 输出INFO日志：打印OSPF层和RIP层总共安装的网络设备数量

  // OSPF层：10.1.x.0/24，每条链路一个 /24 子网
  NS_LOG_INFO ("Assigning IP Addresses.");    // 输出INFO日志：正在分配IP地址
  Ipv4AddressHelper ipv4Ospf;                // 创建OSPF层的IPv4地址分配助手
  for (uint32_t i = 0; i < ospf_nd.GetN (); i += 2)   // 每条链路对应2个网络设备，步长为2
    {
      NetDeviceContainer link;               // 临时容器，存储当前链路的两个网络设备
      link.Add (ospf_nd.Get (i));            // 添加链路的第一个设备（链路一端）
      link.Add (ospf_nd.Get (i + 1));        // 添加链路的第二个设备（链路另一端）
      ipv4Ospf.SetBase (
          Ipv4Address (0x0A010000 + (i / 2 << 8)),  // 计算子网基地址：10.1.(链路序号).0（如10.1.0.0、10.1.1.0...）
          "255.255.255.0");                  // 设置子网掩码为/24
      ipv4Ospf.Assign (link);               // 为该链路的两个接口分配连续的IP地址
    }

  // RIP层：10.2.x.0/24，每条链路一个 /24 子网
  Ipv4AddressHelper ipv4Rip;                 // 创建RIP层的IPv4地址分配助手
  for (uint32_t i = 0; i < rip_nd.GetN (); i += 2)    // 每条链路对应2个网络设备，步长为2
    {
      NetDeviceContainer link;               // 临时容器，存储当前链路的两个网络设备
      link.Add (rip_nd.Get (i));             // 添加链路的第一个设备
      link.Add (rip_nd.Get (i + 1));         // 添加链路的第二个设备
      ipv4Rip.SetBase (
          Ipv4Address (0x0A020000 + (i / 2 << 8)),  // 计算子网基地址：10.2.(链路序号).0（如10.2.0.0、10.2.1.0...）
          "255.255.255.0");                  // 设置子网掩码为/24
      ipv4Rip.Assign (link);                // 为该链路的两个接口分配连续的IP地址
    }
  
  NS_LOG_INFO ("Configuring default routes.");   // 输出INFO日志：正在配置默认路由
  Ipv4StaticRoutingHelper ipv4RoutingHelper;     // 创建IPv4静态路由助手（此处备用，后续直接用ipv4Static）

  // 为OSPF层配置默认路由
  NS_LOG_INFO ("Configuring OSPF routes.");      // 输出INFO日志：正在配置OSPF路由
  OspfAppHelper ospfAppHelper;                   // 创建OSPF应用助手
  ospfAppHelper.SetAttribute ("HelloInterval", TimeValue (Seconds (10)));
  // 设置OSPF Hello报文发送间隔为10秒
  ospfAppHelper.SetAttribute ("HelloAddress", Ipv4AddressValue (ospfHelloAddress));
  // 设置OSPF Hello报文的目的组播地址（224.0.0.5）
  ospfAppHelper.SetAttribute ("RouterDeadInterval", TimeValue (Seconds (30)));
  // 设置OSPF路由器失效间隔为30秒（超过此时间未收到Hello则认为邻居失效）
  ospfAppHelper.SetAttribute ("LSUInterval", TimeValue (Seconds (5)));
  // 设置链路状态更新（LSU）报文发送间隔为5秒

  // Install OSPF on non-border nodes via helper.
  ApplicationContainer ospfApp = ospfAppHelper.Install (ospf_no_gateway_c);
  // 在O1~O8上安装OSPF应用，返回应用容器

  // Shared border node performs redistribution between OSPF/RIP.
  Ptr<Node> borderNode = ospf_c.Get (0);               // 获取边界节点（N0=R0，OSPF节点0）的指针
  Ptr<Ipv4> borderIpv4 = borderNode->GetObject<Ipv4> ();  // 获取边界节点的IPv4协议对象
  uint32_t borderOspfIf = 0;                           // 记录边界节点第一个OSPF侧接口索引，初始化为0
  uint32_t borderRipIf = 0;                            // 记录边界节点第一个RIP侧接口索引，初始化为0
  std::set<uint32_t> borderOspfIfs;                    // 存储边界节点所有OSPF侧接口索引的集合
  for (uint32_t i = 1; i < borderIpv4->GetNInterfaces (); ++i)  // 遍历边界节点所有非loopback接口
    {
      auto local = borderIpv4->GetAddress (i, 0).GetLocal ();    // 获取第i个接口的本地IP地址
      if (local.CombineMask (Ipv4Mask ("255.255.0.0")) == Ipv4Address ("10.1.0.0"))
        // 判断该接口地址是否属于10.1.0.0/16前缀（OSPF域）
        {
          borderOspfIfs.insert (i);                    // 将该接口加入OSPF侧接口集合
          if (borderOspfIf == 0)
            {
              borderOspfIf = i;                        // 记录第一个OSPF侧接口索引（用于RouterID等）
            }
        }
      if (local.CombineMask (Ipv4Mask ("255.255.0.0")) == Ipv4Address ("10.2.0.0") &&
          borderRipIf == 0)
        // 判断该接口地址是否属于10.2.0.0/16前缀（RIP域），且尚未记录RIP侧接口
        {
          borderRipIf = i;                             // 记录第一个RIP侧接口索引
        }
    }

  // Manually install OSPF on border, binding only loopback + OSPF-side interfaces.
  NetDeviceContainer borderOspfDevs;                   // 创建边界节点OSPF应用所绑定的设备容器
  borderOspfDevs.Add (borderNode->GetDevice (0));      // 添加loopback设备（设备0）
  for (auto ifIndex : borderOspfIfs)                   // 遍历所有OSPF侧接口
    {
      borderOspfDevs.Add (borderIpv4->GetNetDevice (ifIndex));  // 将对应的网络设备加入绑定容器
    }

  Ipv4StaticRoutingHelper ipv4Static;                  // 创建IPv4静态路由助手（用于获取边界节点静态路由对象）
  Ptr<Ipv4StaticRouting> borderStatic = ipv4Static.GetStaticRouting (borderIpv4);
  // 获取边界节点的静态路由对象（OSPF App通过它写入路由条目）
  Ptr<OspfApp> borderOspfApp = CreateObject<OspfApp> ();  // 手动创建边界节点的OSPF应用对象
  borderOspfApp->SetAttribute ("HelloInterval", TimeValue (Seconds (10)));
  // 设置边界节点OSPF Hello间隔为10秒（与其他节点保持一致）
  borderOspfApp->SetAttribute ("HelloAddress", Ipv4AddressValue (ospfHelloAddress));
  // 设置边界节点OSPF Hello目的组播地址
  borderOspfApp->SetAttribute ("RouterDeadInterval", TimeValue (Seconds (30)));
  // 设置边界节点OSPF路由器失效间隔为30秒
  borderOspfApp->SetAttribute ("LSUInterval", TimeValue (Seconds (5)));
  // 设置边界节点OSPF LSU间隔为5秒
  borderOspfApp->SetRouting (borderStatic);            // 将静态路由对象绑定到边界OSPF App，用于路由表更新
  if (borderOspfIf != 0)
    {
      borderOspfApp->SetRouterId (borderIpv4->GetAddress (borderOspfIf, 0).GetAddress ());
      // 使用OSPF侧第一个接口的IP地址作为该路由器的OSPF Router ID
    }
  borderNode->AddApplication (borderOspfApp);          // 将OSPF App安装到边界节点
  borderOspfApp->SetBoundNetDevices (borderOspfDevs);  // 限制OSPF App仅在loopback+OSPF侧设备上运行
  ospfApp.Add (borderOspfApp);                         // 将边界节点OSPF App加入统一的应用容器，便于统一启停

  ospfAppHelper.ConfigureReachablePrefixesFromInterfaces (ospf_c);
  // 根据各节点接口地址自动配置各OSPF节点应当通告的直连前缀

  // Keep only OSPF-side connected prefixes on border's OSPF advertisement.
  if (borderOspfApp != nullptr)
    {
      std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> borderReachable;
      // 声明可达地址列表：元组格式为(接口索引, 目的网络, 掩码, 本地地址, 度量值)
      for (auto ifIndex : borderOspfIfs)               // 仅遍历边界节点的OSPF侧接口
        {
          auto ifAddr = borderIpv4->GetAddress (ifIndex, 0);  // 获取该接口的地址信息
          auto addr = ifAddr.GetAddress ();             // 提取接口的主机IP地址
          auto mask = ifAddr.GetMask ();                // 提取接口的子网掩码
          auto dest = addr.CombineMask (mask);          // 计算网络地址（目的前缀）
          borderReachable.emplace_back (ifIndex, dest.Get (), mask.Get (), addr.Get (), 1);
          // 将 (接口索引, 目的网络整数, 掩码整数, 本地地址整数, 度量=1) 加入列表
        }
      borderOspfApp->SetReachableAddresses (std::move (borderReachable));
      // 设置边界节点OSPF App仅通告OSPF侧直连前缀，避免将RIP侧前缀也注入OSPF域
    }

  // Exclude OSPF-side interfaces from RIP on border to prevent cross-protocol leakage.
  Ptr<Rip> borderRip = nullptr;                        // 声明指向边界节点RIP协议对象的指针，初始为空
  Ptr<Ipv4RoutingProtocol> borderProto = borderIpv4->GetRoutingProtocol ();
  // 获取边界节点当前配置的顶层路由协议对象
  borderRip = DynamicCast<Rip> (borderProto);          // 尝试将顶层协议直接转型为Rip
  if (borderRip == nullptr)
    // 若顶层协议不是Rip（实际上是Ipv4ListRouting），则进入列表中查找
    {
      Ptr<Ipv4ListRouting> list = DynamicCast<Ipv4ListRouting> (borderProto);
      // 将顶层协议转型为Ipv4ListRouting（复合路由协议列表）
      if (list != nullptr)
        {
          for (uint32_t j = 0; j < list->GetNRoutingProtocols (); ++j)
            // 遍历列表中的所有路由协议
            {
              int16_t priority = 0;                    // 临时变量，接收各协议的优先级
              Ptr<Ipv4RoutingProtocol> p = list->GetRoutingProtocol (j, priority);
              // 获取列表中第j个路由协议及其优先级
              borderRip = DynamicCast<Rip> (p);        // 尝试转型为Rip
              if (borderRip != nullptr)
                {
                  break;                               // 找到RIP协议对象，退出循环
                }
            }
        }
    }
  if (borderRip != nullptr && !borderOspfIfs.empty ())
    // 确认找到RIP对象且存在OSPF侧接口后才执行隔离操作
    {
      borderRip->SetInterfaceExclusions (borderOspfIfs);
      // 告知RIP协议排除所有OSPF侧接口，不在这些接口上发送/接收RIP报文
      for (auto ifIndex : borderOspfIfs)               // 遍历所有OSPF侧接口
        {
          borderRip->NotifyInterfaceDown (ifIndex);    // 通知RIP协议将该接口视为"关闭"，彻底隔离
        }
    }

  if (borderOspfApp != nullptr && borderOspfIf != 0)
    {
      // Advertise RIP domain summary into OSPF domain.
      borderOspfApp->AddReachableAddress (borderOspfIf,
                                          Ipv4Address ("10.2.0.0"),
                                          Ipv4Mask ("255.255.0.0"),
                                          Ipv4Address::GetAny (),
                                          1);
      // 向OSPF域注入RIP域的汇总路由：从OSPF侧接口通告10.2.0.0/16，度量值为1，下一跳为任意（由OSPF计算）
    }

  Ipv4Address borderOspfNextHop = Ipv4Address::GetAny ();
  // 初始化边界节点OSPF侧下一跳地址（将用于设置RIP默认路由）
  if (borderOspfIf != 0)
    {
      Ptr<NetDevice> localDev = borderIpv4->GetNetDevice (borderOspfIf);
      // 获取边界节点OSPF侧第一个接口对应的网络设备
      Ptr<Channel> ch = localDev->GetChannel ();       // 获取该设备所连接的信道
      if (ch != nullptr)
        {
          for (uint32_t d = 0; d < ch->GetNDevices (); ++d)   // 遍历信道上的所有设备
            {
              Ptr<NetDevice> remoteDev = ch->GetDevice (d);    // 获取信道上第d个设备
              if (remoteDev == nullptr || remoteDev == localDev)
                {
                  continue;                            // 跳过空设备或边界节点自己的设备
                }
              Ptr<Ipv4> remoteIpv4 = remoteDev->GetNode ()->GetObject<Ipv4> ();
              // 获取远端设备所属节点的IPv4对象
              borderOspfNextHop =
                  remoteIpv4->GetAddress (remoteDev->GetIfIndex (), 0).GetLocal ();
              // 取远端接口的IP地址作为OSPF域侧的下一跳地址
              break;                                   // 找到下一跳后立即退出循环
            }
        }
    }
  if (borderOspfIf != 0 && borderOspfNextHop != Ipv4Address::GetAny ())
    {
      // Advertise OSPF reachability into RIP via default route.
      ripHelper.SetDefaultRouter (borderNode, borderOspfNextHop, borderOspfIf);
      // 在边界节点上为RIP域设置默认路由：下一跳指向OSPF侧相邻节点，
      // 使RIP域节点可通过默认路由将流量转发至OSPF域
    }

  // Cross-domain UDPEcho validation traffic.
  Ipv4Address ospfEdgeAddress =
      FindAddressInPrefix (ospf_c.Get (8), Ipv4Address ("10.1.0.0"), Ipv4Mask ("255.255.0.0"));
  // 获取OSPF层边缘节点O8（网格右下角）上属于10.1.0.0/16前缀的接口地址，作为UDP Echo服务器地址
  Ipv4Address ripEdgeAddress =
      FindAddressInPrefix (rip_c.Get (8), Ipv4Address ("10.2.0.0"), Ipv4Mask ("255.255.0.0"));
  // 获取RIP层边缘节点R8（网格右下角）上属于10.2.0.0/16前缀的接口地址，作为UDP Echo服务器地址
  NS_ABORT_MSG_IF (ospfEdgeAddress == Ipv4Address::GetAny () ||
                       ripEdgeAddress == Ipv4Address::GetAny (),
                   "Failed to discover endpoint addresses for UDPEcho");
  // 若任意一个边缘地址为空（未找到），则终止仿真并输出错误信息

  const uint16_t ospfToRipPort = 9000;   // 定义OSPF→RIP测试流量使用的端口号（服务部署在RIP侧）
  const uint16_t ripToOspfPort = 9001;   // 定义RIP→OSPF测试流量使用的端口号（服务部署在OSPF侧）

  UdpEchoServerHelper ripServer (ospfToRipPort);             // 在9000端口创建UDP回显服务器助手
  ApplicationContainer ripServerApp = ripServer.Install (rip_c.Get (8));
  // 将UDP回显服务器安装在RIP边缘节点R8上
  ripServerApp.Start (Seconds (20.0));                       // 服务器在仿真第20秒启动
  ripServerApp.Stop (Seconds (SIM_SECONDS - 1));             // 服务器在仿真第99秒停止

  UdpEchoClientHelper ospfClient (ripEdgeAddress, ospfToRipPort);
  // 创建UDP回显客户端助手，目标为RIP边缘节点R8的地址和9000端口
  ospfClient.SetAttribute ("MaxPackets", UintegerValue (5));     // 设置最多发送5个数据包
  ospfClient.SetAttribute ("Interval", TimeValue (Seconds (1.0)));  // 设置发包间隔为1秒
  ospfClient.SetAttribute ("PacketSize", UintegerValue (64));    // 设置数据包大小为64字节
  ApplicationContainer ospfClientApp = ospfClient.Install (ospf_c.Get (8));
  // 将UDP回显客户端安装在OSPF边缘节点O8上（跨域发包：OSPF→RIP）
  ospfClientApp.Start (Seconds (30.0));                      // 客户端在第30秒开始发包（此时路由已收敛）
  ospfClientApp.Stop (Seconds (40.0));                       // 客户端在第40秒停止
  Ptr<UdpEchoClient> ospfClientPtr = DynamicCast<UdpEchoClient> (ospfClientApp.Get (0));
  // 获取OSPF→RIP UDP回显客户端的原始指针，用于连接Trace回调
  ospfClientPtr->TraceConnectWithoutContext ("Tx", MakeCallback (&CountOspfToRipTx));
  // 将发送事件Trace连接到CountOspfToRipTx计数函数
  ospfClientPtr->TraceConnectWithoutContext ("Rx", MakeCallback (&CountOspfToRipRx));
  // 将接收事件Trace连接到CountOspfToRipRx计数函数

  UdpEchoServerHelper ospfServer (ripToOspfPort);            // 在9001端口创建UDP回显服务器助手
  ApplicationContainer ospfServerApp = ospfServer.Install (ospf_c.Get (8));
  // 将UDP回显服务器安装在OSPF边缘节点O8上
  ospfServerApp.Start (Seconds (20.0));                      // 服务器在第20秒启动
  ospfServerApp.Stop (Seconds (SIM_SECONDS - 1));            // 服务器在第99秒停止

  UdpEchoClientHelper ripClient (ospfEdgeAddress, ripToOspfPort);
  // 创建UDP回显客户端助手，目标为OSPF边缘节点O8的地址和9001端口
  ripClient.SetAttribute ("MaxPackets", UintegerValue (5));      // 设置最多发送5个数据包
  ripClient.SetAttribute ("Interval", TimeValue (Seconds (1.0)));   // 设置发包间隔为1秒
  ripClient.SetAttribute ("PacketSize", UintegerValue (64));     // 设置数据包大小为64字节
  ApplicationContainer ripClientApp = ripClient.Install (rip_c.Get (8));
  // 将UDP回显客户端安装在RIP边缘节点R8上（跨域发包：RIP→OSPF）
  ripClientApp.Start (Seconds (50.0));                       // 客户端在第50秒开始发包
  ripClientApp.Stop (Seconds (60.0));                        // 客户端在第60秒停止
  Ptr<UdpEchoClient> ripClientPtr = DynamicCast<UdpEchoClient> (ripClientApp.Get (0));
  // 获取RIP→OSPF UDP回显客户端的原始指针，用于连接Trace回调
  ripClientPtr->TraceConnectWithoutContext ("Tx", MakeCallback (&CountRipToOspfTx));
  // 将发送事件Trace连接到CountRipToOspfTx计数函数
  ripClientPtr->TraceConnectWithoutContext ("Rx", MakeCallback (&CountRipToOspfRx));
  // 将接收事件Trace连接到CountRipToOspfRx计数函数

  ospfApp.Start (Seconds (1.0));       // 所有OSPF应用在第1秒启动，开始发送Hello报文并建立邻接关系
  ospfApp.Stop (Seconds (SIM_SECONDS)); // 所有OSPF应用在仿真结束时停止

  // Print LSDB
  for (uint32_t i = 0; i < ospf_c.GetN(); i++)   // 遍历所有OSPF节点（O0~O8）
    {
      Ptr<OspfApp> app = DynamicCast<OspfApp> (ospf_c.Get (i)->GetApplication (0));
      // 获取第i个OSPF节点上安装的第一个应用，并转型为OspfApp指针
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintLsdb, app);
      // 在第99秒调度打印该节点的链路状态数据库（LSDB）
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintL1SummaryLsdb, app);
      // 在第99秒调度打印该节点的L1汇总LSDB（区域内汇总路由）
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintAreaLsdb, app);
      // 在第99秒调度打印该节点的Area LSDB（区域链路状态信息）
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintL2SummaryLsdb, app);
      // 在第99秒调度打印该节点的L2汇总LSDB（区域间汇总路由）
      Simulator::Schedule (Seconds (SIM_SECONDS - 1), &OspfApp::PrintRouting, app, dirName,
                           "ospf_n" + std::to_string (i) + ".routes");
      // 在第99秒调度将该节点的路由表输出到文件 results/ospf-rip/ospf_nX.routes
    }
  
  // Print RIP routing tables
  for (uint32_t i = 0; i < rip_c.GetN (); i++)   // 遍历所有RIP节点（R0~R8）
  {
    Ptr<Node> node = rip_c.Get (i);               // 获取第i个RIP节点的指针
    std::string filename = (dirName / ("rip_n" + std::to_string (i) + ".routes")).string ();
    // 构造该节点路由表输出文件路径：results/ospf-rip/rip_nX.routes
    Ptr<OutputStreamWrapper> stream =
        Create<OutputStreamWrapper> (filename, std::ios::out);
    // 创建文件输出流对象，以写入模式打开目标文件

    Simulator::Schedule (Seconds (SIM_SECONDS - 1),
    // 在第99秒调度以下Lambda函数执行路由表打印
      [node, stream, i] () {
        Ptr<Ipv4> ipv4 = node->GetObject<Ipv4> ();   // 获取该RIP节点的IPv4对象
        Ptr<Ipv4ListRouting> listRouting =
            DynamicCast<Ipv4ListRouting> (ipv4->GetRoutingProtocol ());
        // 获取并转型为Ipv4ListRouting（复合路由协议列表）
        for (uint32_t j = 0; j < listRouting->GetNRoutingProtocols (); j++)
          // 遍历该节点所有已注册的路由协议
          {
            int16_t priority;                        // 临时变量，接收协议优先级
            Ptr<Ipv4RoutingProtocol> proto = listRouting->GetRoutingProtocol (j, priority);
            // 获取第j个路由协议对象及其优先级
            Ptr<Rip> rip = DynamicCast<Rip> (proto); // 尝试将协议转型为Rip
            if (rip)
              {
                rip->PrintRoutingTable (stream, Time::S);
                // 若成功，以秒为时间单位将RIP路由表打印到文件流
              }
          }
      });
  }

  AsciiTraceHelper ascii;   // 创建ASCII Trace助手，用于生成可读的文本格式抓包日志
  p2p.EnableAsciiAll (ascii.CreateFileStream (dirName / "ascii.tr"));
  // 对所有点对点链路启用ASCII Trace，输出到 results/ospf-rip/ascii.tr
  p2p.EnablePcapAll (dirName / "pcap");
  // 对所有点对点链路启用PCAP抓包，输出到 results/ospf-rip/pcap 目录下的各接口文件

  Simulator::Schedule (Seconds (SIM_SECONDS - 0.1), &PrintUdpEchoSummary);
  // 在第99.9秒调度打印UDP Echo跨域连通性统计摘要

  Simulator::Stop (Seconds (SIM_SECONDS));   // 设置仿真在第100秒自动停止
  Simulator::Run ();                          // 启动仿真主循环，执行所有已调度的事件
  Simulator::Destroy ();                      // 销毁仿真器，释放所有资源
  return 0;                                   // 程序正常退出，返回0
}