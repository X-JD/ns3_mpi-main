/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "rsvp-tagged-udp-client.h"

#include "rsvp-app.h"
#include "rsvp-flow-tag.h"

#include "ns3/address.h"
#include "ns3/boolean.h"
#include "ns3/data-rate.h"
#include "ns3/double.h"
#include "ns3/flow-id-tag.h"
#include "ns3/inet-socket-address.h"
#include "ns3/inet6-socket-address.h"
#include "ns3/ipv4.h"
#include "ns3/ipv4-routing-protocol.h"
#include "ns3/ipv4-address.h"
#include "ns3/channel.h"
#include "ns3/net-device.h"
#include "ns3/node.h"
#include "ns3/log.h"
#include "ns3/packet.h"
#include "ns3/seq-ts-header.h"
#include "ns3/random-variable-stream.h"
#include "ns3/simulator.h"
#include "ns3/socket.h"
#include "ns3/uinteger.h"
#include "ns3/udp-socket-factory.h"
#include "ns3/ipv4-route.h"
#include "ns3/udp-header.h"
#include "ns3/udp-l4-protocol.h"

#include <algorithm>
#include <iostream>
#include <map>
#include <string>
#include <vector>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpTaggedUdpClient");

NS_OBJECT_ENSURE_REGISTERED(RsvpTaggedUdpClient);

namespace
{

bool
IsMgtDiagFlow(uint32_t flowId)
{
    return flowId == 300u || flowId == 30001u || flowId == 30002u || flowId == 30003u;
}

bool
FindExactOutgoingDeviceForNextHop(Ptr<Node> node,
                                  const Ipv4Address& nextHop,
                                  Ptr<NetDevice>& outDevice,
                                  Ipv4Address& localAddress,
                                  uint32_t& outInterfaceIndex)
{
    outDevice = nullptr;
    localAddress = Ipv4Address::GetAny();
    outInterfaceIndex = 0;

    Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
    if (!ipv4 || nextHop == Ipv4Address::GetAny())
    {
        return false;
    }

    // Do not decide by subnet alone. In this simulator many point-to-point
    // ISL/GSL interfaces share a broad /16 mask, so a subnet match can bind
    // every MR path to the first 10.1.x.x interface. Instead, inspect the
    // channel peer and require the peer interface address to equal nextHop.
    for (uint32_t ifIndex = 1; ifIndex < ipv4->GetNInterfaces(); ++ifIndex)
    {
        Ptr<NetDevice> dev = ipv4->GetNetDevice(ifIndex);
        if (!dev)
        {
            continue;
        }

        Ptr<Channel> channel = dev->GetChannel();
        if (!channel)
        {
            continue;
        }

        bool peerMatches = false;
        for (uint32_t c = 0; c < channel->GetNDevices() && !peerMatches; ++c)
        {
            Ptr<NetDevice> peerDev = channel->GetDevice(c);
            if (!peerDev || peerDev == dev)
            {
                continue;
            }

            Ptr<Node> peerNode = peerDev->GetNode();
            Ptr<Ipv4> peerIpv4 = peerNode ? peerNode->GetObject<Ipv4>() : nullptr;
            if (!peerIpv4)
            {
                continue;
            }

            const int32_t peerIfSigned = peerIpv4->GetInterfaceForDevice(peerDev);
            if (peerIfSigned < 0)
            {
                continue;
            }
            const uint32_t peerIfIndex = static_cast<uint32_t>(peerIfSigned);
            for (uint32_t a = 0; a < peerIpv4->GetNAddresses(peerIfIndex); ++a)
            {
                if (peerIpv4->GetAddress(peerIfIndex, a).GetLocal() == nextHop)
                {
                    peerMatches = true;
                    break;
                }
            }
        }

        if (!peerMatches)
        {
            continue;
        }

        for (uint32_t a = 0; a < ipv4->GetNAddresses(ifIndex); ++a)
        {
            const Ipv4Address candidate = ipv4->GetAddress(ifIndex, a).GetLocal();
            if (candidate != Ipv4Address::GetAny() && candidate != Ipv4Address::GetLoopback())
            {
                outDevice = dev;
                localAddress = candidate;
                outInterfaceIndex = ifIndex;
                return true;
            }
        }
    }

    return false;
}

} // namespace

