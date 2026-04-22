/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-private.h"
#include "ospf-app-io-component.h"

namespace ns3 {
/**
 * OSPF应用层类的实现，用于处理OSPF协议的各种消息发送和接收功能
 * 包括Hello消息、确认消息、邻居通信以及LSU泛洪等功能
 */

/**
 * 发送OSPF Hello消息的方法
 * Hello消息用于发现和维护邻居关系，定期向邻居路由器发送以表明自己的存在
 */
void
OspfApp::SendHello ()
{
  // 检查Hello套接字容器是否为空，如果为空则直接返回，不执行后续操作
  if (m_helloSockets.empty ())
    return;

  // NS_LOG_FUNCTION宏用于记录函数调用日志，this指针表示当前对象实例
  NS_LOG_FUNCTION (this);

  // 检查Hello事件是否还在调度中（未过期），如果仍在调度中则发出警告并返回
  // 这是为了防止重复调度Hello消息发送事件
  if (!m_helloEvent.IsExpired ())
    {
      NS_LOG_WARN ("SendHello called while hello event is still scheduled; dropping"); // 记录警告日志
      return; // 直接返回，不执行后续发送操作
    }

  // 调用IO接口的SendHello方法实际发送Hello消息
  m_io->SendHello ();
}

/**
 * 向指定邻居发送确认消息的方法
 * @param ifIndex - 网络接口索引，标识发送消息的网络接口
 * @param ackPacket - 包含确认信息的数据包指针
 * @param remoteIp - 远程邻居路由器的IPv4地址
 */
void
OspfApp::SendAck (uint32_t ifIndex, Ptr<Packet> ackPacket, Ipv4Address remoteIp)
{
  // 检查套接字容器是否为空，如果为空则直接返回，不执行后续操作
  if (m_sockets.empty ())
    return;

  // 调用IO接口的SendAck方法向指定IP地址的邻居发送确认消息
  m_io->SendAck (ifIndex, ackPacket, remoteIp);
}

/**
 * 向指定邻居发送数据包的方法
 * @param ifIndex - 网络接口索引，标识发送消息的网络接口
 * @param packet - 要发送的数据包指针
 * @param neighbor - OSPF邻居对象的指针，包含邻居的相关信息
 */
void
OspfApp::SendToNeighbor (uint32_t ifIndex, Ptr<Packet> packet, Ptr<OspfNeighbor> neighbor)
{
  // NS_LOG_FUNCTION宏记录详细的函数调用日志，包含当前对象、路由器ID、接口索引、邻居IP地址和邻居状态
  NS_LOG_FUNCTION (this << m_routerId << ifIndex << neighbor->GetIpAddress ()
                        << neighbor->GetIpAddress () << neighbor->GetState ());

  // 调用IO接口的SendToNeighbor方法向指定邻居发送数据包
  m_io->SendToNeighbor (ifIndex, packet, neighbor);
}

/**
 * 在指定时间间隔后向邻居发送数据包的方法
 * @param interval - 时间间隔，指定延迟多久后发送数据包
 * @param ifIndex - 网络接口索引，标识发送消息的网络接口
 * @param packet - 要发送的数据包指针
 * @param neighbor - OSPF邻居对象的指针，包含邻居的相关信息
 */
void
OspfApp::SendToNeighborInterval (Time interval, uint32_t ifIndex, Ptr<Packet> packet,
                                 Ptr<OspfNeighbor> neighbor)
{
  // NS_LOG_FUNCTION宏记录函数调用日志，包含当前对象、接口索引和邻居IP地址
  NS_LOG_FUNCTION (this << ifIndex << neighbor->GetIpAddress ());

  // 调用IO接口的SendToNeighborInterval方法在指定时间间隔后向邻居发送数据包
  m_io->SendToNeighborInterval (interval, ifIndex, packet, neighbor);
}

/**
 * 基于LSA键值在指定时间间隔后向邻居发送数据包的方法
 * 主要用于LSA的可靠传输，确保特定LSA被正确接收
 * @param interval - 时间间隔，指定延迟多久后发送数据包
 * @param ifIndex - 网络接口索引，标识发送消息的网络接口
 * @param packet - 要发送的数据包指针
 * @param neighbor - OSPF邻居对象的指针，包含邻居的相关信息
 * @param lsaKey - LSA的键值，用于唯一标识LSA，包含三个组成部分
 */
void
OspfApp::SendToNeighborKeyedInterval (Time interval, uint32_t ifIndex, Ptr<Packet> packet,
                                      Ptr<OspfNeighbor> neighbor, LsaHeader::LsaKey lsaKey)
{
  // NS_LOG_FUNCTION宏记录详细的函数调用日志，包含当前对象、接口索引、邻居IP地址以及LSA键的三个组成部分
  NS_LOG_FUNCTION (this << ifIndex << neighbor->GetIpAddress () << std::get<0> (lsaKey)
                        << std::get<1> (lsaKey) << std::get<2> (lsaKey));

  // 调用IO接口的SendToNeighborKeyedInterval方法基于LSA键值在指定时间间隔后向邻居发送数据包
  m_io->SendToNeighborKeyedInterval (interval, ifIndex, packet, neighbor, lsaKey);
}

/**
 * 泛洪LSU（链路状态更新）消息的方法
 * 将LSA信息传播到所有邻居路由器，确保网络拓扑信息的一致性
 * @param inputIfIndex - 输入接口索引，标识接收LSU的接口
 * @param lsu - 链路状态更新消息的指针
 */
void
OspfApp::FloodLsu (uint32_t inputIfIndex, Ptr<LsUpdate> lsu)
{
  // 检查OSPF应用是否已启用，如果未启用则直接返回
  if (!IsEnabled ())
    {
      return;
    }
  // 检查套接字容器是否为空，如果为空则记录信息日志并返回
  if (m_sockets.empty ())
    {
      NS_LOG_INFO ("No sockets to flood LSU"); // 记录信息日志
      return;
    }
  // 检查LSU中LSA的数量，当前实现只支持包含恰好一个LSA的LSU
  if (lsu->GetNLsa () != 1)
    {
      // 记录错误日志，显示不支持的LSA数量
      NS_LOG_ERROR ("FloodLsu only supports LSU with exactly one LSA (got " << lsu->GetNLsa ()
                                                                           << ")");
      return; // 返回，不执行泛洪操作
    }
  // NS_LOG_FUNCTION宏记录函数调用日志，包含当前对象、输入接口索引和LSU中LSA的数量
  NS_LOG_FUNCTION (this << inputIfIndex << lsu->GetNLsa ());

  // 调用IO接口的FloodLsu方法实际执行LSU的泛洪操作
  m_io->FloodLsu (inputIfIndex, lsu);
}

/**
 * 处理从套接字读取到的数据的方法
 * 用于接收来自邻居路由器的消息并进行处理
 * @param socket - 接收数据的套接字指针
 */
void
OspfApp::HandleRead (Ptr<Socket> socket)
{
  // 检查OSPF应用是否已启用，如果未启用则直接返回
  if (!IsEnabled ())
    {
      return;
    }
  // 调用IO接口的HandleRead方法处理从套接字读取到的数据
  m_io->HandleRead (socket);
}


} // namespace ns3
