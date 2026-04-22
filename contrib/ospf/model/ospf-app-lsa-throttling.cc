/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"

namespace ns3 {

// 返回当前LSA节流统计信息的函数，获取LSA节流过程中的各种统计计数器值
OspfApp::LsaThrottleStats
OspfApp::GetLsaThrottleStats () const
{
  // 创建一个LsaThrottleStats结构体实例，用于存储统计信息
  LsaThrottleStats stats;
  // 将成员变量m_lsaThrottleRecomputeTriggers的值赋给stats结构体的recomputeTriggers字段
  stats.recomputeTriggers = m_lsaThrottleRecomputeTriggers;
  // 将成员变量m_lsaThrottleImmediate的值赋给stats结构体的immediate字段
  stats.immediate = m_lsaThrottleImmediate;
  // 将成员变量m_lsaThrottleDeferredScheduled的值赋给stats结构体的deferredScheduled字段
  stats.deferredScheduled = m_lsaThrottleDeferredScheduled;
  // 将成员变量m_lsaThrottleSuppressed的值赋给stats结构体的suppressed字段
  stats.suppressed = m_lsaThrottleSuppressed;
  // 将成员变量m_lsaThrottleCancelledPending的值赋给stats结构体的cancelledPending字段
  stats.cancelledPending = m_lsaThrottleCancelledPending;
  // 返回填充好的统计信息结构体
  return stats;
}

// 重置LSA节流统计信息的函数，将所有统计计数器归零
void
OspfApp::ResetLsaThrottleStats ()
{
  // 将LSA重新计算触发计数器设置为0
  m_lsaThrottleRecomputeTriggers = 0;
  // 将立即发送计数器设置为0
  m_lsaThrottleImmediate = 0;
  // 将延迟调度计数器设置为0
  m_lsaThrottleDeferredScheduled = 0;
  // 将抑制计数器设置为0
  m_lsaThrottleSuppressed = 0;
  // 将取消待处理计数器设置为0
  m_lsaThrottleCancelledPending = 0;
}

// 计算LSA节流延迟时间的函数，返回指定LSA下次发送需要等待的时间
Time
OspfApp::GetLsaThrottleDelay (const LsaHeader::LsaKey &lsaKey)
{
  // 检查最小LS间隔是否为零，如果是则无需节流，直接返回0延迟
  if (m_minLsInterval.IsZero ())
    {
      // 返回零时间延迟
      return Time (0);
    }

  // 在LSA最后发送时间映射表中查找指定LSA键对应的迭代器
  auto lastIt = m_lastLsaOriginationTime.find (lsaKey);
  // 如果找到了该LSA的最后发送时间记录
  if (lastIt != m_lastLsaOriginationTime.end ())
    {
      // 计算从上次发送到现在经过的时间
      Time elapsed = Simulator::Now () - lastIt->second;
      // 如果经过的时间小于最小LS间隔，则需要延迟发送
      if (elapsed < m_minLsInterval)
        {
          // 返回还需要等待的时间（最小间隔减去已过去的时间）
          return m_minLsInterval - elapsed;
        }
    }
  // 如果不需要延迟或未找到上次发送记录，返回零延迟
  return Time (0);
}

// 清理节流事件的函数，移除已完成的LSA重新生成调度事件
void
OspfApp::CleanupThrottleEvent (const LsaHeader::LsaKey &lsaKey)
{
  // 在待处理LSA重新生成映射表中查找指定LSA键对应的迭代器
  auto it = m_pendingLsaRegeneration.find (lsaKey);
  // 如果找到了该LSA的待处理事件，并且该事件已经不再运行（已完成或被取消）
  if (it != m_pendingLsaRegeneration.end () && !it->second.IsRunning ())
    {
      // 从待处理LSA重新生成映射表中删除该事件
      m_pendingLsaRegeneration.erase (it);
    }
}

// 包装方法，用于将返回bool类型的函数适配为ns-3.35 Simulator::Schedule可用的void类型函数
void
OspfApp::RecomputeAreaLsaWrapper ()
{
  // 调用实际的区域LSA重新计算函数
  RecomputeAreaLsa ();
}

// 包装方法，用于将返回bool类型的函数适配为ns-3.35 Simulator::Schedule可用的void类型函数
void
OspfApp::RecomputeL2SummaryLsaWrapper ()
{
  // 调用实际的L2摘要LSA重新计算函数
  RecomputeL2SummaryLsa ();
}

// 节流版路由器LSA重新计算函数，实施LSA发送节流策略
void
OspfApp::ThrottledRecomputeRouterLsa ()
{
  // 使用NS_LOG_FUNCTION宏记录函数调用日志，便于调试
  NS_LOG_FUNCTION (this);
  // 创建路由器LSA的键值，包含LS类型、发起路由器ID和广告路由器ID
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::RouterLSAs, m_routerId.Get (), m_routerId.Get ());

