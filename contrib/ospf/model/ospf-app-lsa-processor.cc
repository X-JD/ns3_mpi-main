/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-lsa-processor.h"

#include "ospf-app-private.h"

namespace ns3 {

// OSPF LSA处理器构造函数，初始化时接收OSPF应用程序的引用
OspfLsaProcessor::OspfLsaProcessor (OspfApp &app)
  : m_app (app)  // 将传入的应用程序引用存储到成员变量m_app中
{
}

// 处理链路状态请求（LSR）消息的方法
void
OspfLsaProcessor::HandleLsr (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                             Ptr<LsRequest> lsr)
{
  // 检查接口索引是否有效且接口是否存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 记录警告日志，LSR因无效接口索引被丢弃
      NS_LOG_WARN ("LSR dropped due to invalid ifIndex: " << ifIndex);
      return;
    }

  // 获取指定接口的指针
  auto interface = m_app.m_ospfInterfaces[ifIndex];
  // 获取接口所属区域ID
  const uint32_t localArea = interface->GetArea ();
  // 检查OSPF报头中的区域ID是否与本地接口区域匹配
  if (ospfHeader.GetArea () != localArea)
    {
      // 记录警告日志，LSA因区域不匹配被丢弃
      NS_LOG_WARN ("LSA dropped due to Area mismatch on ifIndex=" << ifIndex);
      return;
    }
  // 根据OSPF路由器ID和IP源地址获取邻居信息
  Ptr<OspfNeighbor> neighbor =
      interface->GetNeighbor (Ipv4Address (ospfHeader.GetRouterId ()), ipHeader.GetSource ());

