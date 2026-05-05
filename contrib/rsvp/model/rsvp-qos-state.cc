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

#include "rsvp-qos-state.h"

#include "ns3/log.h"
#include "ns3/simulator.h"

#include <algorithm>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpQosState");

NS_OBJECT_ENSURE_REGISTERED(RsvpQosState);

TypeId
RsvpQosState::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpQosState")
                            .SetParent<Object>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<RsvpQosState>()
                            .AddTraceSource("ReservationAdded",
                                            "A reservation was added",
                                            MakeTraceSourceAccessor(&RsvpQosState::m_reservationAddedTrace),
                                            "ns3::RsvpQosState::ReservationChangeCallback")
                            .AddTraceSource("ReservationUpdated",
                                            "A reservation was updated",
                                            MakeTraceSourceAccessor(&RsvpQosState::m_reservationUpdatedTrace),
                                            "ns3::RsvpQosState::ReservationChangeCallback")
                            .AddTraceSource("ReservationRemoved",
                                            "A reservation was removed",
                                            MakeTraceSourceAccessor(&RsvpQosState::m_reservationRemovedTrace),
                                            "ns3::RsvpQosState::ReservationRemoveCallback");
    return tid;
}

RsvpQosState::RsvpQosState()
{
    NS_LOG_FUNCTION(this);
}

RsvpQosState::~RsvpQosState()
{
    NS_LOG_FUNCTION(this);
}

void
RsvpQosState::AddOrUpdateReservation(uint32_t interfaceIndex,
                                      uint32_t sessionId,
                                      DataRate reservedRate,
                                      Ipv4Address source,
                                      Ipv4Address destination,
                                      uint32_t mrGroupId,
                                      uint32_t mrPathId)
{
    NS_LOG_FUNCTION(this << interfaceIndex << sessionId << reservedRate.GetBitRate());

    const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
    auto it = m_reservations.find(key);

    if (it == m_reservations.end())
    {
        // New reservation
        SessionReservation reservation;
        reservation.sessionId = sessionId;
        reservation.reservedRate = reservedRate;
        reservation.outgoingInterface = interfaceIndex;
        reservation.source = source;
        reservation.destination = destination;
        reservation.lastRefreshTime = Simulator::Now();
        reservation.active = true;
        reservation.mrGroupId = mrGroupId;
        reservation.mrPathId = mrPathId;

        m_reservations[key] = reservation;
        m_interfaceSessions[interfaceIndex].insert(sessionId);

        NS_LOG_INFO("Added reservation: interface=" << interfaceIndex
                                                     << " session=" << sessionId
                                                     << " rate=" << reservedRate.GetBitRate() << " bps");

        m_reservationAddedTrace(interfaceIndex, sessionId, reservedRate);
    }
    else
    {
        // Update existing reservation
        it->second.reservedRate = reservedRate;
        it->second.source = source;
        it->second.destination = destination;
        it->second.lastRefreshTime = Simulator::Now();
        it->second.active = true;
        it->second.mrGroupId = mrGroupId;
        it->second.mrPathId = mrPathId;

        NS_LOG_INFO("Updated reservation: interface=" << interfaceIndex
                                                       << " session=" << sessionId
                                                       << " rate=" << reservedRate.GetBitRate() << " bps");

        m_reservationUpdatedTrace(interfaceIndex, sessionId, reservedRate);
    }
}

void
RsvpQosState::RemoveReservation(uint32_t interfaceIndex, uint32_t sessionId)
{
    NS_LOG_FUNCTION(this << interfaceIndex << sessionId);

    const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
    auto it = m_reservations.find(key);

    if (it != m_reservations.end())
    {
        m_reservations.erase(it);

        auto interfaceIt = m_interfaceSessions.find(interfaceIndex);
        if (interfaceIt != m_interfaceSessions.end())
        {
            interfaceIt->second.erase(sessionId);
            if (interfaceIt->second.empty())
            {
                m_interfaceSessions.erase(interfaceIt);
            }
        }

        NS_LOG_INFO("Removed reservation: interface=" << interfaceIndex
                                                       << " session=" << sessionId);

        m_reservationRemovedTrace(interfaceIndex, sessionId);
    }
}

void
RsvpQosState::RemoveReservation(uint32_t sessionId)
{
    NS_LOG_FUNCTION(this << sessionId);

    // Find all reservations for this session across all interfaces
    std::vector<std::pair<uint32_t, uint32_t>> toRemove;

    for (const auto& entry : m_reservations)
    {
        if (entry.first.second == sessionId)
        {
            toRemove.push_back(entry.first);
        }
    }

    for (const auto& key : toRemove)
    {
        RemoveReservation(key.first, key.second);
    }
}