TypeId
RsvpTaggedUdpClient::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpTaggedUdpClient")
                            .SetParent<Application>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<RsvpTaggedUdpClient>()
                            .AddAttribute("RemoteAddress",
                                          "The destination address for outgoing packets.",
                                          AddressValue(),
                                          MakeAddressAccessor(&RsvpTaggedUdpClient::m_remoteAddress),
                                          MakeAddressChecker())
                            .AddAttribute("RemotePort",
                                          "The destination UDP port for outgoing packets.",
                                          UintegerValue(0),
                                          MakeUintegerAccessor(&RsvpTaggedUdpClient::m_remotePort),
                                          MakeUintegerChecker<uint16_t>())
                            .AddAttribute("PacketSize",
                                          "The size of packets generated by this application.",
                                          UintegerValue(200),
                                          MakeUintegerAccessor(&RsvpTaggedUdpClient::m_packetSize),
                                          MakeUintegerChecker<uint32_t>(1))
                            .AddAttribute("DataRate",
                                          "The data rate for packet generation.",
                                          DataRateValue(DataRate("200Kbps")),
                                          MakeDataRateAccessor(&RsvpTaggedUdpClient::m_dataRate),
                                          MakeDataRateChecker())
                            .AddAttribute("MaxPackets",
                                          "Maximum number of original packets to send; zero means unlimited.",
                                          UintegerValue(0),
                                          MakeUintegerAccessor(&RsvpTaggedUdpClient::m_maxPackets),
                                          MakeUintegerChecker<uint32_t>())
                            .AddAttribute("ExternalDrivenMode",
                                          "If true, the client does not generate packets periodically; external code must call SendExternalPayload().",
                                          BooleanValue(false),
                                          MakeBooleanAccessor(&RsvpTaggedUdpClient::m_externalDrivenMode),
                                          MakeBooleanChecker())
                            .AddAttribute("EnableSendJitter",
                                          "Enable optional per-packet send interval jitter to avoid deterministic phase locking.",
                                          BooleanValue(false),
                                          MakeBooleanAccessor(&RsvpTaggedUdpClient::m_enableSendJitter),
                                          MakeBooleanChecker())
                            .AddAttribute("SendJitterFraction",
                                          "Fractional jitter range for the send interval, e.g., 0.05 means +/-5%.",
                                          DoubleValue(0.0),
                                          MakeDoubleAccessor(&RsvpTaggedUdpClient::m_sendJitterFraction),
                                          MakeDoubleChecker<double>(0.0))
                            .AddAttribute("SessionId",
                                          "RSVP session identifier to encode in RsvpFlowTag.",
                                          UintegerValue(1),
                                          MakeUintegerAccessor(&RsvpTaggedUdpClient::m_sessionId),
                                          MakeUintegerChecker<uint32_t>())
                            .AddAttribute("FlowId",
                                          "Flow identifier encoded in FlowIdTag for switch flow-table matching.",
                                          UintegerValue(9999999),
                                          MakeUintegerAccessor(&RsvpTaggedUdpClient::m_flowId),
                                          MakeUintegerChecker<uint32_t>())
                            .AddAttribute("IsReserved",
                                          "Reservation flag to encode in RsvpFlowTag.",
                                          BooleanValue(false),
                                          MakeBooleanAccessor(&RsvpTaggedUdpClient::m_isReserved),
                                          MakeBooleanChecker())
                            .AddAttribute("EnableMrRsvp",
                                          "Enable MR-RSVP duplicate replication mode.",
                                          BooleanValue(false),
                                          MakeBooleanAccessor(&RsvpTaggedUdpClient::m_enableMrRsvp),
                                          MakeBooleanChecker())
                            .AddAttribute("MrGroupId",
                                          "MR-RSVP group identifier written to packet tags.",
                                          UintegerValue(1001),
                                          MakeUintegerAccessor(&RsvpTaggedUdpClient::m_mrGroupId),
                                          MakeUintegerChecker<uint32_t>())
                            .AddAttribute("MrReplicaCount",
                                          "Replica count override; 0 means use active MR paths.",
                                          UintegerValue(0),
                                          MakeUintegerAccessor(&RsvpTaggedUdpClient::m_mrReplicaCount),
                                          MakeUintegerChecker<uint32_t>());
    return tid;
}

