/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "rsvp-qos-forwarder.h"

#include "rsvp-flow-tag.h"

#include "ns3/address.h"
#include "ns3/boolean.h"
#include "ns3/data-rate.h"
#include "ns3/inet-socket-address.h"
#include "ns3/inet6-socket-address.h"
#include "ns3/log.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/socket.h"
#include "ns3/uinteger.h"
#include "ns3/udp-socket-factory.h"
#include "ns3/node.h"
#include "ns3/ipv4.h"
#include "ns3/node-list.h"

#include <iostream>

namespace ns3
{

namespace
{

bool
IsAddressOnNode(Ptr<Node> node, Ipv4Address addr)
{
    if (!node || addr == Ipv4Address::GetAny())
    {
        return false;
    }
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return false;
    }
    for (uint32_t i = 0; i < ipv4->GetNInterfaces(); ++i)
    {
        for (uint32_t j = 0; j < ipv4->GetNAddresses(i); ++j)
        {
            if (ipv4->GetAddress(i, j).GetLocal() == addr)
            {
                return true;
            }
        }
    }
    return false;
}

uint32_t
Ipv4AddressToNodeId(Ipv4Address addr)
{
    for (uint32_t i = 0; i < NodeList::GetNNodes(); ++i)
    {
        Ptr<Node> node = NodeList::GetNode(i);
        if (IsAddressOnNode(node, addr))
        {
            return i;
        }
    }
    return std::numeric_limits<uint32_t>::max();
}

} // anonymous namespace

NS_LOG_COMPONENT_DEFINE("RsvpQosForwarder");

NS_OBJECT_ENSURE_REGISTERED(RsvpQosForwarder);

TypeId
RsvpQosForwarder::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpQosForwarder")
                            .SetParent<Application>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<RsvpQosForwarder>()
                            .AddAttribute("ListenPort",
                                          "UDP port used to receive packets from sender.",
                                          UintegerValue(10000),
                                          MakeUintegerAccessor(&RsvpQosForwarder::m_listenPort),
                                          MakeUintegerChecker<uint16_t>())
                            .AddAttribute("RemoteAddress",
                                          "Destination address to forward packets to.",
                                          AddressValue(),
                                          MakeAddressAccessor(&RsvpQosForwarder::m_remoteAddress),
                                          MakeAddressChecker())
                            .AddAttribute("BestEffortRemotePort",
                                          "Destination UDP port used for best-effort forwarding.",
                                          UintegerValue(11000),
                                          MakeUintegerAccessor(
                                              &RsvpQosForwarder::m_bestEffortRemotePort),
                                          MakeUintegerChecker<uint16_t>())
                            .AddAttribute("ProtectedRemotePort",
                                          "Destination UDP port used for protected forwarding.",
                                          UintegerValue(11001),
                                          MakeUintegerAccessor(
                                              &RsvpQosForwarder::m_protectedRemotePort),
                                          MakeUintegerChecker<uint16_t>())
                            .AddAttribute("EnableHopByHopForwarding",
                                          "Enable optional hop-by-hop forwarding for protected"
                                          " tagged packets using RouteProvider lookups.",
                                          BooleanValue(false),
                                          MakeBooleanAccessor(
                                              &RsvpQosForwarder::m_enableHopByHopForwarding),
                                          MakeBooleanChecker())
                            .AddAttribute("NextHopForwarderPort",
                                          "UDP port used when forwarding to next-hop router"
                                          " forwarder in hop-by-hop mode.",
                                          UintegerValue(10000),
                                          MakeUintegerAccessor(
                                              &RsvpQosForwarder::m_nextHopForwarderPort),
                                          MakeUintegerChecker<uint16_t>())
                            .AddAttribute("OutputRate",
                                          "Output forwarding rate used by the forwarder.",
                                          DataRateValue(DataRate("1Mbps")),
                                          MakeDataRateAccessor(&RsvpQosForwarder::m_outputRate),
                                          MakeDataRateChecker())
                            .AddAttribute("QueueLimitPackets",
                                          "Per-class queue limit in packets.",
                                          UintegerValue(20),
                                          MakeUintegerAccessor(&RsvpQosForwarder::m_queueLimitPackets),
                                          MakeUintegerChecker<uint32_t>(1))
                            .AddAttribute("ProtectedBucketSizeBytes",
                                          "Token bucket size for protected traffic in bytes.",
                                          UintegerValue(10000),
                                          MakeUintegerAccessor(
                                              &RsvpQosForwarder::m_protectedBucketSizeBytes),
                                          MakeUintegerChecker<uint32_t>(1));
    return tid;
}