  // 清理过期的LSA重新生成事件，释放已完成的调度器事件
  CleanupThrottleEvent (lsaKey);
  // 检查是否启用了LSA节流统计功能
  if (m_enableLsaThrottleStats)
    {
      // 递增LSA重新计算触发计数器
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取指定LSA的节流延迟时间
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟时间为零，表示可以立即发送
  if (delay.IsZero ())
    {
      // 在待处理LSA重新生成映射表中查找指定LSA的迭代器
      auto pendingIt = m_pendingLsaRegeneration.find (lsaKey);
      // 如果找到了待处理的LSA重新生成事件
      if (pendingIt != m_pendingLsaRegeneration.end ())
        {
          // 取消待处理的调度器事件
          Simulator::Cancel (pendingIt->second);
          // 从待处理LSA重新生成映射表中删除该事件
          m_pendingLsaRegeneration.erase (pendingIt);
          // 如果启用了LSA节流统计功能
          if (m_enableLsaThrottleStats)
            {
              // 递增取消待处理事件计数器
              ++m_lsaThrottleCancelledPending;
            }
        }
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增立即发送计数器
          ++m_lsaThrottleImmediate;
        }
      // 立即重新计算路由器LSA
      RecomputeRouterLsa ();
    }
  // 如果延迟时间非零，且该LSA没有待处理的重新生成事件
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 使用NS_LOG_INFO宏记录LSA被节流的信息日志
      NS_LOG_INFO ("Router-LSA throttled, deferring by " << delay.As (Time::MS));
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增延迟调度计数器
          ++m_lsaThrottleDeferredScheduled;
        }
      // 在待处理LSA重新生成映射表中为该LSA安排延迟执行的调度器事件
      m_pendingLsaRegeneration[lsaKey] =
          Simulator::Schedule (delay, &OspfApp::RecomputeRouterLsa, this);
    }
  // 如果延迟时间非零，但该LSA已经有待处理的重新生成事件（新请求被抑制）
  else
    {
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增抑制计数器
          ++m_lsaThrottleSuppressed;
        }
    }
}

// 节流版L1摘要LSA重新计算函数，实施LSA发送节流策略
void
OspfApp::ThrottledRecomputeL1SummaryLsa ()
{
  // 使用NS_LOG_FUNCTION宏记录函数调用日志，便于调试
  NS_LOG_FUNCTION (this);
  // 创建L1摘要LSA的键值，包含LS类型、发起路由器ID和广告路由器ID
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::L1SummaryLSAs, m_routerId.Get (), m_routerId.Get ());

  // 清理过期的LSA重新生成事件，释放已完成的调度器事件
  CleanupThrottleEvent (lsaKey);
  // 检查是否启用了LSA节流统计功能
  if (m_enableLsaThrottleStats)
    {
      // 递增LSA重新计算触发计数器
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取指定LSA的节流延迟时间
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟时间为零，表示可以立即发送
  if (delay.IsZero ())
    {
      // 在待处理LSA重新生成映射表中查找指定LSA的迭代器
      auto pendingIt = m_pendingLsaRegeneration.find (lsaKey);
      // 如果找到了待处理的LSA重新生成事件
      if (pendingIt != m_pendingLsaRegeneration.end ())
        {
          // 取消待处理的调度器事件
          Simulator::Cancel (pendingIt->second);
          // 从待处理LSA重新生成映射表中删除该事件
          m_pendingLsaRegeneration.erase (pendingIt);
          // 如果启用了LSA节流统计功能
          if (m_enableLsaThrottleStats)
            {
              // 递增取消待处理事件计数器
              ++m_lsaThrottleCancelledPending;
            }
        }
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增立即发送计数器
          ++m_lsaThrottleImmediate;
        }
      // 立即重新计算L1摘要LSA
      RecomputeL1SummaryLsa ();
    }
  // 如果延迟时间非零，且该LSA没有待处理的重新生成事件
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 使用NS_LOG_INFO宏记录LSA被节流的信息日志
      NS_LOG_INFO ("L1Summary-LSA throttled, deferring by " << delay.As (Time::MS));
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增延迟调度计数器
          ++m_lsaThrottleDeferredScheduled;
        }
      // 在待处理LSA重新生成映射表中为该LSA安排延迟执行的调度器事件
      m_pendingLsaRegeneration[lsaKey] =
          Simulator::Schedule (delay, &OspfApp::RecomputeL1SummaryLsa, this);
    }
  // 如果延迟时间非零，但该LSA已经有待处理的重新生成事件（新请求被抑制）
  else
    {
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增抑制计数器
          ++m_lsaThrottleSuppressed;
        }
    }
}

