/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"
#include "ospf-app-lsa-processor.h"

namespace ns3 {
// 处理链路状态请求（LSR）消息的方法
void
OspfApp::HandleLsr (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                    Ptr<LsRequest> lsr)
{
  // 将LSR消息的处理委托给LSA管理器对象
  m_lsa->HandleLsr (ifIndex, ipHeader, ospfHeader, lsr);
}

// 处理链路状态更新（LSU）消息的方法
void
OspfApp::HandleLsu (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader, Ptr<LsUpdate> lsu)
{
  // 将LSU消息的处理委托给LSA管理器对象
  m_lsa->HandleLsu (ifIndex, ipHeader, ospfHeader, lsu);
}

// 处理链路状态通告（LSA）消息的方法
void
OspfApp::HandleLsa (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                    LsaHeader lsaHeader, Ptr<Lsa> lsa)
{
  // 记录函数调用日志，包含接口索引、OSPF路由器ID和IP源地址
  NS_LOG_FUNCTION (this << ifIndex << Ipv4Address (ospfHeader.GetRouterId ())
                        << ipHeader.GetSource ());
  // 将LSA消息的处理委托给LSA管理器对象
  m_lsa->HandleLsa (ifIndex, ipHeader, ospfHeader, lsaHeader, lsa);
}

// 处理LSA对象的方法，接收LSA头部和LSA指针
void
OspfApp::ProcessLsa (LsaHeader lsaHeader, Ptr<Lsa> lsa)
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 将LSA处理委托给LSA管理器对象
  m_lsa->ProcessLsa (lsaHeader, lsa);
}

// 处理LSA对象的方法，接收LSA头部和LSA指针的配对
void
OspfApp::ProcessLsa (std::pair<LsaHeader, Ptr<Lsa>> lsa)
{
  // 将LSA处理委托给LSA管理器对象
  m_lsa->ProcessLsa (lsa);
}

// 处理链路状态确认（LSAck）消息的方法
void
OspfApp::HandleLsAck (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                      Ptr<LsAck> lsAck)
{
  // 将LSAck消息的处理委托给LSA管理器对象
  m_lsa->HandleLsAck (ifIndex, ipHeader, ospfHeader, lsAck);
}

// 处理L1摘要LSA的方法
void
OspfApp::ProcessL1SummaryLsa (LsaHeader lsaHeader, Ptr<L1SummaryLsa> l1SummaryLsa)
{
  // 获取LSA的LS ID（链路状态ID）
  uint32_t lsId = lsaHeader.GetLsId ();

  // 填充AS外部LSDB
  NS_LOG_FUNCTION (this);
  // 将LSA头部和LSA对象存储到L1摘要LSDB中
  m_l1SummaryLsdb[lsId] = std::make_pair (lsaHeader, l1SummaryLsa);

  // 如果启用了区域代理功能
  if (m_enableAreaProxy)
    {
      // 如果L1前缀有变化，更新本地L2摘要LSDB条目
      // 如果自己是区域领导者，这将洪泛L2 LSA
      if (m_isAreaLeader)
        {
          // 触发节流的L2摘要LSA重新计算
          ThrottledRecomputeL2SummaryLsa ();
          // 如果启用了LSA定时日志
          if (m_enableLsaTimingLog)
            {
              // 构建日志文件路径
              std::string fullname = m_logDir + "/lsa_mapping.csv";
              // 创建或追加打开LSA映射日志文件
              auto mappingLog = std::ofstream (fullname, std::ios::app);
              // 获取L1 LSA键字符串
              auto l1Key = lsaHeader.GetKey ();
              auto l1KeyString = LsaHeader::GetKeyString (lsaHeader.GetSeqNum (), l1Key);
              // 获取L2 LSA键字符串
              auto l2Key = m_l2SummaryLsdb[m_areaId].first.GetKey ();
              auto l2KeyString =
                  LsaHeader::GetKeyString (m_l2SummaryLsdb[m_areaId].first.GetSeqNum (), l2Key);
              // 写入L1和L2 LSA键的映射关系
              mappingLog << l1KeyString << "," << l2KeyString << std::endl;
              // 关闭日志文件
              mappingLog.close ();
            }
        }
    }

  // 更新路由表
  UpdateRouting ();
}

// 处理路由器LSA的方法
void
OspfApp::ProcessRouterLsa (LsaHeader lsaHeader, Ptr<RouterLsa> routerLsa)
{
  // 获取LSA的LS ID（链路状态ID）
  uint32_t lsId = lsaHeader.GetLsId ();

  // 填充路由器LSDB
  NS_LOG_FUNCTION (this);
  // 将LSA头部和LSA对象存储到路由器LSDB中
  m_routerLsdb[lsId] = std::make_pair (lsaHeader, routerLsa);
  // 如果启用了区域代理功能
  if (m_enableAreaProxy)
    {
      // 如果区域链接有变化，更新本地区域LSDB条目
      // 如果自己是区域领导者，这将洪泛L2 LSA
      if (m_isAreaLeader)
        {
          // 触发节流的区域LSA重新计算
          ThrottledRecomputeAreaLsa ();
          // 如果启用了LSA定时日志
          if (m_enableLsaTimingLog)
            {
              // 构建日志文件路径
              std::string fullname = m_logDir + "/lsa_mapping.csv";
              // 创建或追加打开LSA映射日志文件
              auto mappingLog = std::ofstream (fullname, std::ios::app);
              // 获取L1 LSA键字符串
              auto l1Key = lsaHeader.GetKey ();
              auto l1KeyString = LsaHeader::GetKeyString (lsaHeader.GetSeqNum (), l1Key);
              // 获取L2 LSA键字符串
              auto l2Key = m_areaLsdb[m_areaId].first.GetKey ();
              auto l2KeyString =
                  LsaHeader::GetKeyString (m_areaLsdb[m_areaId].first.GetSeqNum (), l2Key);
              // 写入L1和L2 LSA键的映射关系
              mappingLog << l1KeyString << "," << l2KeyString << std::endl;
              // 关闭日志文件
              mappingLog.close ();
            }
        }

      // 如果是领导者（最低路由器ID），启动领导开始定时器
      if (m_routerLsdb.begin ()->first == m_routerId.Get ())
        {
          // 如果不是区域领导者且区域领导者开始定时器未运行
          if (!m_isAreaLeader && !m_areaLeaderBeginTimer.IsRunning ())
            {
              // 调度区域领导者开始事件
              m_areaLeaderBeginTimer = Simulator::Schedule (
                  m_routerDeadInterval + MilliSeconds (m_jitterRv->GetValue ()),
                  &OspfApp::AreaLeaderBegin, this);
            }
        }
      else
        {
          // 如果区域领导者开始定时器正在运行，则移除
          if (m_areaLeaderBeginTimer.IsRunning ())
            {
              m_areaLeaderBeginTimer.Remove ();
            }
          // 如果是区域领导者，则执行区域领导者结束操作
          if (m_isAreaLeader)
            {
              AreaLeaderEnd ();
            }
        }
    }

  // 更新路由表
  ScheduleUpdateL1ShortestPath ();
}