RsvpQosForwarder::RsvpQosForwarder()
    : m_listenAddress(Ipv4Address::GetAny()),
      m_listenPort(10000),
      m_bestEffortRemotePort(11000),
      m_protectedRemotePort(11001),
      m_nextHopForwarderPort(10000),
      m_enableHopByHopForwarding(false),
      m_outputRate(DataRate("1Mbps")),
      m_queueLimitPackets(20),
      m_protectedBucketSizeBytes(10000),
      m_protectedTokensBytes(0.0),
      m_lastTokenUpdate(Seconds(0.0)),
      m_running(false),
      m_protectedReceivedPackets(0),
      m_protectedReceivedBytes(0),
      m_bestEffortReceivedPackets(0),
      m_bestEffortReceivedBytes(0),
      m_protectedForwardedPackets(0),
      m_protectedForwardedBytes(0),
      m_bestEffortForwardedPackets(0),
      m_bestEffortForwardedBytes(0),
      m_protectedDroppedPackets(0),
      m_bestEffortDroppedPackets(0),
      m_mrNoPathDrop(0)
{
}

RsvpQosForwarder::~RsvpQosForwarder()
{
    m_rxSocket = nullptr;
    m_txSocket = nullptr;
}

void
RsvpQosForwarder::DoDispose()
{
    if (m_sendEvent.IsRunning())
    {
        Simulator::Cancel(m_sendEvent);
    }

    if (m_rxSocket)
    {
        m_rxSocket->Close();
        m_rxSocket = nullptr;
    }

    if (m_txSocket)
    {
        m_txSocket->Close();
        m_txSocket = nullptr;
    }

    std::queue<Ptr<Packet>>().swap(m_protectedQueue);
    std::queue<Ptr<Packet>>().swap(m_bestEffortQueue);
    m_protectedSessions.clear();
    m_sessionReceivers.clear();
    m_mrPathNextHops.clear();
    m_routeProvider = nullptr;

    Application::DoDispose();
}

void
RsvpQosForwarder::StartApplication()
{
    m_running = true;

    NS_ABORT_MSG_IF(m_outputRate.GetBitRate() == 0, "OutputRate must be > 0");
    NS_ABORT_MSG_IF(m_bestEffortRemotePort == 0, "BestEffortRemotePort must be configured");
    NS_ABORT_MSG_IF(m_protectedRemotePort == 0, "ProtectedRemotePort must be configured");

    if (!m_rxSocket)
    {
        m_rxSocket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
    }
    if (!m_txSocket)
    {
        m_txSocket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId());
    }

    m_lastTokenUpdate = Simulator::Now();
    m_protectedTokensBytes = static_cast<double>(m_protectedBucketSizeBytes);

    if (InetSocketAddress::IsMatchingType(m_listenAddress))
    {
        const Ipv4Address address = InetSocketAddress::ConvertFrom(m_listenAddress).GetIpv4();
        NS_ABORT_MSG_IF(m_rxSocket->Bind(InetSocketAddress(address, m_listenPort)) < 0,
                        "RsvpQosForwarder bind failed");
    }
    else if (Inet6SocketAddress::IsMatchingType(m_listenAddress))
    {
        const Ipv6Address address = Inet6SocketAddress::ConvertFrom(m_listenAddress).GetIpv6();
        NS_ABORT_MSG_IF(m_rxSocket->Bind(Inet6SocketAddress(address, m_listenPort)) < 0,
                        "RsvpQosForwarder bind failed");
    }
    else
    {
        NS_ABORT_MSG_IF(m_rxSocket->Bind(InetSocketAddress(Ipv4Address::GetAny(), m_listenPort)) < 0,
                        "RsvpQosForwarder bind failed");
    }

    m_rxSocket->SetRecvCallback(MakeCallback(&RsvpQosForwarder::HandleRead, this));
}

