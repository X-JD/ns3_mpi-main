/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * Copyright (c) 2025 Ns-3 RSVP Project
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
 */

#include "rsvp-session-queue-disc.h"
#include "rsvp-flow-tag.h"
#include "rsvp-verify-log.h"
#include "ns3/socket.h"

#include "ns3/drop-tail-queue.h"
#include "ns3/ipv4-address.h"
#include "ns3/log.h"
#include "ns3/net-device.h"
#include "ns3/net-device-queue-interface.h"
#include "ns3/node.h"
#include "ns3/object-factory.h"
#include "ns3/packet.h"
#include "ns3/queue-disc.h"
#include "ns3/simulator.h"

#include <algorithm>
#include <cmath>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpSessionQueueDisc");

NS_OBJECT_ENSURE_REGISTERED(RsvpSessionQueueDisc);

TypeId
RsvpSessionQueueDisc::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::RsvpSessionQueueDisc")
            .SetParent<QueueDisc>()
            .SetGroupName("TrafficControl")
            .AddConstructor<RsvpSessionQueueDisc>()
            .AddAttribute("InterfaceIndex",
                          "The interface index this queue disc is associated with",
                          UintegerValue(0),
                          MakeUintegerAccessor(&RsvpSessionQueueDisc::m_interfaceIndex),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("BurstTime",
                          "Token bucket burst time determining bucket depth",
                          TimeValue(MilliSeconds(10)),
                          MakeTimeAccessor(&RsvpSessionQueueDisc::m_burstTime),
                          MakeTimeChecker())
            .AddAttribute("DefaultBucketBytes",
                          "Default token bucket size in bytes when no reservation rate is set",
                          UintegerValue(10000),
                          MakeUintegerAccessor(&RsvpSessionQueueDisc::m_defaultBucketBytes),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("PerSessionMaxSize",
                          "Maximum size of each per-session internal queue",
                          QueueSizeValue(QueueSize("100p")),
                          MakeQueueSizeAccessor(&RsvpSessionQueueDisc::m_perSessionMaxSize),
                          MakeQueueSizeChecker())
            .AddAttribute("BestEffortMaxSize",
                          "Maximum size of the best-effort internal queue",
                          QueueSizeValue(QueueSize("200p")),
                          MakeQueueSizeAccessor(&RsvpSessionQueueDisc::m_bestEffortMaxSize),
                          MakeQueueSizeChecker())
            .AddAttribute("EnableBorrowing",
                          "Allow best-effort to use unused protected bandwidth",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RsvpSessionQueueDisc::m_enableBorrowing),
                          MakeBooleanChecker())
            .AddTraceSource("SessionQueueCreated",
                            "A per-session queue was created",
                            MakeTraceSourceAccessor(&RsvpSessionQueueDisc::m_sessionQueueCreatedTrace),
                            "ns3::RsvpSessionQueueDisc::SessionQueueEventCallback")
            .AddTraceSource("SessionQueueRemoved",
                            "A per-session queue was removed",
                            MakeTraceSourceAccessor(&RsvpSessionQueueDisc::m_sessionQueueRemovedTrace),
                            "ns3::RsvpSessionQueueDisc::SessionQueueEventCallback")
            .AddTraceSource("SessionPacketEnqueued",
                            "A packet was enqueued in a session queue",
                            MakeTraceSourceAccessor(&RsvpSessionQueueDisc::m_sessionItemEnqueueTrace),
                            "ns3::RsvpSessionQueueDisc::SessionItemTraceCallback")
            .AddTraceSource("SessionPacketDequeued",
                            "A packet was dequeued from a session queue",
                            MakeTraceSourceAccessor(&RsvpSessionQueueDisc::m_sessionItemDequeueTrace),
                            "ns3::RsvpSessionQueueDisc::SessionItemTraceCallback")
            .AddTraceSource("BestEffortPacketEnqueued",
                            "A packet was enqueued in the best-effort queue",
                            MakeTraceSourceAccessor(&RsvpSessionQueueDisc::m_bestEffortItemEnqueueTrace),
                            "ns3::RsvpSessionQueueDisc::ItemTraceCallback")
            .AddTraceSource("BestEffortPacketDequeued",
                            "A packet was dequeued from the best-effort queue",
                            MakeTraceSourceAccessor(&RsvpSessionQueueDisc::m_bestEffortItemDequeueTrace),
                            "ns3::RsvpSessionQueueDisc::ItemTraceCallback");
    return tid;
}