// 处理区域LSA的方法
void
OspfApp::ProcessAreaLsa (LsaHeader lsaHeader, Ptr<AreaLsa> areaLsa)
{
  // 如果未启用区域代理功能，则直接返回
  if (!m_enableAreaProxy)
    {
      return;
    }
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // LS ID of Type 5 LSA是起源LSA
  // 获取LSA的LS ID（链路状态ID）
  uint32_t lsId = lsaHeader.GetLsId ();

  // 如果这是此区域的第一个区域LSA
  if (m_areaLsdb.find (lsId) == m_areaLsdb.end ())
    {
      // 将LSA添加到区域LSDB中
      m_areaLsdb[lsId] = std::make_pair (lsaHeader, areaLsa);
      // 调度L2最短路径更新
      ScheduleUpdateL2ShortestPath ();
      return;
    }
  // 如果接收到的区域LSA较新且优先级更高
  if (lsaHeader.GetSeqNum () > m_areaLsdb[lsId].first.GetSeqNum ())
    {
      // 更高的序列号
      m_areaLsdb[lsId] = std::make_pair (lsaHeader, areaLsa);
      // 调度L2最短路径更新
      ScheduleUpdateL2ShortestPath ();
    }
  else if (lsaHeader.GetSeqNum () == m_areaLsdb[lsId].first.GetSeqNum () &&
           lsaHeader.GetAdvertisingRouter () < m_areaLsdb[lsId].first.GetAdvertisingRouter ())
    {
      // 平局决胜。较低的路由器ID成为领导者
      m_areaLsdb[lsId] = std::make_pair (lsaHeader, areaLsa);
      // 调度L2最短路径更新
      ScheduleUpdateL2ShortestPath ();
    }
}

// 处理L2摘要LSA的方法
void
OspfApp::ProcessL2SummaryLsa (LsaHeader lsaHeader, Ptr<L2SummaryLsa> l2SummaryLsa)
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 如果未启用区域代理功能，则直接返回
  if (!m_enableAreaProxy)
    {
      return;
    }
  // 填充前缀
  // 摘要LSA的LS ID是起源LSA
  // 获取LSA的LS ID（链路状态ID）
  uint32_t lsId = lsaHeader.GetLsId ();

  // 如果这是此区域的第一个区域LSA
  if (m_l2SummaryLsdb.find (lsId) == m_l2SummaryLsdb.end ())
    {
      // 将LSA添加到L2摘要LSDB中
      m_l2SummaryLsdb[lsId] = std::make_pair (lsaHeader, l2SummaryLsa);
      // 更新路由表
      UpdateRouting ();
      return;
    }
  // 如果接收到的区域摘要LSA较新且优先级更高
  if (lsaHeader.GetSeqNum () > m_l2SummaryLsdb[lsId].first.GetSeqNum ())
    {
      // 更高的序列号
      m_l2SummaryLsdb[lsId] = std::make_pair (lsaHeader, l2SummaryLsa);
      // 更新路由表
      UpdateRouting ();
    }
  else if (lsaHeader.GetSeqNum () == m_l2SummaryLsdb[lsId].first.GetSeqNum () &&
           lsaHeader.GetAdvertisingRouter () < m_l2SummaryLsdb[lsId].first.GetAdvertisingRouter ())
    {
      // 平局决胜。较低的路由器ID成为领导者
      m_l2SummaryLsdb[lsId] = std::make_pair (lsaHeader, l2SummaryLsa);
      // 更新路由表
      UpdateRouting ();
    }
}