void
RsvpQosForwarder::StopApplication()
{
    m_running = false;

    if (m_sendEvent.IsRunning())
    {
        Simulator::Cancel(m_sendEvent);
    }

    if (m_rxSocket)
    {
        m_rxSocket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket>>());
        m_rxSocket->Close();
        m_rxSocket = nullptr;
    }

    if (m_txSocket)
    {
        m_txSocket->Close();
        m_txSocket = nullptr;
    }

    std::queue<Ptr<Packet>>().swap(m_protectedQueue);
    std::queue<Ptr<Packet>>().swap(m_bestEffortQueue);
}

void
RsvpQosForwarder::HandleRead(Ptr<Socket> socket)
{
    Address from;
    Ptr<Packet> packet;

    while ((packet = socket->RecvFrom(from)))
    {
        if (packet->GetSize() == 0)
        {
            continue;
        }
        EnqueuePacket(packet);
    }
}

void
RsvpQosForwarder::EnqueuePacket(Ptr<Packet> packet)
{
    // 分类语义：
    // - protected: 仅当包带 reserved=true 且 session 已被控制面登记为 protected；
    // - 否则进入 best-effort 队列。
    const bool isProtected = IsPacketProtected(packet);
    auto& targetQueue = isProtected ? m_protectedQueue : m_bestEffortQueue;

    if (isProtected)
    {
        ++m_protectedReceivedPackets;
        m_protectedReceivedBytes += packet->GetSize();
    }
    else
    {
        ++m_bestEffortReceivedPackets;
        m_bestEffortReceivedBytes += packet->GetSize();
    }

    if (targetQueue.size() >= m_queueLimitPackets)
    {
        if (isProtected)
        {
            ++m_protectedDroppedPackets;
        }
        else
        {
            ++m_bestEffortDroppedPackets;
        }
        return;
    }

    targetQueue.push(packet);

    if (!m_sendEvent.IsRunning())
    {
        ScheduleNextTx(Seconds(0.0));
    }
}

void
RsvpQosForwarder::ScheduleNextTx(Time delay)
{
    if (!m_running || m_sendEvent.IsRunning())
    {
        return;
    }

    m_sendEvent = Simulator::Schedule(delay, &RsvpQosForwarder::TransmitNextPacket, this);
}

