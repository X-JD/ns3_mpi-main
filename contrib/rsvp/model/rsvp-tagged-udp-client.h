/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#ifndef RSVP_TAGGED_UDP_CLIENT_H
#define RSVP_TAGGED_UDP_CLIENT_H

#include "ns3/address.h"
#include "ns3/application.h"
#include "ns3/data-rate.h"
#include "ns3/event-id.h"
#include "rsvp-qos-forwarder.h"
#include "ns3/ipv4-route.h"

#include <map>
#include <unordered_map>

namespace ns3
{

class Socket;
class Packet;
class RsvpApp;
class UniformRandomVariable;

/**
 * \ingroup applications
 * \brief 发送携带 RsvpFlowTag 的 UDP 流量发生器。
 *
 * 该应用用于 RSVP 示例/测试：生成带 sessionId 与 reserved 标记的数据包，
 * 以驱动 RsvpQosForwarder 的 protected/best-effort 分类逻辑。
 */
class RsvpTaggedUdpClient : public Application
{
  public:
    static TypeId GetTypeId();

    RsvpTaggedUdpClient();
    ~RsvpTaggedUdpClient() override;

    /**
     * \brief 设置目标地址与端口。
     */
    void SetRemote(Address remoteAddress, uint16_t remotePort);
    /**
     * \brief 设置数据包标签中的 sessionId。
     */
    void SetSessionId(uint32_t sessionId);
    void SetFlowId(uint32_t flowId);
    /**
     * \brief 设置数据包标签中的 reserved 标志。
     */
    void SetIsReserved(bool isReserved);
    void SetRsvpApp(Ptr<RsvpApp> rsvpApp);
    /**
     * \brief 设置同节点本地 RsvpQosForwarder。
     *
     * 如果设置了该指针，SendPacket() 会直接调用 forwarder->EnqueuePacket(packet)，
     * 不再依赖 UDP socket 把包回送到本节点 forwarder。
     */
    /**
     * \brief 设置可选发送抖动，用于避免周期性 UDP 源与固定速率转发器发生相位锁定。
     */
    void SetSendJitter(bool enable, double fraction);
    void SetMrPathSourceOutInterface(uint32_t pathId, uint32_t interfaceIndex);
    void ClearMrPathSourceOutInterfaces();
    uint64_t GetOriginalTxPackets() const;
    uint64_t GetReplicaTxPackets() const;
    void SendExternalPayload(Ptr<Packet> payload);
    void SendExternalPayload(Ptr<Packet> payload, uint64_t externalSeq);

  protected:
    void StartApplication() override;
    void StopApplication() override;

  private:
    void SendPacket();
    bool SendPayloadPacket(Ptr<Packet> packet, uint64_t sequence, bool warnOnLimit);
    void InitializeMrPathSockets();
    void ScheduleNextTx();
    Address BuildRemote() const;
    Ptr<Socket> GetOrCreateSocketForPath(uint32_t pathId, const Ipv4Address& nextHop);

    /**
     * \brief Build (or look up) an explicit Ipv4Route for the given MR path.
     */
    bool BuildRouteForPath(uint32_t pathId, Ptr<Ipv4Route>& route);

    Ptr<Socket> m_socket;
    std::map<uint32_t, Ptr<Socket>> m_pathSockets; // Per-path sockets for MR
    std::map<uint32_t, Ptr<Ipv4Route>> m_pathRoutes; // Per-path explicit routes for MR
    std::map<uint32_t, uint32_t> m_mrPathSourceOutInterfaceByPathId;
    Address m_remoteAddress;
    uint16_t m_remotePort;
    uint32_t m_packetSize;
    DataRate m_dataRate;
    uint32_t m_maxPackets;
    bool m_externalDrivenMode;
    bool m_enableSendJitter;
    double m_sendJitterFraction;
    Ptr<UniformRandomVariable> m_sendJitterRv;
    uint32_t m_sessionId;
    uint32_t m_flowId;
    bool m_isReserved;
    bool m_enableMrRsvp;
    uint32_t m_mrGroupId;
    uint32_t m_mrReplicaCount;
    uint32_t m_mrSequence;
    Ptr<RsvpApp> m_rsvpApp;
    uint64_t m_originalTxPackets;
    uint64_t m_replicaTxPackets;
    EventId m_sendEvent;
    bool m_running;
};

} // namespace ns3

#endif /* RSVP_TAGGED_UDP_CLIENT_H */