  // 如果未找到对应邻居，则返回
  if (neighbor == nullptr)
    {
      return;
    }
  // 检查邻居状态是否至少为加载状态
  if (neighbor->GetState () < OspfNeighbor::Loading)
    {
      // 记录警告日志，收到LSR时状态未达到加载状态
      NS_LOG_WARN ("Received LSR when the state is not at least Loading");
    }
  // 基于接收到的LSR构建隐式确认的LS更新消息
  std::vector<Ptr<LsUpdate>> lsUpdates;
  Ptr<LsUpdate> lsUpdate = Create<LsUpdate> ();
  // TODO: 清理代码
  // 遍历路由器LSDB，检查LSR中请求的LSA
  for (auto &[remoteRouterId, lsa] : m_app.m_routerLsdb)
    {
      // 检查LSR是否请求了当前LSA
      if (lsr->HasLsaKey (lsa.first.GetKey ()))
        {
          // 检查LS更新包大小是否超过接口MTU限制
          if (lsUpdate->GetSerializedSize () + lsa.first.GetLength () > interface->GetMtu () - 100)
            {
              // 如果超过限制，将当前LS更新添加到向量并创建新的LS更新
              lsUpdates.emplace_back (lsUpdate);
              lsUpdate = Create<LsUpdate> ();
            }
          // 将LSA添加到LS更新中
          lsUpdate->AddLsa (lsa.first, lsa.second);
        }
    }
  // 遍历L1摘要LSDB，检查LSR中请求的LSA
  for (auto &[remoteRouterId, lsa] : m_app.m_l1SummaryLsdb)
    {
      if (lsr->HasLsaKey (lsa.first.GetKey ()))
        {
          // 检查LS更新包大小是否超过接口MTU限制
          if (lsUpdate->GetSerializedSize () + lsa.first.GetLength () > interface->GetMtu () - 100)
            {
              lsUpdates.emplace_back (lsUpdate);
              lsUpdate = Create<LsUpdate> ();
            }
          // 将LSA添加到LS更新中
          lsUpdate->AddLsa (lsa.first, lsa.second);
        }
    }
  // 遍历区域LSDB，检查LSR中请求的LSA
  for (auto &[remoteAreaId, lsa] : m_app.m_areaLsdb)
    {
      if (lsr->HasLsaKey (lsa.first.GetKey ()))
        {
          // 检查LS更新包大小是否超过接口MTU限制
          if (lsUpdate->GetSerializedSize () + lsa.first.GetLength () > interface->GetMtu () - 100)
            {
              lsUpdates.emplace_back (lsUpdate);
              lsUpdate = Create<LsUpdate> ();
            }
          // 将LSA添加到LS更新中
          lsUpdate->AddLsa (lsa.first, lsa.second);
        }
    }
  // 遍历L2摘要LSDB，检查LSR中请求的LSA
  for (auto &[remoteAreaId, lsa] : m_app.m_l2SummaryLsdb)
    {
      if (lsr->HasLsaKey (lsa.first.GetKey ()))
        {
          // 检查LS更新包大小是否超过接口MTU限制
          if (lsUpdate->GetSerializedSize () + lsa.first.GetLength () > interface->GetMtu () - 100)
            {
              lsUpdates.emplace_back (lsUpdate);
              lsUpdate = Create<LsUpdate> ();
            }
          // 将LSA添加到LS更新中
          lsUpdate->AddLsa (lsa.first, lsa.second);
        }
    }
  // 将最后一个LS更新添加到向量中
  lsUpdates.emplace_back (lsUpdate);
  // 记录信息日志，显示收到的LSR和接口信息
  NS_LOG_INFO ("Received LSR (" << lsr->GetNLsaKeys () << ") from interface: " << ifIndex);
  // 发送所有LS更新消息
  for (auto lsUpdate : lsUpdates)
    {
      uint32_t lsaType = 0;
      auto lsaList = lsUpdate->GetLsaList ();
      if (!lsaList.empty ())
        {
          lsaType = static_cast<uint32_t> (lsaList[0].first.GetType ());
        }
      m_app.EmitNeighborDiag (
          ifIndex, neighbor, "TX_LSU",
          "reason=LsrResponse nLsa=" + std::to_string (lsUpdate->GetNLsa ()) +
              " lsaType=" + std::to_string (lsaType));
      // 构建OSPF数据包
      Ptr<Packet> packet = lsUpdate->ConstructPacket ();
      // 封装OSPF数据包
      EncapsulateOspfPacket (packet, m_app.m_routerId, interface->GetArea (),
                             OspfHeader::OspfType::OspfLSUpdate);
      // 隐式确认，仅发送一次
      m_app.SendToNeighbor (ifIndex, packet, neighbor);
    }
}

// 处理链路状态更新（LSU）消息的方法
void
OspfLsaProcessor::HandleLsu (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                             Ptr<LsUpdate> lsu)
{
  // 获取LSU中包含的所有LSA列表
  auto receivedLsa = lsu->GetLsaList ();
  // 遍历LSA列表并处理每个LSA
  for (auto &[lsaHeader, lsa] : receivedLsa)
    {
      // 处理LSA并在适当情况下发送确认
      HandleLsa (ifIndex, ipHeader, ospfHeader, lsaHeader, lsa);
    }
}