void
RsvpQosForwarder::TransmitNextPacket()
{
    if (!m_running || !m_txSocket)
    {
        return;
    }

    UpdateProtectedTokens();

    // 当前实现采用“protected 优先但受 token bucket 约束”的应用层调度原型：
    // - protected token 足够：发 protected；
    // - token 不足且 best-effort 非空：让 best-effort 抢占；
    // - token 不足且无 best-effort：等待 token 补充。
    Ptr<Packet> packet;
    bool isProtected = false;

    if (!m_protectedQueue.empty())
    {
        Ptr<Packet> protectedHead = m_protectedQueue.front();
        const double protectedHeadSizeBytes = static_cast<double>(protectedHead->GetSize());

        // 防止浮点误差导致 token 明明几乎等于包大小，却被误判为不足。
        const double tokenEpsilonBytes = 1e-6;

        if (m_protectedTokensBytes + tokenEpsilonBytes >= protectedHeadSizeBytes)
        {
            packet = protectedHead;
            m_protectedQueue.pop();
            isProtected = true;

            m_protectedTokensBytes -= protectedHeadSizeBytes;
            if (m_protectedTokensBytes < 0.0)
            {
                m_protectedTokensBytes = 0.0;
            }
        }
        else if (!m_bestEffortQueue.empty())
        {
            packet = m_bestEffortQueue.front();
            m_bestEffortQueue.pop();
        }
        else
        {
            const double tokenRateBytesPerSecond = GetProtectedTokenRateBytesPerSecond();
            if (tokenRateBytesPerSecond > 0.0)
            {
                const double missingBytes = protectedHeadSizeBytes - m_protectedTokensBytes;
                double waitSeconds = missingBytes / tokenRateBytesPerSecond;

                // 防止极小等待时间造成同一仿真时刻反复调度。
                if (waitSeconds < 1e-6)
                {
                    waitSeconds = 1e-6;
                }

                ScheduleNextTx(Seconds(waitSeconds));
            }
            return;
        }
    }
    else if (!m_bestEffortQueue.empty())
    {
        packet = m_bestEffortQueue.front();
        m_bestEffortQueue.pop();
    }
    else
    {
        return;
    }

    Address targetAddress = BuildRemoteAddress(isProtected ? m_protectedRemotePort : m_bestEffortRemotePort);
    bool shouldDrop = false;
    if (isProtected && m_enableHopByHopForwarding)
    {
        // hop-by-hop 仅用于 protected 流量；best-effort 仍按固定 remote target 发送。
        RsvpFlowTag flowTag;
        uint32_t sessionId = 0;
        if (packet->PeekPacketTag(flowTag) && flowTag.IsMrEnabled())
        {
            Ipv4Address nextHop = Ipv4Address::GetAny();
            if (!LookupMrPathNextHop(flowTag.GetMrGroupId(), flowTag.GetMrPathId(), nextHop) ||
                nextHop == Ipv4Address::GetAny())
            {
                ++m_mrNoPathDrop;
                shouldDrop = true;
            }
            else
            {
                const Ipv4Address receiver = GetSessionReceiver(flowTag.GetSessionId());
                const bool nextHopIsReceiver =
                    receiver != Ipv4Address::GetAny() && nextHop == receiver;
                if (nextHopIsReceiver)
                {
                    targetAddress = InetSocketAddress(nextHop, m_protectedRemotePort);
                }
                else
                {
                    targetAddress = InetSocketAddress(nextHop, m_nextHopForwarderPort);
                }
            }
        }
        else if (TryGetPacketSessionId(packet, sessionId))
        {
            const auto target = ResolveForwardTarget(sessionId, true);
            if (target.found)
            {
                targetAddress = target.address;
            }
        }
    }
    else
    {
        // hop-by-hop disabled or best-effort: use fixed remote target
    }
    if (!shouldDrop)
    {
        m_txSocket->SendTo(packet, 0, targetAddress);
    }

    if (shouldDrop)
    {
        const double txSeconds = (packet->GetSize() * 8.0) / static_cast<double>(m_outputRate.GetBitRate());
        ScheduleNextTx(Seconds(txSeconds));
        return;
    }

    if (isProtected)
    {
        ++m_protectedForwardedPackets;
        m_protectedForwardedBytes += packet->GetSize();
    }
    else
    {
        ++m_bestEffortForwardedPackets;
        m_bestEffortForwardedBytes += packet->GetSize();
    }

    const double txSeconds = (packet->GetSize() * 8.0) / static_cast<double>(m_outputRate.GetBitRate());
    ScheduleNextTx(Seconds(txSeconds));
}

bool
RsvpQosForwarder::IsPacketProtected(Ptr<Packet> packet) const
{
    RsvpFlowTag flowTag;
    if (!packet->PeekPacketTag(flowTag))
    {
        return false;
    }

    return flowTag.IsReserved() && IsProtectedSession(flowTag.GetSessionId());
}

bool
RsvpQosForwarder::TryGetPacketSessionId(Ptr<const Packet> packet, uint32_t& sessionId) const
{
    RsvpFlowTag flowTag;
    if (!packet || !packet->PeekPacketTag(flowTag))
    {
        return false;
    }
    if (!flowTag.IsReserved())
    {
        return false;
    }

    sessionId = flowTag.GetSessionId();
    return true;
}

