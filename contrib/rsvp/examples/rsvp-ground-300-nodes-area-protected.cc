/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-ground-300-protected-data-test.cc
 * \brief 300 节点 OSPF area 场景中的 RSVP 控制面 + protected tagged UDP 数据面绑定验证。
 *
 * Phase 2 目标：
 * - 复用 scratch/ospf-ground-300-nodes-area-test.cc 的 300 节点稀疏 Ground 拓扑；
 * - OSPF 收敛后，RsvpApp 通过 OspfRsvpRouteProvider 查询下一跳；
 * - node 0 向 node 299 建立 RSVP reservation；
 * - 数据面不再使用普通 UdpClient/UdpServer，而是使用 RsvpTaggedUdpClient；
 * - 中间路由器安装 RsvpQosForwarder，并与对应 RsvpApp 绑定；
 * - 验证路径路由器上出现 protected session / receiver registry；
 * - 验证接收端 PacketSink 收到 protected 数据；
 * - PathTear 后检查 RSVP 与 forwarder 状态清理。
 *
 * 语义边界：
 * - 本例程是单会话 protected data plane binding 验证；
 * - 不做多会话 bounded stress；
 * - 不把吞吐量解释为严格 QoS 保证，只验证 RSVP 状态与数据面转发器已经绑定。
 */

#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-tagged-udp-client.h"

#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpOspfGround300ProtectedDataTest");

namespace
{

const uint32_t GRID_HEIGHT = 15;
const uint32_t GRID_WIDTH = 20;
const uint32_t NODE_COUNT = GRID_HEIGHT * GRID_WIDTH;

using MetricsAdjList = OspfApp::MetricsAdjList;
using AddressToNodeMap = std::map<uint32_t, uint32_t>;

struct PathTraceResult
{
  bool found = false;
  std::vector<uint32_t> pathNodes;
};

static Ptr<OspfApp>
FindOspfApp(Ptr<Node> node)
{
  for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
      Ptr<OspfApp> app = DynamicCast<OspfApp>(node->GetApplication(i));
      if (app)
        {
          return app;
        }
    }
  return nullptr;
}

static Ipv4Address
GetFirstNonLoopbackAddress(Ptr<Node> node)
{
  Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
  if (!ipv4)
    {
      return Ipv4Address::GetAny();
    }

  for (uint32_t i = 1; i < ipv4->GetNInterfaces(); ++i)
    {
      for (uint32_t j = 0; j < ipv4->GetNAddresses(i); ++j)
        {
          Ipv4Address addr = ipv4->GetAddress(i, j).GetLocal();
          if (addr != Ipv4Address("127.0.0.1") && addr != Ipv4Address::GetAny())
            {
              return addr;
            }
        }
    }

  return Ipv4Address::GetAny();
}

static AddressToNodeMap
BuildAddressToNodeMap(const NodeContainer& nodes)
{
  AddressToNodeMap result;

  for (uint32_t nodeId = 0; nodeId < nodes.GetN(); ++nodeId)
    {
      Ptr<Ipv4> ipv4 = nodes.Get(nodeId)->GetObject<Ipv4>();
      if (!ipv4)
        {
          continue;
        }

      for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
        {
          for (uint32_t addrIndex = 0; addrIndex < ipv4->GetNAddresses(ifIndex); ++addrIndex)
            {
              Ipv4Address addr = ipv4->GetAddress(ifIndex, addrIndex).GetLocal();
              if (addr != Ipv4Address::GetAny() && addr != Ipv4Address("127.0.0.1"))
                {
                  result[addr.Get()] = nodeId;
                }
            }
        }
    }

  return result;
}

static bool
IsValidNextHop(Ipv4Address addr)
{
  return addr != Ipv4Address::GetAny() && addr != Ipv4Address("0.0.0.0") &&
         addr != Ipv4Address("127.0.0.1") && addr != Ipv4Address::GetBroadcast();
}

static std::string
PathToString(const std::vector<uint32_t>& path)
{
  std::ostringstream oss;
  for (uint32_t i = 0; i < path.size(); ++i)
    {
      if (i > 0)
        {
          oss << " -> ";
        }
      oss << path[i];
    }
  return oss.str();
}

static std::set<uint32_t>
BuildPathRouterSet(const std::vector<uint32_t>& pathNodes,
                   uint32_t senderIndex,
                   uint32_t receiverIndex)
{
  std::set<uint32_t> routers;
  for (uint32_t nodeId : pathNodes)
    {
      if (nodeId != senderIndex && nodeId != receiverIndex)
        {
          routers.insert(nodeId);
        }
    }
  return routers;
}