RsvpTaggedUdpClient::RsvpTaggedUdpClient()
    : m_remotePort(0),
      m_packetSize(200),
      m_dataRate(DataRate("200Kbps")),
      m_maxPackets(0),
      m_externalDrivenMode(false),
      m_enableSendJitter(false),
      m_sendJitterFraction(0.0),
      m_sendJitterRv(nullptr),
      m_sessionId(1),
      m_flowId(9999999),
      m_isReserved(false),
      m_enableMrRsvp(false),
      m_mrGroupId(1001),
      m_mrReplicaCount(0),
      m_mrSequence(1),
      m_rsvpApp(nullptr),
      m_originalTxPackets(0),
      m_replicaTxPackets(0),
      m_running(false)
{
}

RsvpTaggedUdpClient::~RsvpTaggedUdpClient()
{
    m_socket = nullptr;
}

void
RsvpTaggedUdpClient::SetRemote(Address remoteAddress, uint16_t remotePort)
{
    m_remoteAddress = remoteAddress;
    m_remotePort = remotePort;
}

void
RsvpTaggedUdpClient::SetSessionId(uint32_t sessionId)
{
    m_sessionId = sessionId;
}

void
RsvpTaggedUdpClient::SetFlowId(uint32_t flowId)
{
    m_flowId = flowId;
}

void
RsvpTaggedUdpClient::SetIsReserved(bool isReserved)
{
    m_isReserved = isReserved;
}

void
RsvpTaggedUdpClient::SetRsvpApp(Ptr<RsvpApp> rsvpApp)
{
    m_rsvpApp = rsvpApp;
}

void
RsvpTaggedUdpClient::SetMrPathSourceOutInterface(uint32_t pathId, uint32_t interfaceIndex)
{
    m_mrPathSourceOutInterfaceByPathId[pathId] = interfaceIndex;
    m_pathSockets.erase(pathId);
    m_pathRoutes.erase(pathId);
}

void
RsvpTaggedUdpClient::ClearMrPathSourceOutInterfaces()
{
    m_mrPathSourceOutInterfaceByPathId.clear();
    m_pathSockets.clear();
    m_pathRoutes.clear();
}

void
RsvpTaggedUdpClient::SetSendJitter(bool enable, double fraction)
{
    m_enableSendJitter = enable;
    m_sendJitterFraction = std::max(0.0, fraction);
    if (!m_sendJitterRv)
    {
        m_sendJitterRv = CreateObject<UniformRandomVariable>();
    }
}

uint64_t
RsvpTaggedUdpClient::GetOriginalTxPackets() const
{
    return m_originalTxPackets;
}

uint64_t
RsvpTaggedUdpClient::GetReplicaTxPackets() const
{
    return m_replicaTxPackets;
}

void
RsvpTaggedUdpClient::StartApplication()
{
    m_running = true;

    if (!m_socket)
    {
        m_socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
    }

    NS_ABORT_MSG_IF(m_dataRate.GetBitRate() == 0, "DataRate must be > 0");
    NS_ABORT_MSG_IF(m_remotePort == 0, "RemotePort must be configured");

    m_socket->Connect(BuildRemote());
    if (m_externalDrivenMode)
    {
        std::cout << "[RsvpTaggedUdpClient] ExternalDrivenMode enabled, waiting for SendExternalPayload"
                  << std::endl;
        return;
    }
    SendPacket();
}

void
RsvpTaggedUdpClient::StopApplication()
{
    m_running = false;

    if (m_sendEvent.IsRunning())
    {
        Simulator::Cancel(m_sendEvent);
    }

    if (m_socket)
    {
        m_socket->Close();
    }

    // Close all per-path sockets
    for (auto& kv : m_pathSockets)
    {
        if (kv.second)
        {
            kv.second->Close();
        }
    }
    m_pathSockets.clear();
}

