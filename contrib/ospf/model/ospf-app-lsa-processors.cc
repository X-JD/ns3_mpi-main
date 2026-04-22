/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"
#include "ospf-app-area-leader-controller.h"

namespace ns3 {
// 处理L1摘要LSA的方法
void
OspfApp::ProcessL1SummaryLsa (LsaHeader lsaHeader, Ptr<L1SummaryLsa> l1SummaryLsa)
{
  // 获取LSA的LS ID（链路状态ID）
  uint32_t lsId = lsaHeader.GetLsId ();

  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 将LSA头部和LSA对象存储到L1摘要LSDB中
  m_l1SummaryLsdb[lsId] = std::make_pair (lsaHeader, l1SummaryLsa);

  // 如果启用了区域代理功能且当前路由器是ABR（区域边界路由器）
  if (m_enableAreaProxy && IsAbr ())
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
          // 获取L2 LSA的LS ID（使用路由器ID）
          const uint32_t l2LsId = m_routerId.Get ();
          // 检查L2摘要LSDB中是否存在对应的LSA
          if (m_l2SummaryLsdb.find (l2LsId) != m_l2SummaryLsdb.end ())
            {
              // 获取L2 LSA键字符串
              auto l2Key = m_l2SummaryLsdb[l2LsId].first.GetKey ();
              auto l2KeyString =
                  LsaHeader::GetKeyString (m_l2SummaryLsdb[l2LsId].first.GetSeqNum (), l2Key);
              // 写入L1和L2 LSA键的映射关系
              mappingLog << l1KeyString << "," << l2KeyString << std::endl;
            }
          // 关闭日志文件
          mappingLog.close ();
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

  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 将LSA头部和LSA对象存储到路由器LSDB中
  m_routerLsdb[lsId] = std::make_pair (lsaHeader, routerLsa);
  
  // 如果启用了区域代理功能
  if (m_enableAreaProxy)
    {
      // 当路由器LSDB发生变化时立即重新评估区域领导者资格
      // 以便不合格的节点可以取消待处理的区域领导者开始定时器
      if (!m_routerLsdb.empty ())
        {
          // 更新领导资格
          m_areaLeader->UpdateLeadershipEligibility ();
        }
    }

  // 如果启用了区域代理功能且当前路由器是ABR（区域边界路由器）
  if (m_enableAreaProxy && IsAbr ())
    {
      // 触发节流的L2摘要LSA重新计算
      ThrottledRecomputeL2SummaryLsa ();
    }

  // 调度L1最短路径更新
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
  // 获取LSA的LS ID（链路状态ID）
  uint32_t lsId = lsaHeader.GetLsId ();

  // 如果区域LSDB中不存在该LS ID
  if (m_areaLsdb.find (lsId) == m_areaLsdb.end ())
    {
      // 将LSA添加到区域LSDB中
      m_areaLsdb[lsId] = std::make_pair (lsaHeader, areaLsa);
      // 调度L2最短路径更新
      ScheduleUpdateL2ShortestPath ();
      return;
    }

  // 如果新LSA的序列号大于现有LSA的序列号
  if (lsaHeader.GetSeqNum () > m_areaLsdb[lsId].first.GetSeqNum ())
    {
      // 更新区域LSDB中的LSA
      m_areaLsdb[lsId] = std::make_pair (lsaHeader, areaLsa);
      // 调度L2最短路径更新
      ScheduleUpdateL2ShortestPath ();
    }
  // 如果序列号相等但新LSA的广告路由器ID小于现有LSA的广告路由器ID
  else if (lsaHeader.GetSeqNum () == m_areaLsdb[lsId].first.GetSeqNum () &&
           lsaHeader.GetAdvertisingRouter () < m_areaLsdb[lsId].first.GetAdvertisingRouter ())
    {
      // 更新区域LSDB中的LSA
      m_areaLsdb[lsId] = std::make_pair (lsaHeader, areaLsa);
      // 调度L2最短路径更新
      ScheduleUpdateL2ShortestPath ();
    }
}

// 处理L2摘要LSA的方法
void
OspfApp::ProcessL2SummaryLsa (LsaHeader lsaHeader, Ptr<L2SummaryLsa> l2SummaryLsa)
{
  // 如果未启用区域代理功能，则直接返回
  if (!m_enableAreaProxy)
    {
      return;
    }
  
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 获取LSA的LS ID（链路状态ID）
  uint32_t lsId = lsaHeader.GetLsId ();
  // 初始化更新标志为false
  bool updated = false;

  // 如果L2摘要LSDB中不存在该LS ID
  if (m_l2SummaryLsdb.find (lsId) == m_l2SummaryLsdb.end ())
    {
      // 将LSA添加到L2摘要LSDB中
      m_l2SummaryLsdb[lsId] = std::make_pair (lsaHeader, l2SummaryLsa);
      // 设置更新标志
      updated = true;
    }
  // 如果新LSA的序列号大于现有LSA的序列号
  else if (lsaHeader.GetSeqNum () > m_l2SummaryLsdb[lsId].first.GetSeqNum ())
    {
      // 更新L2摘要LSDB中的LSA
      m_l2SummaryLsdb[lsId] = std::make_pair (lsaHeader, l2SummaryLsa);
      // 设置更新标志
      updated = true;
    }
  // 如果序列号相等但新LSA的广告路由器ID小于现有LSA的广告路由器ID
  else if (lsaHeader.GetSeqNum () == m_l2SummaryLsdb[lsId].first.GetSeqNum () &&
           lsaHeader.GetAdvertisingRouter () < m_l2SummaryLsdb[lsId].first.GetAdvertisingRouter ())
    {
      // 更新L2摘要LSDB中的LSA
      m_l2SummaryLsdb[lsId] = std::make_pair (lsaHeader, l2SummaryLsa);
      // 设置更新标志
      updated = true;
    }

  // 如果没有更新，则直接返回
  if (!updated)
    {
      return;
    }

  // 如果当前路由器是ABR（区域边界路由器）
  if (IsAbr ())
    {
      // 触发节流的L2摘要LSA重新计算
      ThrottledRecomputeL2SummaryLsa ();
    }
  // 更新路由表
  UpdateRouting ();
}

// 区域领导者开始方法
void
OspfApp::AreaLeaderBegin ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 输出区域领导者开始信息到控制台
  std::cout << "Area Leader Begin " << m_areaId << ", " << m_routerId << std::endl;
  // 设置区域领导者标志为true
  m_isAreaLeader = true;
  
  // 重新计算区域LSA
  RecomputeAreaLsa ();
  // 重新计算L2摘要LSA
  RecomputeL2SummaryLsa ();
}

// 区域领导者结束方法
void
OspfApp::AreaLeaderEnd ()
{
  // 记录函数调用日志
  NS_LOG_FUNCTION (this);
  // 设置区域领导者标志为false
  m_isAreaLeader = false;
  // TODO: 区域领导者逻辑 -- 停止洪泛区域LSA和摘要LSA区域
}

} // namespace ns3