// 处理单个LSA消息的方法
void
OspfLsaProcessor::HandleLsa (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                             LsaHeader lsaHeader, Ptr<Lsa> lsa)
{
  // 检查接口索引是否有效且接口是否存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 记录警告日志，LSA因无效接口索引被丢弃
      NS_LOG_WARN ("LSA dropped due to invalid ifIndex: " << ifIndex);
      return;
    }

  // 获取指定接口的指针
  auto interface = m_app.m_ospfInterfaces[ifIndex];
  // 获取接口所属区域ID
  const uint32_t localArea = interface->GetArea ();
  // 检查OSPF报头中的区域ID是否与本地接口区域匹配
  if (ospfHeader.GetArea () != localArea)
    {
      // 记录警告日志，LSA因区域不匹配被丢弃
      NS_LOG_WARN ("LSA dropped due to Area mismatch on ifIndex=" << ifIndex);
      return;
    }
  // 根据OSPF路由器ID和IP源地址获取邻居信息
  Ptr<OspfNeighbor> neighbor =
      interface->GetNeighbor (Ipv4Address (ospfHeader.GetRouterId ()), ipHeader.GetSource ());

  // 如果未找到对应邻居，记录警告日志并返回
  if (neighbor == nullptr)
    {
      NS_LOG_WARN ("LSA dropped due to missing neighbor");
      return;
    }

  // 获取LSA广告路由器ID、序列号和LSA键值
  uint32_t advertisingRouter = lsaHeader.GetAdvertisingRouter ();
  uint32_t seqNum = lsaHeader.GetSeqNum ();
  LsaHeader::LsaKey lsaKey = lsaHeader.GetKey ();

  // 过滤跨区域的L2 LSA（仅在多接入广播环境中发生）
  if (neighbor->GetArea () != localArea &&
      (lsaHeader.GetType () == LsaHeader::RouterLSAs || lsaHeader.GetType () == LsaHeader::L1SummaryLSAs))
    {
      return;
    }

  // 构建LS确认数据包
  auto ackPacket = ConstructLSAckPacket (m_app.m_routerId, localArea, lsaHeader);
  // 如果LSA由接收路由器原始生成，则丢弃数据包但发送确认
  if (advertisingRouter == m_app.m_routerId.Get ())
    {
      // 记录信息日志，LSU被丢弃，因为LSU在此处起源
      NS_LOG_INFO ("LSU is dropped, received LSU has originated here");
      // 发送确认到邻居
      m_app.SendAck (ifIndex, ackPacket, neighbor->GetIpAddress ());
      return;
    }

  // 如果本地序列号映射中不存在LSA键，则初始化为0
  if (m_app.m_seqNumbers.find (lsaKey) == m_app.m_seqNumbers.end ())
    {
      m_app.m_seqNumbers[lsaKey] = 0;
    }

  // 满足LSR请求
  bool isLsrSatisfied = false;
  // 检查邻居是否处于加载状态
  if (neighbor->GetState () == OspfNeighbor::Loading)
    {
      // 获取最后发送的LSR
      auto lastLsr = neighbor->GetLastLsrSent ();
      // 检查最后发送的LSR是否包含当前LSA键
      if (lastLsr != nullptr && lastLsr->HasLsaKey (lsaHeader.GetKey ()))
        {
          // 设置LSR满足标志
          isLsrSatisfied = true;
          // 如果LSU是对LSR的隐式确认
          lastLsr->RemoveLsaKey (lsaHeader.GetKey ());
          // 如果LSR中不再包含LSA键，则发送下一个LSR
          if (lastLsr->IsLsaKeyEmpty ())
            {
              m_app.SendNextLsr (ifIndex, neighbor);
            }
        }
    }

  // 解析L2摘要LSA入口区域：
  // 优先使用当前SPF求得的到广告ABR的下一跳接口区域；
  // 若当前尚无SPF下一跳，则回退为接收接口区域。
  auto resolveL2IngressArea = [&] (uint32_t lsId) {
    auto nhIt = m_app.m_l1NextHop.find (lsId);
    if (nhIt != m_app.m_l1NextHop.end ())
      {
        const uint32_t nhIfIndex = nhIt->second.ifIndex;
        if (nhIfIndex < m_app.m_ospfInterfaces.size () && m_app.m_ospfInterfaces[nhIfIndex] != nullptr)
          {
            return m_app.m_ospfInterfaces[nhIfIndex]->GetArea ();
          }
      }
    return localArea;
  };

  // 更新L2摘要LSA入口区域的lambda函数
  auto updateL2IngressArea = [&] {
    // 获取LS ID
    const uint32_t lsId = lsaHeader.GetLsId ();
    m_app.m_l2SummaryIngressArea[lsId] = resolveL2IngressArea (lsId);
  };

  auto findLocalHeader = [&] (LsaHeader &localHeaderOut) {
    const uint32_t lsId = lsaHeader.GetLsId ();
    switch (lsaHeader.GetType ())
      {
      case LsaHeader::RouterLSAs:
        {
          auto it = m_app.m_routerLsdb.find (lsId);
          if (it != m_app.m_routerLsdb.end ())
            {
              localHeaderOut = it->second.first;
              return true;
            }
          return false;
        }
      case LsaHeader::L1SummaryLSAs:
        {
          auto it = m_app.m_l1SummaryLsdb.find (lsId);
          if (it != m_app.m_l1SummaryLsdb.end ())
            {
              localHeaderOut = it->second.first;
              return true;
            }
          return false;
        }
      case LsaHeader::AreaLSAs:
        {
          auto it = m_app.m_areaLsdb.find (lsId);
          if (it != m_app.m_areaLsdb.end ())
            {
              localHeaderOut = it->second.first;
              return true;
            }
          return false;
        }
      case LsaHeader::L2SummaryLSAs:
        {
          auto it = m_app.m_l2SummaryLsdb.find (lsId);
          if (it != m_app.m_l2SummaryLsdb.end ())
            {
              localHeaderOut = it->second.first;
              return true;
            }
          return false;
        }
      default:
        return false;
      }
  };

  auto eraseLocalLsa = [&] {
    const uint32_t lsId = lsaHeader.GetLsId ();
    switch (lsaHeader.GetType ())
      {
      case LsaHeader::RouterLSAs:
        {
          const bool removed = m_app.m_routerLsdb.erase (lsId) > 0;
          if (removed)
            {
              m_app.ScheduleUpdateL1ShortestPath ();
            }
          return removed;
        }
      case LsaHeader::L1SummaryLSAs:
        {
          const bool removed = m_app.m_l1SummaryLsdb.erase (lsId) > 0;
          if (removed)
            {
              m_app.m_l1SummaryIngressArea.erase (lsId);
              if (m_app.m_enableAreaProxy && m_app.IsAbr ())
                {
                  m_app.ThrottledRecomputeL2SummaryLsa ();
                }
              m_app.UpdateRouting ();
            }
          return removed;
        }
      case LsaHeader::AreaLSAs:
        {
          const bool removed = m_app.m_areaLsdb.erase (lsId) > 0;
          if (removed)
            {
              m_app.ScheduleUpdateL2ShortestPath ();
            }
          return removed;
        }
      case LsaHeader::L2SummaryLSAs:
        {
          const bool removed = m_app.m_l2SummaryLsdb.erase (lsId) > 0;
          if (removed)
            {
              m_app.m_l2SummaryIngressArea.erase (lsId);
              m_app.UpdateRouting ();
            }
          return removed;
        }
      default:
        return false;
      }
  };

  enum class LsaRelation
  {
    NEWER,
    SAME,
    OLDER
  };

  const uint16_t maxAge = m_app.GetLsaMaxAgeSeconds ();
  const uint16_t maxAgeDiff = m_app.GetLsaMaxAgeDiffSeconds ();

  auto compareLsaInstance = [&] (const LsaHeader &incoming, const LsaHeader &local) {
    if (incoming.GetSeqNum () > local.GetSeqNum ())
      {
        return LsaRelation::NEWER;
      }
    if (incoming.GetSeqNum () < local.GetSeqNum ())
      {
        return LsaRelation::OLDER;
      }

    const uint16_t incomingAge = incoming.GetLsAge ();
    const uint16_t localAge = local.GetLsAge ();
    if (incomingAge == localAge)
      {
        return LsaRelation::SAME;
      }
    if (incomingAge == maxAge && localAge != maxAge)
      {
        return LsaRelation::NEWER;
      }
    if (localAge == maxAge && incomingAge != maxAge)
      {
        return LsaRelation::OLDER;
      }

    const uint16_t ageDiff = (incomingAge > localAge) ? (incomingAge - localAge)
                                                      : (localAge - incomingAge);
    if (ageDiff > maxAgeDiff)
      {
        return (incomingAge < localAge) ? LsaRelation::NEWER : LsaRelation::OLDER;
      }
    return LsaRelation::SAME;
  };

  if (m_app.m_seqNumbers.find (lsaKey) == m_app.m_seqNumbers.end ())
    {
      m_app.m_seqNumbers[lsaKey] = 0;
    }

  LsaHeader localHeader;
  const bool hasLocalLsa = findLocalHeader (localHeader);
  LsaRelation relation = LsaRelation::SAME;
  if (hasLocalLsa)
    {
      relation = compareLsaInstance (lsaHeader, localHeader);
    }
  else if (seqNum > m_app.m_seqNumbers[lsaKey])
    {
      relation = LsaRelation::NEWER;
    }
  else if (seqNum < m_app.m_seqNumbers[lsaKey])
    {
      relation = LsaRelation::OLDER;
    }

  if (relation == LsaRelation::SAME)
    {
      if (lsaHeader.GetType () == LsaHeader::L2SummaryLSAs)
        {
          updateL2IngressArea ();
        }
      if (!isLsrSatisfied)
        {
          m_app.SendAck (ifIndex, ackPacket, neighbor->GetIpAddress ());
        }
      neighbor->RemoveKeyedTimeout (lsaKey);
      return;
    }

  if (relation == LsaRelation::NEWER)
    {
      const bool isMaxAge = lsaHeader.GetLsAge () >= maxAge;
      if (isMaxAge)
        {
          LsaHeader flushHeader = lsaHeader;
          flushHeader.SetLsAge (maxAge);
          m_app.m_seqNumbers[lsaKey] = static_cast<uint16_t> (flushHeader.GetSeqNum ());
          eraseLocalLsa ();
          Ptr<LsUpdate> flush = Create<LsUpdate> ();
          flush->AddLsa (flushHeader, lsa);
          m_app.FloodLsu (ifIndex, flush);
          if (!isLsrSatisfied)
            {
              m_app.SendAck (ifIndex, ackPacket, neighbor->GetIpAddress ());
            }
          neighbor->RemoveKeyedTimeout (lsaKey);
          return;
        }

      NS_LOG_INFO ("Installing new LSA: " << seqNum << " > " << m_app.m_seqNumbers[lsaKey]);
      if (lsaHeader.GetType () == LsaHeader::L1SummaryLSAs)
        {
          m_app.m_l1SummaryIngressArea[lsaHeader.GetLsId ()] = localArea;
        }
      else if (lsaHeader.GetType () == LsaHeader::L2SummaryLSAs)
        {
          updateL2IngressArea ();
        }

      ProcessLsa (lsaHeader, lsa);
      neighbor->RemoveKeyedTimeout (lsaKey);

      Ptr<LsUpdate> lsUpdate = Create<LsUpdate> ();
      lsUpdate->AddLsa (lsaHeader, lsa);
      m_app.FloodLsu (ifIndex, lsUpdate);

      if (!isLsrSatisfied)
        {
          m_app.SendAck (ifIndex, ackPacket, neighbor->GetIpAddress ());
        }
      return;
    }

  if (!isLsrSatisfied)
    {
      NS_LOG_WARN ("Received stale LSA " << seqNum << " < " << m_app.m_seqNumbers[lsaKey]);
      m_app.SendAck (ifIndex, ackPacket, neighbor->GetIpAddress ());
    }
}

