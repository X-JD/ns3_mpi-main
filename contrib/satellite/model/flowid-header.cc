#include "flowid-header.h"
#include "ns3/log.h"

NS_LOG_COMPONENT_DEFINE("FlowIdHeader");

namespace ns3 {

NS_OBJECT_ENSURE_REGISTERED(FlowIdHeader);

TypeId
FlowIdHeader::GetTypeId()
{
    static TypeId tid = TypeId("ns3::FlowIdHeader")
        .SetParent<Header>()  // 修正父类设置
        .AddConstructor<FlowIdHeader>();
    return tid;
}

TypeId 
FlowIdHeader::GetInstanceTypeId() const
{
    return GetTypeId();
}

FlowIdHeader::FlowIdHeader() : m_flowId(0) {}

uint32_t 
FlowIdHeader::GetSerializedSize() const
{
    return sizeof(m_flowId);
}

void 
FlowIdHeader::Serialize(Buffer::Iterator start) const
{
    start.WriteHtonU32(m_flowId);
}

uint32_t 
FlowIdHeader::Deserialize(Buffer::Iterator start)
{
    m_flowId = start.ReadNtohU32();
    return GetSerializedSize();
}

void 
FlowIdHeader::Print(std::ostream& os) const
{
    os << "FlowId: " << m_flowId;
}

void 
FlowIdHeader::SetFlowId(uint32_t flowId)
{
    m_flowId = flowId;
}

uint32_t 
FlowIdHeader::GetFlowId() const
{
    return m_flowId;
}

} // namespace ns3