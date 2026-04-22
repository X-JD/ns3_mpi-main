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
#include "lsa-header.h"

namespace ns3 {

// 定义日志组件名称为"LsaHeader"，用于在ns-3仿真环境中输出与LSA头部相关的调试和信息日志
NS_LOG_COMPONENT_DEFINE ("LsaHeader");

// 注册LsaHeader对象类型到ns-3的对象系统，使ns-3能够动态创建和管理LsaHeader对象
NS_OBJECT_ENSURE_REGISTERED (LsaHeader);

// 默认构造函数，初始化LSA头部的所有成员变量为默认值
LsaHeader::LsaHeader ()
    : m_calcChecksum (false),        // 初始化校验和计算标志为false（不计算校验和）
      m_lsAge (0),                   // 初始化LSA年龄为0秒
      m_options (0),                 // 初始化选项字段为0
      m_type (0),                    // 初始化LSA类型为0
      m_length (0),                  // 初始化LSA长度为0字节
      m_lsId (0),                    // 初始化链路状态ID为0
      m_advertisingRouter (0),       // 初始化广告路由器ID为0
      m_seqNum (0),                  // 初始化序列号为0
      m_checksum (0),                // 初始化校验和为0
      m_goodChecksum (true),         // 初始化校验和有效性标志为true
      m_headerSize (20)              // 初始化头部大小为20字节（OSPF标准LSA头部大小）
{
}

// 接受LSA键值的构造函数，使用键值初始化LSA头部的关键字段
LsaHeader::LsaHeader (LsaKey lsaKey) // 参数lsaKey是一个包含LSA类型、链路状态ID和广告路由器的元组
    : m_calcChecksum (false),        // 初始化校验和计算标志为false
      m_lsAge (0),                   // 初始化LSA年龄为0秒
      m_options (0),                 // 初始化选项字段为0
      m_type (std::get<0> (lsaKey)), // 从LSA键值中提取第0个元素（LSA类型）并赋值给m_type
      m_length (0),                  // 初始化LSA长度为0字节
      m_lsId (std::get<1> (lsaKey)), // 从LSA键值中提取第1个元素（链路状态ID）并赋值给m_lsId
      m_advertisingRouter (std::get<2> (lsaKey)), // 从LSA键值中提取第2个元素（广告路由器ID）并赋值给m_advertisingRouter
      m_seqNum (0),                  // 初始化序列号为0
      m_checksum (0),                // 初始化校验和为0
      m_goodChecksum (true),         // 初始化校验和有效性标志为true
      m_headerSize (20)              // 初始化头部大小为20字节
{
}

// 启用校验和计算的函数，设置内部标志位允许进行校验和验证
void
LsaHeader::EnableChecksum (void)
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 设置校验和计算标志为true，启用校验和功能
  m_calcChecksum = true;
}

// 设置LSA年龄的函数，指定LSA在网络中存在的时间
void
LsaHeader::SetLsAge (uint16_t lsAge) // 参数lsAge是要设置的LSA年龄（单位：秒）
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << lsAge);
  // 将传入的LSA年龄值赋给成员变量m_lsAge
  m_lsAge = lsAge;
}

// 获取LSA年龄的函数，返回LSA在网络中存在的时间
uint16_t
LsaHeader::GetLsAge (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回当前LSA年龄值
  return m_lsAge;
}

void
LsaHeader::SetOptions (uint8_t options)
{
  NS_LOG_FUNCTION (this << static_cast<uint32_t> (options));
  m_options = options;
}

uint8_t
LsaHeader::GetOptions (void) const
{
  NS_LOG_FUNCTION (this);
  return m_options;
}

void
LsaHeader::SetDoNotAge (bool doNotAge)
{
  NS_LOG_FUNCTION (this << doNotAge);
  if (doNotAge)
    {
      m_options |= DO_NOT_AGE_BIT;
    }
  else
    {
      m_options = static_cast<uint8_t> (m_options & ~DO_NOT_AGE_BIT);
    }
}

bool
LsaHeader::GetDoNotAge (void) const
{
  NS_LOG_FUNCTION (this);
  return (m_options & DO_NOT_AGE_BIT) != 0;
}

// 设置LSA类型的函数，指定LSA的具体类型（如路由器LSA、网络LSA等）
void
LsaHeader::SetType (LsType type) // 参数type是要设置的LSA类型枚举值
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << type);
  // 将传入的LSA类型值转换为uint8_t并赋给成员变量m_type
  m_type = type;
}

// 获取LSA类型的函数，返回LSA的类型枚举值
LsaHeader::LsType
LsaHeader::GetType (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 将成员变量m_type转换回LsType枚举类型并返回
  return LsType (m_type);
}

// 设置LSA长度的函数，指定整个LSA（包括头部和数据）的总长度
void
LsaHeader::SetLength (uint16_t size) // 参数size是要设置的LSA总长度（单位：字节）
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << size);
  // 将传入的长度值赋给成员变量m_length
  m_length = size;
}
// 获取LSA长度的函数，返回整个LSA的总长度
uint16_t
LsaHeader::GetLength (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回当前LSA长度值
  return m_length;
}