// 处理LSA的方法，更新序列号并根据LSA类型调用相应处理函数
void
OspfLsaProcessor::ProcessLsa (LsaHeader lsaHeader, Ptr<Lsa> lsa)
{
  // 如果启用LSA定时日志，则记录LSA处理时间
  if (m_app.m_enableLsaTimingLog)
    {
      m_app.PrintLsaTiming (lsaHeader.GetSeqNum (), lsaHeader.GetKey (), Simulator::Now ());
    }
  // 更新序列号
  m_app.m_seqNumbers[lsaHeader.GetKey ()] = lsaHeader.GetSeqNum ();
  // 根据LSA类型进行分支处理
  switch (lsaHeader.GetType ())
    {
    // 处理路由器LSA
    case LsaHeader::RouterLSAs:
      m_app.ProcessRouterLsa (lsaHeader, DynamicCast<RouterLsa> (lsa));
      break;
    // 处理L1摘要LSA
    case LsaHeader::L1SummaryLSAs:
      m_app.ProcessL1SummaryLsa (lsaHeader, DynamicCast<L1SummaryLsa> (lsa));
      break;
    // 处理区域LSA
    case LsaHeader::AreaLSAs:
      m_app.ProcessAreaLsa (lsaHeader, DynamicCast<AreaLsa> (lsa));
      break;
    // 处理L2摘要LSA
    case LsaHeader::L2SummaryLSAs:
      m_app.ProcessL2SummaryLsa (lsaHeader, DynamicCast<L2SummaryLsa> (lsa));
      break;
    // 默认情况：处理不支持的LSA类型
    default:
      // 记录警告日志，收到不支持的LSA类型
      NS_LOG_WARN ("Received unsupport LSA type in received LS Update");
      break;
    }
}