// LSA
// 从LSDB获取LSA
std::pair<LsaHeader, Ptr<Lsa>>
OspfApp::FetchLsa (LsaHeader::LsaKey lsaKey)
{
  // 从LSA键中提取LS ID
  uint32_t lsId = std::get<1> (lsaKey);

  // 根据LSA类型进行分支处理
  switch (std::get<0> (lsaKey))
    {
    // 处理路由器LSA类型
    case LsaHeader::RouterLSAs:
      {
        // 在路由器LSDB中查找指定LS ID的LSA
        auto it = m_routerLsdb.find (lsId);
        // 如果未找到
        if (it == m_routerLsdb.end ())
          {
            // 记录警告日志，提示未找到指定LS ID的路由器LSA
            NS_LOG_WARN ("FetchLsa: RouterLSA not found for lsId=" << Ipv4Address (lsId));
            // 返回空的LSA头部和空指针
            return {LsaHeader (), nullptr};
          }
        // 返回找到的LSA头部和LSA对象
        return {it->second.first, it->second.second};
      }
    // 处理L1摘要LSA类型
    case LsaHeader::L1SummaryLSAs:
      {
        // 在L1摘要LSDB中查找指定LS ID的LSA
        auto it = m_l1SummaryLsdb.find (lsId);
        // 如果未找到
        if (it == m_l1SummaryLsdb.end ())
          {
            // 记录警告日志，提示未找到指定LS ID的L1摘要LSA
            NS_LOG_WARN ("FetchLsa: L1SummaryLSA not found for lsId=" << Ipv4Address (lsId));
            // 返回空的LSA头部和空指针
            return {LsaHeader (), nullptr};
          }
        // 返回找到的LSA头部和LSA对象
        return {it->second.first, it->second.second};
      }
    // 处理区域LSA类型
    case LsaHeader::AreaLSAs:
      {
        // 在区域LSDB中查找指定LS ID的LSA
        auto it = m_areaLsdb.find (lsId);
        // 如果未找到
        if (it == m_areaLsdb.end ())
          {
            // 记录警告日志，提示未找到指定LS ID的区域LSA
            NS_LOG_WARN ("FetchLsa: AreaLSA not found for lsId=" << Ipv4Address (lsId));
            // 返回空的LSA头部和空指针
            return {LsaHeader (), nullptr};
          }
        // 返回找到的LSA头部和LSA对象
        return {it->second.first, it->second.second};
      }
    // 处理L2摘要LSA类型
    case LsaHeader::L2SummaryLSAs:
      {
        // 在L2摘要LSDB中查找指定LS ID的LSA
        auto it = m_l2SummaryLsdb.find (lsId);
        // 如果未找到
        if (it == m_l2SummaryLsdb.end ())
          {
            // 记录警告日志，提示未找到指定LS ID的L2摘要LSA
            NS_LOG_WARN ("FetchLsa: L2SummaryLSA not found for lsId=" << Ipv4Address (lsId));
            // 返回空的LSA头部和空指针
            return {LsaHeader (), nullptr};
          }
        // 返回找到的LSA头部和LSA对象
        return {it->second.first, it->second.second};
      }
    // 默认情况：处理不支持的LSA类型
    default:
      // 记录警告日志，提示不支持的LSA类型
      NS_LOG_WARN ("FetchLsa: unsupported LSA type " << static_cast<uint32_t> (std::get<0> (lsaKey)));
      // 返回空的LSA头部和空指针
      return {LsaHeader (), nullptr};
    }
}
// 生成本地AS外部LSA
Ptr<L1SummaryLsa>
OspfApp::GetL1SummaryLsa ()
{
  // 创建L1摘要LSA对象
  Ptr<L1SummaryLsa> l1SummaryLsa = Create<L1SummaryLsa> ();
  // 遍历外部路由并添加到L1摘要LSA中
  for (auto &[ifIndex, dest, mask, addr, metric] : m_externalRoutes)
    {
      (void)ifIndex;
      (void)addr;
      // 添加汇总路由
      l1SummaryLsa->AddRoute (SummaryRoute (dest, mask, metric));
    }
  // 返回L1摘要LSA
  return l1SummaryLsa;
}
// 生成本地路由器LSA（包含所有区域）
Ptr<RouterLsa>
OspfApp::GetRouterLsa ()
{
  // 创建所有链接的向量
  std::vector<RouterLink> allLinks;
  // 遍历OSPF接口（从索引1开始）
  for (uint32_t i = 1; i < m_ospfInterfaces.size (); i++)
    {
      // 获取活动路由器链接
      std::vector<RouterLink> links = m_ospfInterfaces[i]->GetActiveRouterLinks ();
      // 将链接添加到总链接向量中
      for (auto l : links)
        {
          allLinks.emplace_back (l);
        }
    }
  // 记录信息日志，显示创建的路由器LSA包含的活动链接数量
  NS_LOG_INFO ("Router-LSA Created with " << allLinks.size () << " active links");
  // 构造路由器LSA
  return ConstructRouterLsa (allLinks);
}

// 为领导者生成本地区域LSA
Ptr<AreaLsa>
OspfApp::GetAreaLsa ()
{
  // <区域邻居ID，领导者的IP地址，接口度量>
  // 创建所有区域链接的向量
  std::vector<AreaLink> allAreaLinks;
  // 读取路由器LSDB并提取跨区域链接
  for (auto &[remoteRouterId, routerLsa] : m_routerLsdb)
    {
      // 获取跨区域链接
      auto crossAreaLinks = routerLsa.second->GetCrossAreaLinks ();
      // 将跨区域链接添加到总区域链接向量中
      for (auto l : crossAreaLinks)
        {
          allAreaLinks.emplace_back (l);
        }
    }
  // 记录信息日志，显示创建的区域LSA包含的活动链接数量
  NS_LOG_INFO ("Area-LSA Created with " << allAreaLinks.size () << " active links");
  // 构造区域LSA
  return ConstructAreaLsa (allAreaLinks);
}

