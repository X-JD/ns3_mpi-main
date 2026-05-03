/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"

namespace ns3 {
namespace
{
void
Fnv1aMixLocal (uint64_t& hash, uint64_t value)
{
  hash ^= value;
  hash *= 1099511628211ULL;
}

uint64_t
Fnv1aSeedLocal ()
{
  return 1469598103934665603ULL;
}
} // namespace
// 获取L1摘要LSA（Level 1 Summary Link State Advertisement）的方法
Ptr<L1SummaryLsa>
OspfApp::GetL1SummaryLsa ()
{
  // 创建一个新的L1SummaryLsa对象，用于汇总外部路由信息
  Ptr<L1SummaryLsa> l1SummaryLsa = Create<L1SummaryLsa> ();
  // 遍历所有外部路由条目，提取目的地址、掩码和度量值，忽略接口索引和地址
  for (auto &[ifIndex, dest, mask, addr, metric] : m_externalRoutes)
    {
      uint32_t sourceArea = m_areaId;
      if (ifIndex < m_ospfInterfaces.size () && m_ospfInterfaces[ifIndex] != nullptr)
        {
          sourceArea = m_ospfInterfaces[ifIndex]->GetArea ();
        }
      // 显式声明这些变量被故意未使用，避免编译器警告
      (void)addr;
      // 将外部路由信息添加到L1摘要LSA中，携带来源区域用于后续ABR自动汇总。
      l1SummaryLsa->AddRoute (SummaryRoute (dest, mask, metric, sourceArea));
    }
  // 返回构建完成的L1摘要LSA指针
  return l1SummaryLsa;
}

// 获取路由器LSA（Router Link State Advertisement）的方法
Ptr<RouterLsa>
OspfApp::GetRouterLsa ()
{
  return GetRouterLsa (false, nullptr, nullptr, nullptr, nullptr, nullptr);
}

Ptr<RouterLsa>
OspfApp::GetRouterLsa (bool allowLastFullNeighborSnapshot,
                       uint32_t* usedLiveRouterLinksCount,
                       uint32_t* usedSnapshotRouterLinksCount,
                       uint32_t* interfacesUsingSnapshotCount,
                       uint64_t* liveRouterLinksHash,
                       uint64_t* snapshotRouterLinksHash)
{
  (void)allowLastFullNeighborSnapshot;
  // 创建一个向量来存储所有的路由器链路信息
  std::vector<RouterLink> allLinks;
  uint32_t liveCount = 0;
  uint32_t snapshotCount = 0;
  uint32_t snapshotIfaceCount = 0;
  uint64_t liveHash = Fnv1aSeedLocal ();
  uint64_t snapshotHash = Fnv1aSeedLocal ();
  // 遍历所有OSPF接口（从索引1开始，因为通常索引0保留）
  for (uint32_t i = 1; i < m_ospfInterfaces.size (); i++)
    {
      Ptr<OspfInterface> ospfIf = m_ospfInterfaces[i];
      if (ospfIf == nullptr)
        {
          continue;
        }
      bool usedSnapshot = false;
      std::vector<RouterLink> links =
          ospfIf->GetActiveOrLastFullRouterLinks (false, &usedSnapshot);
      if (usedSnapshot)
        {
          ++snapshotIfaceCount;
        }
      // 将当前接口的所有链路信息添加到总链路集合中
      for (auto l : links)
        {
          if (usedSnapshot)
            {
              ++snapshotCount;
              Fnv1aMixLocal (snapshotHash, l.m_linkId);
              Fnv1aMixLocal (snapshotHash, l.m_linkData);
              Fnv1aMixLocal (snapshotHash, l.m_type);
              Fnv1aMixLocal (snapshotHash, l.m_metric);
            }
          else
            {
              ++liveCount;
              Fnv1aMixLocal (liveHash, l.m_linkId);
              Fnv1aMixLocal (liveHash, l.m_linkData);
              Fnv1aMixLocal (liveHash, l.m_type);
              Fnv1aMixLocal (liveHash, l.m_metric);
            }
          // 在向量末尾就地构造链路对象，避免不必要的拷贝
          allLinks.emplace_back (l);
        }
    }
  if (usedLiveRouterLinksCount != nullptr)
    {
      *usedLiveRouterLinksCount = liveCount;
    }
  if (usedSnapshotRouterLinksCount != nullptr)
    {
      *usedSnapshotRouterLinksCount = snapshotCount;
    }
  if (interfacesUsingSnapshotCount != nullptr)
    {
      *interfacesUsingSnapshotCount = snapshotIfaceCount;
    }
  if (liveRouterLinksHash != nullptr)
    {
      *liveRouterLinksHash = liveHash;
    }
  if (snapshotRouterLinksHash != nullptr)
    {
      *snapshotRouterLinksHash = snapshotHash;
    }
  // 记录日志，显示创建的路由器LSA中包含的活跃链路数量
  NS_LOG_INFO ("Router-LSA Created with " << allLinks.size () << " active links");
  // 调用辅助函数构建路由器LSA
  return ConstructRouterLsa (allLinks);
}

// 获取区域LSA（Area Link State Advertisement）的方法
Ptr<AreaLsa>
OspfApp::GetAreaLsa ()
{
  // 创建一个向量来存储所有的区域链路信息
  std::vector<AreaLink> allAreaLinks;
  // 遍历路由器LSDB（链路状态数据库）中的所有路由器LSA
  for (auto &[remoteRouterId, routerLsa] : m_routerLsdb)
    {
      // 从每个路由器LSA中获取跨区域的链路信息
      auto crossAreaLinks = routerLsa.second->GetCrossAreaLinks ();
      // 将跨区域链路信息添加到总区域链路集合中
      for (auto l : crossAreaLinks)
        {
          // 在向量末尾就地构造区域链路对象
          allAreaLinks.emplace_back (l);
        }
    }
  // 记录日志，显示创建的区域LSA中包含的活跃链路数量
  NS_LOG_INFO ("Area-LSA Created with " << allAreaLinks.size () << " active links");
  // 调用辅助函数构建区域LSA
  return ConstructAreaLsa (allAreaLinks);
}

// 重新计算路由器LSA的方法，当网络拓扑发生变化时调用
void
OspfApp::RecomputeRouterLsa ()
{
  RecomputeRouterLsaWithNeighborSnapshotFallback (false);
}

void
OspfApp::RecomputeRouterLsaWithNeighborSnapshotFallback (bool allowLastFullNeighborSnapshot)
{
  (void)allowLastFullNeighborSnapshot;
  // NS_LOG_FUNCTION宏用于记录函数调用信息，便于调试
  NS_LOG_FUNCTION (this);

  // 构建LSA键值，包含LSA类型、路由器ID和广告路由器ID（都是当前路由器ID）
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::RouterLSAs, m_routerId.Get (), m_routerId.Get ());

