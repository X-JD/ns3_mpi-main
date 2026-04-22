/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-neighbor-fsm.h"

#include "ospf-app-private.h"

namespace ns3 {

// OSPF邻居有限状态机类的构造函数，接收OSPF应用对象引用并初始化成员变量
OspfNeighborFsm::OspfNeighborFsm (OspfApp &app) // 参数app是OSPF应用对象的引用
  : m_app (app) // 将传入的应用对象引用赋值给成员变量m_app
{
}

// 处理Hello消息的函数，响应来自邻居的Hello数据包并更新邻居状态
void
OspfNeighborFsm::HandleHello (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                              Ptr<OspfHello> hello) // 参数ifIndex是接口索引，ipHeader是IP头部，ospfHeader是OSPF头部，hello是Hello消息指针
{

  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("Hello dropped due to invalid ifIndex: " << ifIndex);
      return;
    }

  // 获取相关接口对象
  Ptr<OspfInterface> ospfInterface = m_app.m_ospfInterfaces[ifIndex];
  // 获取本地区域ID
  const uint32_t localArea = ospfInterface->GetArea ();

  // RFC 2328: 链路上的邻居必须在区域ID上达成一致
  if (ospfHeader.GetArea () != localArea)
    {
      // 如果收到的Hello消息区域ID与本地区域ID不匹配，记录信息日志并返回
      NS_LOG_INFO ("Drop Hello due to Area mismatch on ifIndex="
                   << ifIndex << " localArea=" << localArea
                   << " remoteArea=" << ospfHeader.GetArea ());
      return;
    }

  // 检查Hello参数是否匹配
  if (hello->GetHelloInterval () != ospfInterface->GetHelloInterval ())
    {
      // 如果Hello间隔不匹配，记录错误日志并返回
      NS_LOG_ERROR ("Hello interval does not match "
                    << hello->GetHelloInterval () << " != " << ospfInterface->GetHelloInterval ());
      return;
    }
  if (hello->GetRouterDeadInterval () != ospfInterface->GetRouterDeadInterval ())
    {
      // 如果路由器死亡间隔不匹配，记录错误日志并返回
      NS_LOG_ERROR ("Router Interval does not match " << hello->GetRouterDeadInterval () << " != "
                                                      << ospfInterface->GetRouterDeadInterval ());
      return;
    }

  // 获取远程路由器ID
  Ipv4Address remoteRouterId = Ipv4Address (ospfHeader.GetRouterId ());
  // 获取远程IP地址
  Ipv4Address remoteIp = ipHeader.GetSource ();
  const bool seenSelf = hello->IsNeighbor (m_app.m_routerId.Get ());
  // 记录函数调用日志
  NS_LOG_FUNCTION (&m_app << ifIndex << remoteRouterId << remoteIp);

  // 声明邻居指针变量
  Ptr<OspfNeighbor> neighbor;

  // 如果接口尚未注册该邻居，则添加新邻居
  if (!ospfInterface->IsNeighbor (remoteRouterId, remoteIp))
    {
      // 添加新邻居并将其状态设置为Init
      neighbor = ospfInterface->AddNeighbor (remoteRouterId, remoteIp, ospfHeader.GetArea (),
                                             OspfNeighbor::Init);
      // 记录新邻居发现日志
      NS_LOG_INFO ("New neighbor from area " << ospfHeader.GetArea () << " detected from interface "
                                             << ifIndex);
    }
  else
    {
      // 获取已存在的邻居对象
      neighbor = ospfInterface->GetNeighbor (remoteRouterId, remoteIp);
      // 检查收到的Hello消息是否具有不同的区域ID
      if (neighbor->GetArea () != ospfHeader.GetArea ())
        {
          // 如果区域ID不同，记录警告日志并更新邻居的区域ID
          NS_LOG_WARN ("Received Hello and the stored neighbor have different area IDs, replacing "
                       "with the Hello");
          neighbor->SetArea (ospfHeader.GetArea ());
        }
    }

  // 此时，状态必须至少为Init
  if (neighbor->GetState () == OspfNeighbor::Down)
    {
      // 如果邻居状态为Down，记录重新添加超时接口日志并将状态设置为Init
      NS_LOG_INFO ("Re-added timed out interface " << ifIndex);
      const auto oldState = neighbor->GetState ();
      neighbor->SetState (OspfNeighbor::Init);
      m_app.EmitNeighborDiag (ifIndex, neighbor, "STATE_CHANGE",
                              "old=" + m_app.NeighborStateToString (oldState) +
                                  " new=Init reason=ReaddedNeighbor");
    }

  // 刷新最后收到Hello的时间为当前时间
  neighbor->RefreshLastHelloReceived ();