static PathTraceResult
TraceOspfPath(const std::vector<Ptr<OspfRsvpRouteProvider>>& providers,
              uint32_t senderIndex,
              uint32_t receiverIndex,
              Ipv4Address receiverAddress,
              const AddressToNodeMap& addrToNode,
              uint32_t maxHops)
{
  PathTraceResult result;

  uint32_t current = senderIndex;
  std::set<uint32_t> visited;

  for (uint32_t hop = 0; hop < maxHops; ++hop)
    {
      result.pathNodes.push_back(current);

      if (current == receiverIndex)
        {
          result.found = true;
          return result;
        }

      if (current >= providers.size() || !providers[current])
        {
          return result;
        }

      if (visited.count(current) != 0)
        {
          return result;
        }
      visited.insert(current);

      auto route = providers[current]->Lookup(receiverAddress);
      if (!route.found || !IsValidNextHop(route.nextHop))
        {
          return result;
        }

      auto it = addrToNode.find(route.nextHop.Get());
      if (it == addrToNode.end())
        {
          return result;
        }

      current = it->second;
    }

  return result;
}

static double
KbpsFromBytes(uint64_t bytes, double durationSec)
{
  if (durationSec <= 0.0)
    {
      return 0.0;
    }
  return static_cast<double>(bytes) * 8.0 / durationSec / 1000.0;
}

static void
BuildSparseGround300Topology(NodeContainer& nodes,
                             PointToPointHelper& p2p,
                             NetDeviceContainer& devices,
                             MetricsAdjList& metrics,
                             uint16_t defaultMetric)
{
  // 与 scratch/ospf-ground-300-nodes-area-test.cc 保持一致：
  // 1) 只连接第 0 行的水平环；
  // 2) 所有列建立垂直环。

  // 第一行水平环：0-1-2-...-19-0。
  for (uint32_t row = 0; row < 1; ++row)
    {
      for (uint32_t col = 0; col < GRID_WIDTH; ++col)
        {
          const uint32_t i = row * GRID_WIDTH + col;
          const uint32_t j = row * GRID_WIDTH + ((col + 1) % GRID_WIDTH);
          devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
          SetSymmetricMetric(&metrics, i, j, defaultMetric);
        }
    }

  // 垂直环：每一列 row -> row+1，最后一行回到第 0 行。
  for (uint32_t row = 0; row < GRID_HEIGHT; ++row)
    {
      for (uint32_t col = 0; col < GRID_WIDTH; ++col)
        {
          const uint32_t i = row * GRID_WIDTH + col;
          const uint32_t j = ((row + 1) % GRID_HEIGHT) * GRID_WIDTH + col;
          devices.Add(p2p.Install(nodes.Get(i), nodes.Get(j)));
          SetSymmetricMetric(&metrics, i, j, defaultMetric);
        }
    }
}

static void
AssignPointToPointAddresses(NetDeviceContainer& devices)
{
  Ipv4AddressHelper ipv4;
  ipv4.SetBase(Ipv4Address("10.1.0.0"), Ipv4Mask("255.255.255.252"));

  for (uint32_t i = 0; i + 1 < devices.GetN(); i += 2)
    {
      NetDeviceContainer link;
      link.Add(devices.Get(i));
      link.Add(devices.Get(i + 1));
      ipv4.Assign(link);
      ipv4.NewNetwork();
    }
}

static void
PrintCheck(bool cond, const std::string& message)
{
  std::cout << (cond ? "PASS: " : "FAIL: ") << message << std::endl;
}

} // namespace