// 重新计算路由器LSA
void
OspfApp::RecomputeRouterLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);

  // 创建LSA键
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::RouterLSAs, m_routerId.Get (), m_routerId.Get ());

  // 记录起源时间以进行节流（仅在启用时）
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }

  // 如果是新的，则初始化序列号为零
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = 0;
    }

  // 递增序列号
  m_seqNumbers[lsaKey]++;

  // 构造其路由器LSA
  Ptr<RouterLsa> routerLsa = GetRouterLsa ();

  // 将路由器LSA分配到其路由器LSDB
  LsaHeader lsaHeader (lsaKey);
  lsaHeader.SetLength (20 + routerLsa->GetSerializedSize ());
  lsaHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  m_routerLsdb[m_routerId.Get ()] = std::make_pair (lsaHeader, routerLsa);

  // 根据更新的LSDB更新路由
  ScheduleUpdateL1ShortestPath ();

  // 向邻居洪泛
  Ptr<LsUpdate> lsUpdate = Create<LsUpdate> ();
  lsUpdate->AddLsa (m_routerLsdb[m_routerId.Get ()]);
  FloodLsu (0, lsUpdate);
}

// 重新计算L1摘要LSA
void
OspfApp::RecomputeL1SummaryLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);

  // 创建LSA键
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::L1SummaryLSAs, m_routerId.Get (), m_routerId.Get ());

  // 记录起源时间以进行节流（仅在启用时）
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }

  // 如果是新的，则初始化序列号为零
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = 0;
    }

  // 递增序列号
  m_seqNumbers[lsaKey]++;

  // 构造其路由器LSA
  Ptr<L1SummaryLsa> l1SummaryLsa = GetL1SummaryLsa ();

  // 将路由器LSA分配到其路由器LSDB
  LsaHeader lsaHeader (lsaKey);
  lsaHeader.SetLength (20 + l1SummaryLsa->GetSerializedSize ());
  lsaHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  m_l1SummaryLsdb[m_routerId.Get ()] = std::make_pair (lsaHeader, l1SummaryLsa);

  // 创建包含自己的L1前缀的LSU数据包并洪泛
  Ptr<LsUpdate> lsUpdate = Create<LsUpdate> ();
  lsUpdate->AddLsa (m_l1SummaryLsdb[m_routerId.Get ()]);
  FloodLsu (0, lsUpdate);

  // 根据更新的LSDB更新路由
  UpdateRouting ();
}

// 重新计算区域LSA
bool
OspfApp::RecomputeAreaLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);

  // 构造其区域LSA
  Ptr<AreaLsa> areaLsa = GetAreaLsa ();

  // 如果区域LSDB仍反映路由器LSDB中的当前跨边界链接，则不更新
  if (m_areaLsdb.find (m_areaId) != m_areaLsdb.end () &&
      areaLsa->GetLinks () == m_areaLsdb[m_areaId].second->GetLinks ())
    {
      return false;
    }

  // 创建LSA键
  auto lsaKey = std::make_tuple (LsaHeader::LsType::AreaLSAs, m_areaId, m_routerId.Get ());

  // 记录起源时间以进行节流（仅在启用时）
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }

  // 如果是新的，则初始化序列号为零
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = 0;
    }

  // 递增序列号
  m_seqNumbers[lsaKey]++;

  // 将区域LSA分配到其区域LSDB
  LsaHeader lsaHeader (lsaKey);
  lsaHeader.SetLength (20 + areaLsa->GetSerializedSize ());
  lsaHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  m_areaLsdb[m_areaId] = std::make_pair (lsaHeader, areaLsa);

  // 洪泛LSA
  Ptr<LsUpdate> lsUpdateArea = Create<LsUpdate> ();
  lsUpdateArea->AddLsa (m_areaLsdb[m_areaId]);
  FloodLsu (0, lsUpdateArea);
  // 调度L2最短路径更新
  ScheduleUpdateL2ShortestPath ();
  return true;
}

// 重新计算L2摘要LSA
bool
OspfApp::RecomputeL2SummaryLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);

  // 构造其区域LSA
  Ptr<L2SummaryLsa> summary = Create<L2SummaryLsa> ();
  // 包含此节点自己的直连前缀（m_externalRoutes）
  for (auto &[ifIndex, dest, mask, addr, metric] : m_externalRoutes)
    {
      (void)ifIndex;
      (void)addr;
      // 添加汇总路由
      summary->AddRoute (SummaryRoute (dest, mask, metric));
    }
  // 遍历L1摘要LSDB中的所有路由
  for (auto &[routerId, l1SummaryLsa] : m_l1SummaryLsdb)
    {
      // 遍历L1摘要LSA中的所有路由
      for (auto route : l1SummaryLsa.second->GetRoutes ())
        {
          // 添加汇总路由
          summary->AddRoute (SummaryRoute (route.m_address, route.m_mask, route.m_metric));
        }
    }
  // 检查L2摘要LSDB中是否已存在对应条目
  if (m_l2SummaryLsdb.find (m_areaId) != m_l2SummaryLsdb.end ())
    {
      auto &[header, lsa] = m_l2SummaryLsdb[m_areaId];
      // 当内容没有变化时，不会生成新的前缀LSA
      if (lsa->GetRoutes () == summary->GetRoutes ())
        {
          return false;
        }
    }

  // 创建LSA键
  auto lsaKey = std::make_tuple (LsaHeader::LsType::L2SummaryLSAs, m_areaId, m_routerId.Get ());

  // 记录起源时间以进行节流（仅在启用时）
  if (!m_minLsInterval.IsZero ())
    {
      m_lastLsaOriginationTime[lsaKey] = Simulator::Now ();
    }

  // 如果是新的，则初始化序列号为零
  if (m_seqNumbers.find (lsaKey) == m_seqNumbers.end ())
    {
      m_seqNumbers[lsaKey] = 0;
    }

  // 递增序列号
  m_seqNumbers[lsaKey]++;

  // 将区域LSA分配到其区域LSDB
  LsaHeader lsaHeader (lsaKey);
  lsaHeader.SetLength (20 + summary->GetSerializedSize ());
  lsaHeader.SetSeqNum (m_seqNumbers[lsaKey]);
  m_l2SummaryLsdb[m_areaId] = std::make_pair (lsaHeader, summary);

  // 洪泛LSA
  Ptr<LsUpdate> lsUpdateSummary = Create<LsUpdate> ();
  lsUpdateSummary->AddLsa (m_l2SummaryLsdb[m_areaId]);
  FloodLsu (0, lsUpdateSummary);
  // 更新路由
  UpdateRouting ();
  return true;
}

