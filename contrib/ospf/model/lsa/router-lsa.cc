/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * Copyright (c) 2025 Sirapop Theeranantachai
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Author: Sirapop Theeranantachaoi <stheera@g.ucla.edu>
 */

#include "ns3/assert.h"
#include "ns3/abort.h"
#include "ns3/log.h"
#include "ns3/header.h"
#include "ns3/packet.h"
#include "router-lsa.h"
#include "set"

#include <vector>

namespace ns3 {

// 定义日志组件名称为"RouterLsa"，用于在ns-3仿真环境中输出与路由器LSA相关的调试和信息日志
NS_LOG_COMPONENT_DEFINE ("RouterLsa");

// 注册RouterLsa对象类型到ns-3的对象系统，使ns-3能够动态创建和管理RouterLsa对象
NS_OBJECT_ENSURE_REGISTERED (RouterLsa);

// RouterLink默认构造函数，初始化所有成员变量为默认值
RouterLink::RouterLink () : m_linkId (0), m_linkData (0), m_type (0), m_metric (0)
{
}

// RouterLink带参构造函数，使用指定参数初始化成员变量
RouterLink::RouterLink (uint32_t linkId, uint32_t linkData, uint8_t type, uint16_t metric)
    : m_linkId (linkId), m_linkData (linkData), m_type (type), m_metric (metric)
{
}
// RouterLsa默认构造函数，初始化所有位标志为默认值
RouterLsa::RouterLsa () : m_bitV (0), m_bitE (0), m_bitB (0)
{
}

// RouterLsa从数据包构造函数，从ns-3数据包中创建RouterLsa对象
RouterLsa::RouterLsa (Ptr<Packet> packet)
{
  // 从数据包反序列化恢复LSA对象状态
  Deserialize (packet);
}

// RouterLsa带参构造函数，使用指定的位标志值初始化RouterLsa对象
RouterLsa::RouterLsa (bool bitV, bool bitE, bool bitB) : m_bitV (bitV), m_bitE (bitE), m_bitB (bitB)
{
}

// 设置V位标志的函数，指示路由器是否为虚拟链路端点
void
RouterLsa::SetBitV (bool bitV) // 参数bitV是要设置的V位标志值
{
  // 将传入的V位标志值赋给成员变量m_bitV
  m_bitV = bitV;
}

// 获取V位标志的函数，返回路由器是否为虚拟链路端点的状态
bool
RouterLsa::GetBitV (void) const
{
  // 返回当前V位标志值
  return m_bitV;
}

// 设置E位标志的函数，指示路由器是否为AS边界路由器
void
RouterLsa::SetBitE (bool bitE) // 参数bitE是要设置的E位标志值
{
  // 将传入的E位标志值赋给成员变量m_bitE
  m_bitE = bitE;
}

// 获取E位标志的函数，返回路由器是否为AS边界路由器的状态
bool
RouterLsa::GetBitE (void) const
{
  // 返回当前E位标志值
  return m_bitE;
}

// 设置B位标志的函数，指示路由器是否为区域边界路由器
void
RouterLsa::SetBitB (bool bitB) // 参数bitB是要设置的B位标志值
{
  // 将传入的B位标志值赋给成员变量m_bitB
  m_bitB = bitB;
}

// 获取B位标志的函数，返回路由器是否为区域边界路由器的状态
bool
RouterLsa::GetBitB (void) const
{
  // 返回当前B位标志值
  return m_bitB;
}

// 添加路由器链路的函数，向路由器LSA中添加一个新的链路条目
void
RouterLsa::AddLink (RouterLink link) // 参数link是要添加的路由器链路对象
{
  // 在链路容器末尾添加新的链路对象
  m_links.emplace_back (link);
}

// 获取指定索引的路由器链路的函数，返回链路容器中指定位置的链路对象
RouterLink
RouterLsa::GetLink (uint32_t index) // 参数index是要获取的链路在容器中的索引
{
  // 检查索引是否超出链路容器范围
  if (index >= m_links.size ())
    {
      // 如果索引超出范围，记录警告日志
      NS_LOG_WARN ("GetLink: out-of-range index=" << index << " size=" << m_links.size ());
      // 返回默认构造的空链路对象
      return RouterLink ();
    }
  // 返回指定索引位置的链路对象
  return m_links[index];
}

// 清空所有链路的函数，清空路由器LSA中的链路容器
void
RouterLsa::ClearLinks ()
{
  // 清空链路容器，移除所有链路条目
  m_links.clear ();
}

// 获取链路数量的函数，返回路由器LSA中包含的链路总数
uint16_t
RouterLsa::GetNLink ()
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回链路容器的大小（链路数量）
  return m_links.size ();
}

