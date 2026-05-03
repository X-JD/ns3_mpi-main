/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file ospf-rsvp-ground-300-mr-redundant.cc
 * \brief 在原 sparse Ground300 OSPF 拓扑上验证 MR-RSVP 多副本数据面。
 *
 * 第一版目标：
 * - 严格不新增物理链路；
 * - 复用 sparse Ground300: 第 0 行水平环 + 所有列垂直环；
 * - 不强制 MR path 只取 OSPF 最短/ECMP 路径，而是在已有拓扑中注册次优路径；
 * - 使用 RsvpTaggedUdpClient 产生 MR replicas；
 * - 使用 RsvpMrUdpReceiver 做 unique/duplicate 去重统计；
 * - 使用 RsvpQosForwarder::RegisterMrPath(groupId,pathId,nextHop) 绑定 pathId 到下一跳。
 *
 * 语义边界：
 * - 这是 OSPF 场景中的 MR-RSVP 数据面迁移验证第一版；
 * - MR path 由本例程在已有拓扑上显式构造，不引入 OSPF-TE/CSPF/ERO；
 * - 不新增链路，不修改 MR-RSVP 协议状态机；
 * - 本版本仍不加入普通 UDP 拥塞；可选加入 single-path-data-loss，
 *   用 P2P ReceiveErrorModel 在指定 MR path 的唯一物理链路上注入数据面丢包；
 * - OSPF provider 当前只提供单下一跳，因此 RSVP/MR 控制面可能只建立 1 条基础路径；
 * - 本例程的 3 条 MR 次优路径属于手工注册的数据面路径，验证重点是 pathId 副本生成、
 *   转发器 pathId 注册、接收端 unique/duplicate 去重和 teardown 清理。
 *
 * strict 修正版要点：RsvpTaggedUdpClient 在 MR 模式下会把实际数据包 sessionId 写成
 * baseSessionId * 100 + pathId。因此每个 MR path 的逐跳 forwarder 都必须安装对应
 * child session 的 protected 状态，否则中间节点会把 MR 副本当成 best-effort，
 * 不能进入 MR hop-by-hop 分支。
 */

#include "ns3/applications-module.h"
#include "ns3/error-model.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/ospf-app-helper.h"
#include "ns3/ospf-app.h"
#include "ns3/ospf-metric-helper.h"
#include "ns3/ospf-rsvp-route-provider.h"
#include "ns3/point-to-point-module.h"
#include "ns3/rsvp-app.h"
#include "ns3/rsvp-mr-udp-receiver.h"
#include "ns3/rsvp-qos-forwarder.h"
#include "ns3/rsvp-route-provider.h"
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

NS_LOG_COMPONENT_DEFINE("RsvpOspfGround300MrRedundant");

namespace
{

const uint32_t GRID_HEIGHT = 15;
const uint32_t GRID_WIDTH = 20;
const uint32_t NODE_COUNT = GRID_HEIGHT * GRID_WIDTH;

using MetricsAdjList = OspfApp::MetricsAdjList;

struct LinkInfo
{
  uint32_t a = 0;
  uint32_t b = 0;
  NetDeviceContainer devices;
  Ipv4InterfaceContainer ifaces;
};

struct MrPath
{
  uint32_t pathId = 0;
  std::vector<uint32_t> nodes;
};

static uint32_t
GetMrChildSessionId(uint32_t baseSessionId, uint32_t pathId)
{
  // Keep this in sync with RsvpTaggedUdpClient::SendPacket():
  // MR data packets use sessionId = baseSessionId * 100 + pathId.
  return baseSessionId * 100u + pathId;
}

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
          if (addr != Ipv4Address::GetAny() && addr != Ipv4Address("127.0.0.1"))
            {
              return addr;
            }
        }
    }
  return Ipv4Address::GetAny();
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

static void
PrintCheck(bool cond, const std::string& message)
{
  std::cout << (cond ? "PASS: " : "FAIL: ") << message << std::endl;
}

static double
SafeRatio(uint64_t numerator, uint64_t denominator)
{
  if (denominator == 0)
    {
      return 0.0;
    }
  return static_cast<double>(numerator) / static_cast<double>(denominator);
}

static bool
IsEdgeInPathGraph(uint32_t u, uint32_t v)
{
  if (u >= NODE_COUNT || v >= NODE_COUNT)
    {
      return false;
    }

  const uint32_t rowU = u / GRID_WIDTH;
  const uint32_t colU = u % GRID_WIDTH;
  const uint32_t rowV = v / GRID_WIDTH;
  const uint32_t colV = v % GRID_WIDTH;

  // 第 0 行水平环。
  if (rowU == 0 && rowV == 0)
    {
      const uint32_t right = (colU + 1) % GRID_WIDTH;
      const uint32_t left = (colU + GRID_WIDTH - 1) % GRID_WIDTH;
      if (colV == right || colV == left)
        {
          return true;
        }
    }

  // 每列垂直环。
  if (colU == colV)
    {
      const uint32_t down = (rowU + 1) % GRID_HEIGHT;
      const uint32_t up = (rowU + GRID_HEIGHT - 1) % GRID_HEIGHT;
      if (rowV == down || rowV == up)
        {
          return true;
        }
    }

  return false;
}

static void
AddLink(NodeContainer& nodes,
        PointToPointHelper& p2p,
        MetricsAdjList& metrics,
        std::vector<LinkInfo>& links,
        uint32_t a,
        uint32_t b,
        uint16_t metric)
{
  LinkInfo info;
  info.a = a;
  info.b = b;
  info.devices = p2p.Install(nodes.Get(a), nodes.Get(b));
  links.push_back(info);
  SetSymmetricMetric(&metrics, a, b, metric);
}