Address
RsvpQosForwarder::BuildRemoteAddress(uint16_t remotePort) const
{
    if (InetSocketAddress::IsMatchingType(m_remoteAddress))
    {
        const Ipv4Address address = InetSocketAddress::ConvertFrom(m_remoteAddress).GetIpv4();
        return InetSocketAddress(address, remotePort);
    }

    if (Inet6SocketAddress::IsMatchingType(m_remoteAddress))
    {
        const Ipv6Address address = Inet6SocketAddress::ConvertFrom(m_remoteAddress).GetIpv6();
        return Inet6SocketAddress(address, remotePort);
    }

    NS_ABORT_MSG("RemoteAddress must be InetSocketAddress or Inet6SocketAddress");
    return Address();
}

void
RsvpQosForwarder::SetRouteProvider(Ptr<RsvpRouteProvider> provider)
{
    m_routeProvider = provider;
}

Ptr<RsvpRouteProvider>
RsvpQosForwarder::GetRouteProvider() const
{
    return m_routeProvider;
}

void
RsvpQosForwarder::RegisterSessionReceiver(uint32_t sessionId, Ipv4Address receiverAddress)
{
    if (receiverAddress == Ipv4Address::GetAny())
    {
        NS_LOG_WARN("RegisterSessionReceiver with invalid receiver address: session="
                    << sessionId << " receiver=" << receiverAddress);
    }
    m_sessionReceivers[sessionId] = receiverAddress;
    NS_LOG_INFO("RegisterSessionReceiver session=" << sessionId << " receiver=" << receiverAddress);
}

void
RsvpQosForwarder::UnregisterSessionReceiver(uint32_t sessionId)
{
    m_sessionReceivers.erase(sessionId);
    NS_LOG_INFO("UnregisterSessionReceiver session=" << sessionId);
}

bool
RsvpQosForwarder::HasSessionReceiver(uint32_t sessionId) const
{
    return m_sessionReceivers.find(sessionId) != m_sessionReceivers.end();
}

Ipv4Address
RsvpQosForwarder::GetSessionReceiver(uint32_t sessionId) const
{
    auto it = m_sessionReceivers.find(sessionId);
    if (it == m_sessionReceivers.end())
    {
        return Ipv4Address::GetAny();
    }
    return it->second;
}

bool
RsvpQosForwarder::IsReceiverNodeAddress(uint32_t sessionId, Ipv4Address nextHop) const
{
    const Ipv4Address receiver = GetSessionReceiver(sessionId);
    if (receiver == Ipv4Address::GetAny() || nextHop == Ipv4Address::GetAny())
    {
        return false;
    }

    const uint32_t receiverNodeId = Ipv4AddressToNodeId(receiver);
    if (receiverNodeId == std::numeric_limits<uint32_t>::max() ||
        receiverNodeId >= NodeList::GetNNodes())
    {
        NS_LOG_DEBUG("IsReceiverNodeAddress miss: receiver address "
                     << receiver << " is not bound to any existing node");
        return false;
    }

    Ptr<Node> receiverNode = NodeList::GetNode(receiverNodeId);
    if (!receiverNode)
    {
        return false;
    }
    return IsAddressOnNode(receiverNode, nextHop);
}

RsvpQosForwarder::ForwarderRouteDecision
RsvpQosForwarder::ResolveSessionRoute(uint32_t sessionId) const
{
    ForwarderRouteDecision decision;
    decision.sessionId = sessionId;
    decision.receiverAddress = GetSessionReceiver(sessionId);

    if (decision.receiverAddress == Ipv4Address::GetAny())
    {
        NS_LOG_DEBUG("ResolveSessionRoute miss: receiver not registered for session=" << sessionId);
        return decision;
    }

    if (!m_routeProvider)
    {
        NS_LOG_DEBUG("ResolveSessionRoute miss: route provider not set for session="
                     << sessionId << " receiver=" << decision.receiverAddress);
        return decision;
    }

    const auto route = m_routeProvider->Lookup(decision.receiverAddress);
    if (!route.found)
    {
        NS_LOG_DEBUG("ResolveSessionRoute miss: provider lookup failed for session="
                     << sessionId << " receiver=" << decision.receiverAddress);
        return decision;
    }

    static const Ipv4Address zero("0.0.0.0");
    if (route.nextHop == Ipv4Address::GetAny() || route.nextHop == zero)
    {
        NS_LOG_WARN("ResolveSessionRoute miss: invalid nextHop for session="
                    << sessionId << " receiver=" << decision.receiverAddress
                    << " nextHop=" << route.nextHop);
        return decision;
    }

    decision.found = true;
    decision.nextHop = route.nextHop;
    decision.localAddress = route.localAddress;
    decision.interfaceIndex = route.interfaceIndex;
    decision.metric = route.metric;

    NS_LOG_DEBUG("ResolveSessionRoute hit: session="
                 << sessionId << " receiver=" << decision.receiverAddress
                 << " nextHop=" << decision.nextHop
                 << " interfaceIndex=" << decision.interfaceIndex
                 << " metric=" << decision.metric);
    return decision;
}

