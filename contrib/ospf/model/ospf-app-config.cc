/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"

#include "ns3/channel.h"
#include "ns3/ipv4.h"
#include "ns3/ipv4-interface-address.h"
#include "ns3/ipv4-routing-table-entry.h"

#include <limits>

namespace ns3 {

namespace
{
/**
 * OSPF应用程序核心功能实现
 * 此代码实现了OSPF协议的核心功能，包括路由表管理、接口同步、度量值设置、LSA数据库管理等
 */

/**
 * 查找相邻节点间的度量值
 * 从度量值邻接表中查找两个节点之间的链路度量值
 * @param metrics - 指向度量值邻接表的指针，包含所有节点的相邻度量值
 * @param nodeId - 当前节点ID
 * @param remoteId - 远程节点ID
 * @return 返回找到的度量值，如果未找到则返回0
 */
uint32_t
LookupAdjMetric (const OspfApp::MetricsAdjList* metrics, uint32_t nodeId, uint32_t remoteId)
{
  // 检查度量值指针是否为空或节点ID是否超出范围
  if (metrics == nullptr || nodeId >= metrics->size ())
    {
      return 0; // 如果参数无效，返回默认度量值0
    }

  // 获取当前节点的邻接列表
  const auto& row = (*metrics)[nodeId];
  // 遍历邻接列表，查找目标远程节点
  for (const auto& [neighborId, metric] : row)
    {
      if (neighborId == remoteId) // 如果找到了目标邻居节点
        {
          return metric; // 返回对应的度量值
        }
    }
  return 0; // 如果未找到对应邻居，返回默认度量值0
}

void
Fnv1aMix (uint64_t& hash, uint64_t value)
{
  hash ^= value;
  hash *= 1099511628211ULL;
}

uint64_t
Fnv1aSeed ()
{
  return 1469598103934665603ULL;
}

void
HashRouterLsaLinks (uint64_t& hash, Ptr<RouterLsa> routerLsa)
{
  if (routerLsa == nullptr)
    {
      return;
    }

  std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> links;
  links.reserve (routerLsa->GetNLink ());
  for (uint32_t i = 0; i < routerLsa->GetNLink (); ++i)
    {
      const auto link = routerLsa->GetLink (i);
      links.emplace_back (link.m_linkId,
                          link.m_linkData,
                          static_cast<uint32_t> (link.m_type),
                          static_cast<uint32_t> (link.m_metric));
    }
  std::sort (links.begin (), links.end ());

  for (const auto& [linkId, linkData, type, metric] : links)
    {
      Fnv1aMix (hash, linkId);
      Fnv1aMix (hash, linkData);
      Fnv1aMix (hash, type);
      Fnv1aMix (hash, metric);
    }
}

uint64_t
HashL1NextHops (const std::unordered_map<uint32_t, NextHop>& nextHops)
{
  uint64_t hash = Fnv1aSeed ();
  std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> entries;
  entries.reserve (nextHops.size ());
  for (const auto& [routerId, nextHop] : nextHops)
    {
      entries.emplace_back (routerId, nextHop.ifIndex, nextHop.ipAddress.Get (), nextHop.metric);
    }
  std::sort (entries.begin (), entries.end ());
  for (const auto& [routerId, ifIndex, ipAddress, metric] : entries)
    {
      Fnv1aMix (hash, routerId);
      Fnv1aMix (hash, ifIndex);
      Fnv1aMix (hash, ipAddress);
      Fnv1aMix (hash, metric);
    }
  return hash;
}

uint64_t
HashL2NextHops (const std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>>& nextHops)
{
  uint64_t hash = Fnv1aSeed ();
  std::vector<std::tuple<uint32_t, uint32_t, uint32_t>> entries;
  entries.reserve (nextHops.size ());
  for (const auto& [areaId, nextHop] : nextHops)
    {
      entries.emplace_back (areaId, nextHop.first, nextHop.second);
    }
  std::sort (entries.begin (), entries.end ());
  for (const auto& [areaId, firstHopArea, metric] : entries)
    {
      Fnv1aMix (hash, areaId);
      Fnv1aMix (hash, firstHopArea);
      Fnv1aMix (hash, metric);
    }
  return hash;
}

uint64_t
HashRoutingTable (Ptr<Ipv4StaticRouting> routing,
                  uint64_t* metricSum,
                  uint32_t* metricMin,
                  uint32_t* metricMax)
{
  uint64_t hash = Fnv1aSeed ();
  if (metricSum != nullptr)
    {
      *metricSum = 0;
    }
  if (metricMin != nullptr)
    {
      *metricMin = 0;
    }
  if (metricMax != nullptr)
    {
      *metricMax = 0;
    }
  if (routing == nullptr)
    {
      return hash;
    }

  std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, bool, bool>> routes;
  routes.reserve (routing->GetNRoutes ());
  uint64_t sum = 0;
  uint32_t minMetric = std::numeric_limits<uint32_t>::max ();
  uint32_t maxMetric = 0;
  for (uint32_t i = 0; i < routing->GetNRoutes (); ++i)
    {
      const auto route = routing->GetRoute (i);
      const bool isHost = route.IsHost ();
      const bool isGateway = route.IsGateway ();
      const uint32_t dest = isHost ? route.GetDest ().Get () : route.GetDestNetwork ().Get ();
      const uint32_t mask = isHost ? Ipv4Mask::GetOnes ().Get () : route.GetDestNetworkMask ().Get ();
      const uint32_t metric = routing->GetMetric (i);
      routes.emplace_back (dest,
                           mask,
                           route.GetGateway ().Get (),
                           route.GetInterface (),
                           metric,
                           isHost,
                           isGateway);
      sum += metric;
      minMetric = std::min (minMetric, metric);
      maxMetric = std::max (maxMetric, metric);
    }
  std::sort (routes.begin (), routes.end ());
  for (const auto& [dest, mask, gateway, ifIndex, metric, isHost, isGateway] : routes)
    {
      Fnv1aMix (hash, dest);
      Fnv1aMix (hash, mask);
      Fnv1aMix (hash, gateway);
      Fnv1aMix (hash, ifIndex);
      Fnv1aMix (hash, metric);
      Fnv1aMix (hash, isHost ? 1 : 0);
      Fnv1aMix (hash, isGateway ? 1 : 0);
    }

  if (metricSum != nullptr)
    {
      *metricSum = sum;
    }
  if (metricMin != nullptr)
    {
      *metricMin = routes.empty () ? 0 : minMetric;
    }
  if (metricMax != nullptr)
    {
      *metricMax = routes.empty () ? 0 : maxMetric;
    }
  return hash;
}

struct RouterLsaLinkDebugStats
{
  uint32_t linkCount{0};
  uint32_t type1LinkCount{0};
  uint32_t typeOtherLinkCount{0};
  uint32_t type1ResolvableLinkCount{0};
  uint32_t type1UnresolvedLinkCount{0};
  uint32_t skippedByAreaCount{0};
  uint64_t type1LinkHash{Fnv1aSeed ()};
  uint64_t type1MetricHash{Fnv1aSeed ()};
  uint64_t spfCandidateEdgeHash{Fnv1aSeed ()};
};

RouterLsaLinkDebugStats
ComputeLocalRouterLsaLinkDebugStats (
    uint32_t localRouterId,
    const std::map<uint32_t, std::pair<LsaHeader, Ptr<RouterLsa>>>& routerLsdb)
{
  RouterLsaLinkDebugStats stats;
  auto localIt = routerLsdb.find (localRouterId);
  if (localIt == routerLsdb.end () || localIt->second.second == nullptr)
    {
      return stats;
    }

  Ptr<RouterLsa> routerLsa = localIt->second.second;
  stats.linkCount = routerLsa->GetNLink ();

  std::vector<std::tuple<uint32_t, uint32_t, uint32_t>> type1Links;
  std::vector<std::pair<uint32_t, uint32_t>> type1Metrics;
  std::vector<std::tuple<uint32_t, uint32_t, uint32_t>> spfCandidateEdges;
  for (uint32_t i = 0; i < routerLsa->GetNLink (); ++i)
    {
      const auto link = routerLsa->GetLink (i);
      if (link.m_type != 1)
        {
          ++stats.typeOtherLinkCount;
          continue;
        }

      ++stats.type1LinkCount;
      type1Links.emplace_back (link.m_linkId, link.m_linkData, link.m_metric);
      type1Metrics.emplace_back (link.m_linkId, link.m_metric);
      if (routerLsdb.find (link.m_linkId) != routerLsdb.end ())
        {
          ++stats.type1ResolvableLinkCount;
          spfCandidateEdges.emplace_back (localRouterId, link.m_linkId, link.m_metric);
        }
      else
        {
          ++stats.type1UnresolvedLinkCount;
        }
    }

  std::sort (type1Links.begin (), type1Links.end ());
  for (const auto& [linkId, linkData, metric] : type1Links)
    {
      Fnv1aMix (stats.type1LinkHash, linkId);
      Fnv1aMix (stats.type1LinkHash, linkData);
      Fnv1aMix (stats.type1LinkHash, metric);
    }

  std::sort (type1Metrics.begin (), type1Metrics.end ());
  for (const auto& [linkId, metric] : type1Metrics)
    {
      Fnv1aMix (stats.type1MetricHash, linkId);
      Fnv1aMix (stats.type1MetricHash, metric);
    }

  std::sort (spfCandidateEdges.begin (), spfCandidateEdges.end ());
  for (const auto& [srcRouterId, dstRouterId, metric] : spfCandidateEdges)
    {
      Fnv1aMix (stats.spfCandidateEdgeHash, srcRouterId);
      Fnv1aMix (stats.spfCandidateEdgeHash, dstRouterId);
      Fnv1aMix (stats.spfCandidateEdgeHash, metric);
    }

  return stats;
}
} // namespace

/**
 * 设置OSPF应用的静态路由表
 * @param routing - 指向IPv4静态路由表的指针
 */
void
OspfApp::SetRouting (Ptr<Ipv4StaticRouting> routing)
{
  m_routing = routing; // 将传入的路由表赋值给成员变量m_routing
}

bool
OspfApp::LookupRoute (Ipv4Address destination, Ipv4RoutingTableEntry& route, uint32_t& metric) const
{
  if (m_routing == nullptr)
    {
      return false;
    }

  bool foundMatch = false;
  uint16_t bestMaskLen = 0;
  uint32_t bestMetric = std::numeric_limits<uint32_t>::max ();
  Ipv4RoutingTableEntry bestEntry;

  for (uint32_t i = 0; i < m_routing->GetNRoutes (); ++i)
    {
      Ipv4RoutingTableEntry entry = m_routing->GetRoute (i);
      bool matched = false;
      uint16_t maskLen = 0;

      if (entry.IsNetwork ())
        {
          const Ipv4Address network = entry.GetDestNetwork ();
          const Ipv4Mask mask = entry.GetDestNetworkMask ();
          if (mask.IsMatch (destination, network))
            {
              matched = true;
              maskLen = mask.GetPrefixLength ();
            }
        }
      else if (entry.IsHost () && entry.GetDest () == destination)
        {
          matched = true;
          maskLen = 32;
        }
      else if (entry.IsDefault ())
        {
          matched = true;
          maskLen = 0;
        }

      if (!matched)
        {
          continue;
        }

      const uint32_t entryMetric = m_routing->GetMetric (i);
      if (!foundMatch ||
          maskLen > bestMaskLen ||
          (maskLen == bestMaskLen && entryMetric < bestMetric))
        {
          foundMatch = true;
          bestMaskLen = maskLen;
          bestMetric = entryMetric;
          bestEntry = entry;
        }
    }

  if (!foundMatch)
    {
      return false;
    }

  route = bestEntry;
  metric = bestMetric;
  return true;
}


bool
OspfApp::LookupEqualCostRoutes (Ipv4Address destination,
                                std::vector<Ipv4RoutingTableEntry>& routes,
                                uint32_t& metric) const
{
  routes.clear ();
  metric = 0;

  if (m_routing == nullptr)
    {
      return false;
    }

  bool foundMatch = false;
  uint16_t bestMaskLen = 0;
  uint32_t bestMetric = std::numeric_limits<uint32_t>::max ();
  std::vector<Ipv4RoutingTableEntry> candidates;

  for (uint32_t i = 0; i < m_routing->GetNRoutes (); ++i)
    {
      Ipv4RoutingTableEntry entry = m_routing->GetRoute (i);
      bool matched = false;
      uint16_t maskLen = 0;

      if (entry.IsNetwork ())
        {
          const Ipv4Address network = entry.GetDestNetwork ();
          const Ipv4Mask mask = entry.GetDestNetworkMask ();
          if (mask.IsMatch (destination, network))
            {
              matched = true;
              maskLen = mask.GetPrefixLength ();
            }
        }
      else if (entry.IsHost () && entry.GetDest () == destination)
        {
          matched = true;
          maskLen = 32;
        }
      else if (entry.IsDefault ())
        {
          matched = true;
          maskLen = 0;
        }

      if (!matched)
        {
          continue;
        }

      const uint32_t entryMetric = m_routing->GetMetric (i);

      if (!foundMatch ||
          maskLen > bestMaskLen ||
          (maskLen == bestMaskLen && entryMetric < bestMetric))
        {
          foundMatch = true;
          bestMaskLen = maskLen;
          bestMetric = entryMetric;
          candidates.clear ();
          candidates.push_back (entry);
        }
      else if (maskLen == bestMaskLen && entryMetric == bestMetric)
        {
          candidates.push_back (entry);
        }
    }

  if (!foundMatch || candidates.empty ())
    {
      routes.clear ();
      return false;
    }

  routes = candidates;
  metric = bestMetric;
  return true;
}


/**
 * 设置OSPF应用绑定的网络设备
 * @param devs - 网络设备容器，包含所有需要绑定到OSPF应用的网络设备
 */
void
OspfApp::SetBoundNetDevices (NetDeviceContainer devs)
{
  NS_LOG_FUNCTION (this << devs.GetN ()); // 记录函数调用日志
  m_boundDevices = devs; // 设置绑定的网络设备
  m_participatingInterfaces.assign (devs.GetN (), true);
  m_lastHelloReceived.resize (devs.GetN ()); // 调整最后接收Hello消息时间数组大小
  m_helloTimeouts.resize (devs.GetN ()); // 调整Hello超时事件数组大小

  // 创建接口数据库
  Ptr<Ipv4> ipv4 = GetNode ()->GetObject<Ipv4> (); // 获取节点的IPv4对象

  // 在索引0处添加回环接口
  Ptr<OspfInterface> ospfInterface = Create<OspfInterface> (); // 创建新的OSPF接口
  m_ospfInterfaces.emplace_back (ospfInterface); // 将新接口添加到接口列表末尾

  // 添加其余的网络设备
  for (uint32_t i = 1; i < m_boundDevices.GetN (); i++) // 从索引1开始遍历（跳过回环接口）
    {
      uint32_t area = m_areaId; // 默认区域ID
      // 查找接口区域覆盖映射
      auto areaIt = m_interfaceAreaOverrides.find (i);
      if (areaIt != m_interfaceAreaOverrides.end ()) // 如果找到覆盖设置
        {
          area = areaIt->second; // 使用覆盖的区域ID
        }
      // 获取源IP地址和子网掩码
      auto sourceIp = ipv4->GetAddress (i, 0).GetAddress ();
      auto mask = ipv4->GetAddress (i, 0).GetMask ();
      // 创建OSPF接口对象，包含IP地址、掩码、Hello间隔、死亡间隔、区域ID、度量值和MTU
      Ptr<OspfInterface> ospfInterface = Create<OspfInterface> (
          sourceIp, mask, m_helloInterval.GetMilliSeconds (), m_routerDeadInterval.GetMilliSeconds (),
          area, 1, m_boundDevices.Get (i)->GetMtu ());

      // 设置默认路由
      if (m_boundDevices.Get (i)->IsPointToPoint ()) // 如果是点对点连接
        {
          auto dev = m_boundDevices.Get (i);
          auto ch = DynamicCast<Channel> (dev->GetChannel ()); // 动态转换为通道对象
          if (ch == nullptr)
            {
              ospfInterface->SetGateway (Ipv4Address::GetBroadcast ());
              m_ospfInterfaces.emplace_back (ospfInterface);
              continue;
            }

          // 获取远程IP地址
          Ptr<NetDevice> remoteDev; // 远程设备指针
          for (uint32_t j = 0; j < ch->GetNDevices (); j++) // 遍历通道上的所有设备
            {
              remoteDev = ch->GetDevice (j); // 获取当前设备
              if (remoteDev != dev) // 如果不是本地设备（即远程设备）
                {
                  // 设置为网关
                  auto remoteIpv4 = remoteDev->GetNode ()->GetObject<Ipv4> (); // 获取远程节点的IPv4对象
                  // 设置网关地址为远程设备的IP地址
                  ospfInterface->SetGateway (
                      remoteIpv4->GetAddress (remoteDev->GetIfIndex (), 0).GetAddress ());
                  break; // 找到远程设备后退出循环
                }
            }
        }
      else // 如果不是点对点连接（如广播网络）
        {
          ospfInterface->SetGateway (Ipv4Address::GetBroadcast ()); // 设置广播地址为网关
        }
      m_ospfInterfaces.emplace_back (ospfInterface); // 将创建的接口添加到接口列表
    }
}

void
OspfApp::SetParticipatingInterfaces (const std::vector<uint32_t>& ifIndices)
{
  if (m_boundDevices.GetN () == 0)
    {
      m_participatingInterfaces.clear ();
      return;
    }

  m_participatingInterfaces.assign (m_boundDevices.GetN (), false);
  m_participatingInterfaces[0] = true;
  for (uint32_t ifIndex : ifIndices)
    {
      if (ifIndex == 0 || ifIndex >= m_participatingInterfaces.size ())
        {
          continue;
        }
      m_participatingInterfaces[ifIndex] = true;
    }
}

bool
OspfApp::IsInterfaceParticipating (uint32_t ifIndex) const
{
  if (m_participatingInterfaces.empty ())
    {
      return true;
    }
  if (ifIndex >= m_participatingInterfaces.size ())
    {
      return false;
    }
  return m_participatingInterfaces[ifIndex];
}

std::vector<uint32_t>
OspfApp::GetParticipatingInterfaces () const
{
  std::vector<uint32_t> ifIndices;
  for (uint32_t ifIndex = 1; ifIndex < m_participatingInterfaces.size (); ++ifIndex)
    {
      if (m_participatingInterfaces[ifIndex])
        {
          ifIndices.push_back (ifIndex);
        }
    }
  return ifIndices;
}

/**
 * 从IPv4接口中选择主地址
 * @param ipv4 - IPv4对象指针
 * @param ifIndex - 接口索引
 * @param out - 用于输出选定的接口地址
 * @return 成功返回true，失败返回false
 */
bool
OspfApp::SelectPrimaryInterfaceAddress (Ptr<Ipv4> ipv4, uint32_t ifIndex, Ipv4InterfaceAddress &out)
{
  // 检查IPv4对象指针是否为空或接口索引是否超出范围
  if (ipv4 == nullptr || ifIndex >= ipv4->GetNInterfaces ())
    {
      return false; // 返回false表示选择失败
    }

  const uint32_t nAddr = ipv4->GetNAddresses (ifIndex); // 获取接口上的地址数量
  for (uint32_t a = 0; a < nAddr; ++a) // 遍历接口上的所有地址
    {
      const auto ifAddr = ipv4->GetAddress (ifIndex, a); // 获取当前地址
      const auto ip = ifAddr.GetAddress (); // 获取IP地址
      // 跳过本地主机地址或任意地址
      if (ip.IsLocalhost () || ip == Ipv4Address::GetAny ())
        {
          continue; // 继续下一个地址
        }
      out = ifAddr; // 将找到的有效地址赋值给输出参数
      return true; // 返回true表示成功找到地址
    }

  return false; // 如果没有找到有效地址，返回false
}

/**
 * 处理接口关闭事件
 * 当接口变为down状态时，将所有邻居状态降级到Down
 * @param ifIndex - 关闭的接口索引
 */
void
OspfApp::HandleInterfaceDown (uint32_t ifIndex)
{
  // 检查接口索引是否超出范围或接口是否为空
  if (ifIndex >= m_ospfInterfaces.size () || m_ospfInterfaces[ifIndex] == nullptr)
    {
      return; // 如果接口无效则直接返回
    }

  auto interface = m_ospfInterfaces[ifIndex]; // 获取指定接口
  auto neighbors = interface->GetNeighbors (); // 获取接口的所有邻居
  for (auto n : neighbors) // 遍历所有邻居
    {
      FallbackToDown (ifIndex, n); // 将邻居状态降级到Down
    }
  interface->ClearNeighbors (); // 清除接口的邻居列表
}

/**
 * 处理下层链路断裂事件 (LLDown - Lower Layer Down)
 * 当下层协议（如链路层）指示链路不可达时触发
 * 这对应于 RFC 2328 中邻居状态机的 LLDown 事件
 * 
 * @param device 变为不可达的网络设备
 */
void
OspfApp::HandleLLDown (Ptr<NetDevice> device)
{
  // 检查设备指针是否有效
  if (device == nullptr)
    {
      NS_LOG_WARN ("HandleLLDown: received null NetDevice pointer");
      return;
    }

  // 通过遍历绑定设备容器来查找对应的接口索引
  uint32_t ifIndex = UINT32_MAX;
  for (uint32_t i = 0; i < m_boundDevices.GetN (); ++i)
    {
      if (m_boundDevices.Get (i) == device)
        {
          ifIndex = i;
          break;
        }
    }

  // 如果没有找到对应的接口，记录警告并返回
  if (ifIndex == UINT32_MAX)
    {
      NS_LOG_WARN ("HandleLLDown: NetDevice not bound to any OSPF interface");
      return;
    }

  // 检查接口索引是否超出范围或接口是否为空
  if (ifIndex >= m_ospfInterfaces.size () || m_ospfInterfaces[ifIndex] == nullptr)
    {
      NS_LOG_WARN ("HandleLLDown: interface index " << ifIndex << " is invalid");
      return;
    }

  // 记录 LLDown 事件
  NS_LOG_INFO ("LLDown event received for interface " << ifIndex 
               << " (device: " << device->GetNode ()->GetId () << ")");

  // 调用接口 down 处理逻辑，该函数会自动回退所有邻接到 Down 状态
  HandleInterfaceDown (ifIndex);
}

/**
 * 从IPv4同步接口信息
 * 自动同步IPv4接口的变化到OSPF接口
 * @return 如果有任何改变则返回true，否则返回false
 */
bool
OspfApp::SyncInterfacesFromIpv4 ()
{
  if (!m_autoSyncInterfaces) // 如果自动同步功能未启用
    {
      return false; // 直接返回false
    }

  Ptr<Ipv4> ipv4 = GetNode ()->GetObject<Ipv4> (); // 获取节点的IPv4对象
  if (ipv4 == nullptr) // 如果IPv4对象为空
    {
      NS_LOG_WARN ("AutoSyncInterfaces enabled but node has no Ipv4 object"); // 记录警告日志
      return false; // 返回false
    }

  const uint32_t nIf = ipv4->GetNInterfaces (); // 获取IPv4接口数量
  if (nIf == 0) // 如果接口数量为0
    {
      return false; // 返回false
    }

  bool changed = false; // 标记是否有变化

  NetDeviceContainer newDevices; // 新的设备容器
  for (uint32_t i = 0; i < nIf; ++i) // 遍历所有IPv4接口
    {
      newDevices.Add (ipv4->GetNetDevice (i)); // 添加对应网络设备到容器
    }

  // 检查设备数量是否发生变化
  if (m_boundDevices.GetN () != newDevices.GetN ())
    {
      changed = true; // 标记为有变化
    }
  else // 如果设备数量相同
    {
      // 检查设备是否发生变化
      for (uint32_t i = 0; i < newDevices.GetN (); ++i)
        {
          if (m_boundDevices.Get (i) != newDevices.Get (i)) // 如果设备不同
            {
              changed = true; // 标记为有变化
              break; // 退出循环
            }
        }
    }
  m_boundDevices = newDevices; // 更新绑定设备

  // 检查Hello接收时间数组大小是否需要调整
  if (m_lastHelloReceived.size () != nIf)
    {
      m_lastHelloReceived.resize (nIf); // 调整大小
      changed = true; // 标记为有变化
    }
  // 检查Hello超时数组大小是否需要调整
  if (m_helloTimeouts.size () != nIf)
    {
      m_helloTimeouts.resize (nIf); // 调整大小
      changed = true; // 标记为有变化
    }
  if (m_participatingInterfaces.size () != nIf)
    {
      m_participatingInterfaces.resize (nIf, true);
      changed = true;
    }

  // 检查OSPF接口数组大小是否需要调整
  if (m_ospfInterfaces.size () != nIf)
    {
      m_ospfInterfaces.resize (nIf); // 调整大小
      changed = true; // 标记为有变化
    }

  // 如果回环接口不存在，创建一个新的
  if (m_ospfInterfaces[0] == nullptr)
    {
      m_ospfInterfaces[0] = Create<OspfInterface> (); // 创建回环接口
      changed = true; // 标记为有变化
    }

  // 遍历所有接口（跳过回环接口）
  for (uint32_t i = 1; i < nIf; ++i)
    {
      bool createdOspfIf = false; // 标记是否创建了新的OSPF接口
      if (m_ospfInterfaces[i] == nullptr) // 如果接口不存在
        {
          m_ospfInterfaces[i] = Create<OspfInterface> (); // 创建新的OSPF接口
          createdOspfIf = true; // 标记为已创建
          changed = true; // 标记为有变化
        }

      Ipv4InterfaceAddress ifAddr; // 接口地址变量
      const bool hasAddr = SelectPrimaryInterfaceAddress (ipv4, i, ifAddr); // 选择主接口地址
      // 获取IP地址和掩码，如果无地址则使用默认值
      const auto ip = hasAddr ? ifAddr.GetAddress () : Ipv4Address::GetAny ();
      const auto mask = hasAddr ? ifAddr.GetMask () : Ipv4Mask (0xffffffff);
      // 检查接口是否处于up状态
      const bool isUp = ipv4->IsUp (i) && hasAddr;

      auto ospfIf = m_ospfInterfaces[i]; // 获取OSPF接口
      // 检查IP地址是否发生变化
      if (ospfIf->GetAddress () != ip)
        {
          ospfIf->SetAddress (ip); // 设置新地址
          changed = true; // 标记为有变化
        }
      // 检查掩码是否发生变化
      if (ospfIf->GetMask () != mask)
        {
          ospfIf->SetMask (mask); // 设置新掩码
          changed = true; // 标记为有变化
        }

      const bool wasUp = ospfIf->IsUp (); // 获取之前的up状态
      if (wasUp && !isUp) // 如果之前是up现在是down
        {
          HandleInterfaceDown (i); // 处理接口关闭事件
          changed = true; // 标记为有变化
        }
      if (wasUp != isUp) // 如果up状态发生变化
        {
          ospfIf->SetUp (isUp); // 设置新的up状态
          changed = true; // 标记为有变化
        }

      // 保持公共参数与应用属性对齐
      ospfIf->SetHelloInterval (m_helloInterval.GetMilliSeconds ()); // 设置Hello间隔
      ospfIf->SetRouterDeadInterval (m_routerDeadInterval.GetMilliSeconds ()); // 设置路由器死亡间隔
      uint32_t area = m_areaId; // 默认区域ID
      auto areaIt = m_interfaceAreaOverrides.find (i); // 查找接口区域覆盖
      if (areaIt != m_interfaceAreaOverrides.end ()) // 如果找到覆盖设置
        {
          area = areaIt->second; // 使用覆盖的区域ID
        }
      ospfIf->SetArea (area); // 设置区域ID
      if (createdOspfIf && ospfIf->GetMetric () == 0) // 如果是新建接口且度量值为0
        {
          ospfIf->SetMetric (1); // 设置默认度量值为1
        }
      if (m_boundDevices.Get (i) != nullptr) // 如果设备存在
        {
          ospfIf->SetMtu (m_boundDevices.Get (i)->GetMtu ()); // 设置MTU
        }

      // 网关选择（仅对点对点连接有意义）
      Ipv4Address gw = Ipv4Address::GetBroadcast (); // 默认网关为广播地址
      if (m_boundDevices.Get (i) != nullptr && m_boundDevices.Get (i)->IsPointToPoint ()) // 如果是点对点连接
        {
          auto dev = m_boundDevices.Get (i); // 获取当前设备
          Ptr<Channel> ch = DynamicCast<Channel> (dev->GetChannel ()); // 获取通道
          if (ch != nullptr) // 如果通道存在
            {
              for (uint32_t j = 0; j < ch->GetNDevices (); j++) // 遍历通道上的设备
                {
                  Ptr<NetDevice> remoteDev = ch->GetDevice (j); // 获取当前设备
                  if (remoteDev != nullptr && remoteDev != dev) // 如果是远程设备
                    {
                      auto remoteIpv4 = remoteDev->GetNode ()->GetObject<Ipv4> (); // 获取远程节点的IPv4对象
                      Ipv4InterfaceAddress remoteIfAddr; // 远程接口地址
                      if (SelectPrimaryInterfaceAddress (remoteIpv4, remoteDev->GetIfIndex (),
                                                         remoteIfAddr)) // 选择远程接口地址
                        {
                          gw = remoteIfAddr.GetAddress (); // 设置网关为远程设备的IP地址
                        }
                      break; // 找到远程设备后退出循环
                    }
                }
            }
        }
      if (ospfIf->GetGateway () != gw) // 如果网关发生变化
        {
          ospfIf->SetGateway (gw); // 设置新的网关
          changed = true; // 标记为有变化
        }
    }

  // 使公布的前缀与当前up的点对点接口保持一致
  std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> reachable; // 可达地址列表
  for (uint32_t ifIndex = 1; ifIndex < m_boundDevices.GetN (); ++ifIndex) // 遍历所有接口（跳过回环）
    {
      if (!IsInterfaceParticipating (ifIndex))
        {
          continue;
        }
      Ptr<NetDevice> dev = m_boundDevices.Get (ifIndex); // 获取当前设备
      // 如果设备为空、不是点对点连接或接口未up，则跳过
      if (dev == nullptr || !dev->IsPointToPoint () || !ipv4->IsUp (ifIndex))
        {
          continue;
        }

      Ipv4InterfaceAddress ifAddr; // 接口地址
      if (!SelectPrimaryInterfaceAddress (ipv4, ifIndex, ifAddr)) // 如果无法选择主地址
        {
          continue;
        }

      const auto addr = ifAddr.GetAddress (); // 获取地址
      const auto mask = ifAddr.GetMask (); // 获取掩码
      const auto dest = addr.CombineMask (mask); // 计算目标地址
      // 添加到可达地址列表
      reachable.emplace_back (
          ifIndex, dest.Get (), mask.Get (), addr.Get (), GetMetric (ifIndex));
    }

  if (SetReachableAddresses (std::move (reachable))) // 如果设置可达地址有变化
    {
      changed = true; // 标记为有变化
    }

  return changed; // 返回是否发生改变
}

/**
 * 添加可达地址到路由表
 * @param ifIndex - 接口索引
 * @param dest - 目标IP地址
 * @param mask - 子网掩码
 * @param gateway - 网关地址
 * @param metric - 路由度量值
 */
void
OspfApp::AddReachableAddress (uint32_t ifIndex, Ipv4Address dest, Ipv4Mask mask,
                              Ipv4Address gateway, uint32_t metric)
{
  // 将外部路由添加到外部路由列表
  m_externalRoutes.emplace_back (ifIndex, dest.Get (), mask.Get (), gateway.Get (), metric);
  ThrottledRecomputeL1SummaryLsa (); // 节流方式重新计算L1摘要LSA
  // 处理新的LSA并根据需要生成/泛洪L2摘要LSA
  ProcessLsa (m_l1SummaryLsdb[m_routerId.Get ()]);
}

/**
 * 添加可达地址（简化版本，不指定网关）
 * @param ifIndex - 接口索引
 * @param address - 目标IP地址
 * @param mask - 子网掩码
 */
void
OspfApp::AddReachableAddress (uint32_t ifIndex, Ipv4Address address, Ipv4Mask mask)
{
  // 将外部路由添加到外部路由列表，网关设为任意地址，度量值为0
  m_externalRoutes.emplace_back (ifIndex, address.Get (), mask.Get (),
                                 Ipv4Address::GetAny ().Get (), 0);
  ThrottledRecomputeL1SummaryLsa (); // 节流方式重新计算L1摘要LSA
  // 处理新的LSA并根据需要生成/泛洪L2摘要LSA
  ProcessLsa (m_l1SummaryLsdb[m_routerId.Get ()]);
}

/**
 * 设置可达地址列表
 * @param reachableAddresses - 可达地址元组列表，每个元组包含(ifIndex, dest, mask, gateway, metric)
 * @return 如果内容不同则返回true，否则返回false
 */
bool
OspfApp::SetReachableAddresses (
    std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> reachableAddresses)
{
  // 当内容不同时进行泛洪
  if (m_externalRoutes != reachableAddresses) // 如果外部路由列表与新列表不同
    {
      m_externalRoutes = std::move (reachableAddresses); // 移动新列表到外部路由列表
      ThrottledRecomputeL1SummaryLsa (); // 节流方式重新计算L1摘要LSA
      // 处理新的LSA并根据需要生成/泛洪L2摘要LSA
      ProcessLsa (m_l1SummaryLsdb[m_routerId.Get ()]);
      return true; // 返回true表示有变化
    }
  return false; // 返回false表示无变化
}

/**
 * 添加所有可达地址（从指定接口到所有其他接口）
 * @param ifIndex - 源接口索引
 */
void
OspfApp::AddAllReachableAddresses (uint32_t ifIndex)
{
  Ptr<Ipv4> ipv4 = m_node->GetObject<Ipv4> (); // 获取节点的IPv4对象
  for (uint32_t i = 1; i < m_boundDevices.GetN (); i++) // 遍历所有接口（跳过回环接口）
    {
      if (!IsInterfaceParticipating (i))
        {
          continue;
        }
      if (ifIndex == i) // 如果是同一接口则跳过
        continue;
      // 添加从源接口到目标接口的可达地址
      AddReachableAddress (
          ifIndex, m_ospfInterfaces[i]->GetAddress ().CombineMask (m_ospfInterfaces[i]->GetMask ()),
          m_ospfInterfaces[i]->GetMask (), m_ospfInterfaces[i]->GetAddress (), 0);
    }
  ThrottledRecomputeL1SummaryLsa (); // 节流方式重新计算L1摘要LSA
  // 处理新的LSA并根据需要生成/泛洪L2摘要LSA
  ProcessLsa (m_l1SummaryLsdb[m_routerId.Get ()]);
}


/**
 * 清除指定接口的可达地址
 * @param ifIndex - 要清除地址的接口索引
 */
void
OspfApp::ClearReachableAddresses (uint32_t ifIndex)
{
  Ptr<Ipv4> ipv4 = m_node->GetObject<Ipv4> (); // 获取节点的IPv4对象
  while (ipv4->GetNAddresses (ifIndex)) // 当接口还有地址时
    {
      uint32_t addrIndex = ipv4->GetNAddresses (ifIndex) - 1; // 获取最后一个地址的索引
      if (ipv4->GetAddress (ifIndex, addrIndex).GetAddress ().IsLocalhost ()) // 如果是本地主机地址
        {
          break; // 退出循环，保留本地主机地址
        }
      ipv4->RemoveAddress (ifIndex, addrIndex); // 移除地址
    }
}

/**
 * 移除指定的可达地址
 * @param ifIndex - 接口索引
 * @param address - 要移除的IP地址
 * @param mask - 子网掩码
 */
void
OspfApp::RemoveReachableAddress (uint32_t ifIndex, Ipv4Address address, Ipv4Mask mask)
{
  Ptr<Ipv4> ipv4 = m_node->GetObject<Ipv4> (); // 获取节点的IPv4对象
  ipv4->RemoveAddress (0, address); // 从接口0移除指定地址
}

/**
 * 设置整个OSPF应用的区域ID
 * @param area - 要设置的区域ID
 */
void
OspfApp::SetArea (uint32_t area)
{
  (void)m_node; // 避免未使用变量的警告
  m_interfaceAreaOverrides.clear (); // 清除接口区域覆盖映射
  for (uint32_t i = 1; i < m_ospfInterfaces.size (); i++) // 遍历所有接口（跳过回环接口）
    {
      m_ospfInterfaces[i]->SetArea (area); // 为每个接口设置区域ID
    }
  m_areaId = area; // 设置应用的区域ID
}

/**
 * 设置指定接口的区域ID
 * @param ifIndex - 接口索引
 * @param area - 要设置的区域ID
 */
void
OspfApp::SetInterfaceArea (uint32_t ifIndex, uint32_t area)
{
  if (ifIndex == 0) // 如果是回环接口
    {
      return; // 直接返回，不允许修改回环接口的区域
    }
  m_interfaceAreaOverrides[ifIndex] = area; // 在覆盖映射中设置接口区域
  if (ifIndex < m_ospfInterfaces.size () && m_ospfInterfaces[ifIndex] != nullptr) // 如果接口存在
    {
      m_ospfInterfaces[ifIndex]->SetArea (area); // 直接设置接口的区域
    }
}

/**
 * 获取OSPF应用的区域ID
 * @return 返回应用的区域ID
 */
uint32_t
OspfApp::GetArea ()
{
  return m_areaId; // 返回区域ID
}

/**
 * 获取指定接口的区域ID
 * @param ifIndex - 接口索引
 * @return 返回接口的区域ID
 */
uint32_t
OspfApp::GetInterfaceArea (uint32_t ifIndex) const
{
  if (ifIndex < m_ospfInterfaces.size () && m_ospfInterfaces[ifIndex] != nullptr) // 如果接口存在
    {
      return m_ospfInterfaces[ifIndex]->GetArea (); // 返回接口的区域ID
    }
  auto areaIt = m_interfaceAreaOverrides.find (ifIndex); // 查找接口区域覆盖
  if (areaIt != m_interfaceAreaOverrides.end ()) // 如果找到覆盖设置
    {
      return areaIt->second; // 返回覆盖的区域ID
    }
  return m_areaId; // 返回默认区域ID
}

/**
 * 获取所有连接的区域ID集合
 * @return 返回包含所有连接区域ID的集合
 */
std::set<uint32_t>
OspfApp::GetAttachedAreas () const
{
  std::set<uint32_t> attached; // 存储连接的区域ID
  for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex) // 遍历所有接口（跳过回环）
    {
      if (!IsInterfaceParticipating (ifIndex))
        {
          continue;
        }
      if (m_ospfInterfaces[ifIndex] == nullptr) // 如果接口不存在
        {
          continue; // 跳过
        }
      if (ifIndex >= m_boundDevices.GetN () || m_boundDevices.Get (ifIndex) == nullptr) // 如果设备不存在
        {
          continue; // 跳过
        }
      // 仅统计真正连接到链路的接口（例如点到点链路两端之一）
      Ptr<Channel> channel = m_boundDevices.Get (ifIndex)->GetChannel ();
      if (channel == nullptr || channel->GetNDevices () < 2)
        {
          continue; // 跳过未接入链路或孤立接口
        }
      attached.insert (m_ospfInterfaces[ifIndex]->GetArea ()); // 插入接口的区域ID
    }
  return attached; // 返回连接的区域ID集合
}

