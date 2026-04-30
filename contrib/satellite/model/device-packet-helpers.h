#ifndef DEVICE_PACKET_HELPERS_H
#define DEVICE_PACKET_HELPERS_H

#include "ns3/flow-id-tag.h"
#include "ns3/ipv4-header.h"
#include "ns3/node.h"
#include "ns3/packet.h"
#include "ns3/seq-ts-header.h"
#include "ns3/udp-header.h"
#include "ns3/udp-l4-protocol.h"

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

inline bool
TryGetPacketSequence(Ptr<const Packet> packet, uint32_t& sequence)
{
    if (!packet)
    {
        return false;
    }

    Ptr<Packet> copy = packet->Copy();
    Ipv4Header ipHeader;
    if (copy->GetSize() < ipHeader.GetSerializedSize())
    {
        return false;
    }
    copy->RemoveHeader(ipHeader);

    if (ipHeader.GetProtocol() != UdpL4Protocol::PROT_NUMBER)
    {
        return false;
    }

    UdpHeader udpHeader;
    if (copy->GetSize() < udpHeader.GetSerializedSize())
    {
        return false;
    }
    copy->RemoveHeader(udpHeader);

    SeqTsHeader seqTsHeader;
    if (copy->GetSize() < seqTsHeader.GetSerializedSize())
    {
        return false;
    }
    copy->PeekHeader(seqTsHeader);
    sequence = seqTsHeader.GetSeq();
    return true;
}

inline bool
TryGetPacketSequence(Ptr<Packet> packet, uint32_t& sequence)
{
    return TryGetPacketSequence(Ptr<const Packet>(packet), sequence);
}

} // namespace ns3

#endif // DEVICE_PACKET_HELPERS_H
