/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-ospf-ground300-slice-vs-noslice-example.cc
 * \brief Ground300 OSPF 场景下 RSVP 单路径 QoS 切片与 no-RSVP baseline 对比实验。
 *
 * 实验目标：
 * - 复用 15 x 20 = 300 节点 Ground 稀疏拓扑：第一行水平环 + 所有列垂直环；
 * - 安装自定义 OSPF，并使用 OspfRsvpRouteProvider 为 RSVP 与 forwarder 提供 next-hop；
 * - 背景业务：多条普通 UDP 流，不携带 RSVP tag，经 RsvpQosForwarder best-effort 路径转发；
 * - 保障业务：
 *   1) enableRsvpSlice=true  时，先建立 RSVP reservation，再用 RsvpTaggedUdpClient 发送 reserved protected flow；
 *   2) enableRsvpSlice=false 时，不建立 RSVP reservation，仍用 RsvpTaggedUdpClient 发送 non-reserved protected-like flow，作为 no-RSVP baseline；
 * - 通过 RsvpQosForwarder 的 OutputRate 构造应用层瓶颈，使背景业务与保障业务竞争；
 * - no-RSVP baseline 的 protected-like flow 也会发往同一 OSPF 下一跳 forwarder，使其与背景业务共享同一应用层瓶颈；
 * - fairBottleneckMode=true 时使用受控单瓶颈设计：保障业务和所有背景流都从 senderIndex 发往同一个第一跳 RsvpQosForwarder；
 * - roundRobinBackgroundInFairMode=true 时，20 条背景流保留为 20 个逻辑 flowId，但由一个 round-robin 背景发送器统一发出，避免多 socket/application 调度偏置；
 * - fairBottleneckMode=false 时保留自然多源背景流模式，用于路径诊断，不作为严格公平 QoS 对比；
 * - 输出保障业务、普通背景业务、整体业务的发包数、收包数、丢包率、PDR、吞吐量、每条背景流明细和路径诊断。
 *
 * 语义边界：
 * - 本例程验证的是“单路径 RSVP QoS 切片 vs no-RSVP baseline”；
 * - 不验证 MR-RSVP 多路径复制；
 * - RsvpQosForwarder 是应用层原型，不等价于 QueueDisc / TrafficControl / NetDevice 层真实 QoS；
 * - 结果可用于比较当前原型中 RSVP protected flow 与 best-effort background 的统计差异，不应外推为严格 SLA 保证。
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
#include "ns3/rsvp-flow-tag.h"
#include "ns3/rsvp-tagged-udp-client.h"
#include "ns3/rsvp-tagged-udp-server.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("RsvpOspfGround300SliceVsNoSliceExample");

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

struct FlowStats
{
  uint64_t packets = 0;
  uint64_t bytes = 0;
};

