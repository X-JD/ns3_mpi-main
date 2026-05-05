/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#ifndef RSVP_QOS_FORWARDER_H
#define RSVP_QOS_FORWARDER_H

#include "rsvp-route-provider.h"

#include "ns3/address.h"
#include "ns3/application.h"
#include "ns3/data-rate.h"
#include "ns3/event-id.h"
#include "ns3/ipv4-address.h"

#include <cstdint>
#include <limits>
#include <map>
#include <queue>

namespace ns3
{

class Packet;
class Socket;

/**
 * \ingroup applications
 * \brief RSVP 受保护流量的应用层 QoS 转发原型。
 *
 * 该组件通过 RsvpFlowTag(sessionId) 识别 protected 流量，并结合
 * token bucket 在应用层实现简化的 protected/best-effort 竞争转发。
 *
 * \warning 该组件不是 ns-3 TrafficControl/QueueDisc/NetDevice 层的真实接口调度。
 * 它用于 RSVP over OSPF 机制验证，不应等同于完整 IntServ 数据面实现。
 */
class RsvpQosForwarder : public Application
{
  public:
    static constexpr uint32_t INVALID_INTERFACE = std::numeric_limits<uint32_t>::max();

    /**
     * \brief protected 会话预留元数据。
     *
     * outgoingInterface/nextHop/usesInterfaceAdmission 由控制面提供，
     * 用于记录“该会话预留来自哪个出接口语义”。
     */
    struct ProtectedReservation
    {
        uint32_t sessionId = 0;
        uint32_t reservedBandwidthKbps = 0;
        uint32_t outgoingInterface = INVALID_INTERFACE;
        Ipv4Address nextHop = Ipv4Address::GetAny();
        bool usesInterfaceAdmission = false;
    };

    /**
     * \brief 基于 RouteProvider 的会话路由查询结果。
     */
    struct ForwarderRouteDecision
    {
        bool found = false;
        uint32_t sessionId = 0;
        Ipv4Address receiverAddress = Ipv4Address::GetAny();
        Ipv4Address nextHop = Ipv4Address::GetAny();
        Ipv4Address localAddress = Ipv4Address::GetAny();
        uint32_t interfaceIndex = INVALID_INTERFACE;
        uint32_t metric = 0;
    };

    /**
     * \brief 单个数据包最终转发目标。
     *
     * 当启用 hop-by-hop 时，protected 流会尝试按 nextHop 转发到下一跳 forwarder；
     * best-effort 在当前实现中仍默认走固定 remote target。
     */
    struct ForwardTarget
    {
        bool found = false;
        bool usedHopByHop = false;
        bool nextHopIsReceiver = false;
        uint32_t sessionId = 0;
        Ipv4Address receiverAddress = Ipv4Address::GetAny();
        Ipv4Address nextHop = Ipv4Address::GetAny();
        uint16_t port = 0;
        Address address;
    };

    static TypeId GetTypeId();

    RsvpQosForwarder();
    ~RsvpQosForwarder() override;

    /**
     * \brief 绑定路由查询提供器（可选）。
     *
     * 仅用于 protected hop-by-hop 原型路径选择。
     */
    void SetRouteProvider(Ptr<RsvpRouteProvider> provider);
    Ptr<RsvpRouteProvider> GetRouteProvider() const;

    /**
     * \brief 注册 sessionId 到 receiver 地址的映射。
     *
     * 用于 hop-by-hop 场景下解析“下一跳是否已到达 receiver”。
     */
    void RegisterSessionReceiver(uint32_t sessionId, Ipv4Address receiverAddress);
    void UnregisterSessionReceiver(uint32_t sessionId);
    bool HasSessionReceiver(uint32_t sessionId) const;
    Ipv4Address GetSessionReceiver(uint32_t sessionId) const;
    bool IsReceiverNodeAddress(uint32_t sessionId, Ipv4Address nextHop) const;
    ForwarderRouteDecision ResolveSessionRoute(uint32_t sessionId) const;
    /**
     * \brief 开关 protected hop-by-hop 转发原型。
     *
     * \note 当前实现只保证 protected 流量的 hop-by-hop 语义；
     * best-effort 不应被解释为完整 hop-by-hop 数据面。
     */
    void SetHopByHopForwardingEnabled(bool enabled);
    bool IsHopByHopForwardingEnabled() const;
    /**
     * \brief 当下一跳仍为中间路由节点时，发送到其 forwarder 的 UDP 端口。
     */
    void SetNextHopForwarderPort(uint16_t port);
    uint16_t GetNextHopForwarderPort() const;
    /**
     * \brief 解析数据包应发送到 receiver sink 还是下一跳 forwarder。
     */
    ForwardTarget ResolveForwardTarget(uint32_t sessionId, bool isProtected) const;
    void RegisterMrPath(uint32_t groupId, uint32_t pathId, Ipv4Address downstreamNextHop);
    void UnregisterMrPath(uint32_t groupId, uint32_t pathId);
    bool LookupMrPathNextHop(uint32_t groupId, uint32_t pathId, Ipv4Address& nextHop) const;
    uint32_t GetMrNoPathDropCount() const;
    /**
     * \brief 从同节点本地应用直接注入数据包，绕过UDP socket回环投递。
     *
     * 用于 RsvpTaggedUdpClient 和 RsvpQosForwarder 安装在同一节点时，
     * 避免发送到本机地址后没有被本机 forwarder socket 接收的问题。
     */
    void EnqueuePacket(Ptr<Packet> packet);