/**
 * 检查当前节点是否为区域边界路由器(ABR)
 * ABR是连接多个区域的路由器
 * @return 如果是ABR返回true，否则返回false
 */
bool
OspfApp::IsAbr () const
{
  // 规则1：连接多个本地区域的节点是 ABR。
  if (GetAttachedAreas ().size () > 1)
    {
      return true;
    }

  // 规则2：位于跨区域相邻链路边界（对端接口区域ID与本地接口区域不同）的节点也是 ABR。
  auto findPeerOspfApp = [] (Ptr<Node> node) -> Ptr<OspfApp> {
    if (node == nullptr)
      {
        return nullptr;
      }
    for (uint32_t i = 0; i < node->GetNApplications (); ++i)
      {
        auto app = DynamicCast<OspfApp> (node->GetApplication (i));
        if (app != nullptr)
          {
            return app;
          }
      }
    return nullptr;
  };

  for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
    {
      if (!IsInterfaceParticipating (ifIndex))
        {
          continue;
        }
      if (m_ospfInterfaces[ifIndex] == nullptr || ifIndex >= m_boundDevices.GetN () ||
          m_boundDevices.Get (ifIndex) == nullptr)
        {
          continue;
        }
      const uint32_t localArea = m_ospfInterfaces[ifIndex]->GetArea ();
      Ptr<NetDevice> localDevice = m_boundDevices.Get (ifIndex);
      Ptr<Channel> channel = localDevice->GetChannel ();
      if (channel == nullptr)
        {
          continue;
        }
      for (uint32_t j = 0; j < channel->GetNDevices (); ++j)
        {
          Ptr<NetDevice> peerDevice = channel->GetDevice (j);
          if (peerDevice == nullptr || peerDevice == localDevice)
            {
              continue;
            }
          Ptr<OspfApp> peerApp = findPeerOspfApp (peerDevice->GetNode ());
          if (peerApp == nullptr)
            {
              continue;
            }
          const uint32_t peerArea = peerApp->GetInterfaceArea (peerDevice->GetIfIndex ());
          if (peerArea != localArea)
            {
              return true;
            }
        }
    }
  return false;
}