// 更新路由表
void
OspfApp::UpdateRouting ()
{
  // 移除旧路由
  // std::cout << "路由数量: " << m_boundDevices.GetN() << std::endl;
  // 移除多余的路由条目
  while (m_routing->GetNRoutes () > m_boundDevices.GetN ())
    {
      m_routing->RemoveRoute (m_boundDevices.GetN ());
    }

  // 创建最佳目的地映射（L1和L2）
  std::map<std::pair<uint32_t, uint32_t>, std::tuple<Ipv4Address, uint32_t, uint32_t>> bestDest,
      l2BestDest;
  // 填充本地路由
  for (auto &[ifIndex, dest, mask, addr, metric] : m_externalRoutes)
    {
      // 将本地路由添加到最佳目的地映射中
      bestDest[std::make_pair (dest, mask)] =
          std::make_tuple (Ipv4Address::GetZero (), ifIndex, metric);
    }

  // 处理L1下一跳
  for (auto &[remoteRouterId, nextHop] : m_l1NextHop)
    {
      // 检查L1摘要LSDB中是否存在远程路由器ID
      if (m_l1SummaryLsdb.find (remoteRouterId) == m_l1SummaryLsdb.end ())
        {
          continue;
        }
      // 遍历L1摘要LSA中的所有路由
      for (auto route : m_l1SummaryLsdb[remoteRouterId].second->GetRoutes ())
        {
          // 创建掩码和目的地址
          auto mask = Ipv4Mask (route.m_mask);
          auto dest = Ipv4Address (route.m_address);
          // 创建键值对
          auto key = std::make_pair (dest.CombineMask (mask).Get (), mask.Get ());
          // 检查是否需要更新最佳路由
          if (bestDest.find (key) == bestDest.end () ||
              nextHop.metric < std::get<2> (bestDest[key]))
            {
              // TODO: 实现ECMP
              // 更新最佳路由
              bestDest[key] = std::make_tuple (nextHop.ipAddress, nextHop.ifIndex, nextHop.metric);
            }
        }
    }
  // 将L1路由填入路由表
  for (auto &[key, value] : bestDest)
    {
      auto &[dest, mask] = key;
      auto &[addr, ifIndex, metric] = value;
      // 添加网络路由
      m_routing->AddNetworkRouteTo (Ipv4Address (dest), Ipv4Mask (mask), addr, ifIndex, metric);
    }
  // 将L2路由填入路由表（较低优先级）
  for (auto &[remoteAreaId, l2NextHop] : m_l2NextHop)
    {
      // 跳过自身区域
      if (remoteAreaId == m_areaId)
        continue;
      // 检查L2摘要LSDB中是否存在远程区域ID
      if (m_l2SummaryLsdb.find (remoteAreaId) == m_l2SummaryLsdb.end ())
        {
          continue;
        }
      // 获取LSA头部和LSA对象
      auto header = m_l2SummaryLsdb[remoteAreaId].first;
      auto lsa = m_l2SummaryLsdb[remoteAreaId].second;
      // 检查到最短边界路由器的下一跳映射中是否存在条目
      if (m_nextHopToShortestBorderRouter.find (l2NextHop.first) ==
          m_nextHopToShortestBorderRouter.end ())
        {
          continue;
        }
      // 获取下一跳信息
      auto nextHop = m_nextHopToShortestBorderRouter[l2NextHop.first].second;
      // 更新度量值
      nextHop.metric += l2NextHop.second;
      // 遍历L2摘要LSA中的所有路由
      for (auto route : lsa->GetRoutes ())
        {
          // 创建掩码和目的地址
          auto mask = Ipv4Mask (route.m_mask);
          auto dest = Ipv4Address (route.m_address);
          // 创建键值对
          auto key = std::make_pair (dest.CombineMask (mask).Get (), mask.Get ());
          // 不与L1竞争
          if (bestDest.find (key) != bestDest.end ())
            continue;
          // 检查是否需要更新L2最佳路由
          if (l2BestDest.find (key) == l2BestDest.end () ||
              nextHop.metric + route.m_metric < std::get<2> (l2BestDest[key]))
            {
              // TODO: 实现ECMP
              // 更新L2最佳路由
              l2BestDest[key] = std::make_tuple (nextHop.ipAddress, nextHop.ifIndex,
                                                 nextHop.metric + route.m_metric);
            }
        }
    }
  // 将L2路由填入路由表
  for (auto &[key, value] : l2BestDest)
    {
      auto &[dest, mask] = key;
      auto &[addr, ifIndex, metric] = value;
      // 添加网络路由
      m_routing->AddNetworkRouteTo (Ipv4Address (dest), Ipv4Mask (mask), addr, ifIndex, metric);
    }
}

// 调度L1最短路径更新
void
OspfApp::ScheduleUpdateL1ShortestPath ()
{
  // 可以在m_shortestPathUpdateDelay至少更新一次
  if (m_updateL1ShortestPathTimeout.IsRunning ())
    {
      return;
    }
  // 调度L1最短路径更新
  m_updateL1ShortestPathTimeout =
      Simulator::Schedule (m_shortestPathUpdateDelay, &OspfApp::UpdateL1ShortestPath, this);
}