// 获取路由器链路数据的函数，返回所有链路的数据字段值
std::vector<uint32_t>
RouterLsa::GetRouterLinkData ()
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 创建用于存储链路数据的向量容器
  std::vector<uint32_t> linkData;
  // 遍历所有链路对象
  for (auto link : m_links)
    {
      // 将每个链路的linkData字段添加到结果向量中
      linkData.emplace_back (link.m_linkData);
    }
  // 返回包含所有链路数据的向量
  return linkData;
}
// 获取跨区域链路的函数，返回类型为5（区域间链接）的链路列表
std::vector<AreaLink>
RouterLsa::GetCrossAreaLinks ()
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 创建用于存储跨区域链路的向量容器
  std::vector<AreaLink> crossAreaLinks;
  // 遍历所有链路对象
  for (auto link : m_links)
    {
      // 检查链路类型是否为5（表示区域间链接）
      if (link.m_type == 5)
        {
          // 创建AreaLink对象并添加到结果向量中
          crossAreaLinks.emplace_back (AreaLink (link.m_linkId, link.m_linkData, link.m_metric));
        }
    }
  // 返回跨区域链路向量
  return crossAreaLinks;
}

// 获取类型ID的静态函数，用于ns-3对象系统的类型注册和管理
TypeId
RouterLsa::GetTypeId (void)
{
  // 使用静态变量确保类型ID只初始化一次
  static TypeId tid = TypeId ("ns3::RouterLsa") // 设置类型名称为"ns3::RouterLsa"
                          .SetGroupName ("Ospf")  // 设置所属模块组名为"Ospf"
                          .AddConstructor<RouterLsa> (); // 添加默认构造函数
  // 返回类型ID对象
  return tid;
}
// 获取实例类型ID的虚函数，返回当前对象的类型ID
TypeId
RouterLsa::GetInstanceTypeId (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 调用静态函数返回类型ID
  return GetTypeId ();
}
// 打印路由器LSA信息的函数，将LSA内容写入输出流
void
RouterLsa::Print (std::ostream &os) const // 参数os是输出流对象
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &os);
  // 将路由器LSA的各字段格式化输出到指定流
  os << "V: " << m_bitV << " "        // 输出V位标志
     << "E: " << m_bitE << " "        // 输出E位标志
     << "B: " << m_bitB << " "        // 输出B位标志
     << "# links: " << m_links.size () << std::endl; // 输出链路数量
}
// 获取序列化大小的函数，返回路由器LSA序列化后占用的字节数
uint32_t
RouterLsa::GetSerializedSize (void) const
{
  // 计算序列化大小：固定头部4字节 + 每个链路12字节（假设无TOS字段）
  return 4 + m_links.size () * 12; // Assumed no TOS
}

// 设置标志位的辅助函数，将布尔值转换为16位标志字段
uint16_t
setFlags (bool V, bool E, bool B) // 参数V、E、B分别对应V、E、B位标志
{
  uint16_t field = 0; // 初始化16位字段为0

  // 在相应位置设置V、E、B位标志（第7、6、5位）
  if (V)
    field |= (1 << 7); // 如果V为真，在第7位设置标志
  if (E)
    field |= (1 << 6); // 如果E为真，在第6位设置标志
  if (B)
    field |= (1 << 5); // 如果B为真，在第5位设置标志

  // 返回设置好标志位的16位字段
  return field;
}

// 提取标志位的辅助函数，从16位字段中提取V、E、B标志值
void
extractFlags (uint16_t field, bool &V, bool &E, bool &B) // 参数field是16位标志字段，V、E、B为输出参数
{
  // 从相应位置提取V、E、B位标志（第7、6、5位）
  V = (field & (1 << 7)) != 0; // 检查第7位是否为1，设置V标志
  E = (field & (1 << 6)) != 0; // 检查第6位是否为1，设置E标志
  B = (field & (1 << 5)) != 0; // 检查第5位是否为1，设置B标志
}

// 构造数据包的函数，创建包含路由器LSA序列化数据的ns-3数据包
Ptr<Packet>
RouterLsa::ConstructPacket () const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);

  // 创建缓冲区对象
  Buffer buffer;
  // 在缓冲区开头预留序列化大小的空间
  buffer.AddAtStart (GetSerializedSize ());
  // 将当前LSA对象序列化到缓冲区
  Serialize (buffer.Begin ());

  // 创建包含缓冲区数据的ns-3数据包
  Ptr<Packet> packet = Create<Packet> (buffer.PeekData (), GetSerializedSize ());
  // 返回创建的数据包
  return packet;
}

// 序列化路由器LSA的函数，将LSA内容写入缓冲区迭代器
uint32_t
RouterLsa::Serialize (Buffer::Iterator start) const // 参数start是缓冲区迭代器起点
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &start);
  // 创建本地迭代器副本，用于遍历缓冲区
  Buffer::Iterator i = start;

  // 将V、E、B标志转换为16位字段
  uint16_t flags = setFlags (m_bitV, m_bitE, m_bitB);
  // 按大端字节序写入标志字段
  i.WriteHtonU16 (flags);
  // 按大端字节序写入链路数量
  i.WriteHtonU16 (m_links.size ());
  // 遍历所有链路并序列化
  for (uint16_t j = 0; j < m_links.size (); j++)
    {
      // 按大端字节序写入链路ID
      i.WriteHtonU32 (m_links[j].m_linkId);
      // 按大端字节序写入链路数据
      i.WriteHtonU32 (m_links[j].m_linkData);
      // 写入链路类型（单字节，无字节序转换）
      i.WriteU8 (m_links[j].m_type);
      // 写入保留字节（TOS字段，当前未使用，设为0）
      i.WriteU8 (0);
      // 按大端字节序写入链路度量
      i.WriteHtonU16 (m_links[j].m_metric);
    }
  // 返回序列化大小，表示写入的字节数
  return GetSerializedSize ();
}

