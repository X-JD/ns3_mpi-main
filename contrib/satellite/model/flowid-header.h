#ifndef FLOWID_HEADER_H
#define FLOWID_HEADER_H

#include "ns3/header.h"

namespace ns3 {

class FlowIdHeader : public Header 
{
public:
    static TypeId GetTypeId();
    FlowIdHeader();
    virtual ~FlowIdHeader() = default;

    // 实现缺失的纯虚函数
    virtual TypeId GetInstanceTypeId() const override;

    // 必须实现的Header基类方法
    virtual uint32_t GetSerializedSize() const override;
    virtual void Serialize(Buffer::Iterator start) const override;
    virtual uint32_t Deserialize(Buffer::Iterator start) override;
    virtual void Print(std::ostream& os) const override;

    // 自定义流ID操作方法
    void SetFlowId(uint32_t flowId);
    uint32_t GetFlowId() const;

private:
    uint32_t m_flowId; // 流标识符字段
};

} // namespace ns3

#endif // FLOW_ID_HEADER_H