/**
 * 设置区域领导者标志
 * @param isLeader - 是否为区域领导者
 */
void
OspfApp::SetAreaLeader (bool isLeader)
{
  m_isAreaLeader = isLeader; // 设置区域领导者标志
}

/**
 * 设置是否执行初始化
 * @param doInitialize - 是否执行初始化
 */
void
OspfApp::SetDoInitialize (bool doInitialize)
{
  m_doInitialize = doInitialize; // 设置初始化标志
}

/**
 * 获取区域掩码
 * @return 返回区域掩码
 */
Ipv4Mask
OspfApp::GetAreaMask ()
{
  return m_areaMask; // 返回区域掩码
}

/**
 * 设置所有接口的度量值
 * @param metrices - 度量值向量，每个元素对应一个接口的度量值
 */
void
OspfApp::SetMetrices (std::vector<uint32_t> metrices)
{
  // 检查度量值数量是否与接口数量匹配
  if (metrices.size () != m_ospfInterfaces.size ())
    {
      NS_LOG_ERROR ("Ignoring SetMetrices: expected " << m_ospfInterfaces.size () << " entries, got "
                                                      << metrices.size ()); // 记录错误日志
      return; // 返回，不执行设置
    }
  for (uint32_t i = 0; i < m_ospfInterfaces.size (); i++) // 遍历所有接口
    {
      m_ospfInterfaces[i]->SetMetric (metrices[i]); // 为每个接口设置对应的度量值
    }
}

/**
 * 获取指定接口的度量值
 * @param ifIndex - 接口索引
 * @return 返回接口的度量值，如果接口无效则返回0
 */
uint32_t
OspfApp::GetMetric (uint32_t ifIndex)
{
  // 检查接口索引是否超出范围或接口是否为空
  if (ifIndex >= m_ospfInterfaces.size () || m_ospfInterfaces[ifIndex] == nullptr)
    {
      NS_LOG_WARN ("GetMetric called with invalid ifIndex: " << ifIndex); // 记录警告日志
      return 0; // 返回0表示无效度量值
    }
  return m_ospfInterfaces[ifIndex]->GetMetric (); // 返回接口的度量值
}

OspfApp::OspfDebugSnapshot
OspfApp::GetDebugSnapshot () const
{
  OspfDebugSnapshot snapshot;
  snapshot.nodeId = GetNode () ? GetNode ()->GetId () : 0;
  snapshot.routerId = m_routerId.Get ();

#if NS3_OSPF_ENABLE_INTERNAL_PROBE
  uint64_t localMetricHash = Fnv1aSeed ();
  uint64_t neighborStateHash = Fnv1aSeed ();
  uint64_t liveRouterLinksHash = Fnv1aSeed ();
  uint64_t snapshotRouterLinksHash = Fnv1aSeed ();
#endif
  for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
    {
      Ptr<OspfInterface> ospfInterface = m_ospfInterfaces[ifIndex];
      if (ospfInterface == nullptr)
        {
          continue;
        }

      ++snapshot.interfaceCount;
      const bool interfaceActive = IsInterfaceParticipating (ifIndex) && ospfInterface->IsUp ();
      if (interfaceActive)
        {
          ++snapshot.activeInterfaceCount;
        }
      const auto interfaceSnapshot = ospfInterface->GetDebugSnapshot ();
      snapshot.neighborCount += interfaceSnapshot.neighborCount;
      snapshot.fullNeighborCount += interfaceSnapshot.fullNeighborCount;
      snapshot.nonFullNeighborCount += interfaceSnapshot.nonFullNeighborCount;
      snapshot.routerLinksFromLiveNeighborsCount += interfaceSnapshot.activeRouterLinkCount;
#if NS3_OSPF_ENABLE_INTERNAL_PROBE
      const auto snapshotLinks = ospfInterface->GetLastFullRouterLinks ();
      snapshot.routerLinksFromSnapshotCount += snapshotLinks.size ();
      Fnv1aMix (neighborStateHash, ifIndex);
      Fnv1aMix (neighborStateHash, interfaceSnapshot.neighborStateHash);
      Fnv1aMix (neighborStateHash, ospfInterface->GetArea ());
      Fnv1aMix (neighborStateHash, ospfInterface->GetMetric ());
      Fnv1aMix (liveRouterLinksHash, ifIndex);
      Fnv1aMix (liveRouterLinksHash, interfaceSnapshot.activeRouterLinkHash);
      for (const auto& link : snapshotLinks)
        {
          Fnv1aMix (snapshotRouterLinksHash, ifIndex);
          Fnv1aMix (snapshotRouterLinksHash, link.m_linkId);
          Fnv1aMix (snapshotRouterLinksHash, link.m_linkData);
          Fnv1aMix (snapshotRouterLinksHash, link.m_type);
          Fnv1aMix (snapshotRouterLinksHash, link.m_metric);
          Fnv1aMix (snapshotRouterLinksHash, ospfInterface->GetArea ());
          Fnv1aMix (snapshotRouterLinksHash, ospfInterface->GetMetric ());
        }
#endif
      if (!IsInterfaceParticipating (ifIndex))
        {
          continue;
        }
#if NS3_OSPF_ENABLE_INTERNAL_PROBE
      Fnv1aMix (localMetricHash, ifIndex);
      Fnv1aMix (localMetricHash, ospfInterface->GetMetric ());
#endif
      for (auto neighbor : ospfInterface->GetNeighbors ())
        {
          if (neighbor == nullptr || neighbor->GetState () < OspfNeighbor::Full)
            {
              continue;
            }
#if NS3_OSPF_ENABLE_INTERNAL_PROBE
          ++snapshot.localMetricNeighborCount;
          Fnv1aMix (localMetricHash, neighbor->GetRouterId ().Get ());
          Fnv1aMix (localMetricHash, neighbor->GetIpAddress ().Get ());
          Fnv1aMix (localMetricHash, neighbor->GetArea ());
#endif
        }
    }

    // Always compute localMetricHash for live metric probe
    uint64_t localMetricHash = Fnv1aSeed ();
    for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
    {
        Ptr<OspfInterface> ospfInterface = m_ospfInterfaces[ifIndex];
        if (ospfInterface == nullptr || !IsInterfaceParticipating (ifIndex))
        {
            continue;
        }
        Fnv1aMix (localMetricHash, ifIndex);
        Fnv1aMix (localMetricHash, ospfInterface->GetMetric ());
    }
    snapshot.localMetricHash = localMetricHash;

#if NS3_OSPF_ENABLE_INTERNAL_PROBE
  snapshot.localMetricHash = localMetricHash;
  snapshot.neighborStateHash = neighborStateHash;
  snapshot.liveRouterLinksHash = liveRouterLinksHash;
  snapshot.snapshotRouterLinksHash = snapshotRouterLinksHash;
  snapshot.interfacesUsingSnapshotFallbackCount = m_debugLastInterfacesUsingSnapshotFallbackCount;
  snapshot.usedSnapshotRouterLinksCount = m_debugLastUsedSnapshotRouterLinksCount;
  snapshot.usedLiveRouterLinksCount = m_debugLastUsedLiveRouterLinksCount;
#endif

  auto localLsaIt = m_routerLsdb.find (m_routerId.Get ());
  if (localLsaIt != m_routerLsdb.end () && localLsaIt->second.second != nullptr)
    {
      snapshot.localLsaLinkCount = localLsaIt->second.second->GetNLink ();
#if NS3_OSPF_ENABLE_INTERNAL_PROBE
      uint64_t localLsaHash = Fnv1aSeed ();
      Fnv1aMix (localLsaHash, localLsaIt->second.first.GetSeqNum ());
      Fnv1aMix (localLsaHash, localLsaIt->second.first.GetLength ());
      HashRouterLsaLinks (localLsaHash, localLsaIt->second.second);
      snapshot.localLsaHash = localLsaHash;
#endif
    }
  const RouterLsaLinkDebugStats routerLsaStats =
      ComputeLocalRouterLsaLinkDebugStats (m_routerId.Get (), m_routerLsdb);
  snapshot.routerLsaLinkCount = routerLsaStats.linkCount;
  snapshot.routerLsaType1LinkCount = routerLsaStats.type1LinkCount;
  snapshot.routerLsaTypeOtherLinkCount = routerLsaStats.typeOtherLinkCount;
  snapshot.routerLsaType1ResolvableLinkCount = routerLsaStats.type1ResolvableLinkCount;
  snapshot.routerLsaType1UnresolvedLinkCount = routerLsaStats.type1UnresolvedLinkCount;
  snapshot.routerLsaSkippedByAreaCount = routerLsaStats.skippedByAreaCount;

  // Always compute per-layer hashes for live metric probe
  snapshot.routerLsaType1MetricHash = routerLsaStats.type1MetricHash;

  uint64_t lsdbHash = Fnv1aSeed ();
  for (const auto& [routerId, lsaEntry] : m_routerLsdb)
    {
      Fnv1aMix (lsdbHash, routerId);
      Fnv1aMix (lsdbHash, lsaEntry.first.GetSeqNum ());
      Fnv1aMix (lsdbHash, lsaEntry.first.GetLength ());
      HashRouterLsaLinks (lsdbHash, lsaEntry.second);
    }
  snapshot.lsdbHash = lsdbHash;

  snapshot.l1DistanceMetricHash = Fnv1aSeed ();
  for (const auto& [dstRouterId, distance] : m_debugLastL1Distance)
    {
      Fnv1aMix (snapshot.l1DistanceMetricHash, dstRouterId);
      Fnv1aMix (snapshot.l1DistanceMetricHash, distance);
    }

  snapshot.routingHash = HashRoutingTable (m_routing, nullptr, nullptr, nullptr);

#if NS3_OSPF_ENABLE_INTERNAL_PROBE
  snapshot.routerLsaType1LinkHash = routerLsaStats.type1LinkHash;
  snapshot.routerLsaType1MetricHash = routerLsaStats.type1MetricHash;
  snapshot.spfCandidateEdgeHash = routerLsaStats.spfCandidateEdgeHash;

  snapshot.lsdbRouterCount = m_routerLsdb.size ();
  uint64_t lsdbHash = Fnv1aSeed ();
  for (const auto& [routerId, lsaEntry] : m_routerLsdb)
    {
      Fnv1aMix (lsdbHash, routerId);
      Fnv1aMix (lsdbHash, lsaEntry.first.GetSeqNum ());
      Fnv1aMix (lsdbHash, lsaEntry.first.GetLength ());
      HashRouterLsaLinks (lsdbHash, lsaEntry.second);
    }
  snapshot.lsdbHash = lsdbHash;

  snapshot.l1SpfNodeCount = m_l1NextHop.size ();
  snapshot.l2SpfNodeCount = m_l2NextHop.size ();
  snapshot.l1SpfHash = HashL1NextHops (m_l1NextHop);
  snapshot.l1DistanceCount = m_debugLastL1Distance.size ();
  snapshot.l1DistanceHash = Fnv1aSeed ();
  snapshot.l1NextHopOnlyHash = Fnv1aSeed ();
  snapshot.l1DistanceMetricHash = Fnv1aSeed ();
  snapshot.l1DistanceMetricSum = 0;
  snapshot.l1DistanceMetricMin = 0;
  snapshot.l1DistanceMetricMax = 0;
  uint32_t l1DistanceMin = std::numeric_limits<uint32_t>::max ();
  uint32_t l1DistanceMax = 0;
  uint64_t l1DistanceSum = 0;
  for (const auto& [dstRouterId, distance] : m_debugLastL1Distance)
    {
      uint32_t nextHopRouterId = 0;
      auto nextHopIt = m_debugLastL1NextHop.find (dstRouterId);
      if (nextHopIt != m_debugLastL1NextHop.end ())
        {
          nextHopRouterId = nextHopIt->second;
        }
      Fnv1aMix (snapshot.l1DistanceHash, dstRouterId);
      Fnv1aMix (snapshot.l1DistanceHash, distance);
      Fnv1aMix (snapshot.l1DistanceHash, nextHopRouterId);
      Fnv1aMix (snapshot.l1NextHopOnlyHash, dstRouterId);
      Fnv1aMix (snapshot.l1NextHopOnlyHash, nextHopRouterId);
      Fnv1aMix (snapshot.l1DistanceMetricHash, dstRouterId);
      Fnv1aMix (snapshot.l1DistanceMetricHash, distance);
      l1DistanceSum += distance;
      l1DistanceMin = std::min (l1DistanceMin, distance);
      l1DistanceMax = std::max (l1DistanceMax, distance);
    }
  if (!m_debugLastL1Distance.empty ())
    {
      snapshot.l1DistanceMetricSum = static_cast<uint32_t> (
          std::min<uint64_t> (l1DistanceSum, std::numeric_limits<uint32_t>::max ()));
      snapshot.l1DistanceMetricMin = l1DistanceMin;
      snapshot.l1DistanceMetricMax = l1DistanceMax;
    }
  snapshot.spfCandidateEdgeMetricHash = Fnv1aSeed ();
  snapshot.spfCandidateEdgeMetricSum = 0;
  snapshot.spfCandidateEdgeMetricMin = 0;
  snapshot.spfCandidateEdgeMetricMax = 0;
  uint64_t spfEdgeMetricSum = 0;
  uint32_t spfEdgeMetricMin = std::numeric_limits<uint32_t>::max ();
  uint32_t spfEdgeMetricMax = 0;
  for (const auto& [srcRouterId, dstRouterId, metric] : m_debugLastSpfCandidateEdges)
    {
      Fnv1aMix (snapshot.spfCandidateEdgeMetricHash, srcRouterId);
      Fnv1aMix (snapshot.spfCandidateEdgeMetricHash, dstRouterId);
      Fnv1aMix (snapshot.spfCandidateEdgeMetricHash, metric);
      spfEdgeMetricSum += metric;
      spfEdgeMetricMin = std::min (spfEdgeMetricMin, metric);
      spfEdgeMetricMax = std::max (spfEdgeMetricMax, metric);
    }
  if (!m_debugLastSpfCandidateEdges.empty ())
    {
      snapshot.spfCandidateEdgeMetricSum = static_cast<uint32_t> (
          std::min<uint64_t> (spfEdgeMetricSum, std::numeric_limits<uint32_t>::max ()));
      snapshot.spfCandidateEdgeMetricMin = spfEdgeMetricMin;
      snapshot.spfCandidateEdgeMetricMax = spfEdgeMetricMax;
    }
  snapshot.l2SpfHash = HashL2NextHops (m_l2NextHop);

  if (m_routing != nullptr)
    {
      snapshot.routingEntryCount = m_routing->GetNRoutes ();
      snapshot.exportedRouteCount = snapshot.routingEntryCount;
    }
  snapshot.routingHash = HashRoutingTable (m_routing,
                                           &snapshot.routingMetricSum,
                                           &snapshot.routingMetricMin,
                                           &snapshot.routingMetricMax);
  snapshot.exportedRouteHash = snapshot.routingHash;
  snapshot.updateRoutingCallCount = m_debugUpdateRoutingCallCount;
  snapshot.updateL1SpfCallCount = m_debugUpdateL1SpfCallCount;
  snapshot.updateL2SpfCallCount = m_debugUpdateL2SpfCallCount;
  snapshot.lastL1SpfConsideredLinks = m_debugLastL1SpfConsideredLinks;
  snapshot.lastL1SpfUsedLinks = m_debugLastL1SpfUsedLinks;
  snapshot.lastL1SpfSkippedNonType1 = m_debugLastL1SpfSkippedNonType1;
  snapshot.lastL1SpfSkippedUnresolvedLinkId = m_debugLastL1SpfSkippedUnresolvedLinkId;
  snapshot.lastL1SpfSkippedAreaMismatch = m_debugLastL1SpfSkippedAreaMismatch;
  snapshot.lastL1SpfSkippedOther = m_debugLastL1SpfSkippedOther;
#endif

  return snapshot;
}