  // 如果邻居包含其路由器ID
  if (seenSelf)
    {
      m_app.EmitNeighborDiag (
          ifIndex, neighbor, "RX_HELLO",
          "seenSelf=1 helloNeighbors=" + std::to_string (hello->GetNNeighbors ()));
      // 两向Hello
      // 重置死亡超时
      RefreshHelloTimeout (ifIndex, neighbor);

      // 进阶到两向/启动交换
      if (neighbor->GetState () == OspfNeighbor::Init)
        {
          // 进阶到ExStart（跳过DR/BDR选举）
          NS_LOG_INFO ("Interface " << ifIndex << " is now bi-directional");
          const auto oldState = neighbor->GetState ();
          neighbor->SetState (OspfNeighbor::ExStart);
          m_app.EmitNeighborDiag (ifIndex, neighbor, "STATE_CHANGE",
                                  "old=" + m_app.NeighborStateToString (oldState) +
                                      " new=ExStart reason=HelloSeenSelf");
          NS_LOG_INFO ("Interface " << ifIndex << " is now Exstart");
          // 发送DBD协商主/从关系和DD序列号，以自身作为主节点开始
          neighbor->SetDDSeqNum (m_app.m_randomVariableSeq->GetInteger ());
          // 调用协商DBD函数，以主模式发送
          NegotiateDbd (ifIndex, neighbor, true);
        }
    }
  else
    {
      // 单向Hello
      if (neighbor->GetState () == OspfNeighbor::Init)
        {
          // 如果邻居状态为Init，记录保持INIT状态日志
          NS_LOG_INFO ("Interface " << ifIndex << " stays INIT");
        }
      else
        {
          // 如果邻居状态高于Init，记录回落到INIT状态日志并执行回落操作
          NS_LOG_INFO ("Interface " << ifIndex << " falls back to INIT");
          FallbackToInit (ifIndex, neighbor);
        }
    }
}