RsvpSessionQueueDisc::RsvpSessionQueueDisc()
    : QueueDisc(QueueDiscSizePolicy::MULTIPLE_QUEUES),
      m_interfaceIndex(0),
      m_burstTime(MilliSeconds(10)),
      m_defaultBucketBytes(10000),
      m_perSessionMaxSize(QueueSize("100p")),
      m_bestEffortMaxSize(QueueSize("200p")),
      m_enableBorrowing(true),
      m_qosState(nullptr),
      m_controlQueue(nullptr),
      m_bestEffortQueue(nullptr),
      m_rrCursor(0),
      m_beEnqueuedPackets(0),
      m_beEnqueuedBytes(0),
      m_beDequeuedPackets(0),
      m_beDequeuedBytes(0)
{
    NS_LOG_FUNCTION(this);
}

RsvpSessionQueueDisc::~RsvpSessionQueueDisc()
{
    NS_LOG_FUNCTION(this);
}

uint32_t
RsvpSessionQueueDisc::GetNodeId() const
{
    // Try to get node ID from the QosState's registered interfaces
    // If not available, return interface index as a proxy
    // This is a best-effort approach since QueueDisc doesn't directly expose the node
    return m_interfaceIndex;
}

void
RsvpSessionQueueDisc::SetQosState(Ptr<RsvpQosState> state)
{
    NS_LOG_FUNCTION(this << state);
    m_qosState = state;
}

Ptr<RsvpQosState>
RsvpSessionQueueDisc::GetQosState() const
{
    return m_qosState;
}

void
RsvpSessionQueueDisc::SetInterfaceIndex(uint32_t interfaceIndex)
{
    NS_LOG_FUNCTION(this << interfaceIndex);
    m_interfaceIndex = interfaceIndex;
}

uint32_t
RsvpSessionQueueDisc::GetInterfaceIndex() const
{
    return m_interfaceIndex;
}

RsvpSessionQueueDisc::PacketClassification
RsvpSessionQueueDisc::ClassifyPacket(Ptr<const Packet> packet) const
{
    PacketClassification cls;

    if (!packet)
    {
        return cls;
    }

    RsvpFlowTag flowTag;
    if (!packet->PeekPacketTag(flowTag))
    {
        return cls;
    }

    cls.hasTag = true;
    cls.sessionId = flowTag.GetSessionId();
    cls.reservedFlag = flowTag.IsReserved();

    if (m_qosState && cls.reservedFlag)
    {
        cls.hasActiveReservation = m_qosState->IsReserved(m_interfaceIndex, cls.sessionId);
    }

    cls.isSessionTraffic = cls.hasActiveReservation;
    return cls;
}


RsvpSessionQueueDisc::SessionQueueState*
RsvpSessionQueueDisc::GetOrCreateSessionQueue(uint32_t sessionId)
{
    auto it = m_sessions.find(sessionId);
    if (it != m_sessions.end())
    {
        SyncSessionFromQosState(it->second);
        return &it->second;
    }

    // Create a new per-session queue
    SessionQueueState state;
    state.sessionId = sessionId;
    state.queue = CreateObject<DropTailQueue<QueueDiscItem>>();
    state.queue->SetMaxSize(m_perSessionMaxSize);
    AddInternalQueue(state.queue);
    state.tokensBytes = static_cast<double>(m_defaultBucketBytes);
    state.bucketBytes = static_cast<double>(m_defaultBucketBytes);
    state.lastTokenUpdate = Simulator::Now();
    state.rrQuantumBytes = 1500;
    state.deficitBytes = 0;
    state.active = true;

    SyncSessionFromQosState(state);

    m_sessions[sessionId] = state;

    m_rrOrder.push_back(sessionId);

    NS_LOG_INFO("Created session queue: session=" << sessionId
                                                    << " interface=" << m_interfaceIndex);

    // VERIFICATION LOG: Session queue created
    std::cout << "[VERIFY-QDISC-SESSION-INSTALL] time=" << Simulator::Now().GetSeconds()
              << " node=" << GetNodeId()
              << " device=" << m_interfaceIndex
              << " interface=" << m_interfaceIndex
              << " childSessionId=" << sessionId
              << " baseSessionId=" << (sessionId / 100)
              << " bandwidth=" << state.reservedRate.GetBitRate()
              << " source=RESERVATION_ACTIVE" << std::endl;

    m_sessionQueueCreatedTrace(sessionId);

    return &m_sessions[sessionId];
}