bool
RsvpQosState::IsReserved(uint32_t interfaceIndex, uint32_t sessionId) const
{
    const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
    auto it = m_reservations.find(key);

    return it != m_reservations.end() && it->second.active;
}

DataRate
RsvpQosState::GetReservedRate(uint32_t interfaceIndex, uint32_t sessionId) const
{
    const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
    auto it = m_reservations.find(key);

    if (it != m_reservations.end() && it->second.active)
    {
        return it->second.reservedRate;
    }

    return DataRate(0);
}

std::vector<uint32_t>
RsvpQosState::GetReservedSessions(uint32_t interfaceIndex) const
{
    std::vector<uint32_t> sessions;

    auto interfaceIt = m_interfaceSessions.find(interfaceIndex);
    if (interfaceIt != m_interfaceSessions.end())
    {
        for (uint32_t sessionId : interfaceIt->second)
        {
            const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
            auto it = m_reservations.find(key);
            if (it != m_reservations.end() && it->second.active)
            {
                sessions.push_back(sessionId);
            }
        }
    }

    return sessions;
}

bool
RsvpQosState::GetReservation(uint32_t interfaceIndex,
                              uint32_t sessionId,
                              SessionReservation& reservation) const
{
    const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
    auto it = m_reservations.find(key);

    if (it != m_reservations.end())
    {
        reservation = it->second;
        return true;
    }

    return false;
}

DataRate
RsvpQosState::GetTotalReservedRate(uint32_t interfaceIndex) const
{
    uint64_t totalBps = 0;

    auto interfaceIt = m_interfaceSessions.find(interfaceIndex);
    if (interfaceIt != m_interfaceSessions.end())
    {
        for (uint32_t sessionId : interfaceIt->second)
        {
            const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
            auto it = m_reservations.find(key);
            if (it != m_reservations.end() && it->second.active)
            {
                totalBps += it->second.reservedRate.GetBitRate();
            }
        }
    }

    return DataRate(totalBps);
}

std::set<uint32_t>
RsvpQosState::GetInterfacesWithReservations() const
{
    std::set<uint32_t> interfaces;

    for (const auto& entry : m_interfaceSessions)
    {
        if (!entry.second.empty())
        {
            interfaces.insert(entry.first);
        }
    }

    return interfaces;
}

void
RsvpQosState::DeactivateReservation(uint32_t interfaceIndex, uint32_t sessionId)
{
    NS_LOG_FUNCTION(this << interfaceIndex << sessionId);

    const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
    auto it = m_reservations.find(key);

    if (it != m_reservations.end())
    {
        it->second.active = false;
        NS_LOG_INFO("Deactivated reservation: interface=" << interfaceIndex
                                                           << " session=" << sessionId);
    }
}

void
RsvpQosState::RefreshReservation(uint32_t interfaceIndex, uint32_t sessionId)
{
    NS_LOG_FUNCTION(this << interfaceIndex << sessionId);

    const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
    auto it = m_reservations.find(key);

    if (it != m_reservations.end())
    {
        it->second.lastRefreshTime = Simulator::Now();
        it->second.active = true;
    }
}

uint32_t
RsvpQosState::ExpireOldReservations(Time maxAge)
{
    NS_LOG_FUNCTION(this << maxAge.GetSeconds());

    const Time now = Simulator::Now();
    uint32_t expiredCount = 0;

    std::vector<std::pair<uint32_t, uint32_t>> toRemove;

    for (const auto& entry : m_reservations)
    {
        if (entry.second.active && (now - entry.second.lastRefreshTime) > maxAge)
        {
            toRemove.push_back(entry.first);
        }
    }

    for (const auto& key : toRemove)
    {
        RemoveReservation(key.first, key.second);
        ++expiredCount;
    }

    if (expiredCount > 0)
    {
        NS_LOG_INFO("Expired " << expiredCount << " old reservations");
    }

    return expiredCount;
}

void
RsvpQosState::Clear()
{
    NS_LOG_FUNCTION(this);

    m_reservations.clear();
    m_interfaceSessions.clear();
}

uint32_t
RsvpQosState::GetNActiveReservations() const
{
    uint32_t count = 0;

    for (const auto& entry : m_reservations)
    {
        if (entry.second.active)
        {
            ++count;
        }
    }

    return count;
}

uint32_t
RsvpQosState::GetNActiveReservations(uint32_t interfaceIndex) const
{
    uint32_t count = 0;

    auto interfaceIt = m_interfaceSessions.find(interfaceIndex);
    if (interfaceIt != m_interfaceSessions.end())
    {
        for (uint32_t sessionId : interfaceIt->second)
        {
            const ReservationKey key = std::make_pair(interfaceIndex, sessionId);
            auto it = m_reservations.find(key);
            if (it != m_reservations.end() && it->second.active)
            {
                ++count;
            }
        }
    }

    return count;
}

} // namespace ns3