// 处理LSA配对的方法
void
OspfLsaProcessor::ProcessLsa (std::pair<LsaHeader, Ptr<Lsa>> lsa)
{
  // 调用处理LSA头部和LSA指针的方法
  ProcessLsa (lsa.first, lsa.second);
}

// 处理LS确认（LSAck）消息的方法
void
OspfLsaProcessor::HandleLsAck (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                               Ptr<LsAck> lsAck)
{
  // 检查接口索引是否有效且接口是否存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 记录警告日志，LS确认因无效接口索引被丢弃
      NS_LOG_WARN ("LS Ack dropped due to invalid ifIndex: " << ifIndex);
      return;
    }

  // 获取指定接口的指针
  auto interface = m_app.m_ospfInterfaces[ifIndex];
  // 根据OSPF路由器ID和IP源地址获取邻居信息
  Ptr<OspfNeighbor> neighbor =
      interface->GetNeighbor (Ipv4Address (ospfHeader.GetRouterId ()), ipHeader.GetSource ());
  // 获取LS确认中的LSA头部列表
  auto lsaHeaders = lsAck->GetLsaHeaders ();
  // 如果未找到对应邻居，记录警告日志并返回
  if (neighbor == nullptr)
    {
      NS_LOG_WARN ("LS Ack dropped due to missing neighbor ("
                   << Ipv4Address (ospfHeader.GetRouterId ()) << "," << ipHeader.GetSource ()
                   << ")");
      return;
    }

  // 检查邻居状态是否至少为交换状态
  if (neighbor->GetState () < OspfNeighbor::Exchange)
    {
      // 记录警告日志，LS确认因邻居未开始交换而被丢弃
      NS_LOG_WARN ("LS Ack dropped since the neighbor hasn't started exchange ("
                   << Ipv4Address (ospfHeader.GetRouterId ()) << "," << ipHeader.GetSource ()
                   << ")");
      return;
    }

  // 遍历LS确认中的所有LSA头部
  for (auto lsaHeader : lsaHeaders)
    {
      // 如果存储的序列号已被满足，则移除超时
      if (lsaHeader.GetSeqNum () <= m_app.m_seqNumbers[lsaHeader.GetKey ()])
        {
          // 从邻居的重传定时器中移除LSA键
          bool isRemoved = neighbor->RemoveKeyedTimeout (lsaHeader.GetKey ());
          if (isRemoved)
            {
              // 记录信息日志，显示已从重传定时器移除键
              NS_LOG_INFO ("Removed key (advertising router): "
                           << Ipv4Address (lsaHeader.GetAdvertisingRouter ())
                           << " from the retx timer");
            }
          else
            {
              // 记录信息日志，显示键不存在于重传定时器中
              NS_LOG_INFO ("Key: " << Ipv4Address (lsaHeader.GetAdvertisingRouter ())
                                   << " does not exist in the retx timer");
            }
        }
    }
}

} // namespace ns3