void
RsvpQosForwarder::SetHopByHopForwardingEnabled(bool enabled)
{
    m_enableHopByHopForwarding = enabled;
    NS_LOG_INFO("SetHopByHopForwardingEnabled=" << enabled);
}

bool
RsvpQosForwarder::IsHopByHopForwardingEnabled() const
{
    return m_enableHopByHopForwarding;
}

void
RsvpQosForwarder::SetNextHopForwarderPort(uint16_t port)
{
    m_nextHopForwarderPort = port;
}

uint16_t
RsvpQosForwarder::GetNextHopForwarderPort() const
{
    return m_nextHopForwarderPort;
}

RsvpQosForwarder::ForwardTarget
RsvpQosForwarder::ResolveForwardTarget(uint32_t sessionId, bool isProtected) const
{
    ForwardTarget target;
    target.sessionId = sessionId;
    target.port = isProtected ? m_protectedRemotePort : m_bestEffortRemotePort;
    target.address = BuildRemoteAddress(target.port);

    if (!m_enableHopByHopForwarding)
    {
        // 关闭 hop-by-hop 时，退化为固定远端端口发送。
        return target;
    }

    if (!isProtected)
    {
        // 当前实现不把 best-effort 解释为完整 hop-by-hop 转发。
        return target;
    }

    target.usedHopByHop = true;
    const auto decision = ResolveSessionRoute(sessionId);
    target.receiverAddress = decision.receiverAddress;
    target.nextHop = decision.nextHop;
    if (!decision.found)
    {
        NS_LOG_DEBUG("ResolveForwardTarget fallback: route miss session="
                     << sessionId << " receiver=" << target.receiverAddress);
        return target;
    }

    const bool receiverIsLocalToNextHop = IsReceiverNodeAddress(sessionId, decision.nextHop);
    if (decision.nextHop == decision.receiverAddress || receiverIsLocalToNextHop)
    {
        target.found = true;
        target.nextHopIsReceiver = true;
        target.port = m_protectedRemotePort;
        target.address = InetSocketAddress(decision.receiverAddress, target.port);
        return target;
    }

    if (m_nextHopForwarderPort == 0)
    {
        NS_LOG_WARN("ResolveForwardTarget fallback: NextHopForwarderPort is 0 for session="
                    << sessionId << ", receiver=" << decision.receiverAddress
                    << ", nextHop=" << decision.nextHop);
        return target;
    }

    target.found = true;
    target.nextHopIsReceiver = false;
    target.port = m_nextHopForwarderPort;
    target.address = InetSocketAddress(decision.nextHop, target.port);
    NS_LOG_DEBUG("ResolveForwardTarget hop-by-hop next router: session="
                 << sessionId << " receiver=" << decision.receiverAddress
                 << " nextHop=" << decision.nextHop
                 << " port=" << target.port);
    return target;
}

void
RsvpQosForwarder::RegisterMrPath(uint32_t groupId, uint32_t pathId, Ipv4Address downstreamNextHop)
{
    const uint64_t key =
        (static_cast<uint64_t>(groupId) << 32) | static_cast<uint64_t>(pathId);
    m_mrPathNextHops[key] = downstreamNextHop;
}

