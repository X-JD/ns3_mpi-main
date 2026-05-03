/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#ifndef RSVP_SCENARIO_HELPER_H
#define RSVP_SCENARIO_HELPER_H

#include "ns3/application-container.h"
#include "ns3/data-rate.h"
#include "ns3/ipv4-address.h"
#include "ns3/node-container.h"
#include "ns3/nstime.h"
#include "ns3/ptr.h"

#include <cstdint>
#include <map>

namespace ns3
{

class Node;
class RsvpApp;
class RsvpRouteProvider;

/**
 * \ingroup applications
 * \brief 单播 RSVP 会话配置（helper 层场景描述）。
 *
 * 该结构用于 example 层声明“谁发起会话、谁接收会话、请求多少带宽、何时启动/停止”。
 * 它不改变 RsvpApp 的 Path/Resv/PathTear/timeout/admission control 语义。
 */
struct RsvpSessionConfig
{
    uint32_t sessionId = 0;
    Ptr<Node> sender;
    Ptr<Node> receiver;
    DataRate reservedRate = DataRate("0bps");
    Time startTime = Seconds(0);
    Time stopTime = Seconds(0);
    bool enablePathTear = false;
};

/**
 * \ingroup applications
 * \brief RSVP 安装结果。
 *
 * 保存已安装应用集合与 nodeId -> RsvpApp 映射，
 * 方便 example 在安装后继续做检查或精细调度。
 */
struct RsvpInstallResult
{
    ApplicationContainer apps;
    std::map<uint32_t, Ptr<RsvpApp>> appsByNodeId;

    /**
     * \brief 通过节点查询已安装 RsvpApp。
     */
    Ptr<RsvpApp> GetApp(Ptr<Node> node) const;

    /**
     * \brief 通过 nodeId 查询已安装 RsvpApp。
     */
    Ptr<RsvpApp> GetApp(uint32_t nodeId) const;
};

/**
 * \ingroup applications
 * \brief RSVP 场景安装与调度辅助器（第一阶段）。
 *
 * RsvpScenarioHelper 位于 helper 层，定位是“简化 example 的安装与调度样板代码”。
 * 它只负责：
 * - 批量安装 RsvpApp；
 * - 绑定 route provider；
 * - 配置默认/按接口 capacity；
 * - 组织会话配置与 PATH/PathTear 调度。
 *
 * 它不负责：
 * - 修改 RSVP 协议状态机；
 * - 替代 RsvpApp 的 Path/Resv/PathTear/timeout/admission control 逻辑；
 * - 自动创建 OSPF、QoS forwarder、failure reroute 或 stress 流程。
 *
 * 与 RsvpAppHelper 的关系：
 * - RsvpAppHelper 负责对象工厂与基础安装；
 * - RsvpScenarioHelper 在其之上增加场景级参数注入与调度封装。
 */
class RsvpScenarioHelper
{
  public:
    RsvpScenarioHelper();

    void SetRsvpPort(uint16_t port);
    void SetRefreshInterval(Time interval);
    void SetStateTimeout(Time timeout);
    void SetDefaultInterfaceCapacity(DataRate capacity);

    void SetRouteProvider(Ptr<Node> node, Ptr<RsvpRouteProvider> provider);
    void SetRouteProviders(const std::map<uint32_t, Ptr<RsvpRouteProvider>>& providers);

    RsvpInstallResult Install(NodeContainer nodes);

    void SetInterfaceCapacity(Ptr<Node> node, uint32_t interfaceIndex, DataRate capacity);
    void SetInterfaceCapacity(uint32_t nodeId, uint32_t interfaceIndex, DataRate capacity);

    void AddUnicastSession(uint32_t sessionId,
                           Ptr<Node> sender,
                           Ptr<Node> receiver,
                           DataRate reservedRate);
    /**
     * \brief 便捷会话配置接口（第一阶段+第二阶段通用）。
     *
     * 该接口仅组合已有能力：
     * - AddUnicastSession(sessionId, sender, receiver, reservedRate)
     * - 可选 ScheduleSessionStart(sessionId, startTime)
     * - 可选 SchedulePathTear(sessionId, stopTime)
     *
     * 它只减少 example 样板代码，不改变 RSVP 协议状态机，
     * 也不会自动实现路由变化检测或完整故障恢复流程。
     */
    void AddUnicastSession(const RsvpSessionConfig& config);

    void ScheduleSessionStart(uint32_t sessionId, Time startTime);
    void SchedulePathTear(uint32_t sessionId, Time tearTime);

    Ptr<RsvpApp> GetApp(Ptr<Node> node) const;
    Ptr<RsvpApp> GetApp(uint32_t nodeId) const;

  private:
    struct SessionRuntime
    {
        uint32_t sessionId = 0;
        Ptr<Node> sender;
        Ptr<Node> receiver;
        DataRate reservedRate = DataRate("0bps");
    };

    static uint32_t ToKbps(DataRate rate);
    static Ipv4Address GetPrimaryIpv4Address(Ptr<Node> node);

    void ApplySessionConfig(const SessionRuntime& session);
    void ApplyRouteProvider(uint32_t nodeId, Ptr<RsvpRouteProvider> provider);
    void ApplyInterfaceCapacities(uint32_t nodeId);

    uint16_t m_rsvpPort;
    Time m_refreshInterval;
    Time m_stateTimeout;
    bool m_hasDefaultCapacity;
    DataRate m_defaultCapacity;

    std::map<uint32_t, Ptr<RsvpRouteProvider>> m_routeProviders;
    std::map<uint32_t, std::map<uint32_t, DataRate>> m_interfaceCapacities;
    std::map<uint32_t, SessionRuntime> m_sessions;

    RsvpInstallResult m_installResult;
};

} // namespace ns3

#endif /* RSVP_SCENARIO_HELPER_H */