  // 如果最小LSA间隔时间非零，则记录当前时间为上次LSA生成时间
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }

  // 如果序列号映射中不存在此LSA键，则初始化序号为0
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = 0;
    }

  // 递增LSA序列号，用于标识LSA的新旧版本
  m_seqNumbers[lsaKey]++;

  uint32_t usedLiveRouterLinksCount = 0;
  uint32_t usedSnapshotRouterLinksCount = 0;
  uint32_t interfacesUsingSnapshotCount = 0;
  uint64_t liveRouterLinksHash = Fnv1aSeedLocal ();
  uint64_t snapshotRouterLinksHash = Fnv1aSeedLocal ();
  // 获取新的路由器LSA
  Ptr<RouterLsa> routerLsa =
      GetRouterLsa (false,
                    &usedLiveRouterLinksCount,
                    &usedSnapshotRouterLinksCount,
                    &interfacesUsingSnapshotCount,
                    &liveRouterLinksHash,
                    &snapshotRouterLinksHash);
  m_debugLastUsedLiveRouterLinksCount = usedLiveRouterLinksCount;
  m_debugLastUsedSnapshotRouterLinksCount = usedSnapshotRouterLinksCount;
  m_debugLastInterfacesUsingSnapshotFallbackCount = interfacesUsingSnapshotCount;
  m_debugLastRouterLinksFromLiveNeighborsCount = usedLiveRouterLinksCount;
  m_debugLastRouterLinksFromSnapshotCount = usedSnapshotRouterLinksCount;
  m_debugLastLiveRouterLinksHash = liveRouterLinksHash;
  m_debugLastSnapshotRouterLinksHash = snapshotRouterLinksHash;

  // 创建LSA头部，使用之前构建的键值
  LsaHeader lsaHeader (lsaKey);
  // 设置LSA长度为基本长度20字节加上路由器LSA的序列化大小
  lsaHeader.SetLength (20 + routerLsa->GetSerializedSize ());
  // 设置LSA序列号
  lsaHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  // 将LSA头部和LSA内容存入路由器LSDB，以路由器ID为键
  m_routerLsdb[m_routerId.Get ()] = std::make_pair (lsaHeader, routerLsa);

  // 调度更新L1最短路径树
  ScheduleUpdateL1ShortestPath ();

  // 创建LS更新消息对象
  Ptr<LsUpdate> lsUpdate = Create<LsUpdate> ();
  // 将路由器LSA添加到LS更新消息中
  lsUpdate->AddLsa (m_routerLsdb[m_routerId.Get ()]);
  // 通过洪泛方式发送LS更新消息，0表示从所有接口发送
  FloodLsu (0, lsUpdate);
}