static void
BuildSparseGround300Topology(NodeContainer& nodes,
                             PointToPointHelper& p2p,
                             MetricsAdjList& metrics,
                             std::vector<LinkInfo>& links,
                             uint16_t defaultMetric)
{
  // 第一行水平环：0-1-2-...-19-0。
  for (uint32_t col = 0; col < GRID_WIDTH; ++col)
    {
      const uint32_t i = col;
      const uint32_t j = (col + 1) % GRID_WIDTH;
      AddLink(nodes, p2p, metrics, links, i, j, defaultMetric);
    }

  // 垂直环：每一列 row -> row+1，最后一行回到第 0 行。
  for (uint32_t row = 0; row < GRID_HEIGHT; ++row)
    {
      for (uint32_t col = 0; col < GRID_WIDTH; ++col)
        {
          const uint32_t i = row * GRID_WIDTH + col;
          const uint32_t j = ((row + 1) % GRID_HEIGHT) * GRID_WIDTH + col;
          AddLink(nodes, p2p, metrics, links, i, j, defaultMetric);
        }
    }
}

static void
AssignPointToPointAddresses(std::vector<LinkInfo>& links)
{
  Ipv4AddressHelper ipv4;
  ipv4.SetBase(Ipv4Address("10.1.0.0"), Ipv4Mask("255.255.255.252"));

  for (auto& link : links)
    {
      link.ifaces = ipv4.Assign(link.devices);
      ipv4.NewNetwork();
    }
}

static bool
GetAddressOfNodeOnLink(const std::vector<LinkInfo>& links,
                       uint32_t node,
                       uint32_t neighbor,
                       Ipv4Address& addr)
{
  for (const auto& link : links)
    {
      if (link.a == node && link.b == neighbor)
        {
          addr = link.ifaces.GetAddress(0);
          return true;
        }
      if (link.a == neighbor && link.b == node)
        {
          addr = link.ifaces.GetAddress(1);
          return true;
        }
    }
  addr = Ipv4Address::GetAny();
  return false;
}

static bool
GetNextHopAddress(const std::vector<LinkInfo>& links,
                  uint32_t current,
                  uint32_t next,
                  Ipv4Address& nextHop)
{
  return GetAddressOfNodeOnLink(links, next, current, nextHop);
}


static std::pair<uint32_t, uint32_t>
NormalizeUndirectedEdge(uint32_t a, uint32_t b)
{
  return std::make_pair(std::min(a, b), std::max(a, b));
}

static bool
FindPathById(const std::vector<MrPath>& paths, uint32_t pathId, MrPath& out)
{
  for (const auto& path : paths)
    {
      if (path.pathId == pathId)
        {
          out = path;
          return true;
        }
    }
  return false;
}

static bool
FindFirstUniqueDirectedEdgeForPath(const std::vector<MrPath>& paths,
                                   uint32_t lossPathId,
                                   uint32_t& from,
                                   uint32_t& to)
{
  std::map<std::pair<uint32_t, uint32_t>, uint32_t> edgeUseCount;
  for (const auto& path : paths)
    {
      for (uint32_t i = 0; i + 1 < path.nodes.size(); ++i)
        {
          ++edgeUseCount[NormalizeUndirectedEdge(path.nodes[i], path.nodes[i + 1])];
        }
    }

  MrPath selected;
  if (!FindPathById(paths, lossPathId, selected))
    {
      return false;
    }

  for (uint32_t i = 0; i + 1 < selected.nodes.size(); ++i)
    {
      const uint32_t u = selected.nodes[i];
      const uint32_t v = selected.nodes[i + 1];
      auto it = edgeUseCount.find(NormalizeUndirectedEdge(u, v));
      if (it != edgeUseCount.end() && it->second == 1)
        {
          from = u;
          to = v;
          return true;
        }
    }

  return false;
}

static Ptr<NetDevice>
GetReceiveDeviceForDirectedEdge(const std::vector<LinkInfo>& links, uint32_t from, uint32_t to)
{
  for (const auto& link : links)
    {
      if (link.a == from && link.b == to)
        {
          return link.devices.Get(1);
        }
      if (link.a == to && link.b == from)
        {
          return link.devices.Get(0);
        }
    }
  return nullptr;
}

static bool
ValidatePath(const std::vector<uint32_t>& path)
{
  if (path.size() < 2)
    {
      return false;
    }
  for (uint32_t i = 0; i + 1 < path.size(); ++i)
    {
      if (!IsEdgeInPathGraph(path[i], path[i + 1]))
        {
          return false;
        }
    }
  return true;
}

static std::vector<MrPath>
BuildDefaultGround300MrPaths(uint32_t senderIndex, uint32_t receiverIndex, uint32_t requestedCount)
{
  std::vector<MrPath> result;

  // 第一版只对当前论文实验默认端点给出有把握的次优路径集合。
  // 这些路径全部使用原 sparse Ground300 中已有边，不新增链路。
  if (senderIndex != 0 || receiverIndex != 299)
    {
      return result;
    }

  // path 1: 最短方向，利用第 0 行水平环的 0-19 边和第 19 列垂直环的 19-299 边。
  result.push_back({1, {0, 19, 299}});

  // path 2: 次优方向，沿第 0 行从 0 顺时针走到 19，再到 299。
  std::vector<uint32_t> p2;
  for (uint32_t n = 0; n <= 19; ++n)
    {
      p2.push_back(n);
    }
  p2.push_back(299);
  result.push_back({2, p2});

  // path 3: 另一条次优路径，先到 19，再沿第 19 列垂直环向下走到 299。
  std::vector<uint32_t> p3;
  p3.push_back(0);
  p3.push_back(19);
  for (uint32_t row = 1; row < GRID_HEIGHT; ++row)
    {
      p3.push_back(row * GRID_WIDTH + 19);
    }
  result.push_back({3, p3});

  std::vector<MrPath> filtered;
  for (const auto& path : result)
    {
      if (path.pathId <= requestedCount && ValidatePath(path.nodes))
        {
          filtered.push_back(path);
        }
    }
  return filtered;
}

static std::set<uint32_t>
BuildMrForwarderNodeSet(const std::vector<MrPath>& paths)
{
  std::set<uint32_t> nodes;
  for (const auto& path : paths)
    {
      for (uint32_t nodeId : path.nodes)
        {
          nodes.insert(nodeId);
        }
    }
  return nodes;
}

} // namespace

