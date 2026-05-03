/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */

#ifndef RSVP_FLOW_TAG_H
#define RSVP_FLOW_TAG_H

#include "ns3/tag.h"

namespace ns3
{

/**
 * \ingroup applications
 * \brief RSVP 数据流标签（简化模型）。
 *
 * 该标签用于在应用层数据面中携带 sessionId 与 reserved 标记，
 * 便于 RsvpQosForwarder 将数据包分类为 protected 或 best-effort。
 */
class RsvpFlowTag : public Tag
{
  public:
    static TypeId GetTypeId();
    TypeId GetInstanceTypeId() const override;
    uint32_t GetSerializedSize() const override;
    void Serialize(TagBuffer i) const override;
    void Deserialize(TagBuffer i) override;
    void Print(std::ostream& os) const override;

    RsvpFlowTag();

    /**
     * \brief 设置会话标识。
     */
    void SetSessionId(uint32_t sessionId);
    /**
     * \brief 获取会话标识。
     */
    uint32_t GetSessionId() const;

    /**
     * \brief 设置“是否受保护”标志。
     */
    void SetReserved(bool reserved);
    /**
     * \brief 查询“是否受保护”标志。
     */
    bool IsReserved() const;
    void SetMrEnabled(bool enabled);
    bool IsMrEnabled() const;
    void SetMrGroupId(uint32_t groupId);
    uint32_t GetMrGroupId() const;
    void SetMrPathId(uint32_t pathId);
    uint32_t GetMrPathId() const;
    void SetMrSequence(uint32_t sequence);
    uint32_t GetMrSequence() const;
    void SetMrReplicaCount(uint32_t replicaCount);
    uint32_t GetMrReplicaCount() const;

  private:
    uint32_t m_sessionId;
    uint8_t m_flags;
    uint32_t m_mrGroupId;
    uint16_t m_mrPathId;
    uint32_t m_mrSequence;
    uint8_t m_mrReplicaCount;
};

} // namespace ns3

#endif /* RSVP_FLOW_TAG_H */