// 从缓冲区迭代器反序列化路由器LSA的函数，从缓冲区读取数据恢复LSA状态
uint32_t
RouterLsa::Deserialize (Buffer::Iterator start) // 参数start是缓冲区迭代器起点
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &start);
  // 创建本地迭代器副本，用于遍历缓冲区
  Buffer::Iterator i = start;

  // 固定头部为4字节：标志（2字节）+ 链路计数（2字节）
  if (i.GetRemainingSize () < 4)
    {
      // 如果缓冲区数据不足4字节，记录警告日志
      NS_LOG_WARN ("RouterLsa truncated: missing fixed header");
      // 清空链路容器
      m_links.clear ();
      // 重置所有标志位
      m_bitV = false;
      m_bitE = false;
      m_bitB = false;
      // 返回0表示反序列化失败
      return 0;
    }

  // 从缓冲区读取标志字段并转换为主机字节序
  uint16_t flags = i.ReadNtohU16 ();
  // 从标志字段中提取V、E、B标志位
  extractFlags (flags, m_bitV, m_bitE, m_bitB);
  // 从缓冲区读取链路数量并转换为主机字节序
  uint16_t linkNum = i.ReadNtohU16 ();

  // 清空现有的链路容器
  m_links.clear ();
  // 定义每个链路条目的大小为12字节
  const uint32_t linkSize = 12;
  // 遍历所有链路条目
  for (uint16_t j = 0; j < linkNum; j++)
    {
      // 检查缓冲区是否有足够空间容纳一个链路条目
      if (i.GetRemainingSize () < linkSize)
        {
          // 如果缓冲区数据不足，记录警告日志
          NS_LOG_WARN ("RouterLsa truncated: incomplete link entry");
          // 跳出循环
          break;
        }
      // 从缓冲区读取链路ID并转换为主机字节序
      uint32_t linkId = i.ReadNtohU32 ();
      // 从缓冲区读取链路数据并转换为主机字节序
      uint32_t linkData = i.ReadNtohU32 ();
      // 从缓冲区读取链路类型
      uint8_t type = i.ReadU8 ();
      // 移动迭代器跳过TOS字段（当前未使用）
      i.Next (1); // Skip TOS
      // uint8_t tos = i.ReadU8 ();
      // 从缓冲区读取链路度量并转换为主机字节序
      uint16_t metric = i.ReadNtohU16 ();
      // 创建新的路由器链路对象并添加到链路容器中
      m_links.emplace_back (RouterLink (linkId, linkData, type, metric));
    }
  // 返回序列化大小，表示处理的字节数
  return GetSerializedSize ();
}

// 从数据包反序列化路由器LSA的函数，从ns-3数据包中提取LSA数据
uint32_t
RouterLsa::Deserialize (Ptr<Packet> packet) // 参数packet是ns-3数据包指针
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &packet);
  // 获取数据包的有效载荷大小
  uint32_t payloadSize = packet->GetSize ();
  // 创建存储有效载荷数据的字节数组
  std::vector<uint8_t> payload (payloadSize);
  // 从数据包中复制有效载荷数据到数组
  packet->CopyData (payload.data (), payloadSize);
  // 创建缓冲区对象
  Buffer buffer;
  // 在缓冲区开头预留有效载荷大小的空间
  buffer.AddAtStart (payloadSize);
  // 将有效载荷数据写入缓冲区
  buffer.Begin ().Write (payload.data (), payloadSize);
  // 从缓冲区开始位置反序列化LSA对象
  Deserialize (buffer.Begin ());
  // 返回有效载荷大小
  return payloadSize;
}

// 复制路由器LSA对象的函数，创建当前对象的深拷贝
Ptr<Lsa>
RouterLsa::Copy ()
{
  // 注释说明这不是最优的复制方式，但能完成复制功能
  // Not very optimized way of copying
  // 创建临时缓冲区用于序列化和反序列化操作
  Buffer buff;
  // 在缓冲区开头预留序列化大小的空间
  buff.AddAtStart (GetSerializedSize ());
  // 创建新的RouterLsa对象用于存储复制结果
  Ptr<RouterLsa> copy = Create<RouterLsa> ();
  // 将当前对象序列化到缓冲区开始位置
  Serialize (buff.Begin ());
  // 从缓冲区开始位置反序列化到copy对象
  copy->Deserialize (buff.Begin ());
  // 返回复制完成的LSA对象指针
  return copy;
}

} // namespace ns3
