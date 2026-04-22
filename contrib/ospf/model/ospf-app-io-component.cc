/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-io-component.h"

#include "ospf-app-private.h"
#include "ospf-app-logging.h"
#include "packets/ospf-header.h"
#include "lsa/lsa-header.h"

namespace ns3 {

namespace {
/**
 * OSPF应用程序I/O层实现
 * 此代码实现了OSPF协议的底层网络I/O功能，包括LSA分类、数据包解析和网络通信
 */

/**
 * 根据LSA类型将其分类为L1或L2
 * IS-IS协议使用L1（区域内）和L2（区域间）路由
 * @param lsaType - LSA类型码，用于确定LSA的层次级别
 * @return 返回"L1"表示区域内LSA，"L2"表示区域间LSA，空字符串表示未知类型
 */
std::string
ClassifyLsaLevel (uint8_t lsaType)
{
  // 使用switch语句根据LSA类型码进行分类
  switch (lsaType)
    {
    // L1类型的LSA：仅在区域内传播
    case LsaHeader::RouterLSAs:     // 路由器LSA - 描述路由器的链路状态
    case LsaHeader::NetworkLSAs:    // 网络LSA - 描述多接入网络上的路由器列表
    case LsaHeader::L1SummaryLSAs:  // L1汇总LSA - 用于汇总区域内路由
      return "L1"; // 返回L1表示这是区域内LSA
    // L2类型的LSA：在区域间传播
    case LsaHeader::SummaryLSAsIP:      // IP汇总LSA - 汇总区域间IP路由
    case LsaHeader::SummaryLSAsASBR:    // ASBR汇总LSA - 汇总AS边界路由器信息
    case LsaHeader::ASExternalLSAs:     // AS外部LSA - 描述外部路由
    case LsaHeader::AreaLSAs:           // 区域LSA - 区域间路由信息
    case LsaHeader::L2SummaryLSAs:      // L2汇总LSA - L2区域间汇总信息
      return "L2"; // 返回L2表示这是区域间LSA
    default: // 处理未识别的LSA类型
      return ""; // 返回空字符串表示未知类型
    }
}

/**
 * 从完整的OSPF数据包中提取LSA级别信息
 * 此版本处理包含OSPF头部的完整数据包
 * @param packet - 指向OSPF数据包的指针
 * @param ospfType - OSPF数据包类型（LSU=4, LSAck=5）
 * @return 返回LSA的级别分类（"L1", "L2", 或 ""）
 */
std::string
ExtractLsaLevelFromPacket (Ptr<Packet> packet, uint8_t ospfType)
{
  // 检查OSPF类型是否为LSU（链路状态更新）或LSAck（链路状态确认），如果不是则返回空字符串
  if (ospfType != OspfHeader::OspfLSUpdate && ospfType != OspfHeader::OspfLSAck)
    {
      return "";
    }

  // 创建数据包副本以避免修改原始数据包
  Ptr<Packet> copy = packet->Copy ();
  
  // 移除24字节的OSPF头部以获取有效载荷
  OspfHeader ospfHeader;
  if (copy->RemoveHeader (ospfHeader) == 0)
    {
      // 如果移除头部失败（可能是无效头部），返回空字符串
      return "";
    }

  // 获取有效载荷大小，如果小于8字节则无法解析LSA类型，返回空字符串
  uint32_t payloadSize = copy->GetSize ();
  if (payloadSize < 8)
    {
      return "";
    }

  // 读取有效载荷的前几个字节
  uint8_t buffer[12]; // 缓冲区用于存储读取的数据
  uint32_t bytesToRead = std::min (payloadSize, 12u); // 读取字节数不超过有效载荷大小且最多12字节
  copy->CopyData (buffer, bytesToRead); // 从数据包复制数据到缓冲区

  if (ospfType == OspfHeader::OspfLSUpdate) // 如果是LSU（链路状态更新）类型
    {
      // LSU格式：num_lsas（4字节），然后是LSA头部
      // LSA头部格式：LS age（2字节），options（1字节），LS type（1字节），...
      if (bytesToRead >= 8) // 确保有足够的字节来读取LSA类型
        {
          // 计算LSA类型的偏移量：4字节num_lsas + 3字节（age 2字节 + options 1字节）
          uint8_t lsaType = buffer[7]; // 从缓冲区第7位置获取LSA类型
          return ClassifyLsaLevel (lsaType); // 使用分类函数确定LSA级别
        }
    }
  else if (ospfType == OspfHeader::OspfLSAck) // 如果是LSAck（链路状态确认）类型
    {
      // LSAck格式：直接包含LSA头部
      // LSA头部格式：LS age（2字节），options（1字节），LS type（1字节），...
      if (bytesToRead >= 4) // 确保有足够的字节来读取LSA类型
        {
          // LSA类型在第4字节（索引3）：age（2字节）+ options（1字节）+ type（1字节）
          uint8_t lsaType = buffer[3]; // 从缓冲区第3位置获取LSA类型
          return ClassifyLsaLevel (lsaType); // 使用分类函数确定LSA级别
        }
    }

  return ""; // 如果条件不满足，返回空字符串
}

/**
 * 从OSPF有效载荷中提取LSA级别信息
 * 此版本处理已经移除OSPF头部的有效载荷数据
 * @param payload - 指向OSPF有效载荷的指针
 * @param ospfType - OSPF数据包类型（LSU=4, LSAck=5）
 * @return 返回LSA的级别分类（"L1", "L2", 或 ""）
 */
std::string
ExtractLsaLevelFromPayload (Ptr<Packet> payload, uint8_t ospfType)
{
  // 检查OSPF类型是否为LSU（链路状态更新）或LSAck（链路状态确认），如果不是则返回空字符串
  if (ospfType != OspfHeader::OspfLSUpdate && ospfType != OspfHeader::OspfLSAck)
    {
      return "";
    }

  // 获取有效载荷大小，如果小于8字节则无法解析LSA类型，返回空字符串
  uint32_t payloadSize = payload->GetSize ();
  if (payloadSize < 8)
    {
      return "";
    }

  // 读取有效载荷的前几个字节
  uint8_t buffer[12]; // 缓冲区用于存储读取的数据
  uint32_t bytesToRead = std::min (payloadSize, 12u); // 读取字节数不超过有效载荷大小且最多12字节
  payload->CopyData (buffer, bytesToRead); // 从数据包复制数据到缓冲区

  if (ospfType == OspfHeader::OspfLSUpdate) // 如果是LSU（链路状态更新）类型
    {
      // LSU格式：num_lsas（4字节），然后是LSA头部
      // LSA头部格式：LS age（2字节），options（1字节），LS type（1字节），...
      if (bytesToRead >= 8) // 确保有足够的字节来读取LSA类型
        {
          // 计算LSA类型的偏移量：4字节num_lsas + 3字节（age 2字节 + options 1字节）
          uint8_t lsaType = buffer[7]; // 从缓冲区第7位置获取LSA类型
          return ClassifyLsaLevel (lsaType); // 使用分类函数确定LSA级别
        }
    }
  else if (ospfType == OspfHeader::OspfLSAck) // 如果是LSAck（链路状态确认）类型
    {
      // LSAck格式：直接包含LSA头部
      // LSA头部格式：LS age（2字节），options（1字节），LS type（1字节），...
      if (bytesToRead >= 4) // 确保有足够的字节来读取LSA类型
        {
          // LSA类型在第4字节（索引3）：age（2字节）+ options（1字节）+ type（1字节）
          uint8_t lsaType = buffer[3]; // 从缓冲区第3位置获取LSA类型
          return ClassifyLsaLevel (lsaType); // 使用分类函数确定LSA级别
        }
    }

  return ""; // 如果条件不满足，返回空字符串
}
} // 匿名命名空间结束

/**
 * OSPF应用程序I/O构造函数
 * 初始化OspfAppIo对象，绑定到对应的OspfApp实例
 * @param app - 引用到OspfApp实例，用于访问应用程序状态和方法
 */
OspfAppIo::OspfAppIo (OspfApp &app)
  : m_app (app) // 初始化成员变量m_app为传入的app引用
{
}

/**
 * 发送OSPF Hello消息
 * Hello消息用于发现和维护邻居关系
 */
void
OspfAppIo::SendHello ()
{
  // 检查OSPF应用是否已启用，如果没有则直接返回
  if (!m_app.IsEnabled ())
    {
      return;
    }
  // 声明一个地址变量用于存储Hello套接字的本地地址
  Address helloSocketAddress;
  // 遍历Hello套接字数组，从索引1开始（跳过索引0）
  for (uint32_t i = 1; i < m_app.m_helloSockets.size (); i++)
    {
      // 获取当前索引的套接字
      auto socket = m_app.m_helloSockets[i];
      // 检查套接字是否为空，如果是则继续下一次循环
      if (socket == nullptr)
        {
          continue;
        }
      // 检查OSPF接口是否存在，如果不存在则继续下一次循环
      if (i >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[i] == nullptr)
        {
          continue;
        }
      // 获取套接字的本地地址信息
      socket->GetSockName (helloSocketAddress);
      // 构造Hello数据包，包含路由器ID、区域ID、网络掩码、Hello间隔、死亡间隔和邻居列表
      Ptr<Packet> p = ConstructHelloPacket (
          Ipv4Address::ConvertFrom (m_app.m_routerId),         // 路由器ID转换为IPv4地址
          m_app.m_ospfInterfaces[i]->GetArea (),               // 获取接口所属区域
          m_app.m_ospfInterfaces[i]->GetMask (),               // 获取网络掩码
          m_app.m_ospfInterfaces[i]->GetHelloInterval (),      // 获取Hello消息发送间隔
          m_app.m_ospfInterfaces[i]->GetRouterDeadInterval (), // 获取路由器死亡间隔
          m_app.m_ospfInterfaces[i]->GetNeighbors ());         // 获取邻居列表
      // 触发发送跟踪回调函数
      m_app.m_txTrace (p);

      // 记录Hello数据包日志（类型1，无LSA级别）
      if (m_app.m_enablePacketLog)
        {
          m_app.m_logging->LogPacketTx (p->GetSize (), OspfHeader::OspfHello, "");
        }

      // 如果Hello地址是有效的IPv4地址，则发送带地址信息的数据包
      if (Ipv4Address::IsMatchingType (m_app.m_helloAddress))
        {
          m_app.m_txTraceWithAddresses (
              p, // 要发送的数据包
              helloSocketAddress, // 本地地址
              InetSocketAddress (Ipv4Address::ConvertFrom (m_app.m_helloAddress))); // 目标地址
        }
      // 通过套接字发送数据包
      socket->Send (p, 0);
      // 如果Hello地址是有效的IPv4地址，则记录发送信息日志
      if (Ipv4Address::IsMatchingType (m_app.m_helloAddress))
        {
          NS_LOG_INFO ("At time " << Simulator::Now ().As (Time::S) << " client sent "
                                  << p->GetSize () << " bytes to " << m_app.m_helloAddress
                                  << " via interface " << i << " : "
                                  << m_app.m_ospfInterfaces[i]->GetAddress ());
        }
    }
  // 如果Hello套接字数组不为空，则安排下次Hello消息的发送
  if (!m_app.m_helloSockets.empty ())
    {
      m_app.ScheduleTransmitHello (m_app.m_helloInterval); // 使用配置的Hello间隔调度下次发送
    }
}

/**
 * 发送OSPF确认消息
 * @param ifIndex - 网络接口索引，标识发送确认消息的接口
 * @param ackPacket - 要发送的确认数据包
 * @param remoteIp - 远程邻居的IP地址
 */
void
OspfAppIo::SendAck (uint32_t ifIndex, Ptr<Packet> ackPacket, Ipv4Address remoteIp)
{
  // 声明一个地址变量用于存储确认套接字的本地地址
  Address ackSocketAddress;
  // 检查接口索引是否超出范围或套接字是否为空
  if (ifIndex >= m_app.m_sockets.size () || m_app.m_sockets[ifIndex] == nullptr)
    {
      NS_LOG_WARN ("SendAck dropped (no socket) ifIndex=" << ifIndex); // 记录警告日志
      return; // 返回，不执行发送操作
    }
  // 获取指定接口索引的套接字
  auto socket = m_app.m_sockets[ifIndex];
  Ptr<OspfNeighbor> neighbor = nullptr;
  if (ifIndex < m_app.m_ospfInterfaces.size () && m_app.m_ospfInterfaces[ifIndex] != nullptr)
    {
      for (auto n : m_app.m_ospfInterfaces[ifIndex]->GetNeighbors ())
        {
          if (n != nullptr && n->GetIpAddress () == remoteIp)
            {
              neighbor = n;
              break;
            }
        }
    }

  std::string ackExtra = "ackType=0 nAck=0";
  Ptr<Packet> ackCopy = ackPacket->Copy ();
  OspfHeader ackOspfHeader;
  if (ackCopy->RemoveHeader (ackOspfHeader) != 0 &&
      ackOspfHeader.GetType () == OspfHeader::OspfLSAck)
    {
      Ptr<LsAck> lsAck = Create<LsAck> (ackCopy);
      if (lsAck != nullptr)
        {
          const uint32_t nAck = lsAck->GetNLsaHeaders ();
          uint32_t ackType = 0;
          if (nAck > 0)
            {
              ackType = lsAck->GetLsaHeader (0).GetType ();
            }
          ackExtra = "ackType=" + std::to_string (ackType) + " nAck=" + std::to_string (nAck);
        }
    }
  if (neighbor != nullptr)
    {
      m_app.EmitNeighborDiag (ifIndex, neighbor, "TX_LSACK", ackExtra);
    }
  else
    {
      m_app.EmitNeighborDiagRaw (ifIndex, Ipv4Address ("0.0.0.0"), remoteIp, OspfNeighbor::Down,
                                 "TX_LSACK", ackExtra + " note=NeighborNotFound");
    }
  // 获取套接字的本地地址信息
  socket->GetSockName (ackSocketAddress);
  // 触发发送跟踪回调函数
  m_app.m_txTrace (ackPacket);

  // 记录LSAck数据包日志（类型5，提取LSA级别）
  if (m_app.m_enablePacketLog)
    {
      // 从数据包中提取LSA级别信息
      std::string lsaLevel = ExtractLsaLevelFromPacket (ackPacket, OspfHeader::OspfLSAck);
      // 记录发送的日志信息，包括数据包大小、类型和LSA级别
      m_app.m_logging->LogPacketTx (ackPacket->GetSize (), OspfHeader::OspfLSAck, lsaLevel);
    }

  // 通过套接字向远程IP地址发送确认数据包
  socket->SendTo (ackPacket, 0, InetSocketAddress (remoteIp));

  // 记录LS确认消息发送日志
  NS_LOG_INFO ("LS Ack sent via interface " << ifIndex << " : " << remoteIp);
}

/**
 * 向指定邻居发送数据包
 * @param ifIndex - 网络接口索引，标识发送数据包的接口
 * @param packet - 要发送的数据包
 * @param neighbor - 目标邻居的指针
 */
void
OspfAppIo::SendToNeighbor (uint32_t ifIndex, Ptr<Packet> packet, Ptr<OspfNeighbor> neighbor)
{
  // 检查接口索引是否超出范围或套接字是否为空
  if (ifIndex >= m_app.m_sockets.size () || m_app.m_sockets[ifIndex] == nullptr)
    {
      return; // 如果套接字不可用，则直接返回
    }
  // 获取指定接口索引的套接字
  auto socket = m_app.m_sockets[ifIndex];
  // 触发发送跟踪回调函数
  m_app.m_txTrace (packet);

  // 为开销测量记录数据包日志（替代PCAP功能）
  if (m_app.m_enablePacketLog)
    {
      // 声明OSPF头部对象
      OspfHeader ospfHeader;
      // 从数据包中窥视（不移除）OSPF头部
      packet->PeekHeader (ospfHeader);
      // 获取OSPF数据包类型
      uint8_t ospfType = static_cast<uint8_t> (ospfHeader.GetType ());
      // 从数据包中提取LSA级别信息
      std::string lsaLevel = ExtractLsaLevelFromPacket (packet, ospfType);
      // 记录发送的日志信息
      m_app.m_logging->LogPacketTx (packet->GetSize (), ospfType, lsaLevel);
    }

  // 复制数据包并发送到邻居的IP地址
  socket->SendTo (packet->Copy (), 0, InetSocketAddress (neighbor->GetIpAddress ()));
}

/**
 * 在指定时间间隔后向邻居发送数据包
 * 用于实现周期性消息发送机制
 * @param interval - 时间间隔，在此之后重新发送数据包
 * @param ifIndex - 网络接口索引
 * @param packet - 要发送的数据包
 * @param neighbor - 目标邻居的指针
 */
void
OspfAppIo::SendToNeighborInterval (Time interval, uint32_t ifIndex, Ptr<Packet> packet,
                                   Ptr<OspfNeighbor> neighbor)
{
  // 检查套接字数组是否为空，或接口索引是否超出范围，或指定套接字是否为空
  if (m_app.m_sockets.empty () || ifIndex >= m_app.m_sockets.size () || m_app.m_sockets[ifIndex] == nullptr)
    {
      // 清除邻居的键控超时
      neighbor->ClearKeyedTimeouts ();
      return; // 返回，不执行后续操作
    }

  bool isDbd = false;
  bool isLsr = false;
  uint32_t ddSeq = 0;
  uint8_t bitI = 0;
  uint8_t bitM = 0;
  uint8_t bitMS = 0;
  uint32_t lsrCount = 0;
  bool retrans = false;
  Ptr<Packet> packetCopy = packet->Copy ();
  OspfHeader ospfHeader;
  if (packetCopy->RemoveHeader (ospfHeader) != 0)
    {
      if (ospfHeader.GetType () == OspfHeader::OspfDBD)
        {
          isDbd = true;
          Ptr<OspfDbd> dbd = Create<OspfDbd> (packetCopy);
          if (dbd != nullptr)
            {
              ddSeq = dbd->GetDDSeqNum ();
              bitI = dbd->GetBitI ();
              bitM = dbd->GetBitM ();
              bitMS = dbd->GetBitMS ();
              auto key = std::make_tuple (ifIndex, neighbor->GetRouterId ().Get (), ddSeq, bitI, bitM,
                                          bitMS);
              uint32_t &count = m_app.m_diagDbdTxCounts[key];
              retrans = (count > 0);
              count++;
              m_app.EmitNeighborDiag (
                  ifIndex, neighbor, "TX_DBD",
                  "seq=" + std::to_string (ddSeq) +
                      " bitI=" + std::to_string (bitI) +
                      " bitM=" + std::to_string (bitM) +
                      " bitMS=" + std::to_string (bitMS) +
                      " retrans=" + std::to_string (retrans ? 1 : 0));
            }
        }
      else if (ospfHeader.GetType () == OspfHeader::OspfLSRequest)
        {
          isLsr = true;
          Ptr<LsRequest> lsr = Create<LsRequest> (packetCopy);
          if (lsr != nullptr)
            {
              lsrCount = lsr->GetNLsaKeys ();
            }
        }
    }
  // 调用普通发送函数向邻居发送数据包
  SendToNeighbor (ifIndex, packet, neighbor);
  // 只有当邻居状态达到TwoWay或更高时才安排重传
  if (neighbor->GetState () >= OspfNeighbor::TwoWay)
    {
      // 安排在指定时间间隔后再次调用此函数
      auto event = Simulator::Schedule (interval, &OspfApp::SendToNeighborInterval, &m_app,
                                        interval, ifIndex, packet, neighbor);
      // 将定时事件绑定到邻居对象
      neighbor->BindTimeout (event);
      const double nextTime = (Simulator::Now () + interval).GetSeconds ();
      if (isDbd)
        {
          m_app.EmitNeighborDiag (
              ifIndex, neighbor, "SCHED_DBD_RXMT",
              "seq=" + std::to_string (ddSeq) + " next=" + std::to_string (nextTime) +
                  " intervalMs=" + std::to_string (interval.GetMilliSeconds ()));
        }
      else if (isLsr)
        {
          m_app.EmitNeighborDiag (
              ifIndex, neighbor, "SCHED_LSR_RXMT",
              "nReq=" + std::to_string (lsrCount) + " next=" + std::to_string (nextTime) +
                  " intervalMs=" + std::to_string (interval.GetMilliSeconds ()));
        }
      return; // 返回，完成周期性调度
    }
  else
    {
      // 如果邻居状态低于TwoWay，移除超时事件
      neighbor->RemoveTimeout ();
    }
}

/**
 * 基于LSA键值在指定时间间隔后向邻居发送数据包
 * 实现可靠的LSA传输机制，确保特定LSA被正确接收
 * @param interval - 时间间隔，在此之后重新发送数据包
 * @param ifIndex - 网络接口索引
 * @param packet - 要发送的数据包
 * @param neighbor - 目标邻居的指针
 * @param lsaKey - LSA的键值，用于唯一标识LSA
 */
void
OspfAppIo::SendToNeighborKeyedInterval (Time interval, uint32_t ifIndex, Ptr<Packet> packet,
                                        Ptr<OspfNeighbor> neighbor, LsaHeader::LsaKey lsaKey)
{
  // 检查套接字数组是否为空，或接口索引是否超出范围，或指定套接字是否为空
  if (m_app.m_sockets.empty () || ifIndex >= m_app.m_sockets.size () || m_app.m_sockets[ifIndex] == nullptr)
    return;
  // 调用普通发送函数向邻居发送数据包
  SendToNeighbor (ifIndex, packet, neighbor);
  // 仅当邻居状态大于等于TwoWay时才进行重传（传播延迟后可能变为Full状态）
  if (neighbor->GetState () >= OspfNeighbor::TwoWay)
    {
      // 安排在指定时间间隔后再次调用此函数
      auto event = Simulator::Schedule (interval, &OspfApp::SendToNeighborKeyedInterval, &m_app,
                                        interval, ifIndex, packet, neighbor, lsaKey);
      // 将定时事件按LSA键值绑定到邻居对象
      neighbor->BindKeyedTimeout (lsaKey, event);
    }
  else
    {
      // 如果邻居状态低于TwoWay，移除基于LSA键值的超时事件
      neighbor->RemoveKeyedTimeout (lsaKey);
    }
}

/**
 * 泛洪LSU（链路状态更新）消息到所有合适的邻居
 * 实现OSPF的LSA泛洪算法
 * @param inputIfIndex - 输入接口索引，标识接收LSU的接口
 * @param lsu - 链路状态更新对象的指针
 */
void
OspfAppIo::FloodLsu (uint32_t inputIfIndex, Ptr<LsUpdate> lsu)
{
  // 检查LSU指针是否为空，如果为空则记录警告并返回
  if (lsu == nullptr)
    {
      NS_LOG_WARN ("FloodLsu: null LSU");
      return;
    }

  // 获取LSU中LSA的数量
  const uint32_t nLsa = lsu->GetNLsa ();
  // 获取LSA列表
  auto lsaList = lsu->GetLsaList ();
  // 检查LSA数量是否为1（当前实现只支持单个LSA的LSU）
  if (nLsa != 1 || lsaList.size () != 1)
    {
      NS_LOG_WARN ("FloodLsu: dropping LSU with nLsa=" << nLsa
                                                       << " (expected exactly 1)");
      return; // 不符合要求则丢弃LSU
    }

  // 获取LSA的键值和类型
  auto lsaKey = lsaList[0].first.GetKey ();
  const auto lsaType = lsaList[0].first.GetType ();
  LsaHeader floodedHeader = lsaList[0].first;
  if (!floodedHeader.GetDoNotAge ())
    {
      const uint32_t nextAge = std::min<uint32_t> (
          floodedHeader.GetLsAge () + m_app.GetInfTransDelaySeconds (),
          m_app.GetLsaMaxAgeSeconds ());
      floodedHeader.SetLsAge (static_cast<uint16_t> (nextAge));
    }
  // 判断是否为L1类型的LSA（区域内LSA）
  const bool isL1Lsa =
      (lsaType == LsaHeader::RouterLSAs || lsaType == LsaHeader::L1SummaryLSAs);
  // 判断是否为L2汇总LSA
  const bool isL2Summary = (lsaType == LsaHeader::L2SummaryLSAs);
  // 声明输入区域变量
  uint32_t inputArea = 0;
  // 如果是L1 LSA或L2汇总LSA，且输入接口有效，则获取输入区域
  if ((isL1Lsa || isL2Summary) && inputIfIndex > 0 &&
      inputIfIndex < m_app.m_ospfInterfaces.size () &&
      m_app.m_ospfInterfaces[inputIfIndex] != nullptr)
    {
      inputArea = m_app.m_ospfInterfaces[inputIfIndex]->GetArea ();
    }

  // 遍历所有套接字（从索引1开始）
  for (uint32_t i = 1; i < m_app.m_sockets.size (); i++)
    {
      // 跳过输入接口（防止环路）
      if (inputIfIndex == i)
        continue;
      // 获取当前接口
      auto interface = m_app.m_ospfInterfaces[i];
      // 检查接口是否存在
      if (interface == nullptr)
        {
          continue;
        }
      // 获取输出区域
      const uint32_t outputArea = interface->GetArea ();

      // 获取接口的邻居列表并遍历
      auto neighbors = m_app.m_ospfInterfaces[i]->GetNeighbors ();
      for (auto neighbor : neighbors)
        {
          // 如果邻居状态低于TwoWay，则跳过
          if (neighbor->GetState () < OspfNeighbor::TwoWay)
            {
              continue;
            }
          // 永远不要向不同接口区域的邻居发送数据包
          if (neighbor->GetArea () != outputArea)
            {
              continue;
            }
          // Router-LSA/L1-Summary-LSA必须保留在输入区域内
          if (isL1Lsa && inputIfIndex > 0 && outputArea != inputArea)
            {
              continue;
            }
          // L2汇总是区域范围的LSA，也必须在接收区域内泛洪
          // 反射控制在汇总重生成期间处理，而不是在每跳泛洪时处理
          if (isL2Summary && inputIfIndex > 0 && outputArea != inputArea)
            {
              continue;
            }
          
          Ptr<LsUpdate> floodedLsu = Create<LsUpdate> ();
          floodedLsu->AddLsa (floodedHeader, lsaList[0].second);
          // 构造要发送的数据包
          Ptr<Packet> packet = floodedLsu->ConstructPacket ();
          // 封装OSPF数据包
          EncapsulateOspfPacket (packet, m_app.m_routerId, interface->GetArea (),
                                 OspfHeader::OspfType::OspfLSUpdate);
          // 使用键控时间间隔向邻居发送数据包
          m_app.EmitNeighborDiag (
              i, neighbor, "TX_LSU",
              "lsaType=" + std::to_string (static_cast<uint32_t> (floodedHeader.GetType ())) +
                  " lsaId=" + std::to_string (floodedHeader.GetLsId ()) +
                  " adv=" + std::to_string (floodedHeader.GetAdvertisingRouter ()));
          m_app.SendToNeighborKeyedInterval (
              m_app.m_rxmtInterval + MilliSeconds (m_app.m_jitterRv->GetValue ()), // 重传间隔加抖动
              i, // 接口索引
              packet, // 数据包
              neighbor, // 邻居
              lsaKey); // LSA键值
        }
    }
}

/**
 * 处理从套接字接收到的数据
 * 解析接收到的OSPF数据包并根据类型分发给相应的处理函数
 * @param socket - 接收到数据的套接字指针
 */
void
OspfAppIo::HandleRead (Ptr<Socket> socket)
{
  // 声明数据包和来源地址变量
  Ptr<Packet> packet;
  Address from;
  // 从套接字接收数据包
  packet = socket->RecvFrom (from);

  // 声明IPv4和OSPF头部对象
  Ipv4Header ipHeader;
  OspfHeader ospfHeader;

  // 从数据包中窥视（不移除）IPv4头部
  packet->PeekHeader (ipHeader);
  // 从数据包中移除IPv4头部，如果失败则记录警告并返回
  if (packet->RemoveHeader (ipHeader) == 0)
    {
      NS_LOG_WARN ("Dropping packet: missing IPv4 header");
      return;
    }

  // 从数据包中移除OSPF头部，如果失败则记录警告并返回
  if (packet->RemoveHeader (ospfHeader) == 0)
    {
      NS_LOG_WARN ("Dropping packet: missing/invalid OSPF header");
      return;
    }

  // 检查OSPF声明的载荷大小是否超过可用字节数
  if (ospfHeader.GetPayloadSize () > packet->GetSize ())
    {
      NS_LOG_WARN ("Dropping packet: OSPF declared payload exceeds available bytes");
      return;
    }
  // 如果OSPF声明的载荷大小小于数据包大小，则移除多余字节
  if (ospfHeader.GetPayloadSize () < packet->GetSize ())
    {
      packet->RemoveAtEnd (packet->GetSize () - ospfHeader.GetPayloadSize ());
    }

  // 在多访问网络中丢弃无关数据包
  if (ipHeader.GetDestination () != m_app.m_lsaAddress &&
      ipHeader.GetDestination () != m_app.m_helloAddress)
    {
      // 如果目的地址不是当前接口的地址，则返回
      if (ipHeader.GetDestination () !=
          m_app.m_ospfInterfaces[socket->GetBoundNetDevice ()->GetIfIndex ()]->GetAddress ())
        {
          return;
        }
    }

  // 记录接收的数据包日志（匹配PCAP记录发送和接收的功能）
  if (m_app.m_enablePacketLog)
    {
      // 获取OSPF类型
      uint8_t ospfType = static_cast<uint8_t> (ospfHeader.GetType ());
      // 计算完整OSPF数据包大小（头部+载荷）
      uint32_t packetSize = ospfHeader.GetSerializedSize () + ospfHeader.GetPayloadSize ();
      // 注意：OSPF头部已在上面移除，所以直接从载荷提取级别
      std::string lsaLevel = ExtractLsaLevelFromPayload (packet->Copy (), ospfType);
      // 记录接收数据包日志
      m_app.m_logging->LogPacketRx (packetSize, ospfType, lsaLevel);
    }

  // 获取套接字绑定的网络设备接口索引
  const uint32_t ifIndex = socket->GetBoundNetDevice ()->GetIfIndex ();
  // 检查接口索引是否超出范围或接口是否为空
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      return;
    }
  // 获取本地区域
  const uint32_t localArea = m_app.m_ospfInterfaces[ifIndex]->GetArea ();
  // 如果OSPF头部中的区域与本地区域不匹配，则丢弃数据包
  if (ospfHeader.GetArea () != localArea)
    {
      NS_LOG_INFO ("Drop OSPF packet due to Area mismatch on ifIndex="
                   << ifIndex << " localArea=" << localArea
                   << " remoteArea=" << ospfHeader.GetArea ());
      return;
    }