struct BackgroundFlowInfo
{
  uint32_t flowId = 0;
  uint32_t sourceNodeId = 0;
  Ptr<class CountingUdpClient> client;
  bool routeFound = false;
  bool firstHopIsReceiver = false;
  bool usesForwarder = false;
  bool goesThroughBottleneck = false;
  bool sharesProtectedRouter = false;
  uint32_t nextHopNodeId = UINT32_MAX;
  Ipv4Address nextHopAddress = Ipv4Address::GetAny();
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

static uint32_t
LookupNodeIdForAddress(Ipv4Address addr, const AddressToNodeMap& addrToNode)
{
  auto it = addrToNode.find(addr.Get());
  if (it == addrToNode.end())
    {
      return UINT32_MAX;
    }
  return it->second;
}

static bool
PathContainsNode(const std::vector<uint32_t>& path, uint32_t nodeId)
{
  return std::find(path.begin(), path.end(), nodeId) != path.end();
}

static bool
PathIntersectsSet(const std::vector<uint32_t>& path, const std::set<uint32_t>& nodes)
{
  for (uint32_t nodeId : path)
    {
      if (nodes.count(nodeId) != 0)
        {
          return true;
        }
    }
  return false;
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

static double
KbpsFromPackets(uint64_t packets, uint32_t packetSize, double durationSec)
{
  return KbpsFromBytes(packets * static_cast<uint64_t>(packetSize), durationSec);
}

static double
Ratio(uint64_t numerator, uint64_t denominator)
{
  if (denominator == 0)
    {
      return 0.0;
    }
  return static_cast<double>(numerator) / static_cast<double>(denominator);
}

static void
BuildSparseGround300Topology(NodeContainer& nodes,
                             PointToPointHelper& p2p,
                             NetDeviceContainer& devices,
                             MetricsAdjList& metrics,
                             uint16_t defaultMetric)
{
  // 与 scratch/ospf-ground-300-nodes-area-test.cc 的稀疏思想保持一致：
  // 1) 只连接第 0 行水平环；
  // 2) 所有列建立垂直环。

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
  ipv4.SetBase(Ipv4Address("10.210.0.0"), Ipv4Mask("255.255.255.252"));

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

static std::vector<uint32_t>
BuildBackgroundSources(uint32_t count,
                       uint32_t senderIndex,
                       uint32_t receiverIndex,
                       bool excludeSpecialSources,
                       uint32_t bottleneckNodeId,
                       bool fairBottleneckMode)
{
  std::vector<uint32_t> sources;

  if (fairBottleneckMode)
    {
      // 公平单瓶颈模式：所有背景流与保障业务使用同一个发送节点和同一个第一跳
      // RsvpQosForwarder。这样两种模式下背景流路径、保障流路径、瓶颈位置均一致，
      // 唯一差异是是否建立 RSVP reservation 以及 protected flow 是否带 reserved 标记。
      for (uint32_t i = 0; i < count; ++i)
        {
          sources.push_back(senderIndex);
        }
      return sources;
    }

  std::set<uint32_t> excluded;
  excluded.insert(receiverIndex);

  if (excludeSpecialSources)
    {
      // 自然多源诊断模式下，避免把保障业务同源节点和最后一跳热点邻居放入普通背景流集合。
      // 该模式用于观察 Ground300 自然路径下的局部热点，不作为严格公平 QoS 对比。
      excluded.insert(senderIndex);
      excluded.insert(bottleneckNodeId);
      if (bottleneckNodeId > 0)
        {
          excluded.insert(bottleneckNodeId - 1);
        }
    }

  for (uint32_t nodeId = 0; nodeId < GRID_WIDTH && sources.size() < count; ++nodeId)
    {
      if (excluded.count(nodeId) == 0)
        {
          sources.push_back(nodeId);
        }
    }

  for (uint32_t nodeId = GRID_WIDTH; nodeId < NODE_COUNT && sources.size() < count; ++nodeId)
    {
      if (excluded.count(nodeId) == 0)
        {
          sources.push_back(nodeId);
        }
    }

  return sources;
}

class CountingUdpClient : public Application
{
public:
  static TypeId GetTypeId()
  {
    static TypeId tid = TypeId("ns3::Ground300CountingUdpClient")
                            .SetParent<Application>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<CountingUdpClient>();
    return tid;
  }

  CountingUdpClient() = default;
  ~CountingUdpClient() override = default;

  void Setup(uint32_t flowId, uint32_t packetSize, DataRate dataRate)
  {
    m_flowId = flowId;
    m_packetSize = std::max<uint32_t>(packetSize, 4);
    m_dataRate = dataRate;
  }

  void SetSendJitter(bool enable, double fraction)
  {
    m_enableSendJitter = enable;
    m_sendJitterFraction = std::max(0.0, fraction);
    if (!m_sendJitterRv)
      {
        m_sendJitterRv = CreateObject<UniformRandomVariable>();
      }
  }

  void SetRemote(Ipv4Address address, uint16_t port)
  {
    m_peer = InetSocketAddress(address, port);
    if (m_socket)
      {
        m_socket->Connect(m_peer);
      }
  }

  uint64_t GetTxPackets() const
  {
    return m_txPackets;
  }

  uint64_t GetTxBytes() const
  {
    return m_txBytes;
  }

private:
  void StartApplication() override
  {
    m_running = true;
    if (!m_socket)
      {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
      }
    m_socket->Connect(m_peer);
    SendPacket();
  }

  void StopApplication() override
  {
    m_running = false;
    if (m_sendEvent.IsRunning())
      {
        Simulator::Cancel(m_sendEvent);
      }
    if (m_socket)
      {
        m_socket->Close();
      }
  }

  void SendPacket()
  {
    if (!m_running)
      {
        return;
      }

    std::vector<uint8_t> payload(m_packetSize, 0);
    payload[0] = static_cast<uint8_t>((m_flowId >> 24) & 0xff);
    payload[1] = static_cast<uint8_t>((m_flowId >> 16) & 0xff);
    payload[2] = static_cast<uint8_t>((m_flowId >> 8) & 0xff);
    payload[3] = static_cast<uint8_t>(m_flowId & 0xff);

    Ptr<Packet> packet = Create<Packet>(payload.data(), payload.size());
    const int sent = m_socket->Send(packet);
    if (sent > 0)
      {
        ++m_txPackets;
        m_txBytes += static_cast<uint64_t>(sent);
      }

    ScheduleNext();
  }

  void ScheduleNext()
  {
    if (!m_running || m_dataRate.GetBitRate() == 0)
      {
        return;
      }
    double intervalSeconds =
        static_cast<double>(m_packetSize * 8) / static_cast<double>(m_dataRate.GetBitRate());
    if (m_enableSendJitter && m_sendJitterFraction > 0.0)
      {
        if (!m_sendJitterRv)
          {
            m_sendJitterRv = CreateObject<UniformRandomVariable>();
          }
        const double jitter = m_sendJitterRv->GetValue(-m_sendJitterFraction, m_sendJitterFraction);
        intervalSeconds = std::max(1e-9, intervalSeconds * (1.0 + jitter));
      }
    m_sendEvent = Simulator::Schedule(Seconds(intervalSeconds),
                                      &CountingUdpClient::SendPacket,
                                      this);
  }

  Ptr<Socket> m_socket;
  Address m_peer;
  EventId m_sendEvent;
  bool m_running = false;
  uint32_t m_flowId = 0;
  uint32_t m_packetSize = 1000;
  DataRate m_dataRate = DataRate("1Mbps");
  bool m_enableSendJitter = false;
  double m_sendJitterFraction = 0.0;
  Ptr<UniformRandomVariable> m_sendJitterRv;
  uint64_t m_txPackets = 0;
  uint64_t m_txBytes = 0;
};

class RoundRobinCountingUdpClient : public Application
{
public:
  static TypeId GetTypeId()
  {
    static TypeId tid = TypeId("ns3::Ground300RoundRobinCountingUdpClient")
                            .SetParent<Application>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<RoundRobinCountingUdpClient>();
    return tid;
  }

  RoundRobinCountingUdpClient() = default;
  ~RoundRobinCountingUdpClient() override = default;

  void Setup(uint32_t firstFlowId, uint32_t flowCount, uint32_t packetSize, DataRate aggregateDataRate)
  {
    m_firstFlowId = firstFlowId;
    m_flowCount = std::max<uint32_t>(flowCount, 1);
    m_packetSize = std::max<uint32_t>(packetSize, 4);
    m_dataRate = aggregateDataRate;
  }

  void SetSendJitter(bool enable, double fraction)
  {
    m_enableSendJitter = enable;
    m_sendJitterFraction = std::max(0.0, fraction);
    if (!m_sendJitterRv)
      {
        m_sendJitterRv = CreateObject<UniformRandomVariable>();
      }
  }

  void SetRemote(Ipv4Address address, uint16_t port)
  {
    m_peer = InetSocketAddress(address, port);
    if (m_socket)
      {
        m_socket->Connect(m_peer);
      }
  }

  uint64_t GetTxPackets(uint32_t flowId) const
  {
    auto it = m_txPacketsByFlow.find(flowId);
    return it == m_txPacketsByFlow.end() ? 0 : it->second;
  }

  uint64_t GetTxBytes(uint32_t flowId) const
  {
    auto it = m_txBytesByFlow.find(flowId);
    return it == m_txBytesByFlow.end() ? 0 : it->second;
  }

  uint64_t GetTotalTxPackets() const
  {
    return m_totalTxPackets;
  }

  uint64_t GetTotalTxBytes() const
  {
    return m_totalTxBytes;
  }

private:
  void StartApplication() override
  {
    m_running = true;
    if (!m_socket)
      {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
      }
    m_socket->Connect(m_peer);
    SendPacket();
  }

  void StopApplication() override
  {
    m_running = false;
    if (m_sendEvent.IsRunning())
      {
        Simulator::Cancel(m_sendEvent);
      }
    if (m_socket)
      {
        m_socket->Close();
      }
  }

  void SendPacket()
  {
    if (!m_running)
      {
        return;
      }

    const uint32_t flowId = m_firstFlowId + (m_nextFlowOffset % m_flowCount);
    ++m_nextFlowOffset;

    std::vector<uint8_t> payload(m_packetSize, 0);
    payload[0] = static_cast<uint8_t>((flowId >> 24) & 0xff);
    payload[1] = static_cast<uint8_t>((flowId >> 16) & 0xff);
    payload[2] = static_cast<uint8_t>((flowId >> 8) & 0xff);
    payload[3] = static_cast<uint8_t>(flowId & 0xff);

    Ptr<Packet> packet = Create<Packet>(payload.data(), payload.size());
    const int sent = m_socket->Send(packet);
    if (sent > 0)
      {
        ++m_totalTxPackets;
        m_totalTxBytes += static_cast<uint64_t>(sent);
        ++m_txPacketsByFlow[flowId];
        m_txBytesByFlow[flowId] += static_cast<uint64_t>(sent);
      }

    ScheduleNext();
  }

  void ScheduleNext()
  {
    if (!m_running || m_dataRate.GetBitRate() == 0)
      {
        return;
      }
    double intervalSeconds =
        static_cast<double>(m_packetSize * 8) / static_cast<double>(m_dataRate.GetBitRate());
    if (m_enableSendJitter && m_sendJitterFraction > 0.0)
      {
        if (!m_sendJitterRv)
          {
            m_sendJitterRv = CreateObject<UniformRandomVariable>();
          }
        const double jitter = m_sendJitterRv->GetValue(-m_sendJitterFraction, m_sendJitterFraction);
        intervalSeconds = std::max(1e-9, intervalSeconds * (1.0 + jitter));
      }
    m_sendEvent = Simulator::Schedule(Seconds(intervalSeconds),
                                      &RoundRobinCountingUdpClient::SendPacket,
                                      this);
  }

  Ptr<Socket> m_socket;
  Address m_peer;
  EventId m_sendEvent;
  bool m_running = false;
  uint32_t m_firstFlowId = 1;
  uint32_t m_flowCount = 1;
  uint32_t m_nextFlowOffset = 0;
  uint32_t m_packetSize = 1000;
  DataRate m_dataRate = DataRate("1Mbps");
  bool m_enableSendJitter = false;
  double m_sendJitterFraction = 0.0;
  Ptr<UniformRandomVariable> m_sendJitterRv;
  uint64_t m_totalTxPackets = 0;
  uint64_t m_totalTxBytes = 0;
  std::map<uint32_t, uint64_t> m_txPacketsByFlow;
  std::map<uint32_t, uint64_t> m_txBytesByFlow;
};

class CountingUdpReceiver : public Application
{
public:
  static TypeId GetTypeId()
  {
    static TypeId tid = TypeId("ns3::Ground300CountingUdpReceiver")
                            .SetParent<Application>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<CountingUdpReceiver>();
    return tid;
  }

  CountingUdpReceiver() = default;
  ~CountingUdpReceiver() override = default;

  void Setup(uint16_t port,
             uint32_t expectedSessionId = 0,
             bool enableTaggedProtectedCounting = false,
             bool requireReserved = false)
  {
    m_port = port;
    m_expectedSessionId = expectedSessionId;
    m_enableTaggedProtectedCounting = enableTaggedProtectedCounting;
    m_requireReserved = requireReserved;
  }

  FlowStats GetFlowStats(uint32_t flowId) const
  {
    auto it = m_stats.find(flowId);
    if (it == m_stats.end())
      {
        return FlowStats{};
      }
    return it->second;
  }

  FlowStats GetAggregateStats(uint32_t firstFlowId, uint32_t lastFlowId) const
  {
    FlowStats result;
    for (uint32_t flowId = firstFlowId; flowId <= lastFlowId; ++flowId)
      {
        auto it = m_stats.find(flowId);
        if (it != m_stats.end())
          {
            result.packets += it->second.packets;
            result.bytes += it->second.bytes;
          }
      }
    return result;
  }

  uint64_t GetTaggedProtectedPackets() const
  {
    return m_taggedProtectedPackets;
  }

  uint64_t GetTaggedProtectedBytes() const
  {
    return m_taggedProtectedBytes;
  }

  uint64_t GetUnexpectedTaggedPackets() const
  {
    return m_unexpectedTaggedPackets;
  }

  uint64_t GetUnexpectedTaggedBytes() const
  {
    return m_unexpectedTaggedBytes;
  }

private:
  void StartApplication() override
  {
    if (!m_socket)
      {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
        InetSocketAddress local = InetSocketAddress(Ipv4Address::GetAny(), m_port);
        if (m_socket->Bind(local) != 0)
          {
            NS_ABORT_MSG("CountingUdpReceiver 无法绑定 UDP 端口 " << m_port);
          }
      }
    m_socket->SetRecvCallback(MakeCallback(&CountingUdpReceiver::HandleRead, this));
  }

  void StopApplication() override
  {
    if (m_socket)
      {
        m_socket->Close();
        m_socket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket>>());
      }
  }

  void HandleRead(Ptr<Socket> socket)
  {
    Address from;
    Ptr<Packet> packet;
    while ((packet = socket->RecvFrom(from)))
      {
        if (m_enableTaggedProtectedCounting)
          {
            RsvpFlowTag tag;
            if (packet->PeekPacketTag(tag))
              {
                const bool matched = tag.GetSessionId() == m_expectedSessionId &&
                                     tag.IsReserved() == m_requireReserved;
                if (matched)
                  {
                    ++m_taggedProtectedPackets;
                    m_taggedProtectedBytes += packet->GetSize();
                  }
                else
                  {
                    ++m_unexpectedTaggedPackets;
                    m_unexpectedTaggedBytes += packet->GetSize();
                  }
                continue;
              }
          }

        uint32_t flowId = 0;
        if (packet->GetSize() >= 4)
          {
            uint8_t header[4] = {0, 0, 0, 0};
            packet->CopyData(header, 4);
            flowId = (static_cast<uint32_t>(header[0]) << 24) |
                     (static_cast<uint32_t>(header[1]) << 16) |
                     (static_cast<uint32_t>(header[2]) << 8) |
                     static_cast<uint32_t>(header[3]);
          }

        FlowStats& stats = m_stats[flowId];
        ++stats.packets;
        stats.bytes += packet->GetSize();
      }
  }

  Ptr<Socket> m_socket;
  uint16_t m_port = 0;
  uint32_t m_expectedSessionId = 0;
  bool m_enableTaggedProtectedCounting = false;
  bool m_requireReserved = false;
  uint64_t m_taggedProtectedPackets = 0;
  uint64_t m_taggedProtectedBytes = 0;
  uint64_t m_unexpectedTaggedPackets = 0;
  uint64_t m_unexpectedTaggedBytes = 0;
  std::map<uint32_t, FlowStats> m_stats;
};

} // namespace

int
main(int argc, char* argv[])
{
  bool enableRsvpSlice = true;
  uint32_t senderIndex = 0;
  uint32_t receiverIndex = 299;
  uint32_t sessionId = 1;

  uint32_t backgroundFlowCount = 20;
  uint32_t backgroundRateKbps = 1000;
  uint32_t protectedOfferedKbps = 400;
  uint32_t reservedBandwidthKbps = 300;
  uint32_t routerCapacityKbps = 100000;
  uint32_t forwarderRateKbps = 1000;
  uint32_t packetSize = 1000;

  uint16_t forwarderListenPort = 10000;
  uint16_t protectedSinkPort = 11001;
  uint16_t backgroundSinkPort = 12001;

  double ospfStart = 1.0;
  double rsvpStart = 22.0;
  double routeCheckTime = 25.0;
  double firstPathTime = 27.0;
  double secondPathTime = 29.0;
  double reservationCheckTime = 34.0;
  double dataStart = 36.0;
  double dataStop = 46.0;
  double dataSnapshotTime = 48.0;
  double tearTime = 52.0;
  double teardownCheckTime = 58.0;
  double stopTime = 62.0;

  bool useColumnAreas = true;
  bool enablePcap = false;
  bool verbose = true;
  bool excludeSpecialBackgroundSources = true;
  bool dumpPerFlowPaths = true;
  bool fairBottleneckMode = true;
  bool roundRobinBackgroundInFairMode = true;
  bool enableSendJitter = true;
  double sendJitterFraction = 0.20;

  CommandLine cmd(__FILE__);
  cmd.AddValue("enableRsvpSlice", "true=建立 RSVP QoS 切片；false=无 RSVP 基线(no-RSVP baseline)", enableRsvpSlice);
  cmd.AddValue("senderIndex", "保障业务发送节点编号", senderIndex);
  cmd.AddValue("receiverIndex", "保障/背景业务接收节点编号", receiverIndex);
  cmd.AddValue("sessionId", "RSVP 会话 ID(sessionId)", sessionId);
  cmd.AddValue("backgroundFlowCount", "普通 UDP 背景流数量", backgroundFlowCount);
  cmd.AddValue("backgroundRateKbps", "每条背景 UDP 流速率 Kbps(backgroundRateKbps)", backgroundRateKbps);
  cmd.AddValue("protectedOfferedKbps", "保障业务提供负载 Kbps(protectedOfferedKbps)", protectedOfferedKbps);
  cmd.AddValue("reservedBandwidthKbps", "RSVP 预留带宽 Kbps(reservedBandwidthKbps)", reservedBandwidthKbps);
  cmd.AddValue("routerCapacityKbps", "RSVP 路由器简化容量 Kbps(routerCapacityKbps)", routerCapacityKbps);
  cmd.AddValue("forwarderRateKbps", "RsvpQosForwarder 输出速率 Kbps(forwarderRateKbps)", forwarderRateKbps);
  cmd.AddValue("packetSize", "UDP 负载大小 byte(packetSize)", packetSize);
  cmd.AddValue("forwarderListenPort", "RsvpQosForwarder 监听端口(forwarderListenPort)", forwarderListenPort);
  cmd.AddValue("protectedSinkPort", "保障业务接收端口(protectedSinkPort)", protectedSinkPort);
  cmd.AddValue("backgroundSinkPort", "普通背景业务接收端口(backgroundSinkPort)", backgroundSinkPort);
  cmd.AddValue("ospfStart", "OSPF 应用启动时间(ospfStart)", ospfStart);
  cmd.AddValue("rsvpStart", "RSVP 应用/转发器启动时间(rsvpStart)", rsvpStart);
  cmd.AddValue("routeCheckTime", "OSPF 路由提供器检查时间(routeCheckTime)", routeCheckTime);
  cmd.AddValue("firstPathTime", "第一次 RSVP Path 时间(firstPathTime)", firstPathTime);
  cmd.AddValue("secondPathTime", "第二次 RSVP Path 重试时间(secondPathTime)", secondPathTime);
  cmd.AddValue("reservationCheckTime", "RSVP 预留检查时间(reservationCheckTime)", reservationCheckTime);
  cmd.AddValue("dataStart", "业务流开始时间(dataStart)", dataStart);
  cmd.AddValue("dataStop", "业务流停止时间(dataStop)", dataStop);
  cmd.AddValue("dataSnapshotTime", "业务统计快照时间(dataSnapshotTime)", dataSnapshotTime);
  cmd.AddValue("tearTime", "RSVP PathTear 时间(tearTime)", tearTime);
  cmd.AddValue("teardownCheckTime", "拆除清理检查时间(teardownCheckTime)", teardownCheckTime);
  cmd.AddValue("stopTime", "仿真停止时间(stopTime)", stopTime);
  cmd.AddValue("useColumnAreas", "true=按列划分 OSPF area；false=单一区域", useColumnAreas);
  cmd.AddValue("enablePcap", "是否输出抓包文件 pcap", enablePcap);
  cmd.AddValue("verbose", "是否打印详细日志(verbose)", verbose);
  cmd.AddValue("excludeSpecialBackgroundSources",
               "true=背景流排除 sender、最后一跳热点节点及其前驱，避免同源/热点样本污染平均值",
               excludeSpecialBackgroundSources);
  cmd.AddValue("dumpPerFlowPaths", "是否输出每条背景流的 OSPF 路径诊断", dumpPerFlowPaths);
  cmd.AddValue("fairBottleneckMode",
               "true=受控单瓶颈公平对比；false=自然多源背景流路径诊断",
               fairBottleneckMode);
  cmd.AddValue("roundRobinBackgroundInFairMode",
               "true=公平单瓶颈模式下用一个 round-robin 发送器生成多条逻辑背景流，降低多 socket 调度偏置",
               roundRobinBackgroundInFairMode);
  cmd.AddValue("enableSendJitter",
               "true=发送端对每次发包间隔加入轻微随机抖动，用于打散周期性 UDP 源与固定速率 forwarder 的相位锁定",
               enableSendJitter);
  cmd.AddValue("sendJitterFraction",
               "发送端发包间隔抖动比例，例如 0.05 表示理论间隔的 +/-5%",
               sendJitterFraction);
  cmd.Parse(argc, argv);

  if (senderIndex >= NODE_COUNT || receiverIndex >= NODE_COUNT || senderIndex == receiverIndex)
    {
      std::cerr << "无效的发送端/接收端编号(senderIndex/receiverIndex)" << std::endl;
      return 1;
    }
  if (backgroundFlowCount == 0)
    {
      std::cerr << "普通背景流数量(backgroundFlowCount)必须大于 0" << std::endl;
      return 1;
    }
  if (!(ospfStart < rsvpStart && rsvpStart < routeCheckTime && routeCheckTime < firstPathTime &&
        firstPathTime < reservationCheckTime && reservationCheckTime < dataStart &&
        dataStart < dataStop && dataStop < dataSnapshotTime && dataSnapshotTime < tearTime &&
        tearTime < teardownCheckTime && teardownCheckTime < stopTime))
    {
      std::cerr << "时间线无效，请保持 OSPF、RSVP、路由检查、数据传输、拆除和检查的先后顺序。" << std::endl;
      return 1;
    }

  const double dataDuration = dataStop - dataStart;

  std::cout << "=== Ground300 OSPF 单路径 RSVP QoS 切片对比实验 ===" << std::endl;
  std::cout << "模式(mode): " << (enableRsvpSlice ? "RSVP 切片开启" : "无 RSVP 基线(no-RSVP baseline)")
            << std::endl;
  std::cout << "拓扑: 15 x 20 = 300，第一行水平环 + 所有列垂直环" << std::endl;
  std::cout << "发送端节点(senderIndex): " << senderIndex << " 接收端节点(receiverIndex): " << receiverIndex << std::endl;
  std::cout << "背景流数量(backgroundFlowCount): " << backgroundFlowCount << " 每条背景速率(backgroundRateKbps): "
            << backgroundRateKbps << " Kbps" << std::endl;
  std::cout << "公平单瓶颈模式(fairBottleneckMode): "
            << (fairBottleneckMode ? "true" : "false") << std::endl;
  std::cout << "公平模式背景流发送方式(roundRobinBackgroundInFairMode): "
            << (roundRobinBackgroundInFairMode ? "round-robin 20逻辑流" : "20个独立发送应用")
            << std::endl;
  std::cout << "发送端轻微抖动(enableSendJitter): " << (enableSendJitter ? "true" : "false")
            << " 抖动比例(sendJitterFraction): " << sendJitterFraction << std::endl;
  std::cout << "保障业务提供负载(protectedOfferedKbps): " << protectedOfferedKbps << " Kbps RSVP预留带宽(reservedBandwidthKbps): "
            << reservedBandwidthKbps << " Kbps 转发器输出速率(forwarderRateKbps): " << forwarderRateKbps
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
      p2p.EnablePcapAll("rsvp-ospf-ground300-slice-vs-noslice");
    }