bool
OspfApp::DumpRoutingDebug (const std::filesystem::path& path, const std::string& tag) const
{
#if !NS3_OSPF_ENABLE_INTERNAL_PROBE
  (void)path;
  (void)tag;
  return false;
#else
  try
    {
      const auto parent = path.parent_path ();
      if (!parent.empty ())
        {
          std::filesystem::create_directories (parent);
        }
      std::ofstream out (path, std::ios::out | std::ios::app);
      if (!out.is_open ())
        {
          std::cerr << "[OspfRoutingDebug] failed to open output file: " << path << std::endl;
          return false;
        }

      const OspfDebugSnapshot snapshot = GetDebugSnapshot ();
      out << "[OspfRoutingDebug]\n"
          << "tag=" << tag << "\n"
          << "timeSeconds=" << Simulator::Now ().GetSeconds () << "\n"
          << "nodeId=" << snapshot.nodeId << "\n"
          << "routerId=" << snapshot.routerId << "\n"
          << "updateRoutingCallCount=" << snapshot.updateRoutingCallCount << "\n"
          << "updateL1SpfCallCount=" << snapshot.updateL1SpfCallCount << "\n"
          << "updateL2SpfCallCount=" << snapshot.updateL2SpfCallCount << "\n"
          << "localMetricHash=" << snapshot.localMetricHash << "\n"
          << "localLsaHash=" << snapshot.localLsaHash << "\n"
          << "lsdbHash=" << snapshot.lsdbHash << "\n"
          << "l1SpfHash=" << snapshot.l1SpfHash << "\n"
          << "l1DistanceCount=" << snapshot.l1DistanceCount << "\n"
          << "l1DistanceHash=" << snapshot.l1DistanceHash << "\n"
          << "l1NextHopOnlyHash=" << snapshot.l1NextHopOnlyHash << "\n"
          << "l1DistanceMetricHash=" << snapshot.l1DistanceMetricHash << "\n"
          << "l1DistanceMetricSum=" << snapshot.l1DistanceMetricSum << "\n"
          << "l1DistanceMetricMin=" << snapshot.l1DistanceMetricMin << "\n"
          << "l1DistanceMetricMax=" << snapshot.l1DistanceMetricMax << "\n"
          << "l2SpfHash=" << snapshot.l2SpfHash << "\n"
          << "routingHash=" << snapshot.routingHash << "\n"
          << "exportedRouteHash=" << snapshot.exportedRouteHash << "\n"
          << "routingEntryCount=" << snapshot.routingEntryCount << "\n"
          << "exportedRouteCount=" << snapshot.exportedRouteCount << "\n"
          << "routerLsaLinkCount=" << snapshot.routerLsaLinkCount << "\n"
          << "routerLsaType1LinkCount=" << snapshot.routerLsaType1LinkCount << "\n"
          << "routerLsaTypeOtherLinkCount=" << snapshot.routerLsaTypeOtherLinkCount << "\n"
          << "routerLsaType1ResolvableLinkCount="
          << snapshot.routerLsaType1ResolvableLinkCount << "\n"
          << "routerLsaType1UnresolvedLinkCount="
          << snapshot.routerLsaType1UnresolvedLinkCount << "\n"
          << "routerLsaType1LinkHash=" << snapshot.routerLsaType1LinkHash << "\n"
          << "routerLsaType1MetricHash=" << snapshot.routerLsaType1MetricHash << "\n"
          << "spfCandidateEdgeHash=" << snapshot.spfCandidateEdgeHash << "\n"
          << "spfCandidateEdgeMetricHash=" << snapshot.spfCandidateEdgeMetricHash << "\n"
          << "spfCandidateEdgeMetricSum=" << snapshot.spfCandidateEdgeMetricSum << "\n"
          << "spfCandidateEdgeMetricMin=" << snapshot.spfCandidateEdgeMetricMin << "\n"
          << "spfCandidateEdgeMetricMax=" << snapshot.spfCandidateEdgeMetricMax << "\n"
          << "lastL1SpfConsideredLinks=" << snapshot.lastL1SpfConsideredLinks << "\n"
          << "lastL1SpfUsedLinks=" << snapshot.lastL1SpfUsedLinks << "\n"
          << "lastL1SpfSkippedNonType1=" << snapshot.lastL1SpfSkippedNonType1 << "\n"
          << "lastL1SpfSkippedUnresolvedLinkId="
          << snapshot.lastL1SpfSkippedUnresolvedLinkId << "\n"
          << "lastL1SpfSkippedAreaMismatch=" << snapshot.lastL1SpfSkippedAreaMismatch << "\n"
          << "lastL1SpfSkippedOther=" << snapshot.lastL1SpfSkippedOther << "\n"
          << "routingMetricSum=" << snapshot.routingMetricSum << "\n"
          << "routingMetricMin=" << snapshot.routingMetricMin << "\n"
          << "routingMetricMax=" << snapshot.routingMetricMax << "\n"
          << "----\n"
          << "[ExportedRoutes]\n";

      for (const auto& route : ExportRoutes ())
        {
          out << "dest=" << route.dest
              << " mask=" << route.mask
              << " gateway=" << route.gateway
              << " interfaceIndex=" << route.interfaceIndex
              << " metric=" << route.metric
              << " isHost=" << (route.isHost ? "true" : "false")
              << " isGateway=" << (route.isGateway ? "true" : "false") << "\n";
        }

      out << "----\n"
          << "[InternalRouting]\n";
      if (m_routing != nullptr)
        {
          for (uint32_t i = 0; i < m_routing->GetNRoutes (); ++i)
            {
              const auto route = m_routing->GetRoute (i);
              const bool isHost = route.IsHost ();
              const Ipv4Address dest = isHost ? route.GetDest () : route.GetDestNetwork ();
              const Ipv4Mask mask = isHost ? Ipv4Mask::GetOnes () : route.GetDestNetworkMask ();
              out << "index=" << i
                  << " dest=" << dest
                  << " mask=" << mask
                  << " gateway=" << route.GetGateway ()
                  << " interfaceIndex=" << route.GetInterface ()
                  << " metric=" << m_routing->GetMetric (i)
                  << " isHost=" << (isHost ? "true" : "false")
                  << " isGateway=" << (route.IsGateway () ? "true" : "false") << "\n";
            }
        }

      out << "----\n"
          << "[L1Spf]\n";
      uint32_t l1Emitted = 0;
      for (const auto& [dstRouterId, distance] : m_debugLastL1Distance)
        {
          if (l1Emitted >= 100)
            {
              break;
            }
          uint32_t parentRouterId = 0;
          auto parentIt = m_debugLastL1Parent.find (dstRouterId);
          if (parentIt != m_debugLastL1Parent.end ())
            {
              parentRouterId = parentIt->second;
            }
          uint32_t nextHopRouterId = 0;
          auto nextHopRouterIt = m_debugLastL1NextHop.find (dstRouterId);
          if (nextHopRouterIt != m_debugLastL1NextHop.end ())
            {
              nextHopRouterId = nextHopRouterIt->second;
            }
          uint32_t nextHopIfIndex = 0;
          Ipv4Address nextHopIp = Ipv4Address::GetZero ();
          auto l1NextHopIt = m_l1NextHop.find (dstRouterId);
          if (l1NextHopIt != m_l1NextHop.end ())
            {
              nextHopIfIndex = l1NextHopIt->second.ifIndex;
              nextHopIp = l1NextHopIt->second.ipAddress;
            }
          out << "dstRouterId=" << dstRouterId
              << " dstRouterIdAsIpv4=" << Ipv4Address (dstRouterId)
              << " distance=" << distance
              << " parentRouterId=" << parentRouterId
              << " parentRouterIdAsIpv4=" << Ipv4Address (parentRouterId)
              << " nextHopRouterId=" << nextHopRouterId
              << " nextHopRouterIdAsIpv4=" << Ipv4Address (nextHopRouterId)
              << " nextHopIfIndex=" << nextHopIfIndex
              << " nextHopIp=" << nextHopIp << "\n";
          ++l1Emitted;
        }
      out << "l1EntriesTruncated=" << (m_debugLastL1Distance.size () > l1Emitted ? "true" : "false")
          << " l1EntriesPrinted=" << l1Emitted
          << " l1EntriesTotal=" << m_debugLastL1Distance.size () << "\n";

      out << "----\n"
          << "[SpfCandidateEdges]\n";
      std::set<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> liveLinks;
      std::set<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> snapshotLinks;
      for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
        {
          if (m_ospfInterfaces[ifIndex] == nullptr)
            {
              continue;
            }
          for (const auto& link : m_ospfInterfaces[ifIndex]->GetLiveRouterLinks ())
            {
              liveLinks.emplace (link.m_linkId, link.m_linkData,
                                 static_cast<uint32_t> (link.m_type), link.m_metric);
            }
          for (const auto& link : m_ospfInterfaces[ifIndex]->GetLastFullRouterLinks ())
            {
              snapshotLinks.emplace (link.m_linkId, link.m_linkData,
                                     static_cast<uint32_t> (link.m_type), link.m_metric);
            }
        }
      uint32_t spfEdgesPrinted = 0;
      for (const auto& [srcRouterId, dstRouterId, metric] : m_debugLastSpfCandidateEdges)
        {
          if (spfEdgesPrinted >= 100)
            {
              break;
            }
          bool fromSnapshot = false;
          if (srcRouterId == m_routerId.Get ())
            {
              bool matchedLive = false;
              for (const auto& liveLink : liveLinks)
                {
                  if (std::get<0> (liveLink) == dstRouterId && std::get<2> (liveLink) == 1 &&
                      std::get<3> (liveLink) == metric)
                    {
                      matchedLive = true;
                      break;
                    }
                }
              if (!matchedLive)
                {
                  for (const auto& snapshotLink : snapshotLinks)
                    {
                      if (std::get<0> (snapshotLink) == dstRouterId && std::get<2> (snapshotLink) == 1 &&
                          std::get<3> (snapshotLink) == metric)
                        {
                          fromSnapshot = true;
                          break;
                        }
                    }
                }
            }
          out << "srcRouterId=" << srcRouterId
              << " srcRouterIdAsIpv4=" << Ipv4Address (srcRouterId)
              << " dstRouterId=" << dstRouterId
              << " dstRouterIdAsIpv4=" << Ipv4Address (dstRouterId)
              << " metric=" << metric
              << " fromSnapshot=" << (fromSnapshot ? "true" : "false")
              << " resolvable=true"
              << " usedBySpf=true\n";
          ++spfEdgesPrinted;
        }
      out << "spfCandidateEdgesTruncated="
          << (m_debugLastSpfCandidateEdges.size () > spfEdgesPrinted ? "true" : "false")
          << " spfCandidateEdgesPrinted=" << spfEdgesPrinted
          << " spfCandidateEdgesTotal=" << m_debugLastSpfCandidateEdges.size () << "\n";

      out << "----\n"
          << "[L2Spf]\n";
      std::vector<std::tuple<uint32_t, uint32_t, uint32_t>> l2Entries;
      l2Entries.reserve (m_l2NextHop.size ());
      for (const auto& [areaId, nextHop] : m_l2NextHop)
        {
          l2Entries.emplace_back (areaId, nextHop.first, nextHop.second);
        }
      std::sort (l2Entries.begin (), l2Entries.end ());
      for (const auto& [areaId, firstHopArea, cost] : l2Entries)
        {
          out << "targetArea=" << areaId
              << " firstHopArea=" << firstHopArea
              << " cost=" << cost << "\n";
        }
      out << "\n";
      return true;
    }
  catch (const std::exception& e)
    {
      std::cerr << "[OspfRoutingDebug] failed to write " << path << ": " << e.what () << std::endl;
      return false;
    }
#endif
}