// 设置LSA序列号的函数，用于检测LSA的新旧程度
void
LsaHeader::SetSeqNum (uint32_t seqNum) // 参数seqNum是要设置的序列号值
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << seqNum);
  // 将传入的序列号值赋给成员变量m_seqNum
  m_seqNum = seqNum;
}
// 获取LSA序列号的函数，返回当前LSA的序列号
uint32_t
LsaHeader::GetSeqNum (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回当前LSA序列号值
  return m_seqNum;
}

// 设置链路状态ID的函数，标识LSA所描述的特定链路或网络
void
LsaHeader::SetLsId (uint32_t lsId) // 参数lsId是要设置的链路状态ID值
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << lsId);
  // 将传入的链路状态ID值赋给成员变量m_lsId
  m_lsId = lsId;
}
// 获取链路状态ID的函数，返回LSA的链路状态ID
uint32_t
LsaHeader::GetLsId (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回当前链路状态ID值
  return m_lsId;
}

// 设置广告路由器的函数，标识产生此LSA的路由器
void
LsaHeader::SetAdvertisingRouter (uint32_t advertisingRouter) // 参数advertisingRouter是要设置的广告路由器ID
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << advertisingRouter);
  // 将传入的广告路由器ID值赋给成员变量m_advertisingRouter
  m_advertisingRouter = advertisingRouter;
}
// 获取广告路由器的函数，返回产生此LSA的路由器ID
uint32_t
LsaHeader::GetAdvertisingRouter (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回当前广告路由器ID值
  return m_advertisingRouter;
}

// 获取唯一键值的函数，返回包含LSA类型、链路状态ID和广告路由器的元组
LsaHeader::LsaKey
LsaHeader::GetKey ()
{
  // 使用std::make_tuple创建包含三个关键字段的元组作为LSA的唯一标识
  return std::make_tuple (m_type, m_lsId, m_advertisingRouter);
}

// 将LSA键值转换为字符串表示的函数，用于日志输出和调试
std::string
LsaHeader::GetKeyString (LsaKey lsaKey) // 参数lsaKey是要转换的LSA键值
{
  // 创建字符串流对象，用于构建结果字符串
  std::stringstream ss;
  // 将LSA类型转换为字符串表示
  auto k0 = LsaHeader::LsTypeToString (LsaHeader::LsType (std::get<0> (lsaKey)));
  // 将链路状态ID转换为IPv4地址格式
  auto k1 = Ipv4Address (std::get<1> (lsaKey));
  // 将广告路由器ID转换为IPv4地址格式
  auto k2 = Ipv4Address (std::get<2> (lsaKey));
  // 构建格式化的键值字符串：类型-链路状态ID-广告路由器
  ss << k0 << "-" << k1 << "-" << k2;
  // 返回构建的字符串
  return ss.str ();
}

// 将序列号和LSA键值组合转换为字符串表示的函数，包含序列号信息
std::string
LsaHeader::GetKeyString (uint32_t seqNum, LsaKey lsaKey) // 参数seqNum是序列号，lsaKey是LSA键值
{
  // 返回格式：序列号-键值字符串
  return std::to_string (seqNum) + "-" + GetKeyString (lsaKey);
}

// 检查校验和是否正确的函数，返回校验和验证结果
bool
LsaHeader::IsChecksumOk (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回内部校验和有效性标志
  return m_goodChecksum;
}

// 将LSA类型枚举转换为字符串表示的函数，便于日志输出和调试
std::string
LsaHeader::LsTypeToString (LsType type) // 参数type是要转换的LSA类型枚举值
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (type);
  // 使用switch语句根据LSA类型枚举值返回对应的字符串表示
  switch (type)
    {
    case RouterLSAs:                 // 路由器LSA类型
      return "Router-LSAs";
    case NetworkLSAs:                // 网络LSA类型
      return "Network-LSAs";
    case SummaryLSAsIP:              // IP网络摘要LSA类型
      return "Summary-LSAs (IP network)";
    case SummaryLSAsASBR:            // AS边界路由器摘要LSA类型
      return "Summary-LSAs (ASBR)";
    case ASExternalLSAs:             // AS外部LSA类型
      return "AS-external-LSAs";
    case AreaLSAs:                   // 区域LSA类型
      return "Area-LSAs";
    case L1SummaryLSAs:              // L1摘要LSA类型
      return "L1-Summary-LSAs";
    case L2SummaryLSAs:              // L2摘要LSA类型
      return "L2-Summary-LSAs";
    default:                         // 未识别的LSA类型
      return "Unrecognized LSA Type";
    };
}