  // 根据OSPF数据包类型分发到相应的处理函数
  if (ospfHeader.GetType () == OspfHeader::OspfType::OspfHello) // Hello消息
    {
      // 创建Hello对象并传递给应用层处理
      Ptr<OspfHello> hello = Create<OspfHello> (packet);
      m_app.HandleHello (ifIndex, ipHeader, ospfHeader, hello);
    }
  else if (ospfHeader.GetType () == OspfHeader::OspfType::OspfDBD) // 数据库描述消息
    {
      // 创建DBD对象并传递给应用层处理
      Ptr<OspfDbd> dbd = Create<OspfDbd> (packet);
      m_app.HandleDbd (ifIndex, ipHeader, ospfHeader, dbd);
    }
  else if (ospfHeader.GetType () == OspfHeader::OspfType::OspfLSRequest) // 链路状态请求
    {
      // 创建LSR对象并传递给应用层处理
      Ptr<LsRequest> lsr = Create<LsRequest> (packet);
      m_app.HandleLsr (ifIndex, ipHeader, ospfHeader, lsr);
    }
  else if (ospfHeader.GetType () == OspfHeader::OspfType::OspfLSUpdate) // 链路状态更新
    {
      // 创建LSU对象并传递给应用层处理
      Ptr<LsUpdate> lsu = Create<LsUpdate> (packet);
      m_app.HandleLsu (ifIndex, ipHeader, ospfHeader, lsu);
    }
  else if (ospfHeader.GetType () == OspfHeader::OspfType::OspfLSAck) // 链路状态确认
    {
      // 创建LSAck对象并传递给应用层处理
      Ptr<LsAck> lsAck = Create<LsAck> (packet);
      m_app.HandleLsAck (ifIndex, ipHeader, ospfHeader, lsAck);
    }
  else // 未知的OSPF数据包类型
    {
      NS_LOG_WARN ("Dropping packet: unknown OSPF packet type"); // 记录警告日志
      return; // 返回，丢弃数据包
    }
}

} // namespace ns3