bool
OspfApp::DumpRouterLsaLinkDebug (const std::string& path,
                                 const std::string& tag,
                                 uint32_t maxLsdbRouters) const
{
#if !NS3_OSPF_ENABLE_INTERNAL_PROBE
  (void)path;
  (void)tag;
  (void)maxLsdbRouters;
  return false;
#else
  try
    {
      const std::filesystem::path outputPath (path);
      const auto parent = outputPath.parent_path ();
      if (!parent.empty ())
        {
          std::filesystem::create_directories (parent);
        }
      std::ofstream out (outputPath, std::ios::out | std::ios::app);
      if (!out.is_open ())
        {
          std::cerr << "[OspfRouterLsaLinkDebug] failed to open output file: " << outputPath
                    << std::endl;
          return false;
        }

      const OspfDebugSnapshot snapshot = GetDebugSnapshot ();
      out << "[OspfRouterLsaLinkDebug]\n"
          << "tag=" << tag << "\n"
          << "timeSeconds=" << Simulator::Now ().GetSeconds () << "\n"
          << "nodeId=" << snapshot.nodeId << "\n"
          << "routerId=" << snapshot.routerId << "\n"
          << "routerIdAsIpv4=" << Ipv4Address (snapshot.routerId) << "\n"
          << "routerLsaLinkCount=" << snapshot.routerLsaLinkCount << "\n"
          << "routerLsaType1LinkCount=" << snapshot.routerLsaType1LinkCount << "\n"
          << "routerLsaTypeOtherLinkCount=" << snapshot.routerLsaTypeOtherLinkCount << "\n"
          << "routerLsaType1ResolvableLinkCount="
          << snapshot.routerLsaType1ResolvableLinkCount << "\n"
          << "routerLsaType1UnresolvedLinkCount="
          << snapshot.routerLsaType1UnresolvedLinkCount << "\n"
          << "routerLsaType1MetricHash=" << snapshot.routerLsaType1MetricHash << "\n"
          << "spfCandidateEdgeHash=" << snapshot.spfCandidateEdgeHash << "\n"
          << "spfCandidateEdgeMetricHash=" << snapshot.spfCandidateEdgeMetricHash << "\n"
          << "spfCandidateEdgeMetricSum=" << snapshot.spfCandidateEdgeMetricSum << "\n"
          << "spfCandidateEdgeMetricMin=" << snapshot.spfCandidateEdgeMetricMin << "\n"
          << "spfCandidateEdgeMetricMax=" << snapshot.spfCandidateEdgeMetricMax << "\n"
          << "lsdbRouterCount=" << snapshot.lsdbRouterCount << "\n"
          << "lastL1SpfConsideredLinks=" << snapshot.lastL1SpfConsideredLinks << "\n"
          << "lastL1SpfUsedLinks=" << snapshot.lastL1SpfUsedLinks << "\n"
          << "lastL1SpfSkippedNonType1=" << snapshot.lastL1SpfSkippedNonType1 << "\n"
          << "lastL1SpfSkippedUnresolvedLinkId="
          << snapshot.lastL1SpfSkippedUnresolvedLinkId << "\n"
          << "lastL1SpfSkippedAreaMismatch=" << snapshot.lastL1SpfSkippedAreaMismatch << "\n"
          << "lastL1SpfSkippedOther=" << snapshot.lastL1SpfSkippedOther << "\n"
          << "----\n"
          << "[LocalRouterLsaLinks]\n";

      auto localIt = m_routerLsdb.find (m_routerId.Get ());
      if (localIt != m_routerLsdb.end () && localIt->second.second != nullptr)
        {
          Ptr<RouterLsa> localLsa = localIt->second.second;
          for (uint32_t i = 0; i < localLsa->GetNLink (); ++i)
            {
              const auto link = localLsa->GetLink (i);
              const bool resolvable = link.m_type == 1 &&
                                      m_routerLsdb.find (link.m_linkId) != m_routerLsdb.end ();
              bool reciprocalResolvable = false;
              if (resolvable)
                {
                  Ptr<RouterLsa> remoteLsa = m_routerLsdb.at (link.m_linkId).second;
                  if (remoteLsa != nullptr)
                    {
                      for (uint32_t j = 0; j < remoteLsa->GetNLink (); ++j)
                        {
                          const auto remoteLink = remoteLsa->GetLink (j);
                          if (remoteLink.m_type == 1 && remoteLink.m_linkId == m_routerId.Get ())
                            {
                              reciprocalResolvable = true;
                              break;
                            }
                        }
                    }
                }

              Ipv4Address neighborIp = Ipv4Address::GetAny ();
              uint32_t neighborArea = 0;
              for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
                {
                  Ptr<OspfInterface> ospfInterface = m_ospfInterfaces[ifIndex];
                  if (ospfInterface == nullptr)
                    {
                      continue;
                    }
                  for (auto neighbor : ospfInterface->GetNeighbors ())
                    {
                      if (neighbor != nullptr && neighbor->GetRouterId ().Get () == link.m_linkId)
                        {
                          neighborIp = neighbor->GetIpAddress ();
                          neighborArea = neighbor->GetArea ();
                          break;
                        }
                    }
                  if (neighborIp != Ipv4Address::GetAny ())
                    {
                      break;
                    }
                }

              out << "index=" << i
                  << " type=" << static_cast<uint32_t> (link.m_type)
                  << " linkId=" << link.m_linkId
                  << " linkIdAsIpv4=" << Ipv4Address (link.m_linkId)
                  << " linkData=" << link.m_linkData
                  << " linkDataAsIpv4=" << Ipv4Address (link.m_linkData)
                  << " metric=" << link.m_metric
                  << " resolvableInLsdb=" << (resolvable ? "true" : "false")
                  << " reciprocalResolvable=" << (reciprocalResolvable ? "true" : "false")
                  << " neighborIpIfKnown=" << neighborIp
                  << " neighborAreaIfKnown=" << neighborArea
                  << " neighborNodeIdIfKnown=unknown\n";
            }
        }

      out << "----\n"
          << "[LsdbRouterIds]\n";
      uint32_t emittedRouters = 0;
      for (const auto& [routerId, lsaEntry] : m_routerLsdb)
        {
          if (emittedRouters >= maxLsdbRouters)
            {
              break;
            }
          uint32_t linkCount = 0;
          uint32_t type1Count = 0;
          if (lsaEntry.second != nullptr)
            {
              linkCount = lsaEntry.second->GetNLink ();
              for (uint32_t i = 0; i < lsaEntry.second->GetNLink (); ++i)
                {
                  if (lsaEntry.second->GetLink (i).m_type == 1)
                    {
                      ++type1Count;
                    }
                }
            }
          out << "routerId=" << routerId
              << " routerIdAsIpv4=" << Ipv4Address (routerId)
              << " lsaLinkCount=" << linkCount
              << " type1Count=" << type1Count << "\n";
          ++emittedRouters;
        }

      out << "----\n"
          << "[SpfCandidateEdges]\n";
      std::set<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> liveLinks;
      std::set<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> snapshotLinks;
      for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
        {
          if (m_ospfInterfaces[ifIndex] == nullptr)
            {
              continue;
            }
          for (const auto& link : m_ospfInterfaces[ifIndex]->GetLiveRouterLinks ())
            {
              liveLinks.emplace (link.m_linkId, link.m_linkData,
                                 static_cast<uint32_t> (link.m_type), link.m_metric);
            }
          for (const auto& link : m_ospfInterfaces[ifIndex]->GetLastFullRouterLinks ())
            {
              snapshotLinks.emplace (link.m_linkId, link.m_linkData,
                                     static_cast<uint32_t> (link.m_type), link.m_metric);
            }
        }
      uint32_t spfEdgesPrinted = 0;
      for (const auto& [srcRouterId, dstRouterId, metric] : m_debugLastSpfCandidateEdges)
        {
          if (spfEdgesPrinted >= 100)
            {
              break;
            }
          bool fromSnapshot = false;
          if (srcRouterId == m_routerId.Get ())
            {
              bool matchedLive = false;
              for (const auto& liveLink : liveLinks)
                {
                  if (std::get<0> (liveLink) == dstRouterId && std::get<2> (liveLink) == 1 &&
                      std::get<3> (liveLink) == metric)
                    {
                      matchedLive = true;
                      break;
                    }
                }
              if (!matchedLive)
                {
                  for (const auto& snapshotLink : snapshotLinks)
                    {
                      if (std::get<0> (snapshotLink) == dstRouterId && std::get<2> (snapshotLink) == 1 &&
                          std::get<3> (snapshotLink) == metric)
                        {
                          fromSnapshot = true;
                          break;
                        }
                    }
                }
            }
          out << "srcRouterId=" << srcRouterId
              << " srcRouterIdAsIpv4=" << Ipv4Address (srcRouterId)
              << " dstRouterId=" << dstRouterId
              << " dstRouterIdAsIpv4=" << Ipv4Address (dstRouterId)
              << " metric=" << metric
              << " fromSnapshot=" << (fromSnapshot ? "true" : "false")
              << " resolvable=true"
              << " usedBySpf=true\n";
          ++spfEdgesPrinted;
        }
      out << "spfCandidateEdgesTruncated="
          << (m_debugLastSpfCandidateEdges.size () > spfEdgesPrinted ? "true" : "false")
          << " spfCandidateEdgesPrinted=" << spfEdgesPrinted
          << " spfCandidateEdgesTotal=" << m_debugLastSpfCandidateEdges.size () << "\n";
      out << "\n";
      return true;
    }
  catch (const std::exception& e)
    {
      std::cerr << "[OspfRouterLsaLinkDebug] failed to write " << path << ": " << e.what ()
                << std::endl;
      return false;
    }
#endif
}

bool
OspfApp::DumpNeighborDebug (const std::string& path, const std::string& tag) const
{
  try
    {
      const std::filesystem::path outputPath (path);
      const auto parent = outputPath.parent_path ();
      if (!parent.empty ())
        {
          std::filesystem::create_directories (parent);
        }
      std::ofstream out (outputPath, std::ios::out | std::ios::app);
      if (!out.is_open ())
        {
          std::cerr << "[OspfNeighborDebug] failed to open output file: " << outputPath << std::endl;
          return false;
        }

      const OspfDebugSnapshot snapshot = GetDebugSnapshot ();
      out << "[OspfNeighborDebug]\n"
          << "tag=" << tag << "\n"
          << "timeSeconds=" << Simulator::Now ().GetSeconds () << "\n"
          << "nodeId=" << snapshot.nodeId << "\n"
          << "routerId=" << snapshot.routerId << "\n"
          << "interfaceCount=" << snapshot.interfaceCount << "\n"
          << "activeInterfaceCount=" << snapshot.activeInterfaceCount << "\n"
          << "neighborCount=" << snapshot.neighborCount << "\n"
          << "fullNeighborCount=" << snapshot.fullNeighborCount << "\n"
          << "nonFullNeighborCount=" << snapshot.nonFullNeighborCount << "\n"
          << "routerLinksFromLiveNeighborsCount=" << snapshot.routerLinksFromLiveNeighborsCount << "\n"
          << "routerLinksFromSnapshotCount=" << snapshot.routerLinksFromSnapshotCount << "\n"
#if NS3_OSPF_ENABLE_INTERNAL_PROBE
          << "neighborStateHash=" << snapshot.neighborStateHash << "\n"
          << "liveRouterLinksHash=" << snapshot.liveRouterLinksHash << "\n"
          << "snapshotRouterLinksHash=" << snapshot.snapshotRouterLinksHash << "\n"
#endif
          << "----\n"
          << "[Interfaces]\n";

      for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
        {
          Ptr<OspfInterface> ospfIf = m_ospfInterfaces[ifIndex];
          if (ospfIf == nullptr)
            {
              continue;
            }
          const auto ifSnapshot = ospfIf->GetDebugSnapshot ();
          const auto snapshotLinks = ospfIf->GetLastFullRouterLinks ();
          out << "ifIndex=" << ifIndex
              << " areaId=" << ospfIf->GetArea ()
              << " active=" << ((IsInterfaceParticipating (ifIndex) && ospfIf->IsUp ()) ? "true" : "false")
              << " metric=" << ospfIf->GetMetric ()
              << " neighborCount=" << ifSnapshot.neighborCount
              << " fullNeighborCount=" << ifSnapshot.fullNeighborCount
              << " nonFullNeighborCount=" << ifSnapshot.nonFullNeighborCount
              << " activeRouterLinkCount=" << ifSnapshot.activeRouterLinkCount
              << " snapshotRouterLinkCount=" << snapshotLinks.size ()
              << " neighborStateHash=" << ifSnapshot.neighborStateHash
              << " activeRouterLinkHash=" << ifSnapshot.activeRouterLinkHash << "\n";
        }

      out << "----\n"
          << "[Neighbors]\n";
      for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
        {
          Ptr<OspfInterface> ospfIf = m_ospfInterfaces[ifIndex];
          if (ospfIf == nullptr)
            {
              continue;
            }
          for (const auto& neighbor : ospfIf->GetNeighbors ())
            {
              if (neighbor == nullptr)
                {
                  continue;
                }
              std::string lastHeard = "unknown";
              std::string deadTimerRemaining = "unknown";
              const Time now = Simulator::Now ();
              if (!neighbor->m_lastHelloReceived.IsZero () && now >= neighbor->m_lastHelloReceived)
                {
                  const Time elapsed = now - neighbor->m_lastHelloReceived;
                  const Time deadInterval = MilliSeconds (ospfIf->GetRouterDeadInterval ());
                  lastHeard = std::to_string (neighbor->m_lastHelloReceived.GetSeconds ());
                  if (elapsed < deadInterval)
                    {
                      const Time remaining = deadInterval - elapsed;
                      deadTimerRemaining = std::to_string (remaining.GetSeconds ());
                    }
                  else
                    {
                      deadTimerRemaining = "0";
                    }
                }
              out << "ifIndex=" << ifIndex
                  << " neighborRouterId=" << neighbor->GetRouterId ().Get ()
                  << " neighborRouterIdAsIpv4=" << neighbor->GetRouterId ()
                  << " neighborIp=" << neighbor->GetIpAddress ()
                  << " state=" << static_cast<uint32_t> (neighbor->GetState ())
                  << " stateName=" << NeighborStateToString (neighbor->GetState ())
                  << " deadTimerRemaining=" << deadTimerRemaining
                  << " lastHeard=" << lastHeard
                  << " areaId=" << neighbor->GetArea () << "\n";
            }
        }

      out << "----\n"
          << "[LiveRouterLinks]\n";
      for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
        {
          Ptr<OspfInterface> ospfIf = m_ospfInterfaces[ifIndex];
          if (ospfIf == nullptr)
            {
              continue;
            }
          const auto links = ospfIf->GetLiveRouterLinks ();
          for (const auto& link : links)
            {
              out << "ifIndex=" << ifIndex
                  << " linkId=" << link.m_linkId
                  << " linkIdAsIpv4=" << Ipv4Address (link.m_linkId)
                  << " linkData=" << link.m_linkData
                  << " linkDataAsIpv4=" << Ipv4Address (link.m_linkData)
                  << " type=" << static_cast<uint32_t> (link.m_type)
                  << " metric=" << link.m_metric << "\n";
            }
        }

      out << "----\n"
          << "[SnapshotRouterLinks]\n";
      for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
        {
          Ptr<OspfInterface> ospfIf = m_ospfInterfaces[ifIndex];
          if (ospfIf == nullptr)
            {
              continue;
            }
          const auto links = ospfIf->GetLastFullRouterLinks ();
          for (const auto& link : links)
            {
              out << "ifIndex=" << ifIndex
                  << " linkId=" << link.m_linkId
                  << " linkIdAsIpv4=" << Ipv4Address (link.m_linkId)
                  << " linkData=" << link.m_linkData
                  << " linkDataAsIpv4=" << Ipv4Address (link.m_linkData)
                  << " type=" << static_cast<uint32_t> (link.m_type)
                  << " metric=" << link.m_metric << "\n";
            }
        }
      out << "\n";
      return true;
    }
  catch (const std::exception& e)
    {
      std::cerr << "[OspfNeighborDebug] failed to write " << path << ": " << e.what () << std::endl;
      return false;
    }
}