// 更新L1最短路径
void
OspfApp::UpdateL1ShortestPath ()
{
  // 距离映射
  std::unordered_map<uint32_t, uint32_t> distanceTo;
  // 前驱映射
  std::unordered_map<uint32_t, uint32_t> prevHop;
  // <距离, 下一跳>
  std::priority_queue<std::pair<uint32_t, uint32_t>, std::vector<std::pair<uint32_t, uint32_t>>,
                      std::greater<std::pair<uint32_t, uint32_t>>>
      pq;
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);

  // 清除现有的下一跳数据
  m_l1NextHop.clear ();

  // Dijkstra算法
  while (!pq.empty ())
    {
      pq.pop ();
    }
  distanceTo.clear ();
  uint32_t u, v, w;
  pq.emplace (0, m_routerId.Get ());
  distanceTo[m_routerId.Get ()] = 0;
  while (!pq.empty ())
    {
      std::tie (w, u) = pq.top ();
      pq.pop ();
      // 如果LSDB中没有该路由器的邻居，则跳过
      if (m_routerLsdb.find (u) == m_routerLsdb.end ())
        continue;

      // 遍历路由器LSA中的所有链接
      for (uint32_t i = 0; i < m_routerLsdb[u].second->GetNLink (); i++)
        {
          v = m_routerLsdb[u].second->GetLink (i).m_linkId;
          auto metric = m_routerLsdb[u].second->GetLink (i).m_metric;
          // 如果距离映射中不存在该节点或找到了更短的路径
          if (distanceTo.find (v) == distanceTo.end () || w + metric < distanceTo[v])
            {
              distanceTo[v] = w + metric;
              prevHop[v] = u;
              pq.emplace (w + metric, v);
            }
        }
    }
  // std::cout << "节点: " << GetNode()->GetId() << std::endl;
  // 每个子网的最短路径信息 -- <掩码, 下一跳, 接口, 度量>
  std::map<uint32_t, std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>> routingEntries;
  // 遍历路由器LSDB中的所有条目
  for (auto &[remoteRouterId, routerLsa] : m_routerLsdb)
    {
      // std::cout << "  目的地: " << Ipv4Address(remoteRouterId) << std::endl;

      // 没有可达路径
      if (prevHop.find (remoteRouterId) == prevHop.end ())
        {
          // std::cout << "    无路由" << std::endl;
          continue;
        }

      // 查找第一跳
      v = remoteRouterId;
      while (prevHop.find (v) != prevHop.end ())
        {
          if (prevHop[v] == m_routerId.Get ())
            {
              break;
            }
          v = prevHop[v];
        }

      // 查找下一跳的IP和接口索引
      uint32_t ifIndex = 0;
      Ipv4Address ipAddress;
      // 遍历OSPF接口
      for (uint32_t i = 1; i < m_ospfInterfaces.size (); i++)
        {
          auto neighbors = m_ospfInterfaces[i]->GetNeighbors ();
          // 遍历邻居
          for (auto n : neighbors)
            {
              if (n->GetState () < OspfNeighbor::Full)
                {
                  continue;
                }
              // 检查邻居路由器ID是否匹配
              if (n->GetRouterId ().Get () == v)
                {
                  ifIndex = i;
                  ipAddress = n->GetIpAddress ();
                  break;
                }
            }
          if (ifIndex)
            break;
        }
      // 如果接口索引为0，则记录警告
      if (ifIndex == 0)
        {
          NS_LOG_WARN ("未找到下一跳路由器ID="
                       << Ipv4Address (v) << "的完全邻居；跳过下一跳计算");
          continue;
        }

      // 填充下一跳和前缀数据
      m_l1NextHop[remoteRouterId] = NextHop (ifIndex, ipAddress, distanceTo[remoteRouterId]);
    }
  // 如果启用了区域代理功能
  if (m_enableAreaProxy)
    {
      // 获取出口路由器
      m_nextHopToShortestBorderRouter.clear ();
      // 遍历路由器LSDB中的所有条目
      for (auto &[remoteRouterId, lsa] : m_routerLsdb)
        {
          // 获取跨区域链接
          auto links = lsa.second->GetCrossAreaLinks ();
          // 跳过自身路由器
          if (m_routerId.Get () == remoteRouterId)
            {
              continue;
            }
          // 检查L1下一跳映射中是否存在该远程路由器
          if (m_l1NextHop.find (remoteRouterId) == m_l1NextHop.end ())
            continue;
          // 遍历跨区域链接
          for (auto link : links)
            {
              // 检查下一跳到最短边界路由器映射中是否存在该区域ID
              if (m_nextHopToShortestBorderRouter.find (link.m_areaId) ==
                      m_nextHopToShortestBorderRouter.end () ||
                  m_nextHopToShortestBorderRouter[link.m_areaId].second.metric >
                      m_l1NextHop[remoteRouterId].metric + link.m_metric)
                {
                  // 更新下一跳到最短边界路由器映射
                  m_nextHopToShortestBorderRouter[link.m_areaId] =
                      std::make_pair (remoteRouterId, m_l1NextHop[remoteRouterId]);
                  m_nextHopToShortestBorderRouter[link.m_areaId].second.metric += link.m_metric;
                }
            }
        }
      // 填充自身的下一跳到最短边界路由器映射
      // 当前即使有到出口路由器的直连链接也会选择最低度量
      if (m_routerLsdb.find (m_routerId.Get ()) != m_routerLsdb.end ())
        {
          auto lsaHeader = m_routerLsdb[m_routerId.Get ()].first;
          auto routerLsa = m_routerLsdb[m_routerId.Get ()].second;
          // 遍历OSPF接口
          for (uint32_t i = 1; i < m_ospfInterfaces.size (); i++)
            {
              // 遍历邻居
              for (auto neighbor : m_ospfInterfaces[i]->GetNeighbors ())
                {
                  if (neighbor->GetState () < OspfNeighbor::TwoWay)
                    {
                      continue;
                    }
                  // 检查邻居区域是否与当前区域不同
                  if (neighbor->GetArea () != m_areaId)
                    {
                      // 检查下一跳到最短边界路由器映射中是否存在该邻居区域
                      if (m_nextHopToShortestBorderRouter.find (neighbor->GetArea ()) ==
                              m_nextHopToShortestBorderRouter.end () ||
                          m_nextHopToShortestBorderRouter[neighbor->GetArea ()].second.metric >
                              m_ospfInterfaces[i]->GetMetric ())
                        {
                          // 更新下一跳到最短边界路由器映射
                          m_nextHopToShortestBorderRouter[neighbor->GetArea ()] = std::make_pair (
                              m_routerId.Get (), NextHop (i, neighbor->GetIpAddress (),
                                                          m_ospfInterfaces[i]->GetMetric ()));
                        }
                    }
                }
            }
        }
    }
  // 更新路由
  UpdateRouting ();
}

