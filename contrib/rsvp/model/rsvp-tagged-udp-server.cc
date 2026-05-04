/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "rsvp-tagged-udp-server.h"

#include "rsvp-flow-tag.h"

#include "ns3/boolean.h"
#include "ns3/inet-socket-address.h"
#include "ns3/log.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/socket.h"
#include "ns3/uinteger.h"
#include "ns3/udp-socket-factory.h"

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpTaggedUdpServer");

NS_OBJECT_ENSURE_REGISTERED(RsvpTaggedUdpServer);

TypeId
RsvpTaggedUdpServer::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpTaggedUdpServer")
                            .SetParent<Application>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<RsvpTaggedUdpServer>()
                            .AddAttribute("ListenPort",
                                          "UDP listen port.",
                                          UintegerValue(11001),
                                          MakeUintegerAccessor(&RsvpTaggedUdpServer::m_listenPort),
                                          MakeUintegerChecker<uint16_t>())
                            .AddAttribute("ExpectedSessionId",
                                          "Expected RSVP session id in RsvpFlowTag.",
                                          UintegerValue(1),
                                          MakeUintegerAccessor(&RsvpTaggedUdpServer::m_expectedSessionId),
                                          MakeUintegerChecker<uint32_t>())
                            .AddAttribute("RequireReserved",
                                          "Expected reserved flag in RsvpFlowTag.",
                                          BooleanValue(true),
                                          MakeBooleanAccessor(&RsvpTaggedUdpServer::m_requireReserved),
                                          MakeBooleanChecker());
    return tid;
}

RsvpTaggedUdpServer::RsvpTaggedUdpServer()
    : m_socket(nullptr),
      m_listenPort(11001),
      m_expectedSessionId(1),
      m_requireReserved(true),
      m_rxPackets(0),
      m_rxBytes(0),
      m_unexpectedPackets(0),
      m_unexpectedBytes(0),
      m_totalPackets(0),
      m_totalBytes(0)
{
}

RsvpTaggedUdpServer::~RsvpTaggedUdpServer() = default;

void
RsvpTaggedUdpServer::StartApplication()
{
    if (!m_socket)
    {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
    }

    NS_ABORT_MSG_IF(m_socket->Bind(InetSocketAddress(Ipv4Address::GetAny(), m_listenPort)) < 0,
                    "RsvpTaggedUdpServer bind failed");
    m_socket->SetRecvCallback(MakeCallback(&RsvpTaggedUdpServer::HandleRead, this));
}

void
RsvpTaggedUdpServer::StopApplication()
{
    if (m_socket)
    {
        m_socket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket>>());
        m_socket->Close();
        m_socket = nullptr;
    }
}

void
RsvpTaggedUdpServer::DoDispose()
{
    StopApplication();
    Application::DoDispose();
}

void
RsvpTaggedUdpServer::HandleRead(Ptr<Socket> socket)
{
    Address from;
    Ptr<Packet> packet;
    // 业务服务器从 UDP socket 实际读取业务包（非统计探针）。
    while ((packet = socket->RecvFrom(from)))
    {
        (void)from;
        const uint64_t packetSize = packet->GetSize();
        ++m_totalPackets;
        m_totalBytes += packetSize;

        // 读取 RsvpTaggedUdpClient 附带的 RsvpFlowTag。
        RsvpFlowTag flowTag;
        if (!packet->PeekPacketTag(flowTag))
        {
            // 无 tag：不能判定为目标业务接收，记为 unexpected。
            ++m_unexpectedPackets;
            m_unexpectedBytes += packetSize;
            continue;
        }

        // 仅当 sessionId 与 reserved 标记都匹配时，视为业务接收成功。
        const bool sessionMatched = flowTag.GetSessionId() == m_expectedSessionId;
        const bool reservedMatched = flowTag.IsReserved() == m_requireReserved;
        if (sessionMatched && reservedMatched)
        {
            ++m_rxPackets;
            m_rxBytes += packetSize;
        }
        else
        {
            // tag 不匹配：记为 unexpected，不计入保障业务接收。
            ++m_unexpectedPackets;
            m_unexpectedBytes += packetSize;
        }
    }
}

uint64_t
RsvpTaggedUdpServer::GetRxPackets() const
{
    return m_rxPackets;
}

uint64_t
RsvpTaggedUdpServer::GetRxBytes() const
{
    return m_rxBytes;
}

uint64_t
RsvpTaggedUdpServer::GetUnexpectedPackets() const
{
    return m_unexpectedPackets;
}

uint64_t
RsvpTaggedUdpServer::GetUnexpectedBytes() const
{
    return m_unexpectedBytes;
}

uint64_t
RsvpTaggedUdpServer::GetTotalPackets() const
{
    return m_totalPackets;
}

uint64_t
RsvpTaggedUdpServer::GetTotalBytes() const
{
    return m_totalBytes;
}

} // namespace ns3