bool
OspfApp::RefreshRoutesAfterMetricChange (bool allowNeighborSnapshotFallback)
{
#if !NS3_OSPF_ENABLE_INTERNAL_PROBE
  (void)allowNeighborSnapshotFallback;
  return false;
#else
  (void)allowNeighborSnapshotFallback;
  RecomputeRouterLsa ();
  RecomputeL1SummaryLsa ();
  RecomputeAreaLsa ();
  RecomputeL2SummaryLsa ();
  UpdateL1ShortestPath ();
  UpdateL2ShortestPath ();
  UpdateRouting ();
  return true;
#endif
}

bool
OspfApp::ForceRebuildRoutesAfterMetricChange (bool allowNeighborSnapshotFallback)
{
#if !NS3_OSPF_ENABLE_INTERNAL_PROBE
  (void)allowNeighborSnapshotFallback;
  return false;
#else
  (void)allowNeighborSnapshotFallback;
  m_updateL1ShortestPathTimeout.Remove ();
  m_updateL2ShortestPathTimeout.Remove ();
  return RefreshRoutesAfterMetricChange (false);
#endif
}

/**
 * \brief 安装OSPF应用并为所有节点设置接口度量值(初始化)
 * \param ospfAppHelper OSPF应用助手，用于在节点上安装OSPF应用
 * \param c 节点容器，包含所有需要安装OSPF应用和设置度量值的节点
 * \param metrics 邻接表形式的度量值，metrics[i]为节点i的邻接边集合，
 *                每条边格式为<neighborNodeId, metric>，无向链路应在双向都存在（对称）
 * \return 包含所有节点OSPF应用实例的ApplicationContainer
 * 
 * 该函数首先检查度量值矩阵大小是否与节点数量匹配，然后遍历所有节点，
 * 为每个节点安装OSPF应用，构建接口度量值向量，设置度量值和可达地址，
 * 最后返回包含所有OSPF应用实例的容器。
 */
ApplicationContainer OspfApp::SetAllNodesMetrices(
        OspfAppHelper& ospfAppHelper,  
        NodeContainer& c,            
        MetricsAdjList* metrics
) {
    ApplicationContainer ospfApp; // 用于存储所有节点的OSPF应用实例

    // 检查度量值邻接表大小是否与节点数量匹配
    if (metrics->size() != c.GetN()) {
        std::cerr << "Error: Metrics adjacency-list size (" << metrics->size()
                  << ") does not match node count (" << c.GetN() << ")" << std::endl;
        return ospfApp; // 返回空容器，避免后续越界
    }

    // Lambda函数：为指定应用和节点ID构建接口度量值向量
    auto buildInterfaceMetrics = [metrics] (Ptr<OspfApp> app, uint32_t nodeId) {
        std::vector<uint32_t> interfaceMetrics (app->m_ospfInterfaces.size (), 0); // 初始化接口度量值向量
        if (app->m_ospfInterfaces.empty ()) // 如果接口为空
        {
            return interfaceMetrics; // 返回空向量
        }
        if (nodeId >= metrics->size ()) // 如果节点ID超出度量值范围
        {
            NS_LOG_WARN ("Node id out of metrics range: " << nodeId); // 记录警告日志
            return interfaceMetrics; // 返回默认向量
        }

        interfaceMetrics[0] = LookupAdjMetric (metrics, nodeId, nodeId); // 回环接口度量值

        // 遍历所有接口（跳过回环接口）
        for (uint32_t ifIndex = 1; ifIndex < app->m_ospfInterfaces.size (); ifIndex++)
        {
            if (!app->IsInterfaceParticipating (ifIndex))
            {
                continue;
            }
            if (ifIndex >= app->m_boundDevices.GetN ()) // 如果接口索引超出设备范围
            {
                NS_LOG_WARN ("ifIndex " << ifIndex << " out of bound devices range for node "
                                         << nodeId); // 记录警告日志
                continue; // 跳过当前接口
            }

            Ptr<NetDevice> localDev = app->m_boundDevices.Get (ifIndex); // 获取本地设备
            if (localDev == nullptr || !localDev->IsPointToPoint ()) // 如果不是点对点连接
            {
                continue; // 跳过
            }

            Ptr<Channel> ch = localDev->GetChannel (); // 获取通道
            if (ch == nullptr) // 如果通道为空
            {
                continue; // 跳过
            }

            // 遍历通道上的所有设备
            for (uint32_t d = 0; d < ch->GetNDevices (); d++)
            {
                Ptr<NetDevice> remoteDev = ch->GetDevice (d); // 获取当前设备
                if (remoteDev == nullptr || remoteDev == localDev) // 如果是本地设备或空设备
                {
                    continue; // 跳过
                }

                Ptr<Node> remoteNode = remoteDev->GetNode (); // 获取远程节点
                if (remoteNode == nullptr) // 如果远程节点为空
                {
                    continue; // 跳过
                }

                uint32_t remoteId = remoteNode->GetId (); // 获取远程节点ID
                const uint32_t remoteIfIndex = remoteDev->GetIfIndex ();
                const uint32_t metric = LookupAdjMetric (metrics, nodeId, remoteId);
                if (metric == 0)
                {
                    Ptr<Ipv4> localIpv4 = app->GetNode ()->GetObject<Ipv4> ();
                    Ptr<Ipv4> remoteIpv4 = remoteNode->GetObject<Ipv4> ();
                    Ipv4Address localIp = Ipv4Address::GetAny ();
                    Ipv4Address remoteIp = Ipv4Address::GetAny ();
                    if (localIpv4 != nullptr && ifIndex < localIpv4->GetNInterfaces () &&
                        localIpv4->GetNAddresses (ifIndex) > 0)
                    {
                        localIp = localIpv4->GetAddress (ifIndex, 0).GetAddress ();
                    }
                    if (remoteIpv4 != nullptr && remoteIfIndex < remoteIpv4->GetNInterfaces () &&
                        remoteIpv4->GetNAddresses (remoteIfIndex) > 0)
                    {
                        remoteIp = remoteIpv4->GetAddress (remoteIfIndex, 0).GetAddress ();
                    }

                    NS_FATAL_ERROR (
                        "OSPF metric configuration error: physical p2p link has missing/zero metric. "
                        << "nodeId=" << nodeId << " ifIndex=" << ifIndex
                        << " localIp=" << localIp
                        << " remoteNodeId=" << remoteId
                        << " remoteIfIndex=" << remoteIfIndex
                        << " remoteIp=" << remoteIp
                        << " metric=" << metric
                        << ". Metrics for active physical links must be > 0.");
                }
                interfaceMetrics[ifIndex] = metric; // 查找并设置度量值
                break; // 找到远程设备后退出循环
            }
        }

        return interfaceMetrics; // 返回构建的接口度量值向量
    };

    // Lambda函数：从接口刷新可达前缀
    auto refreshReachablePrefixesFromInterfaces = [] (Ptr<OspfApp> app) {
        if (app == nullptr) // 如果应用为空
        {
            return; // 直接返回
        }

        Ptr<Ipv4> ipv4 = app->GetNode ()->GetObject<Ipv4> (); // 获取IPv4对象
        if (ipv4 == nullptr) // 如果IPv4对象为空
        {
            return; // 直接返回
        }

        std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> reachable; // 可达地址列表
        // 遍历所有绑定设备
        for (uint32_t ifIndex = 1; ifIndex < app->m_boundDevices.GetN (); ++ifIndex)
        {
            if (!app->IsInterfaceParticipating (ifIndex))
            {
                continue;
            }
            Ptr<NetDevice> dev = app->m_boundDevices.Get (ifIndex); // 获取当前设备
            if (dev == nullptr || !dev->IsPointToPoint ()) // 如果不是点对点连接
            {
                continue; // 跳过
            }
            if (!ipv4->IsUp (ifIndex)) // 如果接口未激活
            {
                continue; // 跳过
            }

            Ipv4InterfaceAddress ifAddr; // 接口地址
            if (!app->SelectPrimaryInterfaceAddress (ipv4, ifIndex, ifAddr)) // 如果无法选择主地址
            {
                continue; // 跳过
            }

            const auto addr = ifAddr.GetAddress (); // 获取地址
            const auto mask = ifAddr.GetMask (); // 获取掩码
            const auto dest = addr.CombineMask (mask); // 计算目标地址
            // 添加到可达地址列表
            reachable.emplace_back (
                ifIndex, dest.Get (), mask.Get (), addr.Get (), app->GetMetric (ifIndex));
        }

        app->SetReachableAddresses (std::move (reachable)); // 设置可达地址
    };

    
    // 遍历所有节点
    for (uint32_t i = 0; i < c.GetN(); i++) {
        // 安装OspfApp到单个节点，获取ApplicationContainer
        ApplicationContainer singleAppCtn = ospfAppHelper.Install(c.Get(i));
        // 从ApplicationContainer中获取OspfApp实例
        Ptr<OspfApp> app = DynamicCast<OspfApp>(singleAppCtn.Get(0));
        if (!app) {
            std::cerr << "Error: Failed to cast to OspfApp on node " << i << std::endl;
            continue; // 跳过当前节点，处理下一个节点
        }

        uint32_t nodeId = c.Get(i)->GetId (); // 获取节点ID
        std::vector<uint32_t> interfaceMetrics = buildInterfaceMetrics (app, nodeId); // 构建接口度量值

        // 安全调用SetMetrices设置接口度量值
        app->SetMetrices(interfaceMetrics);
        // 按接口覆盖刷新可达前缀，避免重复追加旧前缀
        refreshReachablePrefixesFromInterfaces (app);
        // 将当前节点的OSPF应用实例添加到容器中
        ospfApp.Add(app);

        // // 输出当前节点的接口度量值，用于调试
        // // 输出当前时间，用于调试
        // std::cout << "Time " << Simulator::Now().GetSeconds() << std::endl;

        // std::cout << "Node " << i << " interface metrics: ";
        // std::copy(interfaceMetrics.begin(), interfaceMetrics.end(), 
        //           std::ostream_iterator<uint32_t>(std::cout, " "));
        // std::cout << std::endl;

        // std::cout << "Node " << i << " interface metrics(OSPF): ";
        // for(uint32_t ifIndex = 0; ifIndex < app->m_ospfInterfaces.size(); ifIndex++) {
        //     std::cout << app->m_ospfInterfaces[ifIndex]->GetMetric() << " ";
        // }
        // std::cout << std::endl;
    }

    // 从接口配置可达前缀，这会触发LSA的重新计算和路由表的更新
    ospfAppHelper.ConfigureReachablePrefixesFromInterfaces (c);
    // 遍历所有节点，重新计算LSA和更新路由表
    // for (uint32_t i = 0; i < c.GetN(); i++) {
    //     // 获取当前节点的OSPF应用实例
    //     Ptr<OspfApp> app = DynamicCast<OspfApp>(ospfApp.Get(i));
    //     if (!app) {
    //         std::cerr << "Error: Failed to cast to OspfApp on node " << i << std::endl;
    //         continue; // 跳过当前节点，处理下一个节点
    //     }
        
    //     // 重新计算各种LSA
    //     app->ThrottledRecomputeRouterLsa(); // 重新计算路由器LSA
    //     app->ThrottledRecomputeL1SummaryLsa(); // 重新计算L1摘要LSA
    //     app->ThrottledRecomputeAreaLsa(); // 重新计算区域LSA
    //     app->ThrottledRecomputeL2SummaryLsa(); // 重新计算L2摘要LSA
        
    //     // 更新路由表
    //     app->UpdateRouting(); // 基于最短路径和前缀更新路由表
    // }
    
    // // 返回包含所有OSPF应用实例的容器
    return ospfApp;
}

 /**
   * \brief 为所有节点更新OSPF接口度量值
   * \param ospfApp OSPF应用容器，包含所有节点的OSPF应用实例
   * \param c 节点容器，包含所有需要设置度量值的节点
   * \param metrics 邻接表形式的度量值，metrics[i]为节点i的邻接边集合，
   *                每条边格式为<neighborNodeId, metric>，无向链路应在双向都存在（对称）
   * \return 无返回值
   * 
   * 该函数遍历所有节点，为每个节点的OSPF接口设置度量值。
   * 首先检查度量值矩阵大小是否与节点数量匹配，然后为每个节点构建接口度量值向量，
   * 其中loopback接口(接口0)的度量值为0，非loopback接口的度量值从邻接矩阵中获取。
   * 
   */
  void OspfApp::UpdateAllNodesMetrices(
          ApplicationContainer& ospfApp,  
          NodeContainer& c,            
          MetricsAdjList* metrics
  ) {
    // 检查度量值邻接表大小是否与节点数量匹配
    if (metrics->size() != c.GetN()) {
        std::cerr << "Error: Metrics adjacency-list size (" << metrics->size()
                  << ") does not match node count (" << c.GetN() << ")" << std::endl;
        return; // 直接返回，避免后续越界
    }

    // Lambda函数：为指定应用和节点ID构建接口度量值向量
    auto buildInterfaceMetrics = [metrics] (Ptr<OspfApp> app, uint32_t nodeId) {
        std::vector<uint32_t> interfaceMetrics (app->m_ospfInterfaces.size (), 0); // 初始化接口度量值向量
        if (app->m_ospfInterfaces.empty ()) // 如果接口为空
        {
            return interfaceMetrics; // 返回空向量
        }
        if (nodeId >= metrics->size ()) // 如果节点ID超出度量值范围
        {
            NS_LOG_WARN ("Node id out of metrics range: " << nodeId); // 记录警告日志
            return interfaceMetrics; // 返回默认向量
        }

        interfaceMetrics[0] = LookupAdjMetric (metrics, nodeId, nodeId); // 回环接口度量值

        // 遍历所有接口（跳过回环接口）
        for (uint32_t ifIndex = 1; ifIndex < app->m_ospfInterfaces.size (); ifIndex++)
        {
            if (!app->IsInterfaceParticipating (ifIndex))
            {
                continue;
            }
            if (ifIndex >= app->m_boundDevices.GetN ()) // 如果接口索引超出设备范围
            {
                NS_LOG_WARN ("ifIndex " << ifIndex << " out of bound devices range for node "
                                         << nodeId); // 记录警告日志
                continue; // 跳过当前接口
            }

            Ptr<NetDevice> localDev = app->m_boundDevices.Get (ifIndex); // 获取本地设备
            if (localDev == nullptr || !localDev->IsPointToPoint ()) // 如果不是点对点连接
            {
                continue; // 跳过
            }

            Ptr<Channel> ch = localDev->GetChannel (); // 获取通道
            if (ch == nullptr) // 如果通道为空
            {
                continue; // 跳过
            }

            // 遍历通道上的所有设备
            for (uint32_t d = 0; d < ch->GetNDevices (); d++)
            {
                Ptr<NetDevice> remoteDev = ch->GetDevice (d); // 获取当前设备
                if (remoteDev == nullptr || remoteDev == localDev) // 如果是本地设备或空设备
                {
                    continue; // 跳过
                }

                Ptr<Node> remoteNode = remoteDev->GetNode (); // 获取远程节点
                if (remoteNode == nullptr) // 如果远程节点为空
                {
                    continue; // 跳过
                }

                uint32_t remoteId = remoteNode->GetId (); // 获取远程节点ID
                const uint32_t remoteIfIndex = remoteDev->GetIfIndex ();
                const uint32_t metric = LookupAdjMetric (metrics, nodeId, remoteId);
                if (metric == 0)
                {
                    Ptr<Ipv4> localIpv4 = app->GetNode ()->GetObject<Ipv4> ();
                    Ptr<Ipv4> remoteIpv4 = remoteNode->GetObject<Ipv4> ();
                    Ipv4Address localIp = Ipv4Address::GetAny ();
                    Ipv4Address remoteIp = Ipv4Address::GetAny ();
                    if (localIpv4 != nullptr && ifIndex < localIpv4->GetNInterfaces () &&
                        localIpv4->GetNAddresses (ifIndex) > 0)
                    {
                        localIp = localIpv4->GetAddress (ifIndex, 0).GetAddress ();
                    }
                    if (remoteIpv4 != nullptr && remoteIfIndex < remoteIpv4->GetNInterfaces () &&
                        remoteIpv4->GetNAddresses (remoteIfIndex) > 0)
                    {
                        remoteIp = remoteIpv4->GetAddress (remoteIfIndex, 0).GetAddress ();
                    }

                    NS_FATAL_ERROR (
                        "OSPF metric configuration error: physical p2p link has missing/zero metric. "
                        << "nodeId=" << nodeId << " ifIndex=" << ifIndex
                        << " localIp=" << localIp
                        << " remoteNodeId=" << remoteId
                        << " remoteIfIndex=" << remoteIfIndex
                        << " remoteIp=" << remoteIp
                        << " metric=" << metric
                        << ". Metrics for active physical links must be > 0.");
                }
                interfaceMetrics[ifIndex] = metric; // 查找并设置度量值
                break; // 找到远程设备后退出循环
            }
        }

        return interfaceMetrics; // 返回构建的接口度量值向量
    };

    // Lambda函数：从接口刷新可达前缀并返回是否发生变化
    auto refreshReachablePrefixesFromInterfaces = [] (Ptr<OspfApp> app) -> bool {
        if (app == nullptr) // 如果应用为空
        {
            return false; // 返回false
        }

        Ptr<Ipv4> ipv4 = app->GetNode ()->GetObject<Ipv4> (); // 获取IPv4对象
        if (ipv4 == nullptr) // 如果IPv4对象为空
        {
            return false; // 返回false
        }

        std::vector<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint32_t>> reachable; // 可达地址列表
        // 遍历所有绑定设备
        for (uint32_t ifIndex = 1; ifIndex < app->m_boundDevices.GetN (); ++ifIndex)
        {
            if (!app->IsInterfaceParticipating (ifIndex))
            {
                continue;
            }
            Ptr<NetDevice> dev = app->m_boundDevices.Get (ifIndex); // 获取当前设备
            if (dev == nullptr || !dev->IsPointToPoint ()) // 如果不是点对点连接
            {
                continue; // 跳过
            }
            if (!ipv4->IsUp (ifIndex)) // 如果接口未激活
            {
                continue; // 跳过
            }

            Ipv4InterfaceAddress ifAddr; // 接口地址
            if (!app->SelectPrimaryInterfaceAddress (ipv4, ifIndex, ifAddr)) // 如果无法选择主地址
            {
                continue; // 跳过
            }

            const auto addr = ifAddr.GetAddress (); // 获取地址
            const auto mask = ifAddr.GetMask (); // 获取掩码
            const auto dest = addr.CombineMask (mask); // 计算目标地址
            // 添加到可达地址列表
            reachable.emplace_back (
                ifIndex, dest.Get (), mask.Get (), addr.Get (), app->GetMetric (ifIndex));
        }

        return app->SetReachableAddresses (std::move (reachable)); // 设置可达地址并返回是否发生变化
    };

    bool anyNodeChanged = false; // 标记是否有任何节点发生变化

    // 遍历所有节点
    for (uint32_t i = 0; i < c.GetN(); i++) {
        // 获取当前节点的OSPF应用实例
        Ptr<OspfApp> app = DynamicCast<OspfApp>(ospfApp.Get(i));
        if (!app) {
            std::cerr << "Error: Failed to cast to OspfApp on node " << i << std::endl;
            continue; // 跳过当前节点，处理下一个节点
        }

        uint32_t nodeId = c.Get(i)->GetId (); // 获取节点ID
        std::vector<uint32_t> interfaceMetrics = buildInterfaceMetrics (app, nodeId); // 构建接口度量值

        bool metricsChanged = false; // 标记度量值是否发生变化
        // 检查接口度量值是否发生变化
        if (interfaceMetrics.size () == app->m_ospfInterfaces.size ())
        {
            for (uint32_t ifIndex = 0; ifIndex < interfaceMetrics.size (); ++ifIndex)
            {
                if (app->GetMetric (ifIndex) != interfaceMetrics[ifIndex]) // 如果度量值不同
                {
                    metricsChanged = true; // 标记为发生变化
                    break; // 退出循环
                }
            }
        }
        else
        {
            metricsChanged = true; // 如果大小不同，则认为发生变化
        }

        // 仅在度量值变化时更新，避免触发无意义重算
        if (metricsChanged)
        {
            app->SetMetrices(interfaceMetrics); // 设置新的度量值
        }
        // 按接口覆盖刷新可达前缀，避免重复追加旧前缀
        bool prefixesChanged = refreshReachablePrefixesFromInterfaces (app); // 刷新可达前缀
        anyNodeChanged = anyNodeChanged || metricsChanged || prefixesChanged; // 更新总变化标记

        // 输出当前节点的接口度量值，用于调试
        // // 输出当前时间，用于调试
        // std::cout << "Time " << Simulator::Now().GetSeconds() << std::endl;

        // std::cout << "Node " << i << " interface metrics: ";
        // std::copy(interfaceMetrics.begin(), interfaceMetrics.end(), 
        //           std::ostream_iterator<uint32_t>(std::cout, " "));
        // std::cout << std::endl;
        // std::cout << "Node " << i << " interface metrics(OSPF): ";
        // for(uint32_t ifIndex = 0; ifIndex < app->m_ospfInterfaces.size(); ifIndex++) {
        //     std::cout << app->m_ospfInterfaces[ifIndex]->GetMetric() << " ";
        // }
        // std::cout << std::endl;
    }
    
    // 无变化时直接返回，避免周期任务导致全网重复重算
    if (!anyNodeChanged) // 如果没有任何节点发生变化
    {
        return; // 直接返回，不进行后续计算
    }

    // 遍历所有节点，重新计算LSA和更新路由表
    for (uint32_t i = 0; i < c.GetN(); i++) {
        // 获取当前节点的OSPF应用实例
        Ptr<OspfApp> app = DynamicCast<OspfApp>(ospfApp.Get(i));
        if (!app) {
            std::cerr << "Error: Failed to cast to OspfApp on node " << i << std::endl;
            continue; // 跳过当前节点，处理下一个节点
        }
        
        // 重新计算各种LSA
        app->ThrottledRecomputeRouterLsa(); // 重新计算路由器LSA
        app->ThrottledRecomputeL1SummaryLsa(); // 重新计算L1摘要LSA
        app->ThrottledRecomputeAreaLsa(); // 重新计算区域LSA
        app->ThrottledRecomputeL2SummaryLsa(); // 重新计算L2摘要LSA
        
        // 更新路由表
        app->UpdateRouting(); // 基于最短路径和前缀更新路由表
    }
}

