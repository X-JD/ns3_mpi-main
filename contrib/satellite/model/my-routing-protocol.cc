#include "my-routing-protocol.h"
#include "satellite-device.h"
#include "ground-device.h"

#include "ns3/ipv4-route.h"
#include "ns3/flow-id-tag.h"
#include "ns3/ipv4-routing-table-entry.h"
#include "ns3/log.h"
#include "ns3/names.h"
#include "ns3/node.h"
#include "ns3/output-stream-wrapper.h"
#include "ns3/packet.h"
#include "ns3/simulator.h"

#include <iomanip>
#include <iostream>
#include <limits>

using std::make_pair;

namespace ns3
{
    
NS_LOG_COMPONENT_DEFINE("MyRoutingProtocol");
NS_OBJECT_ENSURE_REGISTERED(MyRoutingProtocol);

namespace
{

bool
IsMgtDiagFlow(uint32_t flowId)
{
    return flowId == 300u || flowId == 30001u || flowId == 30002u || flowId == 30003u;
}

struct MgtRouteDiagPacketIds
{
    uint32_t packetFlowId{0};
    bool hasFlowIdTag{false};
    uint32_t flowIdTag{9999999};
};

MgtRouteDiagPacketIds
GetMgtRouteDiagPacketIds(Ptr<const Packet> packet)
{
    MgtRouteDiagPacketIds ids;
    if (!packet)
    {
        return ids;
    }
    ids.packetFlowId = packet->FlowID;
    FlowIdTag tag;
    ids.hasFlowIdTag = packet->PeekPacketTag(tag);
    if (ids.hasFlowIdTag)
    {
        ids.flowIdTag = tag.GetFlowId();
    }
    return ids;
}

bool
ShouldPrintMgtRouteDiag(const MgtRouteDiagPacketIds& ids,
                        const Ipv4Header& header,
                        uint32_t nodeId)
{
    return header.GetDestination() == Ipv4Address("10.1.9.51") ||
           IsMgtDiagFlow(ids.packetFlowId) || IsMgtDiagFlow(ids.flowIdTag) ||
           (nodeId == 0u && header.GetProtocol() == 17u);
}

std::string
FormatRouteOutputDeviceIf(Ptr<Ipv4> ipv4, Ptr<NetDevice> dev)
{
    if (!ipv4 || !dev)
    {
        return "none";
    }
    const int32_t ifIndex = ipv4->GetInterfaceForDevice(dev);
    if (ifIndex < 0)
    {
        return "unknown";
    }
    return std::to_string(ifIndex);
}

void
PrintMgtRouteOutputDiag(Ptr<Ipv4> ipv4,
                        Ptr<const Packet> packet,
                        const Ipv4Header& header,
                        Ptr<NetDevice> oif,
                        Ptr<Ipv4Route> route)
{
    static uint32_t count = 0;
    Ptr<Node> node = ipv4 ? ipv4->GetObject<Node>() : nullptr;
    const uint32_t nodeId = node ? node->GetId() : std::numeric_limits<uint32_t>::max();
    const MgtRouteDiagPacketIds ids = GetMgtRouteDiagPacketIds(packet);
    if (count >= 100 || !ShouldPrintMgtRouteDiag(ids, header, nodeId))
    {
        return;
    }
    ++count;
    std::cout << "[MGT-DIAG][ROUTE-OUTPUT] time=" << Simulator::Now().GetSeconds()
              << " node=" << nodeId
              << " dst=" << header.GetDestination()
              << " src=" << header.GetSource()
              << " protocol=" << uint32_t(header.GetProtocol())
              << " packetFlowId=" << ids.packetFlowId
              << " flowIdTag=" << ids.flowIdTag
              << " oif=" << FormatRouteOutputDeviceIf(ipv4, oif)
              << " result=" << (route ? "hit" : "miss")
              << " gateway=" << (route ? route->GetGateway() : Ipv4Address::GetZero())
              << " outIf=" << (route ? FormatRouteOutputDeviceIf(ipv4, route->GetOutputDevice())
                                      : "none")
              << " srcAddr=" << (route ? route->GetSource() : Ipv4Address::GetZero())
              << std::endl;
}

void
PrintMgtRouteInputDiag(Ptr<Ipv4> ipv4,
                       Ptr<const Packet> packet,
                       const Ipv4Header& header,
                       const std::string& result,
                       int32_t outIf,
                       Ipv4Address nextHop)
{
    static uint32_t count = 0;
    Ptr<Node> node = ipv4 ? ipv4->GetObject<Node>() : nullptr;
    const uint32_t nodeId = node ? node->GetId() : std::numeric_limits<uint32_t>::max();
    const MgtRouteDiagPacketIds ids = GetMgtRouteDiagPacketIds(packet);
    if (count >= 100 || !ShouldPrintMgtRouteDiag(ids, header, nodeId))
    {
        return;
    }
    ++count;
    std::cout << "[MGT-DIAG][ROUTE-INPUT] time=" << Simulator::Now().GetSeconds()
              << " node=" << nodeId
              << " dst=" << header.GetDestination()
              << " src=" << header.GetSource()
              << " protocol=" << uint32_t(header.GetProtocol())
              << " packetFlowId=" << ids.packetFlowId
              << " flowIdTag=" << ids.flowIdTag
              << " result=" << result
              << " outIf=" << outIf
              << " nextHop=" << nextHop
              << std::endl;
}

void
PrintMgtFlowIdSyncDiag(Ptr<Ipv4> ipv4,
                       const Ipv4Header& header,
                       uint32_t beforePacketFlowId,
                       uint32_t flowIdTag,
                       uint32_t afterPacketFlowId)
{
    static uint32_t count = 0;
    Ptr<Node> node = ipv4 ? ipv4->GetObject<Node>() : nullptr;
    const uint32_t nodeId = node ? node->GetId() : std::numeric_limits<uint32_t>::max();
    if (count >= 100 ||
        !(header.GetDestination() == Ipv4Address("10.1.9.51") || IsMgtDiagFlow(flowIdTag) ||
          IsMgtDiagFlow(beforePacketFlowId) || IsMgtDiagFlow(afterPacketFlowId)))
    {
        return;
    }
    ++count;
    std::cout << "[MGT-DIAG][FLOWID-SYNC] time=" << Simulator::Now().GetSeconds()
              << " node=" << nodeId
              << " beforePacketFlowId=" << beforePacketFlowId
              << " flowIdTag=" << flowIdTag
              << " afterPacketFlowId=" << afterPacketFlowId
              << " dst=" << header.GetDestination()
              << std::endl;
}

} // namespace

std::atomic<uint64_t> MyRoutingProtocol::s_ospfRouteOutputCalled{0};
std::atomic<uint64_t> MyRoutingProtocol::s_ospfRouteOutputSuccess{0};
std::atomic<uint64_t> MyRoutingProtocol::s_ospfRouteOutputFailed{0};
std::atomic<uint64_t> MyRoutingProtocol::s_ospfRouteInputDelivered{0};
std::atomic<uint64_t> MyRoutingProtocol::s_ospfRouteInputDropped{0};

TypeId MyRoutingProtocol::GetTypeId()
{
    static TypeId tid = TypeId("ns3::MyRoutingProtocol")
                            .SetParent<Ipv4RoutingProtocol>()
                            .SetGroupName("satellite")
                            .AddConstructor<MyRoutingProtocol>();
    return tid;
}

MyRoutingProtocol::OspfIoCounters
MyRoutingProtocol::GetOspfIoCounters()
{
    OspfIoCounters counters;
    counters.ospfRouteOutputCalled = s_ospfRouteOutputCalled.load();
    counters.ospfRouteOutputSuccess = s_ospfRouteOutputSuccess.load();
    counters.ospfRouteOutputFailed = s_ospfRouteOutputFailed.load();
    counters.ospfRouteInputDelivered = s_ospfRouteInputDelivered.load();
    counters.ospfRouteInputDropped = s_ospfRouteInputDropped.load();
    return counters;
}

bool
MyRoutingProtocol::IsOspfControlPacket(const Ipv4Header& header)
{
    const Ipv4Address destination = header.GetDestination();
    return header.GetProtocol() == 89 || destination.IsMulticast() ||
           destination == Ipv4Address("224.0.0.5") || destination == Ipv4Address("224.0.0.6");
}

MyRoutingProtocol::MyRoutingProtocol()
    : m_ipv4(nullptr)
{
    NS_LOG_FUNCTION(this);
}

Ptr<Ipv4Route>
MyRoutingProtocol::RouteOutput(Ptr<Packet> p, const Ipv4Header& header, Ptr<NetDevice> oif,
                               Socket::SocketErrno& sockerr)
{
    NS_LOG_FUNCTION(this << header << oif);
    sockerr = Socket::ERROR_NOTERROR;

    if (IsOspfControlPacket(header))
    {
        s_ospfRouteOutputCalled.fetch_add(1);
        Ptr<Node> node = m_ipv4 ? m_ipv4->GetObject<Node>() : nullptr;
        const uint32_t nodeId = node ? node->GetId() : std::numeric_limits<uint32_t>::max();

        Ptr<Ipv4Route> route = Create<Ipv4Route>();
        route->SetDestination(header.GetDestination());
        route->SetGateway(header.GetDestination());
        route->SetSource(Ipv4Address::GetAny());

        Ptr<NetDevice> outDev = oif;
        if (!outDev)
        {
            int32_t ifIndexFromSrc = -1;
            if (header.GetSource() != Ipv4Address::GetAny())
            {
                ifIndexFromSrc = m_ipv4->GetInterfaceForAddress(header.GetSource());
            }
            if (ifIndexFromSrc >= 0)
            {
                outDev = m_ipv4->GetNetDevice(static_cast<uint32_t>(ifIndexFromSrc));
            }
        }
        if (!outDev)
        {
            NS_LOG_WARN("MyRoutingProtocol::RouteOutput OSPF control packet missing oif/src binding: nodeId="
                        << nodeId << " src=" << header.GetSource() << " dst=" << header.GetDestination()
                        << " proto=" << uint32_t(header.GetProtocol()));
            s_ospfRouteOutputFailed.fetch_add(1);
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return nullptr;
        }

        const int32_t ifIndex = m_ipv4->GetInterfaceForDevice(outDev);
        if (ifIndex < 0 || m_ipv4->GetNAddresses(static_cast<uint32_t>(ifIndex)) == 0)
        {
            NS_LOG_WARN("MyRoutingProtocol::RouteOutput OSPF control packet cannot resolve interface/source: nodeId="
                        << nodeId << " src=" << header.GetSource() << " dst=" << header.GetDestination()
                        << " proto=" << uint32_t(header.GetProtocol()) << " oif=" << oif
                        << " outDev=" << outDev);
            s_ospfRouteOutputFailed.fetch_add(1);
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return nullptr;
        }

        Ipv4Address source = m_ipv4->GetAddress(static_cast<uint32_t>(ifIndex), 0).GetLocal();
        // Keep OSPF control packets sourced from the selected output interface.
        // This avoids emitting Hello/LSU on one interface with another interface's source IP.
        if (header.GetSource() != Ipv4Address::GetAny())
        {
            const int32_t srcIf = m_ipv4->GetInterfaceForAddress(header.GetSource());
            if (srcIf == ifIndex)
            {
                source = header.GetSource();
            }
            else if (!oif && srcIf >= 0)
            {
                // No explicit output device was provided, so follow the source-address binding.
                source = header.GetSource();
            }
            else if (oif && srcIf >= 0 && srcIf != ifIndex)
            {
                NS_LOG_WARN("MyRoutingProtocol::RouteOutput adjusted OSPF source to match oif: nodeId="
                            << nodeId << " src=" << header.GetSource()
                            << " dst=" << header.GetDestination()
                            << " proto=" << uint32_t(header.GetProtocol())
                            << " oifIfIndex=" << ifIndex << " srcIfIndex=" << srcIf);
            }
        }
        route->SetOutputDevice(outDev);
        route->SetSource(source);
        s_ospfRouteOutputSuccess.fetch_add(1);
        return route;
    }

    // Ipv4Address destination = header.GetDestination();
    // std::cout << "MyRoutingProtocol::RouteOutput" << std::endl;
    Ptr<Ipv4Route> rtentry = nullptr;
    Ptr<Node> node = m_ipv4->GetObject<Node>();
    Ipv4Header newHeader = header;
    newHeader.SetSource(m_ipv4->GetAddress(1, 0).GetLocal()); 
    newHeader.SetPayloadSize(p->GetSize());

    Ptr<Packet> packet = p->Copy();
    packet->AddHeader(newHeader);

    // The source-node SearchRoute() in satelliteNetDevice matches packet->FlowID,
    // while MR-RSVP path selection is encoded in FlowIdTag (e.g. 30001/30002/30003).
    // Copy the tag value into Packet::FlowID before SearchRoute(), otherwise the
    // first hop still follows the base flow id and all replicas take the same route.
    FlowIdTag routeFlowIdTag;
    if (packet->PeekPacketTag(routeFlowIdTag))
    {
        const uint32_t beforePacketFlowId = packet->FlowID;
        packet->FlowID = routeFlowIdTag.GetFlowId();
        PrintMgtFlowIdSyncDiag(m_ipv4,
                               header,
                               beforePacketFlowId,
                               routeFlowIdTag.GetFlowId(),
                               packet->FlowID);
        NS_LOG_DEBUG("MyRoutingProtocol::RouteOutput using FlowIdTag flowId="
                     << packet->FlowID << " for source-node SearchRoute");
    }

    uint32_t deviceCount = node->GetNDevices();
    uint32_t lastIndex = deviceCount - 1;
    // std::cout << lastIndex << std::endl;
    Ptr<NetDevice> netDev = node->GetDevice(lastIndex);
    Ptr<groundNetDevice> groundDev = DynamicCast<groundNetDevice>(netDev);
    if (groundDev != nullptr)
    {
        Ptr<Packet> pakt = packet->Copy();
        Ptr<Ipv4Route> rt = groundDev->SearchRoute(pakt);
        rtentry = rt;
        // groundDev->RunThroughFlowTable(pakt);
    }
    else
    {
        Ptr<satelliteNetDevice> satDev = DynamicCast<satelliteNetDevice>(netDev);
        if (satDev != nullptr)
        {
            Ptr<Packet> pakt = packet->Copy();
            // Packet::Copy() does not preserve the FlowID custom member,
            // so we must explicitly copy it for SearchRoute to use.
            pakt->FlowID = packet->FlowID;
            Ptr<Ipv4Route> rt = satDev->SearchRoute(pakt);
            rtentry = rt;
        }
    }

    // If satelliteNetDevice/groundNetDevice produced no route, try the detached
    // Ipv4StaticRouting as fallback. Although detached, OSPF continues adding
    // routes to this object after convergence, so it works at runtime.
    if (!rtentry && m_staticRoutingFallback)
    {
        Socket::SocketErrno fallbackErr;
        rtentry = m_staticRoutingFallback->RouteOutput(p, header, oif, fallbackErr);
    }

    PrintMgtRouteOutputDiag(m_ipv4, p, header, oif, rtentry);
    return rtentry;
}

bool
MyRoutingProtocol::RouteInput(Ptr<const Packet> p,
                              const Ipv4Header& ipHeader,
                              Ptr<const NetDevice> idev,
                              const UnicastForwardCallback& ucb,
                              const MulticastForwardCallback& mcb,
                              const LocalDeliverCallback& lcb,
                              const ErrorCallback& ecb)
{
    NS_LOG_FUNCTION(this << p << ipHeader << ipHeader.GetSource() << ipHeader.GetDestination()
                         << idev << &ucb << &mcb << &lcb << &ecb);

    NS_ASSERT(m_ipv4);
    // Check if input device supports IP
    NS_ASSERT(m_ipv4->GetInterfaceForDevice(idev) >= 0);//GetInterfaceForDevice()函数，如果设备支持IP，则返回设备对应的接口索引，否则返回-1。
    uint32_t iif = m_ipv4->GetInterfaceForDevice(idev);//获取设备对应的接口索引
    const Ipv4Address destination = ipHeader.GetDestination();
    const bool isOspfControlPacket = (ipHeader.GetProtocol() == 89);
    const bool isOspfMulticastAddress =
        (destination == Ipv4Address("224.0.0.5") || destination == Ipv4Address("224.0.0.6"));
    // Keep OSPF control packets on the local stack path so Hello/LSU are not disrupted
    // by data-plane flowtable routing decisions.
    const bool shouldForceLocalDeliver =
        isOspfControlPacket || isOspfMulticastAddress || destination.IsMulticast();

    // std::cout << ipHeader.GetDestination() << std::endl;
    // std::cout << m_ipv4->GetAddress(iif, 0).GetLocal() << std::endl;
    if (m_ipv4->IsDestinationAddress(destination, iif))//IsDestinationAddress()函数用于判断目标地址是否在本地网络中。
    {
        if (!lcb.IsNull())
        {
            NS_LOG_LOGIC("Local delivery to " << destination);
            // std::cout << ipHeader.GetDestination() << std::endl;
            lcb(p, ipHeader, iif);
            if (isOspfControlPacket)
            {
                s_ospfRouteInputDelivered.fetch_add(1);
            }
            PrintMgtRouteInputDiag(m_ipv4, p, ipHeader, "local", static_cast<int32_t>(iif), destination);
            return true;
        }
        else
        {
            if (isOspfControlPacket)
            {
                s_ospfRouteInputDropped.fetch_add(1);
            }
            PrintMgtRouteInputDiag(m_ipv4, p, ipHeader, "error", static_cast<int32_t>(iif), destination);
            return false;
        }
    }
    if (shouldForceLocalDeliver && !lcb.IsNull())
    {
        NS_LOG_LOGIC("Force local delivery for control/multicast packet to " << destination
                                                                              << " proto="
                                                                              << uint32_t(ipHeader.GetProtocol()));
        lcb(p, ipHeader, iif);
        if (isOspfControlPacket)
        {
            s_ospfRouteInputDelivered.fetch_add(1);
        }
        PrintMgtRouteInputDiag(m_ipv4, p, ipHeader, "local", static_cast<int32_t>(iif), destination);
        return true;
    }

    // Non-local unicast data packets are already handled by the custom
    // satelliteNetDevice/groundNetDevice switch handler registered on each
    // physical port.  If IPv4 RouteInput also forwards them via ucb(), the same
    // packet is forwarded once at L2 and once again at L3 at every hop, causing
    // exponential duplication and queue overflow.  Local delivery and
    // OSPF/multicast control packets have already been handled above.
    PrintMgtRouteInputDiag(m_ipv4, p, ipHeader, "forward", static_cast<int32_t>(iif), Ipv4Address::GetZero());
    return true;

    // Non-local unicast packet: try to forward via ucb.
    // The satelliteNetDevice::ReceiveFromDevice normally intercepts packets at
    // intermediate nodes before they reach this method.  This path is a fallback
    // for cases where the switch handler is bypassed (e.g. control packets that
    // are not registered with the switch).
    if (!ucb.IsNull())
    {
        // Look up a forwarding route using RouteOutput
        Socket::SocketErrno sockerr;
        Ptr<Ipv4Route> rt = RouteOutput(p->Copy(), ipHeader, nullptr, sockerr);
        if (rt)
        {
            NS_LOG_LOGIC("Forwarding via ucb to " << destination);
            ucb(rt, p, ipHeader);
            return true;
        }
        // Try fallback static routing
        if (m_staticRoutingFallback)
        {
            Ptr<Ipv4Route> fallbackRt = m_staticRoutingFallback->RouteOutput(
                p->Copy(), ipHeader, nullptr, sockerr);
            if (fallbackRt)
            {
                NS_LOG_LOGIC("Forwarding via fallback static route to " << destination);
                ucb(fallbackRt, p, ipHeader);
                return true;
            }
        }
    }
    NS_LOG_WARN("MyRoutingProtocol::RouteInput cannot forward: src="
                << ipHeader.GetSource() << " dst=" << destination
                << " proto=" << uint32_t(ipHeader.GetProtocol())
                << " iif=" << iif);
    return false;
}

void
MyRoutingProtocol::SetIpv4(Ptr<Ipv4> ipv4)
{
    NS_LOG_FUNCTION(this << ipv4);
    NS_ASSERT(!m_ipv4 && ipv4);
    m_ipv4 = ipv4;
}

void
MyRoutingProtocol::SetStaticRoutingFallback(Ptr<Ipv4StaticRouting> staticRouting)
{
    m_staticRoutingFallback = staticRouting;
}

Ptr<Ipv4StaticRouting>
MyRoutingProtocol::GetStaticRoutingFallback() const
{
    return m_staticRoutingFallback;
}

}
