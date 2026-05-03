/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#include "rsvp-flow-tag.h"

#include "ns3/log.h"

#include <algorithm>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("RsvpFlowTag");

NS_OBJECT_ENSURE_REGISTERED(RsvpFlowTag);

TypeId
RsvpFlowTag::GetTypeId()
{
    static TypeId tid = TypeId("ns3::RsvpFlowTag")
                            .SetParent<Tag>()
                            .SetGroupName("Rsvp")
                            .AddConstructor<RsvpFlowTag>();
    return tid;
}

TypeId
RsvpFlowTag::GetInstanceTypeId() const
{
    return GetTypeId();
}

uint32_t
RsvpFlowTag::GetSerializedSize() const
{
    // Keep <=20 bytes due to PacketTag size limit.
    return 16;
}

void
RsvpFlowTag::Serialize(TagBuffer i) const
{
    i.WriteU32(m_sessionId);
    i.WriteU8(m_flags);
    i.WriteU32(m_mrGroupId);
    i.WriteU16(m_mrPathId);
    i.WriteU32(m_mrSequence);
    i.WriteU8(m_mrReplicaCount);
}

void
RsvpFlowTag::Deserialize(TagBuffer i)
{
    m_sessionId = i.ReadU32();
    m_flags = i.ReadU8();
    m_mrGroupId = i.ReadU32();
    m_mrPathId = i.ReadU16();
    m_mrSequence = i.ReadU32();
    m_mrReplicaCount = i.ReadU8();
}

void
RsvpFlowTag::Print(std::ostream& os) const
{
    os << "sessionId=" << m_sessionId << ", reserved=" << (IsReserved() ? "true" : "false")
       << ", mrEnabled=" << (IsMrEnabled() ? "true" : "false")
       << ", mrGroupId=" << m_mrGroupId << ", mrPathId=" << m_mrPathId
       << ", mrSequence=" << m_mrSequence
       << ", mrReplicaCount=" << static_cast<uint32_t>(m_mrReplicaCount);
}

RsvpFlowTag::RsvpFlowTag()
    : m_sessionId(0),
      m_flags(0),
      m_mrGroupId(0),
      m_mrPathId(0),
      m_mrSequence(0),
      m_mrReplicaCount(0)
{
}

void
RsvpFlowTag::SetSessionId(uint32_t sessionId)
{
    m_sessionId = sessionId;
}

uint32_t
RsvpFlowTag::GetSessionId() const
{
    return m_sessionId;
}

void
RsvpFlowTag::SetReserved(bool reserved)
{
    if (reserved)
    {
        m_flags = static_cast<uint8_t>(m_flags | 0x01u);
    }
    else
    {
        m_flags = static_cast<uint8_t>(m_flags & ~0x01u);
    }
}

bool
RsvpFlowTag::IsReserved() const
{
    return (m_flags & 0x01u) != 0;
}

void
RsvpFlowTag::SetMrEnabled(bool enabled)
{
    if (enabled)
    {
        m_flags = static_cast<uint8_t>(m_flags | 0x02u);
    }
    else
    {
        m_flags = static_cast<uint8_t>(m_flags & ~0x02u);
    }
}

bool
RsvpFlowTag::IsMrEnabled() const
{
    return (m_flags & 0x02u) != 0;
}

void
RsvpFlowTag::SetMrGroupId(uint32_t groupId)
{
    m_mrGroupId = groupId;
}

uint32_t
RsvpFlowTag::GetMrGroupId() const
{
    return m_mrGroupId;
}

void
RsvpFlowTag::SetMrPathId(uint32_t pathId)
{
    m_mrPathId = static_cast<uint16_t>(pathId & 0xFFFFu);
}

uint32_t
RsvpFlowTag::GetMrPathId() const
{
    return m_mrPathId;
}

void
RsvpFlowTag::SetMrSequence(uint32_t sequence)
{
    m_mrSequence = sequence;
}

uint32_t
RsvpFlowTag::GetMrSequence() const
{
    return m_mrSequence;
}

void
RsvpFlowTag::SetMrReplicaCount(uint32_t replicaCount)
{
    m_mrReplicaCount = static_cast<uint8_t>(std::min<uint32_t>(replicaCount, 255u));
}

uint32_t
RsvpFlowTag::GetMrReplicaCount() const
{
    return m_mrReplicaCount;
}

} // namespace ns3