/**
 * \brief 定时更新所有节点的OSPF接口度量值
 * \param ospfApp OSPF应用容器，包含所有节点的OSPF应用实例
 * \param c 节点容器，包含所有需要设置度量值的节点
 * \param metrics 邻接表形式的度量值，metrics[i]为节点i的邻接边集合，
 *                每条边格式为<neighborNodeId, metric>，无向链路应在双向都存在（对称）
 * \param UpdateTime 定时器触发的时间间隔
 * \return 无返回值
 */
void
OspfApp::ScheduleUpdateMetrices (
          ApplicationContainer& ospfApp,  
          NodeContainer& c,            
          MetricsAdjList* metrices,
          Time UpdateMetricesTime
)
{
  // 取第一个 app 的启动时间作为基准，第一次在 startTime + UpdateMetricesTime 执行
  Ptr<OspfApp> firstApp = DynamicCast<OspfApp>(ospfApp.Get(0)); // 获取第一个应用实例
  Time startTime = firstApp ? firstApp->m_startTime : Seconds(0.0); // 获取启动时间

  // 安排定时器，执行定时更新度量值的实现函数
  Simulator::Schedule (startTime + UpdateMetricesTime,
                       &OspfApp::ScheduleUpdateMetricesImpl,
                       ospfApp, c, metrices, UpdateMetricesTime);
}

// 定时器回调函数，更新所有节点的接口度量值，并重新安排下一次更新
void
OspfApp::ScheduleUpdateMetricesImpl (
          ApplicationContainer ospfApp,  
          NodeContainer c,            
          MetricsAdjList* metrices,
          Time UpdateMetricesTime
)
{
  UpdateAllNodesMetrices(ospfApp, c, metrices); // 更新所有节点的度量值
  // 重新安排下一次定时更新
  Simulator::Schedule (UpdateMetricesTime,
                       &OspfApp::ScheduleUpdateMetricesImpl,
                       ospfApp, c, metrices, UpdateMetricesTime);
}

/**
 * 设置路由器ID
 * @param routerId - 要设置的路由器ID
 */
void
OspfApp::SetRouterId (Ipv4Address routerId)
{
  m_routerId = routerId; // 设置路由器ID
}

/**
 * 获取路由器ID
 * @return 返回当前路由器ID
 */
Ipv4Address
OspfApp::GetRouterId ()
{
  return m_routerId; // 返回路由器ID
}

/**
 * 获取路由器LSDB（链路状态数据库）
 * @return 返回路由器LSDB的副本
 */
std::map<uint32_t, std::pair<LsaHeader, Ptr<RouterLsa>>>
OspfApp::GetLsdb ()
{
  return m_routerLsdb; // 返回路由器LSDB
}

/**
 * 获取L1摘要LSDB
 * @return 返回L1摘要LSDB的副本
 */
std::map<uint32_t, std::pair<LsaHeader, Ptr<L1SummaryLsa>>>
OspfApp::GetL1SummaryLsdb ()
{
  return m_l1SummaryLsdb; // 返回L1摘要LSDB
}

/**
 * 获取区域LSDB
 * @return 返回区域LSDB的副本
 */
std::map<uint32_t, std::pair<LsaHeader, Ptr<AreaLsa>>>
OspfApp::GetAreaLsdb ()
{
  return m_areaLsdb; // 返回区域LSDB
}

/**
 * 获取L2摘要LSDB
 * @return 返回L2摘要LSDB的副本
 */
std::map<uint32_t, std::pair<LsaHeader, Ptr<L2SummaryLsa>>>
OspfApp::GetL2SummaryLsdb ()
{
  return m_l2SummaryLsdb; // 返回L2摘要LSDB
}

/**
 * 打印路由器LSDB信息
 */
void
OspfApp::PrintLsdb ()
{
  if (m_routerLsdb.empty ()) // 如果路由器LSDB为空
    return; // 直接返回
  std::cout << "==== [ " << m_routerId << " : " << m_areaId << "] Router LSDB"
            << " =====" << std::endl; // 输出标题
  for (auto &pair : m_routerLsdb) // 遍历LSDB中的所有条目
    {
      std::cout << "  At t=" << Simulator::Now ().GetSeconds ()
                << " , Router: " << Ipv4Address (pair.first) << std::endl; // 输出路由器信息
      std::cout << "    Neighbors: " << pair.second.second->GetNLink () << std::endl; // 输出邻居数量
      for (uint32_t i = 0; i < pair.second.second->GetNLink (); i++) // 遍历所有链接
        {
          RouterLink link = pair.second.second->GetLink (i); // 获取当前链接
          // 输出链接详细信息
          std::cout << "    (" << Ipv4Address (link.m_linkId) << ", "
                    << Ipv4Address (link.m_linkData) << ", " << link.m_metric << ", "
                    << (uint32_t) (link.m_type) << ")" << std::endl;
        }
    }
  std::cout << std::endl; // 输出换行
}

/**
 * 打印L1摘要LSDB信息
 */
void
OspfApp::PrintL1SummaryLsdb ()
{
  if (m_l1SummaryLsdb.empty ()) // 如果L1摘要LSDB为空
    return; // 直接返回
  std::cout << "==== [ " << m_routerId << " : " << m_areaId << "] L1 Summary LSDB"
            << " =====" << std::endl; // 输出标题
  for (auto &pair : m_l1SummaryLsdb) // 遍历LSDB中的所有条目
    {
      std::cout << "  At t=" << Simulator::Now ().GetSeconds ()
                << " , Router: " << Ipv4Address (pair.first) << std::endl; // 输出路由器信息
      auto lsa = pair.second.second; // 获取LSA对象
      for (auto route : lsa->GetRoutes ()) // 遍历所有路由
        {
          // 输出路由详细信息
          std::cout << "    (" << Ipv4Address (route.m_address) << ", " << Ipv4Mask (route.m_mask)
                    << ", " << route.m_metric << ", srcArea=" << route.m_sourceArea << ")"
                    << std::endl;
        }
    }
  std::cout << std::endl; // 输出换行
}

/**
 * 打印区域LSDB信息
 */
void
OspfApp::PrintAreaLsdb ()
{
  if (m_areaLsdb.empty ()) // 如果区域LSDB为空
    return; // 直接返回
  std::cout << "==== [ " << m_routerId << " : " << m_areaId << "] Area LSDB"
            << " =====" << std::endl; // 输出标题
  for (auto &pair : m_areaLsdb) // 遍历LSDB中的所有条目
    {
      std::cout << "  At t=" << Simulator::Now ().GetSeconds () << " , Area: " << pair.first
                << std::endl; // 输出区域信息
      std::cout << "    Neighbors: " << pair.second.second->GetNLink () << std::endl; // 输出邻居数量
      for (uint32_t i = 0; i < pair.second.second->GetNLink (); i++) // 遍历所有链接
        {
          AreaLink link = pair.second.second->GetLink (i); // 获取当前链接
          // 输出链接详细信息
          std::cout << "    (" << link.m_areaId << ", " << Ipv4Address (link.m_ipAddress) << ", "
                    << link.m_metric << ")" << std::endl;
        }
    }
  std::cout << std::endl; // 输出换行
}

/**
 * 打印L2摘要LSDB信息
 */
void
OspfApp::PrintL2SummaryLsdb ()
{
  if (m_l2SummaryLsdb.empty ()) // 如果L2摘要LSDB为空
    return; // 直接返回
  std::cout << "==== [ " << m_routerId << " : " << m_areaId << "] L2 Summary LSDB"
            << " =====" << std::endl; // 输出标题
  for (auto &pair : m_l2SummaryLsdb) // 遍历LSDB中的所有条目
    {
      std::cout << "  At t=" << Simulator::Now ().GetSeconds () << " , Area: " << pair.first
                << std::endl; // 输出区域信息
      auto lsa = pair.second.second; // 获取LSA对象
      for (auto route : lsa->GetRoutes ()) // 遍历所有路由
        {
          // 输出路由详细信息
          std::cout << "    (" << Ipv4Address (route.m_address) << ", " << Ipv4Mask (route.m_mask)
                    << ", " << route.m_metric << ", srcArea=" << route.m_sourceArea << ")"
                    << std::endl;
        }
    }
  std::cout << std::endl; // 输出换行
}

/**
 * 打印路由表到文件
 * @param dirName - 输出目录路径
 * @param filename - 文件名
 */
void
OspfApp::PrintRouting (std::filesystem::path dirName, std::string filename)
{
  try
    {
      // 创建输出流包装器，用于写入路由表
      Ptr<OutputStreamWrapper> routingStream =
          Create<OutputStreamWrapper> (dirName / filename, std::ios::out);
      m_routing->PrintRoutingTable (routingStream); // 打印路由表
    }
  catch (const std::filesystem::filesystem_error &e) // 捕获文件系统错误
    {
      std::cerr << "Error: " << e.what () << std::endl; // 输出错误信息
    }
}

std::vector<OspfApp::ExportedRouteEntry>
OspfApp::ExportRoutes () const
{
  std::vector<ExportedRouteEntry> routes;
  if (m_routing == nullptr)
    {
      return routes;
    }

  const uint32_t routeCount = m_routing->GetNRoutes ();
  routes.reserve (routeCount);
  for (uint32_t i = 0; i < routeCount; ++i)
    {
      const auto route = m_routing->GetRoute (i);
      ExportedRouteEntry entry;
      entry.isHost = route.IsHost ();
      entry.isGateway = route.IsGateway ();
      entry.gateway = route.GetGateway ();
      entry.interfaceIndex = route.GetInterface ();
      entry.metric = m_routing->GetMetric (i);
      if (entry.isHost)
        {
          entry.dest = route.GetDest ();
          entry.mask = Ipv4Mask::GetOnes ();
        }
      else
        {
          entry.dest = route.GetDestNetwork ();
          entry.mask = route.GetDestNetworkMask ();
        }
      routes.push_back (entry);
    }
  return routes;
}

std::vector<OspfApp::ExportedRouterNextHop>
OspfApp::ExportRouterNextHops () const
{
  std::vector<ExportedRouterNextHop> nextHops;
  nextHops.reserve (m_l1NextHop.size ());
  for (const auto& [routerIdRaw, nextHop] : m_l1NextHop)
    {
      if (nextHop.ifIndex == 0 || !IsInterfaceParticipating (nextHop.ifIndex))
        {
          continue;
        }
      ExportedRouterNextHop entry;
      entry.routerId = Ipv4Address (routerIdRaw);
      entry.gateway = nextHop.ipAddress;
      entry.interfaceIndex = nextHop.ifIndex;
      entry.metric = nextHop.metric;
      nextHops.push_back (entry);
    }
  std::sort (nextHops.begin (),
             nextHops.end (),
             [] (const ExportedRouterNextHop& a, const ExportedRouterNextHop& b) {
               return std::tie (a.routerId, a.interfaceIndex, a.gateway, a.metric) <
                      std::tie (b.routerId, b.interfaceIndex, b.gateway, b.metric);
             });
  return nextHops;
}