// 调度L2最短路径更新
void
OspfApp::ScheduleUpdateL2ShortestPath ()
{
  // 可以在m_shortestPathUpdateDelay至少更新一次
  if (m_updateL2ShortestPathTimeout.IsRunning ())
    {
      return;
    }
  // 调度L2最短路径更新
  m_updateL2ShortestPathTimeout =
      Simulator::Schedule (m_shortestPathUpdateDelay, &OspfApp::UpdateL2ShortestPath, this);
}

// 更新L2最短路径
void
OspfApp::UpdateL2ShortestPath ()
{
  // 距离映射
  std::unordered_map<uint32_t, uint32_t> distanceTo;
  // 前驱映射
  std::unordered_map<uint32_t, uint32_t> prevHop;
  // <距离, 下一跳>
  std::priority_queue<std::pair<uint32_t, uint32_t>, std::vector<std::pair<uint32_t, uint32_t>>,
                      std::greater<std::pair<uint32_t, uint32_t>>>
      pq;
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);

  // 清除现有的下一跳数据
  m_l2NextHop.clear ();

  // Dijkstra算法
  while (!pq.empty ())
    {
      pq.pop ();
    }
  distanceTo.clear ();
  uint32_t u, v, w;
  pq.emplace (0, m_areaId);
  distanceTo[m_areaId] = 0;
  while (!pq.empty ())
    {
      std::tie (w, u) = pq.top ();
      pq.pop ();
      // 如果LSDB中没有该路由器的邻居，则跳过
      if (m_areaLsdb.find (u) == m_areaLsdb.end ())
        continue;

      // 遍历区域LSA中的所有链接
      for (uint32_t i = 0; i < m_areaLsdb[u].second->GetNLink (); i++)
        {
          v = m_areaLsdb[u].second->GetLink (i).m_areaId;
          auto metric = m_areaLsdb[u].second->GetLink (i).m_metric;
          // 如果距离映射中不存在该节点或找到了更短的路径
          if (distanceTo.find (v) == distanceTo.end () || w + metric < distanceTo[v])
            {
              distanceTo[v] = w + metric;
              prevHop[v] = u;
              pq.emplace (w + metric, v);
            }
        }
    }
  // std::cout << "节点: " << GetNode()->GetId() << std::endl;
  // 查找最短路径和下一跳
  for (auto &[remoteAreaId, areaLsa] : m_areaLsdb)
    {
      // 没有可达路径
      if (prevHop.find (remoteAreaId) == prevHop.end ())
        {
          // std::cout << "    无路由" << std::endl;
          continue;
        }

      // 查找第一跳
      v = remoteAreaId;
      while (prevHop.find (v) != prevHop.end ())
        {
          if (prevHop[v] == m_areaId)
            {
              break;
            }
          v = prevHop[v];
        }

      // 填充下一跳和前缀数据
      for (uint32_t i = 0; i < areaLsa.second->GetNLink (); i++)
        {
          // NS_LOG_DEBUG ("添加路由: " << Ipv4Address (routerLsa.second->GetLink (i).m_linkData)
          // << ", " << ifIndex << ", " << distanceTo[areaId]);
          m_l2NextHop[remoteAreaId] = std::make_pair (v, distanceTo[remoteAreaId]);
        }
    }
  // 更新路由
  UpdateRouting ();
}

// 区域相关方法
// 区域领导者开始
void
OspfApp::AreaLeaderBegin ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 输出区域领导者开始信息
  std::cout << "Area Leader Begin " << m_areaId << ", " << m_routerId << std::endl;
  // 设置区域领导者标志为true
  m_isAreaLeader = true;
  // 区域领导者逻辑 -- 开始洪泛区域LSA和摘要LSA区域
  // 向所有接口洪泛包含区域LSA的LSU
  RecomputeAreaLsa ();

  // 洪泛L2路由前缀的区域摘要LSA
  RecomputeL2SummaryLsa ();
}


// 区域领导者结束
void
OspfApp::AreaLeaderEnd ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 设置区域领导者标志为false
  m_isAreaLeader = false;
  // TODO: 区域领导者逻辑 -- 停止洪泛区域LSA和摘要LSA区域
}

// =============================================================================
// LSA节流实现（RFC 2328 MinLSInterval）
// =============================================================================

// 获取LSA节流延迟
Time
OspfApp::GetLsaThrottleDelay (const LsaHeader::LsaKey &lsaKey)
{
  // 如果最小LS间隔时间为零，则返回零
  if (m_minLsInterval.IsZero ())
    {
      return Time (0);
    }

  // 查找上次LSA起源时间
  auto lastIt = m_lastLsaOriginationTime.find (lsaKey);
  // 如果找到了上次起源时间
  if (lastIt != m_lastLsaOriginationTime.end ())
    {
      // 计算已过去的时间
      Time elapsed = Simulator::Now () - lastIt->second;
      // 如果已过去的时间小于最小LS间隔时间
      if (elapsed < m_minLsInterval)
        {
          // 返回剩余时间
          return m_minLsInterval - elapsed;
        }
    }
  // 返回零时间
  return Time (0);
}

