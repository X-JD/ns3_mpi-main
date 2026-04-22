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
  // ifIndex: 接收消息的接口索引
  // ipHeader: IP报头信息
  // ospfHeader: OSPF报头信息
  // lsr: 链路状态请求消息的智能指针
  m_lsa->HandleLsr (ifIndex, ipHeader, ospfHeader, lsr);
}

// 处理链路状态更新（LSU）消息的方法
void
OspfApp::HandleLsu (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader, Ptr<LsUpdate> lsu)
{
  // 将LSU消息的处理委托给LSA管理器对象
  // ifIndex: 接收消息的接口索引
  // ipHeader: IP报头信息
  // ospfHeader: OSPF报头信息
  // lsu: 链路状态更新消息的智能指针
  m_lsa->HandleLsu (ifIndex, ipHeader, ospfHeader, lsu);
}

// 处理链路状态通告（LSA）消息的方法
void
OspfApp::HandleLsa (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                    LsaHeader lsaHeader, Ptr<Lsa> lsa)
{
  // NS_LOG_FUNCTION宏用于记录函数调用信息，包括当前对象、接口索引、OSPF路由器ID和IP源地址
  NS_LOG_FUNCTION (this << ifIndex << Ipv4Address (ospfHeader.GetRouterId ())
                        << ipHeader.GetSource ());
  // 将LSA消息的处理委托给LSA管理器对象
  // ifIndex: 接收消息的接口索引
  // ipHeader: IP报头信息
  // ospfHeader: OSPF报头信息
  // lsaHeader: LSA头部信息
  // lsa: LSA内容的智能指针
  m_lsa->HandleLsa (ifIndex, ipHeader, ospfHeader, lsaHeader, lsa);
}

// 处理LSA对象的方法，接收LSA头部和LSA指针
void
OspfApp::ProcessLsa (LsaHeader lsaHeader, Ptr<Lsa> lsa)
{
  // NS_LOG_FUNCTION宏用于记录函数调用信息
  NS_LOG_FUNCTION (this);
  // 将LSA处理委托给LSA管理器对象
  // lsaHeader: LSA头部信息
  // lsa: LSA内容的智能指针
  m_lsa->ProcessLsa (lsaHeader, lsa);
}

// 处理LSA对象的方法，接收LSA头部和LSA指针的配对
void
OspfApp::ProcessLsa (std::pair<LsaHeader, Ptr<Lsa>> lsa)
{
  // 将LSA处理委托给LSA管理器对象
  // lsa: 包含LSA头部和LSA指针的配对对象
  m_lsa->ProcessLsa (lsa);
}

// 处理链路状态确认（LSAck）消息的方法
void
OspfApp::HandleLsAck (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                      Ptr<LsAck> lsAck)
{
  // 将LSAck消息的处理委托给LSA管理器对象
  // ifIndex: 接收消息的接口索引
  // ipHeader: IP报头信息
  // ospfHeader: OSPF报头信息
  // lsAck: 链路状态确认消息的智能指针
  m_lsa->HandleLsAck (ifIndex, ipHeader, ospfHeader, lsAck);
}

// 根据LSA键值获取LSA的方法
std::pair<LsaHeader, Ptr<Lsa>>
OspfApp::FetchLsa (LsaHeader::LsaKey lsaKey)
{
  // 从LSA键值中提取LS ID（链路状态ID）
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

} // namespace ns3