// 重新计算L1摘要LSA的方法
void
OspfApp::RecomputeL1SummaryLsa ()
{
  // NS_LOG_FUNCTION宏用于记录函数调用信息
  NS_LOG_FUNCTION (this);

  // 构建L1摘要LSA的键值
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::L1SummaryLSAs, m_routerId.Get (), m_routerId.Get ());

  // 如果最小LSA间隔时间非零，则记录当前时间为上次LSA生成时间
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }

  // 如果序列号映射中不存在此LSA键，则初始化序号为0
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = 0;
    }

  // 递增LSA序列号
  m_seqNumbers[lsaKey]++;

  // 获取新的L1摘要LSA
  Ptr<L1SummaryLsa> l1SummaryLsa = GetL1SummaryLsa ();

  // 创建LSA头部
  LsaHeader lsaHeader (lsaKey);
  // 设置LSA长度为基本长度20字节加上L1摘要LSA的序列化大小
  lsaHeader.SetLength (20 + l1SummaryLsa->GetSerializedSize ());
  // 设置LSA序列号
  lsaHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  // 将LSA头部和LSA内容存入L1摘要LSDB
  m_l1SummaryLsdb[m_routerId.Get ()] = std::make_pair (lsaHeader, l1SummaryLsa);
  // 记录L1摘要LSA进入的区域ID
  m_l1SummaryIngressArea[m_routerId.Get ()] = m_areaId;

  // 创建LS更新消息对象
  Ptr<LsUpdate> lsUpdate = Create<LsUpdate> ();
  // 将L1摘要LSA添加到LS更新消息中
  lsUpdate->AddLsa (m_l1SummaryLsdb[m_routerId.Get ()]);
  // 通过洪泛方式发送LS更新消息
  FloodLsu (0, lsUpdate);

  // 更新路由表
  UpdateRouting ();
}

// 重新计算区域LSA的方法，但当前实现中禁用了基于区域LSA的区域图代理功能
bool
OspfApp::RecomputeAreaLsa ()
{
  // 区域LSA基于区域图代理的功能已被禁用
  return false;
}