int
main(int argc, char* argv[])
{
  uint32_t senderIndex = 0;
  uint32_t receiverIndex = 299;
  uint32_t sessionId = 1;
  uint32_t mrGroupId = 1001;
  uint32_t mrPathCount = 3;
  uint32_t mrMinActivePaths = 2;
  uint32_t reservedBandwidthKbps = 200;
  uint32_t routerCapacityKbps = 100000;
  uint32_t forwarderRateKbps = 5000;
  uint32_t packetSize = 200;
  uint32_t protectedOfferedKbps = 200;
  uint32_t queueLimitPackets = 500;
  uint16_t forwarderPort = 10000;
  uint16_t receiverPort = 11001;

  double ospfStart = 1.0;
  double rsvpStart = 22.0;
  double pathConfigTime = 25.0;
  double firstPathTime = 27.0;
  double secondPathTime = 29.0;
  double mrManualInstallTime = 34.0;
  double dataStart = 36.0;
  double dataStop = 48.0;
  double snapshotTime = 49.0;
  double tearTime = 52.0;
  double teardownCheckTime = 55.0;
  double stopTime = 60.0;

  bool useColumnAreas = true;
  bool verbose = true;
  bool requireStrictForwarderTraversal = true;
  std::string lossMode = "no-loss";
  uint32_t lossPathId = 3;
  double singlePathLossRate = 1.0;
  double lossStart = -1.0;
  double lossStop = -1.0;
  double lossGuardSeconds = 0.01;

  CommandLine cmd(__FILE__);
  cmd.AddValue("senderIndex", "MR-RSVP sender node, first version supports 0", senderIndex);
  cmd.AddValue("receiverIndex", "MR-RSVP receiver node, first version supports 299", receiverIndex);
  cmd.AddValue("sessionId", "RSVP session id", sessionId);
  cmd.AddValue("mrGroupId", "MR group id", mrGroupId);
  cmd.AddValue("mrPathCount", "Number of MR paths to register, max 3 for this first version", mrPathCount);
  cmd.AddValue("mrMinActivePaths", "Minimum expected MR paths", mrMinActivePaths);
  cmd.AddValue("reservedBandwidthKbps", "RSVP reserved bandwidth", reservedBandwidthKbps);
  cmd.AddValue("routerCapacityKbps", "Simplified per-router RSVP capacity", routerCapacityKbps);
  cmd.AddValue("forwarderRateKbps", "RsvpQosForwarder output rate", forwarderRateKbps);
  cmd.AddValue("protectedOfferedKbps", "MR protected UDP offered load", protectedOfferedKbps);
  cmd.AddValue("packetSize", "MR protected UDP packet size", packetSize);
  cmd.AddValue("queueLimitPackets", "RsvpQosForwarder queue limit", queueLimitPackets);
  cmd.AddValue("ospfStart", "OSPF start time", ospfStart);
  cmd.AddValue("rsvpStart", "RSVP app start time", rsvpStart);
  cmd.AddValue("pathConfigTime", "MR path registration print/check time", pathConfigTime);
  cmd.AddValue("firstPathTime", "First RSVP SendPath time", firstPathTime);
  cmd.AddValue("secondPathTime", "Second RSVP SendPath time", secondPathTime);
  cmd.AddValue("mrManualInstallTime", "Manual MR forwarder state install time", mrManualInstallTime);
  cmd.AddValue("dataStart", "MR data start time", dataStart);
  cmd.AddValue("dataStop", "MR data stop time", dataStop);
  cmd.AddValue("snapshotTime", "MR snapshot time", snapshotTime);
  cmd.AddValue("tearTime", "PathTear time", tearTime);
  cmd.AddValue("teardownCheckTime", "Teardown check time", teardownCheckTime);
  cmd.AddValue("stopTime", "Simulation stop time", stopTime);
  cmd.AddValue("useColumnAreas", "true=column areas, false=single area", useColumnAreas);
  cmd.AddValue("verbose", "Print detailed logs", verbose);
  cmd.AddValue("requireStrictForwarderTraversal",
               "If true, also require non-zero forwarding counters on manually selected intermediate path nodes. Default true in this strict version: manually registered MR pathId must traverse the selected intermediate forwarders.",
               requireStrictForwarderTraversal);
  cmd.AddValue("lossMode",
               "MR data-plane loss mode: no-loss or single-path-data-loss. single-path-data-loss keeps all MR paths registered but drops packets on one physical link of lossPathId.",
               lossMode);
  cmd.AddValue("lossPathId",
               "MR pathId whose unique physical link will receive data-plane loss in single-path-data-loss mode. Default 3 because path 3 has a unique vertical-link segment in the sparse Ground300 topology.",
               lossPathId);
  cmd.AddValue("singlePathLossRate",
               "Packet error rate for the selected physical link in single-path-data-loss mode. Use 1.0 for deterministic full-path data loss.",
               singlePathLossRate);
  cmd.AddValue("lossStart",
               "Loss injection start time. Negative means dataStart - lossGuardSeconds.",
               lossStart);
  cmd.AddValue("lossStop",
               "Loss injection stop time. Negative means snapshotTime + lossGuardSeconds, so queued packets on the loss path are still covered after dataStop.",
               lossStop);
  cmd.AddValue("lossGuardSeconds",
               "Guard interval around the MR data window for deterministic link-loss injection.",
               lossGuardSeconds);
  cmd.Parse(argc, argv);

  if (mrPathCount == 0)
    {
      mrPathCount = 1;
    }
  if (mrPathCount > 3)
    {
      std::cout << "WARN: first version supports at most 3 manually selected paths; clamp to 3."
                << std::endl;
      mrPathCount = 3;
    }

  const bool singlePathDataLossMode = (lossMode == "single-path-data-loss");
  if (lossMode != "no-loss" && !singlePathDataLossMode)
    {
      std::cerr << "Unsupported lossMode=" << lossMode
                << ". Supported values: no-loss, single-path-data-loss." << std::endl;
      return 1;
    }
  if (singlePathLossRate < 0.0 || singlePathLossRate > 1.0)
    {
      std::cerr << "singlePathLossRate must be in [0,1]." << std::endl;
      return 1;
    }
  if (lossGuardSeconds < 0.0)
    {
      std::cerr << "lossGuardSeconds must be non-negative." << std::endl;
      return 1;
    }
  if (lossStart < 0.0)
    {
      lossStart = std::max(0.0, dataStart - lossGuardSeconds);
    }
  if (lossStop < 0.0)
    {
      lossStop = snapshotTime + lossGuardSeconds;
    }

  if (!(ospfStart < rsvpStart && rsvpStart < firstPathTime && firstPathTime < dataStart &&
        dataStart < dataStop && dataStop < snapshotTime && snapshotTime < tearTime &&
        tearTime < teardownCheckTime && teardownCheckTime < stopTime))
    {
      std::cerr << "Invalid timeline. Need ospfStart < rsvpStart < firstPathTime < dataStart "
                << "< dataStop < snapshotTime < tearTime < teardownCheckTime < stopTime."
                << std::endl;
      return 1;
    }

  if (singlePathDataLossMode && !(0.0 <= lossStart && lossStart < lossStop && lossStop <= tearTime &&
                                    lossStart <= dataStart && dataStop <= lossStop))
    {
      std::cerr << "Invalid loss window. Need 0 <= lossStart < lossStop <= tearTime and "
                << "lossStart <= dataStart <= dataStop <= lossStop." << std::endl;
      return 1;
    }

  std::cout << "=== MR-RSVP over OSPF Ground300 严格逐跳次优多路径冗余测试 ===" << std::endl;
  std::cout << "拓扑: 300节点 sparse Ground, 第0行水平环 + 所有列垂直环; 不新增链路"
            << std::endl;
  std::cout << "发送方=" << senderIndex << " 接收方=" << receiverIndex
            << " sessionId=" << sessionId << " mrGroupId=" << mrGroupId
            << " mrPathCount=" << mrPathCount << std::endl;
  std::cout << "MR路径选择: 显式选择已有拓扑中的最短/次优路径, 不要求只取OSPF最短路径"
            << std::endl;
  std::cout << "验证边界: RSVP/MR 控制面按当前 OSPF provider 可能只建立单基础路径; "
            << "多路径冗余由手工注册 MR pathId 数据面完成" << std::endl;
  std::cout << "strict修正: 为每个 MR pathId 对应的 child session 安装 protected 状态，"
            << "使中间 forwarder 能进入 MR hop-by-hop 分支" << std::endl;
  std::cout << "lossMode=" << lossMode;
  if (singlePathDataLossMode)
    {
      std::cout << " lossPathId=" << lossPathId
                << " singlePathLossRate=" << singlePathLossRate;
    }
  std::cout << std::endl;

  NodeContainer nodes;
  nodes.Create(NODE_COUNT);

  InternetStackHelper internet;
  internet.Install(nodes);

  PointToPointHelper p2p;
  p2p.SetDeviceAttribute("DataRate", StringValue("100Mbps"));
  p2p.SetChannelAttribute("Delay", StringValue("10ms"));

  MetricsAdjList metrics(nodes.GetN());
  std::vector<LinkInfo> links;
  BuildSparseGround300Topology(nodes, p2p, metrics, links, 1);
  AssignPointToPointAddresses(links);

  // 使用 path 1/2 的共同最后一跳 19->299 上的 receiver 接口作为 RSVP receiver address。
  Ipv4Address receiverAddress = Ipv4Address::GetAny();
  if (!GetAddressOfNodeOnLink(links, receiverIndex, 19, receiverAddress))
    {
      receiverAddress = GetFirstNonLoopbackAddress(nodes.Get(receiverIndex));
    }

  std::vector<MrPath> mrPaths = BuildDefaultGround300MrPaths(senderIndex, receiverIndex, mrPathCount);
  if (mrPaths.size() < mrMinActivePaths)
    {
      std::cerr << "FAIL: 当前第一版只对 sender=0 receiver=299 提供有把握的 MR 次优路径。"
                << " 已构造路径数=" << mrPaths.size()
                << " 低于 mrMinActivePaths=" << mrMinActivePaths << std::endl;
      return 1;
    }

  uint32_t lossFrom = 0;
  uint32_t lossTo = 0;
  Ptr<NetDevice> lossReceiveDevice = nullptr;
  Ptr<RateErrorModel> lossErrorModel = nullptr;
  bool lossInjectionConfigured = false;
  if (singlePathDataLossMode)
    {
      if (!FindFirstUniqueDirectedEdgeForPath(mrPaths, lossPathId, lossFrom, lossTo))
        {
          std::cerr << "FAIL: cannot find a unique physical edge for lossPathId=" << lossPathId
                    << ". In this sparse topology pathId=1 shares both edges with other paths; "
                    << "use lossPathId=2 or 3 for isolated single-path data loss." << std::endl;
          return 1;
        }
      lossReceiveDevice = GetReceiveDeviceForDirectedEdge(links, lossFrom, lossTo);
      if (!lossReceiveDevice)
        {
          std::cerr << "FAIL: cannot find receive device for directed loss edge "
                    << lossFrom << " -> " << lossTo << std::endl;
          return 1;
        }
      lossErrorModel = CreateObject<RateErrorModel>();
      lossErrorModel->SetAttribute("ErrorUnit", EnumValue(RateErrorModel::ERROR_UNIT_PACKET));
      lossErrorModel->SetAttribute("ErrorRate", DoubleValue(0.0));
      lossReceiveDevice->SetAttribute("ReceiveErrorModel", PointerValue(lossErrorModel));
      lossInjectionConfigured = true;
    }

  std::cout << "Receiver IPv4 address used by RSVP/MR sink: " << receiverAddress << std::endl;
  std::cout << "=== MR路径候选 ===" << std::endl;
  for (const auto& path : mrPaths)
    {
      std::cout << "pathId=" << path.pathId << " hops=" << (path.nodes.size() - 1)
                << " path=" << PathToString(path.nodes) << std::endl;
    }
  if (singlePathDataLossMode)
    {
      std::cout << "=== MR数据面丢包注入 ===" << std::endl;
      std::cout << "single-path-data-loss: pathId=" << lossPathId
                << " directedEdge=" << lossFrom << " -> " << lossTo
                << " lossRate=" << singlePathLossRate
                << " window=[" << lossStart << ", " << lossStop << "]" << std::endl;
    }

  OspfAppHelper ospfHelper;
  ospfHelper.SetAttribute("HelloInterval", TimeValue(Seconds(5.0)));
  ospfHelper.SetAttribute("RouterDeadInterval", TimeValue(Seconds(15.0)));
  ospfHelper.SetAttribute("LSUInterval", TimeValue(Seconds(2.5)));

  ApplicationContainer ospfApps = OspfApp::SetAllNodesMetrices(ospfHelper, nodes, &metrics);
  for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
      Ptr<OspfApp> app = FindOspfApp(nodes.Get(i));
      if (!app)
        {
          std::cerr << "FAIL: missing OSPF app on node " << i << std::endl;
          return 1;
        }
      if (useColumnAreas)
        {
          app->SetArea((i % GRID_WIDTH) + 1);
        }
      else
        {
          app->SetArea(1);
        }
    }
  ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
  ospfApps.Start(Seconds(ospfStart));
  ospfApps.Stop(Seconds(stopTime));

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
      app->SetMrMinActivePaths(mrMinActivePaths);
      app->SetMrStrictPathCount(false);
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

  Ptr<RsvpMrUdpReceiver> mrReceiver = CreateObject<RsvpMrUdpReceiver>();
  mrReceiver->SetAttribute("ListenPort", UintegerValue(receiverPort));
  mrReceiver->SetAttribute("WindowSize", UintegerValue(10000));
  nodes.Get(receiverIndex)->AddApplication(mrReceiver);
  mrReceiver->SetStartTime(Seconds(0.0));
  mrReceiver->SetStopTime(Seconds(stopTime));

  std::set<uint32_t> mrForwarderNodes = BuildMrForwarderNodeSet(mrPaths);
  std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());
  ApplicationContainer forwarderApps;

  for (uint32_t nodeId : mrForwarderNodes)
    {
      Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
      forwarder->SetAttribute("ListenPort", UintegerValue(forwarderPort));
      forwarder->SetAttribute("RemoteAddress",
                              AddressValue(InetSocketAddress(receiverAddress, receiverPort)));
      forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(receiverPort));
      forwarder->SetAttribute("ProtectedRemotePort", UintegerValue(receiverPort));
      forwarder->SetAttribute("OutputRate",
                              DataRateValue(DataRate(std::to_string(forwarderRateKbps) + "Kbps")));
      forwarder->SetAttribute("QueueLimitPackets", UintegerValue(queueLimitPackets));
      forwarder->SetHopByHopForwardingEnabled(true);
      forwarder->SetNextHopForwarderPort(forwarderPort);
      forwarder->SetRouteProvider(providers[nodeId]);

      nodes.Get(nodeId)->AddApplication(forwarder);
      forwarderApps.Add(forwarder);
      forwarders[nodeId] = forwarder;
      rsvpApps[nodeId]->SetQosForwarder(forwarder);
    }
  forwarderApps.Start(Seconds(rsvpStart));
  forwarderApps.Stop(Seconds(stopTime));

  Ptr<RsvpTaggedUdpClient> client = CreateObject<RsvpTaggedUdpClient>();
  client->SetAttribute("PacketSize", UintegerValue(packetSize));
  client->SetAttribute("DataRate",
                       DataRateValue(DataRate(std::to_string(protectedOfferedKbps) + "Kbps")));
  client->SetAttribute("SessionId", UintegerValue(sessionId));
  client->SetAttribute("IsReserved", BooleanValue(true));
  client->SetAttribute("EnableMrRsvp", BooleanValue(true));
  client->SetAttribute("MrGroupId", UintegerValue(mrGroupId));
  client->SetAttribute("MrReplicaCount", UintegerValue(static_cast<uint32_t>(mrPaths.size())));
  client->SetRsvpApp(rsvpApps[senderIndex]);
  client->SetRemote(InetSocketAddress(GetFirstNonLoopbackAddress(nodes.Get(senderIndex)), forwarderPort),
                    forwarderPort);
  nodes.Get(senderIndex)->AddApplication(client);
  client->SetStartTime(Seconds(dataStart));
  client->SetStopTime(Seconds(dataStop));

  if (lossInjectionConfigured && lossErrorModel)
    {
      Simulator::Schedule(Seconds(lossStart), [=]() {
        lossErrorModel->SetAttribute("ErrorRate", DoubleValue(singlePathLossRate));
        std::cout << "=== single-path-data-loss enabled ===" << std::endl;
        std::cout << "pathId=" << lossPathId << " directedEdge=" << lossFrom << " -> " << lossTo
                  << " lossRate=" << singlePathLossRate
                  << " at t=" << Simulator::Now().GetSeconds() << "s" << std::endl;
      });
      Simulator::Schedule(Seconds(lossStop), [=]() {
        lossErrorModel->SetAttribute("ErrorRate", DoubleValue(0.0));
        std::cout << "=== single-path-data-loss disabled ===" << std::endl;
        std::cout << "pathId=" << lossPathId << " directedEdge=" << lossFrom << " -> " << lossTo
                  << " at t=" << Simulator::Now().GetSeconds() << "s" << std::endl;
      });
    }

  bool senderRouteFound = false;
  bool senderReservationEstablished = false;
  bool manualMrStateInstalled = false;
  bool mrDataReceived = false;
  bool teardownClean = false;
  std::vector<uint32_t> establishedPathIds;
  std::map<uint32_t, uint64_t> forwarderBytesBeforeData;
  std::map<uint32_t, uint64_t> forwarderBytesAtSnapshot;
  bool strictForwarderTraversalObserved = true;
  uint32_t totalMrNoPathDrop = 0;

  Simulator::Schedule(Seconds(pathConfigTime), [&]() {
    auto route = providers[senderIndex]->Lookup(receiverAddress);
    senderRouteFound = route.found;
    std::cout << "=== OSPF route provider 基础检查 ===" << std::endl;
    std::cout << "sender route found=" << (route.found ? "true" : "false")
              << " nextHop=" << route.nextHop
              << " ifIndex=" << route.interfaceIndex
              << " metric=" << route.metric << std::endl;
  });

  Simulator::Schedule(Seconds(firstPathTime), [&, sessionId]() {
    if (verbose)
      {
        std::cout << Simulator::Now().GetSeconds()
                  << "s Sender SendPath session=" << sessionId << std::endl;
      }
    rsvpApps[senderIndex]->SendPath(sessionId);
  });

  Simulator::Schedule(Seconds(secondPathTime), [&, sessionId]() {
    if (verbose)
      {
        std::cout << Simulator::Now().GetSeconds()
                  << "s Sender SendPath retry session=" << sessionId << std::endl;
      }
    rsvpApps[senderIndex]->SendPath(sessionId);
  });

  Simulator::Schedule(Seconds(mrManualInstallTime), [&]() {
    senderReservationEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(sessionId);

    // 第一版关键点：由于 OSPF provider 默认返回单下一跳，MR path 不依赖 ECMP；
    // 在已有拓扑上显式注册 pathId -> 下一跳，并给所有 MR path 节点安装 forwarder 数据面状态。
    for (uint32_t nodeId : mrForwarderNodes)
      {
        Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
        if (!fwd)
          {
            continue;
          }

        // 保留 base session 状态，方便与 RSVP 控制面状态口径对应。
        fwd->AddProtectedSession(sessionId, reservedBandwidthKbps);
        fwd->RegisterSessionReceiver(sessionId, receiverAddress);

        // 关键修复：RsvpTaggedUdpClient 的 MR 数据包 sessionId 不是 base sessionId，
        // 而是 baseSessionId * 100 + pathId。若不安装这些 child session，
        // 中间 forwarder 会把 MR 副本归入 best-effort，无法进入 MR hop-by-hop 分支。
        for (const auto& path : mrPaths)
          {
            const uint32_t childSessionId = GetMrChildSessionId(sessionId, path.pathId);
            fwd->AddProtectedSession(childSessionId, reservedBandwidthKbps);
            fwd->RegisterSessionReceiver(childSessionId, receiverAddress);
          }
      }

    for (const auto& path : mrPaths)
      {
        for (uint32_t i = 0; i + 1 < path.nodes.size(); ++i)
          {
            const uint32_t current = path.nodes[i];
            const uint32_t next = path.nodes[i + 1];
            Ipv4Address nextHop = Ipv4Address::GetAny();
            const bool ok = GetNextHopAddress(links, current, next, nextHop);
            if (ok && forwarders[current])
              {
                forwarders[current]->RegisterMrPath(mrGroupId, path.pathId, nextHop);
              }
            else
              {
                std::cout << "WARN: cannot register MR path pathId=" << path.pathId
                          << " current=" << current << " next=" << next << std::endl;
              }
          }

        // 如果某条路径最后一跳进入 receiver 的 forwarderPort，则 receiver forwarder 将其送到 MR sink。
        if (forwarders[receiverIndex])
          {
            forwarders[receiverIndex]->RegisterMrPath(mrGroupId, path.pathId, receiverAddress);
          }
      }

    manualMrStateInstalled = true;
    establishedPathIds = rsvpApps[senderIndex]->GetMrEstablishedPathIds(sessionId, mrGroupId);

    std::cout << "=== MR数据面路径注册 ===" << std::endl;
    std::cout << "RSVP sender reservation established="
              << (senderReservationEstablished ? "true" : "false") << std::endl;
    std::cout << "RsvpApp established MR path ids=" << establishedPathIds.size()
              << " (第一版主要验证手工注册的次优 MR 数据面路径)" << std::endl;
    std::cout << "manual MR paths registered=" << mrPaths.size() << std::endl;
    for (const auto& path : mrPaths)
      {
        std::cout << "  pathId=" << path.pathId
                  << " childSessionId=" << GetMrChildSessionId(sessionId, path.pathId)
                  << " path=" << PathToString(path.nodes) << std::endl;
      }

    // 记录数据开始前各 forwarder 计数，用于快照阶段观察哪些节点真正有转发活动。
    forwarderBytesBeforeData.clear();
    for (uint32_t nodeId : mrForwarderNodes)
      {
        if (forwarders[nodeId])
          {
            forwarderBytesBeforeData[nodeId] = forwarders[nodeId]->GetProtectedForwardedBytes();
          }
      }
  });

  Simulator::Schedule(Seconds(dataStart), [&]() {
    std::cout << "=== MR-RSVP 数据开始 ===" << std::endl;
    std::cout << "client sends to local sender forwarder port " << forwarderPort
              << ", receiver MR port " << receiverPort << std::endl;
  });

  Simulator::Schedule(Seconds(snapshotTime), [&]() {
    const uint64_t originalTx = client->GetOriginalTxPackets();
    const uint64_t replicaTx = client->GetReplicaTxPackets();
    const uint64_t uniqueRx = mrReceiver->GetUniqueRx();
    const uint64_t duplicateRx = mrReceiver->GetDuplicateRx();
    const uint64_t totalReplicaRx = uniqueRx + duplicateRx;
    const uint64_t replicaLoss = (replicaTx >= totalReplicaRx) ? (replicaTx - totalReplicaRx) : 0ull;

    totalMrNoPathDrop = 0;
    for (uint32_t nodeId : mrForwarderNodes)
      {
        if (forwarders[nodeId])
          {
            totalMrNoPathDrop += forwarders[nodeId]->GetMrNoPathDropCount();
          }
      }

    mrDataReceived = (uniqueRx > 0);

    std::cout << "=== MR-RSVP 数据面快照 ===" << std::endl;
    std::cout << "manual MR paths registered: " << mrPaths.size() << std::endl;
    std::cout << "RsvpApp established MR paths: " << establishedPathIds.size() << std::endl;
    std::cout << "original packets sent: " << originalTx << std::endl;
    std::cout << "replica packets sent: " << replicaTx << std::endl;
    std::cout << "unique packets delivered: " << uniqueRx << std::endl;
    std::cout << "duplicate packets suppressed: " << duplicateRx << std::endl;
    std::cout << "total replicas received at receiver: " << totalReplicaRx << std::endl;
    std::cout << "replica packets lost in data plane: " << replicaLoss << std::endl;
    std::cout << std::fixed << std::setprecision(6);
    std::cout << "packet delivery ratio (unique/original): "
              << SafeRatio(uniqueRx, originalTx) << std::endl;
    std::cout << "replica overhead (replica/original): "
              << SafeRatio(replicaTx, originalTx) << std::endl;
    std::cout << "duplicate suppression ratio (duplicate/totalReplicaRx): "
              << SafeRatio(duplicateRx, totalReplicaRx) << std::endl;
    std::cout << "data-plane replica loss ratio (replicaLoss/replicaTx): "
              << SafeRatio(replicaLoss, replicaTx) << std::endl;
    std::cout << std::defaultfloat;
    if (singlePathDataLossMode)
      {
        std::cout << "lossMode=single-path-data-loss lossPathId=" << lossPathId
                  << " expected deterministic full-loss replicas="
                  << ((singlePathLossRate >= 0.999999) ? originalTx : 0)
                  << std::endl;
      }
    for (const auto& path : mrPaths)
      {
        std::cout << "pathId " << path.pathId
                  << " replicas received: " << mrReceiver->GetPathRxCount(path.pathId)
                  << std::endl;
      }
    std::cout << "total MR no-path drops in forwarders: " << totalMrNoPathDrop << std::endl;

    forwarderBytesAtSnapshot.clear();
    strictForwarderTraversalObserved = true;
    std::set<uint32_t> strictIntermediateNodes;
    for (const auto& path : mrPaths)
      {
        if (singlePathDataLossMode && path.pathId == lossPathId)
          {
            // 丢包路径在注入点之后预期不会继续逐跳转发，因此严格逐跳检查只要求未丢包路径。
            continue;
          }
        // 排除发送端和接收端，只把候选路径中间节点作为严格逐跳观察对象。
        for (uint32_t i = 1; i + 1 < path.nodes.size(); ++i)
          {
            strictIntermediateNodes.insert(path.nodes[i]);
          }
      }

    for (uint32_t nodeId : mrForwarderNodes)
      {
        Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
        if (fwd)
          {
            const uint64_t bytesNow = fwd->GetProtectedForwardedBytes();
            const uint64_t bytesBefore = forwarderBytesBeforeData.count(nodeId)
                                           ? forwarderBytesBeforeData[nodeId]
                                           : 0;
            const uint64_t delta = (bytesNow >= bytesBefore) ? (bytesNow - bytesBefore) : 0;
            forwarderBytesAtSnapshot[nodeId] = bytesNow;
            if (strictIntermediateNodes.count(nodeId) && delta == 0)
              {
                strictForwarderTraversalObserved = false;
              }

            std::cout << "forwarder node " << nodeId
                      << " protectedForwardedBytes=" << bytesNow
                      << " protectedForwardedDelta=" << delta
                      << " protectedDrops=" << fwd->GetProtectedDroppedPackets()
                      << " mrNoPathDrops=" << fwd->GetMrNoPathDropCount()
                      << std::endl;
          }
      }

    if (!strictForwarderTraversalObserved)
      {
        std::cout << "WARN: 部分手工候选路径中间节点没有 forwarder 转发增量。"
                  << " 当前版本默认不把严格逐跳遍历作为 PASS 条件；"
                  << " 若要强制验证，请加 --requireStrictForwarderTraversal=true。"
                  << std::endl;
      }
  });

  Simulator::Schedule(Seconds(tearTime - 0.1), [&]() {
    rsvpApps[senderIndex]->SetPathRefreshEnabled(false);
  });

  Simulator::Schedule(Seconds(tearTime), [&, sessionId]() {
    if (verbose)
      {
        std::cout << Simulator::Now().GetSeconds()
                  << "s Sender SendPathTear session=" << sessionId << std::endl;
      }
    rsvpApps[senderIndex]->SendPathTear(sessionId);

    // 清理第一版手工安装的 MR 数据面状态，避免把它误认为 RSVP PathTear 未清理。
    for (uint32_t nodeId : mrForwarderNodes)
      {
        Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
        if (!fwd)
          {
            continue;
          }
        fwd->RemoveProtectedSession(sessionId);
        fwd->UnregisterSessionReceiver(sessionId);
        for (const auto& path : mrPaths)
          {
            const uint32_t childSessionId = GetMrChildSessionId(sessionId, path.pathId);
            fwd->RemoveProtectedSession(childSessionId);
            fwd->UnregisterSessionReceiver(childSessionId);
            fwd->UnregisterMrPath(mrGroupId, path.pathId);
          }
      }
  });

  Simulator::Schedule(Seconds(teardownCheckTime), [&]() {
    bool residual = false;
    for (uint32_t nodeId : mrForwarderNodes)
      {
        Ptr<RsvpQosForwarder> fwd = forwarders[nodeId];
        if (!fwd)
          {
            continue;
          }
        if (fwd->IsProtectedSession(sessionId) || fwd->HasSessionReceiver(sessionId))
          {
            residual = true;
          }
        for (const auto& path : mrPaths)
          {
            const uint32_t childSessionId = GetMrChildSessionId(sessionId, path.pathId);
            if (fwd->IsProtectedSession(childSessionId) || fwd->HasSessionReceiver(childSessionId))
              {
                residual = true;
              }
          }
      }
    teardownClean = !residual && !rsvpApps[senderIndex]->HasEstablishedReservation(sessionId);

    std::cout << "=== MR teardown 检查 ===" << std::endl;
    std::cout << "sender reservation cleared="
              << (!rsvpApps[senderIndex]->HasEstablishedReservation(sessionId) ? "true" : "false")
              << std::endl;
    std::cout << "manual MR forwarder residual=" << (residual ? "true" : "false")
              << std::endl;
  });

  Simulator::Stop(Seconds(stopTime));
  Simulator::Run();

  const uint64_t originalTx = client->GetOriginalTxPackets();
  const uint64_t replicaTx = client->GetReplicaTxPackets();
  const uint64_t uniqueRx = mrReceiver->GetUniqueRx();
  const uint64_t duplicateRx = mrReceiver->GetDuplicateRx();
  const uint64_t totalReplicaRx = uniqueRx + duplicateRx;
  const uint64_t replicaLoss = (replicaTx >= totalReplicaRx) ? (replicaTx - totalReplicaRx) : 0ull;

  uint32_t pathRxNonZero = 0;
  for (const auto& path : mrPaths)
    {
      if (mrReceiver->GetPathRxCount(path.pathId) > 0)
        {
          ++pathRxNonZero;
        }
    }

  const bool cond1 = senderRouteFound;
  // 当前 OSPF route provider 主要返回单下一跳；MR 控制面最低验证口径是至少建立 1 条基础 MR path。
  const bool cond2 = !establishedPathIds.empty();
  const bool cond3 = manualMrStateInstalled && mrPaths.size() >= mrMinActivePaths;
  const bool cond4 = (originalTx > 0 && replicaTx == originalTx * mrPaths.size());
  const bool cond5 = (uniqueRx == originalTx && originalTx > 0);
  const bool cond6 = (mrPaths.size() <= 1 || duplicateRx > 0);
  const bool cond7 = (pathRxNonZero >= std::min<uint32_t>(mrMinActivePaths, mrPaths.size()));
  const bool cond8 = (totalMrNoPathDrop == 0);
  const bool cond9 = teardownClean;
  const bool cond10 = (!requireStrictForwarderTraversal || strictForwarderTraversalObserved);

  std::cout << "=== 最终 MR-RSVP over OSPF 结果 ===" << std::endl;
  std::cout << "原始数据包发送数: " << originalTx << std::endl;
  std::cout << "副本数据包发送数: " << replicaTx << std::endl;
  std::cout << "唯一数据包投递数: " << uniqueRx << std::endl;
  std::cout << "重复数据包抑制数: " << duplicateRx << std::endl;
  std::cout << "数据平面中丢失的副本数据包: " << replicaLoss << std::endl;
  std::cout << std::fixed << std::setprecision(6);
  std::cout << "数据包投递率 (唯一/原始): "
            << SafeRatio(uniqueRx, originalTx) << std::endl;
  std::cout << "副本开销 (副本/原始): "
            << SafeRatio(replicaTx, originalTx) << std::endl;
  std::cout << "重复抑制率 (重复/总副本接收): "
            << SafeRatio(duplicateRx, totalReplicaRx) << std::endl;
  std::cout << "数据平面副本丢失率 (副本丢失/副本发送): "
            << SafeRatio(replicaLoss, replicaTx) << std::endl;
  std::cout << std::defaultfloat;
  std::cout << "RsvpApp建立的MR路径ID数: " << establishedPathIds.size() << std::endl;
  std::cout << "手动注册的MR路径数: " << mrPaths.size() << std::endl;
  std::cout << "严格要求经过转发器: "
            << (requireStrictForwarderTraversal ? "是" : "否") << std::endl;
  std::cout << "实际观察到经过转发器: "
            << (strictForwarderTraversalObserved ? "是" : "否") << std::endl;
  std::cout << "丢包模式: " << lossMode << std::endl;
  if (singlePathDataLossMode)
    {
      std::cout << "丢包路径ID: " << lossPathId
                << " 丢包链路: " << lossFrom << " -> " << lossTo
                << " 单路径丢包率: " << singlePathLossRate << std::endl;
    }

  const bool cond11 = (!singlePathDataLossMode || singlePathLossRate < 0.999999 ||
                       (replicaLoss == originalTx &&
                        mrReceiver->GetPathRxCount(lossPathId) == 0 &&
                        uniqueRx == originalTx));

  std::cout << "=== 验证 ===" << std::endl;
  PrintCheck(cond1, "OSPF route provider 找到 sender 到 receiver 的基础路由");
  PrintCheck(cond2, "MR-RSVP 控制面至少建立 1 条基础 MR path（当前 OSPF provider 单下一跳限制下的最低口径）");
  PrintCheck(cond3, "MR 次优数据面路径已在原拓扑上手工注册");
  PrintCheck(cond4, "replicaTx == originalTx * manualMrPathCount");
  PrintCheck(cond5, "uniqueRx == originalTx");
  PrintCheck(cond6, "多路径场景出现 duplicate replicas 并被 receiver 抑制");
  PrintCheck(cond7, "至少 minActivePaths 条 MR pathId 在接收端有副本到达");
  PrintCheck(cond8, "forwarder 未出现 MR no-path drop");
  PrintCheck(cond9, "PathTear 后手工 MR forwarder 状态已清理");
  if (requireStrictForwarderTraversal)
    {
      PrintCheck(cond10, "严格逐跳候选路径中间 forwarder 有转发增量");
    }
  if (singlePathDataLossMode && singlePathLossRate >= 0.999999)
    {
      PrintCheck(cond11, "single-path-data-loss 下指定 pathId 副本全部丢失且 unique delivery 保持完整");
    }
  else if (!strictForwarderTraversalObserved)
    {
      std::cout << "WARN: 本次未要求严格逐跳转发计数通过；"
                << "当前第一版验证的是手工 MR pathId 数据面冗余与接收端去重。"
                << std::endl;
    }

  const bool pass = cond1 && cond2 && cond3 && cond4 && cond5 && cond6 && cond7 && cond8 && cond9 && cond10 && cond11;
  std::cout << "=== 摘要 ===" << std::endl;
  if (pass)
    {
      if (singlePathDataLossMode)
        {
          std::cout << "通过 - MR-RSVP 冗余数据面已按手工次优 pathId 严格逐跳转发，"
                    << "并在指定路径数据面丢包下保持 unique delivery。" << std::endl;
        }
      else
        {
          std::cout << "通过 - MR-RSVP 冗余数据面已按手工次优 pathId 在 OSPF Ground300 原拓扑上严格逐跳转发。"
                    << std::endl;
        }
    }
  else
    {
      std::cout << "失败 - 请查看上方 FAIL 项。" << std::endl;
    }

  Simulator::Destroy();
  return pass ? 0 : 1;
}