  Ipv4Address receiverAddress = GetFirstNonLoopbackAddress(nodes.Get(receiverIndex));
  if (receiverAddress == Ipv4Address::GetAny())
    {
      std::cerr << "无法获取接收端 IPv4 地址" << std::endl;
      return 1;
    }
  std::cout << "接收端 IPv4 地址: " << receiverAddress << std::endl;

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
          std::cerr << "节点 " << i << " 缺少 OspfApp" << std::endl;
          return 1;
        }
      app->SetArea(useColumnAreas ? (i % GRID_WIDTH + 1) : 1);
    }

  ospfHelper.ConfigureInterfaceAreasFromPartitions(nodes);
  ospfApps.Start(Seconds(ospfStart));
  ospfApps.Stop(Seconds(stopTime));

  // ---------- RSVP app + OSPF route provider ----------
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
          // no-RSVP baseline 必须完全关闭 RSVP Path refresh。
          // 否则 sender 角色可能在应用启动后自动刷新/发送 Path，
          // 导致 enableRsvpSlice=false 时仍然意外建立 reservation。
          if (!enableRsvpSlice)
            {
              app->SetPathRefreshEnabled(false);
            }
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

  if (enableRsvpSlice)
    {
      rsvpContainer.Start(Seconds(rsvpStart));
      rsvpContainer.Stop(Seconds(stopTime));
    }
  else
    {
      // no-RSVP baseline 是纯数据面对照：保留 RsvpApp 对象用于一致的
      // provider / 状态查询接口，但不启动 RSVP control-plane application，
      // 避免 sender/refresh 机制意外建立 Path/Resv 状态。
      std::cout << "无 RSVP 基线(no-RSVP baseline): RSVP app 容器不启动，"
                << "仅运行同瓶颈数据面" << std::endl;
    }

  // ---------- receiver applications ----------
  Ptr<RsvpTaggedUdpServer> protectedMainServer = CreateObject<RsvpTaggedUdpServer>();
  protectedMainServer->SetAttribute("ListenPort", UintegerValue(protectedSinkPort));
  protectedMainServer->SetAttribute("ExpectedSessionId", UintegerValue(sessionId));
  protectedMainServer->SetAttribute("RequireReserved", BooleanValue(enableRsvpSlice));
  nodes.Get(receiverIndex)->AddApplication(protectedMainServer);
  protectedMainServer->SetStartTime(Seconds(0.0));
  protectedMainServer->SetStopTime(Seconds(stopTime));

  Ptr<RsvpTaggedUdpServer> protectedIngressServer = CreateObject<RsvpTaggedUdpServer>();
  protectedIngressServer->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
  protectedIngressServer->SetAttribute("ExpectedSessionId", UintegerValue(sessionId));
  protectedIngressServer->SetAttribute("RequireReserved", BooleanValue(enableRsvpSlice));
  nodes.Get(receiverIndex)->AddApplication(protectedIngressServer);
  protectedIngressServer->SetStartTime(Seconds(0.0));
  protectedIngressServer->SetStopTime(Seconds(stopTime));

  Ptr<CountingUdpReceiver> backgroundReceiver = CreateObject<CountingUdpReceiver>();
  // backgroundSinkPort 同时承接普通背景流，以及 no-RSVP baseline 中经过同一 forwarder 瓶颈后
  // 被当作 best-effort 转发的 non-reserved tagged protected-like flow。
  backgroundReceiver->Setup(backgroundSinkPort, sessionId, true, enableRsvpSlice);
  nodes.Get(receiverIndex)->AddApplication(backgroundReceiver);
  backgroundReceiver->SetStartTime(Seconds(0.0));
  backgroundReceiver->SetStopTime(Seconds(stopTime));

  // ---------- RsvpQosForwarder ----------
  std::vector<Ptr<RsvpQosForwarder>> forwarders(nodes.GetN());
  ApplicationContainer forwarderApps;

  for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
      // receiver 不安装 forwarder；sender 仍可安装 forwarder，
      // 因为在 Ground300 环形拓扑中，sender 节点可能是其他背景流的中转节点。
      if (i == receiverIndex)
        {
          continue;
        }

      Ptr<RsvpQosForwarder> forwarder = CreateObject<RsvpQosForwarder>();
      forwarder->SetAttribute("ListenPort", UintegerValue(forwarderListenPort));
      forwarder->SetAttribute(
          "RemoteAddress",
          AddressValue(InetSocketAddress(receiverAddress, protectedSinkPort)));
      forwarder->SetAttribute("BestEffortRemotePort", UintegerValue(backgroundSinkPort));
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

  // ---------- protected traffic ----------
  Ptr<RsvpTaggedUdpClient> protectedClient = CreateObject<RsvpTaggedUdpClient>();
  protectedClient->SetAttribute("PacketSize", UintegerValue(packetSize));
  protectedClient->SetAttribute("DataRate",
                                DataRateValue(DataRate(std::to_string(protectedOfferedKbps) + "Kbps")));
  protectedClient->SetAttribute("SessionId", UintegerValue(sessionId));
  protectedClient->SetAttribute("IsReserved", BooleanValue(enableRsvpSlice));
  protectedClient->SetAttribute("EnableSendJitter", BooleanValue(enableSendJitter));
  protectedClient->SetAttribute("SendJitterFraction", DoubleValue(sendJitterFraction));
  protectedClient->SetRemote(InetSocketAddress(receiverAddress, protectedSinkPort), protectedSinkPort);
  nodes.Get(senderIndex)->AddApplication(protectedClient);
  protectedClient->SetStartTime(Seconds(dataStart));
  protectedClient->SetStopTime(Seconds(dataStop));

  // ---------- background ordinary UDP traffic ----------
  std::vector<BackgroundFlowInfo> backgroundFlows;
  Ptr<RoundRobinCountingUdpClient> roundRobinBackgroundClient;
  const bool useRoundRobinBackground = fairBottleneckMode && roundRobinBackgroundInFairMode;
  const std::vector<uint32_t> backgroundSources =
      BuildBackgroundSources(backgroundFlowCount,
                             senderIndex,
                             receiverIndex,
                             excludeSpecialBackgroundSources,
                             19,
                             fairBottleneckMode);

  for (uint32_t i = 0; i < backgroundSources.size(); ++i)
    {
      BackgroundFlowInfo info;
      info.flowId = i + 1;
      info.sourceNodeId = backgroundSources[i];
      if (!useRoundRobinBackground)
        {
          info.client = CreateObject<CountingUdpClient>();
          info.client->Setup(info.flowId,
                             packetSize,
                             DataRate(std::to_string(backgroundRateKbps) + "Kbps"));
          info.client->SetSendJitter(enableSendJitter, sendJitterFraction);
          info.client->SetRemote(receiverAddress, backgroundSinkPort);
          nodes.Get(info.sourceNodeId)->AddApplication(info.client);
          info.client->SetStartTime(Seconds(dataStart));
          info.client->SetStopTime(Seconds(dataStop));
        }
      backgroundFlows.push_back(info);
    }

  if (useRoundRobinBackground)
    {
      roundRobinBackgroundClient = CreateObject<RoundRobinCountingUdpClient>();
      const uint32_t aggregateBackgroundKbps = backgroundRateKbps * backgroundFlowCount;
      roundRobinBackgroundClient->Setup(1,
                                        backgroundFlows.size(),
                                        packetSize,
                                        DataRate(std::to_string(aggregateBackgroundKbps) + "Kbps"));
      roundRobinBackgroundClient->SetSendJitter(enableSendJitter, sendJitterFraction);
      roundRobinBackgroundClient->SetRemote(receiverAddress, backgroundSinkPort);
      nodes.Get(senderIndex)->AddApplication(roundRobinBackgroundClient);
      roundRobinBackgroundClient->SetStartTime(Seconds(dataStart));
      roundRobinBackgroundClient->SetStopTime(Seconds(dataStop));
    }

  // ---------- runtime state ----------
  bool senderRouteFound = false;
  bool pathTraceFound = false;
  bool protectedRemoteSetToFirstHop = false;
  uint32_t backgroundRoutesFound = 0;
  bool reservationEstablished = false;
  bool protectedStateInstalled = false;
  bool receiverRegistryInstalled = false;
  bool teardownClean = !enableRsvpSlice;
  bool noInterfaceReservationResidual = true;

  std::set<uint32_t> pathRouters;
  std::map<uint32_t, uint32_t> pathRouterInterfaceIndex;
  bool protectedUsesForwarder = false;
  bool protectedFirstHopIsReceiver = false;
  uint32_t protectedFirstHopNodeId = UINT32_MAX;
  Ipv4Address protectedFirstHopAddress = Ipv4Address::GetAny();
  bool backgroundUsesSameBottleneck = false;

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

    auto NextHopNodeId = [&](Ipv4Address nextHop) {
      return LookupNodeIdForAddress(nextHop, addrToNode);
    };
    
    if (senderRoute.found && IsValidNextHop(senderRoute.nextHop))
      {
        protectedFirstHopAddress = senderRoute.nextHop;
        protectedFirstHopNodeId = NextHopNodeId(senderRoute.nextHop);
        protectedFirstHopIsReceiver = (protectedFirstHopNodeId == receiverIndex);
        protectedUsesForwarder = !protectedFirstHopIsReceiver;

        // 公平对比要求：RSVP 与 no-RSVP 的保障业务都发往同一个 OSPF 下一跳。
        // 区别只在于 enableRsvpSlice=true 时有 reservation 且 IsReserved=true；
        // enableRsvpSlice=false 时没有 reservation 且 IsReserved=false，进入同一 forwarder 后按 best-effort 处理。
        const uint16_t protectedFirstHopPort =
            protectedFirstHopIsReceiver ? protectedSinkPort : forwarderListenPort;
        protectedClient->SetRemote(InetSocketAddress(senderRoute.nextHop, protectedFirstHopPort),
                                   protectedFirstHopPort);
        protectedRemoteSetToFirstHop = true;
      }

    backgroundRoutesFound = 0;
    backgroundUsesSameBottleneck = fairBottleneckMode && protectedUsesForwarder &&
                                   protectedFirstHopNodeId != UINT32_MAX;
    for (auto& flow : backgroundFlows)
      {
        auto route = providers[flow.sourceNodeId]->Lookup(receiverAddress);
        flow.routeFound = route.found && IsValidNextHop(route.nextHop);
        if (flow.routeFound)
          {
            PathTraceResult flowTrace = TraceOspfPath(providers,
                                                       flow.sourceNodeId,
                                                       receiverIndex,
                                                       receiverAddress,
                                                       addrToNode,
                                                       512);
            flow.pathNodes = flowTrace.pathNodes;

            if (fairBottleneckMode && protectedUsesForwarder)
              {
                // 公平单瓶颈模式：无论背景流自身 OSPF route 如何，都强制送入与保障流
                // 完全相同的第一跳 RsvpQosForwarder。这样所有业务在同一个
                // forwarderListenPort / OutputRate 上竞争。
                flow.nextHopAddress = protectedFirstHopAddress;
                flow.nextHopNodeId = protectedFirstHopNodeId;
                flow.firstHopIsReceiver = false;
                flow.usesForwarder = true;
                if (flow.client)
                  {
                    flow.client->SetRemote(protectedFirstHopAddress, forwarderListenPort);
                  }
              }
            else
              {
                flow.nextHopAddress = route.nextHop;
                flow.nextHopNodeId = NextHopNodeId(route.nextHop);
                flow.firstHopIsReceiver = (flow.nextHopNodeId == receiverIndex);
                flow.usesForwarder = !flow.firstHopIsReceiver;
                if (flow.client)
                  {
                    flow.client->SetRemote(route.nextHop,
                                           flow.firstHopIsReceiver ? backgroundSinkPort : forwarderListenPort);
                  }
              }

            flow.goesThroughBottleneck = (flow.nextHopNodeId == protectedFirstHopNodeId) ||
                                         PathContainsNode(flow.pathNodes, protectedFirstHopNodeId);
            flow.sharesProtectedRouter = PathIntersectsSet(flow.pathNodes, pathRouters) ||
                                         (flow.nextHopNodeId == protectedFirstHopNodeId);
            backgroundUsesSameBottleneck = backgroundUsesSameBottleneck && flow.usesForwarder &&
                                           flow.nextHopNodeId == protectedFirstHopNodeId;
            ++backgroundRoutesFound;
          }
        else
          {
            backgroundUsesSameBottleneck = false;
          }
      }

    if (useRoundRobinBackground && roundRobinBackgroundClient && fairBottleneckMode &&
        protectedUsesForwarder && protectedFirstHopAddress != Ipv4Address::GetAny())
      {
        roundRobinBackgroundClient->SetRemote(protectedFirstHopAddress, forwarderListenPort);
      }

    std::cout << "=== OSPF 路由检查 ===" << std::endl;
    std::cout << "保障业务发送端路由找到(senderRouteFound)= " << (senderRouteFound ? "true" : "false");
    if (senderRouteFound)
      {
        std::cout << " 下一跳(nextHop)=" << senderRoute.nextHop
                  << " 下一跳节点(nextHopNode)=";
        if (protectedFirstHopNodeId == UINT32_MAX)
          {
            std::cout << "unknown";
          }
        else
          {
            std::cout << protectedFirstHopNodeId;
          }
        std::cout << " 接口索引(ifIndex)=" << senderRoute.interfaceIndex
                  << " 是否进入转发器(protectedUsesForwarder)="
                  << (protectedUsesForwarder ? "true" : "false");
      }
    std::cout << std::endl;
    std::cout << "保障路径追踪找到(pathTraceFound)= " << (pathTraceFound ? "true" : "false")
              << " 路径(path)= " << PathToString(trace.pathNodes)
              << " 路径路由器数(pathRouters)= " << pathRouters.size() << std::endl;
    std::cout << "背景流路由找到数(backgroundRoutesFound)= " << backgroundRoutesFound << "/"
              << backgroundFlows.size() << std::endl;
    std::cout << "=== 公平对比条件检查 ===" << std::endl;
    std::cout << "公平单瓶颈模式(fairBottleneckMode)= "
              << (fairBottleneckMode ? "true" : "false") << std::endl;
    std::cout << "保障业务第一跳节点(protectedFirstHopNode)= ";
    if (protectedFirstHopNodeId == UINT32_MAX)
      {
        std::cout << "unknown";
      }
    else
      {
        std::cout << protectedFirstHopNodeId;
      }
    std::cout << " 保障业务远端端口(protectedRemotePort)= "
              << (protectedUsesForwarder ? forwarderListenPort : protectedSinkPort)
              << " 背景流使用同一瓶颈(backgroundUsesSameBottleneck)= "
              << (backgroundUsesSameBottleneck ? "true" : "false") << std::endl;
    std::cout << "唯一差异说明(onlyDifferenceIsReservation): "
              << (fairBottleneckMode ?
                      "两种模式路径/瓶颈/速率相同，仅 reservation 与 IsReserved 标记不同" :
                      "自然多源诊断模式，路径可能不同，不作为严格公平 QoS 对比")
              << std::endl;

    if (dumpPerFlowPaths)
      {
        std::cout << "=== 背景业务路径诊断 ===" << std::endl;
        for (const auto& flow : backgroundFlows)
          {
            std::cout << "流ID(flowId)=" << flow.flowId
                      << " 源节点(sourceNode)=" << flow.sourceNodeId
                      << " routeFound=" << (flow.routeFound ? "true" : "false")
                      << " nextHop=" << flow.nextHopAddress
                      << " nextHopNode=";
            if (flow.nextHopNodeId == UINT32_MAX)
              {
                std::cout << "unknown";
              }
            else
              {
                std::cout << flow.nextHopNodeId;
              }
            std::cout << " usesForwarder=" << (flow.usesForwarder ? "true" : "false")
                      << " goesThroughBottleneck=" << (flow.goesThroughBottleneck ? "true" : "false")
                      << " sharesProtectedRouter=" << (flow.sharesProtectedRouter ? "true" : "false")
                      << " path=" << PathToString(flow.pathNodes) << std::endl;
          }
      }
  });

  if (!enableRsvpSlice)
    {
      Simulator::Schedule(Seconds(rsvpStart + 0.01), [&]() {
        rsvpApps[senderIndex]->SetPathRefreshEnabled(false);
        if (verbose)
          {
            std::cout << Simulator::Now().GetSeconds()
                      << "s 无 RSVP 基线：已显式关闭 sender Path refresh，不发送 RSVP Path"
                      << std::endl;
          }
      });
    }

  if (enableRsvpSlice)
    {
      Simulator::Schedule(Seconds(firstPathTime), [&, sessionId]() {
        if (verbose)
          {
            std::cout << Simulator::Now().GetSeconds() << "s 发送方发送 RSVP Path，会话(session)="
                      << sessionId << std::endl;
          }
        rsvpApps[senderIndex]->SendPath(sessionId);
      });

      Simulator::Schedule(Seconds(secondPathTime), [&, sessionId]() {
        if (verbose)
          {
            std::cout << Simulator::Now().GetSeconds()
                      << "s 发送方发送 RSVP Path 重试，会话(session)=" << sessionId << std::endl;
          }
        rsvpApps[senderIndex]->SendPath(sessionId);
      });
    }

  Simulator::Schedule(Seconds(reservationCheckTime), [&]() {
    reservationEstablished = rsvpApps[senderIndex]->HasEstablishedReservation(sessionId);
    std::cout << "=== RSVP 预留检查 ===" << std::endl;
    std::cout << "RSVP切片开关(enableRsvpSlice)=" << (enableRsvpSlice ? "true" : "false")
              << " 发送端已建立预留(sender HasEstablishedReservation)(" << sessionId << ")="
              << (reservationEstablished ? "true" : "false") << std::endl;
  });

  Simulator::Schedule(Seconds(dataStart - 0.05), [&]() {
    (void) protectedMainServer;

    std::cout << "=== 业务流开始 ===" << std::endl;
    std::cout << "保障业务模式(protectedFlowMode)="
              << (enableRsvpSlice ?
                      "RSVP预留标记业务流(RsvpTaggedUdpClient IsReserved=true)" :
                      "无RSVP非预留标记业务流(RsvpTaggedUdpClient IsReserved=false)")
              << std::endl;
  });

  Simulator::Schedule(Seconds(dataSnapshotTime), [&]() {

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
    protectedStateInstalled = enableRsvpSlice && !pathRouters.empty() &&
                              protectedCount == pathRouters.size();
    receiverRegistryInstalled = enableRsvpSlice && !pathRouters.empty() &&
                                registryCount == pathRouters.size();

    std::cout << "=== 中间统计快照 ===" << std::endl;
    std::cout << "路径路由器=" << pathRouters.size()
              << " 保护会话数(protectedSession)= " << protectedCount << "/" << pathRouters.size()
              << " 接收端注册数(receiverRegistry)= " << registryCount << "/" << pathRouters.size()
              << std::endl;
  });

  if (enableRsvpSlice)
    {
      Simulator::Schedule(Seconds(tearTime - 0.1), [&]() {
        rsvpApps[senderIndex]->SetPathRefreshEnabled(false);
      });

      Simulator::Schedule(Seconds(tearTime), [&, sessionId]() {
        if (verbose)
          {
            std::cout << Simulator::Now().GetSeconds()
                      << "s 发送方发送 RSVP PathTear，会话(session)=" << sessionId << std::endl;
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
        std::cout << "发送方基础预留已清除(baseReservationCleared)= "
                  << (!rsvpApps[senderIndex]->HasEstablishedReservation(sessionId) ? "true" : "false")
                  << std::endl;
        std::cout << "转发器/接口残余状态(forwarderInterfaceResidual)= " << (residual ? "true" : "false")
                  << std::endl;
      });
    }

  for (uint32_t t = 0; t <= static_cast<uint32_t>(stopTime); t += 10)
    {
      Simulator::Schedule(Seconds(t), []() {
        std::cout << "时间 " << Simulator::Now().GetSeconds() << "s" << std::endl;
      });
    }

  Simulator::Stop(Seconds(stopTime));
  Simulator::Run();

  // ---------- final statistics ----------
  const uint64_t protectedTxPackets = protectedClient ? protectedClient->GetReplicaTxPackets() : 0;
  const uint64_t protectedRxPackets =
      protectedMainServer->GetRxPackets() + protectedIngressServer->GetRxPackets() +
      backgroundReceiver->GetTaggedProtectedPackets();
  const uint64_t protectedRxBytes =
      protectedMainServer->GetRxBytes() + protectedIngressServer->GetRxBytes() +
      backgroundReceiver->GetTaggedProtectedBytes();
  const uint64_t protectedUnexpectedPackets =
      protectedMainServer->GetUnexpectedPackets() + protectedIngressServer->GetUnexpectedPackets() +
      backgroundReceiver->GetUnexpectedTaggedPackets();
  const uint64_t protectedUnexpectedBytes =
      protectedMainServer->GetUnexpectedBytes() + protectedIngressServer->GetUnexpectedBytes() +
      backgroundReceiver->GetUnexpectedTaggedBytes();
  const uint64_t protectedTaggedTotalPackets =
      protectedMainServer->GetTotalPackets() + protectedIngressServer->GetTotalPackets() +
      backgroundReceiver->GetTaggedProtectedPackets() + backgroundReceiver->GetUnexpectedTaggedPackets();
  const uint64_t protectedTaggedTotalBytes =
      protectedMainServer->GetTotalBytes() + protectedIngressServer->GetTotalBytes() +
      backgroundReceiver->GetTaggedProtectedBytes() + backgroundReceiver->GetUnexpectedTaggedBytes();

  const uint64_t protectedLostPackets =
      (protectedTxPackets >= protectedRxPackets) ? (protectedTxPackets - protectedRxPackets) : 0;
  const double protectedLossRate = Ratio(protectedLostPackets, protectedTxPackets);
  const double protectedPdr = Ratio(protectedRxPackets, protectedTxPackets);
  const bool protectedStatsSane = protectedRxPackets <= protectedTxPackets;
  const double protectedTxKbps = KbpsFromPackets(protectedTxPackets, packetSize, dataDuration);
  const double protectedRxKbps = KbpsFromPackets(protectedRxPackets, packetSize, dataDuration);

  uint64_t backgroundTxPackets = 0;
  if (useRoundRobinBackground && roundRobinBackgroundClient)
    {
      backgroundTxPackets = roundRobinBackgroundClient->GetTotalTxPackets();
    }
  else
    {
      for (const auto& flow : backgroundFlows)
        {
          if (flow.client)
            {
              backgroundTxPackets += flow.client->GetTxPackets();
            }
        }
    }
  FlowStats backgroundRxStats = backgroundReceiver->GetAggregateStats(1, backgroundFlows.size());
  const uint64_t backgroundRxPackets = backgroundRxStats.packets;
  const uint64_t backgroundLostPackets =
      (backgroundTxPackets >= backgroundRxPackets) ? (backgroundTxPackets - backgroundRxPackets) : 0;
  const double backgroundLossRate = Ratio(backgroundLostPackets, backgroundTxPackets);
  const double backgroundPdr = Ratio(backgroundRxPackets, backgroundTxPackets);
  const double backgroundTxKbps = KbpsFromPackets(backgroundTxPackets, packetSize, dataDuration);
  const double backgroundRxKbps = KbpsFromPackets(backgroundRxPackets, packetSize, dataDuration);
  const double avgBackgroundRxPackets =
      backgroundFlows.empty() ? 0.0 : static_cast<double>(backgroundRxPackets) / backgroundFlows.size();

  const uint64_t totalTxPackets = protectedTxPackets + backgroundTxPackets;
  const uint64_t totalRxPackets = protectedRxPackets + backgroundRxPackets;
  const uint64_t totalLostPackets =
      (totalTxPackets >= totalRxPackets) ? (totalTxPackets - totalRxPackets) : 0;
  const double totalLossRate = Ratio(totalLostPackets, totalTxPackets);
  const double totalPdr = Ratio(totalRxPackets, totalTxPackets);
  const double totalTxKbps = KbpsFromPackets(totalTxPackets, packetSize, dataDuration);
  const double totalRxKbps = KbpsFromPackets(totalRxPackets, packetSize, dataDuration);

  std::cout << std::fixed << std::setprecision(6);
  std::cout << "\n=== 实验配置摘要 ===" << std::endl;
  std::cout << "模式(mode): " << (enableRsvpSlice ? "RSVP切片" : "无 RSVP 基线(no-RSVP baseline)") << std::endl;
  std::cout << "背景流数量: " << backgroundFlows.size()
            << " 每条背景提供负载(backgroundRateKbps): " << backgroundRateKbps << " Kbps" << std::endl;
  std::cout << "保障业务提供负载(protectedOfferedKbps): " << protectedOfferedKbps << " Kbps" << std::endl;
  std::cout << "RSVP预留带宽(reservedBandwidthKbps): " << reservedBandwidthKbps << " Kbps" << std::endl;
  std::cout << "转发器输出速率(forwarderRateKbps): " << forwarderRateKbps << " Kbps" << std::endl;
  std::cout << "业务窗口(dataDuration): " << dataDuration << " s" << std::endl;
  std::cout << "公平单瓶颈模式(fairBottleneckMode): "
            << (fairBottleneckMode ? "true" : "false") << std::endl;
  std::cout << "公平模式背景流发送方式(roundRobinBackgroundInFairMode): "
            << (roundRobinBackgroundInFairMode ? "round-robin 20逻辑流" : "20个独立发送应用")
            << std::endl;
  std::cout << "发送端轻微抖动(enableSendJitter): " << (enableSendJitter ? "true" : "false")
            << " 抖动比例(sendJitterFraction): " << sendJitterFraction << std::endl;
  std::cout << "背景源节点排除特殊样本(excludeSpecialBackgroundSources): "
            << (excludeSpecialBackgroundSources ? "true" : "false") << std::endl;
  std::cout << "保障业务是否进入同一转发器瓶颈(protectedUsesForwarder): "
            << (protectedUsesForwarder ? "true" : "false") << std::endl;
  std::cout << "背景业务是否使用同一转发器瓶颈(backgroundUsesSameBottleneck): "
            << (backgroundUsesSameBottleneck ? "true" : "false") << std::endl;

  std::cout << "\n=== RSVP 状态 ===" << std::endl;
  std::cout << "路由找到(routeFound): " << (senderRouteFound ? "true" : "false") << std::endl;
  std::cout << "路径追踪找到(pathTraceFound): " << (pathTraceFound ? "true" : "false") << std::endl;
  std::cout << "预留已建立(reservationEstablished): " << (reservationEstablished ? "true" : "false")
            << std::endl;
  std::cout << "保护会话已安装(protectedSessionInstalled): " << (protectedStateInstalled ? "true" : "false")
            << std::endl;
  std::cout << "接收端注册已安装(receiverRegistryInstalled): " << (receiverRegistryInstalled ? "true" : "false")
            << std::endl;
  std::cout << "拆除后状态已清理(teardownClean): " << (teardownClean ? "true" : "false") << std::endl;

  std::cout << "\n=== 保障业务统计 ===" << std::endl;
  std::cout << "说明: protectedRxPackets/protectedRxBytes 来自 RsvpTaggedUdpServer 或同一瓶颈 best-effort 端口上的 tagged 业务接收，表示业务服务器实际接收并校验通过的 tagged UDP 包（非 PacketSink 统计）。" << std::endl;
  std::cout << "保障业务发包数(protectedTxPackets): " << protectedTxPackets << std::endl;
  std::cout << "保障业务服务器实际接收包数(protectedRxPackets): " << protectedRxPackets << std::endl;
  std::cout << "保障业务匹配收字节(protectedRxBytes): " << protectedRxBytes << std::endl;
  std::cout << "保障业务非预期收包(protectedUnexpectedPackets): " << protectedUnexpectedPackets << std::endl;
  std::cout << "保障业务非预期收字节(protectedUnexpectedBytes): " << protectedUnexpectedBytes << std::endl;
  std::cout << "保障端口/同瓶颈端口总tagged收包(taggedProtectedTotalPackets): " << protectedTaggedTotalPackets << std::endl;
  std::cout << "保障端口/同瓶颈端口总tagged收字节(taggedProtectedTotalBytes): " << protectedTaggedTotalBytes << std::endl;
  std::cout << "保障业务丢包数(protectedLostPackets): " << protectedLostPackets << std::endl;
  std::cout << "保障业务丢包率(protectedLossRate): " << protectedLossRate << std::endl;
  std::cout << "保障业务投递率(protectedPDR): " << protectedPdr << std::endl;
  std::cout << "保障业务统计口径正常(protectedStatsSane): "
            << (protectedStatsSane ? "true" : "false") << std::endl;
  if (!protectedStatsSane)
    {
      std::cout << "警告: protectedRxPackets 大于 protectedTxPackets，说明端口或统计口径仍有混入。"
                << std::endl;
    }
  std::cout << "保障业务发送吞吐量Kbps(protectedTxThroughputKbps): " << protectedTxKbps << std::endl;
  std::cout << "保障业务服务器实际接收吞吐量Kbps(protectedRxThroughputKbps): " << protectedRxKbps << std::endl;

  std::cout << "\n=== 普通背景业务统计 ===" << std::endl;
  std::cout << "背景业务发包数(backgroundTxPackets): " << backgroundTxPackets << std::endl;
  std::cout << "背景业务收包数(backgroundRxPackets): " << backgroundRxPackets << std::endl;
  std::cout << "背景业务丢包数(backgroundLostPackets): " << backgroundLostPackets << std::endl;
  std::cout << "背景业务丢包率(backgroundLossRate): " << backgroundLossRate << std::endl;
  std::cout << "背景业务投递率(backgroundPDR): " << backgroundPdr << std::endl;
  std::cout << "背景业务发送吞吐量Kbps(backgroundTxThroughputKbps): " << backgroundTxKbps << std::endl;
  std::cout << "背景业务接收吞吐量Kbps(backgroundRxThroughputKbps): " << backgroundRxKbps << std::endl;
  std::cout << "平均每条背景流收包数(averageBackgroundRxPacketsPerFlow): " << avgBackgroundRxPackets << std::endl;

  std::cout << "\n=== 背景业务逐流明细 ===" << std::endl;
  for (const auto& flow : backgroundFlows)
    {
      const uint64_t tx = (useRoundRobinBackground && roundRobinBackgroundClient)
                              ? roundRobinBackgroundClient->GetTxPackets(flow.flowId)
                              : (flow.client ? flow.client->GetTxPackets() : 0);
      const FlowStats rx = backgroundReceiver->GetFlowStats(flow.flowId);
      const uint64_t lost = (tx >= rx.packets) ? (tx - rx.packets) : 0;
      std::cout << "流ID(flowId)=" << flow.flowId
                << " 源节点(sourceNode)=" << flow.sourceNodeId
                << " 发包数(txPackets)=" << tx
                << " 收包数(rxPackets)=" << rx.packets
                << " 丢包数(lostPackets)=" << lost
                << " 丢包率(lossRate)=" << Ratio(lost, tx)
                << " 接收吞吐量Kbps(rxThroughputKbps)=" << KbpsFromPackets(rx.packets, packetSize, dataDuration)
                << " usesForwarder=" << (flow.usesForwarder ? "true" : "false")
                << " goesThroughBottleneck=" << (flow.goesThroughBottleneck ? "true" : "false")
                << " sharesProtectedRouter=" << (flow.sharesProtectedRouter ? "true" : "false")
                << std::endl;
    }

  std::cout << "\n=== 整体业务统计 ===" << std::endl;
  std::cout << "整体发包数(totalTxPackets): " << totalTxPackets << std::endl;
  std::cout << "整体收包数(totalRxPackets): " << totalRxPackets << std::endl;
  std::cout << "整体丢包数(totalLostPackets): " << totalLostPackets << std::endl;
  std::cout << "整体丢包率(totalLossRate): " << totalLossRate << std::endl;
  std::cout << "整体投递率(totalPDR): " << totalPdr << std::endl;
  std::cout << "整体发送吞吐量Kbps(totalTxThroughputKbps): " << totalTxKbps << std::endl;
  std::cout << "整体接收吞吐量Kbps(totalRxThroughputKbps): " << totalRxKbps << std::endl;

  const bool rsvpStateOk = enableRsvpSlice ?
                               (reservationEstablished && protectedStateInstalled &&
                                receiverRegistryInstalled && teardownClean &&
                                noInterfaceReservationResidual) :
                               (!reservationEstablished);
  const bool protectedUnexpectedZero = protectedUnexpectedPackets == 0;
  const bool protectedRan = protectedTxPackets > 0 && protectedRxPackets > 0 && protectedStatsSane;
  const bool backgroundRan = backgroundTxPackets > 0 && backgroundRxPackets > 0;
  const bool routesOk = senderRouteFound && pathTraceFound && protectedRemoteSetToFirstHop &&
                        backgroundRoutesFound == backgroundFlows.size();
  const bool fairBottleneckOk = !fairBottleneckMode ||
                                (protectedUsesForwarder && backgroundUsesSameBottleneck);
  const bool pass = routesOk && fairBottleneckOk && rsvpStateOk && protectedRan && backgroundRan;

  std::cout << "\n=== PASS 条件 ===" << std::endl;
  PrintCheck(senderRouteFound, "保障业务发送端找到 OSPF 路由(senderRouteFound)");
  PrintCheck(pathTraceFound, "保障业务 OSPF 路径追踪成功(pathTraceFound)");
  PrintCheck(protectedRemoteSetToFirstHop, "保障业务发送目标已设置为下一跳转发器或接收端(protectedRemoteSet)");
  PrintCheck(backgroundRoutesFound == backgroundFlows.size(), "全部背景流找到 OSPF 路由(backgroundRoutesFound)");
  if (fairBottleneckMode)
    {
      PrintCheck(protectedUsesForwarder, "公平模式下保障业务必须进入第一跳 RsvpQosForwarder(protectedUsesForwarder)");
      PrintCheck(backgroundUsesSameBottleneck, "公平模式下背景业务必须进入同一 RsvpQosForwarder 瓶颈(backgroundUsesSameBottleneck)");
    }
  if (enableRsvpSlice)
    {
      PrintCheck(reservationEstablished, "RSVP 预留建立成功(reservationEstablished)");
      PrintCheck(protectedStateInstalled, "路径转发器安装保护会话(protectedSessionInstalled)");
      PrintCheck(receiverRegistryInstalled, "路径转发器安装接收端注册(receiverRegistryInstalled)");
      PrintCheck(teardownClean && noInterfaceReservationResidual, "PathTear 清理 RSVP/转发器状态(forwarder state)");
    }
  else
    {
      PrintCheck(!reservationEstablished, "无 RSVP 基线(no-RSVP baseline)不建立 RSVP 预留(reservationEstablished=false)");
    }
  PrintCheck(protectedStatsSane, "保障业务统计未混入背景流(protectedRxPackets <= protectedTxPackets)");
  PrintCheck(protectedUnexpectedZero, "保障业务非预期收包为0(protectedUnexpectedPackets==0, 非0仅告警不直接FAIL)");
  PrintCheck(protectedRan, "保障业务由 tagged UDP 业务接收端实际接收");
  PrintCheck(backgroundRan, "背景业务有发送且有接收");

  std::cout << "\n=== 实验结论 ===" << std::endl;
  std::cout << (pass ? "PASS" : "FAIL") << std::endl;
  std::cout << "说明: 本例程用于比较 RSVP 单路径 QoS 切片与无 RSVP 基线(no-RSVP baseline)下"
            << "保障业务和背景业务的统计差异；fairBottleneckMode=true 时，保障业务与背景业务都从 senderIndex 发往同一个"
            << "第一跳 RsvpQosForwarder 瓶颈，唯一差异是是否建立 reservation 以及 protected flow 是否带 reserved 标记；"
            << "fairBottleneckMode=false 为自然多源诊断模式，不作为严格公平 QoS 对比；"
            << "不表示严格零丢包，也不代表真实设备级 QoS 保证。"
            << std::endl;

  Simulator::Destroy();
  return pass ? 0 : 1;
}
