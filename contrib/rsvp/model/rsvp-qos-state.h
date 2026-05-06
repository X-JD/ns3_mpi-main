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

#ifndef RSVP_QOS_STATE_H
#define RSVP_QOS_STATE_H

#include "ns3/data-rate.h"
#include "ns3/ipv4-address.h"
#include "ns3/nstime.h"
#include "ns3/object.h"
#include "ns3/traced-callback.h"

#include <cstdint>
#include <limits>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace ns3
{

/**
 * \ingroup rsvp
 * \brief RSVP QoS state for device-layer scheduling.
 *
 * This class stores RSVP reservation state that is shared between
 * the RSVP control plane (RsvpApp) and the device-layer scheduler
 * (RsvpSessionQueueDisc). It provides thread-safe access to reservation
 * information indexed by interface and session ID.
 *
 * The state includes:
 * - Reserved bandwidth per session per interface
 * - Active flag indicating whether the reservation is currently valid
 * - Last refresh time for soft-state management
 * - Optional flow identifier information
 */
class RsvpQosState : public Object
{
  public:
    /**
     * \brief Per-session reservation record.
     */
    struct SessionReservation
    {
        uint32_t sessionId = 0;                 //!< Session identifier
        DataRate reservedRate;                  //!< Reserved bandwidth in bits per second
        uint32_t outgoingInterface = 0;         //!< Outgoing interface index
        Ipv4Address source = Ipv4Address::GetAny();     //!< Source address (sender)
        Ipv4Address destination = Ipv4Address::GetAny(); //!< Destination address (receiver)
        Time lastRefreshTime = Seconds(0.0);    //!< Last refresh time
        bool active = true;                     //!< Whether reservation is active
        uint32_t mrGroupId = 0;                 //!< MR-RSVP group ID (0 if not MR)
        uint32_t mrPathId = 0;                  //!< MR-RSVP path ID (0 if not MR)
    };

    /**
     * \brief Get the type ID.
     * \return the object TypeId
     */
    static TypeId GetTypeId();

    RsvpQosState();
    ~RsvpQosState() override;

    /**
     * \brief Add or update a reservation for a session on a node interface.
     *
     * If a reservation already exists for this session on this interface,
     * it is updated with the new rate and refresh time.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \param sessionId The session identifier
     * \param reservedRate The reserved data rate
     * \param source Optional source address
     * \param destination Optional destination address
     * \param mrGroupId MR-RSVP group ID (0 for non-MR)
     * \param mrPathId MR-RSVP path ID (0 for non-MR)
     */
    void AddOrUpdateReservation(uint32_t nodeId,
                                uint32_t interfaceIndex,
                                uint32_t sessionId,
                                DataRate reservedRate,
                                Ipv4Address source = Ipv4Address::GetAny(),
                                Ipv4Address destination = Ipv4Address::GetAny(),
                                uint32_t mrGroupId = 0,
                                uint32_t mrPathId = 0);

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    void AddOrUpdateReservation(uint32_t interfaceIndex,
                                uint32_t sessionId,
                                DataRate reservedRate,
                                Ipv4Address source = Ipv4Address::GetAny(),
                                Ipv4Address destination = Ipv4Address::GetAny(),
                                uint32_t mrGroupId = 0,
                                uint32_t mrPathId = 0);

    /**
     * \brief Remove a reservation for a session on a specific node interface.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \param sessionId The session identifier
     */
    void RemoveReservation(uint32_t nodeId, uint32_t interfaceIndex, uint32_t sessionId);

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    void RemoveReservation(uint32_t interfaceIndex, uint32_t sessionId);

    /**
     * \brief Remove all reservations for a session (across all interfaces).
     *
     * \param sessionId The session identifier
     */
    void RemoveReservation(uint32_t sessionId);

    /**
     * \brief Check if a session has an active reservation on a node interface.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \param sessionId The session identifier
     * \return true if an active reservation exists
     */
    bool IsReserved(uint32_t nodeId, uint32_t interfaceIndex, uint32_t sessionId) const;

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    bool IsReserved(uint32_t interfaceIndex, uint32_t sessionId) const;

    /**
     * \brief Get the reserved rate for a session on a node interface.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \param sessionId The session identifier
     * \return The reserved data rate, or zero if no reservation exists
     */
    DataRate GetReservedRate(uint32_t nodeId, uint32_t interfaceIndex, uint32_t sessionId) const;

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    DataRate GetReservedRate(uint32_t interfaceIndex, uint32_t sessionId) const;

    /**
     * \brief Get all session IDs with reservations on a node interface.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \return Vector of session IDs with active reservations
     */
    std::vector<uint32_t> GetReservedSessions(uint32_t nodeId, uint32_t interfaceIndex) const;

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    std::vector<uint32_t> GetReservedSessions(uint32_t interfaceIndex) const;

    /**
     * \brief Get the reservation record for a session on a node interface.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \param sessionId The session identifier
     * \param reservation Output parameter for the reservation record
     * \return true if a reservation was found
     */
    bool GetReservation(uint32_t nodeId,
                        uint32_t interfaceIndex,
                        uint32_t sessionId,
                        SessionReservation& reservation) const;

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    bool GetReservation(uint32_t interfaceIndex,
                        uint32_t sessionId,
                        SessionReservation& reservation) const;

    /**
     * \brief Get the total reserved rate on a node interface.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \return The sum of all reserved rates on the interface
     */
    DataRate GetTotalReservedRate(uint32_t nodeId, uint32_t interfaceIndex) const;

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    DataRate GetTotalReservedRate(uint32_t interfaceIndex) const;

    /**
     * \brief Get all interface indices that have reservations.
     *
     * This is a backward-compatible view that merges all nodes and returns
     * unique interface indices.
     *
     * \return Set of interface indices with at least one reservation across any node
     */
    std::set<uint32_t> GetInterfacesWithReservations() const;

    /**
     * \brief Get all (nodeId, interfaceIndex) pairs that have reservations.
     *
     * \return Set of (nodeId, interfaceIndex) pairs with at least one reservation
     */
    std::set<std::pair<uint32_t, uint32_t>> GetNodeInterfacePairsWithReservations() const;

    /**
     * \brief Mark a reservation as inactive (without removing it).
     *
     * This is useful for soft-state timeout where we want to keep
     * the record for potential refresh but mark it as inactive.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \param sessionId The session identifier
     */
    void DeactivateReservation(uint32_t nodeId, uint32_t interfaceIndex, uint32_t sessionId);

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    void DeactivateReservation(uint32_t interfaceIndex, uint32_t sessionId);

    /**
     * \brief Refresh a reservation's last refresh time.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \param sessionId The session identifier
     */
    void RefreshReservation(uint32_t nodeId, uint32_t interfaceIndex, uint32_t sessionId);

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    void RefreshReservation(uint32_t interfaceIndex, uint32_t sessionId);

    /**
     * \brief Expire reservations older than maxAge.
     *
     * Removes reservations that have not been refreshed within maxAge.
     *
     * \param maxAge Maximum age for reservations
     * \return Number of reservations removed
     */
    uint32_t ExpireOldReservations(Time maxAge);

    /**
     * \brief Clear all reservations.
     */
    void Clear();

    /**
     * \brief Get the number of active reservations across all interfaces.
     *
     * \return Total number of active reservations
     */
    uint32_t GetNActiveReservations() const;

    /**
     * \brief Get the number of active reservations on a specific interface.
     *
     * \param nodeId The node ID owning the interface
     * \param interfaceIndex The outgoing interface index
     * \return Number of active reservations on the interface
     */
    uint32_t GetNActiveReservations(uint32_t nodeId, uint32_t interfaceIndex) const;

    /**
     * \brief Backward-compatible overload scoped to a legacy global node domain.
     */
    uint32_t GetNActiveReservations(uint32_t interfaceIndex) const;

    /**
     * \brief Count active reservations for a specific session across all nodes/interfaces.
     */
    uint32_t CountReservationsForSession(uint32_t sessionId) const;

    // TracedCallback sources
    typedef TracedCallback<uint32_t, uint32_t, DataRate> ReservationChangeCallback;
    typedef TracedCallback<uint32_t, uint32_t> ReservationRemoveCallback;

    /**
     * \brief Trace source fired when a reservation is added.
     *
     * \param interfaceIndex The interface index
     * \param sessionId The session ID
     * \param reservedRate The reserved rate
     */
    TracedCallback<uint32_t, uint32_t, DataRate> m_reservationAddedTrace;

    /**
     * \brief Trace source fired when a reservation is updated.
     *
     * \param interfaceIndex The interface index
     * \param sessionId The session ID
     * \param reservedRate The new reserved rate
     */
    TracedCallback<uint32_t, uint32_t, DataRate> m_reservationUpdatedTrace;

    /**
     * \brief Trace source fired when a reservation is removed.
     *
     * \param interfaceIndex The interface index
     * \param sessionId The session ID
     */
    TracedCallback<uint32_t, uint32_t> m_reservationRemovedTrace;

  private:
    /// Key type for indexing reservations: (nodeId, interfaceIndex, sessionId)
    using ReservationKey = std::tuple<uint32_t, uint32_t, uint32_t>;
    /// Key type for interface-scoped indexes: (nodeId, interfaceIndex)
    using NodeInterfaceKey = std::pair<uint32_t, uint32_t>;

    /// Map from (nodeId, interfaceIndex, sessionId) to reservation record
    std::map<ReservationKey, SessionReservation> m_reservations;

    /// Map from (nodeId, interfaceIndex) to set of sessionIds (for faster per-interface queries)
    std::map<NodeInterfaceKey, std::set<uint32_t>> m_interfaceSessions;

    static constexpr uint32_t LEGACY_NODE_SCOPE = std::numeric_limits<uint32_t>::max();
};

} // namespace ns3

#endif /* RSVP_QOS_STATE_H */
