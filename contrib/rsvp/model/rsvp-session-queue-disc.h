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

#ifndef RSVP_SESSION_QUEUE_DISC_H
#define RSVP_SESSION_QUEUE_DISC_H

#include "rsvp-qos-state.h"

#include "ns3/event-id.h"
#include "ns3/nstime.h"
#include "ns3/queue.h"
#include "ns3/queue-disc.h"
#include "ns3/traced-callback.h"

#include <cstdint>
#include <map>
#include <vector>

namespace ns3
{

/**
 * \ingroup traffic-control
 *
 * \brief Per-session RSVP QueueDisc.
 *
 * This queue disc implements classful semantics using internal per-session
 * queues, rather than dynamically creating QueueDiscClass objects at runtime.
 * Each RSVP session (identified by RsvpFlowTag.sessionId) can have an
 * independent queue and token bucket configured by RsvpQosState.
 *
 * Packets that do not match an active RSVP reservation are enqueued into the
 * default best-effort queue.
 */
class RsvpSessionQueueDisc : public QueueDisc
{
  public:
    static TypeId GetTypeId();

    RsvpSessionQueueDisc();
    ~RsvpSessionQueueDisc() override;

    void SetQosState(Ptr<RsvpQosState> state);
    Ptr<RsvpQosState> GetQosState() const;

    void SetInterfaceIndex(uint32_t interfaceIndex);
    uint32_t GetInterfaceIndex() const;

    /**
     * \brief Get statistics for a specific session queue.
     * \param sessionId The session identifier
     * \param enqueuedPackets Output: number of enqueued packets
     * \param enqueuedBytes Output: number of enqueued bytes
     * \param dequeuedPackets Output: number of dequeued packets
     * \param dequeuedBytes Output: number of dequeued bytes
     * \param droppedPackets Output: number of dropped packets
     * \param droppedBytes Output: number of dropped bytes
     * \return true if session exists, false otherwise
     */
    bool GetSessionStats(uint32_t sessionId,
                         uint64_t& enqueuedPackets,
                         uint64_t& enqueuedBytes,
                         uint64_t& dequeuedPackets,
                         uint64_t& dequeuedBytes,
                         uint64_t& droppedPackets,
                         uint64_t& droppedBytes) const;

    /**
     * \brief Get statistics for the best-effort queue.
     * \param enqueuedPackets Output: number of enqueued packets
     * \param enqueuedBytes Output: number of enqueued bytes
     * \param dequeuedPackets Output: number of dequeued packets
     * \param dequeuedBytes Output: number of dequeued bytes
     * \return true if best-effort queue exists
     */
    bool GetBestEffortStats(uint64_t& enqueuedPackets,
                            uint64_t& enqueuedBytes,
                            uint64_t& dequeuedPackets,
                            uint64_t& dequeuedBytes) const;

    /**
     * \brief Get all active session IDs.
     * \return Vector of session IDs
     */
    std::vector<uint32_t> GetActiveSessions() const;

    // Trace typedefs
    typedef TracedCallback<uint32_t> SessionQueueEventCallback;
    typedef TracedCallback<uint32_t, Ptr<const QueueDiscItem>> SessionItemTraceCallback;
    typedef TracedCallback<Ptr<const QueueDiscItem>> ItemTraceCallback;

  private:
    bool DoEnqueue(Ptr<QueueDiscItem> item) override;
    Ptr<QueueDiscItem> DoDequeue() override;
    Ptr<const QueueDiscItem> DoPeek() override;
    bool CheckConfig() override;
    void InitializeParams() override;

    struct SessionQueueState
    {
        uint32_t sessionId = 0;
        Ptr<Queue<QueueDiscItem>> queue;
        DataRate reservedRate;
        double tokensBytes = 0.0;
        double bucketBytes = 0.0;
        Time lastTokenUpdate = Seconds(0.0);
        uint32_t rrQuantumBytes = 0;
        uint32_t deficitBytes = 0;
        bool active = false;

        uint64_t enqueuedPackets = 0;
        uint64_t enqueuedBytes = 0;
        uint64_t dequeuedPackets = 0;
        uint64_t dequeuedBytes = 0;
        uint64_t droppedPackets = 0;
        uint64_t droppedBytes = 0;
    };

    struct PacketClassification
    {
        bool hasTag = false;
        uint32_t sessionId = 0;
        bool reservedFlag = false;
        bool hasActiveReservation = false;
        bool isSessionTraffic = false;
    };

    PacketClassification ClassifyPacket(Ptr<const Packet> packet) const;

    bool IsRsvpControlPacket(Ptr<const QueueDiscItem> item) const;
    SessionQueueState* GetOrCreateSessionQueue(uint32_t sessionId);
    std::vector<uint32_t> GetInterfaceLookupCandidates() const;
    bool HasActiveReservationForAnyInterface(uint32_t sessionId) const;
    bool GetReservationForAnyInterface(uint32_t sessionId,
                                       RsvpQosState::SessionReservation& reservation) const;
    std::vector<uint32_t> GetReservedSessionsForAnyInterface() const;
    void SyncSessionFromQosState(SessionQueueState& session);
    void PruneInactiveSessions();
    uint32_t GetNodeId() const;

    void UpdateTokens(SessionQueueState& session);
    bool HasTokensFor(SessionQueueState& session, Ptr<const QueueDiscItem> item) const;
    void ConsumeTokens(SessionQueueState& session, Ptr<const QueueDiscItem> item);

    Ptr<QueueDiscItem> DequeueFromControl();
    Ptr<QueueDiscItem> DequeueFromSessions();
    Ptr<QueueDiscItem> DequeueFromBestEffort();

    uint32_t GetSessionQuantumBytes(const DataRate& rate) const;

    // attributes
    uint32_t m_interfaceIndex;
    Time m_burstTime;
    uint32_t m_defaultBucketBytes;
    QueueSize m_perSessionMaxSize;
    QueueSize m_bestEffortMaxSize;
    bool m_enableBorrowing;

    // state
    Ptr<RsvpQosState> m_qosState;
    Ptr<Queue<QueueDiscItem>> m_controlQueue;
    Ptr<Queue<QueueDiscItem>> m_bestEffortQueue;
    std::map<uint32_t, SessionQueueState> m_sessions;
    std::vector<uint32_t> m_rrOrder;
    uint32_t m_rrCursor;

    // best-effort statistics
    uint64_t m_beEnqueuedPackets;
    uint64_t m_beEnqueuedBytes;
    uint64_t m_beDequeuedPackets;
    uint64_t m_beDequeuedBytes;

    // trace sources
    TracedCallback<uint32_t> m_sessionQueueCreatedTrace;
    TracedCallback<uint32_t> m_sessionQueueRemovedTrace;
    TracedCallback<uint32_t, Ptr<const QueueDiscItem>> m_sessionItemEnqueueTrace;
    TracedCallback<uint32_t, Ptr<const QueueDiscItem>> m_sessionItemDequeueTrace;
    TracedCallback<Ptr<const QueueDiscItem>> m_bestEffortItemEnqueueTrace;
    TracedCallback<Ptr<const QueueDiscItem>> m_bestEffortItemDequeueTrace;
};

} // namespace ns3

#endif /* RSVP_SESSION_QUEUE_DISC_H */