// 获取类型ID的静态函数，用于ns-3对象系统的类型注册和管理
TypeId
LsaHeader::GetTypeId (void)
{
  // 使用静态变量确保类型ID只初始化一次
  static TypeId tid = TypeId ("ns3::LsaHeader") // 设置类型名称为"ns3::LsaHeader"
                          .SetParent<Header> ()   // 设置父类为Header基类
                          .SetGroupName ("Ospf")  // 设置所属模块组名为"Ospf"
                          .AddConstructor<LsaHeader> (); // 添加默认构造函数
  // 返回类型ID对象
  return tid;
}
// 获取实例类型ID的虚函数，返回当前对象的类型ID
TypeId
LsaHeader::GetInstanceTypeId (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 调用静态函数返回类型ID
  return GetTypeId ();
}
// 打印LSA头部信息的函数，将头部内容写入输出流
void
LsaHeader::Print (std::ostream &os) const // 参数os是输出流对象
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &os);
  // 将LSA头部各字段格式化输出到指定流
  os << "age " << m_lsAge << " "                           // 输出LSA年龄
     << "options " << m_options << " "                     // 输出选项字段
     << "type " << LsTypeToString (LsType (m_type)) << " " // 输出LSA类型（转换为字符串）
     << "link state id: " << m_lsId << " "                 // 输出链路状态ID
     << "advertising router: " << m_advertisingRouter << " " // 输出广告路由器ID
     << "sequence number: " << m_seqNum << " "             // 输出序列号
     << "lsa length: " << m_length << " ";                 // 输出LSA长度
}
// 获取序列化大小的函数，返回LSA头部占用的字节数
uint32_t
LsaHeader::GetSerializedSize (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 返回固定的头部大小（20字节）
  return m_headerSize;
}

// 序列化LSA头部的函数，将头部内容写入缓冲区迭代器
void
LsaHeader::Serialize (Buffer::Iterator start) const // 参数start是缓冲区迭代器起点
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &start);
  // 创建本地迭代器副本，用于遍历缓冲区
  Buffer::Iterator i = start;

  // 按照OSPF协议规定的大端字节序写入各个字段
  i.WriteHtonU16 (m_lsAge);                    // 写入LSA年龄（主机到网络字节序转换）
  i.WriteU8 (m_options);                       // 写入选项字段（单字节，无需转换）
  i.WriteU8 (m_type);                          // 写入LSA类型（单字节，无需转换）
  i.WriteHtonU32 (m_lsId);                     // 写入链路状态ID（主机到网络字节序转换）
  i.WriteHtonU32 (m_advertisingRouter);        // 写入广告路由器ID（主机到网络字节序转换）
  i.WriteHtonU32 (m_seqNum);                   // 写入序列号（主机到网络字节序转换）

  i.WriteHtonU16 (0); // 写入校验和字段，当前禁用校验和功能，设为0
  i.WriteHtonU16 (m_length);                   // 写入LSA长度（主机到网络字节序转换）
}
// 反序列化LSA头部的函数，从缓冲区迭代器读取头部内容
uint32_t
LsaHeader::Deserialize (Buffer::Iterator start) // 参数start是缓冲区迭代器起点
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &start);
  // 创建本地迭代器副本，用于遍历缓冲区
  Buffer::Iterator i = start;

  // 检查缓冲区是否有足够的数据（至少需要头部大小字节数）
  if (i.GetRemainingSize () < m_headerSize)
    {
      // 如果缓冲区数据不足，记录警告日志
      NS_LOG_WARN ("LSA header truncated");
      // 返回0表示反序列化失败
      return 0;
    }

  // 按照OSPF协议规定的大端字节序读取各个字段
  m_lsAge = i.ReadNtohU16 ();                  // 读取LSA年龄（网络到主机字节序转换）
  m_options = i.ReadU8 ();                     // 读取选项字段（单字节，无需转换）
  m_type = i.ReadU8 ();                        // 读取LSA类型（单字节，无需转换）
  m_lsId = i.ReadNtohU32 ();                   // 读取链路状态ID（网络到主机字节序转换）
  m_advertisingRouter = i.ReadNtohU32 ();      // 读取广告路由器ID（网络到主机字节序转换）
  m_seqNum = i.ReadNtohU32 ();                 // 读取序列号（网络到主机字节序转换）
  m_checksum = i.ReadNtohU16 ();               // 读取校验和字段（网络到主机字节序转换）
  m_length = i.ReadNtohU16 ();                 // 读取LSA长度（网络到主机字节序转换）

  // 返回序列化大小，表示成功处理的字节数
  return GetSerializedSize ();
}

// 复制LSA头部的函数，创建当前对象的深拷贝
LsaHeader
LsaHeader::Copy ()
{
  // 注释说明这不是最优的复制方式，但能完成复制功能
  // Not very optimized way of copying
  // 创建临时缓冲区用于序列化和反序列化操作
  Buffer buff;
  // 在缓冲区开头预留序列化大小的空间
  buff.AddAtStart (GetSerializedSize ());
  // 创建新的LSA头部对象用于存储复制结果
  LsaHeader copy;
  // 将当前对象序列化到缓冲区开始位置
  Serialize (buff.Begin ());
  // 从缓冲区开始位置反序列化到copy对象
  copy.Deserialize (buff.Begin ());
  // 返回复制完成的LSA头部对象
  return copy;
}

} // namespace ns3