// 重新计算L2摘要LSA的方法，主要用于ABR（Area Border Router）路由器
bool
OspfApp::RecomputeL2SummaryLsa ()
{
  // NS_LOG_FUNCTION宏用于记录函数调用信息
  NS_LOG_FUNCTION (this);

  // 如果当前路由器不是ABR（区域边界路由器），则直接返回false
  if (!IsAbr ())
    {
      return false;
    }

  // 定义摘要候选结构体，包含度量值和源区域信息
  struct SummaryCandidate
  {
    uint32_t metric;       // 路由的度量值
    uint32_t sourceArea;   // 路由的源区域ID
  };
  // 创建最佳摘要映射，键为(地址、掩码、源区域)，值为摘要候选信息。
  // 将sourceArea纳入键，避免不同区域同前缀相互覆盖。
  using SummaryKey = std::tuple<uint32_t, uint32_t, uint32_t>;
  std::map<SummaryKey, SummaryCandidate> bestSummary;

  // Lambda函数用于更新最佳度量值，比较新旧度量值并保留较小者
  auto updateBestMetric = [&bestSummary] (uint32_t address, uint32_t mask, uint32_t metric,
                                          uint32_t sourceArea) {
    // 构建地址、掩码和源区域的键
    auto key = std::make_tuple (address, mask, sourceArea);
    // 查找当前键是否已存在
    auto it = bestSummary.find (key);
    // 如果不存在或新度量值更小，则更新最佳度量值
    if (it == bestSummary.end () || metric < it->second.metric)
      {
        // 存储新的最佳度量值和源区域信息
        bestSummary[key] = SummaryCandidate{metric, sourceArea};
      }
  };

  auto countPrefixLength = [] (uint32_t rawMask) -> uint32_t {
    return static_cast<uint32_t> (__builtin_popcount (rawMask));
  };

  auto maskFromPrefixLength = [] (uint32_t prefixLength) -> uint32_t {
    if (prefixLength == 0)
      {
        return 0;
      }
    if (prefixLength >= 32)
      {
        return 0xffffffffu;
      }
    return 0xffffffffu << (32 - prefixLength);
  };

  // 创建本地前缀区域映射，记录本地接口的前缀所属区域
  std::map<std::pair<uint32_t, uint32_t>, uint32_t> localPrefixArea;
  // 遍历所有OSPF接口
  for (uint32_t i = 1; i < m_ospfInterfaces.size (); ++i)
    {
      // 获取当前接口
      auto interface = m_ospfInterfaces[i];
      // 如果接口为空则跳过
      if (interface == nullptr)
        {
          continue;
        }
      // 获取接口的子网掩码
      auto mask = interface->GetMask ();
      // 获取接口的IP地址
      auto addr = interface->GetAddress ();
      // 构建地址和掩码的键对
      auto key = std::make_pair (addr.CombineMask (mask).Get (), mask.Get ());
      // 记录该前缀所属的区域ID
      localPrefixArea[key] = interface->GetArea ();
    }

  struct AreaAddressBounds
  {
    bool initialized = false;
    uint32_t minAddress = 0;
    uint32_t maxAddress = 0;
  };
  using AreaBucketKey = std::pair<uint32_t, uint8_t>; // (sourceArea, first address octet)
  std::map<AreaBucketKey, AreaAddressBounds> areaAddressBounds;

  auto makeAreaBucketKey = [] (uint32_t sourceArea, uint32_t address) -> AreaBucketKey {
    const uint8_t firstOctet = static_cast<uint8_t> (address >> 24);
    return std::make_pair (sourceArea, firstOctet);
  };

  auto updateAreaBounds = [&areaAddressBounds, &makeAreaBucketKey] (uint32_t sourceArea,
                                                                     uint32_t address) {
    auto &bounds = areaAddressBounds[makeAreaBucketKey (sourceArea, address)];
    if (!bounds.initialized)
      {
        bounds.initialized = true;
        bounds.minAddress = address;
        bounds.maxAddress = address;
        return;
      }
    bounds.minAddress = std::min (bounds.minAddress, address);
    bounds.maxAddress = std::max (bounds.maxAddress, address);
  };

  // First pass: infer a byte-aligned aggregate prefix for each (source area, address bucket).
  // This prevents mixed address families (e.g., 10.x and 192.168.x) from disabling aggregation.
  for (auto &[routerId, l1SummaryLsa] : m_l1SummaryLsdb)
    {
      auto ingressIt = m_l1SummaryIngressArea.find (routerId);
      for (auto route : l1SummaryLsa.second->GetRoutes ())
        {
          uint32_t sourceArea = route.m_sourceArea;
          if (routerId == m_routerId.Get () && sourceArea == 0)
            {
              auto prefixKey = std::make_pair (route.m_address, route.m_mask);
              auto localAreaIt = localPrefixArea.find (prefixKey);
              if (localAreaIt != localPrefixArea.end ())
                {
                  sourceArea = localAreaIt->second;
                }
            }
          else if (routerId != m_routerId.Get () && sourceArea == 0 &&
                   ingressIt != m_l1SummaryIngressArea.end ())
            {
              sourceArea = ingressIt->second;
            }
          const uint32_t normalizedAddress =
              Ipv4Address (route.m_address).CombineMask (Ipv4Mask (route.m_mask)).Get ();
          updateAreaBounds (sourceArea, normalizedAddress);
        }
    }

  std::map<AreaBucketKey, std::pair<uint32_t, uint32_t>> areaAggregatePrefix;
  for (const auto &entry : areaAddressBounds)
    {
      const AreaBucketKey bucketKey = entry.first;
      const auto &bounds = entry.second;
      if (!bounds.initialized)
        {
          continue;
        }
      const uint32_t diff = bounds.minAddress ^ bounds.maxAddress;
      const uint32_t commonPrefixLen = (diff == 0) ? 32 : static_cast<uint32_t> (__builtin_clz (diff));
      const uint32_t byteAlignedPrefixLen = (commonPrefixLen / 8) * 8;
      // Avoid advertising overly broad defaults when non-contiguous ranges are present.
      if (byteAlignedPrefixLen < 8)
        {
          continue;
        }
      const uint32_t aggregateMask = maskFromPrefixLength (byteAlignedPrefixLen);
      const uint32_t aggregatePrefix = bounds.minAddress & aggregateMask;
      areaAggregatePrefix[bucketKey] = std::make_pair (aggregatePrefix, aggregateMask);
    }

  auto applyAutoAreaAggregation = [&areaAggregatePrefix, &countPrefixLength, &makeAreaBucketKey] (
                                      uint32_t sourceArea, uint32_t address,
                                      uint32_t mask) -> std::pair<uint32_t, uint32_t> {
    const uint32_t normalizedAddress = Ipv4Address (address).CombineMask (Ipv4Mask (mask)).Get ();
    auto it = areaAggregatePrefix.find (makeAreaBucketKey (sourceArea, normalizedAddress));
    if (it == areaAggregatePrefix.end ())
      {
        return std::make_pair (address, mask);
      }
    const uint32_t aggregatePrefix = it->second.first;
    const uint32_t aggregateMask = it->second.second;
    const uint32_t routePrefixLength = countPrefixLength (mask);
    const uint32_t aggregatePrefixLength = countPrefixLength (aggregateMask);
    if (routePrefixLength <= aggregatePrefixLength)
      {
        return std::make_pair (address, mask);
      }
    if (Ipv4Address (normalizedAddress).CombineMask (Ipv4Mask (aggregateMask)).Get () != aggregatePrefix)
      {
        return std::make_pair (address, mask);
      }
    return std::make_pair (aggregatePrefix, aggregateMask);
  };

  // 创建L2摘要LSA对象
  Ptr<L2SummaryLsa> summary = Create<L2SummaryLsa> ();
  // 遍历L1摘要LSDB中的所有条目
  for (auto &[routerId, l1SummaryLsa] : m_l1SummaryLsdb)
    {
      // 查找L1摘要LSA的入口区域
      auto ingressIt = m_l1SummaryIngressArea.find (routerId);
      // 初始化基础度量值
      uint32_t baseMetric = 0;
      // 如果不是当前路由器的L1摘要LSA
      if (routerId != m_routerId.Get ())
        {
          // 如果找不到入口区域信息则跳过
          if (ingressIt == m_l1SummaryIngressArea.end ())
            {
              continue;
            }
          // 查找下一跳信息
          auto nhIt = m_l1NextHop.find (routerId);
          // 如果找不到下一跳信息则跳过
          if (nhIt == m_l1NextHop.end ())
            {
              continue;
            }
          // 设置基础度量值为下一跳度量值
          baseMetric = nhIt->second.metric;
        }
      // 遍历L1摘要LSA中的所有路由
      for (auto route : l1SummaryLsa.second->GetRoutes ())
        {
          uint32_t sourceArea = route.m_sourceArea;
          if (routerId == m_routerId.Get () && sourceArea == 0)
            {
              // 构建前缀键
              auto prefixKey = std::make_pair (route.m_address, route.m_mask);
              // 查找本地前缀区域映射
              auto localAreaIt = localPrefixArea.find (prefixKey);
              // 如果找到，则更新源区域
              if (localAreaIt != localPrefixArea.end ())
                {
                  sourceArea = localAreaIt->second;
                }
            }
          else if (routerId != m_routerId.Get () && sourceArea == 0)
            {
              // 否则使用入口区域作为源区域
              sourceArea = ingressIt->second;
            }
          const auto aggregatedPrefix =
              applyAutoAreaAggregation (sourceArea, route.m_address, route.m_mask);
          // 更新最佳度量值
          updateBestMetric (aggregatedPrefix.first, aggregatedPrefix.second,
                            baseMetric + route.m_metric, sourceArea);
        }
    }

  // 获取已连接的区域列表
  const auto attachedAreas = GetAttachedAreas ();
  auto resolveL2IngressArea = [&] (uint32_t summaryRouterId) -> std::pair<bool, uint32_t> {
    auto nhIt = m_l1NextHop.find (summaryRouterId);
    if (nhIt != m_l1NextHop.end ())
      {
        const uint32_t nhIfIndex = nhIt->second.ifIndex;
        if (nhIfIndex < m_ospfInterfaces.size () && m_ospfInterfaces[nhIfIndex] != nullptr)
          {
            return std::make_pair (true, m_ospfInterfaces[nhIfIndex]->GetArea ());
          }
      }
    auto ingressIt = m_l2SummaryIngressArea.find (summaryRouterId);
    if (ingressIt != m_l2SummaryIngressArea.end ())
      {
        return std::make_pair (true, ingressIt->second);
      }
    return std::make_pair (false, 0u);
  };

  // 重新广播远程类型3摘要，带有ABR到ABR的传输成本
  // 分割环路策略：
  //   - 只考虑有已知入口区域的摘要
  //   - 只有当此ABR至少有一个连接的区域与入口侧不同的时候才重新广播（即有另一侧可以导出）
  for (auto &[summaryRouterId, summaryLsa] : m_l2SummaryLsdb)
    {
      // 如果是当前路由器的摘要LSA则跳过
      if (summaryRouterId == m_routerId.Get ())
        {
          continue;
        }
      const auto [hasIngressArea, ingressArea] = resolveL2IngressArea (summaryRouterId);
      if (!hasIngressArea)
        {
          continue;
        }
      m_l2SummaryIngressArea[summaryRouterId] = ingressArea;

      // 检查是否有出口侧（其他区域）
      bool hasExportSide = false;
      // 遍历所有已连接的区域
      for (uint32_t areaId : attachedAreas)
        {
          // 如果发现不同区域，则设置有出口标志
          if (areaId != ingressArea)
            {
              hasExportSide = true;
              break;
            }
        }
      // 如果没有出口侧则跳过
      if (!hasExportSide)
        {
          continue;
        }
      // 查找下一跳信息
      auto nhIt = m_l1NextHop.find (summaryRouterId);
      // 如果找不到下一跳信息则跳过
      if (nhIt == m_l1NextHop.end ())
        {
          continue;
        }
      // 获取基础度量值
      const uint32_t baseMetric = nhIt->second.metric;
      // 遍历摘要LSA中的所有路由
      for (auto route : summaryLsa.second->GetRoutes ())
        {
          uint32_t sourceArea = route.m_sourceArea;
          if (sourceArea == 0)
            {
              sourceArea = ingressArea;
            }
          const auto aggregatedPrefix =
              applyAutoAreaAggregation (sourceArea, route.m_address, route.m_mask);
          // 更新最佳度量值
          updateBestMetric (aggregatedPrefix.first, aggregatedPrefix.second,
                            baseMetric + route.m_metric, sourceArea);
        }
    }

  // Drop specific prefixes when a covering summary prefix already exists.
  std::set<SummaryKey> coveredSpecificPrefixes;
  for (const auto &specificEntry : bestSummary)
    {
      const auto &specificKey = specificEntry.first;
      const uint32_t specificAddress = std::get<0> (specificKey);
      const uint32_t specificMask = std::get<1> (specificKey);
      const uint32_t specificSourceArea = std::get<2> (specificKey);
      const uint32_t specificPrefixLen = countPrefixLength (specificMask);
      for (const auto &summaryEntry : bestSummary)
        {
          const auto &summaryKey = summaryEntry.first;
          const uint32_t summaryAddress = std::get<0> (summaryKey);
          const uint32_t summaryMask = std::get<1> (summaryKey);
          const uint32_t summarySourceArea = std::get<2> (summaryKey);
          if (summarySourceArea != specificSourceArea)
            {
              continue;
            }
          const uint32_t summaryPrefixLen = countPrefixLength (summaryMask);
          if (summaryPrefixLen >= specificPrefixLen)
            {
              continue;
            }
          if ((specificAddress & summaryMask) != summaryAddress)
            {
              continue;
            }
          coveredSpecificPrefixes.insert (specificKey);
          break;
        }
    }
  for (const auto &covered : coveredSpecificPrefixes)
    {
      bestSummary.erase (covered);
    }

  // 将最佳摘要路由添加到L2摘要LSA中
  for (const auto &[prefix, candidate] : bestSummary)
    {
      const uint32_t address = std::get<0> (prefix);
      const uint32_t mask = std::get<1> (prefix);
      const uint32_t sourceArea = std::get<2> (prefix);
      // 添加摘要路由，包含地址、掩码、度量值和源区域
      summary->AddRoute (SummaryRoute (address, mask, candidate.metric, sourceArea));
    }
  
  // 设置LS ID为当前路由器ID
  const uint32_t lsId = m_routerId.Get ();
  // 检查是否已存在相同LS ID的L2摘要LSA
  if (m_l2SummaryLsdb.find (lsId) != m_l2SummaryLsdb.end ())
    {
      // 获取现有的LSA头部和LSA对象
      auto &[header, lsa] = m_l2SummaryLsdb[lsId];
      // 如果新旧LSA的路由列表相同，则无需更新，返回false
      if (lsa->GetRoutes () == summary->GetRoutes ())
        {
          return false;
        }
    }

  // 构建L2摘要LSA的键值
  auto lsaKey = std::make_tuple (LsaHeader::LsType::L2SummaryLSAs, lsId, m_routerId.Get ());

  // 如果最小LSA间隔时间非零，则记录当前时间为上次LSA生成时间
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }

  // 如果序列号映射中不存在此LSA键，则初始化序号为0
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = 0;
    }

  // 递增LSA序列号
  m_seqNumbers[lsaKey]++;

  // 创建LSA头部
  LsaHeader lsaHeader (lsaKey);
  // 设置LSA长度为基本长度20字节加上摘要LSA的序列化大小
  lsaHeader.SetLength (20 + summary->GetSerializedSize ());
  // 设置LSA序列号
  lsaHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  // 将LSA头部和LSA内容存入L2摘要LSDB
  m_l2SummaryLsdb[lsId] = std::make_pair (lsaHeader, summary);

  // 创建LS更新消息对象
  Ptr<LsUpdate> lsUpdateSummary = Create<LsUpdate> ();
  // 将L2摘要LSA添加到LS更新消息中
  lsUpdateSummary->AddLsa (m_l2SummaryLsdb[lsId]);
  // 通过洪泛方式发送LS更新消息
  FloodLsu (0, lsUpdateSummary);
  // 更新路由表
  UpdateRouting ();
  // 返回true表示成功更新了L2摘要LSA
  return true;
}

