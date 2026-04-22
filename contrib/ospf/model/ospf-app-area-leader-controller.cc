/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "ospf-app-area-leader-controller.h"

#include "ospf-app-private.h"

namespace ns3 {

// ============================================================
// 构造函数
// ============================================================
 
// 构造函数：接收 OspfApp 的引用并存储，控制器本身不持有 OspfApp 对象的所有权
OspfAreaLeaderController::OspfAreaLeaderController (OspfApp &app)
  : m_app (app)  // 成员初始化列表：将传入的 app 引用绑定到成员变量 m_app
{
  // 构造函数体为空，所有初始化通过成员初始化列表完成
}
 
// ============================================================
// ScheduleInitialLeadershipAttempt —— 初始调度领导者尝试
// ============================================================
 
void
OspfAreaLeaderController::ScheduleInitialLeadershipAttempt ()
{
  // 初始化时将当前节点标记为"非领导者"状态
  m_app.m_isAreaLeader = false;
 
  // 调度一个延迟事件：在 (routerDeadInterval + 随机抖动) 后调用 OspfApp::AreaLeaderBegin
  // routerDeadInterval：邻居失效等待时间，确保在邻居发现完成后再参与选举
  // m_jitterRv->GetValue()：随机抖动（毫秒），防止多个节点在完全相同时刻发起选举，
  //                         避免竞争条件（race condition）
  // Simulator::Schedule：NS-3 核心调度器，注册未来某时刻执行的回调函数
  m_app.m_areaLeaderBeginTimer =
  Simulator::Schedule (m_app.m_routerDeadInterval + MilliSeconds (m_app.m_jitterRv->GetValue ()),
                           &OspfApp::AreaLeaderBegin, &m_app);
  // 返回值（EventId）保存在 m_areaLeaderBeginTimer，供后续取消或检查定时器状态使用
}
 
// ============================================================
// UpdateLeadershipEligibility —— 更新领导者资格（LSDB 变化时调用）
// ============================================================
 
void
OspfAreaLeaderController::UpdateLeadershipEligibility ()
{
  // 判断当前节点是否拥有整个区域内最小的 Router ID
  // m_routerLsdb 是一个有序 map，键为 Router ID（uint32_t），begin()->first 即最小键
  // m_routerId.Get() 返回当前节点 Router ID 的原始 uint32_t 值
  if (m_app.m_routerLsdb.begin ()->first == m_app.m_routerId.Get ())
    {
      // 当前节点 Router ID 最小，具备成为领导者的资格
      // 如果尚未成为领导者，且领导者启动定时器还未在运行中
      if (!m_app.m_isAreaLeader && !m_app.m_areaLeaderBeginTimer.IsRunning ())
        {
          // 重新调度 AreaLeaderBegin 事件（逻辑与初始调度相同）
          // 使用 routerDeadInterval + 随机抖动，确保等待足够时间后再宣布自己为领导者
          m_app.m_areaLeaderBeginTimer = Simulator::Schedule (
              m_app.m_routerDeadInterval + MilliSeconds (m_app.m_jitterRv->GetValue ()),
              &OspfApp::AreaLeaderBegin, &m_app);
        }
      // 若定时器已在运行（即已有待执行的选举事件），则不做任何操作，等待其自然触发
    }
  else
    {
      // 当前节点 Router ID 不是最小，不具备领导者资格
 
      // 如果领导者启动定时器正在运行，则取消它（放弃此次选举尝试）
      if (m_app.m_areaLeaderBeginTimer.IsRunning ())
        {
          m_app.m_areaLeaderBeginTimer.Remove (); // 从 NS-3 调度队列中移除该事件
        }
 
      // 如果当前节点已经是领导者（之前当选，但现在出现了更小 ID 的节点），则立即卸任
      if (m_app.m_isAreaLeader)
        {
          m_app.AreaLeaderEnd (); // 触发领导者卸任逻辑（停止泛洪 LSA 等）
        }
    }
}
 
// ============================================================
// Begin —— 正式成为区域领导者
// ============================================================
 
void
OspfAreaLeaderController::Begin ()
{
  // NS-3 日志宏：在日志系统中记录函数被调用，输出 OspfApp 对象地址（用于调试追踪）
  NS_LOG_FUNCTION (&m_app);
 
  // 控制台输出：打印当前节点成为领导者的区域 ID 和 Router ID，便于仿真调试观察
  std::cout << "Area Leader Begin " << m_app.m_areaId << ", " << m_app.m_routerId << std::endl;
 
  // 将节点标记为当前区域的领导者
  m_app.m_isAreaLeader = true;
 
  // 领导者职责一：重新计算并泛洪 Area-LSA（描述本区域网络拓扑的链路状态通告）
  // 通过向本区域所有接口泛洪 LSU（Link State Update）报文来通知其他节点
  m_app.RecomputeAreaLsa ();
 
  // 领导者职责二：重新计算并泛洪 L2 Summary LSA（二层汇总 LSA）
  // 用于向其他区域通告本区域的路由前缀，支持跨区域（L2）路由
  m_app.RecomputeL2SummaryLsa ();
}
 
// ============================================================
// End —— 卸任区域领导者
// ============================================================
 
void
OspfAreaLeaderController::End ()
{
  // NS-3 日志宏：记录卸任事件，便于调试
  NS_LOG_FUNCTION (&m_app);
 
  // 清除领导者标志，节点不再以领导者身份运行
  m_app.m_isAreaLeader = false;
 
  // TODO: 停止泛洪 Area-LSA 和 Summary-LSA-Area 的逻辑尚未实现
  // 正式实现中应在此处：
  //   1. 停止周期性 LSA 泛洪定时器
  //   2. 向邻居发送撤销通告（可选，取决于协议设计）
  //   3. 清理相关状态（如 LSA 条目标记失效）
}

} // namespace ns3