// 处理数据库描述（DBD）消息的函数，响应来自邻居的DBD数据包并推进邻接关系建立过程
void
OspfNeighborFsm::HandleDbd (uint32_t ifIndex, Ipv4Header ipHeader, OspfHeader ospfHeader,
                            Ptr<OspfDbd> dbd) // 参数ifIndex是接口索引，ipHeader是IP头部，ospfHeader是OSPF头部，dbd是DBD消息指针
{
  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("DBD dropped due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 获取OSPF接口对象
  auto ospfInterface = m_app.m_ospfInterfaces[ifIndex];
  // 根据路由器ID和IP地址获取邻居对象
  Ptr<OspfNeighbor> neighbor =
      ospfInterface->GetNeighbor (Ipv4Address (ospfHeader.GetRouterId ()), ipHeader.GetSource ());
  // 检查邻居是否存在
  if (neighbor == nullptr)
    {
      // 如果邻居不存在，记录警告日志并返回
      NS_LOG_WARN ("Received DBD when neighbor (" << Ipv4Address (ospfHeader.GetRouterId ()) << ", "
                                                  << ipHeader.GetSource ()
                                                  << ") has not been formed");
      return;
    }
  // 检查邻居状态是否至少为ExStart
  if (neighbor->GetState () < OspfNeighbor::NeighborState::ExStart)
    {
      // 如果状态低于ExStart，记录信息日志并返回
      NS_LOG_INFO ("Received DBD when two-way adjacency hasn't formed yet");
      m_app.EmitNeighborDiag (ifIndex, neighbor, "RX_DBD_DROP",
                              "reason=StateLtExStart seq=" + std::to_string (dbd->GetDDSeqNum ()) +
                                  " bitI=" + std::to_string (dbd->GetBitI ()) +
                                  " bitM=" + std::to_string (dbd->GetBitM ()) +
                                  " bitMS=" + std::to_string (dbd->GetBitMS ()));
      return;
    }
  // 检查是否收到相同路由器ID的DBD包
  if (m_app.m_routerId.Get () == neighbor->GetRouterId ().Get ())
    {
      // 如果路由器ID相同，记录错误日志并丢弃数据包
      NS_LOG_ERROR ("Received DBD has the same router ID; drop the packet");
      return;
    }
  // 协商阶段（ExStart）
  if (dbd->GetBitI ())
    {
      // 如果邻居状态高于ExStart，表示协商已完成
      if (neighbor->GetState () > OspfNeighbor::ExStart)
        {
          NS_LOG_INFO ("DBD Dropped. Negotiation has already done " << neighbor->GetState ());
          return;
        }
      // 接收协商DBD
      HandleNegotiateDbd (ifIndex, neighbor, dbd);
      return;
    }
  // 检查邻居状态是否至少为Exchange
  if (neighbor->GetState () < OspfNeighbor::Exchange)
    {
      NS_LOG_INFO ("Neighbor must be at least Exchange to start processing DBD");
      return;
    }
  // 检查I位是否只在M和MS位都为1时设置为1
  if (dbd->GetBitI ())
    {
      NS_LOG_ERROR ("Bit I must be set to 1 only when both M and MS set to 1");
      return;
    }
  // I位=0：DBD包含LSA头部
  if (dbd->GetBitMS ())
    {
      // 自身为从节点，邻居为主节点
      if (m_app.m_routerId.Get () > neighbor->GetRouterId ().Get ())
        {
          // 如果两个邻居都是主节点，记录错误日志并返回
          // TODO: Reset adjacency
          NS_LOG_ERROR ("Both neighbors cannot be masters");
          return;
        }
      // 处理来自主节点的DBD
      HandleMasterDbd (ifIndex, neighbor, dbd);
      // CompareAndSendLSRequests(dbd->GetLsaHeaders());
    }
  else
    {
      // 自为主节点，邻居为从节点
      if (m_app.m_routerId.Get () < neighbor->GetRouterId ().Get ())
        {
          // 如果两个邻居都是从节点，记录错误日志并返回
          // TODO: Reset adjacency
          NS_LOG_ERROR ("Both neighbors cannot be slaves");
          return;
        }
      // 处理来自从节点的DBD
      HandleSlaveDbd (ifIndex, neighbor, dbd);
    }
}

// 处理协商阶段的DBD消息函数，用于主从节点选举和序列号同步
void
OspfNeighborFsm::HandleNegotiateDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, Ptr<OspfDbd> dbd) // 参数ifIndex是接口索引，neighbor是邻居对象指针，dbd是DBD消息指针
{
  // 获取本地区域ID
  const uint32_t localArea = m_app.GetInterfaceArea (ifIndex);
  // 检查是否应交换区域LSA（当邻居区域与本地区域不同时）
  const bool shouldExchangeAreaLsas =
      m_app.m_enableAreaProxy && (neighbor->GetArea () != localArea);

  // 邻居是主节点
  if (m_app.m_routerId.Get () < neighbor->GetRouterId ().Get ())
    {
      // 记录设置为从节点的日志
      NS_LOG_INFO ("Set to slave (" << m_app.m_routerId << " < " << neighbor->GetRouterId ()
                                    << ") with DD Seq Num: " << dbd->GetDDSeqNum ());
      // 与主节点匹配DD序列号
      neighbor->SetDDSeqNum (dbd->GetDDSeqNum ());
      // 在交换期间快照LSDB头部以保证一致性
      for (const auto &pair : m_app.m_routerLsdb) // 遍历路由器LSDB
        {
          // L1 LSA不能跨越区域
          if (neighbor->GetArea () == localArea)
            {
              // 如果邻居在同一区域内，将LSA头部添加到DBD队列
              neighbor->AddDbdQueue (pair.second.first);
            }
        }
      for (const auto &pair : m_app.m_l1SummaryLsdb) // 遍历L1摘要LSDB
        {
          // L1 LSA不能跨越区域
          if (neighbor->GetArea () == localArea)
            {
              // 如果邻居在同一区域内，将LSA头部添加到DBD队列
              neighbor->AddDbdQueue (pair.second.first);
            }
        }
      // 如果需要交换区域LSA
      if (shouldExchangeAreaLsas)
        {
          for (const auto &pair : m_app.m_areaLsdb) // 遍历区域LSDB
            {
              // 将LSA头部添加到DBD队列
              neighbor->AddDbdQueue (pair.second.first);
            }
          for (const auto &pair : m_app.m_l2SummaryLsdb) // 遍历L2摘要LSDB
            {
              // 将LSA头部添加到DBD队列
              neighbor->AddDbdQueue (pair.second.first);
            }
        }
      // 以从模式协商DBD
      NegotiateDbd (ifIndex, neighbor, false);
      // 将邻居状态设置为交换状态
      const auto oldState = neighbor->GetState ();
      neighbor->SetState (OspfNeighbor::Exchange);
      m_app.EmitNeighborDiag (
          ifIndex, neighbor, "STATE_CHANGE",
          "old=" + m_app.NeighborStateToString (oldState) + " new=Exchange reason=DbdNegotiated role=Slave");
    }
  // 如果自身是主节点且DBD的MS位为0
  else if (m_app.m_routerId.Get () > neighbor->GetRouterId ().Get () && !dbd->GetBitMS ())
    {
      // 记录设置为主节点的日志
      NS_LOG_INFO ("Set to master (" << m_app.m_routerId << " > " << neighbor->GetRouterId ()
                                     << ") with DD Seq Num: " << neighbor->GetDDSeqNum ());
      // 在交换期间快照LSDB头部以保证一致性
      for (const auto &pair : m_app.m_routerLsdb) // 遍历路由器LSDB
        {
          // 如果邻居在同一区域内，将LSA头部添加到DBD队列
          if (neighbor->GetArea () == localArea)
            {
              neighbor->AddDbdQueue (pair.second.first);
            }
        }
      for (const auto &pair : m_app.m_l1SummaryLsdb) // 遍历L1摘要LSDB
        {
          // 如果邻居在同一区域内，将LSA头部添加到DBD队列
          if (neighbor->GetArea () == localArea)
            {
              neighbor->AddDbdQueue (pair.second.first);
            }
        }
      // 如果需要交换区域LSA
      if (shouldExchangeAreaLsas)
        {
          for (const auto &pair : m_app.m_areaLsdb) // 遍历区域LSDB
            {
              // 将LSA头部添加到DBD队列
              neighbor->AddDbdQueue (pair.second.first);
            }
          for (const auto &pair : m_app.m_l2SummaryLsdb) // 遍历L2摘要LSDB
            {
              // 将LSA头部添加到DBD队列
              neighbor->AddDbdQueue (pair.second.first);
            }
        }
      // 将邻居状态设置为交换状态
      const auto oldState = neighbor->GetState ();
      neighbor->SetState (OspfNeighbor::Exchange);
      m_app.EmitNeighborDiag (
          ifIndex, neighbor, "STATE_CHANGE",
          "old=" + m_app.NeighborStateToString (oldState) + " new=Exchange reason=DbdNegotiated role=Master");
      // 以主模式轮询DBD
      PollMasterDbd (ifIndex, neighbor);
    }
  return;
}