uint16_t
OspfApp::GetLsaMaxAgeSeconds () const
{
  return m_lsaMaxAgeSeconds;
}

uint16_t
OspfApp::GetLsaRefreshIntervalSeconds () const
{
  return m_lsaRefreshIntervalSeconds;
}

uint16_t
OspfApp::GetLsaMaxAgeDiffSeconds () const
{
  return m_lsaMaxAgeDiffSeconds;
}

uint16_t
OspfApp::GetInfTransDelaySeconds () const
{
  return m_infTransDelaySeconds;
}

void
OspfApp::RefreshSelfOriginatedL2SummaryLsa ()
{
  const uint32_t lsId = m_routerId.Get ();
  auto it = m_l2SummaryLsdb.find (lsId);
  if (it == m_l2SummaryLsdb.end ())
    {
      RecomputeL2SummaryLsa ();
      return;
    }

  auto lsaKey = std::make_tuple (LsaHeader::LsType::L2SummaryLSAs, lsId, m_routerId.Get ());
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = static_cast<uint16_t> (it->second.first.GetSeqNum ());
    }
  m_seqNumbers[lsaKey]++;

  LsaHeader refreshedHeader = it->second.first;
  refreshedHeader.SetLsAge (0);
  refreshedHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  refreshedHeader.SetLength (20 + it->second.second->GetSerializedSize ());

  it->second.first = refreshedHeader;

  Ptr<LsUpdate> lsUpdateSummary = Create<LsUpdate> ();
  lsUpdateSummary->AddLsa (it->second.first, it->second.second);
  FloodLsu (0, lsUpdateSummary);
  UpdateRouting ();
}