    /**
     * \brief 将会话加入 protected 集合（可不带带宽）。
     */
    void AddProtectedSession(uint32_t sessionId);
    /**
     * \brief 将会话加入 protected 集合并记录预留带宽（Kbps）。
     */
    void AddProtectedSession(uint32_t sessionId, uint32_t reservedBandwidth);
    /**
     * \brief 注册完整 protected 预留元数据。
     */
    void AddProtectedSession(uint32_t sessionId,
                             uint32_t reservedBandwidth,
                             uint32_t outgoingInterface,
                             Ipv4Address nextHop,
                             bool usesInterfaceAdmission);
    void RemoveProtectedSession(uint32_t sessionId);
    bool IsProtectedSession(uint32_t sessionId) const;
    uint32_t GetReservedBandwidth(uint32_t sessionId) const;
    uint32_t GetTotalReservedBandwidth() const;
    uint32_t GetProtectedOutgoingInterface(uint32_t sessionId) const;
    Ipv4Address GetProtectedNextHop(uint32_t sessionId) const;
    bool ProtectedSessionUsesInterfaceAdmission(uint32_t sessionId) const;
    bool GetProtectedReservation(uint32_t sessionId, ProtectedReservation& reservation) const;
    double GetProtectedTokensBytes() const;
    uint32_t GetProtectedBucketSizeBytes() const;

    uint64_t GetProtectedReceivedPackets() const;
    uint64_t GetProtectedReceivedBytes() const;
    uint64_t GetBestEffortReceivedPackets() const;
    uint64_t GetBestEffortReceivedBytes() const;
    uint64_t GetProtectedForwardedPackets() const;
    uint64_t GetProtectedForwardedBytes() const;
    uint64_t GetBestEffortForwardedPackets() const;
    uint64_t GetBestEffortForwardedBytes() const;
    uint32_t GetProtectedDroppedPackets() const;
    uint32_t GetBestEffortDroppedPackets() const;

  protected:
    void StartApplication() override;
    void StopApplication() override;
    void DoDispose() override;

  private:
    void HandleRead(Ptr<Socket> socket);
    void ScheduleNextTx(Time delay);
    void TransmitNextPacket();
    bool IsPacketProtected(Ptr<Packet> packet) const;
    bool TryGetPacketSessionId(Ptr<const Packet> packet, uint32_t& sessionId) const;
    Address BuildRemoteAddress(uint16_t remotePort) const;
    void UpdateProtectedTokens();
    double GetProtectedTokenRateBytesPerSecond() const;

    Ptr<Socket> m_rxSocket;
    Ptr<Socket> m_txSocket;

    Address m_listenAddress;
    uint16_t m_listenPort;
    Address m_remoteAddress;
    uint16_t m_bestEffortRemotePort;
    uint16_t m_protectedRemotePort;
    uint16_t m_nextHopForwarderPort;
    bool m_enableHopByHopForwarding;

    DataRate m_outputRate;
    uint32_t m_queueLimitPackets;
    uint32_t m_protectedBucketSizeBytes;

    std::queue<Ptr<Packet>> m_protectedQueue;
    std::queue<Ptr<Packet>> m_bestEffortQueue;
    std::map<uint32_t, ProtectedReservation> m_protectedSessions;
    std::map<uint32_t, Ipv4Address> m_sessionReceivers;
    std::map<uint64_t, Ipv4Address> m_mrPathNextHops;
    Ptr<RsvpRouteProvider> m_routeProvider;

    double m_protectedTokensBytes;
    Time m_lastTokenUpdate;

    EventId m_sendEvent;
    bool m_running;

    uint64_t m_protectedReceivedPackets;
    uint64_t m_protectedReceivedBytes;
    uint64_t m_bestEffortReceivedPackets;
    uint64_t m_bestEffortReceivedBytes;

    uint64_t m_protectedForwardedPackets;
    uint64_t m_protectedForwardedBytes;
    uint64_t m_bestEffortForwardedPackets;
    uint64_t m_bestEffortForwardedBytes;

    uint32_t m_protectedDroppedPackets;
    uint32_t m_bestEffortDroppedPackets;
    uint32_t m_mrNoPathDrop;
};

} // namespace ns3

#endif /* RSVP_QOS_FORWARDER_H */
