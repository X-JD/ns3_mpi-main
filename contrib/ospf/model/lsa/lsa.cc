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
#include "lsa.h"

namespace ns3 {

// 定义日志组件名称为"Lsa"，用于在ns-3仿真环境中输出与LSA相关的调试和信息日志
NS_LOG_COMPONENT_DEFINE ("Lsa");

// 注册Lsa对象类型到ns-3的对象系统，使ns-3能够动态创建和管理Lsa对象
NS_OBJECT_ENSURE_REGISTERED (Lsa);

// 获取序列化大小的函数，返回LSA对象序列化后占用的字节数
uint32_t
Lsa::GetSerializedSize (void) const
{
  // 当前实现返回0，表明此基础LSA类不包含具体的序列化数据，子类需重写此函数
  return 0;
}

// 获取类型ID的静态函数，用于ns-3对象系统的类型注册和管理
TypeId
Lsa::GetTypeId (void)
{
  // 使用静态变量确保类型ID只初始化一次
  static TypeId tid = TypeId ("ns3::Lsa")      // 设置类型名称为"ns3::Lsa"
                          .SetGroupName ("Ospf") // 设置所属模块组名为"Ospf"
                          .AddConstructor<Lsa> (); // 添加默认构造函数
  // 返回类型ID对象
  return tid;
}
// 获取实例类型ID的虚函数，返回当前对象的类型ID
TypeId
Lsa::GetInstanceTypeId (void) const
{
  // 使用ns-3日志系统记录此函数调用，便于调试
  NS_LOG_FUNCTION (this);
  // 调用静态函数返回类型ID
  return GetTypeId ();
}

// 序列化LSA对象的函数，将对象内容写入缓冲区迭代器
uint32_t
Lsa::Serialize (Buffer::Iterator start) const // 参数start是缓冲区迭代器起点
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &start);
  // 调用获取序列化大小的函数并返回其结果，当前实现只是返回0
  return GetSerializedSize ();
}

// 从缓冲区迭代器反序列化LSA对象的函数，从缓冲区读取数据恢复对象状态
uint32_t
Lsa::Deserialize (Buffer::Iterator start) // 参数start是缓冲区迭代器起点
{
  // 使用ns-3日志系统记录此函数调用及参数，便于调试
  NS_LOG_FUNCTION (this << &start);
  // 调用获取序列化大小的函数并返回其结果，当前实现只是返回0
  return GetSerializedSize ();
}

// 从数据包反序列化LSA对象的函数，从ns-3数据包对象中提取LSA数据
uint32_t
Lsa::Deserialize (Ptr<Packet> packet) // 参数packet是ns-3数据包指针
{
  // 当前实现只是返回序列化大小，即0，子类需实现具体的数据包解析逻辑
  return GetSerializedSize ();
}

// 复制LSA对象的函数，创建当前对象的深拷贝
Ptr<Lsa>
Lsa::Copy ()
{
  // 当前实现返回空指针，表明此基础LSA类不支持复制操作，子类需重写此函数
  return nullptr;
}

} // namespace ns3