void
RsvpSessionQueueDisc::SyncSessionFromQosState(SessionQueueState& session)
{
    if (!m_qosState)
    {
        return;
    }

    RsvpQosState::SessionReservation reservation;
    if (m_qosState->GetReservation(m_interfaceIndex, session.sessionId, reservation))
    {
        session.reservedRate = reservation.reservedRate;
        session.active = reservation.active;

        const double burstBytes = std::max(
            static_cast<double>(reservation.reservedRate.GetBitRate()) * m_burstTime.GetSeconds() / 8.0,
            static_cast<double>(m_defaultBucketBytes));

        session.bucketBytes = burstBytes;

        session.rrQuantumBytes = GetSessionQuantumBytes(reservation.reservedRate);

        if (session.tokensBytes > session.bucketBytes)
        {
            session.tokensBytes = session.bucketBytes;
        }
    }
    else
    {
        session.active = false;
    }
}

void
RsvpSessionQueueDisc::PruneInactiveSessions()
{
    for (auto it = m_sessions.begin(); it != m_sessions.end();)
    {
        if (!it->second.active && it->second.queue->GetNPackets() == 0)
        {
            NS_LOG_INFO("Pruning inactive empty session queue: session=" << it->first);

            // VERIFICATION LOG: Session queue removed
            std::cout << "[VERIFY-QDISC-SESSION-REMOVE] time=" << Simulator::Now().GetSeconds()
                      << " node=" << GetNodeId()
                      << " childSessionId=" << it->first
                      << " reason=INACTIVE_AND_EMPTY" << std::endl;

            m_rrOrder.erase(
                std::remove(m_rrOrder.begin(), m_rrOrder.end(), it->first),
                m_rrOrder.end());

            m_sessionQueueRemovedTrace(it->first);
            it = m_sessions.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void
RsvpSessionQueueDisc::UpdateTokens(SessionQueueState& session)
{
    const Time now = Simulator::Now();
    const double elapsedSeconds = (now - session.lastTokenUpdate).GetSeconds();

    if (elapsedSeconds <= 0.0)
    {
        return;
    }

    const double tokenRateBps = static_cast<double>(session.reservedRate.GetBitRate());
    const double tokenRateBytesPerSec = tokenRateBps / 8.0;

    if (tokenRateBytesPerSec > 0.0)
    {
        session.tokensBytes += elapsedSeconds * tokenRateBytesPerSec;
    }

    if (session.tokensBytes > session.bucketBytes)
    {
        session.tokensBytes = session.bucketBytes;
    }

    session.lastTokenUpdate = now;
}

bool
RsvpSessionQueueDisc::HasTokensFor(SessionQueueState& session,
                                    Ptr<const QueueDiscItem> item) const
{
    if (!item)
    {
        return false;
    }

    const double packetSizeBytes = static_cast<double>(item->GetSize());
    const double epsilon = 1e-6;

    return session.tokensBytes + epsilon >= packetSizeBytes;
}

void
RsvpSessionQueueDisc::ConsumeTokens(SessionQueueState& session, Ptr<const QueueDiscItem> item)
{
    if (!item)
    {
        return;
    }

    const double packetSizeBytes = static_cast<double>(item->GetSize());
    session.tokensBytes -= packetSizeBytes;

    if (session.tokensBytes < 0.0)
    {
        session.tokensBytes = 0.0;
    }
}

uint32_t
RsvpSessionQueueDisc::GetSessionQuantumBytes(const DataRate& rate) const
{
    const uint64_t bps = rate.GetBitRate();
    if (bps == 0)
    {
        return 1500;
    }

    // At least one MTU, scaled proportionally for high-rate sessions
    const double bytesPerMs = static_cast<double>(bps) / 8000.0;
    const uint32_t quantum = static_cast<uint32_t>(bytesPerMs * m_burstTime.GetMilliSeconds());

    return std::max<uint32_t>(quantum, 1500);
}

bool
RsvpSessionQueueDisc::DoEnqueue(Ptr<QueueDiscItem> item)
{
    NS_LOG_FUNCTION(this << item);

    static uint64_t enqueueCallCount = 0;
    enqueueCallCount++;

    if (!item)
    {
        return false;
    }

    Ptr<Packet> packet = item->GetPacket();

    // VERIFICATION LOG: Entry point - check for DSCP and RsvpFlowTag
    SocketIpTosTag tosTag;
    uint8_t dscp = 0;
    uint32_t dscpChildSessionId = 0;
    uint32_t dscpPathId = 0;
    bool hasDscp = false;

    if (packet->PeekPacketTag(tosTag))
    {
        uint8_t tos = tosTag.GetTos();
        dscp = tos >> 2;
        if (dscp > 0)
        {
            hasDscp = true;
            uint32_t baseSessionId = (dscp >> 2) & 0x0F;
            dscpPathId = dscp & 0x03;
            dscpChildSessionId = baseSessionId * 100 + dscpPathId;
        }
    }

    RsvpFlowTag flowTag;
    bool hasFlowTag = packet->PeekPacketTag(flowTag);

    if (RsvpVerifyLog::IsQdiscEnabled())
    {
        std::cout << "[VERIFY-QDISC-ENQUEUE-ENTRY] count=" << enqueueCallCount
                  << " time=" << Simulator::Now().GetSeconds()
                  << " nodeId=" << GetNodeId()
                  << " interface=" << m_interfaceIndex
                  << " packetSize=" << packet->GetSize()
                  << " hasDscp=" << (hasDscp ? "true" : "false")
                  << " dscp=" << (uint32_t)dscp
                  << " hasRsvpFlowTag=" << (hasFlowTag ? "true" : "false");

        if (hasDscp)
        {
            std::cout << " dscpChildSessionId=" << dscpChildSessionId
                      << " dscpPathId=" << dscpPathId;
        }

        if (hasFlowTag)
        {
            std::cout << " flowTagSessionId=" << flowTag.GetSessionId()
                      << " flowTagPathId=" << flowTag.GetMrPathId()
                      << " flowTagMrGroupId=" << flowTag.GetMrGroupId()
                      << " flowTagIsReserved=" << (flowTag.IsReserved() ? "true" : "false");
        }
        std::cout << std::endl;
    }

    const PacketClassification cls = ClassifyPacket(packet);

    // VERIFICATION LOG: Packet classification result
    std::string classStr = "CONTROL";
    std::string reason = "no_tag_or_dscp";

    if (cls.isSessionTraffic)
    {
        classStr = "PROTECTED";
        reason = "has_active_reservation";
    }
    else if (cls.hasTag)
    {
        classStr = "BEST_EFFORT";
        reason = "has_tag_but_no_reservation";
    }

    if (RsvpVerifyLog::IsQdiscEnabled())
    {
        std::cout << "[VERIFY-QDISC-CLASSIFY] time=" << Simulator::Now().GetSeconds()
                  << " nodeId=" << GetNodeId()
                  << " interface=" << m_interfaceIndex
                  << " childSessionId=" << cls.sessionId
                  << " pathId=" << (hasFlowTag ? flowTag.GetMrPathId() : 0)
                  << " hasRsvpFlowTag=" << (hasFlowTag ? "true" : "false")
                  << " flowTagIsReserved=" << (cls.reservedFlag ? "true" : "false")
                  << " qosStateReserved=" << (cls.hasActiveReservation ? "true" : "false")
                  << " class=" << classStr
                  << " reason=" << reason << std::endl;
    }

    // Packets without RsvpFlowTag are treated as control-plane / normal
    // network-control traffic, e.g. OSPF and RSVP control messages.
    // Keep them separate from ordinary tagged best-effort data so disabling
    // best-effort borrowing does not block routing/control convergence.
    if (!cls.hasTag)
    {
        if (!m_controlQueue)
        {
            m_controlQueue = CreateObject<DropTailQueue<QueueDiscItem>>();
            m_controlQueue->SetMaxSize(m_bestEffortMaxSize);
            AddInternalQueue(m_controlQueue);
        }

        bool ok = m_controlQueue->Enqueue(item);
        if (!ok)
        {
            NS_LOG_DEBUG("Control queue full: interface=" << m_interfaceIndex);
        }
        return ok;
    }

    if (cls.isSessionTraffic)
    {
        // RSVP reserved traffic: enqueue into per-session queue
        SessionQueueState* session = GetOrCreateSessionQueue(cls.sessionId);

        bool ok = session->queue->Enqueue(item);
        if (ok)
        {
            session->enqueuedPackets++;
            session->enqueuedBytes += item->GetSize();

            NS_LOG_DEBUG("Enqueued to session queue: session=" << cls.sessionId
                                                                << " packets=" << session->queue->GetNPackets());

            // VERIFICATION LOG: Protected enqueue
            std::cout << "[VERIFY-QDISC-PROTECTED-ENQUEUE] time=" << Simulator::Now().GetSeconds()
                      << " node=" << GetNodeId()
                      << " childSessionId=" << cls.sessionId
                      << " queueSize=" << session->queue->GetNPackets()
                      << " packetSize=" << item->GetSize() << std::endl;

            m_sessionItemEnqueueTrace(cls.sessionId, item);

        }
        else
        {
            // Internal queue rejected the packet (full)
            session->droppedPackets++;
            session->droppedBytes += item->GetSize();

            NS_LOG_DEBUG("Session queue full: session=" << cls.sessionId
                                                         << " interface=" << m_interfaceIndex);

        }

        return ok;
    }

    // Best-effort traffic (no tag, unreserved, or inactive reservation)
    if (!m_bestEffortQueue)
    {
        m_bestEffortQueue = CreateObject<DropTailQueue<QueueDiscItem>>();
        m_bestEffortQueue->SetMaxSize(m_bestEffortMaxSize);
        AddInternalQueue(m_bestEffortQueue);
    }

    bool ok = m_bestEffortQueue->Enqueue(item);
    if (ok)
    {
        m_beEnqueuedPackets++;
        m_beEnqueuedBytes += item->GetSize();

        NS_LOG_DEBUG("Enqueued to best-effort queue: packets=" << m_bestEffortQueue->GetNPackets());

        // VERIFICATION LOG: Best-effort enqueue
        std::cout << "[VERIFY-QDISC-BE-ENQUEUE] time=" << Simulator::Now().GetSeconds()
                  << " node=" << GetNodeId()
                  << " queueSize=" << m_bestEffortQueue->GetNPackets()
                  << " packetSize=" << item->GetSize();
        if (cls.hasTag)
        {
            std::cout << " sessionId=" << cls.sessionId;
        }
        std::cout << std::endl;

        m_bestEffortItemEnqueueTrace(item);
    }
    else
    {
        // Internal queue rejected the packet (full)
        NS_LOG_DEBUG("Best-effort queue full: interface=" << m_interfaceIndex);

    }

    return ok;
}

Ptr<QueueDiscItem>
RsvpSessionQueueDisc::DequeueFromControl()
{
    if (!m_controlQueue || m_controlQueue->GetNPackets() == 0)
    {
        return nullptr;
    }

    return m_controlQueue->Dequeue();
}

Ptr<QueueDiscItem>
RsvpSessionQueueDisc::DequeueFromSessions()
{
    if (m_sessions.empty() || m_rrOrder.empty())
    {
        return nullptr;
    }

    // Use Deficit Round Robin across active sessions with tokens
    uint32_t visited = 0;

    while (visited < m_rrOrder.size())
    {
        if (m_rrCursor >= m_rrOrder.size())
        {
            m_rrCursor = 0;
        }

        uint32_t sessionId = m_rrOrder[m_rrCursor];
        auto it = m_sessions.find(sessionId);

        if (it == m_sessions.end() || !it->second.active ||
            it->second.queue->GetNPackets() == 0)
        {
            m_rrCursor++;
            visited++;
            continue;
        }

        SessionQueueState& session = it->second;
        SyncSessionFromQosState(session);

        // Assign deficit at the start of each round
        if (session.deficitBytes == 0)
        {
            session.deficitBytes = session.rrQuantumBytes;
        }

        UpdateTokens(session);

        Ptr<const QueueDiscItem> constItem = session.queue->Peek();
        Ptr<QueueDiscItem> item = const_cast<QueueDiscItem*>(PeekPointer(constItem));
        if (!item)
        {
            m_rrCursor++;
            visited++;
            continue;
        }

        // Check if we have enough deficit and tokens
        const uint32_t pktSize = item->GetSize();

        const bool hasDeficit = static_cast<uint32_t>(session.deficitBytes) >= pktSize;
        const bool hasTokens = HasTokensFor(session, item);
        const bool canDequeue = hasDeficit && (!m_enableBorrowing || hasTokens);

        if (canDequeue)
        {
            item = session.queue->Dequeue();
            if (item)
            {
                if (m_enableBorrowing)
                {
                    ConsumeTokens(session, item);
                }
                session.deficitBytes -= pktSize;
                session.dequeuedPackets++;
                session.dequeuedBytes += item->GetSize();

                // VERIFICATION LOG: Protected dequeue
                std::cout << "[VERIFY-QDISC-PROTECTED-DEQUEUE] time=" << Simulator::Now().GetSeconds()
                          << " node=" << GetNodeId()
                          << " childSessionId=" << sessionId
                          << " queueSize=" << session.queue->GetNPackets()
                          << " packetSize=" << item->GetSize() << std::endl;

                m_sessionItemDequeueTrace(sessionId, item);


                NS_LOG_DEBUG("Dequeued from session=" << sessionId
                                                        << " size=" << pktSize
                                                        << " deficit=" << session.deficitBytes);
                return item;
            }
        }
        else
        {
            // Not enough deficit or tokens: move to next session
            session.deficitBytes = 0;
            m_rrCursor++;
            visited++;
            continue;
        }
    }

    return nullptr;
}

Ptr<QueueDiscItem>
RsvpSessionQueueDisc::DequeueFromBestEffort()
{
    if (!m_bestEffortQueue || m_bestEffortQueue->GetNPackets() == 0)
    {
        return nullptr;
    }

    Ptr<QueueDiscItem> item = m_bestEffortQueue->Dequeue();
    if (item)
    {
        m_beDequeuedPackets++;
        m_beDequeuedBytes += item->GetSize();

        // VERIFICATION LOG: Best-effort dequeue
        std::cout << "[VERIFY-QDISC-BE-DEQUEUE] time=" << Simulator::Now().GetSeconds()
                  << " node=" << GetNodeId()
                  << " queueSize=" << m_bestEffortQueue->GetNPackets()
                  << " packetSize=" << item->GetSize() << std::endl;

        m_bestEffortItemDequeueTrace(item);

    }

    return item;
}

Ptr<QueueDiscItem>
RsvpSessionQueueDisc::DoDequeue()
{
    NS_LOG_FUNCTION(this);

    PruneInactiveSessions();

    // Highest priority: control-plane packets must not be blocked by
    // best-effort borrowing policy.
    Ptr<QueueDiscItem> item = DequeueFromControl();
    if (item)
    {
        return item;
    }

    // Priority: try protected sessions first
    item = DequeueFromSessions();

    if (item)
    {
        return item;
    }

    // Protected sessions have nothing ready (no packets or no tokens)
    // Allow best-effort to use the link only if borrowing is enabled
    if (m_enableBorrowing)
    {
        item = DequeueFromBestEffort();
        if (item)
        {
            return item;
        }
    }

    return nullptr;
}

Ptr<const QueueDiscItem>
RsvpSessionQueueDisc::DoPeek()
{
    NS_LOG_FUNCTION(this);

    if (m_controlQueue && m_controlQueue->GetNPackets() > 0)
    {
        return m_controlQueue->Peek();
    }

    // Peek at session queues (non-mutating)
    for (const auto& entry : m_sessions)
    {
        const SessionQueueState& session = entry.second;
        if (session.active && session.queue->GetNPackets() > 0)
        {
            Ptr<const QueueDiscItem> item = session.queue->Peek();
            if (item)
            {
                return item;
            }
        }
    }

    // Peek at best-effort queue
    if (m_bestEffortQueue && m_bestEffortQueue->GetNPackets() > 0)
    {
        return m_bestEffortQueue->Peek();
    }

    return nullptr;
}

bool
RsvpSessionQueueDisc::CheckConfig()
{
    NS_LOG_FUNCTION(this);

    // Ensure control queue exists
    if (!m_controlQueue)
    {
        m_controlQueue = CreateObject<DropTailQueue<QueueDiscItem>>();
        m_controlQueue->SetMaxSize(m_bestEffortMaxSize);
        AddInternalQueue(m_controlQueue);
    }

    // Ensure best-effort queue exists
    if (!m_bestEffortQueue)
    {
        m_bestEffortQueue = CreateObject<DropTailQueue<QueueDiscItem>>();
        m_bestEffortQueue->SetMaxSize(m_bestEffortMaxSize);
        AddInternalQueue(m_bestEffortQueue);
    }

    if (GetNInternalQueues() == 0)
    {
        AddInternalQueue(m_bestEffortQueue);
    }

    if (!m_qosState)
    {
        NS_LOG_WARN("RsvpSessionQueueDisc on interface "
                     << m_interfaceIndex
                     << " has no RsvpQosState; all traffic will go to best-effort");
    }

    return true;
}

void
RsvpSessionQueueDisc::InitializeParams()
{
    NS_LOG_FUNCTION(this);

    m_rrCursor = 0;
    m_sessions.clear();
    m_rrOrder.clear();

    if (!m_controlQueue)
    {
        m_controlQueue = CreateObject<DropTailQueue<QueueDiscItem>>();
        m_controlQueue->SetMaxSize(m_bestEffortMaxSize);
        AddInternalQueue(m_controlQueue);
    }

    if (!m_bestEffortQueue)
    {
        m_bestEffortQueue = CreateObject<DropTailQueue<QueueDiscItem>>();
        m_bestEffortQueue->SetMaxSize(m_bestEffortMaxSize);
        AddInternalQueue(m_bestEffortQueue);
    }

    // Pre-create session queues for any existing reservations
    if (m_qosState)
    {
        auto sessions = m_qosState->GetReservedSessions(m_interfaceIndex);
        for (uint32_t sessionId : sessions)
        {
            GetOrCreateSessionQueue(sessionId);
        }
    }

    NS_LOG_INFO("Initialized RsvpSessionQueueDisc on interface=" << m_interfaceIndex);
    std::cout << "[VERIFY-QDISC-INIT] time=" << Simulator::Now().GetSeconds()
              << " interface=" << m_interfaceIndex
              << " qosState=" << (m_qosState ? "connected" : "null") << std::endl;
}

bool
RsvpSessionQueueDisc::GetSessionStats(uint32_t sessionId,
                                       uint64_t& enqueuedPackets,
                                       uint64_t& enqueuedBytes,
                                       uint64_t& dequeuedPackets,
                                       uint64_t& dequeuedBytes,
                                       uint64_t& droppedPackets,
                                       uint64_t& droppedBytes) const
{
    auto it = m_sessions.find(sessionId);
    if (it == m_sessions.end())
    {
        return false;
    }

    const SessionQueueState& session = it->second;
    enqueuedPackets = session.enqueuedPackets;
    enqueuedBytes = session.enqueuedBytes;
    dequeuedPackets = session.dequeuedPackets;
    dequeuedBytes = session.dequeuedBytes;
    droppedPackets = session.droppedPackets;
    droppedBytes = session.droppedBytes;

    return true;
}

bool
RsvpSessionQueueDisc::GetBestEffortStats(uint64_t& enqueuedPackets,
                                          uint64_t& enqueuedBytes,
                                          uint64_t& dequeuedPackets,
                                          uint64_t& dequeuedBytes) const
{
    if (!m_bestEffortQueue)
    {
        return false;
    }

    enqueuedPackets = m_beEnqueuedPackets;
    enqueuedBytes = m_beEnqueuedBytes;
    dequeuedPackets = m_beDequeuedPackets;
    dequeuedBytes = m_beDequeuedBytes;

    return true;
}

std::vector<uint32_t>
RsvpSessionQueueDisc::GetActiveSessions() const
{
    std::vector<uint32_t> sessions;
    for (const auto& entry : m_sessions)
    {
        sessions.push_back(entry.first);
    }
    return sessions;
}

} // namespace ns3