std::vector<OspfApp::OspfControlPlaneEdge>
OspfApp::ExportOspfControlPlaneGraph () const
{
  std::vector<OspfControlPlaneEdge> edges;
  for (const auto& [routerId, lsaEntry] : m_routerLsdb)
    {
      Ptr<RouterLsa> routerLsa = lsaEntry.second;
      if (routerLsa == nullptr)
        {
          continue;
        }
      for (uint32_t i = 0; i < routerLsa->GetNLink (); ++i)
        {
          const auto link = routerLsa->GetLink (i);
          if (link.m_type != 1 || link.m_metric == 0 || link.m_linkId == routerId)
            {
              continue;
            }
          if (m_routerLsdb.find (link.m_linkId) == m_routerLsdb.end ())
            {
              continue;
            }

          OspfControlPlaneEdge edge;
          edge.fromRouterId = routerId;
          edge.toRouterId = link.m_linkId;
          edge.metric = link.m_metric;
          edges.push_back (edge);
        }
    }

  std::sort (edges.begin (),
             edges.end (),
             [] (const OspfControlPlaneEdge& a, const OspfControlPlaneEdge& b) {
               return std::tie (a.fromRouterId, a.toRouterId, a.metric) <
                      std::tie (b.fromRouterId, b.toRouterId, b.metric);
             });
  edges.erase (std::unique (edges.begin (),
                            edges.end (),
                            [] (const OspfControlPlaneEdge& a,
                                const OspfControlPlaneEdge& b) {
                              return a.fromRouterId == b.fromRouterId &&
                                     a.toRouterId == b.toRouterId &&
                                     a.metric == b.metric;
                            }),
               edges.end ());
  return edges;
}

std::vector<OspfApp::ExportedResolvedFirstHop>
OspfApp::ExportResolvedRouterFirstHops (const std::vector<Ipv4Address>& targetRouterIds) const
{
  std::vector<ResolvedFirstHopTarget> targets;
  targets.reserve (targetRouterIds.size ());
  for (const auto& routerId : targetRouterIds)
    {
      targets.push_back (ResolvedFirstHopTarget{routerId, 0});
    }
  return ExportResolvedRouterFirstHops (targets);
}

std::vector<OspfApp::ExportedResolvedFirstHop>
OspfApp::ExportResolvedRouterFirstHops (const std::vector<ResolvedFirstHopTarget>& targets) const
{
  std::vector<ExportedResolvedFirstHop> firstHops;
  firstHops.reserve (targets.size ());
  if (m_routing == nullptr)
    {
      return firstHops;
    }

  auto prefixLength = [] (Ipv4Mask mask) -> uint32_t {
    return static_cast<uint32_t> (__builtin_popcount (mask.Get ()));
  };

  auto findDirectAreaNextHop = [this] (uint32_t areaId, NextHop& nextHop) -> bool {
    auto areaIt = m_nextHopToShortestBorderRouter.find (areaId);
    if (areaIt != m_nextHopToShortestBorderRouter.end () && areaIt->second.second.ifIndex != 0 &&
        IsInterfaceParticipating (areaIt->second.second.ifIndex))
      {
        nextHop = areaIt->second.second;
        return true;
      }

    for (uint32_t i = 1; i < m_ospfInterfaces.size (); ++i)
      {
        if (!IsInterfaceParticipating (i) || m_ospfInterfaces[i] == nullptr)
          {
            continue;
          }
        for (auto neighbor : m_ospfInterfaces[i]->GetNeighbors ())
          {
            if (neighbor->GetState () < OspfNeighbor::TwoWay || neighbor->GetArea () != areaId)
              {
                continue;
              }
            nextHop = NextHop (i, neighbor->GetIpAddress (), m_ospfInterfaces[i]->GetMetric ());
            return true;
          }
      }
    return false;
  };

  std::unordered_map<uint32_t, uint32_t> firstAreaCache;
  auto resolveFirstArea = [this, &firstAreaCache] (uint32_t targetArea) -> uint32_t {
    if (targetArea == 0 || targetArea == m_areaId)
      {
        return 0;
      }
    auto cached = firstAreaCache.find (targetArea);
    if (cached != firstAreaCache.end ())
      {
        return cached->second;
      }

    std::unordered_map<uint32_t, uint32_t> distanceTo;
    std::unordered_map<uint32_t, uint32_t> prevArea;
    std::priority_queue<std::pair<uint32_t, uint32_t>,
                        std::vector<std::pair<uint32_t, uint32_t>>,
                        std::greater<std::pair<uint32_t, uint32_t>>>
        pq;
    distanceTo[m_areaId] = 0;
    pq.emplace (0, m_areaId);

    while (!pq.empty ())
      {
        auto [distance, areaId] = pq.top ();
        pq.pop ();
        auto lsaIt = m_areaLsdb.find (areaId);
        if (lsaIt == m_areaLsdb.end ())
          {
            continue;
          }
        for (const auto& link : lsaIt->second.second->GetLinks ())
          {
            const uint32_t nextArea = link.m_areaId;
            const uint32_t nextDistance = distance + link.m_metric;
            if (distanceTo.find (nextArea) == distanceTo.end () ||
                nextDistance < distanceTo[nextArea])
              {
                distanceTo[nextArea] = nextDistance;
                prevArea[nextArea] = areaId;
                pq.emplace (nextDistance, nextArea);
              }
          }
      }

    if (distanceTo.find (targetArea) == distanceTo.end ())
      {
        firstAreaCache[targetArea] = 0;
        return 0;
      }

    uint32_t firstArea = targetArea;
    while (prevArea.find (firstArea) != prevArea.end () && prevArea[firstArea] != m_areaId)
      {
        firstArea = prevArea[firstArea];
      }
    if (prevArea.find (firstArea) == prevArea.end () && firstArea != targetArea)
      {
        firstAreaCache[targetArea] = 0;
        return 0;
      }
    firstAreaCache[targetArea] = firstArea;
    return firstArea;
  };

  for (const auto& target : targets)
    {
      const Ipv4Address targetRouterId = target.routerId;
      if (targetRouterId == m_routerId)
        {
          continue;
        }

      auto exactIt = m_l1NextHop.find (targetRouterId.Get ());
      if (exactIt != m_l1NextHop.end () && exactIt->second.ifIndex != 0 &&
          IsInterfaceParticipating (exactIt->second.ifIndex))
        {
          ExportedResolvedFirstHop entry;
          entry.currentNodeId = GetNode () != nullptr ? GetNode ()->GetId () : 0;
          entry.currentRouterId = m_routerId;
          entry.targetRouterId = targetRouterId;
          entry.targetArea = target.area;
          entry.gateway = exactIt->second.ipAddress;
          entry.interfaceIndex = exactIt->second.ifIndex;
          entry.metric = exactIt->second.metric;
          entry.matchedDest = targetRouterId;
          entry.matchedMask = Ipv4Mask::GetOnes ();
          entry.exactRouterNextHop = true;
          firstHops.push_back (entry);
          continue;
        }

      const uint32_t firstArea = resolveFirstArea (target.area);
      NextHop areaNextHop;
      if (firstArea != 0 && findDirectAreaNextHop (firstArea, areaNextHop))
        {
          ExportedResolvedFirstHop entry;
          entry.currentNodeId = GetNode () != nullptr ? GetNode ()->GetId () : 0;
          entry.currentRouterId = m_routerId;
          entry.targetRouterId = targetRouterId;
          entry.targetArea = target.area;
          entry.gateway = areaNextHop.ipAddress;
          entry.interfaceIndex = areaNextHop.ifIndex;
          entry.metric = areaNextHop.metric;
          entry.matchedDest = targetRouterId;
          entry.matchedMask = Ipv4Mask::GetOnes ();
          entry.areaResolvedNextHop = true;
          firstHops.push_back (entry);
          continue;
        }

      bool found = false;
      ExportedResolvedFirstHop best;
      uint32_t bestPrefixLength = 0;
      const uint32_t routeCount = m_routing->GetNRoutes ();
      for (uint32_t i = 0; i < routeCount; ++i)
        {
          const auto route = m_routing->GetRoute (i);
          const bool isHost = route.IsHost ();
          const Ipv4Mask mask = isHost ? Ipv4Mask::GetOnes () : route.GetDestNetworkMask ();
          const Ipv4Address dest = isHost ? route.GetDest () : route.GetDestNetwork ();
          if (targetRouterId.CombineMask (mask) != dest.CombineMask (mask))
            {
              continue;
            }
          const uint32_t ifIndex = route.GetInterface ();
          if (ifIndex == 0 || !IsInterfaceParticipating (ifIndex))
            {
              continue;
            }
          const Ipv4Address gateway = route.GetGateway ();
          if (gateway == Ipv4Address::GetZero ())
            {
              continue;
            }

          const uint32_t currentPrefixLength = prefixLength (mask);
          const uint32_t metric = m_routing->GetMetric (i);
          if (!found || currentPrefixLength > bestPrefixLength ||
              (currentPrefixLength == bestPrefixLength && metric < best.metric))
            {
              best.currentNodeId = GetNode () != nullptr ? GetNode ()->GetId () : 0;
              best.currentRouterId = m_routerId;
              best.targetRouterId = targetRouterId;
              best.targetArea = target.area;
              best.gateway = gateway;
              best.interfaceIndex = ifIndex;
              best.metric = metric;
              best.matchedDest = dest.CombineMask (mask);
              best.matchedMask = mask;
              best.exactRouterNextHop = false;
              bestPrefixLength = currentPrefixLength;
              found = true;
            }
        }

      if (found)
        {
          firstHops.push_back (best);
        }
    }

  std::sort (firstHops.begin (),
             firstHops.end (),
             [] (const ExportedResolvedFirstHop& a, const ExportedResolvedFirstHop& b) {
               return std::tie (a.targetRouterId, a.interfaceIndex, a.gateway, a.metric) <
                      std::tie (b.targetRouterId, b.interfaceIndex, b.gateway, b.metric);
             });
  return firstHops;
}

std::vector<OspfApp::ExportedNeighborEntry>
OspfApp::ExportNeighborsStructured () const
{
  std::vector<ExportedNeighborEntry> neighbors;
  for (uint32_t ifIndex = 1; ifIndex < m_ospfInterfaces.size (); ++ifIndex)
    {
      if (!IsInterfaceParticipating (ifIndex) || m_ospfInterfaces[ifIndex] == nullptr)
        {
          continue;
        }
      for (const auto& neighbor : m_ospfInterfaces[ifIndex]->GetNeighbors ())
        {
          if (neighbor == nullptr)
            {
              continue;
            }
          ExportedNeighborEntry entry;
          entry.interfaceIndex = ifIndex;
          entry.routerId = neighbor->GetRouterId ();
          entry.ipAddress = neighbor->GetIpAddress ();
          entry.area = neighbor->GetArea ();
          entry.state = static_cast<uint32_t> (neighbor->GetState ());
          neighbors.push_back (entry);
        }
    }
  std::sort (neighbors.begin (),
             neighbors.end (),
             [] (const ExportedNeighborEntry& a, const ExportedNeighborEntry& b) {
               return std::tie (a.interfaceIndex, a.routerId, a.ipAddress, a.area, a.state) <
                      std::tie (b.interfaceIndex, b.routerId, b.ipAddress, b.area, b.state);
             });
  return neighbors;
}

/**
 * 打印所有接口的区域信息
 */
void
OspfApp::PrintAreas ()
{
  std::cout << "Area:"; // 输出标题
  for (uint32_t i = 1; i < m_ospfInterfaces.size (); i++) // 遍历所有接口（跳过回环接口）
    {
      std::cout << " " << m_ospfInterfaces[i]->GetArea (); // 输出接口的区域ID
    }
  std::cout << std::endl; // 输出换行
}

/**
 * 计算路由器LSDB的哈希值
 * @return 返回LSDB的哈希值
 */
uint32_t
OspfApp::GetLsdbHash ()
{
  std::stringstream ss; // 字符串流用于构建哈希输入
  for (auto &pair : m_routerLsdb) // 遍历LSDB中的所有条目
    {
      ss << Ipv4Address (pair.first) << std::endl; // 输出路由器ID
      for (uint32_t i = 0; i < pair.second.second->GetNLink (); i++) // 遍历所有链接
        {
          RouterLink link = pair.second.second->GetLink (i); // 获取当前链接
          // 输出链接信息
          ss << "  (" << Ipv4Address (link.m_linkData) << Ipv4Address (link.m_metric) << ")"
             << std::endl;
        }
    }
  std::hash<std::string> hasher; // 哈希函数对象
  return hasher (ss.str ()); // 返回哈希值
}

/**
 * 计算L1摘要LSDB的哈希值
 * @return 返回L1摘要LSDB的哈希值
 */
uint32_t
OspfApp::GetL1SummaryLsdbHash ()
{
  std::stringstream ss; // 字符串流用于构建哈希输入
  for (auto &pair : m_l1SummaryLsdb) // 遍历LSDB中的所有条目
    {
      ss << Ipv4Address (pair.first) << std::endl; // 输出路由器ID
      Ptr<L1SummaryLsa> lsa = pair.second.second; // 获取LSA对象
      for (auto route : lsa->GetRoutes ()) // 遍历所有路由
        {
          // 输出路由信息
          ss << "    (" << Ipv4Address (route.m_address) << ", " << Ipv4Mask (route.m_mask) << ", "
             << route.m_metric << ")" << std::endl;
        }
    }
  std::hash<std::string> hasher; // 哈希函数对象
  return hasher (ss.str ()); // 返回哈希值
}

/**
 * 计算区域LSDB的哈希值
 * @return 返回区域LSDB的哈希值
 */
uint32_t
OspfApp::GetAreaLsdbHash ()
{
  std::stringstream ss; // 字符串流用于构建哈希输入
  for (auto &pair : m_areaLsdb) // 遍历LSDB中的所有条目
    {
      ss << Ipv4Address (pair.first) << std::endl; // 输出区域ID
      for (uint32_t i = 0; i < pair.second.second->GetNLink (); i++) // 遍历所有链接
        {
          AreaLink link = pair.second.second->GetLink (i); // 获取当前链接
          // 输出链接信息
          ss << "  (" << link.m_areaId << link.m_ipAddress << link.m_metric << ")" << std::endl;
        }
    }
  std::hash<std::string> hasher; // 哈希函数对象
  return hasher (ss.str ()); // 返回哈希值
}

/**
 * 计算L2摘要LSDB的哈希值
 * @return 返回L2摘要LSDB的哈希值
 */
uint32_t
OspfApp::GetL2SummaryLsdbHash ()
{
  std::stringstream ss; // 字符串流用于构建哈希输入
  for (auto &pair : m_l2SummaryLsdb) // 遍历LSDB中的所有条目
    {
      ss << Ipv4Address (pair.first) << std::endl; // 输出区域ID
      Ptr<L2SummaryLsa> lsa = pair.second.second; // 获取LSA对象
      for (auto route : lsa->GetRoutes ()) // 遍历所有路由
        {
          // 输出路由信息
          ss << "    (" << Ipv4Address (route.m_address) << ", " << Ipv4Mask (route.m_mask) << ", "
             << route.m_metric << ")" << std::endl;
        }
    }
  std::hash<std::string> hasher; // 哈希函数对象
  return hasher (ss.str ()); // 返回哈希值
}

/**
 * 打印路由器LSDB的哈希值
 */
void
OspfApp::PrintLsdbHash ()
{
  std::cout << GetLsdbHash () << std::endl; // 输出哈希值
}

/**
 * 打印区域LSDB的哈希值
 */
void
OspfApp::PrintAreaLsdbHash ()
{
  std::cout << GetAreaLsdbHash () << std::endl; // 输出哈希值
}

/**
 * 添加邻居到指定接口
 * @param ifIndex - 接口索引
 * @param neighbor - 邻居对象的指针
 */
void
OspfApp::AddNeighbor (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor)
{
  // 检查接口索引是否超出范围或接口是否为空
  if (ifIndex >= m_ospfInterfaces.size () || m_ospfInterfaces[ifIndex] == nullptr)
    {
      NS_LOG_WARN ("AddNeighbor ignored due to invalid ifIndex: " << ifIndex); // 记录警告日志
      return; // 返回，不执行添加操作
    }

  Ptr<OspfInterface> ospfInterface = m_ospfInterfaces[ifIndex]; // 获取指定接口
  ospfInterface->AddNeighbor (neighbor); // 添加邻居到接口
}

/**
 * 注入LSA到LSDB
 * @param lsaList - LSA列表，包含头部和LSA对象
 */
void
OspfApp::InjectLsa (std::vector<std::pair<LsaHeader, Ptr<Lsa>>> lsaList)
{
  for (auto &[header, lsa] : lsaList) // 遍历LSA列表
    {
      ProcessLsa (header.Copy (), lsa->Copy ()); // 处理每个LSA
    }
}

} // namespace ns3