void
RsvpTaggedUdpClient::SendPacket()
{
    if (!m_running)
    {
        return;
    }
    if (m_maxPackets != 0 && m_originalTxPackets >= m_maxPackets)
    {
        m_running = false;
        return;
    }

    const uint64_t sequence = m_mrSequence;
    SeqTsHeader seqTs;
    seqTs.SetSeq(sequence);
    const uint32_t seqTsHeaderSize = seqTs.GetSerializedSize();
    const uint32_t payloadSize =
        (m_packetSize > seqTsHeaderSize) ? (m_packetSize - seqTsHeaderSize) : 0;
    Ptr<Packet> packet = Create<Packet>(payloadSize);
    packet->AddHeader(seqTs);

    SendPayloadPacket(packet, sequence, false);
    ScheduleNextTx();
}

void
RsvpTaggedUdpClient::SendExternalPayload(Ptr<Packet> payload)
{
    SendExternalPayload(payload, 0);
}

void
RsvpTaggedUdpClient::SendExternalPayload(Ptr<Packet> payload, uint64_t externalSeq)
{
    const uint64_t sequence = externalSeq == 0 ? m_mrSequence : externalSeq;
    SendPayloadPacket(payload, sequence, true);
}

bool
RsvpTaggedUdpClient::SendPayloadPacket(Ptr<Packet> payload, uint64_t sequence, bool warnOnLimit)
{
    if (!m_running)
    {
        NS_LOG_WARN("RsvpTaggedUdpClient external payload dropped: application is not running");
        return false;
    }
    if (!m_socket)
    {
        NS_LOG_WARN("RsvpTaggedUdpClient external payload dropped: socket is not initialized");
        return false;
    }
    if (!payload)
    {
        NS_LOG_WARN("RsvpTaggedUdpClient external payload dropped: payload is null");
        return false;
    }
    if (payload->GetSize() == 0)
    {
        NS_LOG_WARN("RsvpTaggedUdpClient external payload dropped: payload is empty");
        return false;
    }
    if (m_maxPackets != 0 && m_originalTxPackets >= m_maxPackets)
    {
        if (warnOnLimit)
        {
            NS_LOG_WARN("RsvpTaggedUdpClient external payload dropped: MaxPackets reached");
        }
        else
        {
            m_running = false;
        }
        return false;
    }

    // Defer the increment of m_originalTxPackets until after a send succeeds,
    // matching MyUdpClient behaviour (m_sent incremented only on success).
    // This prevents inflated tx counters when the local socket/queue drops the
    // packet before it reaches the wire — the "源节点发包数" in the final
    // statistics will then reflect packets genuinely accepted by the stack.

    std::vector<uint32_t> pathIds;
    if (!m_enableMrRsvp)
    {
        pathIds.push_back(1u);
    }
    else if (m_rsvpApp)
    {
        pathIds = m_rsvpApp->GetMrEstablishedPathIds(m_sessionId, m_mrGroupId);

    }

    uint32_t replicaCount = 1u;
    if (m_enableMrRsvp)
    {
        replicaCount = m_mrReplicaCount;
        // Auto replica mode: follow currently established MR path count.
        // Do not synthesize extra pathIds when no path is established yet,
        // otherwise data-plane bursts can self-congest before reservations are active.
        if (replicaCount == 0)
        {
            replicaCount = static_cast<uint32_t>(pathIds.empty() ? 1u : pathIds.size());
        }
        if (pathIds.empty())
        {
            pathIds.push_back(1u);
            replicaCount = 1u;
        }

        // When SIGNAL_PER_PATH has not yet established paths 2/3 via RESV
        // (known app-level limitation), fall back to the sender's cached
        // MR next-hop table so that all three replicas are still sent.
        if (m_rsvpApp && pathIds.size() < 3u)
        {
            for (uint32_t pid = 1u; pid <= 3u; ++pid)
            {
                if (std::find(pathIds.begin(), pathIds.end(), pid) != pathIds.end())
                {
                    continue;
                }
                Ipv4Address hop;
                if (m_rsvpApp->LookupMrDownstreamNextHop(m_mrGroupId, pid, hop) &&
                    hop != Ipv4Address::GetAny())
                {
                    pathIds.push_back(pid);
                }
            }
            std::sort(pathIds.begin(), pathIds.end());
            replicaCount = static_cast<uint32_t>(pathIds.size());
        }

        if (pathIds.size() < replicaCount)
        {
            uint32_t nextPathId = pathIds.empty() ? 1u : (pathIds.back() + 1u);
            while (pathIds.size() < replicaCount)
            {
                pathIds.push_back(nextPathId++);
            }
        }
        if (pathIds.size() > replicaCount)
        {
            pathIds.resize(replicaCount);
        }
    }

    bool anySendSucceeded = false;

    for (uint32_t pathId : pathIds)
    {
        Ptr<Packet> packet = payload->Copy();

        uint32_t dataPlaneFlowId = m_flowId;
        if (m_flowId != 9999999)
        {
            FlowIdTag flowIdTag;
            if (m_enableMrRsvp)
            {
                // Use a path-specific FlowIdTag so the satellite/ground
                // flow-table can steer each replica onto its explicit MR path.
                // The application-layer receiver still de-duplicates by
                // RsvpFlowTag.MrSequence, so originalTxPackets semantics stay
                // unchanged.
                dataPlaneFlowId = m_flowId * 100u + pathId;
            }
            flowIdTag.SetFlowId(dataPlaneFlowId);
            packet->AddPacketTag(flowIdTag);

            // Keep FlowIdTag and the custom Packet::FlowID field synchronized.
            // MyRoutingProtocol::RouteOutput() asks satelliteNetDevice::SearchRoute()
            // for the source-node route, and SearchRoute() uses packet->FlowID.
            // Without this assignment, the first hop still follows the base flow
            // even though downstream satelliteNetDevice::RunThroughFlowTable() sees
            // the path-specific FlowIdTag.
            packet->FlowID = dataPlaneFlowId;
        }

        RsvpFlowTag flowTag;
        uint32_t sessionId = m_sessionId;
        if (m_enableMrRsvp)
        {
            sessionId = m_sessionId * 100u + pathId;
        }
        flowTag.SetSessionId(sessionId);
        flowTag.SetReserved(m_isReserved);
        flowTag.SetMrEnabled(m_enableMrRsvp);
        flowTag.SetMrGroupId(m_mrGroupId);
        flowTag.SetMrPathId(pathId);
        flowTag.SetMrSequence(sequence);
        flowTag.SetMrReplicaCount(replicaCount);
        packet->AddPacketTag(flowTag);


        // Set DSCP for device-layer classification
        // Use childSessionId encoded in DSCP (6 bits, values 0-63)
        // For MR: encode pathId in lower 2 bits, baseSessionId in upper 4 bits
        uint8_t dscp = 0;
        if (m_isReserved && m_enableMrRsvp)
        {
            // DSCP encoding: [baseSessionId:4][pathId:2]
            // This allows QueueDisc to extract both baseSessionId and pathId
            dscp = ((m_sessionId & 0x0F) << 2) | (pathId & 0x03);
        }

        SocketIpTosTag tosTag;
        tosTag.SetTos(dscp << 2); // DSCP is upper 6 bits of ToS byte
        packet->AddPacketTag(tosTag);

        // Per-path routing: lookup next-hop and use dedicated socket
        Ipv4Address nextHop = Ipv4Address::GetAny();
        Ptr<Socket> socketToUse = m_socket;
        int sendResult = -1;
        uint32_t outInterface = 0;
        std::string sendMode = "default-socket";

        // Prefer per-path first-hop sockets whenever MR-RSVP state is available.
        // External-driven MR packets must also use this path; otherwise node 0 may
        // rely on default IP routing and fail to reach user-side addresses.
        if (m_enableMrRsvp && m_rsvpApp)
        {
            const bool lookupNextHopSucceeded =
                m_rsvpApp->LookupMrDownstreamNextHop(m_mrGroupId, pathId, nextHop) &&
                nextHop != Ipv4Address::GetAny();
            if (lookupNextHopSucceeded)
            {
                socketToUse = GetOrCreateSocketForPath(pathId, nextHop);
                if (socketToUse)
                {
                    // Set DSCP on socket before sending
                    socketToUse->SetIpTos(dscp << 2);

                    sendResult = socketToUse->Send(packet);
                    sendMode = "exact-first-hop-path-socket";

                    // Determine outgoing interface from node's IPv4
                    Ptr<Node> node = GetNode();
                    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
                    if (ipv4)
                    {
                        for (uint32_t i = 0; i < ipv4->GetNInterfaces(); ++i)
                        {
                            for (uint32_t j = 0; j < ipv4->GetNAddresses(i); ++j)
                            {
                                Ipv4InterfaceAddress addr = ipv4->GetAddress(i, j);
                                if (addr.GetLocal().CombineMask(addr.GetMask()) ==
                                    nextHop.CombineMask(addr.GetMask()))
                                {
                                    outInterface = i;
                                    break;
                                }
                            }
                        }
                    }
                }
                else
                {
                    socketToUse = m_socket;
                    sendResult = m_socket->Send(packet);
                    sendMode = "default-socket";
                }
            }
            else
            {
                socketToUse = m_socket;
                sendResult = m_socket->Send(packet);
                sendMode = "default-socket";
            }
        }
        else
        {
            // Fallback to default socket. This is used only when no MR-RSVP app/next-hop
            // state is available.
            if (m_externalDrivenMode && m_enableMrRsvp)
            {
                m_socket->SetIpTos(dscp << 2);
                sendMode = "external-flowtable-default-socket";
                sendResult = m_socket->Send(packet);
            }
            else
            {
                sendMode = "default-socket";
                sendResult = m_socket->Send(packet);
            }
        }

        static uint32_t mgtDiagClientTxCount = 0;
        if (mgtDiagClientTxCount < 20 &&
            (m_externalDrivenMode || IsMgtDiagFlow(m_flowId) || IsMgtDiagFlow(dataPlaneFlowId)))
        {
            ++mgtDiagClientTxCount;
            std::cout << "[MGT-DIAG][CLIENT-TX] time=" << Simulator::Now().GetSeconds()
                      << " node=" << (GetNode() ? GetNode()->GetId() : UINT32_MAX)
                      << " baseFlowId=" << m_flowId
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << dataPlaneFlowId
                      << " sessionId=" << sessionId
                      << " mrGroupId=" << m_mrGroupId
                      << " mrSeq=" << sequence
                      << " localIf=" << outInterface
                      << " nextHop=" << nextHop
                      << " bytes=" << packet->GetSize()
                      << " sendResult=" << sendResult
                      << " mode=" << sendMode
                      << std::endl;
        }

        if (sendResult > 0)
        {
            ++m_replicaTxPackets;
            anySendSucceeded = true;
        }
        else
        {
            NS_LOG_WARN("RsvpTaggedUdpClient send failed: sessionId="
                        << sessionId << " pathId=" << pathId << " mrGroupId=" << m_mrGroupId
                        << " nextHop=" << nextHop << " outIf=" << outInterface
                        << " sendResult=" << sendResult);

            if (m_flowId == 301)
            {
                std::cout << "[HP301发送失败诊断] time=" << Simulator::Now().GetSeconds()
                          << "s flowId=" << m_flowId
                          << " sessionId=" << sessionId
                          << " remote=" << InetSocketAddress::ConvertFrom(m_remoteAddress).GetIpv4()
                          << ":" << InetSocketAddress::ConvertFrom(m_remoteAddress).GetPort()
                          << " enableMrRsvp=" << (m_enableMrRsvp ? "true" : "false")
                          << " packetFlowId=" << dataPlaneFlowId
                          << " sendResult=" << sendResult
                          << std::endl;
            }
        }
    }
    if (anySendSucceeded)
    {
        ++m_originalTxPackets;
    }
    ++m_mrSequence;
    return true;
}