// 节流版区域LSA重新计算函数，实施LSA发送节流策略
void
OspfApp::ThrottledRecomputeAreaLsa ()
{
  // 使用NS_LOG_FUNCTION宏记录函数调用日志，便于调试
  NS_LOG_FUNCTION (this);
  // 创建区域LSA的键值，包含LS类型、区域ID和路由器ID
  auto lsaKey = std::make_tuple (LsaHeader::LsType::AreaLSAs, m_areaId, m_routerId.Get ());

  // 清理过期的LSA重新生成事件，释放已完成的调度器事件
  CleanupThrottleEvent (lsaKey);
  // 检查是否启用了LSA节流统计功能
  if (m_enableLsaThrottleStats)
    {
      // 递增LSA重新计算触发计数器
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取指定LSA的节流延迟时间
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟时间为零，表示可以立即发送
  if (delay.IsZero ())
    {
      // 在待处理LSA重新生成映射表中查找指定LSA的迭代器
      auto pendingIt = m_pendingLsaRegeneration.find (lsaKey);
      // 如果找到了待处理的LSA重新生成事件
      if (pendingIt != m_pendingLsaRegeneration.end ())
        {
          // 取消待处理的调度器事件
          Simulator::Cancel (pendingIt->second);
          // 从待处理LSA重新生成映射表中删除该事件
          m_pendingLsaRegeneration.erase (pendingIt);
          // 如果启用了LSA节流统计功能
          if (m_enableLsaThrottleStats)
            {
              // 递增取消待处理事件计数器
              ++m_lsaThrottleCancelledPending;
            }
        }
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增立即发送计数器
          ++m_lsaThrottleImmediate;
        }
      // 立即重新计算区域LSA
      RecomputeAreaLsa ();
    }
  // 如果延迟时间非零，且该LSA没有待处理的重新生成事件
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 使用NS_LOG_INFO宏记录LSA被节流的信息日志
      NS_LOG_INFO ("Area-LSA throttled, deferring by " << delay.As (Time::MS));
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增延迟调度计数器
          ++m_lsaThrottleDeferredScheduled;
        }
      // 在待处理LSA重新生成映射表中为该LSA安排延迟执行的调度器事件，使用包装方法
      m_pendingLsaRegeneration[lsaKey] =
          Simulator::Schedule (delay, &OspfApp::RecomputeAreaLsaWrapper, this);
    }
  // 如果延迟时间非零，但该LSA已经有待处理的重新生成事件（新请求被抑制）
  else
    {
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增抑制计数器
          ++m_lsaThrottleSuppressed;
        }
    }
}

// 节流版L2摘要LSA重新计算函数，实施LSA发送节流策略
void
OspfApp::ThrottledRecomputeL2SummaryLsa ()
{
  // 使用NS_LOG_FUNCTION宏记录函数调用日志，便于调试
  NS_LOG_FUNCTION (this);
  // 创建L2摘要LSA的键值，包含LS类型、发起路由器ID和广告路由器ID
  auto lsaKey =
      std::make_tuple (LsaHeader::LsType::L2SummaryLSAs, m_routerId.Get (), m_routerId.Get ());

  // 清理过期的LSA重新生成事件，释放已完成的调度器事件
  CleanupThrottleEvent (lsaKey);
  // 检查是否启用了LSA节流统计功能
  if (m_enableLsaThrottleStats)
    {
      // 递增LSA重新计算触发计数器
      ++m_lsaThrottleRecomputeTriggers;
    }
  // 获取指定LSA的节流延迟时间
  Time delay = GetLsaThrottleDelay (lsaKey);

  // 如果延迟时间为零，表示可以立即发送
  if (delay.IsZero ())
    {
      // 在待处理LSA重新生成映射表中查找指定LSA的迭代器
      auto pendingIt = m_pendingLsaRegeneration.find (lsaKey);
      // 如果找到了待处理的LSA重新生成事件
      if (pendingIt != m_pendingLsaRegeneration.end ())
        {
          // 取消待处理的调度器事件
          Simulator::Cancel (pendingIt->second);
          // 从待处理LSA重新生成映射表中删除该事件
          m_pendingLsaRegeneration.erase (pendingIt);
          // 如果启用了LSA节流统计功能
          if (m_enableLsaThrottleStats)
            {
              // 递增取消待处理事件计数器
              ++m_lsaThrottleCancelledPending;
            }
        }
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增立即发送计数器
          ++m_lsaThrottleImmediate;
        }
      // 立即重新计算L2摘要LSA
      RecomputeL2SummaryLsa ();
    }
  // 如果延迟时间非零，且该LSA没有待处理的重新生成事件
  else if (m_pendingLsaRegeneration.find (lsaKey) == m_pendingLsaRegeneration.end ())
    {
      // 使用NS_LOG_INFO宏记录LSA被节流的信息日志
      NS_LOG_INFO ("L2Summary-LSA throttled, deferring by " << delay.As (Time::MS));
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增延迟调度计数器
          ++m_lsaThrottleDeferredScheduled;
        }
      // 在待处理LSA重新生成映射表中为该LSA安排延迟执行的调度器事件，使用包装方法
      m_pendingLsaRegeneration[lsaKey] =
          Simulator::Schedule (delay, &OspfApp::RecomputeL2SummaryLsaWrapper, this);
    }
  // 如果延迟时间非零，但该LSA已经有待处理的重新生成事件（新请求被抑制）
  else
    {
      // 如果启用了LSA节流统计功能
      if (m_enableLsaThrottleStats)
        {
          // 递增抑制计数器
          ++m_lsaThrottleSuppressed;
        }
    }
}

} // namespace ns3