void
RsvpQosForwarder::UnregisterMrPath(uint32_t groupId, uint32_t pathId)
{
    const uint64_t key =
        (static_cast<uint64_t>(groupId) << 32) | static_cast<uint64_t>(pathId);
    m_mrPathNextHops.erase(key);
}

bool
RsvpQosForwarder::LookupMrPathNextHop(uint32_t groupId, uint32_t pathId, Ipv4Address& nextHop) const
{
    nextHop = Ipv4Address::GetAny();
    const uint64_t key =
        (static_cast<uint64_t>(groupId) << 32) | static_cast<uint64_t>(pathId);
    auto it = m_mrPathNextHops.find(key);
    if (it == m_mrPathNextHops.end())
    {
        return false;
    }
    nextHop = it->second;
    return true;
}

uint32_t
RsvpQosForwarder::GetMrNoPathDropCount() const
{
    return m_mrNoPathDrop;
}

void
RsvpQosForwarder::AddProtectedSession(uint32_t sessionId)
{
    AddProtectedSession(sessionId, 0);
}

void
RsvpQosForwarder::AddProtectedSession(uint32_t sessionId, uint32_t reservedBandwidth)
{
    AddProtectedSession(sessionId,
                        reservedBandwidth,
                        INVALID_INTERFACE,
                        Ipv4Address::GetAny(),
                        false);
}

void
RsvpQosForwarder::AddProtectedSession(uint32_t sessionId,
                                      uint32_t reservedBandwidth,
                                      uint32_t outgoingInterface,
                                      Ipv4Address nextHop,
                                      bool usesInterfaceAdmission)
{
    if (m_running)
    {
        UpdateProtectedTokens();
    }
    ProtectedReservation reservation;
    reservation.sessionId = sessionId;
    reservation.reservedBandwidthKbps = reservedBandwidth;
    reservation.outgoingInterface = outgoingInterface;
    reservation.nextHop = nextHop;
    reservation.usesInterfaceAdmission = usesInterfaceAdmission;
    m_protectedSessions[sessionId] = reservation;
    NS_LOG_INFO("Add protected reservation session=" << sessionId
                                                     << " bandwidth=" << reservedBandwidth
                                                     << "Kbps outgoingInterface=" << outgoingInterface
                                                     << " nextHop=" << nextHop
                                                     << " usesInterfaceAdmission="
                                                     << usesInterfaceAdmission);
    if (m_running && !m_sendEvent.IsRunning() && (!m_protectedQueue.empty() || !m_bestEffortQueue.empty()))
    {
        ScheduleNextTx(Seconds(0.0));
    }
}

void
RsvpQosForwarder::RemoveProtectedSession(uint32_t sessionId)
{
    if (m_running)
    {
        UpdateProtectedTokens();
    }
    m_protectedSessions.erase(sessionId);
    UnregisterSessionReceiver(sessionId);
    NS_LOG_INFO("Remove protected reservation session=" << sessionId);
    if (m_running && !m_sendEvent.IsRunning() && (!m_protectedQueue.empty() || !m_bestEffortQueue.empty()))
    {
        ScheduleNextTx(Seconds(0.0));
    }
}

bool
RsvpQosForwarder::IsProtectedSession(uint32_t sessionId) const
{
    return m_protectedSessions.find(sessionId) != m_protectedSessions.end();
}

uint32_t
RsvpQosForwarder::GetReservedBandwidth(uint32_t sessionId) const
{
    auto it = m_protectedSessions.find(sessionId);
    if (it == m_protectedSessions.end())
    {
        return 0;
    }
    return it->second.reservedBandwidthKbps;
}

uint32_t
RsvpQosForwarder::GetTotalReservedBandwidth() const
{
    uint64_t total = 0;
    for (const auto& entry : m_protectedSessions)
    {
        total += entry.second.reservedBandwidthKbps;
    }
    return static_cast<uint32_t>(total);
}

uint32_t
RsvpQosForwarder::GetProtectedOutgoingInterface(uint32_t sessionId) const
{
    auto it = m_protectedSessions.find(sessionId);
    if (it == m_protectedSessions.end())
    {
        return INVALID_INTERFACE;
    }
    return it->second.outgoingInterface;
}