void
RsvpTaggedUdpClient::InitializeMrPathSockets()
{
    if (!m_enableMrRsvp || !m_rsvpApp)
    {
        return;
    }

    std::vector<uint32_t> pathIds = m_rsvpApp->GetMrEstablishedPathIds(m_sessionId, m_mrGroupId);
    for (uint32_t pathId = 1u; pathId <= 3u; ++pathId)
    {
        if (std::find(pathIds.begin(), pathIds.end(), pathId) != pathIds.end())
        {
            continue;
        }
        Ipv4Address hop;
        if (m_rsvpApp->LookupMrDownstreamNextHop(m_mrGroupId, pathId, hop) &&
            hop != Ipv4Address::GetAny())
        {
            pathIds.push_back(pathId);
        }
    }
    std::sort(pathIds.begin(), pathIds.end());
    pathIds.erase(std::unique(pathIds.begin(), pathIds.end()), pathIds.end());

    for (uint32_t pathId : pathIds)
    {
        Ipv4Address nextHop;
        if (m_rsvpApp->LookupMrDownstreamNextHop(m_mrGroupId, pathId, nextHop) &&
            nextHop != Ipv4Address::GetAny())
        {
            GetOrCreateSocketForPath(pathId, nextHop);
        }
    }
}

void
RsvpTaggedUdpClient::ScheduleNextTx()
{
    if (!m_running)
    {
        return;
    }
    if (m_maxPackets != 0 && m_originalTxPackets >= m_maxPackets)
    {
        m_running = false;
        return;
    }

    // IP header (20 B) + UDP header (8 B) + PPP header (2 B) = 30 B of wire overhead.
    // Include this in the interval so the configured DataRate refers to the *wire* rate.
    constexpr uint32_t kWireHeaderOverheadBytes = 30;
    double intervalSeconds = ((m_packetSize + kWireHeaderOverheadBytes) * 8.0) /
                              static_cast<double>(m_dataRate.GetBitRate());
    if (m_enableSendJitter && m_sendJitterFraction > 0.0)
    {
        if (!m_sendJitterRv)
        {
            m_sendJitterRv = CreateObject<UniformRandomVariable>();
        }
        const double jitter = m_sendJitterRv->GetValue(-m_sendJitterFraction, m_sendJitterFraction);
        intervalSeconds *= (1.0 + jitter);
        intervalSeconds = std::max(intervalSeconds, 1e-9);
    }

    const Time interval = Seconds(intervalSeconds);
    m_sendEvent = Simulator::Schedule(interval, &RsvpTaggedUdpClient::SendPacket, this);
}