// 清理节流事件
void
OspfApp::CleanupThrottleEvent (const LsaHeader::LsaKey &lsaKey)
{
  // 查找待处理的LSA再生事件
  auto it = m_pendingLsaRegeneration.find (lsaKey);
  // 如果找到了事件且未运行，则清除
  if (it != m_pendingLsaRegeneration.end () && !it->second.IsRunning ())
    {
      m_pendingLsaRegeneration.erase (it);
    }
}

// 节流的路由器LSA重新计算
void
OspfApp::ThrottledRecomputeRouterLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 创建LSA键
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::RouterLSAs, m_routerId.Get (), m_routerId.Get ());

  // 清理节流事件
  CleanupThrottleEvent (lsaKey);
  // 如果启用了LSA节流统计
  if (m_enableLsaThrottleStats)
    {
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取LSA节流延迟
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟为零
  if (delay.IsZero ())
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleImmediate;
        }
      // 重新计算路由器LSA
      RecomputeRouterLsa ();
    }
  // 如果待处理的LSA再生事件中不存在该LSA键
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 记录信息日志，显示路由器LSA被节流
      NS_LOG_INFO ("Router-LSA throttled, deferring by " << delay.As (Time::MS));
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleDeferredScheduled;
        }
      // 调度路由器LSA重新计算
      m_pendingLsaRegeneration[lsaKey] =
          Simulator::Schedule (delay, &OspfApp::RecomputeRouterLsa, this);
    }
  // 如果待处理的LSA再生事件中已存在该LSA键
  else
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleSuppressed;
        }
    }
}

// 节流的L1摘要LSA重新计算
void
OspfApp::ThrottledRecomputeL1SummaryLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 创建LSA键
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::L1SummaryLSAs, m_routerId.Get (), m_routerId.Get ());

  // 清理节流事件
  CleanupThrottleEvent (lsaKey);
  // 如果启用了LSA节流统计
  if (m_enableLsaThrottleStats)
    {
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取LSA节流延迟
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟为零
  if (delay.IsZero ())
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleImmediate;
        }
      // 重新计算L1摘要LSA
      RecomputeL1SummaryLsa ();
    }
  // 如果待处理的LSA再生事件中不存在该LSA键
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 记录信息日志，显示L1摘要LSA被节流
      NS_LOG_INFO ("L1Summary-LSA throttled, deferring by " << delay.As (Time::MS));
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleDeferredScheduled;
        }
      // 调度L1摘要LSA重新计算
      m_pendingLsaRegeneration[lsaKey] =
          Simulator::Schedule (delay, &OspfApp::RecomputeL1SummaryLsa, this);
    }
  // 如果待处理的LSA再生事件中已存在该LSA键
  else
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleSuppressed;
        }
    }
}

// 节流的区域LSA重新计算
void
OspfApp::ThrottledRecomputeAreaLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 创建LSA键
  auto lsaKey = std::make_tuple (LsaHeader::LsType::AreaLSAs, m_areaId, m_routerId.Get ());

  // 清理节流事件
  CleanupThrottleEvent (lsaKey);
  // 如果启用了LSA节流统计
  if (m_enableLsaThrottleStats)
    {
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取LSA节流延迟
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟为零
  if (delay.IsZero ())
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleImmediate;
        }
      // 重新计算区域LSA
      RecomputeAreaLsa ();
    }
  // 如果待处理的LSA再生事件中不存在该LSA键
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 记录信息日志，显示区域LSA被节流
      NS_LOG_INFO ("Area-LSA throttled, deferring by " << delay.As (Time::MS));
      // 创建包装函数
      auto wrapper = [this] () { RecomputeAreaLsa (); };
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleDeferredScheduled;
        }
      // 调度区域LSA重新计算
      m_pendingLsaRegeneration[lsaKey] = Simulator::Schedule (delay, wrapper);
    }
  // 如果待处理的LSA再生事件中已存在该LSA键
  else
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleSuppressed;
        }
    }
}

// 节流的L2摘要LSA重新计算
void
OspfApp::ThrottledRecomputeL2SummaryLsa ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 创建LSA键
  auto lsaKey = std::make_tuple (LsaHeader::LsType::L2SummaryLSAs, m_areaId, m_routerId.Get ());

  // 清理节流事件
  CleanupThrottleEvent (lsaKey);
  // 如果启用了LSA节流统计
  if (m_enableLsaThrottleStats)
    {
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取LSA节流延迟
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟为零
  if (delay.IsZero ())
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleImmediate;
        }
      // 重新计算L2摘要LSA
      RecomputeL2SummaryLsa ();
    }
  // 如果待处理的LSA再生事件中不存在该LSA键
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 记录信息日志，显示L2摘要LSA被节流
      NS_LOG_INFO ("L2Summary-LSA throttled, deferring by " << delay.As (Time::MS));
      // 创建包装函数
      auto wrapper = [this] () { RecomputeL2SummaryLsa (); };
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleDeferredScheduled;
        }
      // 调度L2摘要LSA重新计算
      m_pendingLsaRegeneration[lsaKey] = Simulator::Schedule (delay, wrapper);
    }
  // 如果待处理的LSA再生事件中已存在该LSA键
  else
    {
      // 如果启用了LSA节流统计
      if (m_enableLsaThrottleStats)
        {
          ++m_lsaThrottleSuppressed;
        }
    }
}

} // namespace ns3