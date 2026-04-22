#ifndef DEVICE_PACKET_HELPERS_H
#define DEVICE_PACKET_HELPERS_H

#include "ns3/flow-id-tag.h"
#include "ns3/ipv4-header.h"
#include "ns3/node.h"
#include "ns3/packet.h"

namespace ns3
{

inline bool
IsLocalIpv4Destination(Ptr<Node> node, Ptr<const Packet> packet)
{
    if (!node || !packet)
    {
        return false;
    }

    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    if (!ipv4)
    {
        return false;
    }

    Ipv4Header header;
    if (packet->GetSize() < header.GetSerializedSize())
    {
        return false;
    }
    packet->PeekHeader(header);

    const Ipv4Address dst = header.GetDestination();
    for (uint32_t i = 0; i < ipv4->GetNInterfaces(); ++i)
    {
        for (uint32_t j = 0; j < ipv4->GetNAddresses(i); ++j)
        {
            if (ipv4->GetAddress(i, j).GetLocal() == dst)
            {
                return true;
            }
        }
    }

    return false;
}

inline uint32_t
GetPacketFlowId(Ptr<const Packet> packet)
{
    FlowIdTag flowIdTag;
    if (packet && packet->PeekPacketTag(flowIdTag))
    {
        return flowIdTag.GetFlowId();
    }
    return 9999999;
}

inline uint32_t
GetPacketFlowId(Ptr<Packet> packet)
{
    return GetPacketFlowId(Ptr<const Packet>(packet));
}

} // namespace ns3

#endif // DEVICE_PACKET_HELPERS_H