Ipv4Address
RsvpQosForwarder::GetProtectedNextHop(uint32_t sessionId) const
{
    auto it = m_protectedSessions.find(sessionId);
    if (it == m_protectedSessions.end())
    {
        return Ipv4Address::GetAny();
    }
    return it->second.nextHop;
}

bool
RsvpQosForwarder::ProtectedSessionUsesInterfaceAdmission(uint32_t sessionId) const
{
    auto it = m_protectedSessions.find(sessionId);
    if (it == m_protectedSessions.end())
    {
        return false;
    }
    return it->second.usesInterfaceAdmission;
}

bool
RsvpQosForwarder::GetProtectedReservation(uint32_t sessionId,
                                          ProtectedReservation& reservation) const
{
    auto it = m_protectedSessions.find(sessionId);
    if (it == m_protectedSessions.end())
    {
        return false;
    }
    reservation = it->second;
    return true;
}

double
RsvpQosForwarder::GetProtectedTokensBytes() const
{
    return m_protectedTokensBytes;
}

uint32_t
RsvpQosForwarder::GetProtectedBucketSizeBytes() const
{
    return m_protectedBucketSizeBytes;
}

void
RsvpQosForwarder::UpdateProtectedTokens()
{
    const Time now = Simulator::Now();
    const double elapsedSeconds = (now - m_lastTokenUpdate).GetSeconds();
    if (elapsedSeconds <= 0.0)
    {
        m_lastTokenUpdate = now;
        return;
    }

    const double tokenRateBytesPerSecond = GetProtectedTokenRateBytesPerSecond();
    if (tokenRateBytesPerSecond > 0.0)
    {
        m_protectedTokensBytes += elapsedSeconds * tokenRateBytesPerSecond;
    }

    if (m_protectedTokensBytes > static_cast<double>(m_protectedBucketSizeBytes))
    {
        m_protectedTokensBytes = static_cast<double>(m_protectedBucketSizeBytes);
    }
    if (m_protectedTokensBytes < 0.0)
    {
        m_protectedTokensBytes = 0.0;
    }

    m_lastTokenUpdate = now;
}

double
RsvpQosForwarder::GetProtectedTokenRateBytesPerSecond() const
{
    // 简化 token 速率：所有 protected 会话的预留带宽做总和。
    // 该模型用于机制验证，不代表真实接口调度器中的精细队列算法。
    const double reservedRateKbps = static_cast<double>(GetTotalReservedBandwidth());
    return reservedRateKbps * 1000.0 / 8.0;
}

uint64_t
RsvpQosForwarder::GetProtectedReceivedPackets() const
{
    return m_protectedReceivedPackets;
}

uint64_t
RsvpQosForwarder::GetProtectedReceivedBytes() const
{
    return m_protectedReceivedBytes;
}

uint64_t
RsvpQosForwarder::GetBestEffortReceivedPackets() const
{
    return m_bestEffortReceivedPackets;
}

uint64_t
RsvpQosForwarder::GetBestEffortReceivedBytes() const
{
    return m_bestEffortReceivedBytes;
}

uint64_t
RsvpQosForwarder::GetProtectedForwardedPackets() const
{
    return m_protectedForwardedPackets;
}

uint64_t
RsvpQosForwarder::GetProtectedForwardedBytes() const
{
    return m_protectedForwardedBytes;
}

uint64_t
RsvpQosForwarder::GetBestEffortForwardedPackets() const
{
    return m_bestEffortForwardedPackets;
}

uint64_t
RsvpQosForwarder::GetBestEffortForwardedBytes() const
{
    return m_bestEffortForwardedBytes;
}

uint32_t
RsvpQosForwarder::GetProtectedDroppedPackets() const
{
    return m_protectedDroppedPackets;
}

uint32_t
RsvpQosForwarder::GetBestEffortDroppedPackets() const
{
    return m_bestEffortDroppedPackets;
}

} // namespace ns3