int
main(int argc, char* argv[])
{
  uint32_t senderIndex = 0;                       //RSVP/protected UDP 发送节点编号
  uint32_t receiverIndex = 299;                   //RSVP/protected UDP 接收节点编号 
  uint32_t sessionId = 1;                         //RSVP session ID，任意非0值均可，主要用于 forwarder app 绑定查询
  uint32_t reservedBandwidthKbps = 100;           //RSVP 预留带宽，单位 Kbps。注意这个值要小于 routerCapacityKbps 和 forwarderRateKbps，以避免测试中途因为带宽不足而失败。
  uint32_t routerCapacityKbps = 100000;           //每个 RSVP router 的简化容量，单位 Kbps。这个值要远大于 reservedBandwidthKbps，以避免测试中途因为带宽不足而失败。
  uint32_t forwarderRateKbps = 1000;              //RsvpQosForwarder 输出速率，单位 Kbps。这个值要远大于 reservedBandwidthKbps，以避免测试中途因为带宽不足而失败。
  uint32_t protectedOfferedKbps = 100;            //RsvpTaggedUdpClient 提供负载，单位 Kbps。这个值要远小于 reservedBandwidthKbps，以避免测试中途因为带宽不足而失败。     
  uint32_t packetSize = 1000;                     //RsvpTaggedUdpClient 包大小，单位 byte。这个值要远小于 forwarderRateKbps * (dataStop - dataStart)，以避免测试中途因为带宽不足而失败。同时也要远小于 routerCapacityKbps，以避免测试中途因为带宽不足而失败。

  uint16_t forwarderListenPort = 10000;           //RsvpQosForwarder 监听端口。这个值要与 RsvpApp::sessionId 匹配，以确保 forwarder 能正确绑定到对应的 RSVP session 上。同时也要避免与 protectedSinkPort 冲突。 
  uint16_t protectedSinkPort = 11001;             //接收端 protected PacketSink 端口。这个值要与 RsvpTaggedUdpClient::remotePort 匹配，以确保 protected 数据能正确送达接收端。同时也要避免与 forwarderListenPort 冲突。  

  double ospfStart = 1.0;                         //OSPF app 启动时间。这个值要足够早，以确保 OSPF 在 RSVP 之前收敛完成。同时也要远小于 rsvpStart，以避免测试中途因为 OSPF 路由未准备好而失败。
  double rsvpStart = 22.0;                        //RSVP app 启动时间。这个值要在 OSPF 收敛完成之后，以确保 RSVP 能够查询到正确的 OSPF 路由。同时也要远小于 firstPathTime，以避免测试中途因为 RSVP app 未启动而失败。
  double routeCheckTime = 25.0;                   //检查 OSPF->RSVP route provider 的时间。这个值要在 RSVP app 启动之后，以确保 route provider 已经准备好。同时也要远小于 firstPathTime，以避免测试中途因为检查过早而失败。
  double firstPathTime = 27.0;                    //第一次 RSVP SendPath 时间。这个值要在 RSVP app 启动并且 OSPF 路由准备好之后，以确保 SendPath 能够成功发出并得到响应。同时也要远小于 dataStart，以避免测试中途因为 Path 请求未完成而失败。
  double secondPathTime = 29.0;                   //第二次 RSVP SendPath 时间。这个值要在第一次 Path 请求完成之后，以验证 Path 切换的正确性。同时也要远小于 dataStart，以避免测试中途因为 Path 切换未完成而失败。
  double reservationCheckTime = 34.0;             //检查 RSVP reservation 的时间。这个值要在数据开始之前，以验证 reservation 已经建立成功。同时也要远小于 dataStart，以避免测试中途因为检查过早而失败。
  double dataStart = 36.0;                        //protected tagged UDP 数据开始时间。这个值要在 RSVP reservation 建立成功之后，以验证数据能够正确发送。同时也要远小于 dataStop，以避免测试中途因为数据未发送而失败。
  double dataStop = 46.0;                         //protected tagged UDP 数据停止时间。这个值要在数据开始之后，以确保有足够的时间发送数据。同时也要远小于 tearTime，以避免测试中途因为数据未停止而失败。
  double dataSnapshotTime = 48.0;                 //protected data plane 快照时间。这个值要在数据停止之后，以验证数据 plane 状态。同时也要远小于 tearTime，以避免测试中途因为快照过早而失败。
  double tearTime = 52.0;                         //RSVP PathTear 时间。这个值要在数据 plane 验证完成之后，以验证 PathTear 的正确性。同时也要远小于 teardownCheckTime，以避免测试中途因为 PathTear 未完成而失败。 
  double teardownCheckTime = 58.0;                //检查 RSVP / forwarder teardown 清理的时间。这个值要在 PathTear 之后，以验证状态清理。同时也要远小于 stopTime，以避免测试中途因为检查过早而失败。
  double stopTime = 62.0;                         //仿真停止时间。这个值要在所有验证完成之后，以确保仿真能够完整运行。同时也要足够大，以避免测试中途因为仿真过早停止而失败。                 

  bool useColumnAreas = true;                     //true=按列划分 OSPF area；false=所有节点放在 area 1。这个值不影响测试的核心验证目标，但可以用来观察不同 OSPF 区域划分对路径选择的影响。按列划分区域可能会导致路径更倾向于垂直环，而单一区域可能会有更多路径选择的多样性。根据需要选择即可。
  bool enablePcap = false;                        //是否输出 pcap。这个值不影响测试的核心验证目标，但可以用来调试和分析数据 plane 的实际转发情况。开启 pcap 会生成大量数据，可能会影响仿真性能和存储空间。根据需要选择即可。
  bool verbose = true;                            //是否打印关键过程日志。这个值不影响测试的核心验证目标，但可以用来观察测试的执行过程和验证结果。开启 verbose 会打印更多日志，有助于调试和分析，但也会增加输出量。根据需要选择即可。

  CommandLine cmd(__FILE__);
  cmd.AddValue("senderIndex", "RSVP/protected UDP 发送节点编号", senderIndex);
  cmd.AddValue("receiverIndex", "RSVP/protected UDP 接收节点编号", receiverIndex);
  cmd.AddValue("sessionId", "RSVP session ID", sessionId);
  cmd.AddValue("reservedBandwidthKbps", "RSVP 预留带宽，单位 Kbps", reservedBandwidthKbps);
  cmd.AddValue("routerCapacityKbps", "每个 RSVP router 的简化容量，单位 Kbps", routerCapacityKbps);
  cmd.AddValue("forwarderRateKbps", "RsvpQosForwarder 输出速率，单位 Kbps", forwarderRateKbps);
  cmd.AddValue("protectedOfferedKbps", "RsvpTaggedUdpClient 提供负载，单位 Kbps", protectedOfferedKbps);
  cmd.AddValue("packetSize", "RsvpTaggedUdpClient 包大小，单位 byte", packetSize);
  cmd.AddValue("forwarderListenPort", "RsvpQosForwarder 监听端口", forwarderListenPort);
  cmd.AddValue("protectedSinkPort", "接收端 protected PacketSink 端口", protectedSinkPort);
  cmd.AddValue("ospfStart", "OSPF app 启动时间", ospfStart);
  cmd.AddValue("rsvpStart", "RSVP app 启动时间", rsvpStart);
  cmd.AddValue("routeCheckTime", "检查 OSPF->RSVP route provider 的时间", routeCheckTime);
  cmd.AddValue("firstPathTime", "第一次 RSVP SendPath 时间", firstPathTime);
  cmd.AddValue("secondPathTime", "第二次 RSVP SendPath 时间", secondPathTime);
  cmd.AddValue("reservationCheckTime", "检查 RSVP reservation 的时间", reservationCheckTime);
  cmd.AddValue("dataStart", "protected tagged UDP 数据开始时间", dataStart);
  cmd.AddValue("dataStop", "protected tagged UDP 数据停止时间", dataStop);
  cmd.AddValue("dataSnapshotTime", "protected data plane 快照时间", dataSnapshotTime);
  cmd.AddValue("tearTime", "RSVP PathTear 时间", tearTime);
  cmd.AddValue("teardownCheckTime", "检查 RSVP / forwarder teardown 清理的时间", teardownCheckTime);
  cmd.AddValue("stopTime", "仿真停止时间", stopTime);
  cmd.AddValue("useColumnAreas", "true=按列划分 OSPF area；false=所有节点放在 area 1", useColumnAreas);
  cmd.AddValue("enablePcap", "是否输出 pcap", enablePcap);
  cmd.AddValue("verbose", "是否打印关键过程日志", verbose);
  cmd.Parse(argc, argv);

  if (senderIndex >= NODE_COUNT || receiverIndex >= NODE_COUNT || senderIndex == receiverIndex)
    {
      std::cerr << "无效的发送方索引/接收方索引" << std::endl;
      return 1;
    }

  if (!(ospfStart < rsvpStart && rsvpStart < firstPathTime && firstPathTime < dataStart &&
        dataStart < dataStop && dataStop < tearTime && tearTime < stopTime))
    {
      std::cerr << "时间线无效。请保持: ospfStart < rsvpStart < firstPathTime "
                << "< dataStart < dataStop < tearTime < stopTime" << std::endl;
      return 1;
    }

  if (!(routeCheckTime < dataStart && reservationCheckTime < dataStart &&
        dataStop < dataSnapshotTime && dataSnapshotTime < tearTime &&
        tearTime < teardownCheckTime && teardownCheckTime < stopTime))
    {
      std::cerr << "检查时间线无效。请在数据/拆除窗口周围安排检查。"
                << std::endl;
      return 1;
    }

  std::cout << "=== RSVP over OSPF Ground300保护数据平面测试 ===" << std::endl;
  std::cout << "拓扑: 300个节点, 第一行水平环 + 所有列垂直环"
            << std::endl;
  std::cout << "OSPF区域: " << (useColumnAreas ? "基于列的区域" : "单一区域")
            << std::endl;
  std::cout << "发送方节点: " << senderIndex << ", 接收方节点: " << receiverIndex
            << ", RSVP会话ID: " << sessionId << std::endl;
  std::cout << "预留=" << reservedBandwidthKbps << " Kbps, 提供="
            << protectedOfferedKbps << " Kbps, 转发器速率=" << forwarderRateKbps
            << " Kbps" << std::endl;

  NodeContainer nodes;
  nodes.Create(NODE_COUNT);

  InternetStackHelper internet;
  internet.Install(nodes);

  PointToPointHelper p2p;
  p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
  p2p.SetChannelAttribute("Delay", StringValue("10ms"));

  NetDeviceContainer devices;
  MetricsAdjList metrics(nodes.GetN());
  BuildSparseGround300Topology(nodes, p2p, devices, metrics, 100);
  AssignPointToPointAddresses(devices);

  if (enablePcap)
    {
      p2p.EnablePcapAll("rsvp-ospf-ground300-protected-data-test");
    }

  Ipv4Address receiverAddress = GetFirstNonLoopbackAddress(nodes.Get(receiverIndex));
  if (receiverAddress == Ipv4Address::GetAny())
    {
      std::cerr << "Failed to get receiver IPv4 address" << std::endl;
      return 1;
    }

  std::cout << "Receiver IPv4 address used by RSVP/protected UDP: " << receiverAddress
            << std::endl;

  AddressToNodeMap addrToNode = BuildAddressToNodeMap(nodes);

  // ---------- OSPF ----------
  OspfAppHelper ospfHelper;
  ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
  ospfHelper.SetAttribute("HelloAddress", Ipv4AddressValue(Ipv4Address("224.0.0.5")));
  ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(15.0)));
  ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

  ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);

  for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
      Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
      if (!app)
        {
          std::cerr << "Missing OspfApp on node " << i << std::endl;
          return 1;
        }

      if (useColumnAreas)
        {
          app->SetArea(i % GRID_WIDTH + 1);
        }
      else
        {
          app->SetArea(1);
        }
    }

  ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
  ospfApps.Start(Seconds(ospfStart));
  ospfApps.Stop(Seconds(stopTime));

  // ---------- RSVP ----------
  std::vector<Ptr<RsvpApp>> rsvpApps(nodes.GetN());
  std::vector<Ptr<OspfRsvpRouteProvider>> providers(nodes.GetN());
  ApplicationContainer rsvpContainer;

  for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
      Ptr<RsvpApp> app = CreateObject<RsvpApp>();
      app->SetSessionId(sessionId);
      app->SetReceiverAddress(receiverAddress);
      app->SetAttribute("PathRefreshInterval", TimeValue(Seconds(2.0)));
      app->SetAttribute("SoftStateCheckInterval", TimeValue(Seconds(1.0)));
      app->SetAttribute("SoftStateTimeout", TimeValue(Seconds(8.0)));

      if (i == senderIndex)
        {
          app->SetRole(RsvpApp::SENDER);
        }
      else if (i == receiverIndex)
        {
          app->SetRole(RsvpApp::RECEIVER);
          app->SetRequestedBandwidth(reservedBandwidthKbps);
        }
      else
        {
          app->SetRole(RsvpApp::ROUTER);
          app->SetTotalCapacity(routerCapacityKbps);
        }

      Ptr<Ipv4> ipv4 = nodes.Get(i)->GetObject<Ipv4>();
      if (ipv4)
        {
          for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
            {
              app->SetInterfaceCapacity(ifIndex, routerCapacityKbps);
            }
        }

      Ptr<OspfRsvpRouteProvider> provider = CreateObject<OspfRsvpRouteProvider>();
      provider->SetNode(nodes.Get(i));
      provider->SetOspfApp(FindOspfApp(nodes.Get(i)));
      app->SetRouteProvider(provider);

      nodes.Get(i)->AddApplication(app);
      rsvpContainer.Add(app);
      rsvpApps[i] = app;
      providers[i] = provider;
    }

  rsvpContainer.Start(Seconds(rsvpStart));
  rsvpContainer.Stop(Seconds(stopTime));

  // ---------- Protected PacketSink ----------
  PacketSinkHelper protectedSinkHelper(
      "ns3::UdpSocketFactory",
      Address(InetSocketAddress(Ipv4Address::GetAny(), protectedSinkPort)));
  ApplicationContainer protectedSinkApps = protectedSinkHelper.Install(nodes.Get(receiverIndex));
  protectedSinkApps.Start(Seconds(0.0));
  protectedSinkApps.Stop(Seconds(stopTime));

  // 最后一跳可能把 hop-by-hop protected packet 送到 receiver 的 forwarder 监听端口。
  // receiver 本身不安装 forwarder，因此额外监听该端口，避免误判为无接收。
  PacketSinkHelper receiverIngressSinkHelper(
      "ns3::UdpSocketFactory",
      Address(InetSocketAddress(Ipv4Address::GetAny(), forwarderListenPort)));
  ApplicationContainer receiverIngressSinkApps = receiverIngressSinkHelper.Install(nodes.Get(receiverIndex));
  receiverIngressSinkApps.Start(Seconds(0.0));
  receiverIngressSinkApps.Stop(Seconds(stopTime));

  // ---------- RsvpQosForwarder ----------
  std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());
  ApplicationContainer forwarderApps;

  for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
      if (i == senderIndex || i == receiverIndex)
        {
          continue;
        }

      Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
      forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
      forwarder->SetAttribute(
          "RemoteAddress",
          AddressValue(InetSocketAddress(receiverAddress, protectedSinkPort)));
      forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(protectedSinkPort));
      forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(protectedSinkPort));
      forwarder->SetAttribute(
          "OutputRate",
          DataRateValue(DataRate(std::to_string(forwarderRateKbps) + "Kbps")));
      forwarder->SetHopByHopForwardingEnabled(true);
      forwarder->SetNextHopForwarderPort(forwarderListenPort);
      forwarder->SetRouteProvider(providers[i]);

      nodes.Get(i)->AddApplication(forwarder);
      forwarderApps.Add(forwarder);
      forwarders[i] = forwarder;
      rsvpApps[i]->SetQosForwarder(forwarder);
    }

  forwarderApps.Start(Seconds(rsvpStart));
  forwarderApps.Stop(Seconds(stopTime));

  // ---------- RsvpTaggedUdpClient ----------
  Ptr<RsvpTaggedUdpClient> protectedClient = CreateObject<RsvpTaggedUdpClient>();
  protectedClient->SetAttribute("PacketSize", UintegerValue(packetSize));
  protectedClient->SetAttribute(
      "DataRate",
      DataRateValue(DataRate(std::to_string(protectedOfferedKbps) + "Kbps")));
  protectedClient->SetAttribute("SessionId", UintegerValue(sessionId));
  protectedClient->SetAttribute("IsReserved", BooleanValue(true));

  // 初始指向 receiver；routeCheckTime 时如果 sender 的 OSPF 下一跳可用，会改成第一跳 forwarder。
  protectedClient->SetRemote(InetSocketAddress(receiverAddress, protectedSinkPort),
                             protectedSinkPort);
  nodes.Get(senderIndex)->AddApplication(protectedClient);
  protectedClient->SetStartTime(Seconds(dataStart));
  protectedClient->SetStopTime(Seconds(dataStop));

  // ---------- Runtime checks ----------
  bool senderRouteFound = false;
  bool pathTraceFound = false;
  bool protectedRemoteSetToFirstHop = false;
  bool reservationEstablished = false;
  bool protectedStateInstalled = false;
  bool receiverRegistryInstalled = false;
  bool protectedDataReceived = false;
  bool teardownClean = false;
  bool noInterfaceReservationResidual = true;

  std::set<uint32_t> pathRouters;
  std::map<uint32_t, uint32_t> pathRouterInterfaceIndex;
  uint64_t rxStartBytes = 0;
  uint64_t rxSnapshotBytes = 0;
  double protectedKbps = 0.0;

  Simulator::Schedule(Seconds(routeCheckTime), [&]() {
    auto senderRoute = providers[senderIndex]->Lookup(receiverAddress);
    senderRouteFound = senderRoute.found;

    PathTraceResult trace = TraceOspfPath(providers,
                                          senderIndex,
                                          receiverIndex,
                                          receiverAddress,
                                          addrToNode,
                                          512);
    pathTraceFound = trace.found;
    pathRouters = BuildPathRouterSet(trace.pathNodes, senderIndex, receiverIndex);

    pathRouterInterfaceIndex.clear();
    for (uint32_t nodeId : pathRouters)
      {
        auto route = providers[nodeId]->Lookup(receiverAddress);
        if (route.found && route.interfaceIndex != RsvpApp::RSVP_INVALID_INTERFACE)
          {
            pathRouterInterfaceIndex[nodeId] = route.interfaceIndex;
          }
      }

    if (senderRoute.found && IsValidNextHop(senderRoute.nextHop))
      {
        protectedClient->SetRemote(InetSocketAddress(senderRoute.nextHop, forwarderListenPort),
                                   forwarderListenPort);
        protectedRemoteSetToFirstHop = true;
      }

    std::cout << "=== OSPF RSVP路由/路径检查 ===" << std::endl;
    std::cout << "发送方=" << senderIndex << " 接收方地址=" << receiverAddress
              << " 路由找到=" << (senderRoute.found ? "true" : "false");
    if (senderRoute.found)
      {
        std::cout << " 下一跳=" << senderRoute.nextHop
                  << " 接口索引=" << senderRoute.interfaceIndex;
      }
    std::cout << std::endl;
    std::cout << "路径追踪找到=" << (pathTraceFound ? "true" : "false")
              << " 路径=" << PathToString(trace.pathNodes)
              << " 路径路由器=" << pathRouters.size() << std::endl;
    std::cout << "RsvpTaggedUdpClient远程设置为第一跳转发器="
              << (protectedRemoteSetToFirstHop ? "true" : "false") << std::endl;
  });

  Simulator::Schedule(Seconds(firstPathTime), [&, sessionId]() {
    if (verbose)
      {
        std::cout << Simulator::Now().GetSeconds() << "s 发送方发送路径会话="
                  << sessionId << std::endl;
      }
    rsvpApps[senderIndex]->SendPath(sessionId);
  });

  Simulator::Schedule(Seconds(secondPathTime), [&, sessionId]() {
    if (verbose)
      {
        std::cout << Simulator::Now().GetSeconds() << "s 发送方发送路径重试会话="
                  << sessionId << std::endl;
      }
    rsvpApps[senderIndex]->SendPath(sessionId);
  });

  Simulator::Schedule(Seconds(reservationCheckTime), [&]() {
    reservationEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(sessionId);
    std::cout << "=== RSVP预留检查 ===" << std::endl;
    std::cout << "发送方HasEstablishedReservation(" << sessionId
              << ")=" << (reservationEstablished ? "true" : "false") << std::endl;
  });

  Simulator::Schedule(Seconds(dataStart - 0.05), [&]() {
    Ptr<PacketSink> mainSink = DynamicCast<PacketSink>(protectedSinkApps.Get(0));
    Ptr<PacketSink> ingressSink = DynamicCast<PacketSink>(receiverIngressSinkApps.Get(0));
    rxStartBytes = (mainSink ? mainSink->GetTotalRx() : 0) +
                   (ingressSink ? ingressSink->GetTotalRx() : 0);
    std::cout << "=== RSVP预留窗口后开始保护标记UDP ==="
              << std::endl;
    std::cout << "客户端流量目标: 第一跳转发器端口 " << forwarderListenPort
              << ", 最终保护接收端口 " << protectedSinkPort << std::endl;
  });

  Simulator::Schedule(Seconds(dataSnapshotTime), [&]() {
  std::cout << "进入 dataSnapshotTime 回调: "
            << Simulator::Now().GetSeconds()
            << "s" << std::endl;
    Ptr<PacketSink> mainSink = DynamicCast<PacketSink>(protectedSinkApps.Get(0));
    Ptr<PacketSink> ingressSink = DynamicCast<PacketSink>(receiverIngressSinkApps.Get(0));
    const uint64_t mainRx = mainSink ? mainSink->GetTotalRx() : 0;
    const uint64_t ingressRx = ingressSink ? ingressSink->GetTotalRx() : 0;
    rxSnapshotBytes = mainRx + ingressRx;
    const uint64_t delta = (rxSnapshotBytes >= rxStartBytes) ? (rxSnapshotBytes - rxStartBytes) : 0;
    protectedKbps = KbpsFromBytes(delta, std::max(0.1, dataSnapshotTime - dataStart));
    protectedDataReceived = (delta > 0);

    uint32_t protectedCount = 0;
    uint32_t registryCount = 0;
    for (uint32_t nodeId : pathRouters)
      {
        Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
        if (fwd && fwd->IsProtectedSession(sessionId))
          {
            ++protectedCount;
          }
        if (fwd && fwd->HasSessionReceiver(sessionId))
          {
            ++registryCount;
          }
      }

    protectedStateInstalled = (!pathRouters.empty() && protectedCount == pathRouters.size());
    receiverRegistryInstalled = (!pathRouters.empty() && registryCount == pathRouters.size());

    std::cout << "=== 保护数据平面快照 ===" << std::endl;
    std::cout << "路径路由器=" << pathRouters.size()
              << " 保护会话=" << protectedCount << "/" << pathRouters.size()
              << " 接收方注册=" << registryCount << "/" << pathRouters.size()
              << std::endl;
    std::cout << "接收方保护字节总数=" << rxSnapshotBytes
              << " 增量=" << delta << " (主端口=" << mainRx
              << ", 入口端口=" << ingressRx << ")" << std::endl;
    std::cout << "观察到的保护吞吐量=" << std::fixed << std::setprecision(3)
              << protectedKbps << " Kbps" << std::endl;

    for (uint32_t nodeId : pathRouters)
      {
        Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
        if (fwd)
          {
            std::cout << "转发器节点 " << nodeId
                      << " 保护转发字节数=" << fwd->GetProtectedForwardedBytes()
                      << " 保护丢弃数据包数=" << fwd->GetProtectedDroppedPackets()
                      << std::endl;
          }
      }
      std::cout << "离开 dataSnapshotTime 回调: "
            << Simulator::Now().GetSeconds()
            << "s" << std::endl;
  });

  Simulator::Schedule(Seconds(tearTime - 0.1), [&]() {
    rsvpApps[senderIndex]->SetPathRefreshEnabled(false);
  });

  Simulator::Schedule(Seconds(tearTime), [&, sessionId]() {
    if (verbose)
      {
        std::cout << Simulator::Now().GetSeconds() << "s Sender SendPathTear session="
                  << sessionId << std::endl;
      }
    rsvpApps[senderIndex]->SendPathTear(sessionId);
  });

  Simulator::Schedule(Seconds(teardownCheckTime), [&]() {
    bool residual = false;
    noInterfaceReservationResidual = true;

    for (uint32_t nodeId : pathRouters)
      {
        Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
        if (fwd && (fwd->IsProtectedSession(sessionId) || fwd->HasSessionReceiver(sessionId)))
          {
            residual = true;
          }

        auto it = pathRouterInterfaceIndex.find(nodeId);
        if (it != pathRouterInterfaceIndex.end())
          {
            const uint32_t ifIndex = it->second;
            if (rsvpApps[nodeId]->HasInterfaceReservation(ifIndex, sessionId))
              {
                noInterfaceReservationResidual = false;
                residual = true;
              }
          }
      }

    teardownClean = !residual && !rsvpApps[senderIndex]->HasEstablishedReservation(sessionId);

    std::cout << "=== RSVP / 转发器拆除检查 ===" << std::endl;
    std::cout << "发送方预留清除="
              << (!rsvpApps[senderIndex]->HasEstablishedReservation(sessionId) ? "true" : "false")
              << std::endl;
    std::cout << "转发器/接口残余状态=" << (residual ? "true" : "false")
              << std::endl;
  });

  // 定期打印仿真时间，帮助观察进度和关键事件。
  for(uint32_t t=0; t <= stopTime; t += 5)
    {
      Simulator::Schedule(Seconds(t), [&]() {
        std::cout << "时间 " << Simulator::Now().GetSeconds() << "s "<< std::endl;
      });
    }

  Simulator::Stop(Seconds(stopTime));
  Simulator::Run();

  Ptr<PacketSink> mainSink = DynamicCast<PacketSink>(protectedSinkApps.Get(0));
  Ptr<PacketSink> ingressSink = DynamicCast<PacketSink>(receiverIngressSinkApps.Get(0));
  const uint64_t finalMainRx = mainSink ? mainSink->GetTotalRx() : 0;
  const uint64_t finalIngressRx = ingressSink ? ingressSink->GetTotalRx() : 0;
  const uint64_t finalTotalRx = finalMainRx + finalIngressRx;

  std::cout << "=== 最终保护数据结果 ===" << std::endl;
  std::cout << "接收方保护字节总数=" << finalTotalRx
            << " (主端口=" << finalMainRx << ", 入口端口=" << finalIngressRx << ")"
            << std::endl;

  std::cout << "=== 验证 ===" << std::endl;
  PrintCheck(senderRouteFound, "OSPF路由提供器找到发送方路由");
  PrintCheck(pathTraceFound, "从发送方到接收方的OSPF路径追踪成功");
  PrintCheck(protectedRemoteSetToFirstHop,
             "RsvpTaggedUdpClient发送到第一跳RsvpQosForwarder");
  PrintCheck(reservationEstablished, "RSVP预留在保护数据开始前建立");
  PrintCheck(protectedStateInstalled,
             "路径路由器在RsvpQosForwarder中安装保护会话状态");
  PrintCheck(receiverRegistryInstalled,
             "路径路由器在RsvpQosForwarder中安装接收方注册");
  PrintCheck(protectedDataReceived, "接收方PacketSink接收到保护标记数据");
  PrintCheck(noInterfaceReservationResidual, "路径路由器接口没有残余预留");
  PrintCheck(teardownClean, "PathTear清除了发送方/转发器RSVP状态");

  const bool pass = senderRouteFound && pathTraceFound && protectedRemoteSetToFirstHop &&
                    reservationEstablished && protectedStateInstalled &&
                    receiverRegistryInstalled && protectedDataReceived &&
                    noInterfaceReservationResidual && teardownClean;

  std::cout << "=== 摘要 ===" << std::endl;
  std::cout << (pass ? "通过" : "失败")
            << " - RSVP控制平面和受保护标记UDP数据平面通过OSPF绑定。"
            << std::endl;

  Simulator::Destroy();
  return pass ? 0 : 1;
}