// 处理主节点DBD消息的函数，当本节点处于从节点角色时处理来自主节点的DBD
void
OspfNeighborFsm::HandleMasterDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, Ptr<OspfDbd> dbd) // 参数ifIndex是接口索引，neighbor是邻居对象指针，dbd是DBD消息指针
{
  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("Master DBD dropped due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 获取OSPF接口对象
  Ptr<OspfInterface> interface = m_app.m_ospfInterfaces[ifIndex];
  // 检查DBD序列号是否在预期范围内
  if (dbd->GetDDSeqNum () < neighbor->GetDDSeqNum () ||
      dbd->GetDDSeqNum () > neighbor->GetDDSeqNum () + 1)
    {
      // 如果序列号超出范围，丢弃数据包并记录错误日志
      NS_LOG_ERROR ("DD sequence number is out-of-order " << neighbor->GetDDSeqNum () << " <> "
                                                          << dbd->GetDDSeqNum ());
      return;
    }
  // 声明DBD响应指针
  Ptr<OspfDbd> dbdResponse;
  // 如果收到的序列号等于期望的序列号加1
  if (dbd->GetDDSeqNum () == neighbor->GetDDSeqNum () + 1)
    {
      NS_LOG_INFO ("Received duplicated DBD from Master");
      // 已经收到此DD序列号；发送最后一个DBD
      dbdResponse = neighbor->GetLastDbdSent ();
    }
  else
    {
      NS_LOG_INFO ("Received new DBD from Master");
      // 处理邻居的DBD
      auto masterLsaHeaders = dbd->GetLsaHeaders (); // 获取主节点发送的LSA头部列表
      // 将主节点的LSA头部插入邻居的LSA键集合
      for (auto header : masterLsaHeaders)
        {
          neighbor->InsertLsaKey (header);
        }

      // 生成自己的下一个DBD，回显主节点的DD序列号
      auto slaveLsaHeaders = neighbor->PopMaxMtuFromDbdQueue (interface->GetMtu ()); // 从DBD队列弹出最大MTU大小的LSA头部
      // 创建从节点的DBD响应
      dbdResponse = Create<OspfDbd> (interface->GetMtu (), 0, 0, 0, 1, 0, dbd->GetDDSeqNum ());
      // 检查DBD队列是否为空
      if (neighbor->IsDbdQueueEmpty ())
        {
          // 没有更多包（最后一个DBD）
          dbdResponse->SetBitM (0);
        }
      // 将从节点的LSA头部添加到响应DBD中
      for (auto header : slaveLsaHeaders)
        {
          dbdResponse->AddLsaHeader (header);
        }
    }
  // 构造DBD响应数据包
  Ptr<Packet> packet = dbdResponse->ConstructPacket ();
  // 封装OSPF数据包
  EncapsulateOspfPacket (packet, m_app.m_routerId, interface->GetArea (),
                         OspfHeader::OspfType::OspfDBD);
  m_app.EmitNeighborDiag (
      ifIndex, neighbor, "TX_DBD",
      "seq=" + std::to_string (dbdResponse->GetDDSeqNum ()) +
          " bitI=" + std::to_string (dbdResponse->GetBitI ()) +
          " bitM=" + std::to_string (dbdResponse->GetBitM ()) +
          " bitMS=" + std::to_string (dbdResponse->GetBitMS ()) +
          " role=Slave retrans=0");
  // 向邻居发送数据包
  m_app.SendToNeighbor (ifIndex, packet, neighbor);

  // 增加自己的DD序列号以期待下一个
  neighbor->IncrementDDSeqNum ();

  // 如果主节点没有更多LSA且从节点的DBD队列也为空
  if (!dbd->GetBitM () && neighbor->IsDbdQueueEmpty ())
    {
      // 进阶到加载状态
      AdvanceToLoading (ifIndex, neighbor);
    }
}

// 处理从节点DBD消息的函数，当本节点处于主节点角色时处理来自从节点的DBD响应
void
OspfNeighborFsm::HandleSlaveDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, Ptr<OspfDbd> dbd) // 参数ifIndex是接口索引，neighbor是邻居对象指针，dbd是从节点的DBD响应指针
{
  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("Slave DBD dropped due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 获取OSPF接口对象
  Ptr<OspfInterface> interface = m_app.m_ospfInterfaces[ifIndex];
  // 检查收到的DBD序列号是否等于期望的序列号
  if (dbd->GetDDSeqNum () != neighbor->GetDDSeqNum ())
    {
      // 如果序列号不匹配，表示乱序，记录错误日志并返回
      NS_LOG_ERROR ("DD sequence number is out-of-order");
      return;
    }
  // 处理邻居的DBD
  NS_LOG_INFO ("Received DBD response [" << dbd->GetNLsaHeaders () << "] from slave");
  // 获取LSA头部列表
  auto lsaHeaders = dbd->GetLsaHeaders ();
  // 将LSA头部插入邻居的LSA键集合
  for (auto header : lsaHeaders)
    {
      neighbor->InsertLsaKey (header);
    }
  // 没有更多LSA了
  if (!dbd->GetBitM () && neighbor->IsDbdQueueEmpty ())
    {
      // 进阶到加载状态
      AdvanceToLoading (ifIndex, neighbor);
      return;
    }
  // 增加邻居的序列号并轮询更多LSA
  neighbor->IncrementDDSeqNum ();
  // 轮询主节点DBD
  PollMasterDbd (ifIndex, neighbor);
}

// Hello协议相关的函数

// Hello超时处理函数，当邻居长时间未发送Hello消息时触发
void
OspfNeighborFsm::HelloTimeout (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("Hello timeout ignored due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 记录Hello超时和移动到Down状态的信息日志
  NS_LOG_INFO ("Hello timeout. Move to Down");
  // 将接口设置为down状态
  FallbackToDown (ifIndex, neighbor);

  // 记录接口移除邻居的调试日志
  NS_LOG_DEBUG ("Interface " << ifIndex << " has removed routerId: " << neighbor->GetRouterId ()
                             << ", remoteIp" << neighbor->GetIpAddress () << " neighbors");

  // 为了扩展性移除邻居（TODO: 延迟移除）
  m_app.m_ospfInterfaces[ifIndex]->RemoveNeighbor (neighbor->GetRouterId (), neighbor->GetIpAddress ());
}

// 刷新Hello超时函数，更新邻居的Hello消息接收时间
void
OspfNeighborFsm::RefreshHelloTimeout (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("Hello timeout refresh ignored due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 获取远程IP地址
  uint32_t remoteIp = neighbor->GetIpAddress ().Get ();
  // 刷新定时器
  // 检查是否已有对应的Hello超时定时器
  if (m_app.m_helloTimeouts[ifIndex].find (remoteIp) == m_app.m_helloTimeouts[ifIndex].end () ||
      m_app.m_helloTimeouts[ifIndex][remoteIp].IsRunning ())
    {
      // 如果定时器存在且正在运行，先移除它
      m_app.m_helloTimeouts[ifIndex][remoteIp].Remove ();
    }
  // 设置新的Hello超时定时器，调度时间为路由器死亡间隔加上随机抖动
  m_app.m_helloTimeouts[ifIndex][remoteIp] =
      Simulator::Schedule (MilliSeconds (m_app.m_ospfInterfaces[ifIndex]->GetRouterDeadInterval ()) +
                   MilliSeconds (m_app.m_jitterRv->GetValue ()),
                           &OspfApp::HelloTimeout, &m_app, ifIndex, neighbor);
}

// Init状态处理函数

// 回退到Init状态的函数，当邻居关系降级时执行
void
OspfNeighborFsm::FallbackToInit (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 记录移动到Init状态的信息日志
  NS_LOG_INFO ("Move to Init");
  // TODO: 延迟路由器LSA更新直到链路完全断开
  // 将邻居状态设置为Init
  const auto oldState = neighbor->GetState ();
  neighbor->SetState (OspfNeighbor::Init);
  m_app.EmitNeighborDiag (ifIndex, neighbor, "STATE_CHANGE",
                          "old=" + m_app.NeighborStateToString (oldState) +
                              " new=Init reason=FallbackToInit");

  // 填充当前路由器LSDB（限流以防止LSA风暴）
  m_app.ThrottledRecomputeRouterLsa ();

  // 处理新LSA并根据需要生成/洪泛区域LSA
  m_app.ProcessLsa (m_app.m_routerLsdb[m_app.m_routerId.Get ()]);

  // 清除超时定时器
  neighbor->RemoveTimeout ();
  neighbor->ClearKeyedTimeouts ();
}

// Down状态处理函数

// 回退到Down状态的函数，当邻居关系完全断开时执行
void
OspfNeighborFsm::FallbackToDown (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 将邻居状态设置为Down
  const auto oldState = neighbor->GetState ();
  neighbor->SetState (OspfNeighbor::Down);
  m_app.EmitNeighborDiag (ifIndex, neighbor, "STATE_CHANGE",
                          "old=" + m_app.NeighborStateToString (oldState) +
                              " new=Down reason=FallbackToDown");
  // 填充当前路由器LSDB（限流以防止LSA风暴）
  m_app.ThrottledRecomputeRouterLsa ();

  // 处理新LSA并根据需要生成/洪泛区域LSA
  m_app.ProcessLsa (m_app.m_routerLsdb[m_app.m_routerId.Get ()]);

  // 清除超时定时器
  neighbor->RemoveTimeout ();
  neighbor->ClearKeyedTimeouts ();
}

// ExStart状态处理函数

// 协商DBD的函数，用于主从节点选举和初始序列号设置
void
OspfNeighborFsm::NegotiateDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor, bool bitMS) // 参数ifIndex是接口索引，neighbor是邻居对象指针，bitMS是主从标志位
{
  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("Negotiate DBD aborted due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 获取接口对象
  auto interface = m_app.m_ospfInterfaces[ifIndex];
  // 获取DD序列号
  uint32_t ddSeqNum = neighbor->GetDDSeqNum ();
  // 记录DD序列号生成和协商的日志
  NS_LOG_INFO ("DD Sequence Num (" << ddSeqNum << ") is generated to negotiate neighbor "
                                   << neighbor->GetNeighborString () << " via interface "
                                   << ifIndex);
  m_app.EmitNeighborDiag (
      ifIndex, neighbor, "NEGOTIATE_DBD",
      "seq=" + std::to_string (ddSeqNum) + " role=" + (bitMS ? "Master" : "Slave"));
  // 创建OSPF DBD对象
  Ptr<OspfDbd> ospfDbd = Create<OspfDbd> (interface->GetMtu (), 0, 0, 1, 1, bitMS, ddSeqNum);
  // 构造DBD数据包
  Ptr<Packet> packet = ospfDbd->ConstructPacket ();
  // 封装OSPF数据包
  EncapsulateOspfPacket (packet, m_app.m_routerId, interface->GetArea (),
                         OspfHeader::OspfType::OspfDBD);

  // 如果MS位为真
  if (bitMS)
    {
      // 主节点持续发送DBD直到停止
      NS_LOG_INFO ("Router started advertising as master");
      // 以重传间隔定期向邻居发送DBD
      m_app.SendToNeighborInterval (
          m_app.m_rxmtInterval + MilliSeconds (m_app.m_jitterRv->GetValue ()), ifIndex,
          packet, neighbor);
    }
  else
    {
      // 移除超时定时器
      neighbor->RemoveTimeout ();
      // 隐式确认，以从模式回复
      NS_LOG_INFO ("Router responds as slave");
      m_app.EmitNeighborDiag (
          ifIndex, neighbor, "TX_DBD",
          "seq=" + std::to_string (ddSeqNum) + " bitI=1 bitM=1 bitMS=0 role=Slave retrans=0");
      // 向邻居发送DBD
      m_app.SendToNeighbor (ifIndex, packet, neighbor);
    }
}

// Exchange状态处理函数

// 轮询主节点DBD的函数，当本节点为主节点时主动请求邻居的LSA头部
void
OspfNeighborFsm::PollMasterDbd (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("Poll master DBD aborted due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 获取接口对象
  auto interface = m_app.m_ospfInterfaces[ifIndex];
  // 获取DD序列号
  uint32_t ddSeqNum = neighbor->GetDDSeqNum ();

  // 创建OSPF DBD对象
  Ptr<OspfDbd> ospfDbd = Create<OspfDbd> (interface->GetMtu (), 0, 0, 0, 1, 1, ddSeqNum);
  // 从DBD队列中弹出最大MTU大小的LSA头部
  std::vector<LsaHeader> lsaHeaders = neighbor->PopMaxMtuFromDbdQueue (interface->GetMtu ());
  // 检查DBD队列是否为空
  if (neighbor->IsDbdQueueEmpty ())
    {
      // 没有更多包（最后一个DBD）
      ospfDbd->SetBitM (0);
    }
  // 将LSA头部添加到DBD中
  for (auto header : lsaHeaders)
    {
      ospfDbd->AddLsaHeader (header);
    }
  // 构造DBD数据包
  Ptr<Packet> packet = ospfDbd->ConstructPacket ();
  // 封装OSPF数据包
  EncapsulateOspfPacket (packet, m_app.m_routerId, interface->GetArea (),
                         OspfHeader::OspfType::OspfDBD);

  // 持续发送DBD直到从从节点收到相应的DBD
  NS_LOG_INFO ("Master start polling for DBD with LSAs");
  // 以重传间隔定期向邻居发送DBD
  m_app.SendToNeighborInterval (
      m_app.m_rxmtInterval + MilliSeconds (m_app.m_jitterRv->GetValue ()), ifIndex, packet,
      neighbor);
}

// Loading状态处理函数

// 进阶到加载状态的函数，当数据库交换完成后开始LSA请求过程
void
OspfNeighborFsm::AdvanceToLoading (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 记录数据库交换完成和进阶到加载状态的信息日志
  NS_LOG_INFO ("Database exchange is done. Advance to Loading");
  // 将邻居状态设置为加载状态
  const auto oldState = neighbor->GetState ();
  neighbor->SetState (OspfNeighbor::Loading);
  m_app.EmitNeighborDiag (ifIndex, neighbor, "STATE_CHANGE",
                          "old=" + m_app.NeighborStateToString (oldState) +
                              " new=Loading reason=ExchangeDone");
  m_app.EmitNeighborDiag (ifIndex, neighbor, "ENTER_LOADING", "");
  // 移除超时定时器
  neighbor->RemoveTimeout ();
  // 比较并发送LSR（链路状态请求）
  CompareAndSendLsr (ifIndex, neighbor);
}

// 比较并发送LSR的函数，比较本地LSA与邻居LSA并请求缺失的LSA
void
OspfNeighborFsm::CompareAndSendLsr (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 获取本地区域ID
  const uint32_t localArea = m_app.GetInterfaceArea (ifIndex);
  // 检查是否应交换区域LSA（当邻居区域与本地区域不同时）
  const bool shouldExchangeAreaLsas =
      m_app.m_enableAreaProxy && (neighbor->GetArea () != localArea);

  // 创建本地LSA头部向量
  std::vector<LsaHeader> localLsaHeaders;
  // 遍历路由器LSDB
  for (auto &[remoteRouterId, lsa] : m_app.m_routerLsdb)
    {
      // 如果邻居在同一区域内
      if (neighbor->GetArea () == localArea)
        {
          // 将LSA头部添加到本地LSA头部向量
          localLsaHeaders.emplace_back (lsa.first);
        }
    }
  // 遍历L1摘要LSDB
  for (auto &[remoteRouterId, lsa] : m_app.m_l1SummaryLsdb)
    {
      // 如果邻居在同一区域内
      if (neighbor->GetArea () == localArea)
        {
          // 将LSA头部添加到本地LSA头部向量
          localLsaHeaders.emplace_back (lsa.first);
        }
    }
  // 如果需要交换区域LSA
  if (shouldExchangeAreaLsas)
    {
      // 遍历区域LSDB
      for (auto &[remoteAreaId, lsa] : m_app.m_areaLsdb)
        {
          // 将LSA头部添加到本地LSA头部向量
          localLsaHeaders.emplace_back (lsa.first);
        }
      // 遍历L2摘要LSDB
      for (auto &[remoteAreaId, lsa] : m_app.m_l2SummaryLsdb)
        {
          // 将LSA头部添加到本地LSA头部向量
          localLsaHeaders.emplace_back (lsa.first);
        }
    }
  // 记录本地LSA数量信息日志
  NS_LOG_INFO ("Number of local LSAs: " << localLsaHeaders.size ());
  // 将过时的LSA键添加到请求队列
  neighbor->AddOutdatedLsaKeysToQueue (localLsaHeaders);
  // 记录过时LSA数量信息日志
  NS_LOG_INFO ("Number of outdated LSA: " << neighbor->GetLsrQueueSize ());
  m_app.EmitNeighborDiag (
      ifIndex, neighbor, "LOADING_COMPARE",
      "localLsa=" + std::to_string (localLsaHeaders.size ()) +
          " outstanding=" + std::to_string (neighbor->GetLsrQueueSize ()));
  // 发送下一个LSR
  SendNextLsr (ifIndex, neighbor);
}

// 发送下一个LSR的函数，从队列中取出LSA请求并发送
void
OspfNeighborFsm::SendNextLsr (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  const uint32_t outstandingBefore = neighbor->GetLsrQueueSize ();
  // 检查LSR队列是否为空
  if (neighbor->IsLsrQueueEmpty ())
    {
      // 记录过时LSA数量信息日志
      NS_LOG_INFO ("Number of outdated LSA: " << neighbor->GetLsrQueueSize ());
      m_app.EmitNeighborDiag (ifIndex, neighbor, "LOADING_EMPTY_TO_FULL",
                              "outstanding=0");
      // 进阶到完全状态
      AdvanceToFull (ifIndex, neighbor);
      return;
    }

  // 检查接口索引是否有效且对应接口存在
  if (ifIndex >= m_app.m_ospfInterfaces.size () || m_app.m_ospfInterfaces[ifIndex] == nullptr)
    {
      // 如果接口索引无效或接口不存在，记录警告日志并返回
      NS_LOG_WARN ("LSR send aborted due to invalid ifIndex: " << ifIndex);
      return;
    }
  // 获取接口对象
  auto interface = m_app.m_ospfInterfaces[ifIndex];
  // 从LSR队列中弹出最大MTU大小的LSA键
  std::vector<LsaHeader::LsaKey> lsaKeys = neighbor->PopMaxMtuFromLsrQueue (interface->GetMtu ());
  const uint32_t outstandingAfter = neighbor->GetLsrQueueSize ();
  // 创建链路状态请求对象
  Ptr<LsRequest> lsRequest = Create<LsRequest> (lsaKeys);
  // 构造LSR数据包
  Ptr<Packet> packet = lsRequest->ConstructPacket ();
  // 封装OSPF数据包
  EncapsulateOspfPacket (packet, m_app.m_routerId, interface->GetArea (),
                         OspfHeader::OspfType::OspfLSRequest);
  // 设置最后发送的LSR
  neighbor->SetLastLsrSent (lsRequest);
  m_app.EmitNeighborDiag (
      ifIndex, neighbor, "TX_LSR",
      "requested=" + std::to_string (lsaKeys.size ()) +
          " outstandingBefore=" + std::to_string (outstandingBefore) +
          " outstandingAfter=" + std::to_string (outstandingAfter));
  // 以重传间隔定期向邻居发送LSR
  m_app.SendToNeighborInterval (
      m_app.m_rxmtInterval + MilliSeconds (m_app.m_jitterRv->GetValue ()), ifIndex, packet,
      neighbor);
}

// Full状态处理函数

// 进阶到完全状态的函数，当LSA加载完成后建立完全邻接关系
void
OspfNeighborFsm::AdvanceToFull (uint32_t ifIndex, Ptr<OspfNeighbor> neighbor) // 参数ifIndex是接口索引，neighbor是邻居对象指针
{
  // 记录LSR队列为空、加载完成和进阶到完全状态的信息日志
  NS_LOG_INFO ("LSR Queue is empty. Loading is done. Advance to FULL");
  // 将邻居状态设置为完全状态
  const auto oldState = neighbor->GetState ();
  neighbor->SetState (OspfNeighbor::Full);
  m_app.EmitNeighborDiag (ifIndex, neighbor, "STATE_CHANGE",
                          "old=" + m_app.NeighborStateToString (oldState) +
                              " new=Full reason=LoadingDone");
  m_app.EmitNeighborDiag (ifIndex, neighbor, "FULL_TRIGGER_ROUTER_LSA", "");
  // 移除数据同步超时定时器
  neighbor->RemoveTimeout ();

  // 填充当前路由器LSDB（限流以防止LSA风暴）
  m_app.ThrottledRecomputeRouterLsa ();

  // 处理新LSA并根据需要生成/洪泛区域LSA
  m_app.ProcessLsa (m_app.m_routerLsdb[m_app.m_routerId.Get ()]);
}

} // namespace ns3
