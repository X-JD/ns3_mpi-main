/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

/**
 * \file rsvp-tagged-udp-server.h
 * \brief RsvpTaggedUdpClient 对端业务服务器（tagged UDP）。
 *
 * RsvpTaggedUdpServer 是 RsvpTaggedUdpClient 的实际业务接收端：
 * - 通过 UDP socket 监听并接收 tagged UDP 业务包；
 * - 解析 RsvpFlowTag 并校验 sessionId / reserved；
 * - 仅把校验通过的数据计入 GetRxPackets/GetRxBytes（业务接收成功）；
 * - 校验失败或无 tag 的数据计入 unexpected 统计。
 *
 * 该类不是普通 PacketSink，也不是仅用于统计的 sink。
 */

#ifndef RSVP_TAGGED_UDP_SERVER_H
#define RSVP_TAGGED_UDP_SERVER_H

#include "ns3/application.h"

namespace ns3
{

class Socket;

/**
 * \ingroup applications
 * \brief RsvpTaggedUdpClient 的 tagged UDP 业务对端服务器。
 *
 * 该应用在监听端口上实际接收 UDP 业务包，并按 RsvpFlowTag 进行校验：
 * - sessionId 必须匹配 ExpectedSessionId；
 * - reserved 标记必须匹配 RequireReserved。
 *
 * GetRxPackets/GetRxBytes 表示业务服务器实际接收且校验通过的包/字节；
 * 不匹配的包只计入 unexpected，不算业务接收成功。
 */
class RsvpTaggedUdpServer : public Application
{
  public:
    static TypeId GetTypeId();

    RsvpTaggedUdpServer();
    ~RsvpTaggedUdpServer() override;

    uint64_t GetRxPackets() const;
    uint64_t GetRxBytes() const;
    uint64_t GetUnexpectedPackets() const;
    uint64_t GetUnexpectedBytes() const;
    uint64_t GetTotalPackets() const;
    uint64_t GetTotalBytes() const;

  protected:
    void StartApplication() override;
    void StopApplication() override;
    void DoDispose() override;

  private:
    void HandleRead(Ptr<Socket> socket);

    Ptr<Socket> m_socket;
    uint16_t m_listenPort;
    uint32_t m_expectedSessionId;
    bool m_requireReserved;

    uint64_t m_rxPackets;
    uint64_t m_rxBytes;
    uint64_t m_unexpectedPackets;
    uint64_t m_unexpectedBytes;
    uint64_t m_totalPackets;
    uint64_t m_totalBytes;
};

} // namespace ns3

#endif /* RSVP_TAGGED_UDP_SERVER_H */