void
OspfApp::LsaRefreshTick ()
{
  if (!IsEnabled ())
    {
      return;
    }

  RecomputeRouterLsa ();
  RecomputeL1SummaryLsa ();
  if (m_enableAreaProxy && IsAbr ())
    {
      RefreshSelfOriginatedL2SummaryLsa ();
    }

  if (IsEnabled ())
    {
      m_lsaRefreshEvent = Simulator::Schedule (
          Seconds (GetLsaRefreshIntervalSeconds ()), &OspfApp::LsaRefreshTick, this);
    }
}

void
OspfApp::LsaAgingTick ()
{
  if (!IsEnabled ())
    {
      return;
    }

  auto ageAndFlush = [this] (auto &lsdb, auto onErase) {
    const uint16_t maxAge = GetLsaMaxAgeSeconds ();
    for (auto it = lsdb.begin (); it != lsdb.end ();)
      {
        auto &header = it->second.first;
        if (!header.GetDoNotAge ())
          {
            const uint16_t currentAge = header.GetLsAge ();
            if (currentAge < maxAge)
              {
                const uint32_t nextAge = std::min<uint32_t> (currentAge + 1, maxAge);
                header.SetLsAge (static_cast<uint16_t> (nextAge));
              }
          }

        if (header.GetLsAge () < maxAge)
          {
            ++it;
            continue;
          }

        header.SetLsAge (maxAge);
        m_seqNumbers[header.GetKey ()] = static_cast<uint16_t> (header.GetSeqNum ());

        Ptr<LsUpdate> flush = Create<LsUpdate> ();
        flush->AddLsa (header, it->second.second);
        FloodLsu (0, flush);

        const uint32_t removedLsId = it->first;
        it = lsdb.erase (it);
        onErase (removedLsId);
      }
  };

  ageAndFlush (m_routerLsdb, [this] (uint32_t) { ScheduleUpdateL1ShortestPath (); });
  ageAndFlush (m_l1SummaryLsdb, [this] (uint32_t lsId) {
    m_l1SummaryIngressArea.erase (lsId);
    if (m_enableAreaProxy && IsAbr ())
      {
        ThrottledRecomputeL2SummaryLsa ();
      }
    UpdateRouting ();
  });
  ageAndFlush (m_areaLsdb, [this] (uint32_t) { ScheduleUpdateL2ShortestPath (); });
  ageAndFlush (m_l2SummaryLsdb, [this] (uint32_t lsId) {
    m_l2SummaryIngressArea.erase (lsId);
    UpdateRouting ();
  });

  if (IsEnabled ())
    {
      m_lsaAgingEvent = Simulator::Schedule (Seconds (1), &OspfApp::LsaAgingTick, this);
    }
}

} // namespace ns3