Address
RsvpTaggedUdpClient::BuildRemote() const
{
    if (InetSocketAddress::IsMatchingType(m_remoteAddress))
    {
        const Ipv4Address remoteIpv4 = InetSocketAddress::ConvertFrom(m_remoteAddress).GetIpv4();
        return InetSocketAddress(remoteIpv4, m_remotePort);
    }

    if (Inet6SocketAddress::IsMatchingType(m_remoteAddress))
    {
        const Ipv6Address remoteIpv6 = Inet6SocketAddress::ConvertFrom(m_remoteAddress).GetIpv6();
        return Inet6SocketAddress(remoteIpv6, m_remotePort);
    }

    NS_ABORT_MSG("RemoteAddress must be an InetSocketAddress or Inet6SocketAddress");
    return Address();
}

} // namespace ns3
namespace ns3
{

Ptr<Socket>
RsvpTaggedUdpClient::GetOrCreateSocketForPath(uint32_t pathId, const Ipv4Address& nextHop)
{
    auto it = m_pathSockets.find(pathId);
    if (it != m_pathSockets.end() && it->second)
    {
        return it->second;
    }

    Ptr<NetDevice> outDevice;
    Ipv4Address localAddr;
    uint32_t outIfIndex = 0;
    bool haveExplicitSourceInterface = false;
    auto interfaceIt = m_mrPathSourceOutInterfaceByPathId.find(pathId);
    if (m_enableMrRsvp && interfaceIt != m_mrPathSourceOutInterfaceByPathId.end())
    {
        const uint32_t sourceOutInterface = interfaceIt->second;
        Ptr<Node> node = GetNode();
        Ptr<Ipv4> ipv4 = node ? node->GetObject<Ipv4>() : nullptr;
        if (ipv4 && sourceOutInterface < ipv4->GetNInterfaces())
        {
            outDevice = ipv4->GetNetDevice(sourceOutInterface);
            if (outDevice)
            {
                outIfIndex = sourceOutInterface;
                if (ipv4->GetNAddresses(sourceOutInterface) > 0)
                {
                    localAddr = ipv4->GetAddress(sourceOutInterface, 0).GetLocal();
                }
                haveExplicitSourceInterface = true;
                std::cout << "[MR-SOCKET-FIX]"
                          << " pathId=" << pathId
                          << " dataPlaneFlowId=" << (m_flowId * 100u + pathId)
                          << " sourceOutInterface=" << sourceOutInterface
                          << " boundDeviceNodeId="
                          << (outDevice->GetNode() ? std::to_string(outDevice->GetNode()->GetId())
                                                   : std::string("none"))
                          << " boundNetDeviceIfIndex=" << outDevice->GetIfIndex()
                          << " nextHop=" << nextHop
                          << std::endl;
            }
        }

        if (!haveExplicitSourceInterface)
        {
            std::cout << "[MR-SOCKET-FIX-WARN]"
                      << " pathId=" << pathId
                      << " dataPlaneFlowId=" << (m_flowId * 100u + pathId)
                      << " sourceOutInterface=" << sourceOutInterface
                      << " nextHop=" << nextHop
                      << " reason=invalid-or-empty-ipv4-interface; fallback=nextHop-device-lookup"
                      << std::endl;
        }
    }

    if (!haveExplicitSourceInterface &&
        !FindExactOutgoingDeviceForNextHop(GetNode(), nextHop, outDevice, localAddr, outIfIndex))
    {
        NS_LOG_WARN("Could not find exact outgoing device for pathId="
                    << pathId << " nextHop=" << nextHop
                    << "; fallback default routing will be used for this replica");
        return nullptr;
    }

    Ptr<Socket> socket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
    if (!socket)
    {
        NS_LOG_ERROR("Failed to create socket for pathId=" << pathId);
        return nullptr;
    }

    // Force this MR replica onto the first-hop device of its explicit path.
    // Binding only to localAddr is insufficient in this topology because many
    // point-to-point links share a /16 mask; BindToNetDevice passes an OIF to
    // IPv4 routing and prevents all replicas from following the default OSPF
    // first hop.
    socket->BindToNetDevice(outDevice);

    if (socket->Bind(InetSocketAddress(localAddr, 0)) < 0)
    {
        NS_LOG_ERROR("Failed to bind path socket: pathId="
                     << pathId << " localAddr=" << localAddr
                     << " ifIndex=" << outIfIndex);
        socket->Close();
        return nullptr;
    }

    if (socket->Connect(BuildRemote()) < 0)
    {
        NS_LOG_ERROR("Failed to connect path socket: pathId="
                     << pathId << " localAddr=" << localAddr
                     << " nextHop=" << nextHop
                     << " ifIndex=" << outIfIndex);
        socket->Close();
        return nullptr;
    }

    m_pathSockets[pathId] = socket;

    NS_LOG_INFO("Created exact first-hop socket for pathId="
                << pathId << " localAddr=" << localAddr
                << " nextHop=" << nextHop
                << " ifIndex=" << outIfIndex);

    return socket;
}

bool
RsvpTaggedUdpClient::BuildRouteForPath(uint32_t pathId, Ptr<Ipv4Route>& route)
{
    // Check cache first
    auto it = m_pathRoutes.find(pathId);
    if (it != m_pathRoutes.end() && it->second)
    {
        route = it->second;
        return true;
    }

    Ipv4Address nextHop = Ipv4Address::GetAny();
    if (!m_rsvpApp ||
        !m_rsvpApp->LookupMrDownstreamNextHop(m_mrGroupId, pathId, nextHop) ||
        nextHop == Ipv4Address::GetAny())
    {
        return false;
    }

    Ptr<NetDevice> outDevice;
    Ipv4Address localAddr;
    uint32_t outIfIndex = 0;
    if (!FindExactOutgoingDeviceForNextHop(GetNode(), nextHop, outDevice,
                                            localAddr, outIfIndex))
    {
        NS_LOG_WARN("BuildRouteForPath: cannot resolve device for pathId="
                    << pathId << " nextHop=" << nextHop);
        return false;
    }

    route = Create<Ipv4Route>();
    route->SetDestination(
        InetSocketAddress::ConvertFrom(m_remoteAddress).GetIpv4());
    route->SetGateway(nextHop);
    route->SetSource(localAddr);
    route->SetOutputDevice(outDevice);

    m_pathRoutes[pathId] = route;

    NS_LOG_INFO("Built explicit Ipv4Route for pathId=" << pathId
                << " dst=" << route->GetDestination()
                << " gw=" << nextHop
                << " ifIndex=" << outIfIndex);
    return true;
}

} // namespace ns3
